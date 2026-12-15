/* SPDX-License-Identifier: GPL-2.0-only */
/* Offline deterministic event tape; authority and RF are synthetic. */
#include "observer_lease_replay_fixture.h"
#include <inttypes.h>
enum operation { EVAL, SAVE, RENEW, DENY, DROP, REVOKE, RECOVER, STALE };
struct event {
    enum operation op;
    uint64_t ms,id;
    enum obs_snapshot_status page;
    enum obs_decision_status decision;
    enum obs_decision_reason reason;
    unsigned pairs;
    uint64_t dwell;
};
#define E(t,id,s,r,p,d) {EVAL,t,id,OBS_SNAP_OK,s,r,p,d}
#define X(o,t,s) {o,t,0,s,OBS_DEC_INSUFFICIENT,OBS_DEC_R_CONTEXT,0,0}
static const struct event tape[]={
    E(1000,1,OBS_DEC_OBSERVE,OBS_DEC_R_TEMPORAL,0,0),
    E(2000,2,OBS_DEC_OBSERVE,OBS_DEC_R_TEMPORAL,0,0),
    E(3000,3,OBS_DEC_OBSERVE,OBS_DEC_R_DWELL,1,0),
    E(4000,4,OBS_DEC_OBSERVE,OBS_DEC_R_DWELL,2,1000),
    X(SAVE,4000,OBS_SNAP_OK),
    X(RENEW,4201,OBS_SNAP_UNAVAILABLE),
    E(5000,5,OBS_DEC_OBSERVE,OBS_DEC_R_DWELL,3,2000),
    E(6000,6,OBS_DEC_OBSERVE,OBS_DEC_R_DWELL,3,3000),
    X(RENEW,6501,OBS_SNAP_UNAVAILABLE),
    E(7000,7,OBS_DEC_WOULD_CONSIDER,OBS_DEC_R_SUSTAINED,3,4000),
    X(SAVE,7000,OBS_SNAP_OK),
    X(DENY,7000,OBS_SNAP_OK),
    X(DROP,7100,OBS_SNAP_UNAVAILABLE),
    X(REVOKE,7100,OBS_SNAP_UNAVAILABLE),
    X(RECOVER,7301,OBS_SNAP_UNAVAILABLE),
    X(STALE,7301,OBS_SNAP_UNAVAILABLE),
    E(7400,8,OBS_DEC_OBSERVE,OBS_DEC_R_TEMPORAL,0,0),
};
#undef E
#undef X
#define N (sizeof(tape)/sizeof(tape[0]))
/* Explicit scalar serialization, no ABI padding/hash/private IDs. */
#define WORDS 64u
static uint64_t reference[N][WORDS];
static void project(uint64_t out[WORDS],enum obs_snapshot_status status,const struct obs_page *v)
{
    size_t i=0;
    memset(out,0,WORDS*sizeof(*out));
#define W(x) do { assert(i<WORDS); out[i++]=(uint64_t)(x); } while(0)
    W(g.generation);W(g.evaluation_generation);W(g.evaluation_floor_ms);
    W(g.ready);W(g.stopped);W(owner.core.snapshot.generation);W(status);
    W(v->schema_version);W(v->algorithm_version);W(v->instance);W(v->generation);
    W(v->published_ms);W(v->validity_ms);W(v->total);W(v->count);W(v->next_offset);
    W(v->more);W(v->observation_only);
    assert(v->count<=2);
    for(unsigned j=0;j<v->count;++j) {
        const struct obs_public_row *r=&v->rows[j];
        W(r->row_id);W(r->evaluation_ms);W(r->validity_ms);W(r->sustained_ms);
        W(r->current_frequency);W(r->candidate_frequency);W(r->comparison_reasons);
        W(r->status);W(r->reason);W((int64_t)r->delta_x4);W(r->pairs);W(r->comparison_known);
    }
#undef W
}
static void checkpoint(const struct event *e,uint64_t out[WORDS])
{
    struct obs_page v,again;
    static const struct obs_page empty={0};
    struct obs_page_request q={0};
    uint64_t repeated[WORDS];
    saved=owner;
    enum obs_snapshot_status st=obs_lease_coord_read(&owner,writer(),&q,e->ms,&src,true,&v);
    assert(st==e->page);
    assert(obs_lease_coord_read(&owner,writer(),&q,e->ms,&src,true,&again)==st);
    assert(!memcmp(&owner,&saved,sizeof(owner)));
    if(st==OBS_SNAP_OK) {
        assert(v.observation_only && v.total==2 && v.count==2 && !v.more);
        assert(v.schema_version==OBS_SCHEMA_VERSION && v.algorithm_version==OBS_ALGORITHM_VERSION);
        if(e->op==EVAL) {
            unsigned matches=0;
            for(unsigned j=0;j<v.count;++j) {
                const struct obs_public_row *r=&v.rows[j];
                if(r->status==e->decision && r->reason==e->reason && r->pairs==e->pairs &&
                    r->sustained_ms==e->dwell && r->delta_x4==32) ++matches;
            }
            assert(matches==1);
        }
    } else assert(!memcmp(&v,&empty,sizeof(v)) && !memcmp(&again,&empty,sizeof(again)));
    project(out,st,&v);project(repeated,st,&again);
    assert(!memcmp(out,repeated,sizeof(repeated)));
}
static void replay(size_t count,bool establish)
{
    first();
    memset(&cursor,0,sizeof(cursor));
    struct obs_lease_writer stale={0};
    for(size_t i=0;i<count;++i) {
        const struct event *e=&tape[i];
        struct obs_page page;
        static const struct obs_page empty={0};
        switch(e->op) {
        case EVAL: {
            struct obs_decision d0=fixture_evaluate(e->ms,e->id);
            assert(d0.status==e->decision && d0.reason==e->reason && d0.pairs==e->pairs &&
                d0.sustained_ms==e->dwell && d0.delta_x4==32);
            break;
        }
        case SAVE:
            fixture_cursor(e->ms);stale=writer();break;
        case RENEW:
            record(0,e->ms-101);record(1,e->ms-1);
            assert(direct(e->ms)==OBS_REG_CHANGED && g.evaluation_generation==2);break;
        case DENY:
            saved=owner;
            assert(obs_lease_coord_read(&owner,writer(),NULL,1,NULL,false,&page)==OBS_SNAP_DENIED);
            assert(!memcmp(&page,&empty,sizeof(page)) && !memcmp(&owner,&saved,sizeof(owner)));break;
        case DROP:
            obs_completed_drop(&p,c.members[0].fence.ap);break;
        case REVOKE:
            assert(tick(e->ms)==OBS_REG_UNAVAILABLE);cleared();break;
        case RECOVER:
            record(0,e->ms-101);record(1,e->ms-1);
            assert(direct(e->ms)==OBS_REG_CHANGED);break;
        case STALE:
            saved=owner;
            assert(obs_lease_coord_tick(&owner,stale,1,NULL)==OBS_REG_RETRY);
            assert(obs_lease_coord_read(&owner,writer(),&cursor,e->ms,&src,true,&page)==OBS_SNAP_RETRY);
            assert(!memcmp(&page,&empty,sizeof(page)) && !memcmp(&owner,&saved,sizeof(owner)));break;
        }
        uint64_t actual[WORDS];
        checkpoint(e,actual);
        if(establish) {
            memcpy(reference[i],actual,sizeof(actual));
            printf("REPLAY checkpoint=%zu op=%u ms=%" PRIu64 " proof=%" PRIu64
                " evaluation=%" PRIu64 " page=%u\n",
                i,(unsigned)e->op,e->ms,g.generation,g.evaluation_generation,(unsigned)e->page);
        } else assert(!memcmp(reference[i],actual,sizeof(actual)));
    }
}
int main(void)
{
    replay(N,true);
    for(size_t n=0;n<=N;++n) replay(n,false);
    for(unsigned i=0;i<32;++i) replay(N,false);
    puts("PASS replay explicit golden decisions and public pages through qualification, loss and recovery");
    puts("PASS replay all interrupted prefixes and 32 fresh full executions match semantic checkpoints");
    return 0;
}

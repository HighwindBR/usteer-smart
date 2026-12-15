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
/* Adversarial continuation of the already golden qualified prefix.
 * Same synthetic producer, same shared owner; no direct writes into history,
 * decision or publication. The negative oracle is explicit, not inferred
 * from the first replay. */
enum negative_op { NEG_SAVE, NEG_OLD_CAPTURE, NEG_PRE_FLOOR, NEG_WRITER,
    NEG_BAD_CURSOR, NEG_DUPLICATE, NEG_CONFLICT, NEG_RECOVER, NEG_FRESH,
    NEG_BAD_RF, NEG_STOP, NEG_TERMINAL };
struct negative_event {
    enum negative_op op;
    uint64_t ms,proof,evaluation;
    enum obs_snapshot_status page;
};
static const struct negative_event negatives[]={
    {NEG_SAVE,7000,4,2,OBS_SNAP_OK},
    {NEG_OLD_CAPTURE,7000,4,2,OBS_SNAP_OK},
    {NEG_PRE_FLOOR,7000,4,2,OBS_SNAP_OK},
    {NEG_WRITER,7000,4,2,OBS_SNAP_OK},
    {NEG_BAD_CURSOR,7000,4,2,OBS_SNAP_OK},
    {NEG_DUPLICATE,7000,4,2,OBS_SNAP_UNAVAILABLE},
    {NEG_CONFLICT,7000,5,3,OBS_SNAP_UNAVAILABLE},
    {NEG_RECOVER,7301,6,4,OBS_SNAP_UNAVAILABLE},
    {NEG_FRESH,7400,6,4,OBS_SNAP_OK},
    {NEG_BAD_RF,7400,7,5,OBS_SNAP_UNAVAILABLE},
    {NEG_STOP,7401,7,5,OBS_SNAP_UNAVAILABLE},
    {NEG_TERMINAL,7402,7,5,OBS_SNAP_UNAVAILABLE},
};
#define NEG_N (sizeof(negatives)/sizeof(negatives[0]))
static uint64_t neg_reference[NEG_N][WORDS];
static struct obs_input input_at(uint64_t now,uint64_t collected,uint64_t rf)
{
    struct obs_registered_context ctx;
    assert(obs_lease_gate_evaluation_lookup(&g,OBS_TEST_LEASE_SESSION,g.generation,
        g.evaluation_generation,300,now,&src,&ctx)==OBS_REG_OK);
    return (struct obs_input){.observed=ctx.context,.current=ctx.context,
        .source=OBS_DOWNLINK_BEACON,.now_ms=now,.collected_ms=collected,
        .collection_ttl_ms=30000,.rf_ms=collected,.rf_ttl_ms=30000,.rf_id=rf,
        .present=true,.collection_time_present=true,.replay_verified=true,
        .rf_time_present=true,.rcpi=60,.rsni=40,.rcpi_present=true,.rsni_present=true,
        .compatible_report=true};
}
static void read_error(struct obs_lease_writer w,const struct obs_page_request *q,
    uint64_t now,enum obs_snapshot_status expected)
{
    struct obs_page page;
    static const struct obs_page empty={0};
    memset(&page,0xa5,sizeof(page));
    saved=owner;
    assert(obs_lease_coord_read(&owner,w,q,now,&src,true,&page)==expected);
    assert(!memcmp(&page,&empty,sizeof(page)) && !memcmp(&owner,&saved,sizeof(owner)));
}
static void negative_replay(size_t count,bool establish)
{
    replay(10,false); /* exact golden WOULD_CONSIDER at 7000 */
    struct obs_lease_writer stale={0};
    for(size_t i=0;i<count;++i) {
        const struct negative_event *e=&negatives[i];
        struct obs_input x;
        const struct obs_page_request q={0};
        switch(e->op) {
        case NEG_SAVE:
            fixture_cursor(e->ms);stale=writer();
            assert(owner.core.decisions[0].qualified && owner.core.history.used==2);
            break;
        case NEG_OLD_CAPTURE:
            x=input_at(e->ms,6000,6);
            saved=owner;
            assert(obs_lease_coord_ingest(&owner,writer(),6,&x,&src)==OBS_H_OUT_OF_ORDER);
            assert(!memcmp(&owner,&saved,sizeof(owner)));
            break;
        case NEG_PRE_FLOOR:
            assert(g.evaluation_floor_ms>0);
            x=input_at(e->ms,g.evaluation_floor_ms-1,8);
            saved=owner;
            assert(obs_lease_coord_ingest(&owner,writer(),8,&x,&src)==OBS_H_INVALID);
            assert(!memcmp(&owner,&saved,sizeof(owner)));
            break;
        case NEG_WRITER: {
            struct obs_lease_writer old=writer();--old.proof;
            x=input_at(e->ms,e->ms,8);
            saved=owner;
            assert(obs_lease_coord_ingest(&owner,old,8,&x,&src)==OBS_H_GENERATION);
            assert(!memcmp(&owner,&saved,sizeof(owner)));
            read_error(old,&q,1,OBS_SNAP_RETRY);
            break;
        }
        case NEG_BAD_CURSOR: {
            struct obs_page_request malformed=cursor;malformed.offset=0;
            read_error(writer(),&malformed,e->ms,OBS_SNAP_INVALID);
            malformed=cursor;malformed.offset=2;
            read_error(writer(),&malformed,e->ms,OBS_SNAP_INVALID);
            break;
        }
        case NEG_DUPLICATE:
            x=input_at(e->ms,e->ms,7);
            saved=owner;
            assert(obs_lease_coord_ingest(&owner,writer(),7,&x,&src)==OBS_H_DUPLICATE);
            assert(!memcmp(&owner.core.history,&saved.core.history,sizeof(owner.core.history)));
            assert(!owner.core.snapshot.snapshot.ready && owner.core.decisions[0].qualified);
            assert(obs_lease_coord_publish(&owner,writer(),e->ms,&src)==OBS_SNAP_UNAVAILABLE);
            read_error(writer(),&cursor,e->ms,OBS_SNAP_RETRY);
            break;
        case NEG_CONFLICT:
            x=input_at(e->ms,e->ms,7);x.rcpi=61;
            assert(obs_lease_coord_ingest(&owner,writer(),7,&x,&src)==OBS_H_INVALID);
            cleared();assert(!g.ready && !g.stopped);
            break;
        case NEG_RECOVER:
            record(0,e->ms-101);record(1,e->ms-1);
            assert(direct(e->ms)==OBS_REG_CHANGED);cleared();
            read_error(stale,&q,1,OBS_SNAP_RETRY);
            read_error(writer(),&cursor,e->ms,OBS_SNAP_RETRY);
            break;
        case NEG_FRESH: {
            struct obs_decision dec=fixture_evaluate(e->ms,8);
            assert(dec.status==OBS_DEC_OBSERVE && dec.reason==OBS_DEC_R_TEMPORAL &&
                !dec.pairs && !dec.sustained_ms && dec.delta_x4==32);
            break;
        }
        case NEG_BAD_RF:
            /* A new capture with unverified RF identity must not pass as
             * descriptive collection or inherit the previous publication. */
            x=input_at(e->ms,e->ms,9);x.replay_verified=false;
            assert(obs_lease_coord_ingest(&owner,writer(),9,&x,&src)==OBS_H_INVALID);
            cleared();assert(!g.ready && !g.stopped);
            break;
        case NEG_STOP:
            assert(obs_lease_coord_stop(&owner,writer(),e->ms)==OBS_REG_UNAVAILABLE);
            cleared();assert(g.stopped && owner.core.stopped);
            break;
        case NEG_TERMINAL:
            saved=owner;
            assert(commit(e->ms)==OBS_REG_UNAVAILABLE);
            assert(obs_lease_coord_init(&owner,&s,&d,e->ms)==OBS_REG_INVALID);
            assert(!memcmp(&owner,&saved,sizeof(owner)));
            break;
        }
        assert(g.generation==e->proof && g.evaluation_generation==e->evaluation);
        uint64_t actual[WORDS];
        struct event expected={.op=SAVE,.ms=e->ms,.page=e->page};
        checkpoint(&expected,actual);
        if(establish) {
            memcpy(neg_reference[i],actual,sizeof(actual));
            printf("NEGATIVE checkpoint=%zu op=%u ms=%" PRIu64 " proof=%" PRIu64
                " evaluation=%" PRIu64 " page=%u\n",i,(unsigned)e->op,e->ms,e->proof,
                e->evaluation,(unsigned)e->page);
        } else assert(!memcmp(neg_reference[i],actual,sizeof(actual)));
    }
}
static void capacity_deadline(void)
{
    replay(10,false);
    struct obs_decision dec=evaluate_with_capacity_ttl(7100,8,100);
    assert(dec.status==OBS_DEC_WOULD_CONSIDER);
    struct obs_page page;
    const struct obs_page_request q={0};
    saved=owner;
    assert(obs_lease_coord_read(&owner,writer(),&q,7199,&src,true,&page)==OBS_SNAP_OK);
    assert(page.published_ms==7100 && page.validity_ms==100);
    assert(!memcmp(&owner,&saved,sizeof(owner)));
    read_error(writer(),&q,7200,OBS_SNAP_EXPIRED);
    record(0,7150);record(1,7250);
    assert(direct(7251)==OBS_REG_CHANGED && g.evaluation_generation==2);
    read_error(writer(),&q,7251,OBS_SNAP_UNAVAILABLE);
    dec=fixture_evaluate(7300,9);
    assert(dec.status==OBS_DEC_OBSERVE && dec.pairs==1 && !dec.sustained_ms);
    assert(!owner.core.decisions[0].qualified);
}
int main(void)
{
    replay(N,true);
    for(size_t n=0;n<=N;++n) replay(n,false);
    for(unsigned i=0;i<32;++i) replay(N,false);
    puts("PASS replay explicit golden decisions and public pages through qualification, loss and recovery");
    puts("PASS replay all interrupted prefixes and 32 fresh full executions match semantic checkpoints");
    negative_replay(NEG_N,true);
    for(size_t n=0;n<=NEG_N;++n) negative_replay(n,false);
    for(unsigned i=0;i<32;++i) negative_replay(NEG_N,false);
    puts("PASS adversarial replay qualified prefix rejects old capture and writer, malformed cursor, duplicate, conflicting capture and forged RF; fresh recovery and terminal fence");
    for(unsigned i=0;i<32;++i) capacity_deadline();
    puts("PASS adversarial replay exact capacity page deadline and renewal cannot carry qualified dwell");
    return 0;
}

/* SPDX-License-Identifier: GPL-2.0-only */
/* Two independent process invocations. Only six public/test scalar tokens
 * cross the boundary; no persisted owner, history, proof or RF evidence.
 * Explicit synthetic sessions isolate incarnation fencing from counter
 * fencing. This is not a live daemon restart or a token-generator test. */
#include <stdint.h>
#include <inttypes.h>
static uint64_t fixture_session;
#define OBS_TEST_LEASE_SESSION fixture_session
#include "observer_lease_replay_fixture.h"

static void read_error(struct obs_lease_writer w,const struct obs_page_request *q,
                       uint64_t now,enum obs_snapshot_status expected)
{
    struct obs_page page;
    static const struct obs_page empty={0};
    memset(&page,0xa5,sizeof(page));
    saved=owner;
    assert(obs_lease_coord_read(&owner,w,q,now,&src,true,&page)==expected);
    assert(!memcmp(&page,&empty,sizeof(page)));
    assert(!memcmp(&owner,&saved,sizeof(owner)));
}
static void qualify(void)
{
    first();cleared();
    assert(tick(301)==OBS_REG_OK);
    for(uint64_t id=1;id<=7;++id) {
        if(id==5) {
            record(0,4100);record(1,4200);
            assert(direct(4201)==OBS_REG_CHANGED);
        }
        if(id==7) {
            record(0,6400);record(1,6500);
            assert(direct(6501)==OBS_REG_CHANGED);
        }
        struct obs_decision dec=fixture_evaluate(id*1000,id);
        if(id==1)
            assert(dec.status==OBS_DEC_OBSERVE && dec.reason==OBS_DEC_R_TEMPORAL &&
                   !dec.pairs && !dec.sustained_ms && !owner.core.decisions[0].qualified);
        if(id<7) assert(dec.status!=OBS_DEC_WOULD_CONSIDER);
        else assert(dec.status==OBS_DEC_WOULD_CONSIDER &&
                    dec.reason==OBS_DEC_R_SUSTAINED && dec.pairs==3 &&
                    dec.sustained_ms==4000 && dec.delta_x4==32);
    }
    assert(g.generation==4 && g.evaluation_generation==2);
    fixture_cursor(7000);
    assert(cursor.instance==fixture_session && cursor.offset==1);
}
static void reject_old(struct obs_lease_writer old,const struct obs_page_request *previous)
{
    const struct obs_page_request q={0};
    struct obs_page page;
    struct obs_input in={.current={.session=old.session},.now_ms=1};
    struct obs_inventory inv={.current={.session=old.session},.generation=old.evaluation,.now_ms=1};
    struct obs_decision dec;
    assert(old.session!=writer().session && old.proof==writer().proof &&
           old.evaluation==writer().evaluation);
    assert(previous->instance!=cursor.instance && previous->generation==cursor.generation &&
           previous->offset==cursor.offset && previous->cursor_present);
    saved=owner;
    assert(obs_lease_coord_commit(&owner,old,1,NULL)==OBS_REG_RETRY);
    assert(obs_lease_coord_commit_synthetic_uninterrupted(&owner,old,1,NULL)==OBS_REG_RETRY);
    assert(obs_lease_coord_tick(&owner,old,1,NULL)==OBS_REG_RETRY);
    assert(obs_lease_coord_invalidate(&owner,old,1)==OBS_REG_RETRY);
    assert(obs_lease_coord_stop(&owner,old,1)==OBS_REG_RETRY);
    assert(obs_lease_coord_ingest(&owner,old,1,&in,NULL)==OBS_H_GENERATION);
    assert(obs_lease_coord_evaluate(&owner,old,&inv,NULL,&dec)==OBS_REG_RETRY &&
           dec.status==OBS_DEC_INSUFFICIENT && dec.reason==OBS_DEC_R_CONTEXT);
    assert(obs_lease_coord_publish(&owner,old,1,NULL)==OBS_SNAP_RETRY);
    assert(!memcmp(&owner,&saved,sizeof(owner)));
    read_error(old,&q,1,OBS_SNAP_RETRY);
    read_error(writer(),previous,7000,OBS_SNAP_RETRY);
    saved=owner;
    assert(obs_lease_coord_read(&owner,writer(),&cursor,7000,&src,true,&page)==OBS_SNAP_OK);
    assert(page.instance==fixture_session && page.generation==cursor.generation &&
           page.total==2 && page.count==1 && page.rows[0].row_id==2 &&
           !page.more && page.observation_only);
    assert(!memcmp(&owner,&saved,sizeof(owner)));
}
int main(int argc,char **argv)
{
    assert(argc==2);
    if(!strcmp(argv[1],"export")) {
        fixture_session=71;
        qualify();
        struct obs_lease_writer w=writer();
        printf("TOKENS %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %u\n",
               w.session,w.proof,w.evaluation,cursor.instance,cursor.generation,cursor.offset);
        assert(!fflush(stdout));
        return 0;
    }
    assert(!strcmp(argv[1],"verify"));
    struct obs_lease_writer old={0};
    struct obs_page_request previous={.cursor_present=true};
    char extra;
    assert(scanf("TOKENS %" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64 " %u",
                 &old.session,&old.proof,&old.evaluation,&previous.instance,&previous.generation,
                 &previous.offset)==6);
    assert(scanf(" %c",&extra)==EOF && !ferror(stdin));
    assert(old.session==71 && previous.instance==old.session &&
           old.proof==4 && old.evaluation==2 && previous.offset==1);
    fixture_session=72;
    qualify();
    reject_old(old,&previous);
    printf("INCARNATION old=%" PRIu64 " new=%" PRIu64 " equal_proof=%" PRIu64
           " equal_evaluation=%" PRIu64 " equal_page_generation=%" PRIu64 "\n",
           old.session,fixture_session,old.proof,old.evaluation,previous.generation);
    puts("PASS fresh process earns own dwell and rejects every old-session writer and cursor without mutation at matching counters");
    return 0;
}

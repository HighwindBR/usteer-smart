/* SPDX-License-Identifier: GPL-2.0-only */
#include "../observer/snapshot.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct obs_snapshot_store s;
static struct obs_publish p;
static struct obs_page page;
static struct obs_page_request q;
static void setup(unsigned int n)
{
    memset(&s,0,sizeof(s)); memset(&p,0,sizeof(p)); memset(&q,0,sizeof(q));
    assert(obs_snapshot_init(&s,19)==OBS_SNAP_OK);
    p.context_generation=1; p.now_ms=10000; p.complete=true; p.count=n;
    for (unsigned int i=0;i<n;++i) {
        p.rows[i]=(struct obs_publish_row){
            .association_key=UINT64_C(90000000)+n-i,.context_generation=1,.evaluation_ms=10000,
            .validity_ms=4000,.current_frequency=2462,.candidate_frequency=5745,
            .decision={.status=OBS_DEC_WOULD_CONSIDER,.reason=OBS_DEC_R_SUSTAINED,
                .candidate_id=UINT64_C(88000000)+i,.delta_x4=32,.pairs=3,.sustained_ms=4000}
        };
    }
}
static void empty_output(void)
{
    static const struct obs_page zero={0};
    assert(!memcmp(&page,&zero,sizeof(page)));
}
static void first_page(void)
{
    memset(&q,0,sizeof(q));
}
static void continuation(void)
{
    assert(page.more);
    q=(struct obs_page_request){.cursor_present=true,.instance=page.instance,
        .generation=page.generation,.offset=page.next_offset};
}
static void pagination(void)
{
    static struct obs_snapshot_store before;
    static struct obs_page first;
    setup(32); assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_OK);
    before=s;
    assert(obs_snapshot_read(&s,&q,10000,true,&page)==OBS_SNAP_OK);
    assert(page.count==16 && page.total==32 && page.more && page.next_offset==16);
    assert(page.schema_version==1 && page.algorithm_version==1 && page.observation_only);
    first=page;
    for(unsigned int i=0;i<1000;i++){
        assert(obs_snapshot_read(&s,&q,10001,true,&page)==OBS_SNAP_OK);
        assert(!memcmp(&page,&first,sizeof(page)));
    }
    assert(!memcmp(&s,&before,sizeof(s)));
    continuation();
    assert(obs_snapshot_read(&s,&q,10002,true,&page)==OBS_SNAP_OK);
    assert(page.count==16 && !page.more && !page.next_offset);
    for(unsigned int i=0;i<16;i++) assert(page.rows[i].row_id==17u+i);
    assert(!memcmp(&s,&before,sizeof(s)));
    first_page(); q.limit_present=true; q.limit=32;
    assert(obs_snapshot_read(&s,&q,10003,true,&page)==OBS_SNAP_OK);
    assert(page.count==32 && !page.more);
}
static void generations(void)
{
    setup(20); assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_OK);
    assert(obs_snapshot_read(&s,&q,10000,true,&page)==OBS_SNAP_OK);
    continuation();
    p.now_ms=10001; assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_OK);
    assert(obs_snapshot_read(&s,&q,10001,true,&page)==OBS_SNAP_RETRY); empty_output();
    first_page(); assert(obs_snapshot_read(&s,&q,10001,true,&page)==OBS_SNAP_OK);
    assert(page.generation==2);
    continuation(); q.instance=18;
    assert(obs_snapshot_read(&s,&q,10001,true,&page)==OBS_SNAP_RETRY); empty_output();
    first_page(); assert(obs_snapshot_read(&s,&q,14000,true,&page)==OBS_SNAP_EXPIRED); empty_output();
    assert(obs_snapshot_invalidate(&s,2,14000)==OBS_SNAP_OK);
    assert(obs_snapshot_read(&s,&q,14000,true,&page)==OBS_SNAP_UNAVAILABLE); empty_output();
    p.context_generation=1;
    assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_RETRY && s.context_generation==2);
}
static void fail_closed(void)
{
    setup(2); assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_OK);
    assert(obs_snapshot_read(&s,&q,10000,false,&page)==OBS_SNAP_DENIED); empty_output();
    p.complete=false; assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_OVERFLOW);
    assert(obs_snapshot_read(&s,&q,10000,true,&page)==OBS_SNAP_UNAVAILABLE); empty_output();
    p.complete=true; p.count=33;
    assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_OVERFLOW);
    p.count=2; p.rows[1].association_key=p.rows[0].association_key;
    assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_INVALID);
    p.rows[1].association_key++;
    assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_OK);
    p.rows[1].decision.pairs=2;
    assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_INVALID);
    assert(obs_snapshot_read(&s,&q,10000,true,&page)==OBS_SNAP_UNAVAILABLE); empty_output();
    p.rows[1].decision.pairs=3; p.rows[1].evaluation_ms=10001;
    assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_INVALID);
    setup(0); assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_OK);
    assert(obs_snapshot_read(&s,&q,10000,true,&page)==OBS_SNAP_OK && !page.count && !page.more);
}
static void requests(void)
{
    setup(20); assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_OK);
    q.limit_present=true; q.limit=0;
    assert(obs_snapshot_read(&s,&q,10000,true,&page)==OBS_SNAP_INVALID); empty_output();
    q.limit=33;
    assert(obs_snapshot_read(&s,&q,10000,true,&page)==OBS_SNAP_INVALID);
    first_page(); q.offset=1;
    assert(obs_snapshot_read(&s,&q,10000,true,&page)==OBS_SNAP_INVALID);
    first_page(); q.limit=1;
    assert(obs_snapshot_read(&s,&q,10000,true,&page)==OBS_SNAP_INVALID);
    first_page(); q.cursor_present=true; q.instance=19; q.generation=1; q.offset=20;
    assert(obs_snapshot_read(&s,&q,10000,true,&page)==OBS_SNAP_INVALID);
    q.offset=UINT32_MAX;
    assert(obs_snapshot_read(&s,&q,10000,true,&page)==OBS_SNAP_INVALID);
    q.offset=1; q.generation=0;
    assert(obs_snapshot_read(&s,&q,10000,true,&page)==OBS_SNAP_INVALID);
    first_page(); assert(obs_snapshot_read(&s,&q,9999,true,&page)==OBS_SNAP_CLOCK);
    assert(obs_snapshot_invalidate(&s,1,9999)==OBS_SNAP_CLOCK);
    assert(obs_snapshot_read(&s,&q,10000,true,&page)==OBS_SNAP_CLOCK);
    assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_CLOCK);
    setup(1); s.generation=UINT64_MAX;
    assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_OVERFLOW && !s.snapshot.ready);
}
static void projection(void)
{
    setup(2);
    p.rows[1].decision=(struct obs_decision){.status=OBS_DEC_INSUFFICIENT,.reason=OBS_DEC_R_COMPARISON,
        .comparison_reasons=OBS_CMP_TARGET_RF};
    p.rows[1].candidate_frequency=0; p.rows[1].evaluation_ms=9000;
    p.rows[1].validity_ms=2000;
    assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_OK);
    assert(obs_snapshot_read(&s,&q,10999,true,&page)==OBS_SNAP_OK);
    assert(page.validity_ms==1000 && page.rows[0].row_id==1);
    assert(!page.rows[0].comparison_known && !page.rows[0].candidate_frequency &&
        !page.rows[0].delta_x4 && page.rows[0].comparison_reasons==OBS_CMP_TARGET_RF);
    assert(page.rows[1].comparison_known && page.rows[1].delta_x4==32);
    assert(obs_snapshot_read(&s,&q,11000,true,&page)==OBS_SNAP_EXPIRED); empty_output();
}
static void contradictions(void)
{
    setup(1); assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_OK);
    p.rows[0].decision.reason=OBS_DEC_R_DISABLED;
    assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_INVALID);
    assert(obs_snapshot_read(&s,&q,10000,true,&page)==OBS_SNAP_UNAVAILABLE);
    empty_output();
    setup(1);
    p.rows[0].decision.status=OBS_DEC_STAY;
    p.rows[0].decision.reason=OBS_DEC_R_MARGIN;
    assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_INVALID);
    setup(1);
    p.rows[0].decision=(struct obs_decision){.status=OBS_DEC_INSUFFICIENT,
        .reason=OBS_DEC_R_COMPARISON};
    p.rows[0].candidate_frequency=0;
    assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_INVALID);
    setup(1);
    p.rows[0].decision=(struct obs_decision){.status=OBS_DEC_NO_CANDIDATE,
        .reason=OBS_DEC_R_NO_CANDIDATE,.comparison_reasons=OBS_CMP_COVERAGE};
    p.rows[0].candidate_frequency=0;
    assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_INVALID);
    p.rows[0].decision.comparison_reasons=0;
    assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_OK);
    setup(1);
    p.rows[0].decision=(struct obs_decision){.status=OBS_DEC_OBSERVE,
        .reason=OBS_DEC_R_UNPAIRED,.candidate_id=8,.delta_x4=20,.pairs=3,.sustained_ms=4000};
    assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_OK);
    p.rows[0].decision.reason=OBS_DEC_R_DWELL;
    assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_INVALID);
    p.rows[0].decision=(struct obs_decision){.status=OBS_DEC_STAY,
        .reason=OBS_DEC_R_MARGIN,.candidate_id=8,.delta_x4=31};
    assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_OK);
    p.rows[0].decision.delta_x4=32;
    assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_INVALID);
}
static void invalidate_fence(void)
{
    setup(1); assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_OK);
    assert(obs_snapshot_invalidate(&s,1,10001)==OBS_SNAP_OK);
    p.now_ms=10002;
    assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_RETRY);
    assert(obs_snapshot_read(&s,&q,10002,true,&page)==OBS_SNAP_UNAVAILABLE);
    empty_output();
    p.context_generation=2;
    /* Old evaluation may not be relabeled into a new generation. */
    assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_INVALID);
    p.rows[0].evaluation_ms=10002;
    assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_INVALID);
    p.rows[0].context_generation=2;
    assert(obs_snapshot_publish(&s,&p)==OBS_SNAP_OK);
    assert(obs_snapshot_read(&s,&q,10002,true,&page)==OBS_SNAP_OK);
}

int main(void)
{
    pagination(); puts("PASS immutable pagination, default/max page, 1000 read no-ops");
    generations(); puts("PASS publication generation, instance mismatch, expiry and invalidation");
    fail_closed(); puts("PASS authorization gate, incomplete/overflow/duplicate/invalid publication, empty complete");
    requests(); puts("PASS strict typed requests, bounds, clock and generation exhaustion");
    projection(); puts("PASS projected ordinal-only identity, unknown evidence and minimum row validity");
    contradictions(); puts("PASS contradictory decision reason/state rejected");
    invalidate_fence(); puts("PASS invalidation fence prevents old publication resurrection");
    printf("snapshot_store_bytes=%zu page_bytes=%zu producer_bytes=%zu\n",sizeof(s),sizeof(page),sizeof(p));
    return 0;
}

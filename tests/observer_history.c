/* SPDX-License-Identifier: GPL-2.0-only */
#include "../observer/history.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct obs_history h;
static struct obs_input sample(uint64_t now, uint64_t id, int32_t dbm)
{
    struct obs_context c = {
        .session=1, .client=2, .lifecycle=3, .epoch=4,
        .receiver={5,6,2462}, .target={5,6,2462},
        .settled=true, .associated=true, .local_scope=true
    };
    return (struct obs_input){
        .observed=c,.current=c,.source=OBS_UPLINK_AVG,
        .now_ms=now,.collected_ms=now,.collection_ttl_ms=3000,
        .present=true,.collection_time_present=true,.signal_present=true,
        .uplink_dbm=dbm,.rf_ms=now,.rf_ttl_ms=30000,.rf_id=id,
        .rf_time_present=id!=0,.replay_verified=id!=0
    };
}
static void start(void)
{
    memset(&h,0,sizeof(h));
    assert(obs_history_begin(&h,1,1,0)==OBS_H_OK);
}
static struct obs_history_summary read_sample(struct obs_input x, uint64_t now)
{
    struct obs_history_key k={.context=x.current,.source=x.source};
    struct obs_history_summary s;
    assert(obs_history_read(&h,h.generation,&k,now,&s)==OBS_H_OK);
    return s;
}
static void cached(void)
{
    struct obs_input x;
    struct obs_history_summary s;
    start();
    for(uint64_t i=1;i<=1000;i++){
        x=sample(i,0,-72);
        assert(obs_history_ingest(&h,1,i,&x)==OBS_H_COLLECTION_ONLY);
        assert(obs_history_ingest(&h,1,i,&x)==OBS_H_DUPLICATE);
    }
    x=sample(1000,0,-72);
    s=read_sample(x,1000);
    assert(s.collection_total==1000 && s.rf_total==0 && !s.rf_count);
    assert(s.collection_fresh && !s.median_known && !s.range_known && !s.trend_known);
    assert(s.collected_signal_x2==-144);
    s=read_sample(x,4000);
    assert(!s.collection_fresh && !s.rf_count);
    assert(h.last_now==1000); /* read never advances clock */
}
static void positive(void)
{
    struct obs_input x;
    struct obs_history_summary s;
    start();
    x=sample(1000,1,-80); assert(obs_history_ingest(&h,1,1,&x)==OBS_H_OK);
    x=sample(2000,2,-70); assert(obs_history_ingest(&h,1,2,&x)==OBS_H_OK);
    s=read_sample(x,2000);
    assert(s.rf_count==2 && s.median_x4==-300 && s.range_x2==20 && !s.trend_known);
    x=sample(3000,3,-60); assert(obs_history_ingest(&h,1,3,&x)==OBS_H_OK);
    s=read_sample(x,3000);
    assert(s.rf_count==3 && s.rf_total==3 && s.collection_total==3);
    assert(s.median_known && s.median_x4==-280 && s.range_x2==40);
    assert(s.trend_known && s.delta_x2==40 && s.span_ms==2000 && s.max_gap_ms==1000);
    x.now_ms=4000; x.collected_ms=4000;
    assert(obs_history_ingest(&h,1,4,&x)==OBS_H_DUPLICATE);
    s=read_sample(x,4000);
    assert(s.rf_total==3 && s.collection_total==4 && s.span_ms==2000);
    x=sample(5000,2,-30);
    assert(obs_history_ingest(&h,1,5,&x)==OBS_H_OUT_OF_ORDER);
    assert(read_sample(x,5000).rf_total==3);
    x=sample(6000,4,-55); x.rf_ms=3000;
    assert(obs_history_ingest(&h,1,6,&x)==OBS_H_OUT_OF_ORDER);
    assert(read_sample(x,6000).rf_total==3);
    x=sample(7000,4,-55);
    assert(obs_history_ingest(&h,1,7,&x)==OBS_H_OK);
    assert(read_sample(x,7000).rf_count==4);
}
static void bounded(void)
{
    struct obs_input x;
    struct obs_history_summary s;
    start();
    for(uint64_t i=1;i<=12;i++){
        x=sample(i*1000,i,-70);
        assert(obs_history_ingest(&h,1,i,&x)==OBS_H_OK);
    }
    x=sample(13000,1,-30);
    assert(obs_history_ingest(&h,1,13,&x)==OBS_H_OUT_OF_ORDER);
    s=read_sample(x,13000);
    assert(s.rf_total==12 && s.rf_count==8 && s.span_ms==7000);
    x=sample(23000,13,-60);
    assert(obs_history_ingest(&h,1,14,&x)==OBS_H_OK);
    assert(read_sample(x,23000).rf_count==1); /* >10s gap */
    s=read_sample(x,53000);
    assert(!s.rf_count && !s.median_known && !s.trend_known);
    x=sample(53000,12,-60);
    assert(obs_history_ingest(&h,1,15,&x)==OBS_H_OUT_OF_ORDER);
    assert(!read_sample(x,53000).rf_count);
}
static void resets(void)
{
    struct obs_input x;
    struct obs_history_summary s;
    struct obs_history_key k;
    start();
    x=sample(1000,1,-80); assert(obs_history_ingest(&h,1,1,&x)==OBS_H_OK);
    k=(struct obs_history_key){.context=x.current,.source=x.source};
    x=sample(2000,2,-70); x.observed.lifecycle=99;
    assert(obs_history_ingest(&h,1,2,&x)==OBS_H_INVALID);
    s=read_sample(x,2000);
    assert(!s.rf_count && !s.collection_fresh && s.rf_total==1);
    x=sample(3000,1,-80); x.rf_ms=1000;
    assert(obs_history_ingest(&h,1,3,&x)==OBS_H_DUPLICATE);
    assert(!read_sample(x,3000).rf_count);
    assert(obs_history_begin(&h,1,2,3000)==OBS_H_OK);
    assert(obs_history_read(&h,1,&k,3000,&s)==OBS_H_GENERATION);
    assert(obs_history_read(&h,2,&k,3000,&s)==OBS_H_NOT_FOUND);
    x=sample(4000,1,-72);
    x.current.lifecycle=x.observed.lifecycle=100;
    assert(obs_history_ingest(&h,1,1,&x)==OBS_H_GENERATION);
    assert(obs_history_ingest(&h,2,1,&x)==OBS_H_OK);
    assert(obs_history_ingest(&h,2,2,&(struct obs_input){
        .current=x.current,.source=x.source,.now_ms=3999})==OBS_H_CLOCK);
    assert(h.used==0 && h.clock_blocked);
    assert(obs_history_begin(&h,1,3,5000)==OBS_H_CLOCK);
    assert(obs_history_begin(&h,2,3,0)==OBS_H_OK);
    x=sample(1,1,-72);
    x.current.session=x.observed.session=2;
    assert(obs_history_ingest(&h,3,1,&x)==OBS_H_OK);
}
static void capacity(void)
{
    struct obs_input x;
    struct obs_history_summary s;
    start();
    for(unsigned int i=0;i<OBS_HISTORY_SLOTS;i++){
        x=sample(1000,1,-72);
        x.current.client=x.observed.client=(uint64_t)i+1;
        assert(obs_history_ingest(&h,1,1,&x)==OBS_H_OK);
    }
    x=sample(1001,1,-72);
    x.current.client=x.observed.client=OBS_HISTORY_SLOTS+1u;
    assert(obs_history_ingest(&h,1,1,&x)==OBS_H_FULL);
    assert(h.used==OBS_HISTORY_SLOTS && h.rejected_capacity==1);
    x.current.client=x.observed.client=1;
    s=read_sample(x,1001);
    assert(s.rf_count==1 && s.rf_total==1);
    h.slots[0].collection_total=UINT64_MAX;
    h.slots[0].rf_total=UINT64_MAX;
    x=sample(2000,2,-70); x.current.client=x.observed.client=1;
    assert(obs_history_ingest(&h,1,2,&x)==OBS_H_OK);
    s=read_sample(x,2000);
    assert(s.collection_total==UINT64_MAX && s.rf_total==UINT64_MAX);
    assert(obs_history_begin(&h,1,2,2000)==OBS_H_OK && h.used==0);
}
static void contradictions(void)
{
    struct obs_input x;
    struct obs_history_summary s;
    struct obs_history_key k;
    start();
    x=sample(1000,1,-80);
    assert(obs_history_ingest(&h,1,1,&x)==OBS_H_OK);
    x.now_ms=2000; x.collected_ms=2000;
    assert(obs_history_ingest(&h,1,2,&x)==OBS_H_DUPLICATE);
    assert(read_sample(x,2000).collection_total==2);
    /* The same RF ID cannot describe a different RF value or time. */
    x.now_ms=3000; x.collected_ms=3000; x.uplink_dbm=-30;
    assert(obs_history_ingest(&h,1,3,&x)==OBS_H_INVALID);
    s=read_sample(x,3000);
    assert(s.collection_total==2 && !s.collection_fresh && !s.rf_count);
    assert(s.fault==OBS_H_FAULT_RF_CONFLICT);
    x=sample(4000,2,-70);
    assert(obs_history_ingest(&h,1,4,&x)==OBS_H_OK);
    assert(read_sample(x,4000).rf_count==1);
    x.now_ms=5000; x.collected_ms=5000; x.rf_ms=4500;
    assert(obs_history_ingest(&h,1,5,&x)==OBS_H_INVALID);
    assert(!read_sample(x,5000).rf_count);

    start();
    x=sample(1000,1,-80);
    assert(obs_history_ingest(&h,1,1,&x)==OBS_H_OK);
    k=(struct obs_history_key){.context=x.current,.source=x.source};
    x=sample(2000,1,-60);
    x.current.lifecycle=x.observed.lifecycle=99;
    assert(obs_history_ingest(&h,1,1,&x)==OBS_H_GENERATION);
    assert(obs_history_read(&h,1,&k,2000,&s)==OBS_H_GENERATION);
    assert(!s.rf_count);
    assert(obs_history_begin(&h,1,2,2000)==OBS_H_OK);
    assert(obs_history_ingest(&h,2,1,&x)==OBS_H_OK);
    k=(struct obs_history_key){.context=x.current,.source=x.source};
    x.now_ms=3000; x.current.associated=false;
    assert(obs_history_ingest(&h,2,2,&x)==OBS_H_GENERATION);
    assert(obs_history_read(&h,2,&k,3000,&s)==OBS_H_GENERATION);

    start();
    x=sample(1000,1,-80);
    assert(obs_history_ingest(&h,1,1,&x)==OBS_H_OK);
    k=(struct obs_history_key){.context=x.current,.source=x.source};
    x=sample(2000,1,-60);
    x.current.client=x.observed.client=44;
    x.current.receiver.generation=x.observed.receiver.generation=77;
    x.current.target.generation=x.observed.target.generation=77;
    assert(obs_history_ingest(&h,1,1,&x)==OBS_H_GENERATION);
    assert(obs_history_read(&h,1,&k,2000,&s)==OBS_H_GENERATION);
}

static struct obs_input beacon(uint64_t now, uint64_t id, uint16_t rcpi)
{
    struct obs_input x=sample(now,id,-70);
    x.source=OBS_DOWNLINK_BEACON;
    x.signal_present=false;
    x.rcpi_present=x.rsni_present=true;
    x.rcpi=rcpi; x.rsni=40; x.compatible_report=true;
    x.current.target=x.observed.target=(struct obs_ap){7,9,5745};
    return x;
}
static void interleaved(void)
{
    struct obs_input up, down, event;
    struct obs_history_summary s;
    start();
    up=sample(1000,1,-80);
    assert(obs_history_ingest(&h,1,1,&up)==OBS_H_OK);
    down=beacon(1000,1,100);
    assert(obs_history_ingest(&h,1,1,&down)==OBS_H_OK);
    event=sample(1000,1,-50); event.source=OBS_UPLINK_EVENT;
    assert(obs_history_ingest(&h,1,1,&event)==OBS_H_OK);
    assert(h.used==3);
    assert(read_sample(up,1000).median_x4==-320);
    assert(read_sample(down,1000).median_x4==-240);
    assert(read_sample(event,1000).median_x4==-200);
    down.now_ms=2000; down.collected_ms=2000; down.rsni=42;
    assert(obs_history_ingest(&h,1,2,&down)==OBS_H_INVALID);
    s=read_sample(down,2000);
    assert(s.fault==OBS_H_FAULT_RF_CONFLICT && !s.rf_count);
    assert(read_sample(up,2000).rf_count==1);
    assert(read_sample(event,2000).rf_count==1);
    up=sample(3000,2,-70);
    assert(obs_history_ingest(&h,1,2,&up)==OBS_H_OK);
    up=sample(4000,3,-30);
    assert(obs_history_ingest(&h,1,1,&up)==OBS_H_OUT_OF_ORDER);
    s=read_sample(up,4000);
    assert(s.collection_total==2 && s.rf_total==2 && s.collected_signal_x2==-140);
    up=sample(5000,1,-40);
    assert(obs_history_ingest(&h,1,3,&up)==OBS_H_OUT_OF_ORDER);
    s=read_sample(up,5000);
    assert(s.collection_total==2 && s.rf_total==2 && s.collected_signal_x2==-140);
    /* A target AP later observed as a receiver must have the same context. */
    up=sample(6000,1,-70);
    up.current.client=up.observed.client=77;
    up.current.receiver=up.observed.receiver=(struct obs_ap){7,10,5745};
    up.current.target=up.observed.target=up.current.receiver;
    assert(obs_history_ingest(&h,1,1,&up)==OBS_H_GENERATION);
    assert(h.context_blocked && !h.used);
}

static void expiry_suffix(void)
{
    struct obs_input x;
    struct obs_history_summary s;
    start();
    x=sample(1000,1,-80); x.rf_ttl_ms=UINT64_MAX;
    assert(obs_history_ingest(&h,1,1,&x)==OBS_H_OK);
    assert(h.slots[0].points[0].ttl_ms==OBS_HISTORY_WINDOW_MS);
    x=sample(2000,2,-70); x.rf_ttl_ms=1500;
    assert(obs_history_ingest(&h,1,2,&x)==OBS_H_OK);
    x=sample(3000,3,-60);
    assert(obs_history_ingest(&h,1,3,&x)==OBS_H_OK);
    s=read_sample(x,3499); assert(s.rf_count==3 && s.trend_known);
    s=read_sample(x,3500); assert(s.rf_count==1 && !s.trend_known && s.median_x4==-240);
    x=sample(4000,4,-50);
    assert(obs_history_ingest(&h,1,4,&x)==OBS_H_OK);
    s=read_sample(x,4000); assert(s.rf_count==2 && s.span_ms==1000);
    s=read_sample(x,UINT64_MAX);
    assert(!s.rf_count && !s.collection_fresh && !s.trend_known);
    assert(h.last_now==4000);
}

static void capture_contradictions(void)
{
    struct obs_input x;
    struct obs_history_summary s;
    start();
    x=sample(1000,1,-80);
    assert(obs_history_ingest(&h,1,1,&x)==OBS_H_OK);
    x.now_ms=1500;
    assert(obs_history_ingest(&h,1,1,&x)==OBS_H_DUPLICATE);
    assert(read_sample(x,1500).collection_total==1);
    x.uplink_dbm=-30;
    assert(obs_history_ingest(&h,1,1,&x)==OBS_H_INVALID);
    s=read_sample(x,1500);
    assert(!s.collection_fresh && !s.rf_count && s.collection_total==1);
    assert(s.fault==OBS_H_FAULT_CAPTURE_CONFLICT);
    x.uplink_dbm=-80;
    assert(obs_history_ingest(&h,1,1,&x)==OBS_H_DUPLICATE);
    assert(!read_sample(x,1500).collection_fresh);
    x=sample(2000,2,-70);
    assert(obs_history_ingest(&h,1,2,&x)==OBS_H_OK);
    x.now_ms=2500; x.possible_repeat=true;
    assert(obs_history_ingest(&h,1,2,&x)==OBS_H_INVALID);
    assert(!read_sample(x,2500).rf_count);
    x=sample(3000,3,-60);
    assert(obs_history_ingest(&h,1,3,&x)==OBS_H_OK);
    x=sample(4000,4,-60);
    assert(obs_history_ingest(&h,1,3,&x)==OBS_H_INVALID);
    assert(!read_sample(x,4000).rf_count);
}

int main(void)
{
    cached(); puts("PASS 1000 distinct collections and duplicate reads, zero verified RF");
    positive(); puts("PASS distinct RF, median/range/trend and replay ordering");
    bounded(); puts("PASS bounded ring, evicted-ID watermark, gap and expiry");
    resets(); puts("PASS invalidation, generation and clock rollback recovery");
    capacity(); puts("PASS admission cap, existing stream retained, counter saturation");
    contradictions(); puts("PASS RF identity contradiction and unannounced context transition controls");
    interleaved(); puts("PASS interleaved source/target streams and cross-role AP identity");
    expiry_suffix(); puts("PASS per-point TTL, contiguous suffix and UINT64_MAX read");
    capture_contradictions(); puts("PASS contradictory reused capture identity cannot retain valid evidence");
    printf("history_bytes=%zu slot_bytes=%zu point_bytes=%zu\n",
        sizeof(h),sizeof(h.slots[0]),sizeof(h.slots[0].points[0]));
    assert(sizeof(h)<=OBS_HISTORY_BUDGET);
    return 0;
}

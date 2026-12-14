/* SPDX-License-Identifier: GPL-2.0-only */
#include "../observer/r24_input.h"
#include "../observer/history.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct obs_r24_binding binding(void)
{
    struct obs_context ctx = {
        .session=1, .client=2, .lifecycle=3, .epoch=4,
        .receiver={5, 6, 2462}, .target={5, 6, 2462},
        .settled=true, .associated=true, .local_scope=true
    };
    return (struct obs_r24_binding){
        .captured=ctx, .current=ctx, .captured_ms=900, .capture_id=1, .capture_bound=true,
        .captured_legacy_epoch=0, .current_legacy_epoch=0, .legacy_epochs_bound=true,
        .receiver_bssid={2,0,0,0,0,1}, .target_bssid={2,0,0,0,0,1}
    };
}

static void uplink(void)
{
    struct obs_r24_binding b = binding();
    struct usteer_uplink_sample s = {0};
    struct obs_normalized n;
    assert(obs_r24_uplink(&s, &b, 1000, 3000).reasons == OBS_MISSING);
    usteer_uplink_record(&s, -92, true, 900);
    n = obs_r24_uplink(&s, &b, 1000, 3000);
    assert(n.source == OBS_UPLINK_AVG && n.descriptive && n.signal_dbm_x2 == -184);
    assert(n.rf_age == OBS_AGE_UNKNOWN && !n.independent_rf && !n.rf_id);
    assert(!obs_r24_uplink(&s, 0, 1000, 3000).descriptive);
    b.capture_bound=false;
    assert(!obs_r24_uplink(&s, &b, 1000, 3000).descriptive);
    b=binding(); b.capture_id=0;
    assert(!obs_r24_uplink(&s, &b, 1000, 3000).descriptive);
    b=binding(); b.captured.associated=false;
    assert(!obs_r24_uplink(&s, &b, 1000, 3000).descriptive);
    b=binding(); b.current.lifecycle++;
    assert(!obs_r24_uplink(&s, &b, 1000, 3000).descriptive);
    b=binding(); b.captured_ms++;
    assert(!obs_r24_uplink(&s, &b, 1000, 3000).descriptive);
    b=binding(); b.current.receiver.generation++;
    assert(!obs_r24_uplink(&s, &b, 1000, 3000).descriptive);
    b=binding();
    usteer_uplink_record(&s, -71, false, 900);
    n = obs_r24_uplink(&s, &b, 1000, 3000);
    assert(n.source == OBS_UPLINK_EVENT && n.descriptive && !n.independent_rf);
    assert(obs_r24_uplink(&s, &b, 3900, 3000).collection_age == OBS_AGE_STALE);
    usteer_uplink_clear(&s);
    assert(obs_r24_uplink(&s, &b, 1000, 3000).reasons == OBS_MISSING);
}

static void downlink(void)
{
    struct obs_r24_binding b = binding();
    struct usteer_telemetry_sample s = {0};
    struct obs_normalized n;
    assert(obs_r24_downlink(&s, MEAS_SOURCE_LINK, &b, 1000, 3000, true, 0).reasons == OBS_MISSING);
    s.present=true; s.received_ms=900; s.last_received_ms=900;
    s.rcpi=100; s.rsni=40; s.receiver_connected_at_receive=true;
    s.receiver_context=6; s.target_context=6; s.association_epoch=0;
    s.receiver_freq=2462; s.freq=2462;
    memcpy(s.receiver_bssid,b.receiver_bssid,6);
    memcpy(s.target_bssid,b.target_bssid,6);
    s.metadata.present=1u << REPORT_DIALOG_TOKEN;
    s.metadata.value[REPORT_DIALOG_TOKEN]=1;
    s.correlation.status=CORRELATION_COMPATIBLE;
    n=obs_r24_downlink(&s, MEAS_SOURCE_LINK, &b, 1000, 3000, true, 0);
    assert(n.descriptive && n.signal_dbm_x2 == -120 && n.rf_age == OBS_AGE_UNKNOWN);
    assert(!n.independent_rf && !n.rf_id);
    assert(b.captured.epoch!=s.association_epoch);
    b.legacy_epochs_bound=false;
    assert(!obs_r24_downlink(&s, MEAS_SOURCE_LINK, &b, 1000, 3000, true, 0).descriptive);
    b=binding(); b.captured_legacy_epoch=1;
    assert(!obs_r24_downlink(&s, MEAS_SOURCE_LINK, &b, 1000, 3000, true, 0).descriptive);
    b=binding(); b.current_legacy_epoch=1;
    assert(!obs_r24_downlink(&s, MEAS_SOURCE_LINK, &b, 1000, 3000, true, 0).descriptive);
    b=binding(); b.current.epoch++;
    assert(!obs_r24_downlink(&s, MEAS_SOURCE_LINK, &b, 1000, 3000, true, 0).descriptive);
    b=binding(); b.captured_legacy_epoch=b.current_legacy_epoch=19; s.association_epoch=19;
    assert(obs_r24_downlink(&s, MEAS_SOURCE_LINK, &b, 1000, 3000, true, 0).descriptive);
    b=binding(); s.association_epoch=0;
    puts("PASS r24 adapter legacy zero/nonzero epochs distinct from Observer epoch; both boundaries required");
    assert(!obs_r24_downlink(&s, MEAS_SOURCE_LINK, &b, 1000, 3000, false, 0).descriptive);
    assert(!obs_r24_downlink(&s, MEAS_SOURCE_LINK, &b, 1000, 3000, true, QUALITY_RECEIVER_CONTEXT).descriptive);
    s.correlation.status=CORRELATION_AMBIGUOUS;
    assert(!obs_r24_downlink(&s, MEAS_SOURCE_LINK, &b, 1000, 3000, true, 0).descriptive);
    s.correlation.status=CORRELATION_COMPATIBLE;
    s.metadata.malformed=true;
    assert(!obs_r24_downlink(&s, MEAS_SOURCE_LINK, &b, 1000, 3000, true, 0).descriptive);
    s.metadata.malformed=false;
    s.last_received_ms=3900; s.possible_repeat=true;
    n=obs_r24_downlink(&s, MEAS_SOURCE_LINK, &b, 3900, 3000, true, 0);
    assert(n.collection_age==OBS_AGE_STALE && !n.descriptive);
    s.possible_repeat=false; s.last_received_ms=900;
    s.association_invalidated=true;
    assert(!obs_r24_downlink(&s, MEAS_SOURCE_LINK, &b, 1000, 3000, true, 0).descriptive);
    s.association_invalidated=false; s.receiver_connected_at_receive=false;
    assert(!obs_r24_downlink(&s, MEAS_SOURCE_LINK, &b, 1000, 3000, true, 0).descriptive);
    s.receiver_connected_at_receive=true;
    b.current.lifecycle++;
    assert(!obs_r24_downlink(&s, MEAS_SOURCE_LINK, &b, 1000, 3000, true, 0).descriptive);
    b=binding(); s.receiver_bssid[5]=9;
    assert(!obs_r24_downlink(&s, MEAS_SOURCE_LINK, &b, 1000, 3000, true, 0).descriptive);
    memcpy(s.receiver_bssid,b.receiver_bssid,6);
    s.target_context=9; s.freq=5745; s.target_bssid[5]=2;
    b.captured.target=b.current.target=(struct obs_ap){7,9,5745};
    b.target_bssid[5]=2;
    s.metadata.present=(1u<<REPORT_OP_CLASS)|(1u<<REPORT_CHANNEL)|
        (1u<<REPORT_START_TIME)|(1u<<REPORT_DURATION)|(1u<<REPORT_MODE);
    s.metadata.value[REPORT_OP_CLASS]=124;
    s.metadata.value[REPORT_CHANNEL]=149;
    s.metadata.value[REPORT_START_TIME]=1;
    s.metadata.value[REPORT_DURATION]=10;
    n=obs_r24_downlink(&s, MEAS_SOURCE_BEACON, &b, 1000, 3000, true, 0);
    assert(n.descriptive && n.source==OBS_DOWNLINK_BEACON && !n.independent_rf);
    s.metadata.value[REPORT_CHANNEL]=153;
    assert(!obs_r24_downlink(&s, MEAS_SOURCE_BEACON, &b, 1000, 3000, true, 0).descriptive);
}

static void history_bridge(void)
{
    static struct obs_history h;
    struct obs_r24_binding b=binding();
    struct usteer_uplink_sample up={0};
    struct usteer_telemetry_sample down={0};
    struct obs_r24_observation o;
    struct obs_history_key k;
    struct obs_history_summary summary;
    assert(obs_history_begin(&h,1,1,0)==OBS_H_OK);
    for (uint64_t i=1;i<=1000;i++) {
        b.capture_id=i; b.captured_ms=900+i;
        usteer_uplink_record(&up,-72,true,b.captured_ms);
        o=obs_r24_uplink_observation(&up,&b,b.captured_ms+100,3000);
        assert(o.capture_id==i && !o.input.replay_verified &&
               !o.input.rf_time_present && !o.input.rf_id);
        assert(obs_history_ingest(&h,1,o.capture_id,&o.input)==OBS_H_COLLECTION_ONLY);
        assert(obs_history_ingest(&h,1,o.capture_id,&o.input)==OBS_H_DUPLICATE);
    }
    k=(struct obs_history_key){.context=b.current,.source=OBS_UPLINK_AVG};
    assert(obs_history_read(&h,1,&k,2000,&summary)==OBS_H_OK);
    assert(summary.collection_total==1000 && summary.rf_total==0 &&
           summary.collection_fresh && !summary.rf_count && !summary.trend_known);
    o=obs_r24_uplink_observation(&up,&b,4900,3000);
    assert(obs_history_ingest(&h,1,o.capture_id,&o.input)==OBS_H_INVALID);
    assert(obs_history_read(&h,1,&k,4900,&summary)==OBS_H_OK);
    assert(!summary.collection_fresh && summary.collection_total==1000);
    assert(obs_history_begin(&h,1,2,4900)==OBS_H_OK);
    b=binding(); b.captured_ms=4900;
    down.present=true; down.received_ms=4900; down.last_received_ms=4900;
    down.rcpi=100; down.rsni=40; down.receiver_connected_at_receive=true;
    down.receiver_context=6; down.target_context=6; down.association_epoch=0;
    down.receiver_freq=2462; down.freq=2462;
    memcpy(down.receiver_bssid,b.receiver_bssid,6);
    memcpy(down.target_bssid,b.target_bssid,6);
    down.metadata.present=1u << REPORT_DIALOG_TOKEN;
    down.metadata.value[REPORT_DIALOG_TOKEN]=1;
    down.correlation.status=CORRELATION_COMPATIBLE;
    o=obs_r24_downlink_observation(&down,MEAS_SOURCE_LINK,&b,5000,3000,true,0);
    assert(!o.input.replay_verified && !o.input.rf_time_present && !o.input.rf_id);
    assert(obs_history_ingest(&h,2,o.capture_id,&o.input)==OBS_H_COLLECTION_ONLY);
    k=(struct obs_history_key){.context=b.current,.source=OBS_DOWNLINK_LINK};
    down.possible_repeat=true; down.last_received_ms=5100;
    o=obs_r24_downlink_observation(&down,MEAS_SOURCE_LINK,&b,5100,3000,true,0);
    assert(o.input.collected_ms==4900);
    assert(obs_history_ingest(&h,2,o.capture_id,&o.input)==OBS_H_INVALID);
    assert(obs_history_read(&h,2,&k,5100,&summary)==OBS_H_OK);
    assert(!summary.collection_fresh && summary.collection_total==1 && !summary.rf_total);
    down.possible_repeat=false; down.received_ms=5200; down.last_received_ms=5200;
    b.captured_ms=5200; b.capture_id=2;
    o=obs_r24_downlink_observation(&down,MEAS_SOURCE_LINK,&b,5300,3000,true,0);
    assert(obs_history_ingest(&h,2,o.capture_id,&o.input)==OBS_H_COLLECTION_ONLY);
    assert(obs_history_read(&h,2,&k,5300,&summary)==OBS_H_OK);
    assert(summary.collection_fresh && summary.collection_total==2 &&
           !summary.rf_total && !summary.rf_count && !summary.trend_known);
}

int main(void)
{
    uplink();
    puts("PASS r24 uplink mapping, unbound/pre-association/lifecycle and TTL controls");
    downlink();
    puts("PASS r24 downlink mapping, real quality helper, context/repeat/heuristic controls");
    history_bridge();
    puts("PASS r24 adapter-to-history: 1000 bound collections, repeated reads, stale/repeat invalidation, zero RF credit");
    return 0;
}

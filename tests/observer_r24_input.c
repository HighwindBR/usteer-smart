/* SPDX-License-Identifier: GPL-2.0-only */
#include "../observer/r24_input.h"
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
        .captured=ctx, .current=ctx, .captured_ms=900, .capture_bound=true,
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
    s.receiver_context=6; s.target_context=6; s.association_epoch=4;
    s.receiver_freq=2462; s.freq=2462;
    memcpy(s.receiver_bssid,b.receiver_bssid,6);
    memcpy(s.target_bssid,b.target_bssid,6);
    s.metadata.present=1u << REPORT_DIALOG_TOKEN;
    s.metadata.value[REPORT_DIALOG_TOKEN]=1;
    s.correlation.status=CORRELATION_COMPATIBLE;
    n=obs_r24_downlink(&s, MEAS_SOURCE_LINK, &b, 1000, 3000, true, 0);
    assert(n.descriptive && n.signal_dbm_x2 == -120 && n.rf_age == OBS_AGE_UNKNOWN);
    assert(!n.independent_rf && !n.rf_id);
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

int main(void)
{
    uplink();
    puts("PASS r24 uplink mapping, unbound/pre-association/lifecycle and TTL controls");
    downlink();
    puts("PASS r24 downlink mapping, real quality helper, context/repeat/heuristic controls");
    return 0;
}

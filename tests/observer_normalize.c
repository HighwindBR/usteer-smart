/* SPDX-License-Identifier: GPL-2.0-only */
#include "../observer/normalize.h"
#include <assert.h>
#include <stdio.h>
#include <stdint.h>

static struct obs_input fixture(void)
{
    struct obs_context ctx = {
        .session = 1, .client = 2, .lifecycle = 3, .epoch = 1,
        .receiver = {4, 5, 2462}, .target = {4, 5, 2462},
        .settled = true, .associated = true, .local_scope = true
    };
    return (struct obs_input) {
        .observed = ctx, .current = ctx, .source = OBS_UPLINK_AVG,
        .now_ms = 1000, .collected_ms = 900, .collection_ttl_ms = 3000,
        .present = true, .collection_time_present = true,
        .signal_present = true, .uplink_dbm = -92
    };
}

static void positive_and_clocks(void)
{
    struct obs_input x = fixture();
    struct obs_normalized n = obs_normalize(&x);
    assert(n.descriptive && n.signal_known && n.signal_dbm_x2 == -184);
    assert(n.collection_age == OBS_AGE_FRESH && n.collection_age_ms == 100);
    assert(n.rf_age == OBS_AGE_UNKNOWN && !n.independent_rf && !n.rf_id);
    assert(n.reasons == OBS_RF_UNKNOWN);
    x.collected_ms = 0; x.now_ms = 0;
    assert(obs_normalize(&x).collection_age == OBS_AGE_FRESH);
    x.now_ms = 2999;
    assert(obs_normalize(&x).collection_age == OBS_AGE_FRESH);
    x.now_ms++;
    assert(obs_normalize(&x).collection_age == OBS_AGE_STALE);
    x.collected_ms = UINT64_MAX;
    assert(obs_normalize(&x).collection_age == OBS_AGE_INVALID);
    x.collected_ms = 0; x.now_ms = UINT64_MAX;
    assert(obs_normalize(&x).collection_age == OBS_AGE_STALE);
    x.collection_ttl_ms = 0;
    assert(obs_normalize(&x).collection_age == OBS_AGE_INVALID);
    x.collection_time_present = false;
    assert(obs_normalize(&x).collection_age == OBS_AGE_UNKNOWN);
    x = fixture(); x.source = OBS_UPLINK_EVENT;
    assert(obs_normalize(&x).reasons == OBS_RF_UNKNOWN);
    x.rf_id = 1; x.rf_time_present = true;
    assert(!obs_normalize(&x).independent_rf);
    assert(obs_normalize(&x).reasons & OBS_RF_INVALID);
    x.replay_verified = true; x.rf_ms = 850; x.rf_ttl_ms = 500;
    n = obs_normalize(&x);
    assert(n.independent_rf && n.rf_id == 1 && n.rf_age_ms == 150);
    x.possible_repeat = true;
    assert(!obs_normalize(&x).independent_rf);
    x.possible_repeat = false; x.now_ms = 1350;
    assert(obs_normalize(&x).rf_age == OBS_AGE_STALE);
    x.now_ms = 1000; x.rf_ms = 901;
    assert(obs_normalize(&x).rf_age == OBS_AGE_INVALID);
    x.rf_ms = 850; x.rf_id = 0;
    assert(!obs_normalize(&x).independent_rf);
}

static void identities(void)
{
    struct obs_input x;
    assert(obs_normalize(0).reasons == OBS_MISSING);
    x = fixture(); x.present = false;
    assert(obs_normalize(&x).reasons == OBS_MISSING);
#define BAD(member, value) do { x = fixture(); x.current.member = (value); \
    assert(obs_normalize(&x).reasons & OBS_CONTEXT); \
    assert(!obs_normalize(&x).descriptive); } while (0)
    BAD(session, 7); BAD(client, 7); BAD(lifecycle, 7); BAD(epoch, 7);
    BAD(receiver.id, 7); BAD(receiver.generation, 7);
    BAD(receiver.frequency_mhz, 2412); BAD(target.id, 7);
    BAD(target.generation, 7); BAD(target.frequency_mhz, 2412);
    BAD(settled, false); BAD(associated, false); BAD(local_scope, false);
#undef BAD
    x = fixture(); x.observed.epoch = x.current.epoch = 0;
    assert(obs_normalize(&x).reasons & OBS_CONTEXT);
    x = fixture(); x.observed.target.id = x.current.target.id = 9;
    assert(obs_normalize(&x).reasons & OBS_CONTEXT);
    x = fixture(); x.observed.receiver.frequency_mhz = x.current.receiver.frequency_mhz = 5975;
    x.observed.target.frequency_mhz = x.current.target.frequency_mhz = 5975;
    assert(obs_normalize(&x).reasons & OBS_FREQUENCY);
    x = fixture(); x.source = (enum obs_source)99;
    assert(obs_normalize(&x).reasons & OBS_SOURCE);
    x = fixture(); x.uplink_dbm = INT32_MIN;
    assert(obs_normalize(&x).reasons & OBS_SIGNAL);
    x.uplink_dbm = INT32_MAX;
    assert(obs_normalize(&x).reasons & OBS_SIGNAL);
    x.uplink_dbm = -92; x.signal_present = false;
    assert(!obs_normalize(&x).signal_known);
}

static void reports(void)
{
    struct obs_input x = fixture();
    struct obs_normalized n;
    x.source = OBS_DOWNLINK_BEACON; x.signal_present = false;
    x.observed.target = x.current.target = (struct obs_ap){6, 7, 5745};
    x.rcpi_present = x.rsni_present = true;
    x.rsni = 40; x.compatible_report = true;
    for (unsigned int i = 0; i <= 255; ++i) {
        x.rcpi = (uint16_t)i;
        n = obs_normalize(&x);
        assert(n.rcpi == i && n.rcpi_present);
        assert(n.signal_known == (i > 0 && i < 220));
        if (i == 0 || i == 220)
            assert(n.reasons & OBS_RCPI_CENSORED);
        if (i > 220)
            assert(n.reasons & OBS_SIGNAL);
        if (n.signal_known)
            assert(n.signal_dbm_x2 == (int32_t)i - 220);
        assert(!n.independent_rf);
    }
    x.rcpi = 100;
    assert(obs_normalize(&x).descriptive);
    for (unsigned int i = 0; i <= 255; ++i) {
        x.rsni = (uint16_t)i;
        n = obs_normalize(&x);
        assert(!!(n.reasons & OBS_RSNI_LIMITED) == (i == 0 || i >= 254));
    }
    x.rsni = 40; x.report_quality_flags = UINT32_MAX;
    assert(obs_normalize(&x).reasons & OBS_REPORT_LIMITED);
    x.report_quality_flags = 0; x.compatible_report = false;
    assert(obs_normalize(&x).reasons & OBS_REPORT_LIMITED);
    x.compatible_report = true; x.source = OBS_DOWNLINK_LINK;
    assert(obs_normalize(&x).reasons & OBS_CONTEXT);
    x.observed.target = x.current.target = x.current.receiver;
    assert(obs_normalize(&x).descriptive);
    x.replay_verified = true; x.rf_time_present = true;
    x.rf_ms = 850; x.rf_id = 11; x.rf_ttl_ms = 500;
    assert(obs_normalize(&x).independent_rf);
    x.rsni = 0;
    assert(!obs_normalize(&x).independent_rf);
}

/* A known numeric signal is retained for inspection, not asserted to
 * be a valid description of the current association when evidence is limited. */
static void quality_contract(void)
{
    struct obs_input x = fixture();
    struct obs_normalized n;
    x.rf_id = 42; x.rf_time_present = true;
    n = obs_normalize(&x);
    assert(n.rf_age == OBS_AGE_INVALID && !n.descriptive && !n.independent_rf);
    x = fixture(); x.replay_verified = true; x.rf_time_present = true;
    x.rf_id = 1; x.rf_ms = 850; x.rf_ttl_ms = 100;
    n = obs_normalize(&x);
    assert(n.signal_known && !n.descriptive && !n.independent_rf);
    assert(n.rf_age == OBS_AGE_STALE);
    x.rf_ttl_ms = 500;
    assert(obs_normalize(&x).independent_rf);
    x.report_quality_flags = 1u;
    assert(!obs_normalize(&x).independent_rf);
    x = fixture(); x.source = OBS_DOWNLINK_BEACON; x.signal_present = false;
    x.rcpi_present = x.rsni_present = true; x.rcpi = 100; x.rsni = 40;
    x.compatible_report = true;
    assert(obs_normalize(&x).descriptive);
    /* All quality bits (including unknown/future bits) retain raw numeric
     * evidence but may not mark it current descriptive evidence. */
    for (unsigned int i = 0; i < 32; ++i) {
        x.report_quality_flags = UINT32_C(1) << i;
        n = obs_normalize(&x);
        assert(n.signal_known && !n.descriptive && !n.independent_rf);
    }
    x.report_quality_flags = 0; x.rsni = 0;
    assert(!obs_normalize(&x).descriptive);
    x.rsni = 40; x.possible_repeat = true;
    assert(!obs_normalize(&x).descriptive);
    x.possible_repeat = false;
    assert(obs_normalize(&x).descriptive);
}

int main(void)
{
    positive_and_clocks();
    puts("PASS positive descriptive/synthetic RF and clock boundaries");
    identities();
    puts("PASS missing/context/lifecycle/source/frequency/signal controls");
    reports();
    quality_contract();
    puts("PASS strict descriptive quality and contradictory RF metadata controls");
    puts("PASS downlink direction and 256 RCPI + 256 RSNI octet controls");
    return 0;
}

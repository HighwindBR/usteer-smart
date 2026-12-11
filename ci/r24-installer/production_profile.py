#!/usr/bin/env python3
"""Offline semantic contract for the captured r24 first-pilot profile.

No UCI parsing, router connection, file writes, signing or deployment.
A future native UCI adapter must provide a single committed section and
verify raw backup bytes independently. Running this file runs unit tests.
"""
from copy import deepcopy
import unittest

UNCHANGED = {
    'local_mode': '1', 'assoc_steering': '0', 'probe_steering': '0',
    'load_kick_enabled': '0', 'min_snr': '0', 'min_connect_snr': '0',
    'initial_connect_delay': '0', 'roam_scan_snr': '0', 'roam_trigger_snr': '0',
}
CHANGED = {'aggressiveness': '1', 'band_steering_interval': '120000',
           'link_measurement_interval': '60000'}
ADDED = {'suppress_btm_query_replies': '1', 'target_measurement_enabled': '0',
         'load_balancing_threshold': '0'}
FORBIDDEN = {'aggressiveness_mac_list', 'node_up_script'}


def plan(original):
    """Return a separate expected mapping; never modify the input.

    Values are native adapter-normalized strings or lists of strings.
    Only the recorded original profile is accepted; drift needs review.
    This is not a proof of native UCI equivalence or runtime passivity.
    """
    if type(original) is not dict or any(type(k) is not str for k in original):
        raise ValueError('invalid options mapping')
    for v in original.values():
        if type(v) is not str and not (type(v) is list and all(type(x) is str for x in v)):
            raise ValueError('invalid option type')
    if (FORBIDDEN | ADDED.keys()) & original.keys():
        raise ValueError('unexpected original option or override')
    for k, v in (UNCHANGED | CHANGED).items():
        if original.get(k) != v:
            raise ValueError('original profile drift: ' + k)
    expected = deepcopy(original)
    expected.update(dict.fromkeys(CHANGED, '0'))
    expected.update(ADDED)
    return expected


def verify(original, observed):
    """Reject any extra, missing or changed option, including unrelated ones."""
    if type(observed) is not dict or observed != plan(original):
        raise ValueError('candidate profile differs from approved plan')
    return True


class ContractTests(unittest.TestCase):
    def setUp(self):
        self.original = UNCHANGED | CHANGED | {'debug_level': '2', 'other': ['a', 'b']}

    def test_exact_delta_and_original_immutable(self):
        before = deepcopy(self.original)
        expected = plan(self.original)
        self.assertEqual(set(k for k in expected if expected[k] != before.get(k)),
                         set(CHANGED) | set(ADDED))
        self.assertEqual(self.original, before)
        self.assertTrue(verify(self.original, expected))
        expected['other'].append('c')
        self.assertEqual(self.original, before)

    def test_drift_and_missing(self):
        for k in UNCHANGED | CHANGED:
            for mutated in (self.original | {k: 'unexpected'},
                            {x: v for x, v in self.original.items() if x != k}):
                with self.subTest(k=k), self.assertRaises(ValueError):
                    plan(mutated)

    def test_unexpected_existing_or_override(self):
        for k in set(ADDED) | FORBIDDEN:
            for v in ('', '0', []):
                with self.subTest(k=k, v=v), self.assertRaises(ValueError):
                    plan(self.original | {k: v})

    def test_wrong_types(self):
        for v in (None, True, 1, {'x': 'y'}, ['a', 1]):
            with self.subTest(v=v), self.assertRaises(ValueError):
                plan(self.original | {'other': v})

    def test_unapproved_candidate_diffs(self):
        expected = plan(self.original)
        for k in expected:
            for mutated in (expected | {k: 'unexpected'},
                            {x: v for x, v in expected.items() if x != k}):
                with self.subTest(k=k), self.assertRaises(ValueError):
                    verify(self.original, mutated)
        with self.assertRaises(ValueError):
            verify(self.original, expected | {'new': 'value'})


if __name__ == '__main__':
    unittest.main()

#!/usr/bin/env python3
"""Offline resource-budget arithmetic, not measurements or install permission.
All values are bytes, referenced to the same pre-stage snapshot.
Phase peaks are concurrent totals, not increments from the preceding phase.
RAM includes tmpfs growth plus other RAM growth; count each only once.
"""
import unittest

POOLS = ('overlay', 'tmp', 'ram')
PHASES = ('stage', 'migration', 'upgrade', 'observation', 'rollback')
FIELDS = ('overlay', 'tmp', 'other_ram')
LIMIT = (1 << 63) - 1


def values(mapping, keys, positive=False):
    if type(mapping) is not dict or set(mapping) != set(keys):
        raise ValueError('missing or unexpected budget fields')
    if any(type(v) is not int or not (int(positive) <= v <= LIMIT)
           for v in mapping.values()):
        raise ValueError('invalid byte quantity')
    return mapping


def evaluate(available, reserve, peaks):
    """Require all pools/phases and positive explicit reserves; fail closed.

    Overlay peak includes coexisting stage, backups, log, copy-up, DB writes.
    Tmp peak includes all tmpfs allocations attributable to the transaction.
    Other RAM excludes tmpfs. No credit for presumed cleanup/reclamation.
    Evidence provenance, freshness, UBIFS overhead and reserve policy must
    be checked separately; even PASS cannot authorize installation.
    """
    available = values(available, POOLS)
    reserve = values(reserve, POOLS, positive=True)
    if type(peaks) is not dict or set(peaks) != set(PHASES):
        raise ValueError('missing or unexpected transaction phase')
    margins = {}
    for phase in PHASES:
        p = values(peaks[phase], FIELDS)
        demand = {'overlay': p['overlay'], 'tmp': p['tmp'],
                  'ram': p['tmp'] + p['other_ram']}
        if any(v > LIMIT for v in demand.values()):
            raise ValueError('combined demand exceeds bound')
        margins[phase] = {k: available[k] - reserve[k] - demand[k] for k in POOLS}
    return {'arithmetic': 'PASS' if all(v >= 0 for p in margins.values() for v in p.values()) else 'BLOCKED',
            'margins_bytes': margins, 'installation_authorized': False}


class BudgetTests(unittest.TestCase):
    def setUp(self):
        self.available = dict.fromkeys(POOLS, 1000)
        self.reserve = dict.fromkeys(POOLS, 100)
        self.peaks = {p: {'overlay': 200, 'tmp': 300, 'other_ram': 100} for p in PHASES}

    def test_positive_never_authorizes(self):
        r = evaluate(self.available, self.reserve, self.peaks)
        self.assertEqual(r['arithmetic'], 'PASS')
        self.assertIs(r['installation_authorized'], False)
        self.assertEqual(r['margins_bytes']['upgrade']['ram'], 500)

    def test_each_pool_in_each_phase(self):
        for phase in PHASES:
            for field in FIELDS:
                peaks = {p: dict(v) for p, v in self.peaks.items()}
                peaks[phase][field] = 901
                with self.subTest(phase=phase, field=field):
                    self.assertEqual(evaluate(self.available, self.reserve, peaks)['arithmetic'], 'BLOCKED')

    def test_tmp_and_ram_not_interchangeable(self):
        self.peaks['rollback'].update(tmp=600, other_ram=400)
        r = evaluate(self.available, self.reserve, self.peaks)
        self.assertEqual(r['arithmetic'], 'BLOCKED')
        self.assertEqual(r['margins_bytes']['rollback']['tmp'], 300)
        self.assertEqual(r['margins_bytes']['rollback']['ram'], -100)

    def test_exact_boundary(self):
        self.peaks['upgrade'].update(overlay=900, tmp=800, other_ram=100)
        self.assertEqual(evaluate(self.available, self.reserve, self.peaks)['arithmetic'], 'PASS')
        self.peaks['upgrade']['overlay'] += 1
        self.assertEqual(evaluate(self.available, self.reserve, self.peaks)['arithmetic'], 'BLOCKED')

    def test_missing_or_malformed(self):
        for bad in (None, True, -1, 1.5, '100', LIMIT + 1):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                evaluate(self.available | {'overlay': bad}, self.reserve, self.peaks)
        with self.assertRaises(ValueError):
            evaluate(self.available, self.reserve | {'ram': 0}, self.peaks)
        with self.assertRaises(ValueError):
            evaluate(self.available, self.reserve, {p: v for p, v in self.peaks.items() if p != 'rollback'})
        with self.assertRaises(ValueError):
            evaluate(self.available, self.reserve, self.peaks | {'stage': {'overlay': 1, 'tmp': 2}})
        with self.assertRaises(ValueError):
            evaluate(self.available, self.reserve, self.peaks | {'stage': {'overlay': 1, 'tmp': LIMIT, 'other_ram': 1}})


if __name__ == '__main__':
    unittest.main()

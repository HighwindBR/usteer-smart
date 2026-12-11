#!/usr/bin/env python3
"""Offline world contract, first-pilot scope only; no APK or target access.

Pins must come from independently verified inputs and the approved solver.
This validates a constraint delta, not APK provenance or solver behavior.
"""
import base64
import re
import unittest

PREFIX = 'usteer-ng><Q1'
RELATED = re.compile(r'^!?usteer-ng(?=$|[<>=~@])')
REQUIRED = {'usteer', 'luci-app-usteer'}


def pin_value(pin):
    if not isinstance(pin, str) or not pin.startswith(PREFIX):
        raise ValueError('invalid content pin')
    encoded = pin[len(PREFIX):]
    try:
        raw = base64.b64decode(encoded, validate=True)
    except ValueError as exc:
        raise ValueError('invalid content pin encoding') from exc
    if len(raw) != 20 or base64.b64encode(raw).decode('ascii') != encoded:
        raise ValueError('invalid content pin identity')
    return pin


def constraints(world):
    if type(world) is not bytes or not world or len(world) > 1024 * 1024:
        raise ValueError('invalid world bytes')
    lines = world.decode('ascii').split('\n')
    if lines[-1] == '':
        lines.pop()
    if not lines or any(not line or any(not 33 <= ord(c) <= 126 for c in line)
                        for line in lines):
        raise ValueError('invalid constraint line')
    if len(lines) != len(set(lines)):
        raise ValueError('duplicate constraint')
    return frozenset(lines)


def expected_upgrade(original, old_pin, new_pin):
    old_pin, new_pin = pin_value(old_pin), pin_value(new_pin)
    if old_pin == new_pin:
        raise ValueError('identical content pins')
    before = constraints(original)
    if not REQUIRED <= before or {x for x in before if RELATED.match(x)} != {old_pin}:
        raise ValueError('original world drift or ambiguous usteer pin')
    return (before - {old_pin}) | {new_pin}


def verify_upgrade(original, observed, old_pin, new_pin):
    if constraints(observed) != expected_upgrade(original, old_pin, new_pin):
        raise ValueError('candidate world differs from approved constraint delta')
    return True


def verify_restored(original, observed, old_pin, new_pin):
    expected_upgrade(original, old_pin, new_pin)
    if type(observed) is not bytes or observed != original:
        raise ValueError('original world bytes not restored')
    return True


class ContractTests(unittest.TestCase):
    def setUp(self):
        self.old = PREFIX + base64.b64encode(b'a' * 20).decode('ascii')
        self.new = PREFIX + base64.b64encode(b'b' * 20).decode('ascii')
        self.original = ('usteer\nluci-app-usteer\nlibc\n' + self.old + '\n').encode()
        self.candidate = self.original.replace(self.old.encode(), self.new.encode())

    def test_upgrade_only_pin_and_order_independent(self):
        self.assertTrue(verify_upgrade(self.original, self.candidate, self.old, self.new))
        reordered = b'\n'.join(reversed(self.candidate.splitlines())) + b'\n'
        self.assertTrue(verify_upgrade(self.original, reordered, self.old, self.new))

    def test_candidate_drift(self):
        for altered in (self.original, self.candidate + b'other\n',
                        self.candidate.replace(b'libc\n', b'libc=1\n'),
                        self.candidate.replace(b'usteer\n', b'', 1),
                        self.candidate.replace(b'luci-app-usteer\n', b'')):
            with self.subTest(altered=altered), self.assertRaises(ValueError):
                verify_upgrade(self.original, altered, self.old, self.new)

    def test_original_drift(self):
        for altered in (self.original + b'usteer-ng>=1\n',
                        self.original + b'!usteer-ng\n',
                        self.original + self.old.encode() + b'\n',
                        self.candidate, self.original + b'\n'):
            with self.subTest(altered=altered), self.assertRaises(ValueError):
                expected_upgrade(altered, self.old, self.new)

    def test_malformed_or_equal_pins(self):
        for pin in (self.old, PREFIX + 'garbage', PREFIX + 'AAAA', 'usteer-ng=1'):
            with self.subTest(pin=pin), self.assertRaises(ValueError):
                expected_upgrade(self.original, self.old, pin)

    def test_rollback_requires_original_bytes(self):
        self.assertTrue(verify_restored(self.original, self.original, self.old, self.new))
        reordered = b'\n'.join(reversed(self.original.splitlines())) + b'\n'
        for altered in (reordered, self.original.rstrip(b'\n'), self.candidate):
            with self.subTest(altered=altered), self.assertRaises(ValueError):
                verify_restored(self.original, altered, self.old, self.new)


if __name__ == '__main__':
    unittest.main()

#!/usr/bin/env python3
"""Pure transition contract for the first production pilot; no I/O or authority.
The actual caller must prove facts, hold a transaction lock and persist the
journal BEFORE any mutation. This model cannot attest to those conditions.
"""
from dataclasses import dataclass, replace
import unittest

@dataclass(frozen=True)
class Journal:
    state: str = 'ORIGINAL_STAGED'
    boot: str = ''
    deadline: int = 0


def transition(j, event, *, boot, now, proof=False, duration=None):
    """Return the next checkpoint or refuse; no system actions.

    proof stands for event-specific evidence, not an operator-controlled flag
    in a future CLI. A verified watchdog/approval is required before arm;
    verification after mutation is required before advancing. Dead-worker
    evidence is required for reconcile/failed on in-flight states.
    """
    if type(j) is not Journal or not isinstance(boot, str) or not boot or type(now) is not int or now < 0:
        raise ValueError('invalid observation')
    if proof is not True:
        raise ValueError('event-specific evidence missing')
    if event != 'arm' and duration is not None:
        raise ValueError('unexpected duration')
    fresh = j.boot == boot and now < j.deadline
    same_boot = j.boot == boot
    state = j.state
    if state == 'ORIGINAL_STAGED' and event == 'arm':
        if type(duration) is not int or not 30 <= duration <= 3600:
            raise ValueError('invalid deadline')
        return Journal('ARMED', boot, now + duration)
    if event == 'failed' and state in {'ARMED','MIGRATION_INFLIGHT','PROFILE_READY','UPGRADE_INFLIGHT','CANDIDATE_READY','RECOVERING','RECOVERY_INFLIGHT','RECOVERY_APK_DONE'}:
        return replace(j, state='NEEDS_LOCAL_RECOVERY')
    if event == 'reconcile':
        # Only after worker exclusion; no automatic replay of uncertain work.
        if state in {'MIGRATION_INFLIGHT','UPGRADE_INFLIGHT','RECOVERY_INFLIGHT'}:
            return replace(j, state='NEEDS_LOCAL_RECOVERY')
        if not fresh and state in {'ARMED','PROFILE_READY'}:
            return replace(j, state='NEEDS_LOCAL_RECOVERY')
        if not fresh and state == 'CANDIDATE_READY':
            return replace(j, state='RECOVERING', boot=boot)
    if state == 'CANDIDATE_READY' and event == 'rollback':
        return replace(j, state='RECOVERING', boot=boot)
    fresh_steps = {('ARMED','begin_migration'):'MIGRATION_INFLIGHT',
                   ('PROFILE_READY','begin_upgrade'):'UPGRADE_INFLIGHT',
                   ('CANDIDATE_READY','confirm'):'CONFIRMED'}
    completed_steps = {('MIGRATION_INFLIGHT','migration_done'):'PROFILE_READY',
                       ('UPGRADE_INFLIGHT','upgrade_done'):'CANDIDATE_READY',
                       ('RECOVERY_INFLIGHT','recovery_apk_done'):'RECOVERY_APK_DONE'}
    if fresh and (state,event) in fresh_steps:
        return replace(j, state=fresh_steps[state,event])
    if same_boot and (state,event) in completed_steps:
        return replace(j, state=completed_steps[state,event])
    if state == 'RECOVERING' and event == 'begin_recovery':
        return replace(j, state='RECOVERY_INFLIGHT', boot=boot)
    if state == 'RECOVERY_APK_DONE' and event == 'recovered':
        return replace(j, state='RECOVERED')
    raise ValueError('transition refused')


class Tests(unittest.TestCase):
    def step(self,j,event,now=100,boot='A',**kw):
        return transition(j,event,boot=boot,now=now,proof=True,**kw)
    def armed(self):
        return self.step(Journal(),'arm',duration=60)
    def candidate(self):
        j=self.armed()
        for event in ('begin_migration','migration_done','begin_upgrade','upgrade_done'):
            j=self.step(j,event)
        return j
    def test_success(self):
        j=self.candidate()
        self.assertEqual(self.step(j,'confirm').state,'CONFIRMED')
    def test_expiry_and_reboot(self):
        j=self.candidate()
        for now,boot in ((160,'A'),(100,'B')):
            with self.assertRaises(ValueError): self.step(j,'confirm',now,boot)
            self.assertEqual(self.step(j,'reconcile',now,boot).state,'RECOVERING')
        with self.assertRaises(ValueError): self.step(j,'reconcile')
    def test_no_bypass(self):
        for event in ('begin_upgrade','confirm','migration_done','rollback'):
            with self.assertRaises(ValueError): self.step(self.armed(),event)
        with self.assertRaises(ValueError): self.step(self.armed(),'begin_migration',160)
        with self.assertRaises(ValueError): transition(Journal(),'arm',boot='A',now=100,duration=60)
    def test_uncertain_no_replay(self):
        for state in ('MIGRATION_INFLIGHT','UPGRADE_INFLIGHT','RECOVERY_INFLIGHT'):
            for boot in ('A','B'):
                j=self.step(Journal(state,'A',160),'reconcile',boot=boot)
                self.assertEqual(j.state,'NEEDS_LOCAL_RECOVERY')
                for event in ('begin_migration','begin_upgrade','begin_recovery','confirm','recovered'):
                    with self.assertRaises(ValueError): self.step(j,event)
    def test_profile_expiry(self):
        j=self.step(self.step(self.armed(),'begin_migration'),'migration_done',now=160)
        self.assertEqual(j.state,'PROFILE_READY')
        with self.assertRaises(ValueError): self.step(j,'begin_upgrade',160)
        self.assertEqual(self.step(j,'reconcile',160).state,'NEEDS_LOCAL_RECOVERY')
    def test_known_recovery(self):
        j=self.step(self.candidate(),'rollback')
        for e in ('begin_recovery','recovery_apk_done','recovered'):
            j=self.step(j,e)
        self.assertEqual(j.state,'RECOVERED')
        with self.assertRaises(ValueError): self.step(j,'confirm')
    def test_no_cross_boot_completion(self):
        for state,e in (('MIGRATION_INFLIGHT','migration_done'),('UPGRADE_INFLIGHT','upgrade_done'),('RECOVERY_INFLIGHT','recovery_apk_done')):
            with self.assertRaises(ValueError): self.step(Journal(state,'A',160),e,boot='B')
    def test_terminal_exclusion(self):
        for state in ('CONFIRMED','RECOVERED','NEEDS_LOCAL_RECOVERY'):
            for e in ('arm','begin_migration','begin_upgrade','rollback','reconcile','confirm','begin_recovery','recovered'):
                with self.assertRaises(ValueError): self.step(Journal(state,'A',160),e,**({'duration':60} if e=='arm' else {}))

if __name__ == '__main__': unittest.main()

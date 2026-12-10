"""Pure fake lifecycle/ledger tests. No WinDLL or process creation.

python -B test_job_lifecycle.py
python -B test_job_lifecycle.py --legacy-source SNAPSHOT --red-only
"""
import argparse
import ast
import ctypes
from pathlib import Path
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import cli_acceptance as acceptance


class LifecycleTests(unittest.TestCase):
    def ledger(self,images=None):
        images={22:{'pid':22,'image':'mock/conhost.exe'}} if images is None else images
        def observe(pid):
            value=images[pid]
            if isinstance(value,Exception):raise value
            return value
        record={}
        ledger=acceptance.JobIdentityLedger(11,'mock/bgs-scene.exe','mock/conhost.exe',record,observe)
        ledger.pre_resume([11],{'total_processes':1,'active_processes':1})
        return ledger,record

    def test_late_new_identified_then_disappears(self):
        ledger,record=self.ledger()
        ledger.event(6,11,'running');ledger.event(6,22,'running')
        ledger.event(7,11,'running');ledger.event(7,22,'running');ledger.event(4,None,'running')
        ledger.post_exit([],{'total_processes':2,'active_processes':1},[])
        ledger.finish({'total_processes':2,'active_processes':0},True)
        self.assertTrue(record['lifecycle_identity_complete'])
        self.assertEqual(record['post_exit_raw_job_pids'],[])
        self.assertEqual(record['remaining_job_images'],[])
        self.assertEqual(record['identified_job_companions'][0]['pid'],22)

    def test_missing_new_or_identity_cannot_be_excused_by_zero(self):
        for missing in ('new','identity'):
            with self.subTest(missing=missing):
                ledger,record=self.ledger({22:AssertionError('PID vanished; never identified')})
                if missing=='identity':ledger.event(6,22,'running')
                ledger.event(4,None,'cleanup')
                with self.assertRaises(AssertionError):ledger.finish({'total_processes':2,'active_processes':0},True)
                self.assertFalse(record['lifecycle_identity_complete'])

    def test_non_atomic_postexit_active1_pid0_final0_is_valid(self):
        ledger,record=self.ledger();ledger.event(6,22,'running')
        failure={'pid':22,'image':None,'status':'unavailable','error':'disappeared after actual identification'}
        ledger.post_exit([] ,{'total_processes':2,'active_processes':1},[failure])
        ledger.event(4,None,'cleanup');ledger.finish({'total_processes':2,'active_processes':0},True)
        self.assertEqual(record['remaining_job_images'],[failure])

    def test_unknown_image_extra_hosts_count_and_duplicate_pid_fail(self):
        for reason in ('unknown','two-hosts','unexplained-total','duplicate'):
            with self.subTest(reason=reason):
                images={22:{'pid':22,'image':'mock/python.exe' if reason=='unknown' else 'mock/conhost.exe'},
                        23:{'pid':23,'image':'mock/conhost.exe'}}
                ledger,record=self.ledger(images);ledger.event(6,22,'running')
                if reason=='two-hosts':ledger.event(6,23,'running')
                if reason=='duplicate':ledger.event(6,22,'running')
                ledger.event(4,None,'cleanup')
                total=3 if reason in ('two-hosts','unexplained-total','duplicate') else 2
                with self.assertRaises(AssertionError):ledger.finish({'total_processes':total,'active_processes':0},True)

    def test_root_only_and_early_zero_fact(self):
        ledger,record=self.ledger({});ledger.event(6,11,'running');ledger.event(7,11,'running')
        ledger.event(4,None,'running')
        self.assertTrue(ledger.zero)
        ledger.finish({'total_processes':1,'active_processes':0},True)
        self.assertEqual(record['terminal_zero_fact']['phase'],'running')
        self.assertEqual(sum(e['message']==4 for e in record['job_events']),1)

    def test_basename_authority_and_failed_query_are_retained(self):
        identity={'pid':22,'image':None,'basename':'conhost.exe','query_error':5,
                  'authority':'Toolhelp image basename for this Job PID only; full path unavailable'}
        ledger,record=self.ledger({22:identity});ledger.event(6,22,'running');ledger.event(4,None,'cleanup')
        ledger.finish({'total_processes':2,'active_processes':0},True)
        self.assertIsNone(record['identified_job_companions'][0]['identity']['image'])
        self.assertEqual(record['identity_query_failures'][0]['winerror'],5)

    def test_terminal_zero_active0_and_root_completion_are_required(self):
        for zero,active,complete in ((False,0,True),(True,1,True),(True,0,False)):
            ledger,record=self.ledger({})
            if zero:ledger.event(4,None,'cleanup')
            with self.assertRaises(AssertionError):ledger.finish({'total_processes':1,'active_processes':active},complete)

    def test_retained_query_handle_is_closed_by_call_owner_not_observer(self):
        from test_job_observation import Kernel,winerror
        kernel=Kernel();handles=[]
        with patch.object(ctypes,'get_last_error',lambda:kernel.error,create=True),\
             patch.object(ctypes,'WinError',winerror,create=True):
            observed=acceptance.observe_owned_job_image(kernel,kernel.pid,handles)
        self.assertEqual(observed['image'],'mock-system-image')
        self.assertEqual(handles,[101]);self.assertEqual(kernel.closed,[])
        for handle in handles:kernel.CloseHandle(handle)
        self.assertEqual(kernel.closed,[101])


class LegacyRed(unittest.TestCase):
    source=None
    def test_live_identity_is_lost_by_old_postexit_guard(self):
        # Fake trace: NEW root -> NEW companion with actual live identity ->
        # root/companion EXIT -> postexit PID list empty -> total2/active0.
        live_history={22:{'pid':22,'image':'mock/conhost.exe'}}
        self.assertEqual(live_history[22]['image'],'mock/conhost.exe')
        tree=ast.parse(self.source.read_text(encoding='utf-8'))
        runner=next(n for n in tree.body if isinstance(n,ast.ClassDef) and n.name=='Runner')
        call=next(n for n in runner.body if isinstance(n,ast.FunctionDef) and n.name=='call')
        guards=[n for n in ast.walk(call) if isinstance(n,ast.Assert) and 'accounting.total_processes' in ast.unparse(n.test)]
        self.assertEqual(len(guards),1,'legacy cumulative count guard must be located')
        code=compile(ast.fix_missing_locations(ast.Module(body=guards,type_ignores=[])),str(self.source),'exec')
        try:exec(code,{'accounting':SimpleNamespace(total_processes=2,active_processes=0),
                       'record':{'remaining_job_images':[]}})
        except AssertionError:
            self.fail('old postexit-only count discarded an actually identified live companion after normal disappearance')


def main():
    p=argparse.ArgumentParser();p.add_argument('--legacy-source',type=Path);p.add_argument('--red-only',action='store_true');a=p.parse_args()
    if a.red_only:
        assert a.legacy_source;LegacyRed.source=a.legacy_source
        suite=unittest.defaultTestLoader.loadTestsFromTestCase(LegacyRed)
    else:suite=unittest.defaultTestLoader.loadTestsFromTestCase(LifecycleTests)
    return 0 if unittest.TextTestRunner(verbosity=2).run(suite).wasSuccessful() else 1


if __name__=='__main__':raise SystemExit(main())

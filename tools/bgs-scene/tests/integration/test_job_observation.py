"""Mock-only owned-Job image observation tests; never start another process.

Normal: python -B test_job_observation.py
Red proof: python -B test_job_observation.py --legacy-source SNAPSHOT --query-only
The legacy option executes only the extracted observation loop with fake APIs.
"""
import argparse
import ast
import ctypes
from ctypes import wintypes
import importlib.util
from pathlib import Path
from types import SimpleNamespace
import unittest
from unittest.mock import patch


def acceptance_module():
    path=Path(__file__).with_name('cli_acceptance.py')
    spec=importlib.util.spec_from_file_location('job_observation_acceptance',path)
    module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
    return module


MODULE=acceptance_module()
OBSERVE=None


def legacy_observer(path):
    tree=ast.parse(path.read_text(encoding='utf-8'),filename=str(path))
    runner=next(n for n in tree.body if isinstance(n,ast.ClassDef) and n.name=='Runner')
    method=next(n for n in runner.body if isinstance(n,ast.FunctionDef) and n.name=='call')
    loops=[n for n in ast.walk(method) if isinstance(n,ast.For) and isinstance(n.target,ast.Name)
           and n.target.id=='pid' and any(isinstance(c,ast.Call) and isinstance(c.func,ast.Attribute)
           and c.func.attr=='OpenProcess' for c in ast.walk(n))]
    assert len(loops)==1,'legacy observation loop must be unambiguous'
    context={'ctypes':ctypes,'wintypes':wintypes,'ProcessEntry':MODULE.ProcessEntry}
    code=compile(ast.fix_missing_locations(ast.Module(body=[loops[0]],type_ignores=[])),str(path),'exec')
    def observe(kernel,pid):
        values=dict(context,self=SimpleNamespace(kernel=kernel),pids=SimpleNamespace(pids=[pid],count=1),
                    record={'remaining_job_images':[]})
        exec(code,values)
        return values['record']['remaining_job_images'][0]
    return observe


def winerror(code):
    error=OSError('mock WinError '+str(code));error.winerror=code
    return error


class Kernel:
    """No WinDLL calls: every handle, PID and snapshot row is synthetic."""
    pid=173
    def __init__(self,*,open_error=None,query_error=None,rows=None,snapshot_error=None):
        self.open_error=open_error;self.query_error=query_error;self.snapshot_error=snapshot_error
        self.rows=[(self.pid,'conhost.exe')] if rows is None else rows
        self.error=0;self.closed=[];self.calls=[];self.at=0
    def OpenProcess(self,rights,inherit,pid):
        assert (rights,inherit,pid)==(0x1000,False,self.pid)
        self.calls.append('open');self.error=self.open_error or 0
        return 0 if self.open_error is not None else 101
    def QueryFullProcessImageNameW(self,handle,flags,text,size):
        assert handle==101 and flags==0
        self.calls.append('query');self.error=self.query_error or 0
        if self.query_error is not None:return False
        text.value='mock-system-image';size._obj.value=len(text.value)
        return True
    def CreateToolhelp32Snapshot(self,flags,pid):
        assert (flags,pid)==(2,0)
        self.calls.append('snapshot');self.error=self.snapshot_error or 0
        return wintypes.HANDLE(-1).value if self.snapshot_error is not None else 300
    def row(self,entry):
        if self.at==len(self.rows):self.error=18;return False
        entry._obj.pid,entry._obj.name=self.rows[self.at];self.error=0;return True
    def Process32FirstW(self,handle,entry):
        assert handle==300;self.calls.append('first');self.at=0
        return self.row(entry)
    def Process32NextW(self,handle,entry):
        assert handle==300;self.calls.append('next');self.at+=1
        return self.row(entry)
    def CloseHandle(self,handle):
        self.closed.append(handle);self.error=0 # Catch last-error reads after close.
        return True


class ObservationTests(unittest.TestCase):
    def observe(self,kernel):
        with patch.object(ctypes,'get_last_error',lambda:kernel.error,create=True),\
             patch.object(ctypes,'WinError',winerror,create=True):
            return OBSERVE(kernel,kernel.pid)

    def expected(self):
        return {'pid':Kernel.pid,'image':None,'basename':'conhost.exe','query_error':5,
                'authority':'Toolhelp image basename for this Job PID only; full path unavailable'}

    def test_open_denied_5_owned_conhost(self):
        kernel=Kernel(open_error=5)
        self.assertEqual(self.observe(kernel),self.expected())
        self.assertEqual(kernel.closed,[300])

    def test_query_denied_5_matches_open_denied(self):
        kernel=Kernel(query_error=5)
        try:actual=self.observe(kernel)
        except OSError as error:
            self.fail('Query denied5 must use the same owned-PID conhost fallback; '
                      'old logic raised WinError '+str(error.winerror))
        self.assertEqual(actual,self.expected())
        self.assertEqual(kernel.closed,[101,300])

    def test_success_closes_process_without_snapshot(self):
        kernel=Kernel()
        self.assertEqual(self.observe(kernel),{'pid':kernel.pid,'image':'mock-system-image'})
        self.assertEqual(kernel.closed,[101]);self.assertNotIn('snapshot',kernel.calls)

    def test_non5_never_falls_back(self):
        for entry in ('open','query'):
            for code in (6,87,299):
                with self.subTest(entry=entry,code=code):
                    kernel=Kernel(**{entry+'_error':code})
                    with self.assertRaises(OSError) as caught:self.observe(kernel)
                    self.assertEqual(caught.exception.winerror,code)
                    self.assertNotIn('snapshot',kernel.calls)
                    self.assertEqual(kernel.closed,[] if entry=='open' else [101])

    def test_unknown_basename_is_rejected_and_handles_closed(self):
        for entry in ('open','query'):
            for name in ('python.exe','conhost.exe.extra','not-conhost.exe','path/conhost.exe'):
                with self.subTest(entry=entry,name=name):
                    kernel=Kernel(**{entry+'_error':5},rows=[(Kernel.pid,name)])
                    with self.assertRaises(AssertionError):self.observe(kernel)
                    self.assertEqual(kernel.closed,[300] if entry=='open' else [101,300])

    def test_only_exact_job_pid_is_accepted(self):
        kernel=Kernel(query_error=5,rows=[(999,'python.exe'),(Kernel.pid,'conhost.exe')])
        self.assertEqual(self.observe(kernel),self.expected())
        self.assertEqual(kernel.closed,[101,300])

    def test_missing_or_disappeared_pid_fails_closed(self):
        for entry in ('open','query'):
            for rows in ([],[(999,'conhost.exe')]):
                with self.subTest(entry=entry,rows=rows):
                    kernel=Kernel(**{entry+'_error':5},rows=rows)
                    with self.assertRaises(AssertionError):self.observe(kernel)
                    self.assertEqual(kernel.closed,[300] if entry=='open' else [101,300])

    def test_snapshot_error_is_not_an_identity(self):
        for entry in ('open','query'):
            kernel=Kernel(**{entry+'_error':5},snapshot_error=87)
            with self.assertRaises(OSError) as caught:self.observe(kernel)
            self.assertEqual(caught.exception.winerror,87)
            self.assertEqual(kernel.closed,[] if entry=='open' else [101])


def main():
    global OBSERVE
    parser=argparse.ArgumentParser();parser.add_argument('--legacy-source',type=Path)
    parser.add_argument('--query-only',action='store_true');args=parser.parse_args()
    OBSERVE=legacy_observer(args.legacy_source) if args.legacy_source else MODULE.observe_owned_job_image
    names=['test_query_denied_5_matches_open_denied'] if args.query_only else unittest.defaultTestLoader.getTestCaseNames(ObservationTests)
    suite=unittest.TestSuite(ObservationTests(name) for name in names)
    result=unittest.TextTestRunner(verbosity=2).run(suite)
    return 0 if result.wasSuccessful() else 1


if __name__=='__main__':raise SystemExit(main())

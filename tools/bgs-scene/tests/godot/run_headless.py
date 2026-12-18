"""Execute staged headless tests. Godot may quit(0) even after a script exception."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys

import prepare_tests


def passed(suite, code, stdout, stderr):
    if code or any(marker in stream for stream in (stdout, stderr)
                   for marker in ('SCRIPT ERROR', 'SHADER ERROR', 'Parse Error')):
        return False
    if suite == 'emissive':
        return 'Emissive admission: PASS' in stdout.splitlines()
    for line in reversed(stdout.splitlines()):
        try:
            data = json.loads(line)
        except ValueError:
            continue
        if isinstance(data, dict) and 'failures' in data:
            return data['failures'] == [] and data.get('ok', True) is True
    return False


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--godot', type=Path, required=True)
    parser.add_argument('--owned-root', type=Path, required=True)
    parser.add_argument('--case-name', required=True)
    parser.add_argument('--suite', action='append', required=True,
                        choices=sorted(set(prepare_tests.SUITES) - {'legacy', 'worker_source'}))
    args = parser.parse_args()
    if not args.godot.is_absolute() or not args.godot.is_file():
        parser.error('explicit absolute Godot executable required')
    plan = prepare_tests.stage_tests(Path(__file__).resolve().parents[2], args.owned_root,
                                     args.case_name, 'filesystem' in args.suite, None, args.suite)
    env = dict(os.environ, **plan['child_environment_overrides'])
    env['TMPDIR'] = env['TEMP']
    env['HOME'] = env['USERPROFILE'] = str(Path(plan['case']) / 'child')
    for suite in args.suite:
        result = subprocess.run([str(args.godot), *plan['headless_suites'][suite]],
                                cwd=plan['case'], env=env, capture_output=True, timeout=120,
                                encoding='utf-8', errors='replace',
                                creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        if not passed(suite, result.returncode, result.stdout, result.stderr):
            print(result.stdout, result.stderr, sep='\n', file=sys.stderr)
            raise SystemExit(f'{suite}: headless test failed (Godot exit {result.returncode})')
        print(f'{suite}: PASS')


if __name__ == '__main__':
    main()

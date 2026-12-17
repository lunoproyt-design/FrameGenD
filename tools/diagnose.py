#!/usr/bin/env python3
"""Run FrameGen static preflight and, when available, an actual debug APK build."""
from pathlib import Path
import os, shutil, subprocess, sys, time
root = Path(__file__).resolve().parents[1]
log = root / 'framegen-diagnostic-build.log'
checker = subprocess.run([sys.executable, str(root/'tools/check_project.py')], cwd=root)
if checker.returncode:
    print('\nStatic preflight failed; build skipped.')
    sys.exit(checker.returncode)
cmd = None
if (root/'gradlew').is_file():
    cmd = [str(root/'gradlew'), ':app:assembleDebug', '--no-daemon', '--stacktrace']
elif shutil.which('gradle'):
    cmd = ['gradle', ':app:assembleDebug', '--no-daemon', '--stacktrace']
if cmd is None:
    print('\nBUILD NOT RUN: Gradle/gradlew not found. Install Gradle or run GitHub Actions.')
    print(f'Static report completed. Project: {root}')
    sys.exit(2)
with log.open('w', encoding='utf-8') as f:
    p = subprocess.Popen(cmd, cwd=root, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace')
    assert p.stdout is not None
    for line in p.stdout:
        print(line, end='')
        f.write(line); f.flush()
    code = p.wait()
apk = root/'app/build/outputs/apk/debug/app-debug.apk'
if code == 0 and apk.is_file() and apk.stat().st_size > 0:
    print(f'\nBUILD PASS: {apk} ({apk.stat().st_size} bytes)')
    sys.exit(0)
print(f'\nBUILD FAIL: exit={code}; full log: {log}')
sys.exit(code or 1)

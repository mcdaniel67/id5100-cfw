#!/usr/bin/env python3
"""Compose the proven debug platform and explicit-arm manual APRS PoC."""
from pathlib import Path
import hashlib
import os
import argparse
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--trigger',default='1.29-E00')
    ap.add_argument('--dynamic',action='store_true')
    ap.add_argument('--auto',action='store_true',
                    help='autonomous runner, driven from the proven tick hook')
    ap.add_argument('--scheduler-hook',action='store_true',
                    help='EXPERIMENTAL: also hook 0xFFF63E2A (hung 1.33; unproven)')
    args=ap.parse_args()
    trigger=args.trigger
    if len(trigger.encode('ascii')) != 8:
        raise SystemExit('trigger must be exactly 8 ASCII bytes')
    manifest = ROOT / ('work/legacy-patches/platform-aprs.toml' if args.dynamic else 'work/legacy-patches/platform-beacon.toml')
    manifest.parent.mkdir(parents=True, exist_ok=True)
    folder='build-auto' if args.auto else ('build-dynamic' if args.dynamic else 'build')
    subprocess.run([sys.executable, str(ROOT / 'tools/target/build_platform_hooks.py'),
                    '--image', str(ROOT / 'work/images/M_app.bin'),
                    '--syms', str(ROOT / 'target/platform/build-beacon/platform.syms'),
                    '--bin', str(ROOT / 'target/platform/build-beacon/platform.bin'),
                    '--trigger', trigger, '-o', str(manifest)], check=True)
    beacon = ROOT / f'target/beacon/{folder}/beacon.bin'
    hook = ROOT / f'target/beacon/{folder}/scheduler_hook.bin'
    if args.auto and not hook.is_file():
        raise SystemExit(f'missing {hook}: build the cave first with '
                         f'make -C target/beacon BUILD={folder} '
                         'EXTRA_CPPFLAGS="-DBEACON_DYNAMIC -DBEACON_AUTO" all')
    with manifest.open('a') as f:
        f.write(f'''
[[patch]]
image = "M_app"
at = "0xfffcdd00"
file = "{os.path.relpath(beacon, manifest.parent)}"
sha256 = "{hashlib.sha256(beacon.read_bytes()).hexdigest()}"
role = "cave-payload"
reason = "{'autonomous measured-fix runner' if args.auto else ('explicit-arm, operator-held PTT: fixed or validated RAM packet' if args.dynamic else 'explicit-arm, operator-held PTT: one fixed frame')}; state at 0x1C400"

[[patch]]
image = "M_app"
at = "0xfff001e8"
expect = "ff f2 45 1b"
replace = "ff fc dd 00"
role = "handler-vector"
reason = "TPU3 refill: gate on platform armed magic, otherwise stock ISR"
''')
        if args.auto and args.scheduler_hook:
            f.write(f'''
[[patch]]
image = "M_app"
at = "0xfff63e2a"
expect = "fd 75 df 05"
file = "{os.path.relpath(hook, manifest.parent)}"
sha256 = "{hashlib.sha256(hook.read_bytes()).hexdigest()}"
role = "code-hook"
displaced_in_payload = false
reason = "scheduler merge point: one autonomous runner step per main-loop pass, then replay bra.w fff82f43"
''')
    print(f'wrote {manifest}')


if __name__ == '__main__':
    main()

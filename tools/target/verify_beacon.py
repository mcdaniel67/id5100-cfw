#!/usr/bin/env python3
"""Check the combined build's fixed API, code/data layout and address budget."""
from pathlib import Path
import re
import argparse
import subprocess

ROOT = Path(__file__).resolve().parents[2]
PREFIX = Path.home() / 'rx/bin/rx-elf'
BUILD = ROOT / 'target/beacon/build'


def verify():
    ap=argparse.ArgumentParser()
    ap.add_argument('--build',default='build')
    ap.add_argument('--dynamic',action='store_true')
    ap.add_argument('--auto',action='store_true',
                    help='autonomous runner build: self-keying, armed by a held front-panel key')
    args=ap.parse_args()
    build=ROOT/'target/beacon'/args.build
    elf = build / 'beacon.elf'
    def run(suffix, *args):
        return subprocess.check_output([str(PREFIX) + suffix, *args, str(elf)], text=True)
    syms = {p[2]: int(p[0], 16) for line in run('-nm', '-n').splitlines()
            if len(p := line.split()) == 3}
    end = syms['__beacon_end']
    assert 0xfffcdd00 < end <= 0xffffb000
    data = (build / 'beacon.bin').read_bytes()
    assert len(data) == end - 0xfffcdd00
    for index, name in enumerate(('_beacon_isr_entry', '_beacon_tick_entry', '_beacon_reset_entry')):
        assert syms[name] == 0xfffcdd00 + 4 * index
    sections = run('-objdump', '-h')
    for name in ('.data', '.bss'):
        match = re.search(r'\s' + re.escape(name) + r'\s+([0-9a-f]+)', sections)
        assert match is None or int(match[1], 16) == 0
    text = run('-objdump', '-d', '--no-show-raw-insn')
    constants = set()
    for value in re.findall(r'#(-?0x[0-9a-f]+|-?\d+)\b', text):
        number = int(value, 0) & 0xffffffff
        if 0x1000 <= number < 0xfffff000 and not 0xfffcdd00 <= number < end:
            constants.add(number)
    allowed = {0x1c000, 0x1c400, 0x1c420, 0x1c440, 0x1c450, 0x4e49374f, 0x41505253,
               0x41504958,
               0x12422, 0x11fdd, 0x1400c, 0xe686, 0xe687, 0xacfc, 0x12429,
               0x10319, 0x1034b, 0xad09, 0x880c4, 0x88148, 0x881a8,
               0x8707a, 0xd529, 0xc2a4, 0xc2b4,
               0xfff2451b, 0xfff45941, 0xfff243bb, 0xfff246b5}
    if args.dynamic:
        allowed.update({0x1c300,0x1c480,0x1c500,0x1c680,0x13b8a,0x13b96,0x13909,0x13b7e,0x13b7f,
                        0x12046,0x12047,0x52554e31,0x35719,0x3571a,0xfff44506,0xfff1b65a,0xfff1b545,
                        0x13b80,0x13b81,0x504b5431,0x1c600,0x1c48c,0x1c4a9,
                        0x1c5fe,0x1c5ff,0x846c,0xea5f,0x7fffffff,0xffff8408})
    if args.auto:
        # Runner: one scheduler step per main-loop pass, self-keying when armed.
        allowed.update({0xfff82f43,   # displaced scheduler branch the runner stub replays
                        0x1c310,       # runner state (free pool, see beacon_run.c)
                        0x1c00c, 0x1c00d, 0x1c00e, 0x1c00f,   # pool spare[1]: module pointer
                        0x1d000,       # module region: baked status page
                        144390000,     # RUN_APRS_HZ: the channel the freq gate requires
                        200000000,     # operating_hz() plausibility ceiling (100..200 MHz)
                        100000000, 0xfa0a1f00,          # ...and its floor, folded to -floor
                        0xf764c890, 0xf764c958,         # -RUN_APRS_HZ and -(RUN_APRS_HZ-tol)
                        0x1c404,       # aprs_state.isr_count
                        0x1c410,       # aprs_state.active
                        0x1c706,       # struct aprs_packet.packed in the scratch buffer
                        0x8c030,       # DTMUTE register, read only
                        # aprs_packet.c limits and the held-key cap
                        0x1770, 0x989676, 0xffff})
    assert not constants - allowed, f'unreviewed constants: {constants - allowed}'
    for line in text.splitlines():
        m = re.match(r'\s*([0-9a-f]{8}):\s+(b\S*)\s+([0-9a-f]{8})\b', line)
        if m:
            assert 0xfffcdd00 <= int(m[3], 16) < end, line
    if args.auto:
        # The runner requests PTT itself, so the no-PTT-call invariant is
        # replaced by: the runner exists and only these self-keying addresses
        # appear. The armed/measured-fix gates are proven by the host tests.
        assert '_aprs_run_step' in syms and '_beacon_auto_tick' in syms, 'runner missing'
        # The platform tick stub 0xFFFCDD04 must route to the combined entry.
        stub = run('-objdump', '-d', '--start-address=0xfffcdd04', '--stop-address=0xfffcdd0c')
        assert 'fffcdd0c' in stub, f'tick stub does not reach the runner: {stub!r}'
        assert syms['_beacon_auto_tick'] == 0xfffcdd0c
        for name in ('_aprs_run_step',):
            assert 0xfffcdd00 <= syms[name] < end
    else:
        assert '0xfff44506' not in text, 'manual build must never request PTT'
    mode = 'autonomous runner, armed by key' if args.auto else 'no PTT calls'
    print(f'beacon verified: {len(data)} bytes; fixed API, own pool, reviewed constants; {mode}')


if __name__ == '__main__':
    verify()

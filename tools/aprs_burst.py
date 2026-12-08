#!/usr/bin/env python3
"""One bounded, owner-authorized APRS burst over RF, captured by the RTL-SDR.

  --mode staged   the validated RAM-staged packet (command 2): load the `aprs`
                  workshop module, configure, stage, swap to `aprstx`, transmit.
                  This is the only on-air mode (APRS-TX.md).
  --mode fixed    the compiled bench frame (command 1, 738 symbols). It carries
                  a hardcoded Seattle test vector and lands on APRS-IS under the
                  operator callsign, so it is DUMMY-LOAD ONLY and refuses
                  without --dummy-load.

Never retries, never loops, writes a unique receipt prefix, and refuses to run
over an existing capture. Requires the 1.31 build's RAM API record. With a
measured fix and no --no-fix, the staged packet carries the radio's own
position; with --no-fix manual --configured-from it carries a configured one,
labelled NOFIX.
"""
import argparse
import json
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import dbg

APRSCTL = [sys.executable, str(ROOT / 'tools/aprsctl.py')]
NM = str(Path.home() / 'rx/bin/rx-elf-nm')
RTL = str(ROOT / 'work/rtl-sdr/build/src/rtl_sdr')
ATEST = str(ROOT / 'work/direwolf/build/src/atest')
FIXED_EXPECTED = 'NI7O-9>AP5100,WIDE1-1:!4737.23N/12220.96W>NI7O'


def nm_symbols(elf):
    out = subprocess.check_output([NM, '-n', str(elf)], text=True)
    return {p[2]: int(p[0], 16) for line in out.splitlines() if len(p := line.split()) == 3}


def aprsctl(*args):
    result = subprocess.run(APRSCTL + list(args), text=True, capture_output=True)
    if result.returncode:
        raise RuntimeError(f'aprsctl {" ".join(args)} failed: {result.stderr.strip() or result.stdout.strip()}')
    start = result.stdout.find('{')          # configure also prints a digest line
    if start < 0:
        raise RuntimeError(f'aprsctl {" ".join(args)} printed no JSON: {result.stdout.strip()}')
    return json.loads(result.stdout[start:])


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--prefix', required=True, help='receipt/capture prefix under work/beacon')
    ap.add_argument('--mode', choices=('fixed', 'staged'), required=True,
                    help='staged = the validated live-position packet; fixed = the compiled test frame')
    ap.add_argument('--dummy-load', action='store_true',
                    help='required for --mode fixed: that frame publishes a hardcoded Seattle '
                         'position under the operator callsign, so it is dummy-load only')
    ap.add_argument('--source')
    ap.add_argument('--destination')
    ap.add_argument('--path', help='comma-separated path entries, or empty for none')
    ap.add_argument('--comment')
    ap.add_argument('--no-fix', choices=('off', 'manual'))
    ap.add_argument('--configured-from', type=Path)
    ap.add_argument('--stage-only', action='store_true', help='stage and stop; no transmit')
    args = ap.parse_args()

    if args.mode == 'fixed' and not args.dummy_load:
        raise SystemExit('--mode fixed transmits the compiled Seattle test vector on air; '
                         'attach a dummy load and pass --dummy-load, or use --mode staged')
    prefix = args.prefix
    capture = ROOT / f'work/beacon/{prefix}.u8'
    receipt_path = ROOT / f'work/beacon/{prefix}-result.json'
    if capture.exists() or receipt_path.exists():
        raise SystemExit('capture/receipt already exists; use a new prefix')
    owner = subprocess.run(['fuser', '/dev/ttyUSB0'], capture_output=True, text=True)
    if owner.returncode != 1:
        raise SystemExit('serial port occupied or ownership check failed: ' + owner.stdout + owner.stderr)

    class PortArgs:
        port = '/dev/serial/by-id/usb-RT_Systems_RTS05_Radio_Cable_RT63SY92-if00-port0'
        baud = 9600

    receipt = {
        'purpose': 'one owner-authorized on-air APRS burst; owner confirmed antenna, power and 144.390 FM',
        'mode': args.mode,
        'dummy_load': bool(args.dummy_load),
        'samples': [],
    }
    keyed_once = False
    loaded = False
    preflight_ok = False
    receiver = None
    port = dbg.open_port(PortArgs())
    try:
        version = dbg.peek(port, 0xfff00480, 8).decode()
        receipt['installed_version'] = version
        if version != '1.31-E00':
            raise RuntimeError(f'this driver needs the 1.31 build; radio reports {version}')
        api = dbg.peek(port, 0x1c450, 24)
        magic = int.from_bytes(api[0:4], 'big')
        rev = int.from_bytes(api[4:6], 'big')
        flags = int.from_bytes(api[6:8], 'big')
        pointers = [int.from_bytes(api[o:o + 4], 'big') for o in (8, 12, 16, 20)]
        receipt['api_record'] = {'magic': f'0x{magic:08x}', 'rev': rev, 'flags': flags,
                                 'pointers': [f'0x{p:08x}' for p in pointers]}
        if magic != 0x41504958 or rev != 1 or not flags & 1:
            raise RuntimeError('installed build publishes no staged-packet API record')
        if any(not 0xfffcdd00 <= p < 0xffffbf00 for p in pointers):
            raise RuntimeError('API record pointers are outside the cave')
        state = dbg.peek(port, 0x1c400, 32)
        if state[16] or state[28] or state[29]:
            raise RuntimeError('beacon active, faulted or mid-sequence')
        if dbg.peek(port, 0x12422, 1)[0] & 0x80:
            raise RuntimeError('radio is already transmitting')
        if dbg.peek(port, 0x1c440, 1) != b'\0':
            raise RuntimeError('a beacon command is already pending')
        preflight_ok = True

        if args.mode == 'staged':
            # aprsctl drives the same serial port, so hand it over first.
            port.close()
            port = None
            receipt['aprs_workshop_load'] = aprsctl('load')
            configure = ['configure']
            for name in ('source', 'destination', 'comment'):
                if (value := getattr(args, name)) is not None:
                    configure += [f'--{name}', value]
            if args.path is not None:
                configure += ['--path', args.path]
            for name in ('no_fix',):
                if (value := getattr(args, name)) is not None:
                    configure += [f'--{name.replace("_", "-")}', value]
            if args.configured_from is not None:
                configure += ['--configured-from', str(args.configured_from)]
            receipt['aprs_config'] = aprsctl(*configure)
            if not receipt['aprs_config']['may_beacon']:
                raise RuntimeError('configuration refuses to beacon: ' + receipt['aprs_config']['verdict'])
            staged = aprsctl('stage')
            receipt['aprs_stage'] = staged
            if not staged.get('staged'):
                raise RuntimeError('staging did not publish the packet')
            receipt['expected'] = {'symbols': staged['symbols'], 'frame_hex': staged['frame_hex'],
                                   'information': staged.get('information')}
            port = dbg.open_port(PortArgs())
            if dbg.peek(port, 0x13b8a, 12).hex() != staged['input_hex'][10:34]:
                raise RuntimeError('the live position container moved while staging')
            dbg.write_pool(port, dbg.MOD_PTR, bytes(4))   # unload the workshop module
            time.sleep(0.25)
        if args.stage_only:
            receipt['stopped_after_staging'] = True
            return

        syms = nm_symbols(ROOT / 'target/modules/build/aprstx.elf')
        image = (ROOT / 'target/modules/build/aprstx.bin').read_bytes()
        assert image[:4] == b'RMOD'
        if dbg.peek(port, dbg.MOD_PTR, 4) != bytes(4):
            raise RuntimeError('another RAM module is active')
        dbg.upload(port, image, dbg.MOD_LO)
        loaded = True
        dbg.write_pool(port, dbg.MOD_PTR, dbg.MOD_LO.to_bytes(4, 'big'))
        time.sleep(0.25)

        receiver_log = ROOT / f'work/beacon/{prefix}-receiver.log'
        receiver = subprocess.Popen(
            [RTL, '-f', '144400000', '-s', '240000', '-g', '0.9', '-n', '2400000', str(capture)],
            stdout=open(receiver_log, 'w'), stderr=subprocess.STDOUT)
        ready_deadline = time.monotonic() + 8
        while time.monotonic() < ready_deadline:
            if receiver.poll() is not None:
                raise RuntimeError('SDR exited before the test')
            if capture.exists() and capture.stat().st_size >= 262144:
                break
            time.sleep(0.1)
        else:
            raise RuntimeError('SDR did not start receiving; no transmission')
        receipt['sdr'] = {'center_hz': 144400000, 'channel_hz': 144390000, 'rate': 240000,
                          'gain_db': 0.9, 'receive_antenna': 'owner-connected long coax only',
                          'file': str(capture)}

        t0 = time.monotonic()

        def sample():
            raw = dbg.peek(port, 0x1c400, 32)
            entry = {'elapsed': round(time.monotonic() - t0, 4), 'raw': raw.hex(),
                     'symbols': int.from_bytes(raw[:4], 'big'),
                     'refills': int.from_bytes(raw[4:8], 'big'),
                     'active': raw[16], 'done': raw[17], 'draining': raw[19],
                     'tx_lost': raw[26], 'phase': raw[28], 'fault': raw[29]}
            receipt['samples'].append(entry)
            print(json.dumps(entry), flush=True)
            return entry

        sample()
        keyed_once = True
        dbg.write_pool(port, syms['_aprstx_cmd'], bytes([1 if args.mode == 'fixed' else 2]))
        deadline = time.monotonic() + 2.5
        hardware_read = False
        while time.monotonic() < deadline:
            current = sample()
            if current['active'] and not hardware_read:
                hardware_read = True
                receipt['hardware'] = [{
                    'elapsed': round(time.monotonic() - t0, 4),
                    'dac': dbg.peek(port, 0x880c0, 6).hex(),
                    'buffers': dbg.peek(port, 0xc2a4, 32).hex(),
                    'dma0': dbg.peek(port, 0x82000, 16).hex(),
                    'dma1': dbg.peek(port, 0x82200, 16).hex(),
                    'dma_control': dbg.peek(port, 0x82400, 16).hex(),
                    'tone_flags': dbg.peek(port, 0xad00, 16).hex(),
                    'audio_flags': dbg.peek(port, 0xe684, 8).hex(),
                    'dtmute': dbg.peek(port, 0x8c030, 1).hex()}]
            if dbg.peek(port, syms['_aprstx_phase'], 1)[0] in (5, 6):
                break
            time.sleep(0.025)
    finally:
        try:
            if keyed_once and port is not None:
                dbg.write_pool(port, syms['_aprstx_cmd'], b'\xff')
                time.sleep(0.2)
                dbg.write_pool(port, 0x1c440, b'\x00')
                receipt['tx_path'] = dbg.peek(port, 0x12422, 1).hex()
                receipt['steady_flag'] = dbg.peek(port, 0x65c, 1).hex()
                receipt['tone_id'] = dbg.peek(port, 0x10319, 1).hex()
                receipt['tpu3_tgra'] = dbg.peek(port, 0x88148, 2).hex()
                receipt['tpu8_tgra'] = dbg.peek(port, 0x881a8, 2).hex()
                receipt['module_phase'] = dbg.peek(port, syms['_aprstx_phase'], 1).hex()
                receipt['module_fault'] = dbg.peek(port, syms['_aprstx_fault'], 1).hex()
                receipt['module_mode'] = dbg.peek(port, syms['_aprstx_mode'], 1).hex()
                receipt['trace_count'] = dbg.peek(port, syms['_aprstx_trace_count'], 1)[0]
                receipt['trace'] = dbg.peek(port, syms['_aprstx_trace'], 192).hex()
                if int(receipt['tx_path'], 16) & 0x80:
                    raise RuntimeError('TX path still active: release PTT or power down')
            if loaded and port is not None:
                dbg.write_pool(port, dbg.MOD_PTR, bytes(4))
            if port is not None:
                receipt['ping_after'] = dbg.check(port.request('P', tries=1), 'p')
        finally:
            if port is not None:
                try:
                    port.close()
                except OSError:
                    pass
            if receiver is not None:
                try:
                    receiver.wait(timeout=15)
                except subprocess.TimeoutExpired:
                    receiver.terminate()
                    receiver.wait(timeout=5)
            if preflight_ok:
                receipt_path.write_text(json.dumps(receipt, indent=2) + '\n')
            print(json.dumps({k: v for k, v in receipt.items() if k != 'samples'}, indent=2), flush=True)


if __name__ == '__main__':
    main()

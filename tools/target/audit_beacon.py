#!/usr/bin/env python3
"""Independent image audit; run tools/unpack.py first (does not import patcher)."""
from pathlib import Path
import hashlib
import argparse
import json
import subprocess
import tempfile
import tomllib

ROOT = Path(__file__).resolve().parents[2]
MANIFEST = ROOT / 'work/legacy-patches/platform-beacon.toml'
UNPACKED = ROOT / 'work/patcher/platform-beacon-1.29-unpacked'
STOCK = ROOT / 'work/images'


def audit():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--dynamic',action='store_true')
    ap.add_argument('--version',help='artifact version suffix (default: 1.30 dynamic, 1.29 fixed)')
    args=ap.parse_args()
    manifest_path=ROOT/'work/legacy-patches/platform-aprs.toml' if args.dynamic else MANIFEST
    version=args.version or ('1.30' if args.dynamic else '1.29')
    unpacked=ROOT/f'work/patcher/platform-beacon-{version}-unpacked'
    manifest = tomllib.loads(manifest_path.read_text())
    originals = {p.name: p.read_bytes() for p in STOCK.glob('*_*.bin')
                 if p.name in {q.name for q in unpacked.glob('*_*.bin')}}
    expected = {name: bytearray(data) for name, data in originals.items()}
    for patch in manifest['patch']:
        address = int(patch['at'], 0)
        offset = (address & 0xffffff) - 0xf00000
        name = patch['image'] + '.bin'
        replacement = ((manifest_path.parent / patch['file']).read_bytes() if 'file' in patch
                       else bytes.fromhex(patch['replace']))
        if patch['role'] == 'cave-payload':
            replacement += b'\xff' * (-len(replacement) % 256)
        if 'expect' in patch:
            before = bytes.fromhex(patch['expect'])
            assert originals[name][offset:offset+len(before)] == before
        expected[name][offset:offset+len(replacement)] = replacement
    for name, data in expected.items():
        assert (unpacked / name).read_bytes() == data, f'unexpected difference: {name}'
        if name != 'M_app.bin':
            assert data == originals[name], f'changed other CPU/loader: {name}'
    stock = originals['M_app.bin']
    main = (unpacked / 'M_app.bin').read_bytes()
    assert main[0xfbf00:] == stock[0xfbf00:], 'protected tail differs'
    assert main[0x480:0x488] == (version+'-E00').encode()
    assert main[0x1e8:0x1ec] == bytes.fromhex('ff fc dd 00')
    nm = subprocess.check_output([str(Path.home()/'rx/bin/rx-elf-nm'),
                                  str(ROOT/'target/platform/build-beacon/platform.elf')], text=True)
    syms = {p[2]: int(p[0], 16) for line in nm.splitlines() if len(p := line.split()) == 3}
    # Decode actual unpacked instruction bytes independently of the builder.
    hooks = [(0xfff42c2a, '_dbg_entry'), (0xfff63250, '_plat_arm'),
             (0xfff63c4f, '_tick_entry'), (0xfff63d2d, '_tick_entry')]
    listings = []
    for address, symbol in hooks:
        lo, hi = address & ~3, (address + 7) & ~3
        image = main[lo-0xfff00000:hi-0xfff00000]
        cpu = b''.join(image[i:i+4][::-1] for i in range(0, len(image), 4))
        code = cpu[address-lo:address-lo+4]
        assert code[0] == 5
        target = address + int.from_bytes(code[1:], 'little', signed=True)
        assert target == syms[symbol], (hex(address), hex(target), symbol)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)/'hook.bin'
            path.write_bytes(code)
            listing = subprocess.check_output([str(Path.home()/'rx/bin/rx-elf-objdump'),
                '-D', '-b', 'binary', '-m', 'rx', f'--adjust-vma={address}', str(path)], text=True)
            assert 'bsr.a' in listing and f'0x{target:x}' in listing
            listings.append(f'0x{address:08x} bsr.a 0x{target:08x}')
    report = {'artifact': f'work/patcher/platform-beacon-{version}.exe',
              'sha256': hashlib.sha256((ROOT/f'work/patcher/platform-beacon-{version}.exe').read_bytes()).hexdigest(),
              'images_and_loaders_checked': sorted(originals),
              'protected_tail_identical_from': '0xFFFFBF00', 'hooks': listings,
              'installed_version_live': None, 'verdict': 'offline PASS; live version and bench pending'}
    output = ROOT/f'work/patcher/platform-beacon-{version}-audit.json'
    output.write_text(json.dumps(report, indent=2)+'\n')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    audit()

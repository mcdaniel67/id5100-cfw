#!/usr/bin/env python3
"""Live APRS packet workshop. load/status/configure/export never transmit."""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import time
import dbg
from aprs.reference import crc16_x25, frame_bits, nrzi_encode
from aprs.settings import configured_position
ROOT=Path(__file__).resolve().parents[1]
BUILD=ROOT/'target/modules/build'
VERDICTS=('ready','invalid position','GPS fix required','configured position mismatch',
          'invalid config','packet too large','snapshot changed')


def symbols():
    text=subprocess.check_output([str(Path.home()/'rx/bin/rx-elf-nm'),'-n',str(BUILD/'aprs.elf')],text=True)
    return {p[2]:int(p[0],16) for line in text.splitlines() if len(p:=line.split())==3}


def call(raw):
    name,_,ssid=raw.upper().partition('-')
    if not 1<=len(name)<=6 or not name.isascii() or not name.isalnum():
        raise ValueError('callsign must be 1-6 ASCII letters/digits, optionally -SSID')
    num=int(ssid) if ssid else 0
    if not 0<=num<=15: raise ValueError('SSID must be 0-15')
    return name.encode().ljust(7,b'\0')+bytes([num])


def packet_status(p,syms):
    dbg.write_pool(p,syms['_aprs_freeze'],b'\x01')
    try:
        config=dbg.peek(p,syms['_aprs_cfg'],61)
        inputs=dbg.peek(p,syms['_aprs_input_live'],29)
        data=dbg.peek(p,syms['_aprs_packet_live'],334)
        builds=int.from_bytes(dbg.peek(p,syms['_aprs_builds'],4),'big')
    finally:
        dbg.write_pool(p,syms['_aprs_freeze'],b'\0')
    size,count,verdict,manual=struct.unpack('>HHBB',data[:6])
    if size>128 or count>1600: raise ValueError('corrupt packet bounds')
    frame=data[6:6+size]; packed=data[134:134+(count+7)//8]
    info={'version':dbg.peek(p,0xfff00480,8).decode(), 'builds':builds,
          'verdict':VERDICTS[verdict] if verdict<len(VERDICTS) else f'unknown {verdict}',
          'manual':bool(manual), 'may_beacon':verdict==0, 'no_fix_policy':'manual' if config[60] else 'off',
          'input_hex':inputs.hex(), 'frame_hex':frame.hex(), 'symbols':count,
          'packed_hex':packed.hex(), 'transmits':False}
    if size:
        if size<18: raise ValueError('truncated AX.25 frame')
        assert int.from_bytes(frame[-2:],'little')==crc16_x25(frame[:-2]),'FCS mismatch'
        expected=nrzi_encode(frame_bits(frame,preamble_flags=40,tail_flags=3),initial=1)
        actual=[(packed[i//8]>>(i%8))&1 for i in range(count)]
        assert actual==expected,'radio NRZI/stuffing differs from model'
        offset=(2+config[57])*7+2
        info['information']=frame[offset:-2].decode('ascii')
        info['fcs_and_nrzi']='PASS'
    return info


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--port',default='/dev/serial/by-id/usb-RT_Systems_RTS05_Radio_Cable_RT63SY92-if00-port0')
    ap.add_argument('--baud',type=int)
    sub=ap.add_subparsers(dest='command',required=True)
    sub.add_parser('load'); sub.add_parser('status'); sub.add_parser('stage')
    cfg=sub.add_parser('configure')
    cfg.add_argument('--source'); cfg.add_argument('--destination'); cfg.add_argument('--path')
    cfg.add_argument('--comment'); cfg.add_argument('--symbol'); cfg.add_argument('--table')
    cfg.add_argument('--no-fix',choices=['off','manual'])
    cfg.add_argument('--configured-from',type=Path,help='owner-local ID-5100 ICF MY POSITION reference')
    exp=sub.add_parser('export'); exp.add_argument('output',type=Path)
    kiss=sub.add_parser('kiss'); kiss.add_argument('output',type=Path)
    args=ap.parse_args()
    owner=subprocess.run(['fuser',args.port],capture_output=True,text=True)
    if owner.returncode!=1: raise SystemExit('Serial port occupied or ownership check failed: '+owner.stdout+owner.stderr)
    syms=symbols(); image=(BUILD/'aprs.bin').read_bytes(); p=dbg.open_port(args)
    try:
        if args.command=='load':
            state=dbg.peek(p,0x1c400,32)
            if state[16] or dbg.peek(p,0x1c440,1)!=b'\0': raise ValueError('beacon active or armed')
            dbg.write_pool(p,dbg.MOD_PTR,bytes(4))
            dbg.upload(p,image,dbg.MOD_LO)
            dbg.write_pool(p,dbg.MOD_PTR,dbg.MOD_LO.to_bytes(4,'big'))
            time.sleep(.25)
        if dbg.peek(p,dbg.MOD_PTR,4)!=dbg.MOD_LO.to_bytes(4,'big') or dbg.peek(p,dbg.MOD_LO,16)!=image[:16]:
            raise ValueError('APRS module not loaded; run aprsctl.py load')
        if args.command=='configure':
            dbg.write_pool(p,syms['_aprs_freeze'],b'\1')
            try:
                raw=bytearray(dbg.peek(p,syms['_aprs_cfg'],61))
                for name,off in [('source',0),('destination',8)]:
                    if (value:=getattr(args,name)) is not None: raw[off:off+8]=call(value)
                if args.path is not None:
                    paths=args.path.split(',') if args.path else []
                    if len(paths)>2: raise ValueError('at most two path entries')
                    raw[16:32]=bytes(16); raw[57]=len(paths)
                    for i,value in enumerate(paths): raw[16+i*8:24+i*8]=call(value)
                if args.comment is not None:
                    comment=args.comment.encode('ascii')
                    if len(comment)>24 or any(v<32 or v>126 for v in comment): raise ValueError('comment: at most 24 printable ASCII characters')
                    raw[32:57]=comment.ljust(25,b'\0')
                for name,off in [('table',58),('symbol',59)]:
                    if (value:=getattr(args,name)) is not None:
                        if len(value)!=1 or not 33<=ord(value)<=126: raise ValueError('symbol/table: one printable character')
                        raw[off]=ord(value)
                if args.configured_from is not None:
                    record,digest=configured_position(args.configured_from)
                    live=dbg.peek(p,0x13b8a,12)
                    if record!=live: raise ValueError('backup MY POSITION differs from current position; manual policy remains unchanged')
                    dbg.write_pool(p,syms['_aprs_configured_valid'],b'\0')
                    dbg.write_pool(p,syms['_aprs_configured_record'],record)
                    dbg.write_pool(p,syms['_aprs_configured_valid'],b'\1')
                    print('configured reference SHA-256: '+digest)
                if args.no_fix is not None: raw[60]=int(args.no_fix=='manual')
                dbg.write_pool(p,syms['_aprs_cfg'],raw)
            finally: dbg.write_pool(p,syms['_aprs_freeze'],b'\0')
            time.sleep(.25)
        result=packet_status(p,syms)
        if args.command=='stage':
            magic,rev,flags=struct.unpack('>IHH',dbg.peek(p,0x1c450,8))
            if magic!=0x41504958 or rev!=1 or not flags&1:
                raise ValueError('installed firmware publishes no staged-packet API record; install the dynamic build first')
            if result['version'] not in ('1.30-E00','1.31-E00'):
                raise ValueError('variable packet staging needs a build with the staged-packet API')
            if not result['may_beacon']: raise ValueError('packet policy refuses staging: '+result['verdict'])
            state=dbg.peek(p,0x1c400,32)
            if state[16] or state[28]!=0 or dbg.peek(p,0x1c440,1)!=b'\0': raise ValueError('beacon active, completed without release, faulted or already armed')
            frame=bytes.fromhex(result['frame_hex']); packed=bytes.fromhex(result['packed_hex'])
            dbg.write_pool(p,0x1c480,bytes(4))
            dbg.write_pool(p,0x1c500,packed)
            dbg.write_pool(p,0x1c600,frame)
            passes=int.from_bytes(dbg.peek(p,0x1c300,4),'big')
            crc=crc16_x25(packed)
            header=struct.pack('>IIHBB29sBBB',0,passes,result['symbols'],len(frame),
                result['manual'],bytes.fromhex(result['input_hex']),
                result['no_fix_policy']=='manual',crc>>8,crc&255)
            assert len(header)==44
            dbg.write_pool(p,0x1c480,header)
            dbg.write_pool(p,0x1c480,b'PKT1')  # publish last; no arm or PTT request
            result['staged']=True
        if args.command=='kiss':
            if not result['frame_hex']: raise ValueError('no packet preview available')
            frame=bytes.fromhex(result['frame_hex'])[:-2]  # TNC adds the wire FCS
            escaped=frame.replace(b'\xdb',b'\xdb\xdd').replace(b'\xc0',b'\xdb\xdc')
            args.output.parent.mkdir(parents=True,exist_ok=True)
            args.output.write_bytes(b'\xc0\x00'+escaped+b'\xc0')
            result['kiss_file']=str(args.output)
        if args.command=='export':
            args.output.parent.mkdir(parents=True,exist_ok=True)
            args.output.write_text(json.dumps(result,indent=2)+'\n')
        print(json.dumps(result,indent=2))
    finally: p.close()


if __name__=='__main__':
    main()

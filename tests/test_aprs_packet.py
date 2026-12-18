import ctypes as C
from pathlib import Path
import random
import subprocess
import sys
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools'))
from aprs.reference import crc16_x25, frame_bits, nrzi_encode

class Input(C.Structure):
    _fields_=[(n,C.c_uint8) for n in ('state','mode','slot','age_hi','age_lo')]+[('record',C.c_uint8*12),('configured',C.c_uint8*12)]
class Call(C.Structure):
    _fields_=[('call',C.c_char*7),('ssid',C.c_uint8)]
class Config(C.Structure):
    _fields_=[('source',Call),('destination',Call),('path',Call*2),('comment',C.c_char*25)]+[(n,C.c_uint8) for n in ('path_count','table','symbol','manual')]
class Packet(C.Structure):
    _fields_=[('length',C.c_uint16),('count',C.c_uint16),('verdict',C.c_uint8),('manual',C.c_uint8),('frame',C.c_uint8*128),('packed',C.c_uint8*200)]

class PacketTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp=tempfile.TemporaryDirectory()
        lib=Path(cls.tmp.name)/'packet.so'
        subprocess.run(['cc','-std=c99','-Wall','-Wextra','-Werror','-O2','-shared','-fPIC',str(ROOT/'target/aprs_packet.c'),'-o',str(lib)],check=True)
        cls.lib=C.CDLL(str(lib))
    @classmethod
    def tearDownClass(cls): cls.tmp.cleanup()
    def inputs(self,live=True):
        s=Input(3 if live else 1,2 if live else 0,1 if live else 255,0 if live else 255,48 if live else 255)
        raw=bytes.fromhex('0c75304e7b3a985700000f32')
        s.record[:]=raw; s.configured[:]=raw
        c=Config(); self.lib.aprs_config_default(C.byref(c))
        c.source=Call(b"TEST",9); c.comment=b"TEST"
        return s,c
    def build(self,s,c):
        p=Packet(); result=self.lib.aprs_packet_build(C.byref(s),C.byref(c),C.byref(p))
        return result,p
    def test_live_frame_and_units(self):
        s,c=self.inputs(); ok,p=self.build(s,c)
        self.assertTrue(ok)
        frame=bytes(p.frame[:p.length])
        self.assertIn(b'!1230.00N/12315.00W>/A=000389 TEST',frame)
        self.assertNotIn(b'NOFIX',frame)
        self.assertEqual(int.from_bytes(frame[-2:],'little'),crc16_x25(frame[:-2]))
    def test_manual_requires_matching_configured_record(self):
        s,c=self.inputs(False)
        self.assertEqual(self.build(s,c)[1].verdict,2)
        c.manual=1
        ok,p=self.build(s,c); self.assertTrue(ok); self.assertTrue(p.manual)
        self.assertIn(b' NOFIX',bytes(p.frame[:p.length]))
        s.configured[0]=46
        ok,p=self.build(s,c); self.assertFalse(ok); self.assertEqual(p.verdict,3)
    def test_invalid_container_cannot_be_waived(self):
        for offset,raw in [(0,b'\0'*4),(0,bytes([90,0,1,ord('N')])),(4,bytes([180,0,1,ord('E')])),(4,bytes([122,0xea,0x60,ord('W')])),(8,bytes.fromhex('7fffffff'))]:
            s,c=self.inputs(False); c.manual=1
            for i,v in enumerate(raw): s.record[offset+i]=v
            s.configured[:]=s.record[:]
            ok,p=self.build(s,c); self.assertFalse(ok); self.assertEqual(p.verdict,1)
    def test_config_validation_and_address_extension(self):
        s,c=self.inputs()
        for n in (0,1,2):
            c.path_count=n; ok,p=self.build(s,c); self.assertTrue(ok)
            frame=bytes(p.frame[:p.length]); end=(n+2)*7
            self.assertEqual(frame[end-1]&1,1)
            for i in range(6,end-1,7): self.assertEqual(frame[i]&1,0)
        c.source.call=b'test'; self.assertEqual(self.build(s,c)[1].verdict,4)
        c.source.call=b'TEST'; c.comment=b'X'*25
        self.assertEqual(self.build(s,c)[1].verdict,4)
    def test_crc_stuffing_nrzi_differential(self):
        rng=random.Random(5100)
        for i in range(160):
            s,c=self.inputs(i%2==0); c.manual=1; c.path_count=i%3
            c.comment=('TEST '+str(i)).encode()
            for off,degree,hemi in ((0,rng.randrange(1,90),ord('NS'[i%2])),(4,rng.randrange(1,180),ord('EW'[i%2]))):
                minute=rng.randrange(60000)
                s.record[off:off+4]=bytes([degree,minute>>8,minute&255,hemi])
            s.configured[:]=s.record[:]
            ok,p=self.build(s,c); self.assertTrue(ok)
            frame=bytes(p.frame[:p.length])
            self.assertEqual(int.from_bytes(frame[-2:],'little'),crc16_x25(frame[:-2]))
            expected=nrzi_encode(frame_bits(frame,preamble_flags=40,tail_flags=3),initial=1)
            actual=[(p.packed[j//8]>>(j%8))&1 for j in range(p.count)]
            self.assertEqual(actual,expected)

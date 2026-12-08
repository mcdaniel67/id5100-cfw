#!/usr/bin/env python3
"""Render an aprsctl export using the actual C refill core (no radio actions)."""
import argparse
import json
from pathlib import Path
import subprocess
import wave
ROOT=Path(__file__).resolve().parents[1]

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('packet',type=Path); ap.add_argument('wav',type=Path)
    a=ap.parse_args(); info=json.loads(a.packet.read_text())
    binary=ROOT/'work/beacon/render_pcm'; binary.parent.mkdir(parents=True,exist_ok=True)
    sources=[ROOT/'target/beacon/render_pcm.c',ROOT/'target/aprs_fixed.c']
    subprocess.run(['cc','-std=c99','-Wall','-Wextra','-Werror','-O2',*[str(p) for p in sources],'-o',str(binary)],check=True)
    count=info['symbols']; packed=bytes.fromhex(info['packed_hex'])
    if not 0<count<=1600 or len(packed)!=(count+7)//8: raise ValueError('bad symbol bounds')
    pcm=subprocess.check_output([str(binary),str(count)],input=packed)
    assert len(pcm)==count*128*2
    a.wav.parent.mkdir(parents=True,exist_ok=True)
    with wave.open(str(a.wav),'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(153600)
        w.writeframes(bytes(15360)+pcm+bytes(15360))
    print(f'{a.wav}: {count} symbols rendered by C core; this is synthetic audio, not RF capture')
if __name__=='__main__': main()

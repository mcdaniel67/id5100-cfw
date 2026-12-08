#!/usr/bin/env python3
"""Receive-only RTL-SDR capture and FM audio export. Never controls the radio."""
import argparse
import json
from pathlib import Path
import subprocess
import wave
import numpy as np
ROOT=Path(__file__).resolve().parents[1]


def demod(raw, output, rate=240000, offset=-10000):
    data=np.fromfile(raw,dtype=np.uint8)
    if len(data)<1024 or len(data)%2: raise ValueError('short or unpaired I/Q capture')
    samples=data.astype(np.float64).reshape(-1,2)-127.5
    z=samples[:,0]+1j*samples[:,1]
    z-=np.mean(z)
    z*=np.exp(-2j*np.pi*offset*np.arange(len(z))/rate)
    t=np.arange(129)-64
    h=np.sinc(2*16000/rate*t)*np.hamming(len(t)); h/=h.sum()
    filtered=np.convolve(z,h,mode='valid')[::5]
    fm=np.angle(filtered[1:]*np.conj(filtered[:-1]))*48000/(2*np.pi)
    fm-=np.mean(fm)
    pcm=np.clip(fm/7500*32767,-32768,32767).astype('<i2')
    with wave.open(str(output),'wb') as f:
        f.setnchannels(1); f.setsampwidth(2); f.setframerate(48000); f.writeframes(pcm.tobytes())
    stats={'seconds':len(z)/rate,'iq_sample_rate':rate,'channel_offset_hz':offset,
           'adc_rail_fraction':float(np.mean((data<=1)|(data>=254))),
           'iq_rms_codes':float(np.sqrt(np.mean(abs(z)**2))),
           'audio':str(output),'transmits':False}
    return stats


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('output',type=Path)
    p.add_argument('--seconds',type=float,default=8)
    p.add_argument('--gain',type=float,default=0.9)
    p.add_argument('--input',type=Path,help='demodulate an existing 240ksps capture instead')
    a=p.parse_args()
    if not 0<a.seconds<=60: raise ValueError('capture must be 0-60 seconds')
    a.output.parent.mkdir(parents=True,exist_ok=True)
    raw=a.input or a.output.with_suffix('.u8')
    if not a.input:
        with a.output.with_suffix('.receiver.log').open('w') as log:
            subprocess.run([str(ROOT/'work/rtl-sdr/build/src/rtl_sdr'),'-f','144400000',
                            '-s','240000','-g',str(a.gain),'-n',str(int(a.seconds*240000)),str(raw)],
                           stdout=log,stderr=log,check=True,timeout=a.seconds+20)
    stats=demod(raw,a.output)
    a.output.with_suffix('.json').write_text(json.dumps(stats,indent=2)+'\n')
    print(json.dumps(stats,indent=2))
if __name__=='__main__': main()

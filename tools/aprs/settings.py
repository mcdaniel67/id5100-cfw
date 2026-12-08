"""Read only the pinned ID-5100 MY POSITION field from an owner-local ICF.

The 12-byte [lat][lon][aux] container sits at 0x29D85 in both archived
setting saves (it is preceded by a five-byte header at 0x29D80), and its
layout is identical to the live RAM container at 0x13B8A.  Reading from
0x29D80 returns a hemisphere byte of 0x20, i.e. no valid position.
"""
from pathlib import Path
import hashlib

POSITION_OFFSET = 0x29D85
POSITION_LENGTH = 12


def configured_position(path: Path):
    raw=path.read_bytes()
    text=raw.decode('ascii').replace('\\r\\n','\n')
    lines=text.splitlines()
    if not lines or lines[0].strip()!='34840001':
        raise ValueError('not the supported ID-5100 ICF model (34840001)')
    values={}
    for line in lines[1:]:
        line=line.strip()
        if not line or line.startswith('#'): continue
        if len(line)<10: raise ValueError('short ICF data record')
        address=int(line[:8],16); count=int(line[8:10],16)
        payload=bytes.fromhex(line[10:])
        if len(payload)!=count: raise ValueError('ICF byte count differs from record')
        for i,value in enumerate(payload):
            pos=address+i
            if POSITION_OFFSET <= pos < POSITION_OFFSET + POSITION_LENGTH:
                if pos in values: raise ValueError('overlapping ICF position records')
                values[pos]=value
    if len(values)!=POSITION_LENGTH: raise ValueError('MY POSITION field is missing or incomplete')
    record=bytes(values[i] for i in range(POSITION_OFFSET,POSITION_OFFSET+POSITION_LENGTH))
    return record,hashlib.sha256(raw).hexdigest()

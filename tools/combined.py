#!/usr/bin/env python3
"""Combined firmware status and explicit owner-controlled TX arm/disarm."""
import argparse
import json
import sys
from pathlib import Path
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(ROOT))
import dbg


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--port", default=None)
    ap.add_argument("command", choices=("status", "arm", "disarm", "beacon"), default="status", nargs="?")
    a = ap.parse_args()
    p = dbg.open_port(SimpleNamespace(port=a.port, baud=None))
    try:
        version = dbg.peek(p, 0xfff00480, 8).decode("ascii", "replace")
        run = dbg.peek(p, 0x1c310, 80)
        valid = run[:4] == b"RUN1" and int.from_bytes(run[52:54], "big") in (3, 4)
        if a.command != "status":
            if not valid or dbg.peek(p, 0x1c3f0, 4) != b"SVC1":
                raise SystemExit("arm/disarm requires the combined service and status revision 3 or 4")
            if a.command=="beacon" and dbg.peek(p,0x1c800,4)!=b"SET1":
                raise SystemExit("Beacon Now requires the staged settings/UI build")
            dbg.write_pool(p, 0x1c3f8, {"arm":b"A","disarm":b"D","beacon":b"N"}[a.command])
            print("TX arming requested; position/channel/busy/clock gates remain enforced" if a.command == "arm"
                  else "One beacon requested; AUTO unchanged, rate limit and all gates apply" if a.command=="beacon"
                  else "TX disarming requested; an active bounded frame may finish")
            run = dbg.peek(p, 0x1c310, 80)
        state = dbg.peek(p, 0x13909, 1)[0]
        fix = dbg.peek(p, 0x13b7e, 24)
        pos = fix[12:24]
        receiver = dbg.peek(p, 0x14d00, 34)
        report = dict(version=version, integrated=valid,
                      gps=dict(source=state, receiver_flags=hex(receiver[0]),
                               receiver_valid=state in (1, 2) and bool(receiver[0] & 0x20),
                               live_position=receiver[15:34].decode("ascii", "replace"),
                               adapter="legacy; GPS correction needed" if version == "1.37-E00" else "live receiver",
                               legacy_record=pos.hex(), legacy_mode=fix[0]))
        if valid:
            def u32(offset): return int.from_bytes(run[offset:offset+4], "big")
            def u16(offset): return int.from_bytes(run[offset:offset+2], "big")
            report["tx"] = dict(armed=bool(u32(8)), phase=run[28], fault=run[29],
                                frames=u16(24), skipped=u16(26),
                                now_ms=u32(56), next_slot_ms=u32(12))
            if u16(52) == 4:
                report["tx"].update(pending=bool(u16(48) & 0x10), manual_pending=bool(u16(48) & 0x80),
                    wait_reason=("NONE", "CHANNEL", "GPS", "WRONG CHANNEL", "VOICE BUSY", "CLEAR BACKOFF", "RESOURCE", "TX BAND")[min(u16(54), 7)],
                    pending_age_ms=((u32(56)-u32(68)) & 0xffffffff) if u16(48) & 0x10 else None,
                    last_local_tx_age_ms=((u32(56)-u32(76)) & 0xffffffff) if u16(24) and run[28] == 0 else None)
            rx = dbg.peek(p, 0x1b700, 0x70)
            report["rx"] = dict(state=rx[5], fault=rx[7],
                                frames=int.from_bytes(rx[44:48], "big"),
                                overruns=int.from_bytes(rx[16:20], "big"))
        clock = dbg.peek(p, 0x1c380, 26)
        if clock[:4] == b"CLK1" and version >= "1.59":     # dead-man fields (service/clock.h)
            def ticks(offset): return int.from_bytes(clock[offset:offset+2], "big") * 10
            report["main_loop"] = dict(since_pass_ms=ticks(20), max_gap_ms=ticks(22),
                                       max_keyed_gap_ms=ticks(24), deadman_ms=1000)
        if dbg.peek(p,0x1c800,4)==b"SET1":
            cfg=dbg.peek(p,0x1c804,64)
            report["settings"]=dict(source=cfg[:7].split(b"\0")[0].decode("ascii","replace"),
                ssid=cfg[7],comment=cfg[32:57].split(b"\0")[0].decode("ascii","replace"),
                path_count=cfg[57],tx_band="B" if cfg[61]&1 else "A",rx_band="A",units="km" if cfg[61]&2 else "mi",
                interval_s=int.from_bytes(cfg[62:64],"big"))
        if version in ("1.50-E00", "1.51-E00", "1.52-E00", "1.53-E00"):
            flash = dbg.peek(p, 0x1cbc0, 8)
            if flash[:4] == b"DFL1":
                phases = ("none", "precheck", "read enable", "read status", "FCU RAM enable",
                          "write enable", "P/E entry", "clock", "blank check", "occupied block",
                          "erase", "program", "cleanup")
                report["settings_flash"] = dict(
                    failure=phases[flash[4]] if flash[4] < len(phases) else flash[4],
                    fstatr0=hex(flash[5]), fstatr1=hex(flash[6]), fastat=hex(flash[7]))
        print(json.dumps(report, indent=2))
    finally:
        p.close()


if __name__ == "__main__":
    main()

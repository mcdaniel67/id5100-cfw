#!/usr/bin/env python3
"""Headless driver for the ID-5100 updater: no hand-driven dialogs.

Launches an updater EXE under Wine with COM1 mapped to a pty and plays the
radio side according to the protocol recovered from the disassembly. The
updater still wants two operator presses (the caution box, then Start on the
Ready page); `autodrive` sends those through XTest when python-xlib is
importable, and prints "autodrive unavailable" instead of failing when it is
not.

    python3 drive.py --seconds 90 [--capture out.log]

With ``--stop-after-cpu --summary out.json`` the run becomes an install-
selection experiment: the synthetic radio presents one identity block, the
updater answers with a CPU selector (or with 34 84 05, meaning "nothing to
update"), and the harness stops as soon as the selector appears. One identity
can be replaced to model a radio that already carries a patched version:

    # stock 1.22-E00 radio against a 1.23-E00-trigger build -> MAIN
    python3 drive.py --app <patched>.exe --stop-after-cpu --summary s.json

    # synthetic 1.23-E00 radio against the stock updater -> MAIN (downgrade)
    python3 drive.py --identity-main 1.23-E00 --stop-after-cpu --summary s.json

Protocol as read out of FUN_0040607c:

  state 0x0b  Boot_Mode_ON   app sends 34 84 04; radio must present EXACTLY 32
                             bytes in the RX queue (read into object+0xd9).
                             Identity block: four 8-byte version records in
                             x.xx-Rnn form; R at byte 5 is A, E, or J.
  state 0x10  BitRate        app sends 34 84 <cpu>, cpu = M:00 S:01 F:02 D:03
  state 0x11                 app sends the model string, expects 0x55
  state 0x14  ModelChk       app sends seed byte, expects seed ^ 0xFF
  state 0x16  VerChk         app sends one byte after seeding the chain
  state 0x1a  Firm_SendAdr   app sends length, 2 bytes big-endian, each echoed
  state 0x1d  Firm_SendData  app streams chain-encoded image bytes
  state 0x29  Wake_Mode_Off  app sends 34 84 05 (leaving boot mode)

Safety: the only device this harness can reach is the pty it creates. Before
the app starts, every other COM<n> in the throwaway Wine prefix is neutralised
-- registry values are removed and dosdevices symlinks pointing at a real
UART are re-pointed at the pty -- and all of it is restored afterwards. The
summary records exactly what was isolated.
"""

import argparse
import json
import os
import re
import threading
import pty
import select
import subprocess
import sys
import time
import tty

NO_AUTODRIVE = False
STREAM_ACK = 0xAA
PREFIX = os.path.expanduser("~/.cache/id5100-wine")
APP = os.path.abspath(os.path.join(os.path.dirname(__file__), "../../extracted/5100_fu_release_e8.exe"))  # override with --app

#: Wire order of the 32-byte identity block and the CPU selector each slot maps
#: to. Order and bytes are from notes/UPDATER.md (state 0x10).
IDENTITY_WIRE_ORDER = ("MAIN", "SUB", "CONTROLLER", "DSP")
CPU_SELECTORS = {0x00: "MAIN", 0x01: "SUB", 0x02: "CONTROLLER", 0x03: "DSP"}
BOOT_ENTER = 0x04          # 34 84 04 - enter/refresh boot mode
LEAVE_BOOT = 0x05          # 34 84 05 - nothing to update, leave boot mode

#: FUN_0040855c accepts alphanumerics plus '-', '.' and space.
IDENTITY_CHARSET = frozenset(
    "0123456789"
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
    "abcdefghijklmnopqrstuvwxyz"
    "-. "
)
#: FUN_004085ac rejects a record equal to the per-CPU placeholder mask.
PLACEHOLDER_MASKS = {
    "MAIN": b"X.XX-EXX",
    "SUB": b"X.XX-XXX",
    "CONTROLLER": b"X.XX-XXX",
    "DSP": b"X.XX-XXX",
}
#: MAIN and SUB carry the region letter at byte 5; J is rejected by the updater.
REGION_RECORD_CPUS = ("MAIN", "SUB")
ACCEPTED_REGION_LETTERS = (b"A", b"E", b"J")

#: Device-name prefixes that mean "a real UART/USB serial node".
REAL_DEVICE_PREFIXES = ("ttyS", "ttyUSB", "ttyACM", "ttyAMA", "rfcomm")


class HarnessError(Exception):
    """The harness refuses to run: bad synthetic identity or unsafe prefix."""


def check_identity_record(cpu, record):
    """Reject a record the updater's parser rejects before comparing versions.

    Mirrors tools/patcher.py (check_identity_record); tests/test_harness.py
    asserts the two implementations agree, so this copy cannot drift silently.
    """
    if cpu not in PLACEHOLDER_MASKS:
        raise HarnessError(f"unknown CPU {cpu!r}")
    if len(record) != 8:
        raise HarnessError(
            f"{cpu} identity record must be 8 bytes, got {len(record)}: {record!r}"
        )
    try:
        text = record.decode("ascii")
    except UnicodeDecodeError:
        raise HarnessError(f"{cpu} identity record {record!r} is not ASCII") from None
    rejected = sorted({ch for ch in text if ch not in IDENTITY_CHARSET})
    if rejected:
        raise HarnessError(
            f"{cpu} identity record {text!r} uses characters the updater "
            f"rejects: {''.join(rejected)!r}"
        )
    if record == PLACEHOLDER_MASKS[cpu]:
        raise HarnessError(f"{cpu} identity record is the placeholder mask {text!r}")
    if cpu in REGION_RECORD_CPUS and record[5:6] not in ACCEPTED_REGION_LETTERS:
        raise HarnessError(
            f"{cpu} region letter {record[5:6]!r} is not "
            f"{'/'.join(letter.decode() for letter in ACCEPTED_REGION_LETTERS)}"
        )


def check_identity(identity):
    """Validate all four records and return them in wire order."""
    missing = [cpu for cpu in IDENTITY_WIRE_ORDER if cpu not in identity]
    if missing:
        raise HarnessError(f"identity is missing {', '.join(missing)}")
    unknown = sorted(set(identity) - set(IDENTITY_WIRE_ORDER))
    if unknown:
        raise HarnessError(f"identity has unknown CPUs: {', '.join(unknown)}")
    for cpu in IDENTITY_WIRE_ORDER:
        check_identity_record(cpu, bytes(identity[cpu]))
    sub, main = bytes(identity["SUB"]), bytes(identity["MAIN"])
    if sub[6:7] == b"X" and main[6:7] != b"X":
        raise HarnessError(
            "SUB X qualifier requires the MAIN X qualifier; the updater forces "
            "SUB's flag to 0 otherwise"
        )
    return {cpu: bytes(identity[cpu]) for cpu in IDENTITY_WIRE_ORDER}


def serial_port_map(prefix):
    """Every COM<n> mapping in a Wine prefix, resolved to its real target."""
    dosdevices = os.path.join(prefix, "dosdevices")
    ports = []
    try:
        names = sorted(os.listdir(dosdevices))
    except OSError:
        return ports
    for name in names:
        if not re.fullmatch(r"com\d+", name):
            continue
        target = os.path.realpath(os.path.join(dosdevices, name))
        ports.append(
            {
                "port": name,
                "target": target,
                "exists": os.path.exists(target),
                "real_serial": os.path.basename(target).startswith(REAL_DEVICE_PREFIXES),
            }
        )
    return ports


def register_com_port(prefix, port, target):
    """Point HKCU\\Software\\Wine\\Ports\\<port> at this run's pty.

    The updater enumerates serial ports from the registry, not from
    dosdevices, so a stale value there (a pty from an earlier run) makes the
    application open nothing at all. Both halves are set on every run.
    """
    subprocess.run(
        [
            "wine", "reg", "add", r"HKCU\Software\Wine\Ports",
            "/v", port, "/t", "REG_SZ", "/d", target, "/f",
        ],
        env=dict(os.environ, WINEPREFIX=prefix),
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True,
    )


PORT_VALUE = re.compile(r"^\s+(COM\d+)\s+REG_SZ\s+(\S+)\s*$")


def parse_port_query(text):
    """Parse `wine reg query HKCU\\Software\\Wine\\Ports` into {port: target}."""
    ports = {}
    for line in text.splitlines():
        match = PORT_VALUE.match(line)
        if match:
            ports[match.group(1)] = match.group(2)
    return ports


def _wine_reg(prefix, *args, check=True):
    try:
        return subprocess.run(
            ["wine", "reg", *args],
            env=dict(os.environ, WINEPREFIX=prefix),
            capture_output=True, text=True, check=check,
        )
    except OSError as exc:  # no wine: nothing to isolate, nothing to restore
        raise HarnessError(f"cannot run wine reg: {exc}") from None


def isolate_serial_ports(prefix, own_target):
    """Make this run's pty the only COM port the updater can reach.

    Two halves, both restored by `restore_serial_ports`:

    * registry -- every COM<n> value other than the run's own port is deleted,
      so the application's port list cannot offer it (this is where the
      updater enumerates ports);
    * dosdevices -- any COM<n> symlink that resolves to a real serial node is
      re-pointed at the pty, so even a hard-coded \\\\.\\COM<n> cannot escape.

    Returns an undo record, which is also what the run summary reports.
    """
    own = os.path.realpath(own_target)
    undo = {"registry": {}, "symlinks": {}, "already_pty": []}

    query = _wine_reg(prefix, "query", r"HKCU\Software\Wine\Ports", check=False)
    saved = parse_port_query(query.stdout) if query.stdout else {}
    if not saved:
        return undo
    for port, value in sorted(saved.items()):
        if os.path.realpath(value) == own:
            undo["already_pty"].append(port)
            continue
        _wine_reg(prefix, "delete", r"HKCU\Software\Wine\Ports",
                  "/v", port, "/f")
        undo["registry"][port] = value

    dosdevices = os.path.join(prefix, "dosdevices")
    for port in serial_port_map(prefix):
        if port["target"] == own or not port["exists"]:
            continue
        os.unlink(os.path.join(dosdevices, port["port"]))
        os.symlink(own, os.path.join(dosdevices, port["port"]))
        undo["symlinks"][port["port"]] = port["target"]

    return undo


def restore_serial_ports(prefix, undo):
    """Undo `isolate_serial_ports`, best effort."""
    dosdevices = os.path.join(prefix, "dosdevices")
    for port, target in undo.get("symlinks", {}).items():
        link = os.path.join(dosdevices, port)
        try:
            os.unlink(link)
            os.symlink(target, link)
        except OSError:
            pass
    for port, value in undo.get("registry", {}).items():
        try:
            _wine_reg(prefix, "add", r"HKCU\Software\Wine\Ports",
                      "/v", port, "/t", "REG_SZ", "/d", value, "/f")
        except subprocess.CalledProcessError:
            pass



class Radio:
    def __init__(self, fh, capture="capture.log"):
        self.fh = fh
        self.capture = capture
        self.buf = bytearray()
        self.state = "boot"
        self.t0 = time.time()
        self.bytes_in = 0
        self.bytes_out = 0
        self.data_seen = 0
        self.selected_cpus = []
        self.leave_boot = 0
        self.frames = []

    def log(self, msg):
        line = f"[{time.time() - self.t0:7.2f}] {self.state:11s} {msg}"
        print(line, file=self.fh, flush=True)

    IDENTITY = {
        "MAIN": b"1.22-E00",
        "SUB": b"1.01-E00",
        "CONTROLLER": b"1.21-000",
        "DSP": b"1.14-000",
    }

    @classmethod
    def identity(cls):
        """Return the four updater identity records in wire order M,S,F,D.

        FUN_00408400 validates all four records, in the order 0, 2, 1, 3.
        FUN_0040855c accepts alphanumerics plus '-', '.', and space, while the
        masks at 0x4a6876..0x4a6891 require x.xx-Rnn.  Zero-filled records were
        therefore invalid before the version comparison ever ran.
        """
        records = tuple(cls.IDENTITY[cpu] for cpu in IDENTITY_WIRE_ORDER)
        assert all(len(record) == 8 for record in records)
        return b"".join(records)

    def feed(self, data):
        out = bytearray()
        self.bytes_in += len(data)
        self.buf += data
        while True:
            st = self.state
            if st == "boot":
                i = self.buf.find(b"\x34\x84\x04")
                if i < 0:
                    if len(self.buf) > 8: del self.buf[:-8]
                    break
                del self.buf[:i + 3]
                self.frames.append("34 84 04")
                self.log("app: 34 84 04  (enter boot mode)")
                out += self.identity()
                self.log("us : 32-byte identity block")
                self.state = "cpu"
            elif st == "cpu":
                if len(self.buf) < 3: break
                frame = bytes(self.buf[:3])
                if frame[:2] != b"\x34\x84":
                    self.log(f"app: unexpected {frame.hex(' ')}"); del self.buf[:1]; continue
                del self.buf[:3]
                self.frames.append(frame.hex(" "))
                kind = frame[2]
                if kind == BOOT_ENTER:
                    # still in the boot step: acknowledge by resending identity
                    self.log("app: 34 84 04 (boot retry) -> identity resent")
                    out += self.identity()
                    continue
                if kind == LEAVE_BOOT:
                    # state 0x29: every record compared equal, nothing to write
                    self.leave_boot += 1
                    self.log("app: 34 84 05 (leave boot: nothing to update)")
                    self.state = "finished"
                    continue
                selected = CPU_SELECTORS.get(kind)
                if selected is None:
                    self.log(f"app: 34 84 {kind:02x} is not a CPU selector")
                    self.state = "finished"
                    continue
                self.selected_cpus.append(selected)
                self.log(f"app: 34 84 {kind:02x}  (cpu = {selected})")
                out.append(0xAA)
                self.log("us : 0xaa (cpu selector ack)")
                self.state = "modelstring"
            elif st == "finished":
                break
            elif st == "modelstring":
                if bytes(self.buf[:2]) == b"\x34\x84":
                    if len(self.buf) < 3: break
                    fr = bytes(self.buf[:3]); del self.buf[:3]
                    self.log(f"app: {fr.hex(' ')} (cpu retry) -> 0xaa")
                    out.append(0xAA)
                    continue
                if bytes(self.buf[:9]) == b"ICOM3484M":
                    del self.buf[:9]
                    self.log("app: model string 'ICOM3484M' -> 0x55")
                    out.append(0x55)
                    continue
                if not self.buf:
                    break
                self.state = "zero"
            elif st == "zero":
                if not self.buf: break
                b = self.buf[0]; del self.buf[0]
                self.log(f"app: sync byte {b:02x}")
                out.append(b)          # state 0x13 waits for the echo
                self.log(f"us : echo {b:02x}")
                self.state = "seed"
            elif st == "seed":
                if not self.buf: break
                b = self.buf[0]; del self.buf[0]
                self.log(f"app: seed {b:02x}")
                out.append(b ^ 0xFF)
                self.log(f"us : echo {b ^ 0xFF:02x}")
                self.state = "verchk"
            elif st == "verchk":
                if not self.buf: break
                b = self.buf[0]; del self.buf[0]
                self.log(f"app: verchk {b:02x}")
                out.append(0xAA)
                self.log("us : 0xaa")
                self.state = "addr8"
            elif st == "addr8":
                if len(self.buf) < 8: break
                frame = bytes(self.buf[:8]); del self.buf[:8]
                self.log(f"app: 8-byte frame {frame.hex(' ')}")
                out.append(0xAA)
                self.log("us : 0xaa")
                self.state = "len_hi"
            elif st == "len_hi":
                if not self.buf: break
                self.len_hi = self.buf[0]; del self.buf[0]
                self.log(f"app: length hi {self.len_hi:02x}")
                self.state = "len_lo"
            elif st == "len_lo":
                if not self.buf: break
                lo = self.buf[0]; del self.buf[0]
                self.total = (self.len_hi << 8) | lo
                self.log(f"app: image length = {self.total} bytes")
                self.len_echo = bytes([self.len_hi, lo])
                out += self.len_echo               # echo both together
                self.log(f"us : echo {self.len_hi:02x} {lo:02x}")
                self.state = "data"
                self.retries = 0
            elif st == "data" and self.retries < 12 and getattr(self, "idle", 0) > 3 and not getattr(self, "data_seen", 0):
                self.retries += 1
                self.idle = 0
                out += self.len_echo
                self.log(f"us : length echo retry {self.retries}")
            elif st == "data":
                n = len(self.buf)
                if n:
                    if not hasattr(self, "first"):
                        self.first = bytes(self.buf[:16])
                        self.log(f"app: first data {self.first.hex(' ')}")
                    self.payload = getattr(self, "payload", b"") + bytes(self.buf)
                    self.data_seen = getattr(self, "data_seen", 0) + n
                    self.buf.clear()
                    self.log(f"app: data {self.data_seen}/{self.total} bytes")
                if self.data_seen >= self.total:
                    try:
                        open(self.capture + ".payload", "wb").write(
                            getattr(self, "payload", b""))
                        self.log(f"payload saved ({len(getattr(self,'payload',b''))} bytes)")
                    except OSError as exc:
                        self.log(f"payload write failed: {exc}")
                    out.append(0xAA)
                    self.log("us : 0xaa (image complete)")
                    self.state = "after_image"
                    self.data_seen = 0
                break          # no more buffered bytes: return to the loop
            elif st == "after_image":
                if not self.buf: break
                self.raw = getattr(self, "raw", b"") + bytes(self.buf)
                n = len(self.buf); self.buf.clear()
                if len(self.raw) % 16384 < 4096:
                    self.log(f"app: stream {len(self.raw)} bytes")
                open(self.capture + ".stream", "wb").write(self.raw)
                out += bytes([STREAM_ACK])   # reply the caller asked to try
                if len(self.raw) % 8192 < n:
                    self.log(f"app: stream {len(self.raw)} bytes")
        self.bytes_out += len(out)
        return bytes(out)


def autodrive(stop_event, log, radio, keep_pressing=False):
    """Press the dialogs: Yes on the caution, then Left+Enter to leave Cancel.

    ``keep_pressing`` is for install-selection runs. The updater needs a second
    operator press after it reads the identity and decides a CPU is out of
    date (it stops on the Ready page), so the presser keeps going until a
    selector or a leave-boot frame is seen. Nothing is streaming during that
    window, so extra presses cannot land mid-transfer.
    """
    try:
        from Xlib import X, XK, display
        from Xlib.ext import xtest
    except Exception as exc:
        log.write(f"autodrive unavailable: {exc}\n"); log.flush(); return
    d = display.Display()
    root = d.screen().root

    def viewable():
        out = []
        for w in root.query_tree().children:
            try:
                cls = w.get_wm_class() or ("", "")
                name = w.get_wm_name() or ""
                if "5100" in (cls[0] or "") or "ID-5100" in name:
                    if w.get_attributes().map_state == X.IsViewable and w.get_geometry().width > 100:
                        out.append(w)
            except Exception:
                pass
        return out

    def send(keysym):
        code = d.keysym_to_keycode(XK.string_to_keysym(keysym))
        xtest.fake_input(d, X.KeyPress, code)
        xtest.fake_input(d, X.KeyRelease, code)
        d.sync()
        time.sleep(0.12)

    last = {}
    while not stop_event.is_set():
        if keep_pressing and (radio.selected_cpus or radio.state == "finished"):
            stop_event.wait(0.2)
            continue
        if radio.bytes_in > 0 and not keep_pressing:
            stop_event.wait(1.0)   # sequence running: no more key presses
            continue
        wins = viewable()
        if wins:
            w = wins[-1]          # topmost app dialog
            try:
                g = w.get_geometry()
                now = time.time()
                key = (w.id, g.width, g.height)
                if now - last.get(key, 0) > 2.0:   # re-press on a cooldown
                    last[key] = now
                    w.set_input_focus(X.RevertToParent, X.CurrentTime)
                    d.sync()
                    w.configure(stack_mode=X.Above)
                    d.sync()
                    time.sleep(0.25)
                    log.write(f"autodrive: {hex(w.id)} {g.width}x{g.height} "
                              f"radio_in={radio.bytes_in}\n"); log.flush()
                    if g.width == 411 and g.height == 441:
                        send("Return")                 # CAUTION: Yes focused
                    else:
                        send("Tab"); send("Return")    # Cancel focused -> OK
            except Exception:
                pass
        stop_event.wait(0.8)


def serve(master, radio, seconds, *, stop_after_cpu=False):
    """Play the radio side until the deadline or the first CPU selection.

    Returns True when the loop stopped because the updater selected a CPU.
    """
    stopped_on_cpu = False
    end = time.time() + seconds
    while time.time() < end:
        r, _, _ = select.select([master], [], [], 0.2)
        radio.tick = getattr(radio, "tick", 0) + 1
        if radio.tick % 1 == 0:
            radio.log(f"tick state={radio.state} idle={getattr(radio,'idle',0)} "
                      f"retries={getattr(radio,'retries',None)}")
        if getattr(radio, "state", "") == "after_image":
            radio.idle2 = getattr(radio, "idle2", 0) + 1
            if radio.idle2 % 10 == 0:
                os.write(master, bytes([STREAM_ACK]))
                radio.log(f"us : {STREAM_ACK:02x} (idle ack)")
        if getattr(radio, "state", "") == "data" and not getattr(radio, "data_seen", 0):
            radio.idle = getattr(radio, "idle", 0) + 1
            if radio.idle % 6 == 0 and getattr(radio, "retries", 0) < 12:
                radio.retries = getattr(radio, "retries", 0) + 1
                os.write(master, radio.len_echo)
                radio.log(f"us : length echo retry {radio.retries}")
        if master in r:
            try:
                data = os.read(master, 65536)
            except OSError:
                break
            if not data:
                break
            reply = radio.feed(data)
            if reply:
                radio.log(f"harness: writing {len(reply)} bytes reply")
                time.sleep(0.02)   # the app purges RX right after a write
                try:
                    os.write(master, reply)
                    radio.log("harness: wrote ok")
                except OSError as exc:
                    radio.log(f"harness: write failed {exc}")
                    break
        if stop_after_cpu and radio.selected_cpus:
            radio.log(f"stop-after-cpu: {radio.selected_cpus[0]}")
            stopped_on_cpu = True
            break
        if radio.state == "finished":
            radio.log("updater left boot mode: no CPU selected")
            break
    return stopped_on_cpu


def main(
    seconds,
    capture,
    *,
    stop_after_cpu=False,
    summary_path=None,
    expect_cpu=None,
):
    subprocess.run(["wineserver", "-k"], env=dict(os.environ, WINEPREFIX=PREFIX),
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.5)
    master, slave = pty.openpty()
    tty.setraw(master); tty.setraw(slave)
    link = os.path.join(PREFIX, "dosdevices", "com1")
    if os.path.islink(link):
        os.unlink(link)
    own_target = os.ttyname(slave)
    os.symlink(own_target, link)
    register_com_port(PREFIX, "COM1", own_target)
    isolation = isolate_serial_ports(PREFIX, own_target)

    fh = open(capture, "w")
    radio = Radio(fh, capture)
    stop = threading.Event()
    if not NO_AUTODRIVE:
        threading.Thread(
            target=autodrive, args=(stop, fh, radio),
            kwargs={"keep_pressing": stop_after_cpu}, daemon=True,
        ).start()
    radio.log(f"pty {own_target}")
    radio.log(
        f"serial isolation: registry removed {sorted(isolation['registry']) or 'none'}, "
        f"symlinks re-pointed {sorted(isolation['symlinks']) or 'none'}"
    )
    radio.log(f"identity {' '.join(Radio.IDENTITY[cpu].decode() for cpu in IDENTITY_WIRE_ORDER)}")
    radio.log(f"app {APP}")
    proc = subprocess.Popen(["wine", APP], env=dict(os.environ, WINEPREFIX=PREFIX),
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    stopped_on_cpu = False
    try:
        stopped_on_cpu = serve(
            master, radio, seconds, stop_after_cpu=stop_after_cpu
        )
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
        stop.set()
        resurrected = [
            port for port in serial_port_map(PREFIX)
            if port["exists"] and port["real_serial"]
            and port["target"] != os.path.realpath(own_target)
        ]
        if resurrected:
            radio.log(
                "WARNING: real serial mappings present after the run: "
                + ", ".join(f"{p['port']} -> {p['target']}" for p in resurrected)
            )
        restore_serial_ports(PREFIX, isolation)
        radio.log(f"done: {radio.bytes_in} bytes in, {radio.bytes_out} out")
        payload = getattr(radio, "payload", b"")
        if payload:
            path = capture + ".payload"
            open(path, "wb").write(payload)
            radio.log(f"payload saved: {path} ({len(payload)} bytes)")
        if summary_path:
            summary = {
                "app": APP,
                "identity": {
                    cpu: Radio.IDENTITY[cpu].decode("ascii")
                    for cpu in IDENTITY_WIRE_ORDER
                },
                "identity_block": Radio.identity().hex(),
                "identity_wire_order": list(IDENTITY_WIRE_ORDER),
                "frames": radio.frames,
                "selected_cpus": radio.selected_cpus,
                "leave_boot": radio.leave_boot,
                "expect_cpu": expect_cpu,
                "stopped_after_cpu": stopped_on_cpu,
                "serial_isolation": {
                    "registry_removed": sorted(isolation["registry"]),
                    "symlinks_repointed": sorted(isolation["symlinks"]),
                    "resurrected_real_ports": [
                        f"{port['port']} -> {port['target']}" for port in resurrected
                    ],
                },
                "bytes_in": radio.bytes_in,
                "bytes_out": radio.bytes_out,
                "final_state": radio.state,
            }
            os.makedirs(os.path.dirname(os.path.abspath(summary_path)), exist_ok=True)
            with open(summary_path, "w", encoding="utf-8") as out:
                json.dump(summary, out, indent=2)
                out.write("\n")
        fh.close()
    if expect_cpu and radio.selected_cpus != [expect_cpu]:
        print(
            f"error: expected {expect_cpu}, updater selected "
            f"{radio.selected_cpus or 'nothing'}",
            file=sys.stderr,
        )
        return 2
    return 0


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--seconds", type=float, default=90)
    ap.add_argument("--capture", default="capture.log")
    ap.add_argument("--identity-main", default="1.22-E00")
    ap.add_argument("--identity-sub", default="1.01-E00")
    ap.add_argument("--identity-controller", default="1.21-000")
    ap.add_argument("--identity-dsp", default="1.14-000")
    ap.add_argument("--app", default=APP)
    ap.add_argument("--no-autodrive", action="store_true")
    ap.add_argument("--stream-ack", default="aa")
    ap.add_argument("--stop-after-cpu", action="store_true")
    ap.add_argument("--summary")
    ap.add_argument(
        "--expect-cpu", choices=list(IDENTITY_WIRE_ORDER),
        help="exit 2 unless the updater's first selector is this CPU",
    )
    ap.add_argument(
        "--boot-server-identity", action="store_true",
        help="present MAIN's resident boot-server reply verbatim (X.XX-EXX + "
        "3x X.XX-XXX, notes/BOOT-BLOCK.md) and skip the parser pre-checks; "
        "this is the experiment for what the updater does with it",
    )
    a = ap.parse_args()
    globals()["APP"] = a.app
    globals()["NO_AUTODRIVE"] = a.no_autodrive
    globals()["STREAM_ACK"] = int(a.stream_ack, 16)
    identity = {
        "MAIN": a.identity_main.encode("ascii"),
        "SUB": a.identity_sub.encode("ascii"),
        "CONTROLLER": a.identity_controller.encode("ascii"),
        "DSP": a.identity_dsp.encode("ascii"),
    }
    if a.boot_server_identity:
        Radio.IDENTITY = {"MAIN": b"X.XX-EXX", "SUB": b"X.XX-XXX", "CONTROLLER": b"X.XX-XXX", "DSP": b"X.XX-XXX"}
    else:
        try:
            Radio.IDENTITY = check_identity(identity)
        except HarnessError as exc:
            ap.error(str(exc))
    try:
        sys.exit(main(
            a.seconds, a.capture, stop_after_cpu=a.stop_after_cpu,
            summary_path=a.summary, expect_cpu=a.expect_cpu,
        ))
    except HarnessError as exc:
        print(f"error: {exc}", file=sys.stderr)
        sys.exit(1)

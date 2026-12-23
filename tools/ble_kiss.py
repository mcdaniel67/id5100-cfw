#!/usr/bin/env python3
"""Stand in for the phone: a KISS client for the XIAO's BLE TNC, over BlueZ.

    python3 tools/ble_kiss.py --listen 30
    python3 tools/ble_kiss.py --send 'N0CALL-7>APDR17,WIDE1-1:>hello'
    python3 tools/ble_kiss.py --radio status --radio 'dial a 1'

Prints received frames and writes the given ones, split like a phone would. A
sent frame goes on the air if Phone TNC is on at the radio (MENU > Modchip).
--radio sends Radio API requests (notes/LINK.md "Radio API") and prints the replies.
Needs python-dbus and python-gobject.
"""
from __future__ import annotations

import argparse
import re
import sys
import time

NAME = "ID5100RX"
SUFFIX = "-ba2a-46c9-ae49-01b0961f68bb"
WRITE, NOTIFY = "00000002" + SUFFIX, "00000003" + SUFFIX
FEND, RADIO = 0xC0, 6


def encode_call(text: str, last: bool) -> bytes:
    m = re.fullmatch(r"([A-Z0-9]{1,6})(?:-(1[0-5]|[0-9]))?", text)
    if not m:
        raise ValueError(f"bad callsign: {text}")
    return bytes(ord(c) << 1 for c in m[1].ljust(6)) + bytes([0x60 | int(m[2] or 0) << 1 | last])


def encode_frame(text: str) -> bytes:
    """'SRC>DEST,PATH:info' as an AX.25 UI frame without FCS."""
    head, info = text.split(":", 1)
    src, rest = head.split(">", 1)
    dest, *path = rest.split(",")
    calls = [dest, src, *path]
    return b"".join(encode_call(c, i == len(calls) - 1) for i, c in enumerate(calls)) + b"\x03\xf0" + info.encode()


def decode_frame(f: bytes) -> str:
    calls, i = [], 0
    while True:
        a = f[i:i + 7]
        if len(a) < 7:
            return f.hex()
        ssid = a[6] >> 1 & 15
        calls.append("".join(chr(b >> 1) for b in a[:6]).strip() + (f"-{ssid}" if ssid else "")
                     + ("*" if len(calls) > 1 and a[6] & 0x80 else ""))
        i += 7
        if a[6] & 1:
            break
    if len(calls) < 2:
        return f.hex()
    return f"{calls[1]}>{','.join([calls[0], *calls[2:]])}:{f[i + 2:].decode('latin-1')}"


def kiss(frame: bytes, command: int = 0) -> bytes:
    body = bytes([command]) + frame
    return b"\xc0" + body.replace(b"\xdb", b"\xdb\xdd").replace(b"\xc0", b"\xdb\xdc") + b"\xc0"


def unkiss(buf: bytearray, command: int = 0) -> list[bytes]:
    """Complete frames of one KISS command (0 = data); the rest stays in buf."""
    out = []
    while FEND in buf:
        i = buf.index(FEND)
        part = bytes(buf[:i])
        del buf[:i + 1]
        if len(part) > 1 and part[0] == command:
            out.append(part[1:].replace(b"\xdb\xdc", b"\xc0").replace(b"\xdb\xdd", b"\xdb"))
    return out


class Tnc:
    """One BLE connection. on_frame(bytes) is called for each received frame."""

    def __init__(self, on_frame, command: int = 0) -> None:
        global dbus, GLib   # only a connection needs BlueZ; the codec is tested without it
        import dbus
        import dbus.mainloop.glib
        from gi.repository import GLib
        dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
        self.bus, self.on_frame, self.buf = dbus.SystemBus(), on_frame, bytearray()
        self.command = command
        self.dev = self._find()
        self.dev.Connect(timeout=30)
        props = dbus.Interface(self.dev, "org.freedesktop.DBus.Properties")
        self._until(lambda: props.Get("org.bluez.Device1", "ServicesResolved"), 15, "services")
        chars = {str(v["org.bluez.GattCharacteristic1"]["UUID"]): p for p, v in self._objects().items()
                 if "org.bluez.GattCharacteristic1" in v and p.startswith(self.dev.object_path)}
        self.tx = dbus.Interface(self.bus.get_object("org.bluez", chars[WRITE]), "org.bluez.GattCharacteristic1")
        self.rx = dbus.Interface(self.bus.get_object("org.bluez", chars[NOTIFY]), "org.bluez.GattCharacteristic1")
        self.bus.add_signal_receiver(self._changed, "PropertiesChanged", "org.freedesktop.DBus.Properties",
                                     path=chars[NOTIFY])
        self.rx.StartNotify()

    def _objects(self):
        return dbus.Interface(self.bus.get_object("org.bluez", "/"),
                              "org.freedesktop.DBus.ObjectManager").GetManagedObjects()

    def _find(self):
        def lookup():
            for path, v in self._objects().items():
                d = v.get("org.bluez.Device1", {})
                if d.get("Name") == NAME and ("RSSI" in d or d.get("Connected")):
                    return dbus.Interface(self.bus.get_object("org.bluez", path), "org.bluez.Device1")
            return None
        adapter = dbus.Interface(self.bus.get_object("org.bluez", "/org/bluez/hci0"), "org.bluez.Adapter1")
        adapter.SetDiscoveryFilter({"Transport": "le"})
        adapter.StartDiscovery()
        try:
            return self._until(lookup, 20, f"{NAME} (is a phone connected to it?)")
        finally:
            adapter.StopDiscovery()

    @staticmethod
    def _until(fn, seconds: float, what: str):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            if got := fn():
                return got
            time.sleep(0.2)
        raise SystemExit(f"timed out: {what}")

    def _changed(self, _iface, changed, _gone) -> None:
        self.buf += bytes(changed.get("Value", b""))
        for frame in unkiss(self.buf, self.command):
            self.on_frame(frame)

    def write(self, data: bytes, chunk: int = 20) -> None:
        for i in range(0, len(data), chunk):
            self.tx.WriteValue(dbus.ByteArray(data[i:i + chunk]), {"type": "request"})

    def run(self, seconds: float) -> None:
        loop = GLib.MainLoop()
        GLib.timeout_add(int(seconds * 1000), loop.quit)
        loop.run()

    def close(self) -> None:
        self.dev.Disconnect()


def radio(requests: list[str]) -> int:
    replies: list[bytes] = []
    tnc = Tnc(replies.append, RADIO)
    try:
        for request in requests:
            seen, start = len(replies), time.monotonic()
            tnc.write(kiss(request.encode(), RADIO))
            while len(replies) == seen and time.monotonic() - start < 3:
                tnc.run(0.02)
            if len(replies) == seen:
                raise SystemExit(f"no reply to: {request}")
            print(f"{request}: {replies[-1].decode()} ({(time.monotonic() - start) * 1000:.0f} ms)", flush=True)
            tnc.run(0.5)
    finally:
        tnc.close()
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--send", action="append", default=[], metavar="FRAME", help="SRC>DEST,PATH:info")
    ap.add_argument("--radio", action="append", default=[], metavar="REQUEST", help="status, dial a 1, main b, memories 0, tune a 146520000, memory b A73, mode a vfo")
    ap.add_argument("--listen", type=float, default=5, metavar="SECONDS")
    a = ap.parse_args()
    if a.radio:
        return radio(a.radio)
    frames = [encode_frame(t) for t in a.send]
    tnc = Tnc(lambda f: print(f"{time.strftime('%H:%M:%S')} {decode_frame(f)}", flush=True))
    try:
        print("connected", flush=True)
        for f in frames:
            tnc.write(kiss(f))
        tnc.run(a.listen)
    finally:
        tnc.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())

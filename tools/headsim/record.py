#!/usr/bin/env python3
"""Record what the web page draws: capture the rendered head into GIFs.

`tools/headsim/live.py` renders MAIN's display block through the head image
and POSTs the 5,120-byte framebuffer to the XIAO; the page paints that buffer
on its canvas (notes/LINK.md, "Display mirror"). This tool reads the same
`/api/head/fb` endpoint at 25 Hz, timestamps every new frame, and can drive
the radio through the XIAO (`/api/touch`, `/api/key`) so a clip is
reproducible rather than hand-tapped. Pixels come from the renderer, not a
camera: 1-bit 320x128 in the page's ink/bg palette.

Read-only for the radio apart from the taps and keys you ask for. Taps still
resolve through the head image's touch decoder inside live.py, so live.py
must be running for `--tap` and any clip.

    python3 tools/headsim/record.py --xiao <xiao-address> --shot work/cap/now.png
    python3 tools/headsim/record.py --xiao <xiao-address> --tap 80,60
    python3 tools/headsim/record.py --xiao <xiao-address> --key menu
    python3 tools/headsim/record.py --xiao <xiao-address> --press 1d:08
    python3 tools/headsim/record.py --xiao <xiao-address> --clip aprs-side --out notes/assets/aprs-side.gif
    python3 tools/headsim/record.py --xiao <xiao-address> --clip aprs-menu --out notes/assets/aprs-menu.gif
    python3 tools/headsim/record.py --xiao <xiao-address> --clip aprs-about --out notes/assets/aprs-about.gif
    python3 tools/headsim/record.py --xiao <xiao-address> --clip modchip --out notes/assets/modchip.gif
    python3 tools/headsim/record.py --xiao <xiao-address> --page --page-demo bridge \
        --page-clip bridge-head --frames 61 --interval 0.3 --settle 5 \
        --out notes/assets/xiao-page.gif

`--tap` and `--key` go through the XIAO and the module's own input gate. `--press`
writes the head's event pair (MAIN `0x12046/47`) directly over the RTS05 cable
for the stock codes that gate refuses; it is a RAM write to the UI input
register, nothing else, and it never arms or keys the transmitter.

System `python3` (Pillow) is enough: nothing here touches the emulator.
"""
from __future__ import annotations

import argparse
import base64
import fcntl
import glob
import io
import json
import os
import select
import shutil
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

try:
    from PIL import Image
except ImportError:  # capture works without Pillow; only encoding stops
    Image = None

W, H = 320, 128
HELD = 0x12046                # head event pair: class, code (notes/LINK.md)
FB_BYTES = W * H // 8
INK, BG = (21, 26, 18), (214, 224, 200)     # index.html INK/BG
RESULTS = ["applied", "not authorized on the radio (tools/link0.py remote-auth)",
           "busy, the real head is in use", "refused"]
PALETTE = list(BG) + list(INK) + [0] * 762  # index 0 = bg, 1 = ink

# Clips: [(step, arg), ...] with taps in head-screen pixels and holds in
# seconds. Recorded with --clip; coordinates are the ones the head's own
# touch decoder resolves on a 320x128 screen.
CLIPS: dict[str, list[tuple[str, object]]] = {
    # Home with the APRS side -> Last Heard -> a station's detail -> back home.
    # Two NEXT presses walk Auto, Beacon, then the first station; the guard
    # proves the row is focused before SELECT, so SELECT cannot act on a button.
    "aprs-side": [
        ("hold", 1.2),
        ("tap", (100, 48)),
        ("hold", 2.5),
        ("press", (0x1D, 0x07, 200)),
        ("hold", 0.8),
        ("press", (0x1D, 0x07, 200)),
        ("hold", 1.6),
        ("guard", (8, 25, 190, 34)),
        ("press", (0x1D, 0x04, 200)),
        ("hold", 2.6),
        ("press", (0x1D, 0x08, 200)),
        ("hold", 1.8),
        ("press", (0x1D, 0x08, 200)),
        ("hold", 1.8),
    ],
    # Home -> MENU -> APRS settings -> every row down to Cancel edits -> MENU -> Home.
    "aprs-menu": [
        ("hold", 1.0),
        ("key", "menu"),
        ("hold", 1.8),
        ("tap", (175, 56)),
        ("hold", 2.8),
        *[step for _ in range(14)
          for step in (("press", (0x1D, 0x07, 150)), ("hold", 0.38))],
        ("hold", 1.4),
        ("press", (0x1D, 0x08, 180)),
        ("hold", 2.4),
        ("tap", (300, 116)),
        ("hold", 2.0),
    ],
    # Home -> MENU -> Others -> Information -> Version (the About painter).
    "aprs-about": [
        ("hold", 1.0),
        ("key", "menu"),
        ("hold", 1.8),
        ("tap", (175, 29)),
        ("hold", 2.4),
        ("tap", (100, 29)),
        ("hold", 2.4),
        ("tap", (100, 65)),
        ("hold", 3.2),
    ],
    # Page recording companion: drives the head without a web tap, so the
    # mirror does not depend on the browser and the renderer can lag safely.
    "bridge-head": [
        ("hold", 2.0),
        ("press", (0x03, 0x0D, 180)),     # touch the APRS half -> Last Heard
        ("hold", 2.5),
        ("press", (0x1D, 0x07, 200)),
        ("hold", 0.8),
        ("press", (0x1D, 0x07, 200)),
        ("hold", 1.6),
        ("guard", (8, 25, 190, 34)),
        ("press", (0x1D, 0x04, 200)),
        ("hold", 2.6),
        ("press", (0x1D, 0x08, 200)),
        ("hold", 1.8),
        ("press", (0x1D, 0x08, 200)),
        ("hold", 2.0),
    ],
    # Starts on MENU > Modchip: focus the rows and return without pressing OK
    # (the OK touch zone would grant or revoke).
    "modchip": [
        ("hold", 1.2),
        ("guard", (8, 25, 190, 34)),
        ("press", (0x1D, 0x07, 180)),
        ("hold", 2.0),
        ("press", (0x1D, 0x06, 180)),
        ("hold", 2.2),
    ],
}

# Browser actions for the live page recording: (seconds after first frame,
# action, argument). "canvas" clicks the page's mirrored head at head-screen
# pixels the way a finger does (the page's own handler posts /api/touch);
# "row" clicks a heard-list row with a position to zoom the map; "key" clicks
# one of the page's hard-key buttons.
PAGE_CLIPS: dict[str, list[tuple[float, str, object]]] = {
    "bridge": [
        (1.5, "row", 0),                # heard list -> map zoom to that station
        (11.0, "tab", "raw"),           # heard list -> raw TNC2 log
        (14.0, "tab", "sta"),           # back to the heard list
    ],
}


class Xiao:
    def __init__(self, host: str):
        self.base = f"http://{host}"

    def _get(self, path: str, timeout: float = 5.0):
        req = urllib.request.Request(f"{self.base}{path}", headers={"Cache-Control": "no-store"})
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.status, r.headers, r.read()

    def fb(self, since: int):
        status, headers, body = self._get(f"/api/head/fb?since={since}")
        if status != 200:
            return None
        if len(body) != FB_BYTES:
            raise ValueError(f"framebuffer is {len(body)} bytes")
        return int(headers["X-Fb"]), body

    def status(self):
        return json.loads(self._get("/api/status")[2])

    def tap(self, x: int, y: int) -> int:
        req = urllib.request.Request(f"{self.base}/api/touch?x={x}&y={y}", data=b"", method="POST")
        with urllib.request.urlopen(req, timeout=5) as r:
            return int(json.loads(r.read())["id"])

    def key(self, name: str) -> int:
        req = urllib.request.Request(f"{self.base}/api/key?k={name}", data=b"", method="POST")
        with urllib.request.urlopen(req, timeout=5) as r:
            return int(json.loads(r.read())["id"])

    def settled(self, sent: int, timeout: float = 6.0) -> str:
        """Wait until the radio answers the tap/key we just queued."""
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            r = self.status().get("remote", {})
            if r.get("last_id") == sent:
                n = r["last_result"]
                return RESULTS[n] if n < len(RESULTS) else f"result {n}"
            if r.get("id") != sent:
                return "superseded"
            time.sleep(0.1)
        return "no answer (renderer running? remote control on?)"


def to_image(fb: bytes, scale: int) -> "Image.Image":
    """5120-byte head framebuffer -> 2-colour P image, ink at palette index 1.

    The head packs eight *vertical* pixels per byte (index `(y>>3)*320 + x`,
    LSB is the top pixel of the group, as the page's paintFb reads it), while
    PIL's "1" mode wants horizontal bytes, MSB first. Repack once.
    """
    rows = bytearray(W * H // 8)
    for band in range(H // 8):
        base, y0 = band * W, band * 8
        for x in range(W):
            bits = fb[base + x]
            if not bits:
                continue
            bit, row = 0x80 >> (x & 7), y0 * (W // 8) + (x >> 3)
            for dy in range(8):
                if bits >> dy & 1:
                    rows[row + dy * (W // 8)] |= bit
    mono = Image.frombytes("1", (W, H), bytes(rows)).convert("L")
    if scale != 1:
        mono = mono.resize((W * scale, H * scale), Image.NEAREST)
    # 255 = set bit = ink pixel; map ink to palette index 1.
    index = mono.point(lambda v: 1 if v else 0)
    out = Image.new("P", mono.size)
    out.putpalette(PALETTE)
    out.paste(index, (0, 0))
    return out


class Capture(threading.Thread):
    """Poll the page's framebuffer endpoint and keep every distinct frame."""

    def __init__(self, xiao: Xiao, interval: float = 0.04):
        super().__init__(daemon=True)
        self.xiao, self.interval = xiao, interval
        self.frames: list[tuple[float, bytes]] = []   # monotonic seconds, fb
        self.stop = threading.Event()
        self.errors = 0

    def run(self) -> None:
        count, last = -1, None
        while not self.stop.is_set():
            try:
                got = self.xiao.fb(count)
                self.errors = 0
            except (urllib.error.URLError, TimeoutError, ConnectionError, ValueError) as e:
                self.errors += 1
                if self.errors in (1, 20):
                    print(f"capture: {e}", file=sys.stderr, flush=True)
                time.sleep(0.5)
                continue
            if got:
                count, fb = got
                if fb != last:
                    self.frames.append((time.monotonic(), fb))
                    last = fb
            time.sleep(self.interval)

    def segments(self) -> list[tuple[float, float, bytes]]:
        """(start, end, fb), identical frames already merged."""
        now = time.monotonic()
        return [(t, self.frames[i + 1][0] if i + 1 < len(self.frames) else now, fb)
                for i, (t, fb) in enumerate(self.frames)]


def gif(segments, path: Path, scale: int, lead: float = 0.6, tail: float = 1.4,
        cap: float = 1.0) -> dict:
    """Write a GIF that keeps recorded timing, with long idles capped."""
    t0 = segments[0][0]
    frames, durations = [], []
    for i, (start, end, fb) in enumerate(segments):
        hold = end - start
        if i == 0:
            hold = lead                          # breathing room before the action
        durations.append(max(20, min(int(cap * 1000), int(hold * 1000))))
        frames.append(to_image(fb, scale))
    durations[-1] = int(tail * 1000)
    path.parent.mkdir(parents=True, exist_ok=True)
    frames[0].save(path, save_all=True, append_images=frames[1:], duration=durations,
                   loop=0, optimize=True, disposal=1)
    return {"frames": len(frames), "seconds": sum(durations) / 1000,
            "bytes": path.stat().st_size}


def press(dev: str, cls: int, code: int, hold_ms: int) -> None:
    """Write a head event pair over RTS05, hold it, then release it."""
    with Presser(dev) as p:
        p.send(cls, code, hold_ms)


class Presser:
    """One RTS05 owner for the whole clip; a press is a two-byte RAM write."""

    def __init__(self, dev: str):
        self.dev, self.port = dev, None

    def __enter__(self) -> "Presser":
        sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
        import dbg

        self.dbg = dbg
        self.port = dbg.Port(self.dev, 9600)
        ident = self.port.request("P")
        if not ident or not ident.startswith("pNI7O"):
            self.__exit__()
            raise SystemExit(f"unexpected identity {ident!r}")
        self.port.learn_version(ident)
        self.port.layout = dict(self.port.layout, read=32, write=16)
        return self

    def __exit__(self, *_exc) -> None:
        if self.port:
            self.port.close()
            self.port = None

    def send(self, cls: int, code: int, hold_ms: int) -> None:
        self.dbg.write_pool(self.port, HELD, bytes([cls, code]))
        time.sleep(hold_ms / 1000)
        self.dbg.write_pool(self.port, HELD, b"\0\0")
        held = self.dbg.peek(self.port, HELD, 2)
        print(f"press {cls:02x}:{code:02x} for {hold_ms} ms, released (event pair {held.hex()})")
        if held != b"\0\0":
            raise SystemExit("event pair did not clear; stopping before the next step")


INK_FRACTION = 0.5


def _open(fd: int) -> bool:
    try:
        os.fstat(fd)
        return True
    except OSError:
        return False


def _above(fds: tuple[int, ...]) -> tuple[int, ...]:
    """Copy descriptors above 9 (close-on-exec) and close the originals."""
    moved = tuple(fcntl.fcntl(fd, fcntl.F_DUPFD_CLOEXEC, 10) for fd in fds)
    for fd in fds:
        os.close(fd)
    return moved


def ink(fb: bytes, box: tuple[int, int, int, int]) -> float:
    """Fraction of set (ink) pixels in a screen rectangle."""
    x0, y0, x1, y1 = box
    total = on = 0
    for y in range(y0, y1):
        for x in range(x0, x1):
            total += 1
            on += (fb[(y >> 3) * W + x] >> (y & 7)) & 1
    return on / max(total, 1)


def guard_inverted(xiao: Xiao, box: tuple[int, int, int, int]) -> None:
    """Refuse to continue unless the rectangle is inverted (a focused row).

    A clip presses SELECT to open the focused station. If a previous press had
    not landed, focus could still be on a button, so the clip stops instead of
    guessing; nothing is sent after a failed guard.
    """
    time.sleep(0.4)
    got = xiao.fb(-1)
    if not got:
        raise SystemExit("guard: no frame")
    frac = ink(got[1], box)
    print(f"guard: {frac:.0%} ink in {box} (need >= {INK_FRACTION:.0%} for an inverted row)")
    if frac < INK_FRACTION:
        raise SystemExit("guard failed: the focused row is not inverted; not pressing SELECT")


def shot(xiao: Xiao, path: Path, scale: int, settle: float) -> None:
    time.sleep(settle)
    got = xiao.fb(-1)
    if not got:
        raise SystemExit("no frame yet (is tools/headsim/live.py running?)")
    path.parent.mkdir(parents=True, exist_ok=True)
    to_image(got[1], scale).save(path)
    print(f"{path} (fb {got[0]})")


def run_steps(xiao: Xiao, name: str, dev: str) -> None:
    """Play a clip's steps against the radio (shared by --clip and --page-clip)."""
    steps = CLIPS[name]
    with Presser(dev) as presses:
        for i, (kind, arg) in enumerate(steps, 1):
            print(f"[{i}/{len(steps)}] {kind}", flush=True)
            if kind == "tap":
                x, y = arg
                print(f"  tap {x},{y} -> {xiao.settled(xiao.tap(x, y))}", flush=True)
            elif kind == "key":
                print(f"  key {arg} -> {xiao.settled(xiao.key(arg))}", flush=True)
            elif kind == "press":
                presses.send(*arg)
            elif kind == "guard":
                guard_inverted(xiao, arg)
            elif kind == "hold":
                time.sleep(float(arg))
            else:
                raise SystemExit(f"unknown step {kind!r} in clip {name}")


def run_clip(xiao: Xiao, name: str, out: Path, scale: int, settle: float,
             png_dir: Path | None, dev: str) -> None:
    cap = Capture(xiao)
    cap.start()
    time.sleep(settle)                      # let the capture see the start screen
    run_steps(xiao, name, dev)
    cap.stop.set()
    cap.join(timeout=2)
    if not cap.frames:
        raise SystemExit("captured nothing (check --xiao and live.py)")
    segs = cap.segments()
    if png_dir:
        for i, (_, _, fb) in enumerate(segs):
            shot_path = png_dir / f"{i:03d}.png"
            shot_path.parent.mkdir(parents=True, exist_ok=True)
            to_image(fb, scale).save(shot_path)
    info = gif(segs, out, scale)
    print(f"{out}: {info['frames']} frames, {info['seconds']:.1f} s, "
          f"{info['bytes'] / 1024:.0f} KiB ({len(cap.frames)} captured)")


def page_action(cdp: "CDP", kind: str, arg: object) -> object:
    """Click the page itself through CDP, as the page's own event handlers do."""
    if kind == "canvas":
        x, y = arg
        expr = (
            "(()=>{const l=document.getElementById('lcd'),b=l.getBoundingClientRect();"
            "l.dispatchEvent(new MouseEvent('click',{clientX:b.left+"
            f"{x}*b.width/320,clientY:b.top+{y}*b.height/128,bubbles:true}}));"
            f"return [Math.round(b.left+{x}*b.width/320),Math.round(b.top+{y}*b.height/128)];}})()"
        )
    elif kind == "key":
        if arg not in ("menu", "home", "dr", "quick"):
            raise SystemExit(f"unknown page key {arg!r}")
        expr = (
            f"(()=>{{const b=document.querySelector('.keys button[data-k=\"{arg}\"]');"
            "if(!b) return 'missing'; b.click(); return 'ok';})()"
        )
    elif kind == "row":
        index = int(arg)
        # Only rows whose station has a position zoom the map; pick among those
        # so a positionless frame (object, status) at the top cannot make the
        # click a no-op.
        expr = (
            "(()=>{const rows=[...document.querySelectorAll('#list .row[data-n]')]"
            ".filter(r=>{const s=r.querySelector('.sym'); return !s||s.textContent!=='\u00b7';});"
            f"const r=rows[{index}]; if(!r) return null; r.click(); return r.dataset.n;}})()"
        )
    elif kind == "tab":
        if arg not in ("sta", "raw"):
            raise SystemExit(f"unknown page tab {arg!r}")
        expr = f"(()=>{{document.getElementById('t{arg.capitalize()}').click(); return 'ok';}})()"
    else:
        raise SystemExit(f"unknown page action {kind!r}")
    result = cdp.call("Runtime.evaluate", {"expression": expr, "returnByValue": True})
    return result.get("result", {}).get("value")


def page(xiao: Xiao, out: Path, chrome: str | None, view: tuple[int, int],
         crop: tuple[int, int, int, int] | None, frames: int, interval: float,
         settle: float, colors: int, profile: Path, clip: str | None = None,
         dev: str = "/dev/ttyUSB0", page_demo: str | None = None) -> None:
    """Record the XIAO web page itself: one browser, CDP screenshots, one GIF.

    Chrome is driven over `--remote-debugging-pipe` (no websocket client), so a
    clip is a single page instance: the heard list keeps its stored history and
    the map tiles are not reloaded between frames. With `clip`, the radio is
    driven through that clip while the page is captured, so the mirrored head
    and the heard list move in the recording. With `page_demo`, the recorded
    page is clicked instead: canvas taps, heard-list rows and hard-key buttons.
    """
    exe = chrome or find_chrome()
    if not exe:
        raise SystemExit("no chromium found: pass --chrome /path/to/chrome")
    profile.mkdir(parents=True, exist_ok=True)
    shots = []
    failure: list[BaseException] = []
    with CDP(exe, profile, view) as cdp:
        cdp.call("Page.enable")
        cdp.call("Page.navigate", {"url": f"{xiao.base}/"})
        time.sleep(settle)

        def drive():
            try:
                run_steps(xiao, clip, dev)
            except BaseException as exc:        # a failed step must not fake a clip
                failure.append(exc)

        worker = threading.Thread(target=drive, daemon=True) if clip else None
        if worker:
            worker.start()
        actions = list(PAGE_CLIPS.get(page_demo, [])) if page_demo else []
        t0 = time.monotonic()
        for i in range(frames):
            target = t0 + i * interval
            while actions and actions[0][0] <= i * interval:
                when, kind, arg = actions.pop(0)
                wait = t0 + when - time.monotonic()
                if wait > 0:
                    time.sleep(wait)
                print(f"page action {kind} {arg} -> {page_action(cdp, kind, arg)}", flush=True)
            wait = target - time.monotonic()
            if wait > 0:
                time.sleep(wait)
            png = cdp.call("Page.captureScreenshot", {"format": "png"}, timeout=30)["data"]
            shots.append(Image.open(io.BytesIO(base64.b64decode(png))).convert("RGB"))
            print(f"page frame {i + 1}/{frames}", flush=True)
        if worker:
            worker.join(timeout=60)
            if failure:
                raise SystemExit(f"page clip step failed: {failure[0]}")
        cdp.call("Browser.close")
    if crop:
        shots = [im.crop(crop) for im in shots]
    palette = shots[0].quantize(colors=colors, method=Image.Quantize.MEDIANCUT,
                                dither=Image.Dither.NONE)
    gif_frames = [im.quantize(palette=palette, dither=Image.Dither.NONE) for im in shots]
    out.parent.mkdir(parents=True, exist_ok=True)
    gif_frames[0].save(out, save_all=True, append_images=gif_frames[1:],
                       duration=int(interval * 1000), loop=0, optimize=True)
    print(f"{out}: {len(gif_frames)} frames, {len(gif_frames) * interval:.1f} s, "
          f"{out.stat().st_size / 1024:.0f} KiB, {colors} colours")


def find_chrome() -> str | None:
    for pattern in ("~/.cache/ms-playwright/chromium-*/chrome-linux*/chrome",
                    "~/.cache/ms-playwright/chromium-*/chrome-linux/chrome"):
        found = sorted(Path(p) for p in glob.glob(str(Path(pattern).expanduser())))
        if found:
            return str(found[-1])
    return shutil.which("chromium") or shutil.which("google-chrome-stable") or shutil.which("chrome")


class CDP:
    """Minimal Chrome DevTools Protocol client over --remote-debugging-pipe.

    Chrome wants the protocol on fds 3 and 4, so the pipe ends are moved there
    around the spawn and the parent's own 3/4 (if any) are restored after it.
    """

    def __init__(self, chrome: str, profile: Path, view: tuple[int, int]):
        self.seq = 0
        self.session = None
        self._buf = b""
        # Chrome wants the protocol on fds 3 and 4. Move every pipe end above
        # them first, borrow 3/4 for the spawn, then give the parent its own
        # 3/4 back, so no descriptor is closed twice or inherited wrongly.
        read_r, read_w = _above(os.pipe())
        write_r, write_w = _above(os.pipe())
        saved = {fd: _above((fd,))[0] if _open(fd) else None for fd in (3, 4)}
        os.dup2(read_r, 3)
        os.dup2(write_w, 4)
        try:
            self.proc = subprocess.Popen(
                [chrome, "--headless=new", "--disable-gpu", "--no-sandbox", "--hide-scrollbars",
                 "--force-device-scale-factor=1", f"--window-size={view[0]},{view[1]}",
                 "--remote-debugging-pipe", f"--user-data-dir={profile}"],
                close_fds=False, stdin=subprocess.DEVNULL,
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        finally:
            for fd in (3, 4):
                os.close(fd)
                if saved[fd] is not None:
                    os.dup2(saved[fd], fd)
                    os.close(saved[fd])
        os.close(read_r)
        os.close(write_w)
        self._r, self._w = write_r, read_w
        target = self.call("Target.createTarget", {"url": "about:blank"})["targetId"]
        self.session = self.call("Target.attachToTarget", {"targetId": target,
                                                           "flatten": True})["sessionId"]
        self.call("Emulation.setDeviceMetricsOverride",
                  {"width": view[0], "height": view[1], "deviceScaleFactor": 1, "mobile": False})

    def __enter__(self):
        return self

    def __exit__(self, *_exc):
        try:
            self.call("Browser.close", timeout=5)
        except (OSError, TimeoutError):
            self.proc.kill()
        for fd in (self._w, self._r):
            try:
                os.close(fd)
            except OSError:
                pass

    def _write(self, msg: dict) -> None:
        os.write(self._w, json.dumps(msg).encode() + b"\0")

    def _read(self, timeout: float) -> dict:
        end = time.monotonic() + timeout
        while True:
            if b"\0" in self._buf:
                raw, self._buf = self._buf.split(b"\0", 1)
                return json.loads(raw)
            left = end - time.monotonic()
            if left <= 0:
                raise TimeoutError("no CDP reply")
            ready, _, _ = select.select([self._r], [], [], left)
            if not ready:
                raise TimeoutError("no CDP reply")
            chunk = os.read(self._r, 65536)
            if not chunk:
                raise OSError("chrome closed the pipe")
            self._buf += chunk

    def call(self, method: str, params: dict | None = None, timeout: float = 15) -> dict:
        self.seq += 1
        msg = {"id": self.seq, "method": method, "params": params or {}}
        if self.session and not method.startswith("Target.") and method != "Browser.close":
            msg["sessionId"] = self.session
        self._write(msg)
        while True:
            reply = self._read(timeout)
            if reply.get("id") != self.seq:
                continue                        # event, not our reply
            if "error" in reply:
                raise SystemExit(f"CDP {method}: {reply['error']}")
            return reply.get("result", {})


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--xiao", required=True, help="XIAO host or IP")
    ap.add_argument("--shot", type=Path, help="write the current rendered screen as PNG and exit")
    ap.add_argument("--tap", help="send a tap at x,y (head-screen pixels) and report the result")
    ap.add_argument("--key", choices=("quick", "menu"), help="send a whitelisted hard key")
    ap.add_argument("--press", help="head event pair over RTS05: cls:code[,hold_ms] (default 200 ms)")
    ap.add_argument("--dev", default="/dev/ttyUSB0", help="RTS05 debug port for --press")
    ap.add_argument("--clip", choices=sorted(CLIPS) or None, help="record a named clip to --out")
    ap.add_argument("--out", type=Path, help="GIF path for --clip")
    ap.add_argument("--scale", type=int, default=3, help="integer nearest-neighbour scale (default 3)")
    ap.add_argument("--settle", type=float, default=1.2, help="seconds to capture before the first step")
    ap.add_argument("--png-dir", type=Path, help="also dump each captured segment as PNG")
    ap.add_argument("--page", action="store_true", help="record the XIAO web page instead of the head")
    ap.add_argument("--chrome", help="chrome/chromium binary for --page")
    ap.add_argument("--view", default="1280x820", help="browser viewport for --page")
    ap.add_argument("--crop", help="page crop x0,y0,x1,y1 (default: whole viewport)")
    ap.add_argument("--frames", type=int, default=10, help="--page screenshots (default 10)")
    ap.add_argument("--interval", type=float, default=1.0, help="seconds between --page frames")
    ap.add_argument("--page-clip", choices=sorted(CLIPS) or None, help="drive a clip during --page")
    ap.add_argument("--page-demo", choices=sorted(PAGE_CLIPS) or None,
                    help="click the recorded page itself during --page")
    ap.add_argument("--colors", type=int, default=128, help="--page GIF palette size")
    args = ap.parse_args()

    if Image is None and (args.shot or args.clip or args.page):
        raise SystemExit("Pillow is missing: run with system python3, or pip install pillow")

    xiao = Xiao(args.xiao)
    if args.page:
        view = tuple(int(v) for v in args.view.lower().split("x"))
        crop = tuple(int(v) for v in args.crop.split(",")) if args.crop else None
        page(xiao, args.out or Path("work/capture/xiao-page.gif"), args.chrome, view, crop,
             args.frames, args.interval, args.settle, args.colors,
             Path("work/capture/xiao-page-profile"), args.page_clip, args.dev, args.page_demo)
    if args.shot:
        shot(xiao, args.shot, args.scale, args.settle)
    if args.tap:
        x, y = (int(v) for v in args.tap.split(","))
        print(f"tap {x},{y} -> {xiao.settled(xiao.tap(x, y))}")
    if args.key:
        print(f"key {args.key} -> {xiao.settled(xiao.key(args.key))}")
    if args.press:
        pair, _, hold = args.press.partition(",")
        cls, code = (int(v, 16) for v in pair.split(":"))
        press(args.dev, cls, code, int(hold or 200))
    if args.clip:
        run_clip(xiao, args.clip, args.out or Path(f"work/capture/{args.clip}.gif"),
                 args.scale, args.settle, args.png_dir, args.dev)
    if not any((args.shot, args.tap, args.key, args.press, args.clip, args.page)):
        ap.print_help()
    return 0


if __name__ == "__main__":
    sys.exit(main())

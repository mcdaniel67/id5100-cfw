"""DMR capture reader against a simulated radio. No serial port is opened."""
import contextlib
import io
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
from unittest.mock import patch
import wave

from test_dmr_calls import A, B, END, EXPECTED, IDLE
from test_dmr_slice import pulse_clip
from tools import dmr_capture as dc
from tools.aprs.dmr_calls import events
from tools.aprs.dmr_slice import acquire, read_clip

SLOT = 0x1EA00
CLIP = bytes((i * 37 + i // 256) & 255 for i in range(dc.SAMPLES))
WRITE = "W0001B747D1"


class Radio:
    """Debug replies plus the recorder's documented states, one step a request."""

    def __init__(self, clip=CLIP, ready=False, count=0):
        self.layout = dc.dbg.LAYOUTS["4"]
        self.mem = bytearray(0x20000)
        self.clip, self.log, self.hook, self.closed = clip, [], None, False
        self.accept, self.speed = True, 1000
        for at, data in ((0x1C000, b"NI7O"), (0x1C3F0, b"SVC1"),
                         (0x1C3C8, bytes.fromhex("0101000500000004")),
                         (0x1C310, b"RUN1"), (0x1C344, b"\0\4"),
                         (0x670, (440725000).to_bytes(4, "big")),
                         (dc.BLK, b"ARX1\1\1")):
            self.put(at, data)
        self.put32(0x40, SLOT)
        self.put32(0x4C, count)
        self.mem[dc.BLK + 0x46] = 4
        if ready:
            self.mem[dc.BLK + 0x46] = 6
            self.put(dc.BLK + 0x44, (2560).to_bytes(2, "big"))

    def put(self, at, data):
        self.mem[at:at + len(data)] = data

    def put32(self, offset, value):
        self.put(dc.BLK + offset, value.to_bytes(4, "big"))

    def get(self, offset, n):
        return int.from_bytes(self.mem[dc.BLK + offset:dc.BLK + offset + n], "big")

    @property
    def state(self):
        return self.mem[dc.BLK + 0x46]

    def interrupt(self):
        """The receiver restarted: clip wiped, recorder idle, count unchanged."""
        self.put(SLOT, bytes(dc.SAMPLES))
        self.put(dc.BLK + 0x44, b"\0\0\4\0")

    def step(self):
        block = dc.BLK
        if self.state == 5:
            pos = self.get(0x44, 2)
            end = min(pos + self.speed, dc.SAMPLES)
            self.put(SLOT + pos, self.clip[pos:end])
            self.put(block + 0x44, end.to_bytes(2, "big"))
            if end == dc.SAMPLES:
                self.mem[block + 0x46] = 6
                self.put32(0x4C, (self.get(0x4C, 4) + 1) & 0xFFFFFFFF)
        elif self.mem[block + 0x47] == 0xD1 and self.accept:
            self.put(block + 0x44, b"\0\0\5\0")

    def request(self, payload, timeout=0, tries=0):
        self.log.append(payload)
        at = int(payload[1:9], 16)
        if payload[0] == "R":
            n = int(payload[9:], 16)
            assert n <= 120
            reply = f"r{at:08X}{self.mem[at:at + n].hex().upper()}"
        else:
            data = bytes.fromhex(payload[9:])
            self.put(at, data)
            reply = f"w{at:08X}{len(data):02X}"
        if self.hook:
            reply = self.hook(self, payload, reply)
        self.step()
        return reply

    def close(self):
        self.closed = True

    @property
    def writes(self):
        return [p for p in self.log if p[0] != "R"]


def clip_read(payload):
    return payload[0] == "R" and SLOT <= int(payload[1:9], 16) < SLOT + dc.SAMPLES


class CaptureTests(unittest.TestCase):
    def setUp(self):
        clock = [0.0]
        for name, fake in (("sleep", lambda s: clock.__setitem__(0, clock[0] + s)),
                           ("monotonic", lambda: clock[0])):
            mock = patch.object(dc.time, name, fake)
            mock.start()
            self.addCleanup(mock.stop)

    def refused(self, radio, text, writes=()):
        with self.assertRaisesRegex(dc.CaptureError, text):
            dc.capture(radio)
        self.assertEqual(radio.writes, list(writes))

    def test_busy_wait(self):
        radio = Radio()
        with self.assertRaisesRegex(dc.CaptureError, "busy indication"):
            dc.capture(radio, busy_wait=1)
        self.assertFalse(radio.writes)
        radio.mem[0x685] = 0x80
        self.assertEqual(dc.capture(radio, busy_wait=1), (1, CLIP))
        self.assertEqual(radio.writes, [WRITE])

    def test_retune_while_waiting(self):
        radio = Radio()
        def retune(r, payload, reply):
            if payload == "R0000068501":
                r.mem[dc.SESSION_AT + 3] = 0
                return "r0000068580"
            return reply
        radio.hook = retune
        with self.assertRaisesRegex(dc.CaptureError, "channel 6"):
            dc.capture(radio, busy_wait=1)
        self.assertFalse(radio.writes)

    def test_capture_from_idle_ready_and_counter_wrap(self):
        for ready, count, expected in ((False, 0, 1), (True, 7, 8), (True, 0xFFFFFFFF, 0)):
            radio = Radio(ready=ready, count=count)
            self.assertEqual(dc.capture(radio), (expected, CLIP))
            self.assertEqual(radio.writes, [WRITE])
            self.assertEqual(sum(map(clip_read, radio.log)), 2 * 22)

    def test_wrong_radio_state_refused_before_any_write(self):
        cases = [
            (0x1C000, b"\0", "service"), (0x1C3F0, b"\0", "service"),
            (0x1C310, b"\0", "transmitter status"), (0x1C345, b"\3", "transmitter status"),
            (0x1C31B, b"\1", "armed"), (0x1C318, b"\1", "armed"),
            (0x1C32C, b"\1", "not idle"), (0x1C32C, b"\5", "not idle"),
            (0x1C341, b"\x10", "not idle"), (0x1C341, b"\x80", "not idle"),
            (0x1C340, b"\2", "not idle"),
            (0x12422, b"\x80", "transmitting"), (0x675, b"\x80", "transmitting"),
            (0x695, b"\x80", "transmitting"), (0x11FDD, b"\1", "transmitting"),
            (0x670, (440725005).to_bytes(4, "big"), "440.725"),
            (0x1B700, b"X", "control block"), (0x1B704, b"\0", "not running"),
            (0x1B705, b"\5", "not running"), (0x1B707, b"\1", "not running"),
            (0x1B724, b"\0\1\xEA\0", "not active"), (0x1B740, bytes(4), "not active"),
            (0x1B740, b"\0\1\xE7\xFF", "not active"), (0x1B740, b"\0\1\xEE\1", "not active"),
            (0x1B746, b"\3", "not active"), (0x1B746, b"\6", "position"),
            (0x1B744, b"\xFF", "position"), (0x1B746, b"\5", "in progress"),
            (0x1B747, b"\xD1", "pending"), (0x1B747, b"\1", "pending"),
        ]
        cases += [(0x1C3C8 + i, bytes([v ^ 1]), "channel 6")
                  for i, v in enumerate(dc.SESSION)]
        cases.append((0x1C3CF, b"\6", "channel 6"))      # TX-capable flag added
        for at, data, text in cases:
            with self.subTest(at=hex(at), data=data):
                radio = Radio()
                radio.accept = radio.speed = 0
                radio.put(at, data)
                self.refused(radio, text)

    def test_other_protocols_refused_without_traffic(self):
        for version in "123":
            radio = Radio()
            radio.layout = dc.dbg.LAYOUTS[version]
            self.refused(radio, "NI7O4")
            self.assertEqual(radio.log, [])

    def test_interruptions_while_recording(self):
        def restart(r):
            r.interrupt()

        def rerecord(r):
            r.put(dc.BLK + 0x44, b"\0\1\5\0")

        def recount(r):
            r.put32(0x4C, 9)

        def overrun(r):
            r.put32(0x10, 1)

        def extra(r):
            r.mem[dc.REQUEST_AT] = 0xD1

        def moved(r):
            r.put32(0x40, SLOT + 4)

        def stopped(r):
            r.mem[dc.BLK + 5] = 5

        def released(r):
            r.put(dc.BLK + 0x40, bytes(8))
        for change, text in ((restart, "interrupted"), (rerecord, "interrupted"),
                             (recount, "interrupted"), (overrun, "lost samples"),
                             (extra, "another"), (moved, "restarted"),
                             (stopped, "not running"), (released, "not active")):
            with self.subTest(change=change.__name__):
                radio = Radio()
                seen = []

                def hook(r, payload, reply):
                    if r.state == 5 and payload.startswith("R0001B700"):
                        seen.append(1)
                        if len(seen) == 3:      # after good recording polls
                            change(r)
                    return reply
                radio.hook, radio.speed = hook, 200
                self.refused(radio, text, [WRITE])
                self.assertFalse(any(map(clip_read, radio.log)))

    def test_skipped_sequence_number(self):
        radio = Radio()
        radio.speed = dc.SAMPLES                # ready before the first poll

        def hook(r, payload, reply):
            if payload == WRITE:
                r.put32(0x4C, 1)                # a second capture will finish as 2
                r.step()
            return reply
        radio.hook = hook
        self.refused(radio, "interrupted", [WRITE])

    def test_changes_while_reading_the_clip(self):
        def rerun(r):
            r.put32(0x4C, 2)

        def wipe(r):
            r.interrupt()

        def tune(r):
            r.mem[0x1C3CB] = 0

        def arm(r):
            r.mem[0x1C31B] = 1

        def ptt(r):
            r.mem[0x675] = 0x80
        for change, text in ((rerun, "changed while"), (wipe, "changed while"),
                             (tune, "channel 6"), (arm, "armed"), (ptt, "transmitting")):
            with self.subTest(change=change.__name__):
                radio = Radio()

                def hook(r, payload, reply):
                    if sum(map(clip_read, r.log)) == 44:
                        change(r)
                    return reply
                radio.hook = hook
                self.refused(radio, text, [WRITE])

    def test_corrupted_byte_in_either_read(self):
        for target in (1, 22, 23, 44):
            radio = Radio()

            def hook(r, payload, reply):
                if clip_read(payload) and sum(map(clip_read, r.log)) == target:
                    return reply[:-1] + ("0" if reply[-1] != "0" else "1")
                return reply
            radio.hook = hook
            self.refused(radio, "differ", [WRITE])

    def test_short_reply_rejected(self):
        radio = Radio()
        radio.hook = lambda r, payload, reply: reply[:-2] if clip_read(payload) else reply
        self.refused(radio, "short read", [WRITE])

    def test_request_reply_lost_or_refused(self):
        for answer, text in ((None, "not acknowledged"), ("eA", "refused"),
                             ("w0001B74801", "refused"), ("r0001B70000", "refused")):
            radio = Radio()
            radio.hook = lambda r, payload, reply: answer if payload == WRITE else reply
            self.refused(radio, text, [WRITE])

    def test_timeouts(self):
        radio = Radio()
        radio.accept = False
        self.refused(radio, "still pending", [WRITE])
        radio = Radio()
        radio.speed = 0
        self.refused(radio, "did not finish", [WRITE])

    def run_main(self, radio, *args):
        out = io.StringIO()
        with patch.object(dc.dbg, "open_port", return_value=radio) as opened, \
                contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
            try:
                code = dc.main(list(args))
            except SystemExit as exc:
                code = exc.code
        return code, opened, out.getvalue()

    def test_wav_scaling_and_no_overwrite(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "clip.wav"
            radio = Radio()
            code, _, text = self.run_main(radio, "-o", str(path))
            self.assertEqual(code, 0)
            self.assertIn("capture 1: 2560 samples", text)
            self.assertTrue(radio.closed)
            with wave.open(str(path)) as w:
                self.assertEqual(w.getparams()[:4], (1, 2, 9600, 2560))
                pcm = struct.unpack("<2560h", w.readframes(2560))
            self.assertEqual(pcm, tuple((v - 128) * 256 for v in CLIP))
            before = path.read_bytes()
            code, opened, _ = self.run_main(Radio(), "-o", str(path))
            self.assertEqual(code, 2)
            opened.assert_not_called()
            with self.assertRaises(FileExistsError):
                dc.save(path, CLIP)
            self.assertEqual(path.read_bytes(), before)

    def test_failures_leave_no_file_and_close_port(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "clip.wav"
            for reply in (None, "rGARBAGE!", "eA"):
                radio = Radio()
                radio.hook = lambda r, payload, good: reply if clip_read(payload) else good
                code, _, _ = self.run_main(radio, "-o", str(path))
                self.assertIsInstance(code, str)
                self.assertTrue(radio.closed)
                self.assertFalse(path.exists())
            with patch.object(dc.wave.Wave_write, "writeframes", side_effect=OSError), \
                    self.assertRaises(OSError):
                dc.save(path, CLIP)
            self.assertFalse(path.exists())

    def test_synthetic_calls_survive_capture(self):
        stream = A + B + END + IDLE * 6
        pcm = struct.unpack(f"<{2 * len(stream)}h", pulse_clip(stream, 2, 0.25))
        clip = bytes(max(0, min(255, round((v - 5700) / 100) + 128)) for v in pcm)
        clip = clip[:dc.SAMPLES]
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(__file__).resolve().parents[1]
            sampler = Path(tmp) / "sampler"
            subprocess.run(["cc", "-std=c11", "-O1", "-Wall", "-Wextra", "-Werror",
                            root / "tests/dmr_sampler.c", root / "target/modules/aprsrx/afsk.c",
                            "-o", sampler], check=True)
            adc = struct.pack(f">{dc.SAMPLES}H",
                              *(round((v - 5700) / 100) + 310 for v in pcm[:dc.SAMPLES]))
            recorded = subprocess.check_output([sampler], input=adc)
            self.assertEqual(recorded, clip)
            path = Path(tmp) / "calls.wav"
            code, _, _ = self.run_main(Radio(recorded), "-o", str(path))
            self.assertEqual(code, 0)
            result = acquire(*read_clip(path.read_bytes()))
        self.assertIsNotNone(result)
        self.assertEqual(list(events(result.dibits)), EXPECTED)


if __name__ == "__main__":
    unittest.main()

"""Synthetic 2560-sample, 9600 Hz, 8-bit clips: partial bursts and long idle.

A clip lasts 266.7 ms, just under nine bursts. Samples are unsigned 8-bit,
centered on 128 and clipped at 0 and 255, then expanded to signed 16-bit for
the decoder. This is the format of tools/dmr_capture.py. No recorded traffic.
Noise is Gaussian per sample, in deviation steps (outer levels are +/-3).
"""

import random
import struct
import unittest

import test_dmr_slot
from dmr_fixture import burst
from test_dmr_calls import frame
from test_dmr_slice import pulse_clip
from tools.aprs.dmr_calls import Event, events
from tools.aprs.dmr_slice import acquire

SAMPLES = 2560
SYMBOLS = SAMPLES // 2
# Counts per deviation step. Filtered peaks reach about 5.2 steps, so this fits
# in 8 bits without clipping. The radio's real scale has not been measured.
STEP = 20
# The slicer tries timing in quarter samples. This is midway between two tries.
OFF_GRID = 0.125

HEADER = frame(1, burst(123456, 91, 7, 1))
END = frame(1, burst(123456, 91, 7, 2))
OTHER = frame(2, burst(654321, 3100, 7, 1))
IDLE = {slot: frame(slot, test_dmr_slot.burst(7, 9)) for slot in (1, 2)}

# A partial burst, a call, 120 ms without a signal, its end, a partial burst.
BEFORE = OTHER[80:] + HEADER + IDLE[2]
AFTER = END + IDLE[2] + HEADER
GAP = 4 * 144
CALL = Event(64 + 66, "header", 1, 7, 123456, 91)
OVER = Event(len(BEFORE) + GAP + 66, "terminator", 1, 7, 123456, 91)


def shape(symbols, delay):
    """Pulse-shaped levels in deviation steps."""
    pcm = pulse_clip(symbols, 2, delay)
    return [(x - 5700) / 2100 for x in struct.unpack(f"<{len(pcm) // 2}h", pcm)]


def decode(levels, seed, noise, center=128, step=STEP):
    """Add noise, quantize to 8 bits, expand and decode. None is open squelch."""
    rng = random.Random(seed)
    clip = bytearray()
    for level in levels:
        value = (rng.gauss(128, 4 * step) if level is None
                 else center + step * (level + rng.gauss(0, noise)))
        clip.append(min(255, max(0, round(value))))
    assert len(clip) == SAMPLES
    result = acquire(struct.pack(f"<{SAMPLES}h", *((x - 128) << 8 for x in clip)))
    return [] if result is None else list(events(result.dibits))


def gap_clip(delay=OFF_GRID, restart=0.0, idle=0.0, mask=0):
    levels = (shape([d ^ mask for d in BEFORE], delay) + [idle] * (2 * GAP)
              + shape([d ^ mask for d in AFTER], delay + restart))
    return levels[:SAMPLES]


class LongClipTests(unittest.TestCase):
    def near(self, found, expected):
        """Compare events. The chosen sampling phase may move offsets by one."""
        self.assertEqual(len(found), len(expected), found)
        for a, b in zip(found, expected):
            self.assertAlmostEqual(a.offset, b.offset, delta=1)
            self.assertEqual((a.event, a.slot, a.color_code, a.source, a.talkgroup),
                             (b.event, b.slot, b.color_code, b.source, b.talkgroup))

    def test_long_idle_without_signal(self):
        for mask in (0, 2):
            for quarter in range(8):
                with self.subTest(mask=mask, quarter=quarter):
                    levels = gap_clip(quarter / 4 + OFF_GRID, mask=mask)
                    self.near(decode(levels, quarter, 0.1), [CALL, OVER])

    def test_long_idle_with_open_squelch_and_carrier_offset(self):
        levels = gap_clip(idle=None)
        for center in (108, 128, 148):
            for seed in range(4):
                with self.subTest(center=center, seed=seed):
                    self.near(decode(levels, seed, 0.1, center), [CALL, OVER])

    def test_every_partial_edge_with_idle_bursts(self):
        """Report exactly the voice bursts that are complete, with a neighbor."""
        frames = [HEADER, OTHER, IDLE[1], IDLE[2], IDLE[1], IDLE[2], IDLE[1],
                  IDLE[2], END, IDLE[2]]
        calls = {0: CALL, 1: Event(0, "header", 2, 7, 654321, 3100), 8: OVER}
        symbols = [d for data in frames for d in data]
        counts = set()
        for cut in range(0, 144, 7):
            with self.subTest(cut=cut):
                whole = [i for i in range(len(frames))
                         if i * 144 >= cut and (i + 1) * 144 <= cut + SYMBOLS]
                expected = [Event(i * 144 + 66 - cut, call.event, call.slot, 7,
                                  call.source, call.talkgroup)
                            for i, call in calls.items() if i in whole]
                found = decode(shape(symbols[cut:cut + SYMBOLS], OFF_GRID), cut, 0.1)
                self.near(found, expected)
                counts.add(len(found))
        self.assertEqual(counts, {1, 2})  # with and without the final burst

    def test_moderate_noise_keeps_calls(self):
        """Hold sensitivity over all timings. All 64 decoded when written."""
        found = sum(len(decode(gap_clip(seed / 16), seed, 0.3)) for seed in range(32))
        self.assertGreaterEqual(found, 60)

    def test_strong_noise_never_changes_a_call(self):
        """Losing events is allowed here. Inventing or altering one is not."""
        levels = gap_clip()
        for noise in (0.3, 0.5, 0.8, 1.5):
            for seed in range(8):
                with self.subTest(noise=noise, seed=seed):
                    for event in decode(levels, seed, noise):
                        self.near([event], [CALL if event.event == "header" else OVER])

    def test_clipped_samples(self):
        """Clipped peaks are harmless at first, then cost calls, never alter one."""
        levels = gap_clip()
        for seed in range(4):
            self.near(decode(levels, seed, 0.1, step=30), [CALL, OVER])
            for step, center in ((42, 128), (42, 148), (55, 128), (70, 168)):
                with self.subTest(step=step, center=center, seed=seed):
                    for event in decode(levels, seed, 0.1, center, step):
                        self.near([event], [CALL if event.event == "header" else OVER])

    def test_new_symbol_timing_after_idle(self):
        """One phase serves the whole clip, so one side may be lost, not both."""
        for restart in (0.25, 0.5, 1.0):
            with self.subTest(restart=restart):
                found = decode(gap_clip(0, restart), 1, 0.05)
                self.assertTrue(found)
                for event in found:
                    self.near([event], [CALL if event.event == "header" else OVER])

    def test_idle_only(self):
        for levels in ([0.0] * SAMPLES, [None] * SAMPLES):
            for seed in range(8):
                self.assertEqual(decode(levels, seed, 0.1), [])
        symbols = (IDLE[1] + IDLE[2]) * 5
        self.assertEqual(decode(shape(symbols[70:70 + SYMBOLS], OFF_GRID), 1, 0.1), [])


if __name__ == "__main__":
    unittest.main()

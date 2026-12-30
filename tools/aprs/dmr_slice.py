"""Slice a short WAV or raw mono signed little-endian 16-bit discriminator clip.

python3 -m tools.aprs.dmr_slice < clip.s16le | python3 -m tools.aprs.dmr_bursts

python3 -m tools.aprs.dmr_slice < snapshot.wav | python3 -m tools.aprs.dmr_slot

Raw default 9600 Hz (target/rx_sampler.h). Use --rate 19200, 24000 or 38400
for other captures. The clip must have stable symbol timing, gain and offset.
WAV uses the header rate. No speaker audio, resampling or clock tracking. Output is in
observed polarity.
No output unless two hard-decision repeater syncs align. Process separate
recordings separately, especially after a gap or retune.
"""

from __future__ import annotations

import argparse
import io
import json
import wave
import math
import sys
from array import array
from dataclasses import dataclass
from statistics import median

from .dmr_bursts import aligned
from .dmr_sync import DATA, VOICE, WIDTH

# ETSI TS 102 361-1 V2.7.1 §§10.2.1, 10.2.2.1 table 10.3.
# https://www.etsi.org/deliver/etsi_ts/102300_102399/10236101/02.07.01_60/ts_10236101v020701p.pdf#page=113
# Ascending levels -3, -1, +1, +3 map to 11, 10, 00, 01 respectively.
RATES = (9600, 19200, 24000, 38400)


@dataclass(frozen=True)
class Slice:
    phase: int  # first window start (mean) or integer part of first RRC centre
    method: str
    offset: float  # DC in PCM units
    unit: float  # positive gain per deviation step
    hits: int  # longest chain of exact SYNC matches
    dibits: bytes  # numeric 0..3


def _fit(values, offsets):
    # Every SYNC symbol uses an outer level. Group by its expected sign,
    # ignoring inner symbols elsewhere in the clip. Use the median so an
    # occasional wrong sign or large sample cannot dominate the estimate.
    low, high = [], []
    for start, kind in offsets.items():
        word = VOICE if kind == "voice" else DATA
        for i in range(WIDTH):
            negative = (word >> (2 * (WIDTH - 1 - i))) & 2
            (low if negative else high).append(values[start + i])
    a, b = median(low), median(high)
    return (a + b) / 2, (b - a) / 6


def _slice(value, offset, unit):
    delta = value - offset
    if delta < 0:
        return 3 if delta < -2 * unit else 2
    return 1 if delta > 2 * unit else 0


def _rrc(t):
    """Unit-symbol impulse, rolloff 0.2 from ETSI §10.2.2.2 (1920..2880 Hz)."""
    if t == 0:
        return 0.8 + 0.8 / math.pi
    if abs(t) == 1.25:
        return 0.2 / math.sqrt(2) * ((1 + 2/math.pi) * math.sin(1.25*math.pi)
                                     + (1 - 2/math.pi) * math.cos(1.25*math.pi))
    return (math.sin(0.8*math.pi*t) + 0.8*t*math.cos(1.2*math.pi*t)) / (
        math.pi*t * (1 - (0.8*t)**2))


def _windows(samples, stride):
    # Keep the rectangular model for previously averaged discriminator data.
    for phase in range(stride):
        yield phase, "mean", [sum(samples[i:i+stride]) / stride
                              for i in range(phase, len(samples)-stride+1, stride)]
    # Match the root-raised-cosine pulse over +/- six symbols. Search at
    # least eight phases per symbol including quarter samples at 9600 Hz.
    half = 6 * stride
    padded = [samples[0]] * half + list(samples) + [samples[-1]] * half
    fractions = (0, 0.25, 0.5, 0.75) if stride == 2 else (0, 0.5)
    for fraction in fractions:
        taps = [_rrc((i-fraction) / stride) for i in range(-half, half+1)]
        norm = sum(taps)
        for phase in range(stride):
            centers = range(phase, len(samples), stride)
            values = [sum(v*t for v, t in zip(padded[i:i+len(taps)], taps)) / norm
                      for i in centers]
            yield phase, f"rrc+{fraction}", values


def acquire(pcm: bytes, rate: int = 9600) -> Slice | None:
    """Estimate phase, DC and gain from repeated SYNC. Return None on no fit."""
    if type(rate) is not int or rate not in RATES:
        raise ValueError("sample rate must be 9600, 19200, 24000 or 38400 Hz")
    if len(pcm) % 2:
        raise ValueError("truncated signed 16-bit sample")
    samples = array("h", pcm)
    if sys.byteorder != "little":
        samples.byteswap()
    stride = rate // 4800
    if len(samples) < WIDTH * stride:
        return None
    best = best_score = None
    for phase, method, values in _windows(samples, stride):
        # Coarse sign decision only. Try a robust midpoint and the full
        # range for sparse bursts. Recheck candidates with all four levels.
        ordered = sorted(values)
        for trim in (len(values) // 100, 0):
            center = (ordered[trim] + ordered[-1-trim]) / 2
            signs = (1 if value >= center else 3 for value in values)
            starts = {}
            for pair in aligned(signs, max_errors=2):
                for hit in (pair.previous, pair.current):
                    starts[hit.offset] = hit.normal
            if not starts:
                continue
            offset, unit = _fit(values, starts)
            if unit <= 0:
                continue
            symbols = bytes(_slice(v, offset, unit) for v in values)
            hits = 0
            confirmed = set()
            for pair in aligned(symbols):
                hits = max(hits, pair.hits)
                confirmed.update((pair.previous.offset, pair.current.offset))
            if not confirmed:
                continue
            # Prefer clean outer levels when several phases give exact words.
            residual = sum((abs(values[i] - offset) / unit - 3) ** 2
                           for start in confirmed for i in range(start, start + WIDTH))
            score = hits, len(confirmed), -residual
            if best_score is None or score > best_score:
                best = Slice(phase, method, offset, unit, hits, symbols)
                best_score = score
    return best


def read_clip(data: bytes, rate: int | None = None) -> tuple[bytes, int]:
    """Accept the mono PCM WAV produced by tools/aprsrx.py snap or raw s16le."""
    if not data.startswith(b"RIFF"):
        return data, 9600 if rate is None else rate
    try:
        with wave.open(io.BytesIO(data), "rb") as clip:
            if clip.getnchannels() != 1 or clip.getsampwidth() != 2:
                raise ValueError("expected mono 16-bit PCM WAV")
            actual = clip.getframerate()
            if rate is not None and rate != actual:
                raise ValueError("--rate conflicts with WAV header")
            count = clip.getnframes()
            pcm = clip.readframes(count)
            if len(pcm) != 2 * count:
                raise ValueError("truncated WAV sample data")
            return pcm, actual
    except (EOFError, wave.Error) as exc:
        raise ValueError("invalid PCM WAV header") from exc


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rate", type=int, choices=RATES,
                        help="sample rate in Hz (default 9600)")
    args = parser.parse_args()
    try:
        pcm, rate = read_clip(sys.stdin.buffer.read(), args.rate)
        result = acquire(pcm, rate)
    except ValueError as exc:
        parser.error(str(exc))
    if result is None:
        parser.exit(1, "no repeated repeater SYNC found\n")
    print(json.dumps(dict(rate=rate, phase=result.phase, method=result.method, offset=result.offset, unit=result.unit,
                          hits=result.hits)), file=sys.stderr)
    print("".join(map(str, result.dibits)))


if __name__ == "__main__":
    main()

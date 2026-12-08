#!/usr/bin/env python3
"""Host model of the cave module's packed-NRZI DDS refill loop."""

from __future__ import annotations

import math
from typing import Iterable


SAMPLES_PER_SYMBOL = 128
SAMPLES_PER_REFILL = 8
PHASE_MARK = 512
PHASE_SPACE = 939
DAC_CENTER = 0x200
SINE64 = tuple(round(math.sin(math.tau * index / 64) * 64) for index in range(64))


def render(levels: Iterable[int]) -> list[int]:
    phase = 0
    output: list[int] = []
    for raw in levels:
        level = int(raw)
        if level not in (0, 1):
            raise ValueError(f"invalid NRZI level: {raw!r}")
        increment = PHASE_MARK if level else PHASE_SPACE
        for _ in range(SAMPLES_PER_SYMBOL):
            output.append(DAC_CENTER + SINE64[phase >> 10])
            phase = (phase + increment) & 0xFFFF
    return output

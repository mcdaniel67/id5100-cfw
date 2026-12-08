#!/usr/bin/env python3
"""Executable spec for MAIN's GPS fix block and a conservative APRS inhibit.

This is a *model*, not a memory reader: nothing here touches hardware. It
encodes the representation proved in `notes/GPS-LIVE.md` so a future hook can
decode MAIN RAM and decide whether the fix is safe to beacon.

Proved from the E8 MAIN image (see the note for addresses and functions):

* latitude  at `0x13b8a`: 4 bytes `[deg][min_hi][min_lo][hemi]`
* longitude at `0x13b8e`: the same shape, hemi is `E`/`W`
* `deg` is binary; `(min_hi << 8) | min_lo` is big-endian **thousandths of a
  minute**; `hemi` is the ASCII hemisphere character. The radio's own
  formatter emits `ddmm.mmm0H` / `dddmm.mmm0H`, i.e. the fourth decimal is a
  padded zero and the stored precision is 1/1000 minute.
* aux at `0x13b92`: 32-bit value, `0x7fffffff` means invalid (the init path
  writes exactly that).
* state at `0x13909`: 0..3; the image's own predicate `FUN_fff2289d()` is
  `state == 3`.
* mode at `0x13b7e` (0..3) and age pair at `0x13b7f`/`0x13b80`
  (`0xff`/`0xffff` mean "no position"); mode 2 is the age-checked path in
  `FUN_fff2a07a`.

The inhibit predicate below deliberately has two tiers: the mandatory tier is
each a direct translation of a comparison in the image; the strict tier adds
the position-mode and age-sentinel checks, which are conservative because the
mode is shared with the display/GPS-memory path.

On top of the tiers sits a *policy* the operator chooses, never the firmware:
with no fix the container holds the configured MY POSITION setting (see §7 of
the note), and `NO_FIX_MANUAL` allows beaconing it — but only when the caller
confirms the record still matches the persisted setting, so a stale *fix* can
never ride the policy. `NO_FIX_OFF` (the default) refuses every no-fix case.

Run `python3 tools/rx/gps_fix.py` for the self-test.
"""

from __future__ import annotations

from dataclasses import dataclass, field

# --- addresses (MAIN data RAM) --------------------------------------------

STATE_ADDR = 0x13909      # GPS state byte; 3 == valid (FUN_fff2289d)
UNIT_ADDR = 0x13983       # word: display/grid unit selector (not used here)
MODE_ADDR = 0x13B7E       # position mode byte, 0..3
AGE_SLOT_ADDR = 0x13B7F   # age slot/index byte
AGE_VALUE_ADDR = 0x13B80  # age bound word
TRIPLE_STATUS_ADDR = 0x13B82
AUX_ADDR = 0x13B92        # 32-bit value with 0x7fffffff invalid sentinel
LAT_ADDR = 0x13B8A        # 4-byte latitude
LON_ADDR = 0x13B8E        # 4-byte longitude

# --- sentinels / encodings -------------------------------------------------

AUX_INVALID = 0x7FFFFFFF
AGE_SLOT_INVALID = 0xFF
AGE_VALUE_INVALID = 0xFFFF
MINUTES_MILLI_MAX = 59_999        # 59.999'
LAT_DEG_MAX = 90
LON_DEG_MAX = 180
NMEA_DECIMALS = 3                 # stored; the formatter pads one more zero


class CoordError(ValueError):
    """A coordinate container cannot be the radio's live fix."""


@dataclass(frozen=True)
class Coord:
    """One 4-byte coordinate container from MAIN RAM."""

    degrees: int
    minutes_milli: int   # thousandths of a minute, 0..59999
    hemi: str            # 'N'/'S' or 'E'/'W'

    def __post_init__(self) -> None:
        if not 0 <= self.degrees <= LON_DEG_MAX:
            raise CoordError(f"degrees {self.degrees} out of range")
        if not 0 <= self.minutes_milli <= MINUTES_MILLI_MAX:
            raise CoordError(f"minutes {self.minutes_milli} out of range")
        if self.hemi not in ("N", "S", "E", "W"):
            raise CoordError(f"hemisphere {self.hemi!r} is not N/S/E/W")

    @property
    def decimal_minutes(self) -> float:
        return self.minutes_milli / 1000.0

    @property
    def decimal_degrees(self) -> float:
        sign = -1.0 if self.hemi in ("S", "W") else 1.0
        return sign * (self.degrees + self.decimal_minutes / 60.0)

    def nmea(self, degree_width: int) -> str:
        """The radio's own formatted shape: ddmm.mmm0H / dddmm.mmm0H."""
        minutes = self.minutes_milli // 1000
        frac = self.minutes_milli % 1000
        return (
            f"{self.degrees:0{degree_width}d}{minutes:02d}."
            f"{frac:03d}0{self.hemi}"
        )

    def to_bytes(self) -> bytes:
        if not 0 <= self.minutes_milli <= 0xFFFF:
            raise CoordError("minutes field does not fit 16 bits")
        return bytes(
            (
                self.degrees,
                (self.minutes_milli >> 8) & 0xFF,
                self.minutes_milli & 0xFF,
                ord(self.hemi),
            )
        )

    @classmethod
    def from_bytes(cls, raw: bytes, valid_hemis: str) -> "Coord":
        if len(raw) != 4:
            raise CoordError(f"coordinate container is {len(raw)} bytes, want 4")
        hemi = chr(raw[3])
        if hemi not in valid_hemis:
            raise CoordError(f"hemisphere {raw[3]:#04x} not in {valid_hemis!r}")
        return cls(raw[0], (raw[1] << 8) | raw[2], hemi)


def decode_lat(raw: bytes) -> Coord:
    """Decode `0x13b8a`; the hemisphere must be N/S."""
    coord = Coord.from_bytes(raw, "NS")
    if coord.degrees > LAT_DEG_MAX:
        raise CoordError("latitude degrees > 90")
    return coord


def decode_lon(raw: bytes) -> Coord:
    """Decode `0x13b8e`; the hemisphere must be E/W."""
    return Coord.from_bytes(raw, "EW")


# --- fix snapshot and inhibit predicate -----------------------------------

MODE_NONE = 0
MODE_NONE_STARTING = 1
MODE_POSITION = 2
MODE_POSITION_STARTING = 3

# --- no-fix policy (operator choice, default off) --------------------------

NO_FIX_OFF = "off"        # a measured fix is required, always (default)
NO_FIX_MANUAL = "manual"  # no fix: beacon the configured MY POSITION record
NO_FIX_POLICIES = (NO_FIX_OFF, NO_FIX_MANUAL)

# The persisted MY POSITION setting is a 12-byte [lat][lon][aux] record; the
# live container and the RAM staging copy at 0x11043 hold the same shape.
CONFIGURED_RECORD_LEN = 12


@dataclass(frozen=True)
class Decision:
    """The predicate's verdict plus why, and what a policy waived."""

    may_beacon: bool
    reasons: tuple[str, ...]
    waived: tuple[str, ...]


@dataclass(frozen=True)
class Fix:
    """The subset of MAIN's fix block the inhibit predicate needs."""

    state: int                       # 0x13909
    lat_raw: bytes                   # 0x13b8a..0x13b8d
    lon_raw: bytes                   # 0x13b8e..0x13b91
    aux: int                         # 0x13b92
    mode: int | None = None          # 0x13b7e
    age_slot: int | None = None      # 0x13b7f
    age_value: int | None = None     # 0x13b80
    age_elapsed: int | None = None   # now - 0x137b0[slot], if caller knows it
    notes: list[str] = field(default_factory=list)

    def lat(self) -> Coord | None:
        try:
            return decode_lat(self.lat_raw)
        except CoordError:
            return None

    def lon(self) -> Coord | None:
        try:
            return decode_lon(self.lon_raw)
        except CoordError:
            return None

    def record(self) -> bytes:
        """The 12-byte `[lat][lon][aux]` record as committed to `0x13b8a`."""
        return self.lat_raw + self.lon_raw + self.aux.to_bytes(4, "big")

    def _container_reasons(self) -> list[str]:
        """Checks no policy may waive: the record must be a real position."""
        reasons: list[str] = []
        if self.aux == AUX_INVALID:
            reasons.append("aux 0x13b92 is the 0x7fffffff invalid sentinel")
        lat, lon = self.lat(), self.lon()
        if lat is None or lon is None:
            reasons.append("lat/lon container is not a plausible N/S + E/W pair")
        else:
            if lat.degrees == 0 and lat.minutes_milli == 0:
                reasons.append("latitude is the all-zero init value")
            if lon.degrees == 0 and lon.minutes_milli == 0:
                reasons.append("longitude is the all-zero init value")
        return reasons

    def _fix_reasons(self, *, strict: bool) -> list[str]:
        """Signals that no *measured* fix stands behind the container."""
        reasons: list[str] = []
        # FUN_fff2289d defines "valid" as state == 3.
        if self.state != 3:
            reasons.append(f"GPS state 0x13909={self.state}, not 3 (FUN_fff2289d)")
        if not strict:
            return reasons
        # FUN_fff2a07a: 0/1 render "No Position"; 2 is the age-checked
        # position path; 3 is the other (starting/GPS-memory) path.
        if self.mode not in (MODE_POSITION, MODE_POSITION_STARTING):
            reasons.append(
                f"position mode 0x13b7e={self.mode!r} is not a position mode"
            )
        # FUN_fff2a07a / FUN_fff855a8 / FUN_fff8556c: these exact values
        # mean "no position".
        if self.age_slot == AGE_SLOT_INVALID or self.age_value == AGE_VALUE_INVALID:
            reasons.append("age pair 0x13b7f/0x13b80 holds the no-position sentinel")
        # Only applied when the caller supplies the elapsed tick count; the
        # tick unit is not proved, so this is opt-in.
        if (
            self.age_elapsed is not None
            and self.age_value not in (None, AGE_VALUE_INVALID)
            and self.age_elapsed > self.age_value
        ):
            reasons.append(
                f"position age {self.age_elapsed} exceeds bound {self.age_value}"
            )
        return reasons

    def decide(
        self,
        *,
        strict: bool = True,
        no_fix: str = NO_FIX_OFF,
        configured_raw: bytes | None = None,
    ) -> Decision:
        """Decide whether to transmit, honoring the operator's no-fix policy.

        `configured_raw` is the persisted MY POSITION record when the caller
        can read it. Under `NO_FIX_MANUAL` a mismatch means the container is a
        stale *fix*, not the configured position, and the signal is kept.
        """
        if no_fix not in NO_FIX_POLICIES:
            raise ValueError(f"no_fix policy {no_fix!r} not in {NO_FIX_POLICIES}")
        if configured_raw is not None and len(configured_raw) != CONFIGURED_RECORD_LEN:
            raise ValueError(
                f"configured record is {len(configured_raw)} bytes, "
                f"want {CONFIGURED_RECORD_LEN}"
            )

        reasons = self._container_reasons()
        fix = self._fix_reasons(strict=strict)
        waived: list[str] = []

        if reasons:
            reasons += fix                       # nothing is waivable
        elif no_fix == NO_FIX_MANUAL and fix:
            if configured_raw is not None and configured_raw != self.record():
                reasons += fix                   # stale fix, not MY POSITION
            else:
                waived = list(fix)
        else:
            reasons += fix

        return Decision(not reasons, tuple(reasons), tuple(waived))

    def inhibit_reasons(self, *, strict: bool = True) -> list[str]:
        """Return the reasons NOT to transmit under the default policy.

        `strict=True` adds the position-mode and age-sentinel checks. The
        mandatory tier is exactly the image's own validity comparisons.
        """
        return list(self.decide(strict=strict).reasons)

    def may_beacon(self, *, strict: bool = True) -> bool:
        return self.decide(strict=strict).may_beacon


# --- self-test -------------------------------------------------------------


def _selftest() -> None:
    # 41 deg 23.450' N, 139 deg 41.234' E -- the stored form and its display.
    lat = Coord(41, 23_450, "N")
    lon = Coord(139, 41_234, "E")
    assert lat.nmea(2) == "4123.4500N", lat.nmea(2)
    assert lon.nmea(3) == "13941.2340E", lon.nmea(3)
    assert lat.to_bytes() == bytes((41, 0x5B, 0x9A, ord("N")))
    assert decode_lat(lat.to_bytes()) == lat
    assert decode_lon(lon.to_bytes()) == lon
    assert abs(lat.decimal_degrees - (41 + 23.45 / 60)) < 1e-9
    assert abs(lon.decimal_degrees - (139 + 41.234 / 60)) < 1e-9

    good = Fix(
        state=3,
        lat_raw=lat.to_bytes(),
        lon_raw=lon.to_bytes(),
        aux=1234,
        mode=MODE_POSITION,
        age_slot=0,
        age_value=42,
        age_elapsed=10,
    )
    assert good.inhibit_reasons() == [], good.inhibit_reasons()
    assert good.may_beacon()

    bad_state = Fix(**{**good.__dict__, "state": 2})
    assert any("0x13909" in r for r in bad_state.inhibit_reasons())

    bad_aux = Fix(**{**good.__dict__, "aux": AUX_INVALID})
    assert any("0x7fffffff" in r for r in bad_aux.inhibit_reasons())

    bad_hemi = Fix(**{**good.__dict__, "lat_raw": bytes((41, 0x5B, 0x9A, 0))})
    assert any("hemisphere" in r or "plausible" in r for r in bad_hemi.inhibit_reasons())

    bad_mode = Fix(**{**good.__dict__, "mode": MODE_NONE})
    assert any("mode" in r for r in bad_mode.inhibit_reasons())
    assert bad_mode.inhibit_reasons(strict=False) == []

    bad_age = Fix(**{**good.__dict__, "age_value": AGE_VALUE_INVALID})
    assert any("sentinel" in r for r in bad_age.inhibit_reasons())

    old = Fix(**{**good.__dict__, "age_elapsed": 100})
    assert any("exceeds bound" in r for r in old.inhibit_reasons())

    # No-fix policy: the radio's own state on the bench (1.28, manual position
    # set, INTERNAL GPS, no sky).
    manual = Fix(
        state=1,
        lat_raw=bytes((0x2F, 0x41, 0xDC, ord("N"))),   # 47 16.860N
        lon_raw=bytes((0x7A, 0x4F, 0xBA, ord("W"))),   # 122 20.410W
        aux=3890,                                      # 389.0 ft
        mode=MODE_NONE,
        age_slot=AGE_SLOT_INVALID,
        age_value=AGE_VALUE_INVALID,
    )
    off = manual.decide()
    assert not off.may_beacon and off.waived == ()
    assert len(off.reasons) == 3, off.reasons

    asserted = manual.decide(no_fix=NO_FIX_MANUAL)
    assert asserted.may_beacon and len(asserted.waived) == 3

    matched = manual.decide(no_fix=NO_FIX_MANUAL, configured_raw=manual.record())
    assert matched.may_beacon, matched.reasons

    stale = manual.decide(no_fix=NO_FIX_MANUAL, configured_raw=b"\x00" * 12)
    assert not stale.may_beacon and len(stale.reasons) == 3

    zeroed = Fix(
        state=1, lat_raw=b"\x00" * 4, lon_raw=b"\x00" * 4, aux=0,
        mode=MODE_NONE, age_slot=AGE_SLOT_INVALID, age_value=AGE_VALUE_INVALID,
    )
    assert not zeroed.decide(no_fix=NO_FIX_MANUAL).may_beacon

    no_aux = Fix(**{**manual.__dict__, "aux": AUX_INVALID})
    assert not no_aux.decide(no_fix=NO_FIX_MANUAL).may_beacon

    print("gps_fix selftest ok")


if __name__ == "__main__":
    _selftest()

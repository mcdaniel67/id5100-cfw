"""The no-fix policy on the APRS inhibit predicate (notes/GPS-LIVE.md).

Default is off: a measured fix is required. `NO_FIX_MANUAL` lets the operator
beacon the configured MY POSITION setting with no sky — but a record that no
longer matches the setting is a stale *fix* and stays refused.
"""

import unittest

from tools.aprs.gps_fix import (
    AGE_SLOT_INVALID,
    AGE_VALUE_INVALID,
    AUX_INVALID,
    Fix,
    MODE_NONE,
    MODE_POSITION,
    NO_FIX_MANUAL,
    NO_FIX_OFF,
)


def manual_position(**overrides) -> Fix:
    """The radio's live bench state: manual position, no fix."""
    fields = dict(
        state=1,
        lat_raw=bytes((0x0C, 0x75, 0x30, ord("N"))),   # 12 deg 30.000' N
        lon_raw=bytes((0x7B, 0x3A, 0x98, ord("W"))),   # 123 deg 15.000' W
        aux=3890,                                      # 389.0 ft
        mode=MODE_NONE,
        age_slot=AGE_SLOT_INVALID,
        age_value=AGE_VALUE_INVALID,
    )
    fields.update(overrides)
    return Fix(**fields)


def live_fix(**overrides) -> Fix:
    """A measured fix: state 3, mode 2, a real age pair."""
    fields = dict(
        state=3,
        mode=MODE_POSITION,
        age_slot=0x12,
        age_value=0x0030,
        age_elapsed=0x10,
    )
    return manual_position(**{**fields, **overrides})


class DefaultPolicy(unittest.TestCase):
    def test_configured_position_is_refused(self):
        decision = manual_position().decide()
        self.assertFalse(decision.may_beacon)
        self.assertEqual(len(decision.reasons), 3)   # state, mode, age pair
        self.assertEqual(decision.waived, ())

    def test_a_measured_fix_passes(self):
        decision = live_fix().decide()
        self.assertTrue(decision.may_beacon, decision.reasons)
        self.assertEqual(decision.waived, ())

    def test_container_faults_are_never_waived(self):
        for broken in (
            manual_position(aux=AUX_INVALID),
            manual_position(lat_raw=b"\x00" * 4, lon_raw=b"\x00" * 4, aux=0),
            manual_position(lat_raw=bytes((91, 0, 1, ord("N")))),
            manual_position(lon_raw=bytes((12, 0xEA, 0x60, ord("E")))),  # 60.000'
        ):
            for policy in (NO_FIX_OFF, NO_FIX_MANUAL):
                decision = broken.decide(no_fix=policy)
                self.assertFalse(decision.may_beacon, decision.reasons)
                self.assertEqual(decision.waived, ())


class ManualPolicy(unittest.TestCase):
    def test_configured_position_may_beacon(self):
        decision = manual_position().decide(no_fix=NO_FIX_MANUAL)
        self.assertTrue(decision.may_beacon, decision.reasons)
        self.assertEqual(len(decision.waived), 3)
        self.assertTrue(any("0x13909" in r for r in decision.waived))

    def test_matching_persisted_record_may_beacon(self):
        fix = manual_position()
        decision = fix.decide(no_fix=NO_FIX_MANUAL, configured_raw=fix.record())
        self.assertTrue(decision.may_beacon, decision.reasons)

    def test_mismatched_record_is_a_stale_fix(self):
        fix = manual_position()
        older = manual_position(aux=3820)          # the 383 ft setting
        decision = fix.decide(no_fix=NO_FIX_MANUAL, configured_raw=older.record())
        self.assertFalse(decision.may_beacon)
        self.assertEqual(len(decision.reasons), 3)
        self.assertEqual(decision.waived, ())

    def test_a_measured_fix_needs_no_policy(self):
        decision = live_fix().decide(no_fix=NO_FIX_MANUAL)
        self.assertTrue(decision.may_beacon, decision.reasons)
        self.assertEqual(decision.waived, ())

    def test_bad_policy_is_rejected(self):
        with self.assertRaises(ValueError):
            manual_position().decide(no_fix="sometimes")

    def test_configured_record_length_is_checked(self):
        with self.assertRaises(ValueError):
            manual_position().decide(no_fix=NO_FIX_MANUAL, configured_raw=b"\x00" * 11)

    def test_record_is_the_committed_twelve_bytes(self):
        self.assertEqual(
            manual_position().record(),
            bytes((0x0C, 0x75, 0x30, 0x4E, 0x7B, 0x3A, 0x98, 0x57, 0x00, 0x00, 0x0F, 0x32)),
        )


if __name__ == "__main__":
    unittest.main()

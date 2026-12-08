# Live GPS adapter correction

Reference evidence; current installation and limits: [STATUS](STATUS.md).

**1.38 corrects the GPS input path; 1.37 read the wrong position source.**
The owner reported nine satellites and a locked GPS screen. Live RAM showed
source `13909=1`, receiver flags `14D00=B8`, and changing valid coordinates in
the receiver cache, while the old `13B8A` record and its mode/age stayed
unchanged. The earlier inference that `13909==3` means a measured fix was wrong.

Stock proof:

- `FFF2271D`: selection 0 refuses, selection 3 returns valid unconditionally,
  other selections defer to `FFF6D17A`. This is source selection, with manual
  source 3, not satellite lock. `FFF2289D` only tests selection 3.
- `FFF6D17A`: live receiver position validity is `14D00 & 20`.
- `FFF6D807`: publishes latitude at `14D0F` (9 ASCII bytes) and longitude at
  `14D18` (10 bytes), then sets validity bit 5. `FFF6DF65` expires the bit and
  clears these fields when the receiver position times out.
- `FFF22750/69` select live conversion from `2504/250D` with argument 0,
  versus copying the separate `13B8A/13B8E` record with nonzero argument.

`target/aprs_gps.c` reads source/validity and a coherent copy of the committed
19-byte position. It accepts live selections 1/2, rejects manual/disabled or
expired receiver data, validates digits/hemispheres/ranges, and converts to
the existing packet input representation. Internal state/mode markers are
normalized encoder metadata; **no stock GPS memory is written**. Unverified
altitude is omitted from the APRS frame instead of reusing manual altitude.

The same snapshot is used for frame generation, the final dynamic-arm check,
and integrated status. The display now reports GPS LIVE FIX or GPS WAIT
(source n). `combined.py` reports receiver validity separately from the legacy
position record. Old legacy fixtures remain available for non-integrated
builds; their state/mode predicate is not the live receiver contract.

Verification: native cache-to-packet comparison and dedicated tests cover
source versus validity, expiry, coherence, range/hemisphere, rounding/carry and
omitted altitude. Measured-position RF-to-APRS-IS delivery is now evidenced in
[STATUS](STATUS.md); old build receipt counts are not current release gates.

The encoder record is degrees + thousandths-of-minute and hemisphere. The
legacy 13B8A/13B8E record may be manual/stale even while receiver coordinates
change. Integrated builds require measured live GPS with NO_FIX_OFF. Never
waive container validity or silently substitute a manual position/altitude.
Any future configured-position policy requires explicit operator choice and
proof it matches persisted settings; old temporary edit buffers are not proof.

# Historical patch regression inputs

These are **test inputs, not install choices**. `tests/test_patcher.py` checks
marker determinism, compared-version classification, cave/vector validation
and the failed guard build contract; `tests/test_harness.py` uses the version
trigger against the synthetic updater endpoint.

- `marker-ni7o.toml`: banner-only, no install trigger.
- `main-version-1.23-e00.toml`: MAIN identity trigger only.
- `marker-ni7o-main-1.23.toml`: marker plus intentional trigger.
- `payload-aprs-fixed.toml`: standalone payload/vector structure and bounds.
- `recovery-guard-p86-FAILED.toml`: **failed on hardware**; P86 is low at reset,
  so it entered the boot server even without PTT. Never flash this fixture.

Payload fixture paths resolve to optional locally built files under `target/`.
Vendor inputs/build artifacts are not fixtures shipped by this directory.
Current firmware build entry: [patches](../../../patches/README.md).

# Historical patch regression inputs

These are **test inputs, not install choices**. `tests/test_patcher.py` checks
marker determinism, compared-version classification and cave/vector
validation; `tests/test_harness.py` uses the version trigger against the
synthetic updater endpoint.

- `marker-ni7o.toml`: banner-only, no install trigger.
- `main-version-1.23-e00.toml`: MAIN identity trigger only.
- `marker-ni7o-main-1.23.toml`: marker plus intentional trigger.
- `payload-aprs-fixed.toml`: trigger, cave payload and handler vector. The
  tests copy it next to a synthetic `aprs_fixed.bin`.

Vendor inputs and build artifacts are not fixtures in this directory.
To build firmware: [BUILD](../../../docs/BUILD.md).

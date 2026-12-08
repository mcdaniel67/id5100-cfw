# Patch entry point

**Current firmware:** generate [platform-integrated.toml](platform-integrated.toml)
with `python3 tools/target/build_integrated.py --trigger <8-byte-version>`.
Use the [build/audit procedure](../docs/BUILD.md); this manifest alone is not a
self-contained firmware package. It pins ignored local compiled payloads.

This directory intentionally has one supported manifest. Superseded marker,
standalone APRS and failed reset-guard experiments are not install options.
The five inputs still needed by tests live under
[tests/fixtures/patches](../tests/fixtures/patches/README.md). The failed P86
fixture is explicitly a regression input, never a recovery recommendation.

Legacy `build_beacon.py`/`audit_beacon.py` remain research tools; generated
standalone manifests now stay in ignored `work/legacy-patches/`. Platform-only
experiments must also write their manifest under `work/`. Rebuild rather than
resurrecting an old payload hash from a historical snapshot.

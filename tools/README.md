# Host tools

Run commands from the repository root. Python 3.11+; most tools use only the
standard library. [BUILD](../docs/BUILD.md) and [INSTALL](../docs/INSTALL.md)
are the supported candidate/operator paths; old investigation scripts may
retain owner-specific paths and are not a general installer API.

| Tools | Purpose / boundary |
|---|---|
| `unpack.py`, `patcher.py`, `wirecodec.py` | Offline vendor container/guarded rebuild and wire models |
| `target/build_integrated.py`, `target/audit_integrated.py` | Explicit-trigger candidate and independent audit; no device access |
| `check_repo.py` | Source/publication hygiene, documentation links and credential-pattern checks |
| `combined.py status`, `ui_capture.py` | Read-only status/capture over the exclusive debug port |
| `dbg.py` | Debug reads AND writes/calls/module loads; inspect subcommand before use |
| `combined.py arm/disarm`, `aprsctl.py`, `aprs_burst.py`, `beacon_bench.py` | May change state/key TX; owner authorization required |
| `aprsrx.py` | RX status/control/monitor; sampling hardware has an ownership lifetime |
| `aprs_render.py`, `aprs_sdr.py`, `aprs_rx_noise.py` | Local audio/SDR analysis; optional NumPy/SDR/Dire Wolf prerequisites |
| `update_probe.py` | No-write identity/recovery probe in owner-selected update mode |
| `recovery/verify_dump.py` | Offline comparison of private read pairs/manifests |
| `harness/`, `headsim/` | Synthetic/PTY protocol experiments; no vendor captures shipped |
| `controller/`, `rx/`, `settings/` | Reverse-engineering scripts needing private exports/images |

`work/` holds local artifacts. Captured updater stream/log/payload fixtures
live at `work/private-harness/`; fixture-based wirecodec tests skip without them.
Never upload generated EXEs/images or private captures as GitHub release assets.

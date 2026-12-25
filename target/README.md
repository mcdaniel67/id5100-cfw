# Firmware source

The build is the **integrated MAIN service** in `service/`.
Full build/configuration/audit: [BUILD](../docs/BUILD.md).

| Path | Purpose |
|---|---|
| `service/` | Permanent receiver/TX coordinator, qualified clock, fixed API entries |
| `platform/` | Post-update-check gates, serial debug/watchdog, page/tick/key hooks |
| `ui/` | Pure view/control models, native stock-navigation binding, host tests |
| `modules/` | RAM page/tick prototypes, RX implementation, dashboard, test harnesses |
| `aprs_gps.c` | Coherent live-position adapter and validation |
| `aprs_packet.c` | AX.25/APRS packet builder and compiled station defaults |
| `beacon_run.c` | Timed pending-beacon runner, gates and bounded TX lifecycle |
| `aprs_fixed.c`, `rx_target.c` | RF refill/core and target adapter |
| `settings/` | Saved settings journal in private data flash |
| `radio_set.c`, `phone_frame.c`, `link_*.h`, `ais_tap.h` | Phone control, phone packets, link layouts, ship recorder |
| `generated/` | Original generated source fixture, reproducible from generator |

Host-only checks:

```sh
make -C target/ui check
make -C target/platform host-check
make -C target/service host-check
make -C target host-check
```

With GNU RX at `~/opt/rx`, cross-compile the integrated service without vendor
images or touching a radio:

```sh
make -C target/service -f firmware.mk BUILD=../../work/source-check all
```

For the owner-local updater use `tools/target/build_integrated.py` as documented
in BUILD.md. It requires the owner's official EXE and extracted images and
generates ignored vendor-derived artifacts.
A `make -C target` build alone is the older fixed-beacon core, not a full update.

Executable storage is RX word-swapped; constant data is big-endian. Respect
linker assertions and [RAM/API contracts](../OVERVIEW.md), keep generated
header dependencies, and never add speculative hardware/EEPROM writes.

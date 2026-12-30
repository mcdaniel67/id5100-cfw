# Build and verification

The supported input is the owner's official **E8** updater
`5100_fu_release_e8.exe`, pinned SHA-256
`081f1148391b8a6c219dbf762d236101b3c164fb9da65a77303b905914f0aa4f`.
Other models, regions and releases are not qualified by this checkout.
No vendor download, installer, image or raw capture is included.

## Requirements

- Linux/POSIX, Python **3.11+** (`tomllib`), GNU make, host C compiler with
  ASan/UBSan. Standard host tools use Python's standard library.
- GNU `rx-elf` GCC/binutils under `~/opt/rx` for integrated target builds.
  Owner-tested versions: GCC 15.2.0 and binutils 2.44. These versions are
  recorded, not a claim that all versions produce byte-identical output.
- RX610 compile flags include `-mcpu=rx610 -mbig-endian-data`; objcopy must
  support `elf32-rx-be-ns`. Code bytes are word-swapped; data bytes are not.
- GNU `arm-none-eabi` GCC and binutils for the optional CONTROLLER build.
- No Windows or Wine is needed. The official EXE is unpacked for stock bytes,
  never run; install with the native writers in [INSTALL.md](INSTALL.md).
  Wine is only for the optional official-updater recovery path. Building
  never opens a serial port.

`bash tools/target/check_rx_toolchain.sh` inspects the toolchain and prints
freestanding GNU RX configure/build commands. Target makefiles generally
accept `RX_PREFIX=...`; the integrated builder and some checks still expect
`~/opt/rx`, so custom toolchain installation paths are not universally supported.

## Host-only checks (no vendor image or radio)

See [CONTRIBUTING.md](../CONTRIBUTING.md) for the full host command set.
Source-only checkouts skip tests that require an RX toolchain, private capture
or vendor image. A passing run with skips is not a firmware qualification.

Run `make -C target/ui check-home-key` for the experimental
[Home key](../notes/APRS-UI.md#home-key-trial) tests. To include the selector
in either MAIN profile, pass `--home-key-trial` to `tools/target/build_integrated.py`.
The separate [swap trial](../notes/APRS-UI.md#aprs-swap-trial) uses
`--f-swap`, includes the picker and adds two MAIN hooks. Use `--f-layout` to also enable
[arbitrary key swaps](../notes/APRS-UI.md#multiple-swaps) and persistent order.
Both flags exclude final releases. Run `make -C target/ui check-layout` and
`make -C target/settings check-layout` to verify the editor and persistence.
Default builds always use F-3 position 5.

### DMR capture build

Add `--dmr-capture` to the MAIN build command below for the
[side A recording bench](../notes/DMR.md#receive-bench). It works with either
MAIN profile and can be combined with `--f-layout`. It requires the standard
channel list and rejects `--aprs-bank` and `--final`. The XIAO and Android
app are outside the capture path. The host reads the radio through the
debug cable. No recording is included in the repository.

```sh
make -C target/service host-check
make -C target/ui check-dmr
python3 -m unittest discover -s tests -p 'test_dmr*.py'
```

## Supply and unpack the updater

Place the official EXE at `extracted/5100_fu_release_e8.exe` (create the
folder if needed); the owner acquires it independently. Then, at repo root:

```sh
sha256sum extracted/5100_fu_release_e8.exe
python3 tools/unpack.py extracted/5100_fu_release_e8.exe work/images
```

`extracted/`, `original/` and `work/` are ignored. Never stage their contents.
Local captures, IQ/audio files, codeplugs and dumps stay private too.

## Review station configuration before building

`target/aprs_packet.c:aprs_config_default()` starts with the placeholder
**NOCALL-0**, destination AP5100, WIDE1-1 path, an empty comment and the
default symbol. `target/aprs_channel.h` holds the **144.390 MHz** TX channel;
the beacon interval is a saved setting (default in
`target/settings/preferences.c`). Arm and TX require configuring your station
in MENU > APRS; review local frequency and path policy before transmitting.
Tests include a fixed golden vector; do not silently rewrite that fixture
into live data. The integrated build can include saved operator settings and
Beacon Now. Verify the effective settings on the radio before arming.

## Build a candidate

```sh
make -C target/platform check
make -C target/modules check
make -C target/service check
python3 -m unittest discover -s tests
python3 -m unittest discover -s tools -p test_wirecodec.py
python3 tools/target/build_integrated.py \
  --manifest work/build-check/main.toml
python3 tools/target/audit_integrated.py work/patcher/platform-integrated-COMMIT.exe
python3 tools/controller/build_aprs_head.py work/patcher/platform-integrated-COMMIT.exe \
  work/build-check/main.toml work/build-check/platform-head-X.XX.exe \
  --head-trigger Y.YY-000 --panel --adl
```

Add `--companion` for the companion profile,
which embeds link4 ([Companion setup](COMPANION.md)), and build the head with
`--menu-slots`; omit them for standalone. Querying identity and flashing are separate,
owner-coordinated actions. The builder forces a clean service/platform compile.
Private options: `--memory-file` (memory names), `--repeater-csv` (nearby repeaters), `--aprs-bank`
([channel bank](../notes/APRS-DIAL.md#optional-channel-bank)); `--reuse-generated` keeps the lists of the last build.

### Names

Every MAIN build reports the same updater version, `5100-E00`. The build record
([build_id.h](../target/build_id.h)) says which build it is: a release name
such as `2026.12 test` and the commit, with `+` for uncommitted changes. About
and `combined.py status` show it, and the artifact is named after the commit.
`--final` drops ` test` and needs a clean tree. The release name is `RELEASE` in
[cfw_build.py](../tools/cfw_build.py). Head builds still need a new `--head-trigger`
each time, 1.26 to 1.99, because MAIN reads the head's version to find its features.

The audit independently unpacks the updater, compares protected tail and
other CPU images, disassembles five hooks and five API stubs, checks the
actual UI revision guard, leaves the rejected scheduler site stock, and checks
payload/RAM bounds. Its receipts are under `work/integrated-audit/`.

Verify installer selection against the **actual complete radio identity**:

```sh
python3 tools/patcher.py install-select work/patcher/platform-integrated-COMMIT.exe \
  --identity M_VERSION,S_VERSION,F_VERSION,D_VERSION --expect MAIN
```

Those four values are eight-byte identity strings from the device, not literal
placeholders. Comparing against a measured MAIN version plus stock other-CPU
identity is a documented partial check, not a fresh full identity read.
The generated artifact contains vendor material and must not be uploaded.
Follow [INSTALL.md](INSTALL.md) for owner flashing/recovery and acceptance.

# Guarded offline patcher

`tools/patcher.py` consumes the owner's pinned E8 updater and a TOML manifest,
rebuilds an updater of the same size/layout, then rereads and verifies it.
The patcher itself never opens serial or starts Wine. Current firmware build:
[patches entry point](../patches/README.md), [BUILD](../docs/BUILD.md).

## Input, output and validation

1. Official input SHA-256 must match the supported-build table. Verify the
   original, not a rebuilt artifact pretending to be trusted stock.
2. Extract seven images and apply the established container transform.
3. Parse strict same-length patches; require original bytes/erased cave bytes,
   no overlap, valid image/range and explicit roles for compared identity data.
4. Audit code caves, payload/hash/bounds, vectors into declared payloads,
   displaced instruction handling and protected ranges.
5. Re-encrypt/rebuild, re-unpack and diff. Every changed byte must belong to a
   declared patch; reports include actual artifact/payload hashes.
6. Independent integrated audit checks linked hook/API instruction targets,
   actual compiled UI revision guard, other CPU identity/images, protected tail,
   scheduler stock and RAM bounds. See `tools/target/audit_integrated.py`.

Input pin E8 SHA:
`081f1148391b8a6c219dbf762d236101b3c164fb9da65a77303b905914f0aa4f`.
Container details: [CONTAINER](CONTAINER.md); wire/install semantics:
[PROTOCOL](PROTOCOL.md), [INSTALL-PATH](INSTALL-PATH.md).

## Manifest roles and address rules

| Role | Intent |
|---|---|
| payload | Same-length original data/banner change |
| install-trigger | Intentional compared version/identity change, classified separately |
| cave-payload | File-backed code/data in declared erased, aligned programmable cave |
| handler-vector | BE pointer into a declared executable payload |
| code-hook | Image-order replacement instructions, with displaced-byte contract |

Schema1 identifies name/description/base_sha256 and `[[patch]]` records with
image/at/expect and replace or file, role and reason. File paths are relative
to the manifest. Pin file hashes in actual candidates; rebuild generated
manifests rather than treating stale ignored payload paths as reproducibility.
Code is word-swapped while data/vector BE words are not. Whole stored hook
windows retain adjacent stock bytes. Address spellings may use mapped CPU or
image addresses as accepted by the parser; normalization does not waive bounds.

`0xFFFFBF00+`, boot block, descriptor/signature and boot-version strings are
protected. Cave A only; erased space in resident boot is not permission to
write it. Stock EEPROM/hardware safety still applies outside patcher coverage.
A harmless banner change is not an install trigger. Version selection and
front-panel version text are different strings; changing one need not change
the other. Install-trigger classification makes this distinction explicit.

## Active versus historical inputs

`patches/platform-integrated.toml` is the sole current manifest, regenerated
by `build_integrated.py --trigger <8-byte-version>` from a clean target build.
It includes post-QUICK platform hooks, service/API/vector wiring and explicit
version trigger. Only owner-local compiled payloads/artifacts are generated.

Five historical regression inputs live under `tests/fixtures/patches/`: banner,
version-only, combined marker, standalone payload and the failed P86 guard.
They exercise determinism, compared-byte classification, caves/vectors and
rejection rules. They are not supported flash choices. The guard failed on
hardware and must never be installed. Legacy standalone builders write their
generated manifests under ignored `work/legacy-patches/`.

Use `python3 tools/patcher.py --help` for current subcommands: build, verify,
install-check, install-select and payload audits are offline. Golden artifact
hashes in `tests/test_patcher.py` pin unchanged reconstructed bytes; relocating
fixture source paths must not alter those generated vendor image bytes.

## Install/recovery boundary

The vendor updater's embedded images are the evidenced installation route.
Dormant .mot/FLASHW.FRM dialog strings do not connect to a usable external-file
parser; no SD updater route is established. Do not invent a separate install
path from those strings.

MAIN marker/stock-restore and combined APRS installs have device evidence;
current [STATUS](STATUS.md) states exactly what is qualified and deferred.
An offline patch report is not a flash/recovery receipt. Installation, MAIN
selection against actual identity, physical owner action and independent RF
acceptance remain separate checks. Never publish the rebuilt vendor EXE.

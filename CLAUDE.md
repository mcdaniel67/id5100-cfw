# Agent entry point

`AGENTS.md` is a symlink to this file. Project: stock-based custom firmware, ESP32-C5 and Android for
the Icom ID-5100. Stock firmware owns the hardware drivers; our service adds
analog APRS behavior. This is independent experimental work.

## Product scope

Use [the source map](docs/LAYOUT.md). This checkout owns the maintained product.
For Android read android/AGENTS.md. Keep private recompilation, reverse-engineered
source and original firmware artifacts out of this tree and its Git history.
Use reviewed functional requirements for new implementations. Never merge the
research repository or import a bulk source snapshot from it. Keep work local
unless the owner explicitly authorizes publication.

## Orient before acting

1. Read `OVERVIEW.md` first for addresses, ABI, traps and boundaries.
2. If present, read the private checkpoint `work/private-notes/STATUS.md` (ignored, local
   only) and `notes/ROADMAP.md` for the work order. `README.md` is the human
   entry point; `notes/README.md` indexes evidence and topics.
3. Inspect `git status`, actual artifacts and any active resource owner before
   editing or using hardware. Old notes, pane names and build versions are
   historical evidence, not current ownership or device identity.

This repository is public. What is installed on the owner's radios (MAIN,
head and XIAO versions, which unit runs what), install receipts, private
artifact hashes and per-build test runbooks go in `work/private-notes/`, never
in git. Public docs describe features, build profiles, contracts and open
checks without naming installed versions.

Update facts in place: checkpoint in the private STATUS, priorities in
ROADMAP, technical contracts in OVERVIEW (~150 lines, no dates/changelog/war
stories), one topic per evidence note. Keep static inference, host checks, live RAM, RF decoding
and APRS-IS evidence distinct. Do not repeat obsolete acceptance gaps as current.

## Hardware and firmware rules

- Transmission requires the radio owner's explicit authorization. Honor its
  stated scope and duration; dummy load first. I/O pokes can key TX. Reading
  status does not authorize transmitting, arming or changing radio settings.
- Prefer RAM/live experiments where the interface supports them. Existing RAM
  page/tick modules cannot replace the permanent ISR, runner or input hook;
  don't promise they can. The owner performs QUICK+power and update clicks.
- Before flash: platform/module/service checks and Python tests; clean target
  build; independent unpack/diff (protected `0xFFFFBF00+` and other CPU images
  identical, hook/API targets correct, actual UI status-revision guard correct);
  install-select MAIN from the stock identity; head triggers must differ from the
  device's (MAIN is always `5100-E00`, told apart by its build record).
  See `docs/BUILD.md` and `docs/INSTALL.md`.
- After flash: ping, version and disarmed/fault-free status. Repeat the
  QUICK-mode `tools/update_probe.py` drill only when platform entry, hook sites
  or early boot changed; service-only builds don't need it. Record deferred
  checks instead of blocking. Never silently launch a writing updater.
- Risk posture: the owner has three identical radios, so a bricked MAIN or
  head costs downtime, not hardware. Move fast and experiment on a bench or
  spare unit, then promote to the truck. The one-way doors are TX (legal and
  hardware damage), per-unit calibration in stock EEPROM, and the resident
  boot block. Spares can't fix those.
- Never write boot block, `0xFFFFBFE8..0xFFFFBFF8` descriptor/signature,
  boot-version strings or stock EEPROM. Never directly write DTMUTE. Patcher
  guards do not authorize arbitrary hardware writes.
- One driver per serial port or updater. Coordinate and check ownership; a
  background snap/watch can block debug. An idle-looking pane is not proof
  that its device resources are free.
- Confirm display/control paths with live RAM before building on static guesses.
  MAIN text-page geometry is not the head's graphics API. CONTROLLER
  experiments are allowed on a non-truck unit; keep a known-good head image
  and a donor head on hand. No unproven DR/DPRS TX handlers.

## Shared work and release hygiene

- Respect owned paths and uncommitted work; ask before editing another active
  lane. Delegation is explicit, with one bounded scope and a review handoff.
  Stage exact paths, never `git add -A target/` or `tools/`.
- Use isolated `BUILD=` directories for review. Do not overwrite a release
  artifact under the same version after giving it to the owner. Report exact
  commit/config/toolchain/artifact hashes and unperformed acceptance checks.
- Treat status structures as versioned APIs; update every reader. Permanent
  objects use generated header dependencies; release builders force rebuilds.
- Vendor inputs, firmware images, updater streams/payloads, private logs,
  codeplugs/dumps, credentials, build outputs and agent worktrees stay outside
  git. This applies to reachable history and GitHub assets as well as HEAD.
- Before source publication run `tools/check_repo.py` against the exact tree
  and history, plus source-only host CI. Do not push local archive/research
  branches or use `--all`/`--mirror`; their history contains excluded captures.
- GitHub source publication is not general firmware release qualification.
  Do not invent a license or repository visibility choice for the owner.

Keep work token-conscious: inspect existing receipts, run meaningful focused
checks, and communicate changed facts or blockers rather than routine polling.

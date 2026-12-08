# Agent entry point

`AGENTS.md` is a symlink to this file. Project: MAIN-only custom firmware for
the Icom ID-5100. Stock firmware owns the hardware drivers; our service adds
analog APRS behavior. This is independent experimental work.

## Orient before acting

1. Read `OVERVIEW.md` first for addresses, ABI, traps and boundaries.
2. Read `notes/STATUS.md` for the current checkpoint/evidence and
   `notes/ROADMAP.md` for the work order. `README.md` is the human entry point;
   `notes/README.md` indexes evidence. `notes/APRS-READINESS.md` maps components.
3. Inspect `git status`, actual artifacts and any active resource owner before
   editing or using hardware. Old notes, pane names and build versions are
   historical evidence, not current ownership or device identity.

Update facts in place: status in STATUS, priorities in ROADMAP, technical
contracts in OVERVIEW (~150 lines, no dates/changelog/war stories), one topic
per evidence note. Keep static inference, host checks, live RAM, RF decoding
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
  install-select MAIN; explicit trigger different from device identity.
  See `docs/BUILD.md` and `docs/INSTALL.md`.
- After flash: ping, version and disarmed/fault-free status; owner no-write
  recovery drill via `tools/update_probe.py` in QUICK mode. If the owner defers
  a physical check, record the gap instead of blocking unrelated authorized
  work or claiming acceptance. Never silently launch a writing updater.
- Never write boot block, `0xFFFFBFE8..0xFFFFBFF8` descriptor/signature,
  boot-version strings or stock EEPROM. Never directly write DTMUTE. Patcher
  guards do not authorize arbitrary hardware writes.
- One driver per serial port or updater. Coordinate and check ownership; a
  background snap/watch can block debug. An idle-looking pane is not proof
  that its device resources are free.
- Confirm display/control paths with live RAM before building on static guesses.
  MAIN text-page geometry is not the head's graphics API. No CONTROLLER change
  before separate recovery qualification; no unproven DR/DPRS TX handlers.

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

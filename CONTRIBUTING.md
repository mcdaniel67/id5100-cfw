# Contributing

Read [README.md](README.md), [current status](notes/STATUS.md) and the
[architecture map](OVERVIEW.md). Agents also follow [AGENTS.md](AGENTS.md).
The [roadmap](notes/ROADMAP.md) is the single work order.

## Work without hardware first

Requirements: Python 3.11+, GNU make and a host C compiler with AddressSanitizer
and UndefinedBehaviorSanitizer. A GNU RX toolchain is needed only for target
builds; vendor fixtures and real hardware are optional local prerequisites.

```sh
python3 -m unittest discover -s tests
python3 -m unittest discover -s tools -p test_wirecodec.py
make -C target/ui check
make -C target/platform host-check
make -C target/service host-check
make -C target host-check
python3 tools/check_repo.py
```

Run focused checks while developing; run the complete applicable set before a
firmware candidate. [Build instructions](docs/BUILD.md) distinguish host-only
and local vendor/target checks. Report skips and unperformed device acceptance.
Optional SDR analysis uses NumPy plus local SDR/Dire Wolf tools; it is not a
requirement to run the standard host suite.

## Scope and evidence

- Identify owned paths before editing in a shared checkout. Respect another
  lane's uncommitted work. Stage explicit paths; never broad-add generated or
  private material. Preserve the existing working path.
- Separate source/static inference, host tests, live device state, RF decode
  and APRS-IS delivery. None substitutes for the others.
- Put current facts in `notes/STATUS.md`, work order in `notes/ROADMAP.md`,
  addresses/contracts in `OVERVIEW.md`, and one topic's evidence in its note.
  Update a note in place; don't append a new status page every session.
- A claim about a stock display/control path needs live evidence before reuse.
  No unqualified DR/DPRS handler calls or head firmware changes.
- Keep build data and constants separate where RX word-swapping requires it.
  Change public state magic/revision when semantics change and update all
  readers. Compiler-generated dependencies and clean release builds prevent
  stale ABI guards; audit actual bytes as well as testing source.

## Changes for review

Describe the user-visible problem/result, changed contracts, checks and device
limits. Include exact reproduction commands. Tests should exercise failure
boundaries and actual behavior. Keep unrelated improvements separate.
Do not include Icom binaries, updater captures, logs/dumps, codeplugs, raw
packets containing personal data, credentials or agent worktrees.
The [publishing gate](docs/PUBLISHING.md) checks the index and reachable history.

Transmission requires the owner's authorization; dummy load first. The owner
handles physical flashing. No agent may silently take over a serial port or
updater. [Operator and recovery procedure](docs/INSTALL.md).

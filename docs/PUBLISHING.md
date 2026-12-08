# Publishing source to GitHub

Publishing the research/source repository and releasing generally usable radio
firmware are separate gates. [STATUS.md](../notes/STATUS.md) lists evidence
and gaps; [ROADMAP.md](../notes/ROADMAP.md) keeps unfinished features visible.

## What belongs in the repository

Original code, small guarded patch descriptions, tests/generated source
fixtures, documentation and the owner's annotated board photograph. Not the
Icom updater, extracted firmware, encrypted/raw upload streams, loader payloads,
logs carrying vendor bytes, IQ/audio captures, codeplugs/dumps, credentials,
agent worktrees or generated firmware/updater artifacts. Local build hashes
and short ABI/guard evidence are not distributed firmware images.

Harness captures contain vendor upload data, including a reconstructable MAIN
stream. They live only in ignored `work/private-harness/`; tests that need
them skip when absent.

## History

`main` is a source-only history: it was squashed to one root commit before the
repository went public. The full research history contains excluded vendor
captures and stays local. Never push archive or backup branches, `--all`,
`--mirror`, bundles or arbitrary tags. Do not rewrite public history to clean
a leak; stop and coordinate instead.

## Before every push

1. Commit only reviewed original files, staged by explicit path.
2. `python3 tools/check_repo.py --revision HEAD --history` must pass. It rejects
   prohibited artifact paths, broken Markdown links and common credential
   patterns; it is a bounded check, not a guarantee.
3. For larger changes, run the host suites in a fresh checkout with no `work/`,
   vendor fixtures or RX toolchain, and record skips.
4. Push only `main`. Actions run source/host checks only: no vendor artifacts,
   secrets, device access or automatic binary release.

## Current state

[mcdaniel67/id5100-cfw](https://github.com/mcdaniel67/id5100-cfw) is
**public**, MIT for original project material, default branch `main` only, no
releases or Actions artifacts. Host CI runs tree/history hygiene, the Python
suites, the sanitized UI programs and the platform/service/lifecycle host
suites, with no vendor inputs, secrets or device access. A source push is not
a firmware release; never upload generated vendor-containing updater artifacts.

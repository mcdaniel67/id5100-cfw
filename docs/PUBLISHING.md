# Publishing source to GitHub

Publishing the stock-based product source and releasing radio firmware are separate gates. [ROADMAP.md](../notes/ROADMAP.md) keeps open checks
and unfinished features visible. What is installed on the owner's radios,
install receipts and private artifact hashes are never published.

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

## Verify the destination

The product repository is [mcdaniel67/id5100-cfw](https://github.com/mcdaniel67/id5100-cfw).
Keep the private reconstruction repository separate. Check the destination
even when a local checkout has no remote configured.

```sh
base=$(git ls-remote https://github.com/mcdaniel67/id5100-cfw.git refs/heads/main | cut -f1)
test -n "$base" && git merge-base --is-ancestor "$base" HEAD
git log --oneline "$base"..HEAD
git diff --stat "$base"..HEAD
git diff --check "$base"..HEAD
```

Stop if the lookup fails, the object is absent locally or the ancestry check
fails. Review the entire outgoing range, including intermediate commits.
[Host CI](../.github/workflows/host-checks.yml) checks source and host tests.
Use the [build guide](BUILD.md) for the separate firmware checks.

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

Eight legacy harness capture files were found tracked during the documentation
pass. They contain vendor upload data, including a reconstructable MAIN stream.
Owner-local copies are retained under `work/private-harness/`, and originals
remain ignored at their old paths. `wirecodec` now looks for the private copies;
fixture-dependent tests skip when absent. Do not put them in release assets.

## Initial publication history

Removing those paths from the current tree is insufficient: old commits still
contain them. With no existing remote, initial GitHub publication uses a **new
source-only root commit**, preserving the complete research history under a
local `archive/research-history-*` branch. The GitHub `main` starts at the
reviewed source snapshot. Old commit IDs in research notes remain provenance
labels, not promises that GitHub can resolve them.

Never push that archive branch, `--all`, `--mirror`, local backup bundles or
arbitrary tags from the research history. Future ordinary commits continue on
the source-only `main`. Do not rewrite shared remote history to clean a leak;
stop and coordinate if a previously published artifact is discovered.

## Gate before pushing

1. Commit only reviewed original files, including the installed UI work.
2. Run `python3 tools/check_repo.py` for the current index/worktree and
   `python3 tools/check_repo.py --revision HEAD --history` for the exact tree
   and reachable history to publish. The checker rejects prohibited artifact
   paths, broken shipped Markdown links and common credential/private-key
   patterns. It is a bounded check, not a guarantee of every possible secret.
3. Test a fresh source-only archive with no `work/`, vendor fixtures or RX
   toolchain. Run host tests/CI there; record skips. Run local vendor/target
   checks separately. Publishing must not require distributing private inputs.
4. Confirm repository owner/name, visibility and license selection. Do not
   assign a license to Icom material or imply a source push is a firmware release.
5. Push **only main**, verify the remote head matches and the intended files
   are present. Actions should run only source/host checks, with no vendor
   artifacts, secrets, device access or automatic binary release.

A push receipt records repository URL/visibility, branch/head and validation
results. It does not include tokens or private binary data.

## Documentation-pass validation receipt

The staged source snapshot contains 286 files. Local gates passed: shipped
Markdown links, prohibited paths and common credential patterns; 255 Python
tests with 15 skips; 16 wirecodec tests using private owner fixtures; complete
module checks (including RX noise scenarios) and service host/target checks.

A separate fresh git snapshot under ignored `work/publication-source-check/`
was tested with no vendor/capture files and the RX toolchain masked using a
filesystem sandbox. Its exact tree/history source check passed; 255 Python
tests passed with 108 prerequisite skips; the wirecodec suite reported 12
tests, one capture-class skip; UI, platform, service and lifecycle host suites
passed. This exercises the same source-only commands as GitHub Actions.
Full logs remain private under `work/` or the owner workspace, not GitHub.

The no-history source snapshot is intentional. Owner selected **private**
`mcdaniel67/id5100-cfw` and the **MIT** license for original project material.
The initial source-only root is `f7c8b3e`; full research history remains local
at `archive/research-history-prepublication`. Only `main` was pushed.

## Verified GitHub publication

- Repository: [mcdaniel67/id5100-cfw](https://github.com/mcdaniel67/id5100-cfw).
- API confirms **PRIVATE**, non-empty, default branch `main`, MIT license.
- Initial published head `bb216dbb3968eb471aaf3d0d30dc14b74472d05e` matched the
  local head at push. Subsequent documentation receipts are ordinary commits.
- Remote branch listing contains only `main`; no research archive was pushed.
- [Initial GitHub Actions run](https://github.com/mcdaniel67/id5100-cfw/actions/runs/47423960947)
  completed **successfully**: exact tree/history hygiene, Python suites, seven
  sanitized UI programs, platform/service/lifecycle host suites.
- Initial push was rejected because the CLI OAuth login lacked `workflow`
  scope. Owner completed GitHub device authorization; retry succeeded without
  removing CI. Repository-local HTTPS credential helper uses `gh`; no token
  is stored in project files. SSH was not needed.

This is verified source publication, not a firmware binary release or new
radio acceptance. Do not upload generated vendor-containing updater artifacts.

## Notes and patch consolidation

The subsequent cleanup consolidates 65 notes into 25 topic/reference notes
(about 73% fewer lines), removes superseded session plans, and rewires source
citations. Prior detail remains in clean Git history, not another archive
folder. `patches/` now has one supported integrated manifest; five historical
inputs are isolated under `tests/fixtures/patches/`, and unused snapshots are
removed. Legacy generators write ignored `work/legacy-patches/` outputs.
Firmware remains C/RX assembly; an isolated integrated build compares byte-
identically with the installed candidate's existing build. No flash required.

"""Build identity of our MAIN images: target/build_id.h.

The updater version at FFF00480 stays 5100-E00. This record says which build
it is. Builds up to 1.99-E00 have no record and are named by that version."""
import subprocess
from pathlib import Path

VERSION_AT, RECORD_AT, SIZE = 0xFFF00480, 0xFFFCDD18, 32
FAMILY = "5100-E00"
RELEASE = "2026.12"
ROOT = Path(__file__).resolve().parents[1]


def decode(record: bytes) -> dict | None:
    if len(record) != SIZE or record[:4] != b"CFW1":
        return None
    try:
        release, commit = (part.rstrip(b"\0").decode("ascii") for part in (record[4:20], record[20:]))
    except UnicodeDecodeError:
        return None
    return dict(release=release, commit=commit) if (release + commit).isprintable() else None


def describe(version: bytes, record: bytes) -> str:
    build = decode(record)
    return f"{build['release']} ({build['commit']})" if build else version.decode("ascii", "replace")


def from_image(main: bytes) -> str:
    at = lambda address, size: main[address - 0xFFF00000:address - 0xFFF00000 + size]  # noqa: E731
    return describe(at(VERSION_AT, 8), at(RECORD_AT, SIZE))


def from_git(final: bool = False) -> tuple[str, str]:
    """(release, commit) for a new build. Only a clean tree can be final."""
    git = lambda *args: subprocess.check_output(["git", "-C", str(ROOT), *args], text=True).strip()  # noqa: E731
    dirty = bool(git("status", "--porcelain", "--untracked-files=no"))
    if final and dirty:
        raise ValueError("a final build needs a clean tree")
    return RELEASE + ("" if final else " test"), git("rev-parse", "HEAD")[:7] + ("+" if dirty else "")

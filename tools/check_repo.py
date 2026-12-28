#!/usr/bin/env python3
"""Check source publication inputs, local Markdown links and common secrets.

Default: indexed paths with working-tree contents. --revision inspects the exact
committed tree; --history additionally rejects prohibited paths in its ancestry.
No network, hardware, writes or secret values in diagnostics.
"""
from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path, PurePosixPath
from urllib.parse import unquote

ROOT = Path(__file__).resolve().parents[1]
ARTIFACT_SUFFIXES = {'.exe', '.bin', '.elf', '.o', '.map', '.syms', '.wav', '.u8',
                     '.stream', '.payload', '.log', '.apk', '.aab', '.jks', '.keystore', '.id5100', '.icf', '.pyc'}
PRIVATE_DIRS = {'work', 'original', 'extracted', '.claude', '.codex', '__pycache__'}
SECRETS = [
    ('private key', re.compile(rb'-----BEGIN (?:RSA |EC |OPENSSH |DSA )?PRIVATE KEY-----')),
    ('GitHub token', re.compile(rb'\bgh[pousr]_[A-Za-z0-9]{30,}\b|\bgithub_pat_[A-Za-z0-9_]{40,}\b')),
    ('AWS access key', re.compile(rb'\bAKIA[0-9A-Z]{16}\b')),
]
LINK = re.compile(r'!?\[[^\]\n]*\]\((<[^>]+>|[^\s)]+)(?:\s+"[^"\n]*")?\)')


def git(*args: str) -> bytes:
    return subprocess.check_output(['git', '-C', str(ROOT), *args])


def prohibited(name: str) -> bool:
    p = PurePosixPath(name)
    return (p.parts[0] in {'ports', 'candidates', 'worktrees'} or name.startswith('src/main/')
            or name in {'leaves.tsv', 'android/local.properties'}
            or p.name == 'local_config.h'
            or any(part in PRIVATE_DIRS or part == 'build' or part.startswith('build-')
                for part in p.parts)
            or p.name == '.env' or p.name.startswith('.env.')
            or p.suffix.lower() in ARTIFACT_SUFFIXES
            or name.startswith('tools/harness/capture-'))


def anchors(data: bytes) -> set[str]:
    """GitHub's heading ids."""
    seen, out, code = {}, set(), False
    for line in data.decode('utf-8').splitlines():
        if line.startswith('```'):
            code = not code
        m = re.match(r'#+\s+(.*)', line)
        if code or not m:
            continue
        text = re.sub(r'\[([^]]*)\]\([^)]*\)', r'\1', m[1].strip()).lower()
        slug = re.sub(r'[^\w\- ]', '', text).replace(' ', '-')
        n = seen[slug] = seen.get(slug, -1) + 1
        out.add(f'{slug}-{n}' if n else slug)
    return out


def inspect(files: dict[str, bytes], modes: dict[str, str]) -> list[str]:
    errors = []
    for name, data in files.items():
        if prohibited(name):
            errors.append(f'{name}: prohibited private/vendor/build artifact path')
        for label, pattern in SECRETS:
            if pattern.search(data):
                errors.append(f'{name}: possible {label}; review locally (value withheld)')
        if modes.get(name) == '120000':
            target = (PurePosixPath(name).parent / data.decode('utf-8')).as_posix()
            if target not in files:
                errors.append(f'{name}: symlink target is not a shipped file')
            continue
        if not name.endswith('.md'):
            continue
        # Evidence receipt paths in inline code are not hyperlinks. Real local
        # links must resolve in the shipped tree; external URLs stay external.
        for match in LINK.finditer(data.decode('utf-8')):
            raw, _, section = unquote(match[1].strip('<>')).partition('#')
            if re.match(r'^[a-zA-Z][a-zA-Z0-9+.-]*:', raw):
                continue
            if not raw:
                raw = PurePosixPath(name).name
            path = PurePosixPath(name).parent / raw
            parts = []
            for part in path.parts:
                if part == '..':
                    if parts: parts.pop()
                    else: parts.append('..')
                elif part != '.': parts.append(part)
            target = '/'.join(parts)
            if raw.startswith('/') or target not in files:
                errors.append(f'{name}: unshipped local link {raw}')
            elif section and target.endswith('.md') and section not in anchors(files[target]):
                errors.append(f'{name}: no section #{section} in {target}')
    return errors


def snapshot(revision: str | None) -> tuple[dict[str, bytes], dict[str, str]]:
    files, modes = {}, {}
    if revision:
        entries = git('ls-tree', '-rz', revision).split(b'\0')
        for entry in entries:
            if not entry: continue
            meta, raw_name = entry.split(b'\t', 1)
            mode, kind, oid = meta.decode().split()
            name = raw_name.decode()
            if kind != 'blob':
                raise ValueError(f'{name}: submodule/non-blob publication input requires review')
            files[name] = git('cat-file', 'blob', oid)
            modes[name] = mode
    else:
        for raw_name in git('ls-files', '-z').split(b'\0'):
            if not raw_name: continue
            name = raw_name.decode()
            p = ROOT / name
            if p.is_symlink():
                import os
                files[name] = os.readlink(p).encode()
                modes[name] = '120000'
            elif p.is_file(): files[name] = p.read_bytes()
            else: raise ValueError(f'{name}: indexed path missing from working tree')
    return files, modes


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--revision', help='exact committed tree to inspect')
    ap.add_argument('--history', action='store_true', help='also inspect reachable historical paths')
    a = ap.parse_args()
    if a.history and not a.revision: ap.error('--history requires --revision')
    try:
        files, modes = snapshot(a.revision)
        errors = inspect(files, modes)
        if a.history:
            names = set(git('log', '--format=', '--name-only', a.revision, '--').decode().splitlines())
            errors += [f'history: {name}: prohibited path reachable from {a.revision}'
                       for name in sorted(names) if name and prohibited(name)]
        if errors:
            print('\n'.join(errors), file=sys.stderr)
            return 1
        print(f'Source check passed: {len(files)} files, shipped Markdown links, artifact paths and credential patterns'
              + ('; reachable history paths checked' if a.history else ''))
        return 0
    except (OSError, ValueError, subprocess.CalledProcessError) as e:
        print(f'Source check failed: {e}', file=sys.stderr)
        return 1


if __name__ == '__main__':
    raise SystemExit(main())

"""Publication boundaries: vendor-bearing text, links, symlinks and secrets."""
import importlib.util
from pathlib import Path
import unittest

spec = importlib.util.spec_from_file_location('repo_check', Path(__file__).resolve().parents[1] / 'tools/check_repo.py')
repo_check = importlib.util.module_from_spec(spec)
spec.loader.exec_module(repo_check)


class PublicationInputs(unittest.TestCase):
    def test_vendor_text_and_build_artifacts_are_rejected(self):
        for name in ('ports/wave/address.c', 'candidates/main/address.c', 'src/main/leaf.c',
                     'leaves.tsv', 'android/local.properties', 'android/app-debug.apk',
                     'hardware/xiao-kiss/main/local_config.h', 'release.jks',
                     'work/private-harness/capture.log', 'tools/harness/capture-main-app.stream',
                     'tools/harness/capture-loader.payload', 'extracted/vendor.exe',
                     'target/beacon/build-auto/test.bin', '.claude/worktrees/lane/code.c',
                     'backup.id5100', '.env.local'):
            with self.subTest(name=name): self.assertTrue(repo_check.prohibited(name))
        self.assertFalse(repo_check.prohibited('target/generated/fixed_beacon.h'))
        self.assertFalse(repo_check.prohibited('notes/assets/board.png'))

    def test_shipped_relative_links_and_agent_symlink(self):
        files = {'README.md': b'[guide](docs/BUILD.md#compile)',
                 'docs/BUILD.md': b'## Compile\n[back](../README.md)\n`work/private.log`',
                 'AGENTS.md': b'CLAUDE.md', 'CLAUDE.md': b'# Rules\n'}
        self.assertEqual(repo_check.inspect(files, {'AGENTS.md': '120000'}), [])
        files['README.md'] += b' [gone](docs/BUILD.md#install)'
        self.assertTrue(any('no section #install' in e for e in repo_check.inspect(files, {})))
        files['docs/BUILD.md'] += b'\n[missing](../private/file.md)'
        self.assertTrue(any('unshipped local link' in e for e in repo_check.inspect(files, {})))
        self.assertTrue(repo_check.inspect({'AGENTS.md': b'../outside.md'}, {'AGENTS.md': '120000'}))

    def test_secret_diagnostics_withhold_value(self):
        token = b'gh' + b'p_' + b'A' * 36
        errors = repo_check.inspect({'config.txt': token}, {})
        self.assertTrue(errors)
        self.assertNotIn(token.decode(), '\n'.join(errors))
        key = b'-----BEGIN ' + b'OPENSSH PRIVATE KEY-----'
        self.assertTrue(repo_check.inspect({'private.pem': key}, {}))


if __name__ == '__main__': unittest.main()

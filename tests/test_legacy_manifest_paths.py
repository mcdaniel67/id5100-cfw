"""Relocated legacy manifests must remain local and resolve payloads correctly."""
import contextlib
import importlib.util
import io
from pathlib import Path
import tempfile
import tomllib
import unittest
from unittest.mock import patch

spec = importlib.util.spec_from_file_location('legacy_build', Path(__file__).resolve().parents[1] / 'tools/target/build_beacon.py')
legacy_build = importlib.util.module_from_spec(spec)
spec.loader.exec_module(legacy_build)


class LegacyManifestPaths(unittest.TestCase):
    def check_variant(self, flags, folder, manifest_name):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            payload = root / 'target/beacon' / folder
            payload.mkdir(parents=True)
            (payload / 'beacon.bin').write_bytes(b'local test payload')
            (payload / 'scheduler_hook.bin').write_bytes(b'test hook')

            def generate_platform(argv, **kwargs):
                self.assertTrue(str(argv[1]).endswith('build_platform_hooks.py'))
                dest = Path(argv[argv.index('-o') + 1])
                dest.write_text('schema = 1\n')

            with patch.object(legacy_build, 'ROOT', root), \
                 patch.object(legacy_build.subprocess, 'run', side_effect=generate_platform), \
                 patch('sys.argv', ['build_beacon.py', *flags]), \
                 contextlib.redirect_stdout(io.StringIO()):
                legacy_build.main()
            self.assertFalse((root / 'patches').exists())
            manifest = root / 'work/legacy-patches' / manifest_name
            records = tomllib.loads(manifest.read_text())['patch']
            files = [(manifest.parent / p['file']).resolve() for p in records if 'file' in p]
            self.assertIn(payload / 'beacon.bin', files)
            for p in files: self.assertTrue(p.is_file())
            if '--scheduler-hook' in flags:
                self.assertIn(payload / 'scheduler_hook.bin', files)

    def test_fixed(self): self.check_variant([], 'build', 'platform-beacon.toml')
    def test_dynamic(self): self.check_variant(['--dynamic'], 'build-dynamic', 'platform-aprs.toml')
    def test_auto_hook_relative_path(self):
        self.check_variant(['--dynamic', '--auto', '--scheduler-hook'], 'build-auto', 'platform-aprs.toml')


if __name__ == '__main__': unittest.main()

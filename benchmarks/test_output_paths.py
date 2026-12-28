"""Protect prebuilt compilers from accidental benchmark result writes."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent


class OutputPaths(unittest.TestCase):
    def test_compiler_aliases(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            compiler = root / 'rodeo'
            original = b'#!/bin/sh\necho invoked > marker\nexit 1\n'
            compiler.write_bytes(original)
            compiler.chmod(0o700)
            (root / 'link').symlink_to(compiler)
            os.link(compiler, root / 'hardlink')
            for script in ('compile.py', 'run.py'):
                for target in ('rodeo', 'link', 'hardlink', 'new/../rodeo'):
                    with self.subTest(script=script, target=target):
                        p = subprocess.run([sys.executable, HERE / script, '--workdir', 'work',
                                            '--rodeo-bin', compiler, '--output', target],
                                           cwd=root, capture_output=True, text=True, timeout=10)
                        self.assertEqual(p.returncode, 2, p.stderr)
                        self.assertIn('--output must not refer to --rodeo-bin', p.stderr)
                        self.assertFalse((root / 'marker').exists())
                        self.assertEqual(compiler.read_bytes(), original)


if __name__ == '__main__':
    unittest.main()

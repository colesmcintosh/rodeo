"""Exercise the documented report command with published and mismatched records."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
RESULTS = HERE / 'results'
RUNTIME = RESULTS / 'linux-x86_64-d520074.json'
BUILD = RESULTS / 'compile-linux-x86_64-d520074.json'


class ReportTest(unittest.TestCase):
    def render(self, runtime, build):
        with tempfile.TemporaryDirectory() as tmp:
            paths = [Path(tmp) / name for name in ('runtime.json', 'build.json')]
            for path, record in zip(paths, (runtime, build)):
                path.write_text(json.dumps(record))
            return subprocess.run([sys.executable, HERE / 'report.py', *paths],
                                  capture_output=True, timeout=10)

    def test_baseline(self):
        p = self.render(json.loads(RUNTIME.read_text()), json.loads(BUILD.read_text()))
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual(p.stdout, (RESULTS / 'summary-d520074.md').read_bytes())

    def test_prebuilt(self):
        runtime, build = json.loads(RUNTIME.read_text()), json.loads(BUILD.read_text())
        for record in (runtime, build):
            del record['rodeo_commit']
            record['compiler'] = {'sha256': 'a' * 64}
        p = self.render(runtime, build)
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertIn(b'Hello build and ride latency', p.stdout)
        build['compiler']['sha256'] = 'b' * 64
        self.rejected(runtime, build, b'same Rodeo')

    def rejected(self, runtime, build, reason):
        p = self.render(runtime, build)
        self.assertNotEqual(p.returncode, 0)
        self.assertIn(reason, p.stderr)
        self.assertEqual(p.stdout, b'')

    def test_invalid_pair(self):
        runtime, build = json.loads(RUNTIME.read_text()), json.loads(BUILD.read_text())
        self.rejected(runtime, dict(build, rodeo_commit='a' * 40), b'same Rodeo')
        self.rejected(runtime, dict(build, compiler={'sha256': 'a' * 64}), b'same Rodeo')
        self.rejected(runtime, dict(build, units='s'), b'samples in ms')
        self.rejected(runtime, {'mode': 'preflight'}, b'samples in ms')


if __name__ == '__main__':
    unittest.main()

"""Validate raw runtime trials before emitting any scoreboard rows."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
RESULTS = HERE / 'results'
RUNTIME = RESULTS / 'linux-x86_64-d520074.json'


class RuntimeReport(unittest.TestCase):
    def render(self, record):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'runtime.json'
            path.write_text(json.dumps(record))
            return subprocess.run([sys.executable, HERE / 'report.py', path],
                                  capture_output=True, timeout=10)

    def test_baseline_and_subset(self):
        p = subprocess.run([sys.executable, HERE / 'report.py', RUNTIME,
                            RESULTS / 'compile-linux-x86_64-d520074.json'],
                           capture_output=True, timeout=10, check=True)
        self.assertEqual(p.stdout, (RESULTS / 'summary-d520074.md').read_bytes())
        data = json.loads(RUNTIME.read_text())
        data['runs'] = {'startup': data['runs']['startup']}
        p = self.render(data)
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertIn(b'Hello startup', p.stdout)
        self.assertNotIn(b'Directory walk', p.stdout)

    def test_invalid_runs(self):
        for change in (lambda d: d['runs'].clear(),
                       lambda d: d['runs']['csv'].pop('Rust'),
                       lambda d: d['runs']['startup']['Go'].pop(),
                       lambda d: d['runs']['csv']['Node'].append({}),
                       lambda d: d['method'].update(trials=0)):
            data = json.loads(RUNTIME.read_text())
            change(data)
            self.rejected(data)

    def test_invalid_measurements(self):
        for field, value in [('ms', float('nan')), ('ms', float('inf')), ('ms', -1),
                             ('ms', True), ('rss_kib', -1), ('rss_kib', 1.5), ('rss_kib', None)]:
            with self.subTest(field=field, value=value):
                data = json.loads(RUNTIME.read_text())
                data['runs']['cpu_conc']['Python'][-1][field] = value
                self.rejected(data)

    def rejected(self, data):
        p = self.render(data)
        self.assertNotEqual(p.returncode, 0)
        self.assertEqual(p.stdout, b'')
        self.assertNotIn(b'Traceback', p.stderr)


if __name__ == '__main__':
    unittest.main()

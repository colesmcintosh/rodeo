"""Exercise the real Linux timing wrapper and its Python consumer."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

if __package__:
    from . import run
else:
    import run


@unittest.skipUnless(sys.platform.startswith('linux'), 'Linux wait4 wrapper')
class WrapperTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.wrapper = Path(tmp.name) / 'bench_run'
        subprocess.run(['cc', '-std=c11', '-O2', run.HERE / 'bench_run.c', '-o', cls.wrapper],
                       check=True)

    def sample(self, diagnostic, status=0, expected=b'hello\n'):
        code = f"import os; os.write(2, {diagnostic!r}); print('hello'); raise SystemExit({status})"
        return run.run_one(self.wrapper, [sys.executable, '-c', code], expected, os.environ)

    def test_unterminated_diagnostics(self):
        for diagnostic in (b'', b'warning', b'warning: \xff'):
            with self.subTest(diagnostic=diagnostic):
                sample = self.sample(diagnostic)
                self.assertGreaterEqual(sample['ms'], 0)
                self.assertGreaterEqual(sample['rss_kib'], 0)

    def test_ambiguous_records(self):
        # Previously the final warning hid the real record and the child
        # supplied both reported measurements.
        with self.assertRaisesRegex(RuntimeError, 'invalid timing'):
            self.sample(b'BENCH 700 10\nwarning')

    def test_failed_child_or_wrong_output(self):
        with self.assertRaisesRegex(RuntimeError, 'status=7'):
            self.sample(b'warning', status=7)
        with self.assertRaisesRegex(RuntimeError, 'actual='):
            self.sample(b'warning', expected=b'other\n')


if __name__ == '__main__':
    unittest.main()

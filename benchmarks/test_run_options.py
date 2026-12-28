"""Exercise runner option checks before setup, even under python -O."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

RUN = Path(__file__).resolve().with_name('run.py')


class RunOptions(unittest.TestCase):
    def test_invalid_schedule(self):
        cases = [
            (['--trials', '0'], 'must be positive'),
            (['--startup-trials', '-1'], 'must be positive'),
            (['--warmups', '-1'], 'must be nonnegative'),
            (['--modes', 'startup', 'csv', 'startup'], 'must not repeat'),
        ]
        with tempfile.TemporaryDirectory() as tmp:
            for args, reason in cases:
                for flags in ([], ['-O']):
                    with self.subTest(args=args, flags=flags):
                        p = subprocess.run([sys.executable, *flags, RUN, '--workdir', 'work',
                                            '--output', 'out.json', '--rodeo-bin', 'missing', *args],
                                           cwd=tmp, capture_output=True, text=True, timeout=10)
                        self.assertEqual(p.returncode, 2, p.stderr)
                        self.assertIn(reason, p.stderr)
                        self.assertEqual(list(Path(tmp).iterdir()), [])


if __name__ == '__main__':
    unittest.main()

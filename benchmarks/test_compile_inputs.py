"""Run with RODEO_BIN=/absolute/path/to/rodeo python3 benchmarks/test_compile_inputs.py."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent


@unittest.skipUnless(os.getenv('RODEO_BIN'), 'set RODEO_BIN to a trusted compiler')
class CompileInputs(unittest.TestCase):
    def trial(self, mode, change=None):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            script = root / 'compile.py'
            shutil.copyfile(HERE / script.name, script)
            source = root / 'rodeo/hello.rodeo'
            source.parent.mkdir()
            shutil.copyfile(HERE / 'rodeo/hello.rodeo', source)
            # Forward every call to the actual executable. Change only private
            # copies after the final ride so outputs and cache hits stay valid.
            wrapper = root / 'candidate'
            wrapper.write_text("""#!/bin/sh
set -eu
"$REAL_RODEO" "$@"
if [ "$1" = ride ]; then
    echo ride >> calls
    if [ "$(wc -l < calls)" -eq "$LAST" ] && [ -n "$CHANGE" ]; then
        printf '\\n' >> "$CHANGE"
    fi
fi
""")
            wrapper.chmod(0o700)
            opts = ['--preflight-only'] if mode == 'preflight' else ['--trials', '1', '--ride-trials', '1']
            env = dict(os.environ, REAL_RODEO=str(Path(os.environ['RODEO_BIN']).resolve(strict=True)),
                       LAST='3' if mode == 'preflight' else '4',
                       CHANGE=str({'compiler': wrapper, 'fixture': source}.get(change, '')))
            output = root / 'result.json'
            p = subprocess.run([sys.executable, script, '--rodeo-bin', wrapper, '--workdir', 'work',
                                '--output', output, *opts], cwd=root, env=env, capture_output=True,
                               text=True, timeout=180)
            self.assertEqual(list((root / 'work').iterdir()), [])
            if change:
                self.assertNotEqual(p.returncode, 0)
                self.assertIn(change + ' changed during benchmark', p.stderr)
                self.assertFalse(output.exists())
            else:
                self.assertEqual(p.returncode, 0, p.stderr)
                result = json.loads(output.read_text())
                self.assertEqual(result['compiler']['sha256'], hashlib.sha256(wrapper.read_bytes()).hexdigest())
                if mode == 'preflight':
                    self.assertEqual({k: len(v) for k, v in result['calls'].items()},
                                     {'cold': 3, 'runtime_only': 2, 'warm': 0})
                else:
                    self.assertEqual(result['source_sha256'], hashlib.sha256(source.read_bytes()).hexdigest())
                    self.assertEqual([len(v) for v in result['samples'].values()], [1, 1, 1])

    def test_input_identity(self):
        for mode in ('preflight', 'timed'):
            for change in (None, 'compiler', 'fixture'):
                with self.subTest(mode=mode, change=change):
                    self.trial(mode, change)


if __name__ == '__main__':
    unittest.main()

"""Regression tests for benchmark setup. No toolchains or timings required."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent


class CargoSelection(unittest.TestCase):
    def test_comparative_setup(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            scripts = root / 'benchmarks'
            scripts.mkdir()
            for name in ('run.py', 'compile.py', 'cargo_artifact.py'):
                shutil.copyfile(HERE / name, scripts / name)

            # Stop on the first brand call, before any timing or comparator build.
            stale = root / 'target/release/rodeo'
            selected = root / 'custom target/triple/release/rodeo'
            for path in (stale, selected):
                path.parent.mkdir(parents=True)
                path.write_text('#!/bin/sh\necho "$0 $1" > called\nexit 23\n')
                path.chmod(0o700)
            cargo = root / 'cargo'
            cargo.write_text("""#!/bin/sh
set -eu
test "$1" = build
for flag in --locked --release --message-format=json-render-diagnostics; do
    case " $* " in *" $flag "*) ;; *) exit 1 ;; esac
done
cat messages
""")
            cargo.chmod(0o700)
            env = dict(os.environ, PATH=tmp + os.pathsep + os.environ['PATH'])

            def artifact(path, kind):
                return json.dumps({'reason': 'compiler-artifact', 'fresh': True,
                                   'target': {'name': 'rodeo', 'kind': [kind]},
                                   'executable': str(path)}) + '\n'

            for script in ('run.py', 'compile.py'):
                for count in (0, 1, 2):
                    with self.subTest(script=script, matches=count):
                        (root / 'messages').write_text(artifact(stale, 'lib') + count * artifact(selected, 'bin'))
                        called = root / 'called'
                        called.unlink(missing_ok=True)
                        proc = subprocess.run([sys.executable, scripts / script, '--workdir', 'work',
                                               '--output', 'result.json'], cwd=root, env=env,
                                              capture_output=True, text=True, timeout=10)
                        self.assertNotEqual(proc.returncode, 0)
                        self.assertFalse((root / 'result.json').exists())
                        if count == 1:
                            self.assertEqual(called.read_text(), f'{selected} brand\n')
                        else:
                            self.assertIn('Expected one Cargo executable', proc.stderr)
                            self.assertFalse(called.exists())


if __name__ == '__main__':
    unittest.main()

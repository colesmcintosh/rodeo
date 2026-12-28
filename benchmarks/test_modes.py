"""Verify selected fixture bytes and server lifetime without running timed trials."""
import hashlib
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

if __package__:
    from . import run
else:
    import run


class SelectedModes(unittest.TestCase):
    def test_only_selected_fixtures(self):
        baseline = json.loads((run.HERE / 'results/linux-x86_64-d520074.json').read_text())
        for modes, files in [(['startup'], []), (['http'], []), (['csv'], ['csv.txt']),
                             (['json_small', 'cpu_conc'], ['json_small.json'])]:
            with self.subTest(modes=modes), tempfile.TemporaryDirectory() as tmp:
                folder = Path(tmp)
                expected, info = run.make_fixtures(folder, modes)
                self.assertEqual(sorted(p.name for p in folder.iterdir()), files)
                self.assertEqual(info, {k: baseline['fixtures'][k] for k in modes})
                self.assertEqual({k: hashlib.sha256(v).hexdigest() for k, v in expected.items()},
                                 {k: baseline['expected_output_sha256'][k] for k in modes})

    @patch.object(run.subprocess, 'Popen')
    def test_no_server(self, spawn):
        with run.workload_server(Path('bin'), ['startup', 'csv']) as url:
            self.assertIsNone(url)
        spawn.assert_not_called()

    def test_server_cleanup(self):
        local = 'http://127.0.0.1:1234'
        for line in (local, ''):
            with self.subTest(line=line), patch.object(run.subprocess, 'Popen') as spawn:
                server = spawn.return_value
                server.stdout.readline.return_value = line
                with self.assertRaisesRegex(RuntimeError, 'trial failed' if line else 'local URL'):
                    with run.workload_server(Path('bin'), ['http']) as url:
                        self.assertEqual(url, local)
                        raise RuntimeError('trial failed')
                server.terminate.assert_called_once()
                server.wait.assert_called_once_with(timeout=10)


if __name__ == '__main__':
    unittest.main()

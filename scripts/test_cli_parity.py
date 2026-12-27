"""Exercise cli_parity.py through its public interface against a built Rodeo."""

import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


SCRIPT = Path(__file__).resolve().with_name("cli_parity.py")
RODEO = Path(os.environ.get("RODEO_REFERENCE", "target/debug/rodeo")).resolve()


class CliParity(unittest.TestCase):
    def invoke(self, reference, candidate, *tiers, status=0):
        with tempfile.TemporaryDirectory(prefix="parity test ") as temp:
            root = Path(temp)
            env = dict(os.environ, TMPDIR=temp, HOME=temp, RODEO_CACHE=temp)
            args = [sys.executable, SCRIPT, "--reference", reference, "--candidate", candidate]
            for tier in tiers:
                args.extend(["--tier", tier])
            result = subprocess.run(args, env=env, cwd=root, capture_output=True)
            self.assertEqual(result.returncode, status, result.stderr)
            self.assertEqual(list(root.iterdir()), [], "workdir or cache leaked")
            return json.loads(result.stdout) if result.stdout else None

    def test_self_check(self):
        report = self.invoke(RODEO, RODEO, "all")
        self.assertEqual(report["mode"], "self-check")
        self.assertEqual(report["unselected"], [])
        self.assertEqual(report["failed"], 0)
        self.assertEqual(report["reference"]["sha256"], hashlib.sha256(RODEO.read_bytes()).hexdigest())
        cases = {row["case"]: row["reference"] for row in report["cases"]}
        error = json.loads(cases["check/type"]["stdout"])
        self.assertEqual(error["diagnostics"][0]["span"]["file"], "main.rodeo")
        self.assertEqual(cases["ride/argv"]["stdout"], "--help\n--\n-h\n\ntwo words\n")
        self.assertIn("region,product", cases["ride/csv"]["report.txt"])
        self.assertEqual(cases["brand/hello"]["program"]["stdout"], "hello\n")
        self.assertEqual(cases["brand/type"]["program"], "absent")

    def test_noop_candidate(self):
        # A no-op succeeds silently like fmt, but leaves the source unchanged.
        report = self.invoke(RODEO, shutil.which("true"), "cli", "fmt", status=1)
        self.assertEqual(report["tiers"], ["cli", "fmt"])
        self.assertIn("ride", report["unselected"])
        diff = {row["case"]: row["differences"] for row in report["cases"]}
        self.assertEqual(diff["cli/help"], ["stdout"])
        self.assertEqual(diff["cli/unknown"], ["status", "stderr"])
        self.assertEqual(diff["fmt/indent"], ["main.rodeo"])

    def test_broken_reference_is_not_a_match(self):
        noop = shutil.which("true")
        self.assertIsNone(self.invoke(noop, noop, "check", status=2))


if __name__ == "__main__":
    unittest.main()

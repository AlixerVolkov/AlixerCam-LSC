import pathlib
import subprocess
import tempfile
import unittest

SCRIPT = pathlib.Path(__file__).resolve().parents[1] / "experimental/local-media/boot-lab.sh"

class BootLabTest(unittest.TestCase):
    def run_case(self, failures, expected, order, state):
        with tempfile.TemporaryDirectory() as d:
            root = pathlib.Path(d)
            trace = root / "trace"
            stages = []
            for name in ("network", "recovery", "mqtt", "media"):
                p = root / name
                p.write_text(f'#!/bin/sh\nprintf "%s\\n" "{name}" >> "{trace}"\nexit {int(name in failures)}\n')
                p.chmod(0o700)
                stages.append(str(p))
            run = root / "run"
            result = subprocess.run(["sh", str(SCRIPT), "--boot-lab", str(run), *stages], capture_output=True, timeout=5)
            self.assertEqual(result.returncode, expected, result.stderr)
            self.assertEqual(trace.read_text().splitlines(), order)
            self.assertEqual((run / "state").read_text().strip(), state)
            if "mqtt" in order:
                self.assertEqual((run / "mqtt").read_text().strip(), "failed" if "mqtt" in failures else "ready")

    def test_normal(self):
        self.run_case([], 0, ["network","recovery","mqtt","media"], "dispatched")

    def test_network_failure(self):
        self.run_case(["network"], 10, ["network"], "network_failed")

    def test_recovery_failure(self):
        self.run_case(["recovery"], 11, ["network","recovery"], "recovery_failed")

    def test_mqtt_failure(self):
        self.run_case(["mqtt"], 0, ["network","recovery","mqtt","media"], "dispatched")

    def test_media_failure(self):
        self.run_case(["media"], 12, ["network","recovery","mqtt","media"], "recovery_only")

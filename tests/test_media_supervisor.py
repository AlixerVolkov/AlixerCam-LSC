import pathlib
import subprocess
import tempfile
import time
import unittest

SCRIPT = pathlib.Path(__file__).resolve().parents[1] / "experimental/local-media/supervise.sh"

class MediaSupervisorTest(unittest.TestCase):
    def test_retry_limit(self):
        with tempfile.TemporaryDirectory() as d:
            root = pathlib.Path(d)
            count = root / "count"
            run = root / "run"
            result = subprocess.run(["sh", str(SCRIPT), str(run), "2", "1",
                "sh", "-c", 'echo attempt >> "$1"; exit 7', "mock", str(count)],
                timeout=8, capture_output=True)
            self.assertEqual(result.returncode, 1)
            self.assertEqual(count.read_text().splitlines(), ["attempt", "attempt"])
            self.assertEqual((run / "state").read_text().strip(), "exhausted")

    def test_concurrent_refusal(self):
        with tempfile.TemporaryDirectory() as d:
            result = subprocess.run(["sh", str(SCRIPT), d, "1", "1", "false"], capture_output=True, timeout=3)
            self.assertEqual(result.returncode, 5)

    def test_invalid_budget(self):
        with tempfile.TemporaryDirectory() as d:
            for limit in ("0", "11", "invalid"):
                result = subprocess.run(["sh", str(SCRIPT), d+"/run", limit, "1", "false"], timeout=3)
                self.assertEqual(result.returncode, 2)

    def test_termination(self):
        with tempfile.TemporaryDirectory() as d:
            run = pathlib.Path(d) / "run"
            p = subprocess.Popen(["sh", str(SCRIPT), str(run), "3", "1", "sleep", "60"])
            try:
                for _ in range(100):
                    if (run/"state").exists() and (run/"state").read_text().startswith("running"):
                        break
                    time.sleep(.02)
                else:
                    self.fail("Supervisor did not reach running")
                p.terminate()
                self.assertEqual(p.wait(timeout=5), 0)
                self.assertEqual((run/"state").read_text().strip(), "stopped")
            finally:
                if p.poll() is None:
                    p.kill()
                    p.wait()

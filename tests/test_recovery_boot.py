import hashlib
import pathlib
import subprocess
import tempfile
import unittest

SCRIPTS = pathlib.Path(__file__).resolve().parents[1] / "experimental/local-media"

class RecoveryBootTest(unittest.TestCase):
    def test_identity(self):
        with tempfile.TemporaryDirectory() as d:
            root = pathlib.Path(d)
            script = SCRIPTS / "recovery-identity.sh"
            def run():
                return subprocess.run(["sh", str(script), d], capture_output=True, text=True, timeout=5)
            self.assertEqual(run().returncode, 3)
            pair = root / "lsc-https-identity"
            pair.mkdir()
            (pair / "cert.pem").write_text("synthetic certificate")
            self.assertEqual(run().returncode, 3)
            (pair / "key.pem").write_text("synthetic key")
            self.assertEqual(run().stdout.splitlines(), [str(pair / "cert.pem"), str(pair / "key.pem")])
            (pair / "key.pem").unlink()
            (pair / "key.pem").symlink_to(pair / "cert.pem")
            self.assertEqual(run().returncode, 3)
            (root / "lsc_https_cert.pem").write_text("legacy certificate")
            (root / "lsc_https_key.pem").write_text("legacy key")
            self.assertEqual(run().stdout.splitlines(), [str(root / "lsc_https_cert.pem"), str(root / "lsc_https_key.pem")])

    def test_boot_confirmation(self):
        with tempfile.TemporaryDirectory() as d:
            root = pathlib.Path(d)
            status = root / "status"
            app = root / "app"
            app.write_bytes(b"synthetic APP")
            digest = hashlib.sha256(app.read_bytes()).hexdigest()
            script = SCRIPTS / "confirm-boot.sh"
            def run():
                return subprocess.run(["sh", str(script), "--confirm-lab", str(status), str(app)], capture_output=True, timeout=15)
            for original, rc, final in [
                ("committed " + "0"*64, 6, "committed " + "0"*64),
                ("committed invalid", 4, "committed invalid"),
                ("committed " + digest + " extra", 4, "committed " + digest + " extra"),
                ("pending " + digest, 0, "pending " + digest),
                ("committed " + digest, 0, "booted " + digest),
                ("booted " + digest, 0, "booted " + digest),
            ]:
                with self.subTest(original=original):
                    status.write_text(original + "\n")
                    result = run()
                    self.assertEqual(result.returncode, rc, result.stderr)
                    self.assertEqual(status.read_text(), final + "\n")
            status.unlink()
            self.assertEqual(run().returncode, 3)

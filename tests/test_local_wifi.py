"""Isolated shell tests; never touch a real network interface."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

SOURCE = Path(__file__).resolve().parents[1] / "experimental/local-wifi/sta.sh"

class LocalWifiTest(unittest.TestCase):
    def run_case(self, scenario, expected, arg="--start-lab", mode=0o600):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            bin_dir = root / "bin"
            bin_dir.mkdir()
            cfg = root / "wpa.conf"
            cfg.write_text("synthetic laboratory configuration\n")
            cfg.chmod(mode)
            hook = root / "dhcp-hook"
            hook.touch()
            hook.chmod(0o700)
            run = root / "run"
            script = root / "sta.sh"
            source = SOURCE.read_text()
            replacements = {
                "PATH=/bin:/sbin:/usr/bin:/usr/sbin": f"PATH={bin_dir}:/usr/bin:/bin",
                "cfg=/etc/config/alixer-wpa.conf": f"cfg={cfg}",
                "run=/tmp/alixer-wifi": f"run={run}",
                "/usr/share/udhcpc/default.script": str(hook),
            }
            for a, b in replacements.items():
                self.assertIn(a, source)
                source = source.replace(a, b)
            script.write_text(source)
            mock = """#!/bin/sh
name=${0##*/}
case "$name" in
pidof) [ "$SCENARIO" = owner ] && [ "$1" = anyka_ipc ];;
ifconfig)
    if [ "$SCENARIO" = no_interface ]; then exit 1; fi
    if [ "$SCENARIO" = active ] || [ -f "$LAB/lease" ]; then
        echo 'inet addr:192.0.2.10'
    fi
    exit 0;;
wpa_supplicant)
    touch "$LAB/wpa-started"
    [ "$SCENARIO" != wpa_fail ];;
wpa_cli)
    if [ "$SCENARIO" = association_fail ]; then echo wpa_state=SCANNING
    else echo wpa_state=COMPLETED; fi;;
udhcpc)
    touch "$LAB/dhcp-started"
    [ "$SCENARIO" != dhcp_fail ] || exit 1
    [ "$SCENARIO" = no_address ] || touch "$LAB/lease"
    exit 0;;
sleep) exit 0;;
esac
"""
            for name in ("pidof", "ifconfig", "wpa_supplicant", "wpa_cli", "udhcpc", "sleep"):
                p = bin_dir / name
                p.write_text(mock)
                p.chmod(0o700)
            if scenario == "concurrent":
                run.mkdir()
            result = subprocess.run(["sh", str(script), arg], env={**os.environ, "LAB": d, "SCENARIO": scenario}, capture_output=True, text=True, timeout=10)
            self.assertEqual(result.returncode, expected, result.stdout + result.stderr)
            if scenario in ("owner", "active", "concurrent", "no_interface") or expected in (2,3):
                self.assertFalse((root / "wpa-started").exists())
            if scenario in ("association_fail", "wpa_fail"):
                self.assertFalse((root / "dhcp-started").exists())
            if scenario in ("association_fail", "wpa_fail", "dhcp_fail", "no_address"):
                self.assertFalse(run.exists())
            if scenario == "success" and expected == 0:
                self.assertTrue((root / "lease").exists())
                self.assertTrue(run.exists())

    def test_scenarios(self):
        for scenario, expected in (("success",0),("owner",5),("active",5),("concurrent",5),("no_interface",4),("wpa_fail",1),("association_fail",6),("dhcp_fail",1),("no_address",7)):
            with self.subTest(scenario=scenario):
                self.run_case(scenario, expected)

    def test_explicit_invocation(self):
        self.run_case("success", 2, arg="")

    def test_private_permissions(self):
        self.run_case("success", 3, mode=0o644)

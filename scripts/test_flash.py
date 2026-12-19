#!/usr/bin/env python3
"""Exercise the USB helper with a simulated esptool, without a serial port."""

import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


class FlashTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.artifacts = self.root / "artifacts"
        self.state = self.root / ".flash"
        self.state.mkdir()
        self.script = self.root / "scripts" / "flash.py"
        self.script.parent.mkdir()
        shutil.copyfile(Path(__file__).with_name("flash.py"), self.script)
        self.old = self.package("old", "2026-01-01", "a")
        self.new = self.package("new", "2026-01-02", "b")
        self.package("dirty", "2026-01-03", "c", dirty=True)
        backup = self.root / "backup"
        backup.mkdir()
        (backup / "flash.bin").write_bytes(b"\xe9\x02\x02\x40" + bytes(4 * 1024 * 1024 - 4))
        self.manifest(backup)
        self.board = self.root / "board.bin"
        self.board.write_bytes((self.old / "firmware.bin").read_bytes())
        self.log = self.root / "usb.log"
        (self.state / "config.json").write_text(json.dumps({
            "mac": "02:00:00:00:00:01", "flash_size_mb": 4,
            "backup_dir": "../backup", "previous_package": "../artifacts/old",
        }))
        mock = self.root / "esptool"
        mock.write_text("""#!/usr/bin/env python3
import json, os, sys
from pathlib import Path
args = sys.argv[1:]
with open(os.environ["MOCK_LOG"], "a") as log:
    log.write(json.dumps(args) + "\\n")
board = Path(os.environ["MOCK_BOARD"])
if args == ["version"]:
    print("esptool v5.7.0")
elif "flash-id" in args:
    print("MAC: " + os.environ.get("MOCK_MAC", "02:00:00:00:00:01"))
    print("Detected flash size: 4MB")
elif "verify-flash" in args:
    sys.exit(0 if board.read_bytes() == Path(args[-1]).read_bytes() else 1)
elif "write-flash" in args:
    data = Path(args[-1]).read_bytes()
    if os.environ.get("MOCK_FAIL_WRITE"):
        board.write_bytes(data[:8])
        sys.exit(1)
    board.write_bytes(data)
else:
    sys.exit(1)
""")
        mock.chmod(0o700)
        self.env = dict(os.environ, PATH=str(self.root) + os.pathsep + os.environ["PATH"],
                        MOCK_LOG=str(self.log), MOCK_BOARD=str(self.board))

    @staticmethod
    def manifest(directory):
        (directory / "SHA256SUMS").write_text("".join(
            hashlib.sha256(path.read_bytes()).hexdigest() + "  " + path.name + "\n"
            for path in sorted(directory.iterdir()) if path.name != "SHA256SUMS"))

    def package(self, name, date, marker, dirty=False):
        directory = self.artifacts / name
        directory.mkdir(parents=True)
        version = "NAMF-test-home"
        data = b"\xe9\x02\x02\x40" + version.encode() + b"\0" + marker.encode()
        (directory / "firmware.bin").write_bytes(data)
        for filename in ("firmware.elf", "build.log", "test.log"):
            (directory / filename).write_text("fixture")
        (directory / "build-info.json").write_text(json.dumps({
            "environment": "nam_home", "built_utc": date, "commit": marker * 40,
            "branch": "local", "dirty": dirty, "firmware": version, "binary_bytes": len(data),
        }))
        self.manifest(directory)
        return directory

    def invoke(self, *args, answer="", success=True, script=None, **env):
        self.log.write_text("")
        result = subprocess.run([sys.executable, "-B", str(script or self.script),
                                 "--state-dir", str(self.state), *args], input=answer,
                                text=True, capture_output=True, env=dict(self.env, **env))
        self.assertEqual(result.returncode == 0, success, result.stdout + result.stderr)
        calls = [json.loads(line) for line in self.log.read_text().splitlines()]
        return result.stdout, calls

    def test_check_picks_newest_clean_package_without_usb(self):
        output, calls = self.invoke("--check")
        self.assertIn(str(self.new), output)
        self.assertEqual(calls, [])
        (self.new / "firmware.bin").write_bytes(b"corrupt")
        _, calls = self.invoke("--install", success=False)
        self.assertEqual(calls, [])

    def test_identity_and_cancellation(self):
        _, calls = self.invoke("--install", answer="INSTALL\n", success=False,
                               MOCK_MAC="00:00:00:00:00:00")
        self.assertFalse(any("write-flash" in call for call in calls))
        _, calls = self.invoke("--install", answer="\n")
        self.assertFalse(any("write-flash" in call for call in calls))
        self.assertFalse((self.state / "state.json").exists())

    def test_successive_upgrades_and_rollback_without_original_packages(self):
        original = (self.old / "firmware.bin").read_bytes()
        new_data = (self.new / "firmware.bin").read_bytes()
        self.invoke("--install", answer="INSTALL\n")
        self.assertEqual(self.board.read_bytes(), new_data)
        _, calls = self.invoke("--install")
        self.assertFalse(any("write-flash" in call for call in calls))
        self.invoke("--rollback", answer="ROLLBACK\n")
        self.assertEqual(self.board.read_bytes(), original)
        self.invoke("--install", answer="INSTALL\n")
        third = self.package("third", "2026-01-04", "d")
        third_data = (third / "firmware.bin").read_bytes()
        shutil.rmtree(self.old)
        shutil.rmtree(self.new)
        self.invoke("--install", answer="INSTALL\n")
        self.assertEqual(self.board.read_bytes(), third_data)
        shutil.rmtree(third)
        self.invoke("--rollback", answer="ROLLBACK\n")
        self.assertEqual(self.board.read_bytes(), new_data)

    def test_interrupted_install_can_roll_back(self):
        original = self.board.read_bytes()
        self.invoke("--install", answer="INSTALL\n", success=False, MOCK_FAIL_WRITE="1")
        self.assertNotEqual(self.board.read_bytes(), original)
        self.invoke("--rollback", answer="ROLLBACK\n")
        self.assertEqual(self.board.read_bytes(), original)

    def test_standalone_helper_selects_its_own_package(self):
        script = self.old / "flash.py"
        shutil.copyfile(self.script, script)
        self.manifest(self.old)
        output, calls = self.invoke("--check", script=script)
        self.assertIn(f"Selected package: {self.old}", output)
        self.assertEqual(calls, [])


if __name__ == "__main__":
    unittest.main()

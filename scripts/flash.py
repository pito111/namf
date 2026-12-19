#!/usr/bin/env python3
"""Verify, install and roll back local NAM home firmware over USB."""

import argparse
from dataclasses import dataclass
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile


HERE = Path(__file__).resolve().parent
IN_PACKAGE = (HERE / "build-info.json").is_file()
ROOT = HERE.parent if not IN_PACKAGE else HERE.parent.parent
DEFAULT_STATE = (Path.home() / ".local/state/namf"
                 if IN_PACKAGE and HERE.parent.name != "artifacts"
                 else ROOT / ".flash")
LAYOUT = {"header": "e9020240", "app_limit": 1044464,
          "fs_start": 0x200000, "fs_end": 0x3fa000}
PACKAGE_FILES = {"firmware.bin", "firmware.elf", "build-info.json", "build.log", "test.log"}


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def read_json(path):
    return json.loads(path.read_text())


def atomic_write(path, data):
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as stream:
        staged = Path(stream.name)
        try:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
            os.replace(staged, path)
        finally:
            staged.unlink(missing_ok=True)


def check_manifest(directory, required):
    entries = {}
    for line in (directory / "SHA256SUMS").read_text().splitlines():
        match = re.fullmatch(r"([0-9a-f]{64}) [ *]([^/\\]+)", line)
        require(match is not None, f"Invalid checksum entry in {directory}")
        digest, name = match.groups()
        require(name not in entries and name not in (".", ".."),
                f"Invalid checksum filename in {directory}")
        require(sha256((directory / name).read_bytes()) == digest,
                f"Checksum mismatch: {directory / name}")
        entries[name] = digest
    require(required <= entries.keys(), f"Incomplete manifest in {directory}")
    return entries


@dataclass(frozen=True)
class Image:
    path: Path
    digest: str
    label: str

    def checked_data(self):
        data = self.path.read_bytes()
        require(sha256(data) == self.digest, f"Firmware checksum mismatch: {self.path}")
        require(data[:4].hex() == LAYOUT["header"] and 0 < len(data) <= LAYOUT["app_limit"],
                f"Unexpected application image: {self.path}")
        return data

    def record(self):
        return {"sha256": self.digest, "label": self.label}


def package_image(directory):
    directory = directory.resolve()
    checksums = check_manifest(directory, PACKAGE_FILES)
    info = read_json(directory / "build-info.json")
    require(info["environment"] == "nam_home" and
            re.fullmatch(r"NAMF-[a-zA-Z0-9._-]+-home", info["firmware"]),
            f"Not a NAM home firmware package: {directory}")
    require(info.get("flash_layout", LAYOUT) == LAYOUT,
            f"Unsupported flash layout: {directory}")
    label = f"{info['firmware']} ({info['commit'][:7]}, {info['branch']})"
    if info["dirty"]:
        label += " [modified source]"
    image = Image(directory / "firmware.bin", checksums["firmware.bin"], label)
    data = image.checked_data()
    require(len(data) == info["binary_bytes"] and info["firmware"].encode() + b"\0" in data,
            f"Firmware metadata mismatch: {directory}")
    return image


def clean_packages():
    packages = []
    for metadata in (ROOT / "artifacts").glob("*/build-info.json"):
        info = read_json(metadata)
        if info.get("environment") == "nam_home" and info.get("dirty") is False:
            packages.append((info["built_utc"], metadata.parent))
    return [directory for _, directory in sorted(packages, reverse=True)]


def select_package(explicit):
    if explicit:
        return explicit
    if IN_PACKAGE:
        return HERE
    candidates = clean_packages()
    require(candidates, "No clean nam_home package found. Run ./scripts/package.sh first.")
    return candidates[0]


def config_path(state_dir, value):
    return (state_dir / Path(value).expanduser()).resolve()


def check_backup(config, state_dir):
    backup = config_path(state_dir, config["backup_dir"])
    check_manifest(backup, {"flash.bin"})
    image = backup / "flash.bin"
    require(image.stat().st_size == config["flash_size_mb"] * 1024 * 1024,
            "Recovery backup size does not match the configured flash capacity.")
    with image.open("rb") as stream:
        require(stream.read(4).hex() == LAYOUT["header"], "Unexpected recovery backup header.")
    print(f"Verified recovery backup: {backup}")


def cached_image(state_dir, record):
    digest = record["sha256"]
    require(re.fullmatch(r"[0-9a-f]{64}", digest), "Invalid cached image digest.")
    image = Image(state_dir / "images" / (digest + ".bin"), digest, record["label"])
    image.checked_data()
    return image


def cache_image(state_dir, image):
    data = image.checked_data()
    directory = state_dir / "images"
    directory.mkdir(exist_ok=True)
    path = directory / (image.digest + ".bin")
    atomic_write(path, data)
    return cached_image(state_dir, image.record())


def save_state(state_dir, state):
    atomic_write(state_dir / "state.json", (json.dumps(state, indent=2) + "\n").encode())


def identify(config):
    version = subprocess.check_output(["esptool", "version"], text=True)
    require(re.search(r"(?<![\d.])5\.7\.0(?![\d.])", version),
            f"Use the tested esptool 5.7.0 legacy stub; found {version.strip()}")
    command = ["esptool", "--chip", "esp8266", "--port", config["port"],
               "--baud", "460800", "--stub-version", "1"]
    info = subprocess.check_output(command + ["--after", "no-reset", "flash-id"], text=True)
    print(info, end="")
    mac = re.search(r"^MAC:\s*([0-9a-f:]+)", info, re.M | re.I)
    size = re.search(r"^Detected flash size:\s*(\d+)\s*MB", info, re.M)
    require(mac and mac[1].lower() == config["mac"], "Connected controller MAC differs from config.")
    require(size and int(size[1]) == config["flash_size_mb"], "Unexpected flash capacity.")
    return command


def known_images(state_dir, state, config, target, previous):
    if previous:
        yield package_image(previous)
    if "current" in state:
        yield cached_image(state_dir, state["current"])
    if config.get("previous_package"):
        directory = config_path(state_dir, config["previous_package"])
        if directory.is_dir():
            yield package_image(directory)
    yield target
    if "rollback" in state:
        yield cached_image(state_dir, state["rollback"])
    for directory in clean_packages():
        yield package_image(directory)


def find_current(command, images):
    tried = set()
    for image in images:
        if image.digest in tried:
            continue
        tried.add(image.digest)
        image.checked_data()
        print(f"Checking installed application against {image.label}", flush=True)
        result = subprocess.run(command + ["--after", "no-reset", "verify-flash",
                                           "0x0", str(image.path)])
        if result.returncode == 0:
            return image
    raise RuntimeError("Installed image could not be verified against known packages. "
                       "Provide its package with --previous, or use --rollback after a failed install.")


def confirm(command, action, image, mac):
    try:
        answer = input(f"Type {action} to write {image.label} on {mac}, or Enter to cancel: ")
    except EOFError:
        answer = ""
    if answer != action:
        subprocess.run(command + ["--after", "hard-reset", "flash-id"], check=True)
        print("Cancelled.")
        return False
    return True


def write_image(command, image):
    image.checked_data()
    subprocess.run(command + ["--after", "no-reset", "write-flash",
                              "--flash-mode", "keep", "--flash-freq", "keep",
                              "--flash-size", "keep", "0x0", str(image.path)], check=True)
    subprocess.run(command + ["--after", "hard-reset", "verify-flash",
                              "0x0", str(image.path)], check=True)
    print(f"Verified {image.label}. Check /status and sensor readings.")


def run(args, state_dir):
    config = read_json(state_dir / "config.json")
    config["mac"] = config["mac"].lower()
    require(re.fullmatch(r"(?:[0-9a-f]{2}:){5}[0-9a-f]{2}", config["mac"]), "Invalid configured MAC.")
    require(config["flash_size_mb"] in (4, 8, 16), "Unsupported configured flash capacity.")
    config["port"] = os.environ.get("NAMF_PORT", config.get("port", "/dev/ttyUSB0"))
    state_path = state_dir / "state.json"
    state = read_json(state_path) if state_path.exists() else {"mac": config["mac"]}
    require(state["mac"] == config["mac"], "Saved flash state belongs to another controller.")

    if args.rollback:
        require("rollback" in state, "No managed rollback recorded. Install a package first.")
        target = cached_image(state_dir, state["rollback"])
        print(f"Rollback image: {target.label} ({target.digest})", flush=True)
        command = identify(config)
        if confirm(command, "ROLLBACK", target, config["mac"]):
            write_image(command, target)
            state["current"] = target.record()
            save_state(state_dir, state)
        return

    package = select_package(args.package)
    target = package_image(package)
    print(f"Selected package: {package}\n{target.label}\nSHA-256: {target.digest}")
    check_backup(config, state_dir)
    if not args.install:
        for key in ("current", "rollback"):
            if key in state:
                cached = cached_image(state_dir, state[key])
                print(f"Saved {key}: {cached.label}")
        if args.previous:
            print(f"Previous package: {package_image(args.previous).label}")
        elif "current" not in state and config.get("previous_package"):
            directory = config_path(state_dir, config["previous_package"])
            if directory.is_dir():
                print(f"Previous package: {package_image(directory).label}")
        print("File checks passed. No serial port was opened.")
        return

    command = identify(config)
    current = find_current(command, known_images(state_dir, state, config, target, args.previous))
    if current.digest == target.digest:
        state["current"] = cache_image(state_dir, current).record()
        save_state(state_dir, state)
        subprocess.run(command + ["--after", "hard-reset", "flash-id"], check=True)
        print("The selected binary is already installed.")
        return
    if confirm(command, "INSTALL", target, config["mac"]):
        # Persist the verified previous application before any flash write.
        current = cache_image(state_dir, current)
        target = cache_image(state_dir, target)
        state.update(current=current.record(), rollback=current.record())
        save_state(state_dir, state)
        write_image(command, target)
        state["current"] = target.record()
        save_state(state_dir, state)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true", help="check files only (default)")
    mode.add_argument("--install", action="store_true", help="flash a verified package")
    mode.add_argument("--rollback", action="store_true", help="restore the saved previous application")
    parser.add_argument("--package", type=Path, help="override automatic package selection")
    parser.add_argument("--previous", type=Path, help="known installed package, if needed")
    parser.add_argument("--state-dir", type=Path,
                        default=Path(os.environ.get("NAMF_FLASH_DIR", DEFAULT_STATE)),
                        help="directory with controller config and rollback state")
    args = parser.parse_args()
    if args.rollback and (args.package or args.previous):
        parser.error("--rollback uses the saved image and takes no package arguments")
    os.umask(0o077)
    os.environ["NO_COLOR"] = "1"
    state_dir = args.state_dir.expanduser().resolve()
    require((state_dir / "config.json").is_file(),
            f"Create {state_dir / 'config.json'} as described in docs/USB-host.md.")
    with (state_dir / "lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        run(args, state_dir)


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, subprocess.CalledProcessError, ValueError, KeyError) as error:
        sys.exit(f"STOP. {error}")

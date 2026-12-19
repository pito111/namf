"""Local, cache-only ESP8266 build, native tests and release checks."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
from datetime import datetime, timezone

ROOT = Path(__file__).resolve().parents[1]
CACHE = ROOT / ".pio"
CORE = Path(os.environ.get("PLATFORMIO_CORE_DIR", CACHE / "core"
            if (CACHE / "core").is_dir() else Path.home() / ".platformio")).resolve()
DEPS = json.loads((ROOT / "scripts/dependencies.json").read_text())
OUTPUT = ROOT / "builds/ESP8266"


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT, text=True).strip()


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def snapshot():
    # A dirty checkout is fine. Compare actual content, including untracked work.
    names = git("ls-files", "-co", "--exclude-standard", "-z").split("\0")
    h = hashlib.sha256()
    for name in sorted(set(names) - {""}):
        path = ROOT / name
        h.update(os.fsencode(name) + b"\0")
        h.update((digest(path) if path.is_file() else "missing").encode())
    return {"commit": git("rev-parse", "HEAD"), "branch": git("branch", "--show-current"),
            "dirty": bool(git("status", "--porcelain")), "source_sha256": h.hexdigest()}


def check_cache(env):
    platform = "native" if env == "native" else "espressif8266"
    tools = DEPS["tools"] if env == "nam_home" else {"tool-scons": DEPS["tools"]["tool-scons"]}
    for base, versions in [(CORE / "platforms", {platform: DEPS["platforms"][platform]}),
                           (CORE / "packages", tools), (CACHE / "libdeps" / env, DEPS[env])]:
        for name, version in versions.items():
            path = base / name
            if (path / ".git").is_dir():
                actual = git("-C", str(path), "rev-parse", "HEAD")
            elif (path / ".piopm").is_file():
                actual = json.loads((path / ".piopm").read_text())["version"]
            else:
                actual = "missing"
            if actual != version:
                raise RuntimeError(f"{path} expected {version}, found {actual}. See Readme.md for cache setup.")


def run_pio(project, env, log):
    check_cache(env)
    shutil.copytree(CACHE / "libdeps" / env, project / ".pio/libdeps" / env)
    args = ["test"] if env == "native" else ["run"]
    with log.open("w") as stream:
        result = subprocess.run(["pio", *args, "-e", env], cwd=project, stdout=stream,
                                stderr=subprocess.STDOUT)
    text = log.read_text(errors="replace")
    if result.returncode:
        print(text[-4000:], file=sys.stderr)
        raise RuntimeError(f"{env} failed. See {log}")
    print("\n".join(text.splitlines()[-6:]))
    return text


def check_image(project, log):
    image = project / ".pio/build/nam_home/firmware.bin"
    data = image.read_bytes()
    nm = CORE / "packages/toolchain-xtensa/bin/xtensa-lx106-elf-nm"
    symbols = subprocess.check_output([nm, "-C", image.with_suffix(".elf")], text=True)
    if data[:4].hex() != "e9020240" or not all(
            re.search(rf"^{address} \w {name}$", symbols, re.M)
            for address, name in (("40400000", "_FS_start"), ("405fa000", "_FS_end"))):
        raise RuntimeError("Unexpected home firmware header or filesystem layout")
    for endpoint in (b"/data.json", b"/values", b"/metrics", b"/config", b"/status", b"local_ntp", b"mqtt_host", b"mqtt_enabled", b"mqtt_forget", b"mqtt_fast_pm", b"nam/%lu/state", b"nam/%lu/pm",
                     b"homeassistant/device/nam_%lu/config", b"nam/%lu/availability"):
        if endpoint not in data:
            raise RuntimeError(f"Missing endpoint or setting {endpoint!r}")
    for handler in ("HECA::getResults(", "BME280::results(", "SDS011::results(", "webserver_data_json(", "LocalMqtt::sendMeasurement(", "LocalMqtt::sendFastPm("):
        if handler not in symbols:
            raise RuntimeError(f"Missing handler {handler}")
    for host in (b"api.sensor.community", b"fw.nettigo.pl", b"et-dev.nettigo.pl", b"et.nettigo.pl",
                 b"api-rrd.madavi.de", b"pool.ntp.org", b"api.aqi.eco", b"www.h2801469.stratoserver.net",
                 b"ingress.opensensemap.org"):
        if host in data:
            raise RuntimeError(f"Unexpected external service {host!r}")
    for function in ("sendData(", "sendLuftdaten(", "Reporting::reportBoot(", "Reporting::homePhone(",
                     "updateFW(", "tryUpdate(", "HTTPClient::POST("):
        if function in symbols:
            raise RuntimeError(f"Unexpected outbound function {function}")
    version = re.search(rb"NAMF-[a-zA-Z0-9._-]+-home\x00", data)
    if not version:
        raise RuntimeError("Missing home firmware identity")
    sizes = {}
    for key, limit in [("RAM", 81920), ("Flash", 1044464)]:
        line = re.search(rf"^{key}:.*?used (\d+) bytes from (\d+) bytes", log, re.M)
        if not line or int(line[2]) != limit or not 0 < int(line[1]) <= limit:
            raise RuntimeError(f"Unexpected {key} usage or board limit")
        sizes[key] = int(line[1])
    print(f"Verified home image, local endpoints, sensor handlers and sizes {sizes}")
    return {"firmware": version[0][:-1].decode(), "bytes": sizes, "binary_bytes": len(data),
            "flash_layout": {"header": data[:4].hex(), "app_limit": 1044464,
                             "fs_start": 0x200000, "fs_end": 0x3fa000}}


def package(project, info):
    now = datetime.now(timezone.utc)
    info.update(built_utc=now.isoformat(), environment="nam_home", dependencies=DEPS)
    dest = ROOT / "artifacts" / f"{info['firmware']}-{now:%Y%m%dT%H%M%SZ}-{info['source_sha256'][:10]}"
    dest.parent.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
        stage = Path(tmp)
        for name in ("firmware.bin", "firmware.elf"):
            shutil.copyfile(project / ".pio/build/nam_home" / name, stage / name)
        for name in ("build.log", "test.log"):
            shutil.copyfile(OUTPUT / name, stage / name)
        shutil.copy2(ROOT / "scripts/flash.py", stage / "flash.py")
        (stage / "build-info.json").write_text(json.dumps(info, indent=2) + "\n")
        manifest = "".join(f"{digest(path)}  {path.name}\n" for path in sorted(stage.iterdir()))
        (stage / "SHA256SUMS").write_text(manifest)
        stage.rename(dest)
    print(f"Local package {dest}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=["build", "test", "verify", "package"])
    action = parser.parse_args().action
    os.chdir(ROOT)
    # Disable PlatformIO telemetry, update checks and remote dependency downloads.
    os.environ.update(PLATFORMIO_CORE_DIR=str(CORE), PLATFORMIO_SETTING_ENABLE_TELEMETRY="no",
                      PLATFORMIO_SETTING_CHECK_PLATFORMIO_INTERVAL="99999", GIT_ALLOW_PROTOCOL="file")
    # Do not let PlatformIO directory overrides redirect the isolated project.
    for key in ("WORKSPACE_DIR", "BUILD_DIR", "LIBDEPS_DIR", "LIB_DIR", "SRC_DIR",
                "TEST_DIR", "PACKAGES_DIR", "PLATFORMS_DIR", "EXTRA_CONFIGS"):
        os.environ.pop("PLATFORMIO_" + key, None)
    for key in ("http_proxy", "https_proxy", "all_proxy", "no_proxy"):
        os.environ[key] = os.environ[key.upper()] = "" if key == "no_proxy" else "http://127.0.0.1:1"
    version = subprocess.check_output(["pio", "--version"], text=True).strip().split()[-1]
    if version != DEPS["pio"]:
        raise RuntimeError(f"Expected PlatformIO {DEPS['pio']}, found {version}")
    before = snapshot()
    OUTPUT.mkdir(parents=True, exist_ok=True)
    # Exclude upload_config.ini, stale objects and other worktrees from every run.
    with tempfile.TemporaryDirectory() as tmp:
        project = Path(tmp)
        for name in ("src", "test", "lib"):
            shutil.copytree(ROOT / name, project / name)
        for name in ("platformio.ini", "platformio_script.py"):
            shutil.copyfile(ROOT / name, project / name)
        if action != "build":
            run_pio(project, "native", OUTPUT / "test.log")
            host_tests = subprocess.run([sys.executable, "-B", str(ROOT / "scripts/test_flash.py")],
                                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            with (OUTPUT / "test.log").open("a") as stream:
                stream.write("\nUSB flashing helper tests\n" + host_tests.stdout)
            print(host_tests.stdout, end="")
            host_tests.check_returncode()
        if action != "test":
            log = run_pio(project, "nam_home", OUTPUT / "build.log")
            info = check_image(project, log)
        if snapshot() != before:
            raise RuntimeError("Worktree changed during verification. Check git status.")
        if action != "test":
            for ext in ("bin", "elf"):
                shutil.copyfile(project / f".pio/build/nam_home/firmware.{ext}", OUTPUT / f"latest_home.{ext}")
        if action == "package":
            package(project, {**before, **info})


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))

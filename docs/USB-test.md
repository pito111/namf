# NAM KIT 0.3.3 · USB backup, flashing and rollback

Use a verified ESP8266 home firmware package on the same board you backed up. Choose one procedure.

- **[Linux host with standalone esptool 5.7.0](USB-host.md)** works with a copied firmware package. This is the procedure tested on the 16 MiB KIT 0.3.3.
- **Local PlatformIO worktree with esptool.py 3.0** uses the commands below in Bash or Zsh. The cached tool has different command names. Its full 16 MiB backup has only been simulated.

All write commands are separate from the backup. Stop at any error. Never use erase_flash, uploadfs or a full-chip erase for this test.

## 1. Prepare

- Record the device's hostname, IP, NAMF version, configured sensor timings, HECA thresholds and enabled services. Save a private copy of /data.json and a screenshot of /status. The NAMF-47 /config.json export masks Wi-Fi passwords and may include other secrets. It cannot replace a flash backup.
- Schedule downtime. Pause any automations that react to stale or unavailable readings. If strict local operation matters, block internet access for the sensor at the router throughout the test, including rollback.
- Disconnect normal power before connecting the controller's USB data port with a data cable. Use a single suitable power source. Avoid powering the assembled heater and fan from a marginal USB port. If you have to remove the controller, check its orientation with power off, and reinstall it before assessing sensor readings.
- Close serial monitors. Avoid repeated reset taps on NAMF-47, which has a factory reset sequence. The commands below use the controller's automatic bootloader entry.

Use one terminal session. The first command assumes the worktree layout shown below.
Skip it if you are already in the root of the intended home firmware worktree. See the
[cache setup instructions](../Readme.md#cache-setup) if you need to prepare the local tools.

```sh
cd namf/local
export PLATFORMIO_CORE_DIR="$PWD/.pio/core"
export PLATFORMIO_SETTING_ENABLE_TELEMETRY=no
export PLATFORMIO_SETTING_CHECK_PLATFORMIO_INTERVAL=99999
PIO_PY="$(head -n 1 "$(command -v pio)" | cut -c3-)"
TOOL="$PLATFORMIO_CORE_DIR/packages/tool-esptoolpy/esptool.py"
"$PIO_PY" "$TOOL" version
pio device list
```

The Python path above assumes a pipx launcher. If your launcher differs, set PIO_PY to the Python interpreter in your PlatformIO environment with pyserial installed. Confirm esptool 3.0. Identify the port by unplugging and reconnecting the USB cable. Replace the example port with your actual device, preferably its stable /dev/serial/by-id path.

```sh
PORT=/dev/ttyUSB0
nam_tool() {
    "$PIO_PY" "$TOOL" --chip esp8266 --port "$PORT" --baud 460800 "$@"
}
nam_identify() {
    local info
    info="$(nam_tool --after no_reset flash_id)" || return 1
    printf '%s\n' "$info"
    NAM_MAC="$(printf '%s\n' "$info" | awk '/^MAC: / {print $2}')"
    case "$(printf '%s\n' "$info" | awk '/^Detected flash size: / {print $4}')" in
      4MB)  NAM_BYTES=4194304 ;;
      8MB)  NAM_BYTES=8388608 ;;
      16MB) NAM_BYTES=16777216 ;;
      *) echo "STOP. Unsupported flash size." >&2; return 1 ;;
    esac
    test "${#NAM_MAC}" -eq 17
}
nam_check_backup() {
    test -n "$BACKUP" && test -f "$BACKUP/flash.bin" &&
    (cd "$BACKUP" && sha256sum -c SHA256SUMS) &&
    nam_identify &&
    test "$(cat "$BACKUP/board.txt")" = "$NAM_MAC $NAM_BYTES" &&
    test "$(wc -c < "$BACKUP/flash.bin")" -eq "$NAM_BYTES"
}
nam_identify
```

Record the MAC and detected flash size. If there are serial errors, close any competing software and retry at 115200 baud. If the board cannot enter the bootloader automatically, stop and check its reset wiring. The no_reset option leaves the controller in download mode between steps.

## 2. Make a private rollback backup

The helper selects the full physical size reported by esptool, independent of the 4 MB firmware layout. For example, 16 MB is 16777216 bytes. Stop if the size is unknown, below 4 MB or inconsistent with the hardware. This step may take several minutes.

```sh
umask 077
BACKUP="$(mktemp -d "$HOME/namf47-backup.XXXXXXXX")" &&
printf 'Save this directory for rollback: %s\n' "$BACKUP" &&
nam_identify &&
printf '%s %s\n' "$NAM_MAC" "$NAM_BYTES" > "$BACKUP/board.txt" &&
nam_tool --after no_reset read_flash 0 "$NAM_BYTES" "$BACKUP/flash.bin" &&
test "$(wc -c < "$BACKUP/flash.bin")" -eq "$NAM_BYTES" &&
nam_tool --after no_reset verify_flash 0 "$BACKUP/flash.bin" &&
(cd "$BACKUP" && sha256sum flash.bin board.txt > SHA256SUMS && sha256sum -c SHA256SUMS)
```

Require both a successful device comparison and a local checksum file. Keep the backup private and outside Git. It includes credentials. You can stop here by power cycling the controller once. No firmware has been written.

## 3. Check the image

Use the same terminal. This step selects the newest clean local package for the checked-out commit. If none exists, stop and run ./scripts/package.sh from the clean worktree before retrying.

```sh
PKG="$(python3 - <<'PYTHON'
import json, subprocess
from pathlib import Path
head = subprocess.check_output(["git", "rev-parse", "HEAD"], text=True).strip()
matches = []
for path in Path("artifacts").glob("*/build-info.json"):
    info = json.loads(path.read_text())
    if (info["commit"] == head and info["dirty"] is False and
            info["environment"] == "nam_home" and
            info["firmware"].startswith("NAMF-") and info["firmware"].endswith("-home")):
        matches.append((info["built_utc"], path.parent.resolve()))
if not matches:
    raise SystemExit("STOP. No matching clean package.")
print(max(matches)[1])
PYTHON
)" &&
(cd "$PKG" && sha256sum -c SHA256SUMS) &&
cat "$PKG/build-info.json" &&
od -An -tx1 -N4 "$PKG/firmware.bin" &&
od -An -tx1 -N4 "$BACKUP/flash.bin"
```

Confirm nam_home, the intended firmware version, the expected commit, and a clean source tree in the package metadata. The new image starts with e9 02 02 40. Its DIO, 40 MHz and 4 MB settings are intentional even on larger chips. The SPIFFS partition begins at offset 0x200000. If the old image header differs or you suspect a different filesystem layout, stop for review. A matching header alone cannot prove the filesystem layout.

## 4. Optional write

**This is the first step that writes firmware.** Run it only after verifying the backup and package. The backup check also requires the same device MAC and flash capacity. Keep power stable. This writes the packaged image at offset zero and leaves the remaining flash sectors alone.

```sh
nam_check_backup &&
test -n "$PKG" && test -f "$PKG/firmware.bin" &&
test "$(od -An -tx1 -N4 "$PKG/firmware.bin" | tr -d '[:space:]')" = e9020240 &&
test "$(od -An -tx1 -N4 "$BACKUP/flash.bin" | tr -d '[:space:]')" = e9020240 &&
(cd "$PKG" && sha256sum -c SHA256SUMS) &&
nam_tool --after no_reset write_flash --flash_mode keep --flash_freq keep --flash_size keep 0x0 "$PKG/firmware.bin" &&
nam_tool --after hard_reset verify_flash 0x0 "$PKG/firmware.bin"
```

Wait for verification to succeed. If USB power is unsuitable for normal use, disconnect it and return the assembled sensor to its regular supply before evaluating readings.

## 5. Acceptance checklist

1. Confirm the packaged firmware version and Local only on /status. Check the configured Wi-Fi and measurement interval. Network time sync is disabled until you set a private NTP server.
2. Check SDS011, HECA and BME280 registration. Compare the heater thresholds and SDS timing with your notes before changing settings.
3. Allow at least three complete cycles. Check /status for an increasing measurements counter and /data.json for fresh readings and sensible values. Confirm /metrics includes the final sensor value (normally Wi-Fi signal) and the existing Home Assistant integration still works.
4. If MQTT is enabled, verify that the broker configuration and discovery preference survived the upgrade, and check for fresh measurements in Home Assistant. Pause and resume MQTT publishing to check that saved settings are preserved.
5. Check network logs for public DNS, time-server, update, reporting and API traffic. Monitor heap, resets and checksum errors during normal operation. Avoid deliberately forcing heater operation.
6. After a successful first run, verify settings persist across one normal power cycle. Saving the home configuration writes the disabled external flags to storage.

## 6. Roll back only if needed

**Restoring the backup overwrites all flash, including settings changed after the backup.** Reconnect the original board. Recreate the terminal setup and set BACKUP to the original backup directory if needed. Confirm the MAC, physical flash size, file size and checksum before continuing. Use the same device only.

```sh
nam_check_backup &&
nam_tool --after no_reset write_flash --flash_mode keep --flash_freq keep --flash_size keep 0x0 "$BACKUP/flash.bin" &&
nam_tool --after hard_reset verify_flash 0x0 "$BACKUP/flash.bin"
```

Confirm the backed-up firmware version and settings have returned. If restoring the original NAMF-47 dump, its old API and update settings may be active again.

See [Espressif flash operations](https://docs.espressif.com/projects/esptool/en/latest/esp8266/esptool/basic-commands.html) and [ESP8266 filesystem layouts](https://arduino-esp8266.readthedocs.io/en/3.1.2/filesystem.html). The modern esptool docs use hyphenated commands. This guide uses the underscore spelling supported by the cached v3.0.

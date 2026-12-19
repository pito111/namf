# NAM KIT 0.3.3 · Linux host with esptool 5.7.0

This procedure covers the ESP8266EX with a 16 MiB chip and the 4 MiB NAMF-47
firmware layout. Bash or Zsh, GNU coreutils and standalone `esptool` are enough.
You can copy a complete package from the build machine to the host. The host
doesn't need PlatformIO, the source tree or the build machine's Python paths.

Read the [preparation checklist](USB-test.md#1-prepare) before connecting USB.
Use stable power. Keep other serial clients closed. Use one terminal and stop
at any error. The sensor stops measuring while in the bootloader.

## Flashing helper

The local firmware worktree provides `scripts/flash.sh`, which uses Python 3
and standalone esptool 5.7.0. It selects the newest clean `nam_home` package
in the worktree's `artifacts/` directory and prints its commit, version and
SHA-256 before opening USB. Build a new package whenever you want to install
a new source revision. An explicit `--package /path/to/package` selects a
specific build, including a package from modified source.

### One-time controller setup

In the worktree, create the private, Git-ignored directory `.flash/` and
`.flash/config.json`. Use the MAC from the original backup log, the physical
flash capacity, and the directory of the existing verified full backup. The
optional `previous_package` points to the firmware currently installed before
the first managed upgrade. Relative paths are resolved from the directory
containing the configuration file.

```json
{
  "mac": "00:00:00:00:00:00",
  "port": "/dev/ttyUSB0",
  "flash_size_mb": 16,
  "backup_dir": "/path/to/verified/full-backup",
  "previous_package": "/path/to/current/firmware-package"
}
```

Replace the example MAC and paths. Keep the backup private. If the device
has since been flashed manually, supply the known installed package with
`--previous /path/to/package` when needed. The helper verifies the installed
application against the saved image, the supplied package or known local
packages before any new application write.

### Routine upgrade and rollback

From the local worktree, package on the build machine, then run the checks
and installation on the USB-connected host.

```sh
./scripts/package.sh
./scripts/flash.sh --check
./scripts/flash.sh --install
```

The `--check` mode verifies the package manifest, firmware metadata, flash
parameters, original recovery backup and any saved application images
without opening USB. The install mode also verifies the physical controller
and its current application. Type `INSTALL` to confirm. Before writing,
the helper saves the verified previous application under `.flash/images/`
and records it in `.flash/state.json`. The installation is verified on the
controller and followed by a hard reset. If the selected binary is already
installed, the helper skips the write.

```sh
./scripts/flash.sh --rollback
```

Type `ROLLBACK` to restore the saved previous application. This also works
if installation failed partway through. The saved previous image is retained
even if its original package is moved. After rollback, the recorded current
image is updated. Keep the `.flash/` state directory across upgrades.
Application installation and rollback preserve the configuration filesystem.
Follow the [full-backup recovery procedure](#roll-back-only-if-needed) if
application rollback is insufficient.

When the package is copied to a standalone USB host without the source tree,
run its bundled helper with Python 3, using the same persistent state directory
for every upgrade.

```sh
python3 flash.py --state-dir /path/to/flash-state --check
python3 flash.py --state-dir /path/to/flash-state --install
python3 flash.py --state-dir /path/to/flash-state --rollback
```

Create the same `config.json` in that state directory first. Set
`NAMF_PORT` to override the configured serial port for one invocation.

## Manual USB procedure

## Identify the board

Replace the example port with your controller's port. Record the MAC independently
and confirm the device reports 16 MB. Check the same MAC on each connection.

```sh
PORT=/dev/ttyUSB0
esptool version
esptool --chip esp8266 --port "$PORT" flash-id
```

With esptool 5.7.0 on the tested board, the default stub stopped reading at
`0x400000`. At 115200 baud a 4 KiB read at `0x3ff000` succeeded and one at
`0x400000` failed. The legacy stub read both `0x400000` and `0xfff000` and
completed a full verified backup at 460800 baud. This observation applies to
this board and tool version. The hidden [stub selection option](https://github.com/espressif/esptool/blob/v5.7.0/esptool/__init__.py#L441-L449)
is deprecated and may disappear. If unavailable, stop and validate another
tool version with a full backup before writing.

## Back up NAMF-47

Use a private directory outside Git and any synced folder. The dump can
contain passwords. Choose an unsynced location
for the directory below. The full read took about seven minutes on the test board.

```sh
nam_usb() {
    esptool --chip esp8266 --port "$PORT" --baud 460800 --stub-version 1 "$@"
}
umask 077
BACKUP="$(mktemp -d "$HOME/namf47-backup.XXXXXXXX")" &&
printf 'Keep this backup directory for rollback: %s\n' "$BACKUP" &&
nam_usb --after no-reset flash-id > "$BACKUP/board.txt" &&
cat "$BACKUP/board.txt"
```

Check the MAC and capacity in the output before continuing. These functions
also check them before either write. Keep the same esptool version for recovery.

```sh
nam_board_id() {
    awk '/^MAC:/ {mac=$2} /^Detected flash size:/ {size=$4 $5}
         END {if (length(mac)!=17 || size!="16MB") exit 1; print mac}'
}
nam_same_board() {
    local expected current info
    expected="$(nam_board_id < "$BACKUP/board.txt")" &&
    info="$(nam_usb --after no-reset flash-id)" &&
    current="$(printf '%s\n' "$info" | nam_board_id)" &&
    test "$expected" = "$current"
}
nam_check_backup() {
    test -n "$BACKUP" && test -f "$BACKUP/flash.bin" &&
    test "$(stat -c %s "$BACKUP/flash.bin")" = 16777216 &&
    (cd "$BACKUP" && sha256sum -c SHA256SUMS) &&
    nam_same_board
}
test -n "$BACKUP" && test ! -e "$BACKUP/flash.bin" &&
nam_same_board &&
nam_usb --after no-reset read-flash 0 ALL "$BACKUP/flash.bin" &&
test "$(stat -c %s "$BACKUP/flash.bin")" = 16777216 &&
nam_usb verify-flash 0 "$BACKUP/flash.bin" &&
(cd "$BACKUP" && sha256sum flash.bin board.txt > SHA256SUMS && sha256sum -c SHA256SUMS)
```

The device restarts after verification. Require the device digest match and both
local checksums. A partial read is unusable for this procedure. Keep the backup
even after a successful upgrade. For a previously verified backup with only
`flash.bin` in the manifest, check its hash, confirm the original MAC against
your recorded backup log and save `nam_usb flash-id` output as `board.txt`
in that directory before using the helpers. Never infer the original MAC from
an unknown connected device.

## Check the package

Change into the copied package directory containing `firmware.bin` and
`SHA256SUMS`. Review the build metadata against your intended build and compare
the binary hash with the one from the build machine.

```sh
PKG="$PWD"
(cd "$PKG" && sha256sum -c SHA256SUMS) &&
cat "$PKG/build-info.json" &&
sha256sum "$PKG/firmware.bin" &&
od -An -tx1 -N4 "$PKG/firmware.bin" &&
od -An -tx1 -N4 "$BACKUP/flash.bin"
```

The tested `nam_home` baseline at commit `a25599b` had 580656 bytes and SHA-256
`4354d437521a3808c6de8fbe08187c10629d04b239f52b3b8ecde607a03bc359`.
Later builds can have different hashes. Both headers must be `e9 02 02 40`
for this procedure. Check the build uses `eagle.flash.4m2m.ld` with SPIFFS at
`0x200000`. Matching headers alone cannot establish the partition layout.

## Optional firmware write

**This is the first step that modifies the device flash.** Keep the image's
DIO, 40 MHz and 4 MiB parameters even though the physical chip is 16 MiB.
Avoid `erase-flash`, `--erase-all`, `--flash-size detect` and filesystem uploads.
The application limit for this build is 1044464 bytes.

```sh
nam_header() {
    test "$(od -An -tx1 -N4 "$1" | tr -d '[:space:]')" = e9020240
}
test -n "$PKG" && test -f "$PKG/firmware.bin" &&
(cd "$PKG" && sha256sum -c SHA256SUMS) &&
test "$(stat -c %s "$PKG/firmware.bin")" -le 1044464 &&
nam_header "$PKG/firmware.bin" && nam_header "$BACKUP/flash.bin" &&
nam_check_backup &&
nam_usb --after no-reset write-flash --flash-mode keep --flash-freq keep --flash-size keep 0x0 "$PKG/firmware.bin" &&
nam_usb verify-flash 0x0 "$PKG/firmware.bin"
```

Require a verified digest and a hard reset. Follow the [first-boot checks](USB-test.md#5-acceptance-checklist)
before saving any settings. Longer monitoring is optional. During a failure
with `--after no-reset`, the device can remain in the bootloader.

## Roll back only if needed

**Restoring the original full dump overwrites the firmware and all settings.**
Use the same board, port and original backup directory. In a new shell, set
`PORT` and `BACKUP`, and redefine the four backup functions above without
running a new backup. Check the saved MAC independently before continuing.

```sh
nam_check_backup &&
nam_usb --after no-reset write-flash --flash-mode keep --flash-freq keep --flash-size keep 0x0 "$BACKUP/flash.bin" &&
nam_usb verify-flash 0x0 "$BACKUP/flash.bin"
```

Check the rebooted device for NAMF-47 and the old settings. Old uploads and
updates may resume. A full restore has not been tested on this board.

See Espressif's [flash operations](https://docs.espressif.com/projects/esptool/en/latest/esp8266/esptool/basic-commands.html)
and [flash parameters](https://docs.espressif.com/projects/esptool/en/latest/esp8266/esptool/flash-modes.html).

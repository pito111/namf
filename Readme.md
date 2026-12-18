![GitHub release (latest by date)](https://img.shields.io/github/v/release/nettigo/namf) ![GitHub](https://img.shields.io/github/license/nettigo/namf) ![Hardware](https://img.shields.io/badge/hardware%20license-TAPR-orange) ![GitHub issues](https://img.shields.io/github/issues/nettigo/namf)

# Nettigo Air Monitor Firmware

NAMF is a firmware for [Nettigo Air Monitor Sensor](https://nettigo.eu/products/tagged/NAM) - a modular platform for measuring air quality. Hardware is OSHWA Certified with [UID PL000001](https://certification.oshwa.org/pl000001.html).

NAM Sensor features WiFi connectivity provided by ESP8266 (and ESP32 in future). It's build around Nova Fitness SDS011 PM sensor. Device has a build-in PTC heater with control circuitry for air conditioning in a high humidity environment (to avoid counting water vapor as dust).

### Changelog

The code base has roots in [Luftdaten.info firmware](https://github.com/opendata-stuttgart/sensors-software/). We aim to rewrite the code to make it modular, easier to modify and extend in future. 

Detailed changelog is in [Versions](Versions.md).

To build this project You need Platformio installed with python 3.

### Local-only ESP8266 profile

Run the scripts from this worktree with Python 3, Git, a C++ compiler and PlatformIO Core 6.2.0.

| Command | Result |
| --- | --- |
| `./scripts/test.sh` | Native tests including NAMF-47 configuration compatibility |
| `./scripts/build.sh` | Clean English home build and static firmware checks |
| `./scripts/verify.sh` | Tests, clean build, firmware checks and source integrity check |
| `./scripts/package.sh` | Full verification and a new local package under `artifacts/` |

The scripts run PlatformIO in a fresh temporary copy, exclude `upload_config.ini`,
disable telemetry and automatic update checks, and restrict dependency retrieval
to local files. They never upload firmware. Build and test logs go to
`builds/ESP8266/`. Packaging includes the BIN, ELF, logs, build metadata and
`SHA256SUMS`. Run `sha256sum -c SHA256SUMS` inside the package to check it.
Both output directories are ignored by Git. Packages from modified worktrees
record the base commit, dirty state and a hash of the source tree.

For the NAM KIT 0.3.3, follow the [USB backup, flashing and rollback guide](docs/USB-test.md)
before installing the home firmware.

#### Cache setup

The scripts check the installed versions and Git revisions against
`scripts/dependencies.json` before building. They use `PLATFORMIO_CORE_DIR`,
then `.pio/core` if present, otherwise `~/.platformio`. The library caches
live under `.pio/libdeps/nam_home` and `.pio/libdeps/native`.
For a new worktree on the same machine, copy the provisioned cache with
`cp -a /path/to/previous/worktree/.pio/libdeps .pio/` after creating `.pio/`,
and point `PLATFORMIO_CORE_DIR` at the previous worktree's `.pio/core` if needed.
Keep hidden files including dependency Git metadata. An empty cache needs
separate provisioning. Standard PlatformIO commands may download dependencies.

#### Verification scope

The dummy fixture in `test/test_config/namf47.json` exercises the shared ArduinoJson
reader with mixed types, saved sensor settings and previously enabled uploads.
The checks also inspect the linked symbols and known hostnames, require sensor
handlers and HTTP routes, and check the RAM and application flash limits.
They cannot establish real network traffic, available runtime heap, heater
behavior, flash persistence or sensor timing. Validate those separately on
hardware before deployment.

The build produces `builds/ESP8266/latest_home.bin` and `latest_home.elf`. It uses
the checked-in English translations and leaves the other language files alone.
The standard default environments are unchanged.

The device identifies itself as `NAMF-48rc4-home`. It keeps local HTTP, mDNS,
serial output and sensor control. It disables all HTTP uploads, including
InfluxDB and the custom API, along with Nettigo diagnostics and automatic
firmware updates. Imported settings cannot turn these back on. Saving the
configuration writes the disabled flags to flash. A fresh setup defaults to
60 seconds between measurements. Existing intervals and sensor settings
are read from the saved configuration.

Under **Configuration → API**, enter a private IPv4 address for a local NTP
server, or leave it blank to disable time sync. The optional ping watchdog
also requires a private IPv4 address. Use a host in `10.0.0.0/8`,
`172.16.0.0/12` or `192.168.0.0/16`. There is no public time server fallback.

The downloadable `/config.json` omits passwords, API tokens, application keys
and custom/InfluxDB endpoints. Keep credentials separately for recovery.
The configuration stored on the device still contains the credentials.
When importing a NAMF-47 web export, the firmware ignores the old `****`
placeholders for Wi-Fi and AP passwords. These exports cannot restore
missing passwords to an erased device.
This profile does not include MQTT yet.

### Firmware web interface

* / - main menu
* Data related:
  * /values - current measured values (page always available)
  * /status - sensor status and debug info
  * /data.json - measured values in JSON format (this is snapshot of last data set sent to APIs not current values as shown on /values page)
  * /metrics - measured values in Prometheus format
* Configuration related:
  * /config - configuration
  * /simple_config - interface for new scheduler subsystems configuration  
  * /removeConfig - remove configuration files
  * /config.json - current configure file in JSON format
  * /configSave.json - form for pasting configuration file
  * /rollback - rollback firmware to some older version
  * /wifi - list of wifi networks (active only in AP mode)
* /stack_dump - show stack dump from last exception with timestamp, FW version, language and MD5 sum of image  
* /reset - sensor reboot
* /ota - enable OTA firmware update for 60 seconds. Will work only if admin password is set and enabled
* /debug?lvl=x - sets debug serial messages info level to x:
  * 0 - no debug
  * 1 - errors
  * 2 - errors & warnings
  * 3 - errors, warnings & min. info
  * 4 - errors, warnings, min. info & med. info
  * 5 - all debug messages
* /images - serving images - used for the NAM logo 

## For developers and interested in

In [Details](Details.md) You can find a bit more info about NAMF internals.

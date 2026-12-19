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
| `./scripts/flash.sh --check` | Verify the newest clean package and local recovery backup |
| `./scripts/flash.sh --install` | Verify the connected controller and install the selected package |
| `./scripts/flash.sh --rollback` | Restore the previous application saved by the helper |

The build and test scripts run PlatformIO in a fresh temporary copy, exclude `upload_config.ini`,
disable telemetry and automatic update checks, and restrict dependency retrieval
to local files. They never upload firmware. Build and test logs go to
`builds/ESP8266/`. Packaging includes the BIN, ELF, logs, build metadata and
`SHA256SUMS`. Run `sha256sum -c SHA256SUMS` inside the package to check it.
Both output directories are ignored by Git. Packages from modified worktrees
record the base commit, dirty state and a hash of the source tree.

For USB installation from a Linux host, see the [maintained flashing helper](docs/USB-host.md#flashing-helper).
Set up the controller details once, then package, check and install successive builds.
Each package also includes the standalone Python flashing helper. The
[manual USB backup and recovery guide](docs/USB-test.md) covers full-flash recovery.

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

The device identifies itself as `NAMF-48rc4-fastpm-home`. It keeps local HTTP, mDNS,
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

#### Local MQTT publishing

MQTT starts disabled, including after migration from NAMF-47 or the home
baseline. Upgrading from `6267d95` preserves an active broker, credentials and
discovery setting. Existing HTTP endpoints and the native Home Assistant
integration remain available. Only the `nam_home` environment includes PubSubClient 2.8.0.
If you are provisioning a cache from the baseline, install this dependency once
in the MQTT worktree before running the offline scripts.

```sh
PLATFORMIO_CORE_DIR="$PWD/.pio/core" PLATFORMIO_SETTING_ENABLE_TELEMETRY=no \
  pio pkg install --library "knolleary/PubSubClient@2.8.0" --storage-dir .pio/libdeps/nam_home --no-save
./scripts/verify.sh
```

To exercise the configuration script in a compiled image, optionally run
`node scripts/test-mqtt-form.cjs` after verification. This uses a simulated
form and the built-in Node.js modules.

1. On a trusted LAN open **Configuration → API → Local MQTT**. Select
   **Enable MQTT publishing**. Enter the private IPv4 address of the
   Mosquitto host and its TCP port (default 1883).
2. Enter a dedicated broker username and password. Both may be empty for an
   anonymous broker. Use an account with publish access only to this device's
   state and availability topics plus its discovery topic when enabled.
   HTTP configuration and MQTT transport are unencrypted. The password
   is stored in the device flash and omitted from web exports.
3. Optionally select **Home Assistant MQTT discovery**. Save and restart.
   Wait one measurement interval. Reload the API tab for the current connection
   status, or follow **View diagnostics** to `/status` for topics and counters.

A blank password keeps the saved one only when the address, port and username
are unchanged. Re-enter it after changing any of those fields. Usernames are
limited to 48 bytes and passwords to 96 bytes. JSON imports leave MQTT settings
untouched. Protect the configuration interface and backups.

To pause publishing, uncheck **Enable MQTT publishing** and save. Broker fields
and discovery are disabled while paused. The device keeps the last saved
settings for resuming, including the discovery preference. To remove the
credentials, also check **Forget saved broker and credentials on save**.
This clears the stored MQTT settings on the device. Previously retained broker
messages require separate cleanup as described below.

Paused settings use a separate `mqtt_paused` section in flash so the previous
firmware will leave MQTT off if you roll back. Saving configuration in that
older firmware will discard the paused section.

The client ID is `nam-<decimal chip ID>`. Each completed measurement publishes
one non-retained QoS 0 message to `nam/<decimal chip ID>/state`. The JSON contains
`software_version` and the same `sensordatavalues` array as `/data.json`, including
Wi-Fi signal. HTTP-only age, uptime and measurement counters are omitted.
For example, the following is a shortened payload.

```json
{"software_version":"NAMF-48rc4-fastpm-home","sensordatavalues":[{"value_type":"SDS_P2","value":"1.10"},{"value_type":"signal","value":"-46"}]}
```

Use Home Assistant's MQTT topic listener to check `nam/+/state` across two
cycles. During an outage, failed samples are dropped.
With the fast PM mode disabled, the device retries on a subsequent fresh measurement at least
30 seconds after failure. The synchronous connection attempt can briefly
delay the loop (500 ms TCP timeout, one second MQTT socket timeout). Verify
sensor timing, heap and recovery from broker downtime on hardware.

#### Fast particulate monitoring

For rapid air-quality changes, enable **Continuous SDS011 (fast PM reporting)**
in **Configuration → API → Local MQTT**, then save and restart. This option is
off by default and requires MQTT publishing and the SDS011 sensor to be enabled.
The sensor runs continuously after its configured warmup and publishes each
new valid PM frame at approximately 1 Hz to `nam/<id>/pm` using non-retained
MQTT QoS 0. Permit the existing broker account to publish to this topic.

```json
{"pm10":3.4,"pm25":1.2,"sample_ms":17290}
```

`sample_ms` is the frame reception time in milliseconds since boot (wrapping
at 32 bits). Newly received frames are sent in the main loop, independent of
the normal measurement interval. Missing, invalid and stale frames are not
replayed. A silent sensor is restarted after ten seconds without a valid frame,
following the existing warmup sequence. Broker connection retries in this mode
use a five-second backoff. The normal `/data.json`, `/metrics` and MQTT
`nam/<id>/state` snapshot still use the configured measurement interval.
The snapshot PM values are the arithmetic average of valid continuous frames
during that interval. HECA control and BME280 measurement scheduling stay intact.

With Home Assistant discovery enabled, the existing PM10 and PM2.5 entity
identifiers stay the same. Their discovery configuration subscribes to
`nam/<id>/pm` with ten-second expiry. Both entities use `force_update` to
record consecutive identical readings, so an InfluxDB integration can store
the regularly sampled time series. This can produce around 172,800 state
updates per day for both PM entities at 1 Hz. Include or exclude entities
from recorder and InfluxDB according to your storage needs. The other
discovered entities continue to use `nam/<id>/state`.

Continuous sampling removes the scheduled off periods and measurement-window
delay, but air transport and the SDS011's physical response still take time.
The [Nova Fitness SDS011 datasheet](https://wifimag.ro/pdf/SDS011.pdf) specifies
up to approximately 8,000 laser operating hours.
Continuous use consumes that operating life considerably faster than
duty-cycled sampling. Disable the option and save/restart to restore the
previous sampling cycle. Pausing MQTT also pauses the continuous mode while
retaining its preference.

The fast stream measures particulate concentration. A sudden PM rise can
have several causes, including smoke and other aerosol sources. Use the
stream for air-quality notifications, trend analysis and automation.
For monitoring and analysis, use the [Home Assistant InfluxDB integration](https://www.home-assistant.io/integrations/influxdb/)
and [Derivative helper](https://www.home-assistant.io/integrations/derivative/).


#### Availability and troubleshooting

Replace `<id>` with the decimal ID shown on the status page. The broker must
allow the device to publish to the following topics, including a Last Will on
the availability topic. No subscriptions are needed by the sensor.

| Topic | Retained | Content |
| --- | --- | --- |
| `nam/<id>/state` | No | Current measurement JSON |
| `nam/<id>/pm` | No | Fresh PM10 and PM2.5 frame, when continuous PM is enabled |
| `nam/<id>/availability` | Yes | `online` after the first fresh state on each connection, `offline` via broker Last Will on an unexpected disconnect |
| `homeassistant/device/nam_<id>/config` | Yes | Device discovery configuration, only when enabled |

The broker can take time to detect a lost connection. With discovery enabled,
Home Assistant also marks readings unavailable after three missed intervals
(minimum 90 seconds). At the default 60-second interval this is 180 seconds.
This also covers a stalled measurement loop while the broker stays connected.

The status message distinguishes a missing Wi-Fi link, an unreachable broker,
timeouts and broker rejections. If access is denied, check the device account
and topic permissions in the broker log. Publish errors identify which message
failed (discovery, measurement or availability).

The MQTT section on `/status` shows connection and publish failures, successful
connections, states sent, time since the last send and discovery mode. Counters
start over at boot. States sent counts complete local writes. QoS 0 has no
delivery acknowledgement. Confirm receipt with a separate subscriber.
Continuous PM also reports the separate fast-topic message count and the
milliseconds since the last fast publish.

For a hardware check, compare two consecutive messages with `/data.json`.
Interrupt only this device's broker connection and check that HTTP readings
continue. On recovery, expect a fresh state and a retained `online` message
on the next eligible measurement. If the device is retired, clear the
retained availability topic on the old broker after disconnecting it.

#### Optional Home Assistant discovery

Enable **Home Assistant MQTT discovery** in the Local MQTT section only if
you want MQTT entities alongside the native integration. This is off by default,
including when importing the previous firmware settings. Use a Home Assistant
version with [MQTT device discovery](https://www.home-assistant.io/integrations/mqtt/#device-discovery-payload)
enabled on the default `homeassistant` prefix. Allow the device to publish to
`homeassistant/device/nam_<decimal chip ID>/config`.

On each successful broker connection, NAM sends one retained device description
before the first non-retained state. Allow another measurement cycle for the
first entity updates. The device identifier is `nam_<decimal chip ID>`. Each
entity has a stable unique ID derived from that identifier and the field below.

| Registered sensor | Fields | Units |
| --- | --- | --- |
| SDS011 | `SDS_P1` (PM10), `SDS_P2` (PM2.5) | μg/m³ |
| BME280 | `BME280_temperature`, `BME280_humidity`, `BME280_pressure` | °C, %, Pa |
| HECA | `HECA_temperature`, `HECA_humidity` | °C, % |
| HECA diagnostics | `HECA_dc`, `HECA_Tdc`, `HECA_RHdc` | % |
| Wi-Fi diagnostics | `signal` | dBm |

The templates select by field name and report unknown for absent readings.
Disabling discovery stops new announcements. To remove previously discovered
entities, disable discovery first and publish an empty retained payload to
this device's exact discovery topic on the old broker. This removes all its
MQTT entities. Use the same cleanup before changing sensor sets if stale
entities remain. Native Home Assistant entities are independent.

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

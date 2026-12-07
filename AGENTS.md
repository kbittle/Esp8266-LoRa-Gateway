# Esp8266-LoRa-Gateway — Agent Instructions

## Project Overview
ESP8266 RTOS SDK project for a WiFi (ESP8266) to LoRa (Ra-01H/SX127X) gateway with SK9822 RGB LED status indicator. Uses FreeRTOS, custom PCB for DMB-4770 enclosure.

## Build System
- **Framework**: ESP8266_RTOS_SDK (CMake + GNU Make)
- **Toolchain**: xtensa-lx106-elf-gcc8_4_0-esp-2020r3
- **Project root**: `esp-gateway-project/`
- **Source**: `esp-gateway-project/main/`

### Required Environment Variables
```bash
export PATH="$HOME/esp/xtensa-lx106-elf/bin:$PATH"
export IDF_PATH="$HOME/esp/ESP8266_RTOS_SDK"
```

### Build Commands
```bash
cd esp-gateway-project
source ~/esp/esp-env/bin/activate  # or use docker container
make -j$(nproc) CONFIG_SDK_PYTHON=python3
```

### Flash Commands
```bash
make flash PORT=/dev/ttyUSB0 CONFIG_SDK_PYTHON=python3
make monitor PORT=/dev/ttyUSB0
make flash monitor PORT=/dev/ttyUSB0 CONFIG_SDK_PYTHON=python3
```

### Clean Build
```bash
make clean  # removes entire build directory
```

## Docker Build Environment
- **Image**: `ghcr.io/kbittle/esp8266-build-env:latest` (built via `docker-publish.yml`)
- **Dockerfile**: `docker/Dockerfile` — Ubuntu 22.04 with toolchain, SDK, Python deps preinstalled
- **CI builds** use this container (`build.yml`)

## Key Hardware Pinout (from README)
| Component | ESP8266 GPIO | NodeMCU Pin | Function |
|-----------|-------------|-------------|----------|
| LoRa SCK  | GPIO 14     | D5          | SPI Clock |
| LoRa MISO | GPIO 12     | D6          | SPI MISO |
| LoRa MOSI | GPIO 13     | D7          | SPI MOSI |
| LoRa NSS  | GPIO 5      | D1          | Chip Select |
| LoRa RST  | GPIO 4      | D2          | Hardware Reset |
| SK9822 DATA | GPIO 2    | D4          | Serial Data |
| SK9822 CLK  | GPIO 16   | D0          | Serial Clock |

## Architecture Notes
- **Entry point**: `main.c` → `app_main()` creates 4 FreeRTOS tasks:
  - `net_init` (priority 5): WiFi AP+STA + HTTP webserver (`webserver.c`). The setup AP (`ESP8266-Gateway-Config`, pw `12345678`) is on for `SETUP_AP_WINDOW_MS` (5 min) after boot, then switched off (`WIFI_MODE_STA`) once the station has an IP and no client is on the AP; it stays on while the station is unconnected
  - `led_task` (priority 4): SK9822 LED status patterns
  - `lora_task` (priority 3): `gateway.c` — owns the radio: RX loop, MQTT downlink TX queue, live re-config
  - `mqtt_mgr` (priority 3): `mqtt_manager.c` — client lifecycle, incoming topics, retained state, `stats` every 30 s
- **LoRa driver**: `lora.c` (SX127x register-level, Ra-01H). SPI transfers are limited to 64 bytes by the SDK, so FIFO access is chunked.
- **Config storage**: NVS namespace `gateway_cfg` (Wi-Fi, MQTT, LoRa + LED blobs). NVS keys max 15 chars.
- **Memory**: ~15 KB free heap at runtime (1 MB flash, no OTA). MQTT is plain TCP only — TLS needs ~35-40 KB. `stats.stack_free` reports task stack headroom.
- **Radio health**: the LoRa task checks RegOpMode every 5 s and hardware-resets/re-inits the radio if it lost its state (`stats.radio_reset`).
- **Default IDs**: gateway id `gw-<last 3 MAC bytes>`, client id `lora-gw-<...>`.
- **JSON**: cJSON for parsing only — newlib-nano printf cannot print cJSON numbers (`%g`) or 64-bit ints; output uses `jsonw.c`.
- **Time**: SNTP (`timeutil.c`) starts once the station gets an IP (router, pool.ntp.org, time.google.com); timestamps are ISO-8601 strings.
- **Web UI**: Embedded `index.html` served by HTTP server; `%TOKEN%` placeholders are substituted in document order.
- **Web API** (used by the page's JS, `webserver.c`): `GET /api/status` (live stats, radio, last TX result, last 8 RX packets), `GET /api/logs`, `POST /api/tx` (form: `payload`=hex, optional `freq`/`sf`/`bw`/`power`; poll `/api/status` `last_tx.id` for the result), `GET /api/scan`, `POST /api/reboot`, `POST /api/factory_reset` (`confirm=1`). httpd `max_uri_handlers` is raised to 16 — bump it when adding handlers.

## MQTT Topics
Base topic = `<topic_prefix>/<gateway_id>` (default `lora/gw-xxxxxx`). See the comment in `mqtt_manager.h`.

| Topic | Dir | Notes |
|-------|-----|-------|
| `status` | pub, retained | `online` / `offline` (LWT) |
| `state` | pub, retained | fw, mac, ip, ssid, wifi rssi, time sync |
| `stats` | pub, QoS 0 | counters, heap; every 30 s |
| `rx` | pub | `{seq,time,uptime,enc,payload,len,rssi,snr,crc,freq_hz,sf,bw_hz,cr}` |
| `tx` → `tx/result` | sub → pub | `{id,payload,enc,[freq_hz,sf,bw,cr,power,...]}` |
| `config` | pub, retained | full config, passwords omitted |
| `config/get` | sub | republish `config` |
| `config/set` → `config/set/result` | sub → pub | partial JSON, validated before anything is saved |
| `cmd/<reboot\|factory_reset>` → `cmd/<name>/result` | sub → pub | |
| `led` / `led/set` | pub retained / sub | Home Assistant JSON light schema |
| `log` | pub | WARN/ERROR log lines |
| `homeassistant/...` | pub, retained | discovery, when enabled |

## Tests
- `make -C esp-gateway-project/test` — host-side unit tests (gcc, no SDK/hardware) + web page checks; see `docs/test-cases.md`.
- Firmware sources are compiled unchanged against `test/stubs/` (SDK headers) and `test/mocks/` (NVS, SX1276 register model, clock); static helpers are copied out by `test/tools/extract.py`. Renaming an extracted function breaks the test build — update `test/Makefile`.
- `KNOWN_BUG(...)` records a confirmed bug without failing; it fails once the bug is fixed so it gets turned into a `CHECK`.

## CI/CD
- **build.yml**: Runs on push/PR to main. `test` job: unit tests, page checks, cppcheck. `build` job (docker container): firmware build, fails on compiler warnings in `main/` and on an image over 95% of the app partition; uploads `.bin` artifacts
- **docker-publish.yml**: Manual trigger to publish build-env image to GHCR

## WSL USB Flashing
```powershell
usbipd list
usbipd bind --busid <BUSID>
usbipd attach --wsl --busid <BUSID>
```
Detach: `usbipd detach --busid <BUSID>`

## Flash Memory Layout
| Offset | File | Description |
|--------|------|-------------|
| 0x00000 | bootloader.bin | First-stage bootloader |
| 0x08000 | partition-table.bin | Partition map |
| 0x10000 | esp-gateway-project-<hash>.bin | Main application |

`make flash` handles all three automatically via esptool.py.
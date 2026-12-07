# Esp8266-LoRa-Gateway

[![Build ESP8266 Gateway Firmware](https://github.com/kbittle/Esp8266-LoRa-Gateway/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/kbittle/Esp8266-LoRa-Gateway/actions/workflows/build.yml)

Custom PCB and software for WiFi(ESP8266) to LoRa(Ra-01H) gateway. This is meant to fit in a [DMB-4770 enclosure](https://www.digikey.com/en/products/detail/bud-industries/DMB-4770/2499326?gclsrc=aw.ds&gad_source=1&gad_campaignid=17922795960&gbraid=0AAAAADrbLliLALWqXMvqAjymSpm62XcV1&gclid=Cj0KCQjw94bTBhDQARIsAN3vv0ymIrAf8-c34imw-3O3CEBacBJsq8vE9WuR0ZiFMQMXCZOAnRCBhwAaAlsuEALw_wcB).

<img src="docs/pcb-3dview.png" alt="PCB" width="800">

## 📁 Repository Structure

```text
Esp8266-LoRa-Gateway/
├── docker/                  # Files to build docker container
├── docs/                    # Datasheets, schematics, and reference manuals
├── esp-gateway-project/     # ESP8266 Project
|    ├── build               # Build output folder
|    └── main                # Source files
└── gerbers/                 # PCB Fab files
```

## 🔌 Hardware Pinout

The PCB bridges the **ESP8266**, an **Ai-Thinker Ra-01H LoRa Module** (SX127X), and an **SK9822 RGB LED** indicator.

### 📡 Ra-01 LoRa Module (SPI)

| ESP8266 GPIO | NodeMCU Pin | Ra-01 Pin | Function |
| :--- | :--- | :--- | :--- |
| **GPIO 14** | D5 | SCK | SPI Clock |
| **GPIO 12** | D6 | MISO | SPI Master In Slave Out |
| **GPIO 13** | D7 | MOSI | SPI Master Out Slave In |
| **GPIO 5** | D1 | NSS / CS | Chip Select |
| **GPIO 4** | D2 | RST | Hardware Reset |

### 💡 SK9822 Addressable RGB LED

| ESP8266 GPIO | NodeMCU Pin | SK9822 Pin | Function |
| :--- | :--- | :--- | :--- |
| **GPIO 2** | D4 | DATA | Serial Data Input |
| **GPIO 16** | D0 | CLK | Serial Clock Input |

## 📖 Developer Guides

* **💻 [SW Dev Environment Setup](docs/build-instructions.md)** — Build instructions
* **⚡ [FW Loading Instructions](docs/flash-instructions.md)** — Firmware Loading instructions
* **🧪 [Software Test Cases](docs/test-cases.md)** — Host-side unit tests and CI checks (`make -C esp-gateway-project/test`)

## 🌐 Web UI

### First-time setup

1. Power the gateway. It starts a setup access point (Wi-Fi network) named **`ESP8266-Gateway-Config`**.
2. Join that network from a phone or laptop. The Wi-Fi password is **`12345678`** (WPA2).
3. Open **`http://192.168.4.1`** in a browser. The web page itself has no login.
4. On the **Wi-Fi Config** tab, click **Scan for networks**, pick your network, enter its password and save. The gateway connects without a reboot.
5. Find the gateway's new IP address on the **System** tab (or in your router's client list) and use that from now on.
6. On the **MQTT Config** tab, enter your broker address, port and (if needed) username/password.

**How long the setup access point stays on:** for the first **5 minutes** after power-up. After that it turns off as soon as the gateway is connected to your network and no phone or laptop is joined to it (if you are mid-setup it waits for you to leave). If the gateway is not connected to your network, the access point stays on until it is. To get it back later (for example after changing routers), power-cycle the gateway and connect within 5 minutes. `/api/status` → `wifi.setup_ap` shows whether it is on.

Every gateway uses the same access point name, so with several powered at once you can't choose which one you join; set them up one at a time, or identify each by the MAC address on its **System** tab. The page refreshes itself every 5 s without reloading.

> ⚠️ The setup password `12345678` is built into the firmware (`webserver.c`) and is the same on every gateway. Anyone in range who knows it can join the access point and change the settings while it is on.

| Tab | What it does |
|-----|--------------|
| **Diagnostics & Packets** | Packet counters (RX, TX, CRC errors, TX timeouts, radio resets, MQTT publishes), current modulation, the last 8 received packets (RSSI, SNR, length, payload as hex or text) and the device log. |
| **Test TX** | Send a packet typed as text or hex, optionally repeated at an interval, and optionally with a one-off frequency, SF, bandwidth or power. Shows size and airtime before sending and the result of each transmission. |
| **LoRa Config** | Frequency (MHz), power, SF, bandwidth, coding rate, preamble, CRC. Shows the airtime for a given payload length and how many packets per hour fit in a 1 % duty cycle. Changes apply without a reboot. |
| **MQTT Config** | Broker, port, credentials, client ID, gateway ID, topic prefix, payload format (hex/base64), Home Assistant discovery. |
| **Wi-Fi Config** | Station SSID/password, with a **Scan for networks** button that lists nearby networks. |
| **System** | Firmware version, MAC, IP, Wi-Fi signal, MQTT base topic, time sync, free heap and stack, plus **Reboot** and **Factory Reset** (erases all saved settings). |

Invalid form values are rejected with HTTP 400 and nothing is saved.

### Web API

The page is driven by a small JSON API that can also be used from scripts:

| Method | Path | Description |
|--------|------|-------------|
| GET | `/api/status` | Uptime, time, heap, firmware, MAC, Wi-Fi (including `setup_ap`: whether the setup access point is on), MQTT, radio settings, counters, stack headroom, last TX result and the last 8 received packets |
| GET | `/api/logs` | Recent log lines (plain text) |
| POST | `/api/tx` | Form fields: `payload` (hex, spaces allowed, max 255 bytes), optional `freq` (MHz), `sf`, `bw`, `power`. Returns `{"id":"web-1","airtime_ms":31}`; the outcome appears in `/api/status` → `last_tx` once `last_tx.id` matches |
| GET | `/api/scan` | Nearby Wi-Fi networks: `[{"ssid","rssi","ch","secure"}]` (takes ~3 s) |
| POST | `/api/reboot` | Restart the gateway |
| POST | `/api/factory_reset` | Erase all settings and restart; requires `confirm=1` |

```bash
curl -X POST --data 'payload=48656C6C6F' http://<gateway-ip>/api/tx
curl http://<gateway-ip>/api/status
```

## 📡 MQTT

The gateway connects to an MQTT broker over plain TCP (no TLS; there is not enough RAM on the ESP8266 for it), with optional username/password.

Base topic: `<topic_prefix>/<gateway_id>`, by default `lora/gw-xxxxxx`, where `xxxxxx` is the last 3 bytes of the MAC address (e.g. `lora/gw-97c964`). The default client ID is `lora-gw-xxxxxx`. All three can be changed in the MQTT Config tab.

### Published by the gateway

| Topic | Retained | Description |
|-------|:--------:|-------------|
| `status` | **Yes** | `online` / `offline` (last will) |
| `state` | **Yes** | Firmware, build time, MAC, IP, SSID, Wi-Fi RSSI, reset reason, time sync |
| `stats` | No | Counters, heap and task stack headroom, every 30 s (QoS 0) |
| `rx` | No | Received LoRa packet |
| `tx/result` | No | Outcome of a `tx` request |
| `config` | **Yes** | Full configuration (passwords omitted); republished after every change |
| `config/set/result` | No | Outcome of a `config/set` request |
| `cmd/<name>/result` | No | Outcome of a command |
| `led` | **Yes** | LED state (Home Assistant JSON light schema) |
| `log` | No | WARN and ERROR log lines: `{"uptime","level","tag","msg"}` |

### Subscribed by the gateway

| Topic | Description |
|-------|-------------|
| `tx` | Transmit a packet |
| `config/get` | Republish `config` |
| `config/set` | Change settings (partial JSON) |
| `cmd/reboot` | Restart the gateway |
| `cmd/factory_reset` | Erase all settings and restart |
| `led/set` | Set the LED (Home Assistant JSON light schema) |

### Example payloads

Every JSON payload the gateway publishes also carries `time` (ISO-8601 UTC, or `null` before the clock is synced); it is left out of the examples below except where shown.

**rx** (`payload` is hex or base64, per the payload format setting; `time` is `null` until the clock is synced):
```json
{"seq":12,"time":"2026-12-06T14:03:11.250Z","uptime":3600,"enc":"hex","payload":"48656C6C6F","len":5,
 "rssi":-42,"snr":9,"crc":true,"freq_hz":915000000,"sf":7,"bw_hz":125000,"cr":"4/5"}
```

**stats**:
```json
{"time":"2026-12-06T14:03:11.250Z","uptime":3600,"heap":20240,"heap_min":14548,"wifi_rssi":-50,
 "rx":120,"tx":15,"crc_err":2,"tx_timeout":0,"init_fail":0,"mqtt_pub":120,"radio_reset":0,
 "stack_free":{"lora":2740,"mqtt":3068,"httpd":3992}}
```

**tx** — `payload` is required; `id` is echoed in the result; `enc` defaults to the payload format setting. Any radio field (`freq_hz` or `freq_mhz`, `sf`, `bw` or `bw_hz`, `cr`, `power`, `preamble`, `crc`) applies to this packet only:
```json
{"id":"abc1","payload":"48656C6C6F","enc":"hex","sf":10}
```
→ `tx/result`:
```json
{"id":"abc1","ok":true,"airtime_ms":248}
```
On failure: `{"id":"abc1","ok":false,"error":"..."}`.

**config/set** — any subset of the sections below. Everything is validated before anything is saved; LoRa changes apply immediately, MQTT and Wi-Fi changes reconnect:
```json
{
  "id": "req1",
  "lora": {"freq_mhz": 915.2, "sf": 9, "bw_hz": 125000, "cr": 1, "power": 14, "preamble": 8, "crc": true},
  "led":  {"mode": "solid", "brightness": 10, "r": 0, "g": 255, "b": 0},
  "mqtt": {"broker": "10.0.0.12", "port": 1883, "username": "u", "password": "p", "client_id": "...",
           "gateway_id": "...", "topic_prefix": "lora", "ha_discovery": true, "payload_format": "hex"},
  "wifi": {"ssid": "MyNetwork", "password": "secret"}
}
```
→ `config/set/result`: `{"id":"req1","ok":true,"applied":["lora","led"]}` or `{"id":"req1","ok":false,"error":"lora.sf must be 7-12"}`.

Radio value ranges: frequency 137–1020 MHz, `sf` 7–12, `bw` 0–9 (7.8, 10.4, 15.6, 20.8, 31.25, 41.7, 62.5, 125, 250, 500 kHz) or `bw_hz`, `cr` 1–4 (4/5–4/8), `power` 2–20 dBm, `preamble` 6–65535. LED `mode` is `off`, `solid` or `rainbow`; `brightness` 0–31.

**cmd** — publish anything to `cmd/reboot` or `cmd/factory_reset`; the result is `{"ok":true}` or `{"ok":false,"error":"..."}`.

**led/set** (Home Assistant JSON light schema):
```json
{"state":"ON","brightness":20,"color":{"r":255,"g":0,"b":0},"effect":"solid"}
```
`effect` is `solid` or `rainbow`; `{"state":"OFF"}` turns the LED off.

### Home Assistant

With **HA discovery** enabled, the gateway publishes retained discovery configs under `homeassistant/` for one device containing:
- Sensors: last packet RSSI and SNR, packets received and sent, CRC errors, free heap, uptime, Wi-Fi RSSI
- A light entity for the status LED (brightness, RGB colour, `solid`/`rainbow` effects)
- A restart button

Turning discovery off removes these entities. The device ID is based on the MAC address, so the entities survive a gateway ID change.

## ⏱️ Time

Once connected to Wi-Fi the gateway syncs its clock via SNTP (the router, `pool.ntp.org`, `time.google.com`). Timestamps are ISO-8601 UTC strings with milliseconds (e.g. `2026-12-06T14:03:11.250Z`), or `null` until the first sync.

## 📶 Radio health

The LoRa task checks the radio every 5 s; if the SX127x has lost its configuration (e.g. after a brown-out) or a transmission times out, the radio is hardware-reset and reconfigured. These events are counted in `radio_reset`.

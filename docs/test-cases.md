# Software Test Cases

The firmware has host-side tests that run on any Linux machine and in CI, with no ESP8266, radio or SDK. The firmware sources in `esp-gateway-project/main/` are compiled **unchanged** with the host `gcc`:

- **`test/stubs/`** — minimal stand-ins for the SDK headers they include (FreeRTOS, NVS, GPIO, SPI, logging).
- **`test/mocks/`** — the behaviour behind those headers:
  - an in-memory NVS that enforces the real limits (15-character keys, read-only handles, typed entries);
  - a register-level model of the SX1276 radio, behind `spi_trans()` and the chip-select/reset GPIOs;
  - a mock clock for `vTaskDelay()`.
- **`test/tools/extract.py`** — copies a few `static` helpers out of `webserver.c`, `mqtt_manager.c` and `gateway.c` at build time, so they can be tested without the rest of those files (which need the HTTP server and MQTT client).

Every test binary is built with AddressSanitizer and UndefinedBehaviorSanitizer, so out-of-bounds accesses and undefined behaviour fail the run even when the results look right.

## Running

```bash
cd esp-gateway-project/test
make            # unit tests + web page checks
make unit       # C unit tests only
make page       # web page checks only (needs Node.js)
make cppcheck   # static analysis of main/ (needs cppcheck)
make clean
```

Requirements: `gcc`, `make`, `python3`, plus `node` for `make page` and `cppcheck` for `make cppcheck`. Without a local Node.js, use Docker:

```bash
make page NODE="docker run -i --rm node:20-alpine node"
```

Each suite prints one line per test (`ok` / `FAIL file:line ...`) and a summary. `make` exits non-zero if anything fails.

## In CI (`.github/workflows/build.yml`)

| Job | Step | Fails when |
|-----|------|------------|
| `test` | Unit tests (`make unit`) | Any check fails or a sanitizer reports an error |
| `test` | Web page checks (`make page`) | See [Web page checks](#web-page-checks-toolscheck_pagepy) |
| `test` | Static analysis (`make cppcheck`) | cppcheck reports a warning, portability or performance issue in `main/`. `test/cppcheck-config.h` hides GCC `asm("symbol")` labels, which cppcheck 2.19+ cannot parse; `test/cppcheck-suppressions.txt` lists the one known false positive |
| `build` | Check for compiler warnings in project code | The firmware build prints a compiler warning for a file in `main/` (SDK warnings are ignored) |
| `build` | Check firmware size (`tools/check_size.py`) | The app image exceeds 95 % of the app partition (currently ~73 % of 960 KB) |

The `test` job runs on a plain `ubuntu-latest` runner in parallel with the firmware build, and takes well under a minute.

## Test suites

### JSON writer — `test_jsonw.c` (`main/jsonw.c`)

All MQTT and web API payloads are built with this writer.

| Test | Verifies |
|------|----------|
| `test_empty_object` | `{}` |
| `test_all_value_types` | string, signed/unsigned int, bool, null, `NULL` string → `null`, `jw_strn` length |
| `test_integer_limits` | `LONG_MIN`, `LONG_MAX`, `ULONG_MAX` print exactly (no `%g`/64-bit printf on newlib-nano) |
| `test_nesting_and_commas` | Objects and arrays nested in each other, comma placement, empty containers |
| `test_escaping` | `"` `\` `\n` `\r` `\t`, control characters as `\u00XX`, escaped keys, UTF-8 passed through |
| `test_strn_embedded_nul` | `jw_strn` writes exactly *n* bytes; an embedded NUL becomes `\u0000` |
| `test_exact_fit` | Output exactly filling the buffer succeeds; one byte less fails |
| `test_overflow_returns_null` | For every buffer size 0–39: either the complete JSON or `NULL`, never truncated JSON, never a write past the buffer |
| `test_unbalanced_returns_null` | Unclosed or over-closed containers give `NULL` |
| `test_depth_limit` | 8 nesting levels work; 9 give `NULL` |
| `test_reuse_after_init` | `jw_init` fully resets the writer |
| `test_typical_rx_payload` | The shape of the `base/rx` message |

### Configuration and NVS — `test_config.c` (`main/configuration.c`)

`configuration.c` keeps its state in static variables, so each simulated **boot** runs in a fresh forked process. Only what was written to the mock NVS (kept in a file between boots) survives a reboot, as on the device. After every boot the test also checks that every mutex take was matched by a give, and every `nvs_open` by an `nvs_close`.

| Test | Verifies |
|------|----------|
| `test_first_boot_defaults` | Empty flash: MAC-derived `gw-97c964` / `lora-gw-97c964`, MAC string, default broker/port/prefix, LoRa 915 MHz / 2 dBm / SF7 / 125 kHz / CR 4/5, LED rainbow at brightness 10; defaults pass validation; **booting writes nothing to flash** |
| `test_settings_survive_reboot` | Every MQTT, LoRa, LED and Wi-Fi field set, then read back after one and two reboots (includes port and topic prefix, which were lost before the NVS key-length fix) |
| `test_nvs_keys_valid` | No NVS key is longer than 15 characters, and no write was rejected for an invalid key |
| `test_max_length_strings_survive_reboot` | Every string field at its maximum length round-trips without truncation |
| `test_legacy_ids_migrated` | Old shared IDs (`lora_gateway_01`, `01`) are replaced by MAC-based IDs on boot; other settings are kept |
| `test_invalid_blobs_ignored` | A stored LoRa config with SF13 or an LED config with an invalid mode is ignored; defaults are used |
| `test_wrong_size_blobs_ignored` | Stored blobs of the wrong size (struct changed between versions) are ignored |
| `test_invalid_port_and_format_ignored` | Stored port 0 or payload format 9 are ignored |
| `test_factory_reset` | Erases all settings; next boot is back to defaults |
| `test_revision_counters` | An LED change bumps the global revision but not the LoRa revision (no needless radio reconfiguration); a LoRa change bumps both |
| `test_runtime_status_not_persisted` | Wi-Fi/MQTT connected flags and IP are RAM-only (no flash writes on link up/down); `config_set_mqtt` / `config_set_wifi` ignore the caller's status fields; `NULL`/empty IP → `0.0.0.0` |
| `test_stats` | Every counter increments; counters are RAM-only and reset on reboot |
| `test_validate_lora` | Every boundary: frequency 137/1020 MHz ± 1 Hz, power 1/2/20/21 dBm, SF 6/7/12/13, bandwidth 0/9/10/−1, CR 0/1/4/5, preamble 5/6/65535 |
| `test_validate_led` | Brightness 31/32, modes off/solid/rainbow/invalid |
| `test_validate_mqtt` | Empty broker/client ID/gateway ID; gateway ID only letters, digits, `-`, `_` (no `/ + # . space`); topic prefix without `+ #` or a leading/trailing `/`; port 0/65535; payload format |

### LoRa driver — `test_lora.c` (`main/lora.c`)

The radio is the register-level SX1276 model in `mocks/mock_sx127x.c`. Within one chip-select-low period, the first byte is the address (bit 7 = write), and following bytes go to consecutive registers. RegFifo is the exception: it reads/writes the FIFO at `RegFifoAddrPtr`. LoRa mode can only be entered from sleep. TxDone fires a set time after TX mode is entered. Like the SDK, a transfer phase over 64 bytes is rejected, and the model counts transfers made while chip select is high.

| Test | Verifies |
|------|----------|
| `test_init_default_registers` | Every register `lora_init` writes for the default config: OpMode, FRF, PA/PaDac/OCP, LNA, FIFO bases, ModemConfig 1–3, detection, preamble, payload length, sync word `0x34` |
| `test_frequency_registers` | FRF for 915, 868, 433, 868.1, 923.3, 137 and 1020 MHz |
| `test_power_registers` | PaConfig/PaDac/OCP for 2, 10, 17, 18 and 20 dBm (+20 dBm mode and 140 mA OCP above 17 dBm), and clamping of out-of-range values |
| `test_modem_registers` | ModemConfig 1/2/3 for SF/BW/CR/CRC/header combinations, including LowDataRateOptimize whenever the symbol time exceeds 16 ms (SF11/12 at 125 kHz, SF12 at 250 kHz, SF10 at 62.5 kHz, 7.8 kHz) |
| `test_preamble_registers` | 16-bit preamble length split across MSB/LSB |
| `test_reconfigure_live` | `lora_configure` on a running radio applies new settings |
| `test_init_wrong_chip` | Wrong RegVersion: `lora_init` and `lora_check_connection` fail; `init_fail` counted |
| `test_init_null_config` | `NULL` config rejected |
| `test_configure_readback_mismatch` | Writes that never land (the SPI write-completion bug) are detected by the read-back; `init_fail` counted |
| `test_configure_not_in_lora_mode` | Radio that reset itself to FSK mode is detected |
| `test_send_short_packet` | The bytes on air equal the payload; IRQ flags cleared; radio back in standby |
| `test_send_chunked_lengths` | Payloads of 1, 62–65, 126–129, 200, 254 and 255 bytes, around the 64-byte SPI chunk limit, are sent intact; no oversize transfer, none without chip select |
| `test_send_rejects_empty` | `NULL` or zero-length payload rejected |
| `test_send_timeout` | TxDone never comes: returns false after the timeout, `tx_timeout` counted, radio left in standby |
| `test_receive_packet` | 100-byte packet read intact; SNR (0.25 dB steps); RSSI with the HF-port formula for positive SNR; CRC-present flag; IRQ cleared; stays in RX continuous |
| `test_receive_negative_snr` | Negative SNR and the matching RSSI formula; CRC not present |
| `test_receive_crc_error` | Packet with a CRC error is dropped, `crc_err` counted, still receiving |
| `test_receive_truncates_to_buffer` | Packet larger than the caller's buffer is truncated; nothing is written past it |
| `test_receive_full_length` | 255-byte packet (chunked FIFO read) read intact |
| `test_receive_null_args` | `NULL` buffer/length rejected |
| `test_tx_then_rx_resumes` | After a transmission, the next receive call re-enters RX continuous |
| `test_radio_ok_and_recover` | Health check passes while receiving, detects a radio reset (RegOpMode `0x09`), and `lora_recover` hardware-resets and restores the configuration |
| `test_radio_ok_detects_rx_dropout` | Health check detects a radio that left RX on its own |
| `test_recover_dead_radio` | Recovery fails cleanly when the radio does not answer |
| `test_bw_table` | `lora_bw_hz` for all 10 bandwidths; 0 for out-of-range values |
| `test_airtime_known_values` | 5 B → 31 ms, 12 B → 42 ms, 255 B → 400 ms at SF7; 8 B → 248 ms at SF10; 10 B → 992 ms at SF12; 0 for an invalid bandwidth |
| `test_airtime_matches_datasheet` | **All** 245,760 combinations of SF 7–12 × 10 bandwidths × CR 1–4 × CRC × header mode × payload 0–255: `lora_airtime_ms` equals the SX1276 datasheet formula rounded up, within 1 ms |
| `test_airtime_preamble` | Each preamble symbol adds one symbol time |

### Web server helpers — `test_web_helpers.c` (from `main/webserver.c`)

| Test | Verifies |
|------|----------|
| `test_form_get_basic` | Field lookup at the start/middle/end of a form body; empty values; missing fields |
| `test_form_get_whole_key_only` | `cr` does not match `crc`, `a` does not match `pa`, an encoded `&cr=` inside a value is not a field, first occurrence wins |
| `test_form_get_url_decoding` | `+` → space, `%XX` (both cases, UTF-8 bytes), malformed `%` sequences kept literally |
| `test_form_get_length_limit` | Value exactly filling the buffer is accepted; one more character → `FORM_TOO_LONG`; limit applies to the decoded length |
| `test_form_get_int` | Range limits, empty, trailing characters, decimals, hex, missing field, over-long number; output untouched on failure |
| `test_parse_mhz_valid` | `915`, `868.1`, `868.125`, `915.000001` (1 Hz resolution), `137`, `1020`, leading zero, trailing `.` |
| `test_parse_mhz_invalid` | Empty, letters, signs, spaces, units, two dots, below 137, above 1020, five digits, sub-Hz resolution, exponent, comma; output untouched on failure |
| `test_parse_mhz_upper_bound` | **Known bug**, see below |
| `test_format_freq_mhz` | Frequencies shown without trailing zeros (`868.1`, `100`, `915.000001`) |
| `test_frequency_round_trip` | 116 frequencies across 137–1020 MHz: what the page shows parses back to the same value |
| `test_hex_val` | Hex digit values, both cases; non-hex characters → −1 |
| `test_hex_encode` | Uppercase hex output, zero length |
| `test_hex_decode_str` | Test TX payload: mixed case, whitespace between bytes, empty input; half bytes, a byte split by a space, non-hex, `0x` prefix rejected |
| `test_hex_decode_capacity` | 255 bytes accepted, 256 rejected |
| `test_hex_round_trip` | encode → decode of 255 bytes |
| `test_send_escaped` | `<script>`, quotes, `&` and `'` are HTML-escaped (protects the page from values set by a radio packet or a config field) |
| `test_send_escaped_long` | A 2 KB string with escapes straddling every staging-buffer boundary comes out complete; no chunk exceeds the buffer |
| `test_send_raw_chunks` | Large raw output is split into buffer-sized chunks |
| `test_template_substitution` | Escaped and raw placeholder values, empty value removes the placeholder |
| `test_template_missing_token` | A missing placeholder sends nothing and leaves the cursor unchanged |
| `test_template_token_beyond_end` | A placeholder past the end of the template is not used |
| `test_setup_ap_window` | The setup access point window is 5 minutes |
| `test_setup_ap_should_stop` | The setup access point is turned off only when the window is over, the station has an IP and no client is joined to it, and only once (all 48 combinations) |

### MQTT helpers — `test_mqtt_helpers.c` (from `main/mqtt_manager.c`)

| Test | Verifies |
|------|----------|
| `test_hex_decode` | `base/tx` hex payloads: mixed case; empty input; odd length, non-hex, spaces and a `0x` prefix rejected |
| `test_hex_decode_capacity` | 255 bytes accepted, 256 rejected |
| `test_cr_name` | Coding rate names `4/5`–`4/8`, `?` for invalid values |
| `test_led_mode_name` | `off`, `solid`, `rainbow` |

### Gateway helpers — `test_gateway_helpers.c` (from `main/gateway.c`)

Received payloads are written to the device log, which is embedded in the web page and published on MQTT, so the log line must never contain raw bytes.

| Test | Verifies |
|------|----------|
| `test_payload_text` | All-printable payloads are logged as quoted text, including the printable range edges and an empty payload |
| `test_payload_binary_as_hex` | Anything else is logged as hex: zero bytes don't cut the line short; a single control character, DEL or high byte (e.g. `0x92` from radio noise) switches to hex |
| `test_payload_truncation` | 255-byte text and binary payloads are cut to the 72-byte buffer with `...`; payloads exactly at the limit are not cut |
| `test_payload_every_length_and_byte` | Every length 0–255, random bytes and printable text: output always terminated, within the buffer and printable |
| `test_payload_small_buffers` | Buffers of 0–8 bytes: always terminated, nothing written past the given size |

### Web page checks — `tools/check_page.py` (`main/index.html`)

| Check | Verifies |
|-------|----------|
| Template placeholders | The `%TOKEN%` placeholders appear in `index.html` in exactly the order `root_get_handler()` fills them. It walks the page once, so a single swap would shift every later value into the wrong field. |
| Script syntax | Every `<script>` block parses. |
| Element ids | Every id the script looks up (`$('…')`, `setText`, `setState`, `getElementById`, override field lists) exists in the page, and no id is duplicated. |
| Bandwidth table | The page's `BW_HZ` equals `s_bw_hz` in `lora.c`. |
| Airtime estimate | The page's `airtime()` equals the datasheet formula for 12,960 combinations of SF, bandwidth, CR, CRC, preamble and payload length. |

## Known bugs found by the tests

A `KNOWN_BUG(...)` check records a confirmed firmware bug without failing the run: it prints `KNOWN BUG` with the reason. When the bug is fixed, that check fails with "known bug now fixed, change KNOWN_BUG to CHECK", so it gets turned into a normal check.

| Where | Bug | Effect |
|-------|-----|--------|
| `test_parse_mhz_upper_bound` | `parse_mhz()` only range-checks the whole-MHz part, so `1020.5` is accepted. `save_lora_handler()` does not call `config_validate_lora()`. | The LoRa Config form saves 1020.5 MHz. On the next boot the stored config fails validation and the radio silently reverts to the 915 MHz default. `POST /api/tx` is not affected: it validates the result. |

## Checking that the tests can fail

Each suite was mutation-tested: a deliberate bug was introduced into a scratch copy of the firmware source (never the real file), and the suite had to fail. Examples:

- **LoRa:**
  - a 65-byte SPI chunk;
  - a wrong sync word;
  - a wrong LDRO threshold;
  - the LF-port RSSI formula;
  - restarting RX on every poll;
  - airtime rounded down;
  - wrong PA setting at 20 dBm.
- **Configuration:**
  - the old 17-character NVS key;
  - legacy-ID migration removed;
  - stored-blob validation removed;
  - preamble bound off by one;
  - a missing mutex unlock;
  - `#` allowed in the topic prefix.
- **Web page:**
  - two placeholders swapped;
  - an element id renamed;
  - a bandwidth table entry changed;
  - LDRO removed from the page's airtime estimate;
  - a JavaScript syntax error.

## Adding tests

- **A firmware source with its own `.c` file:** add a `test_<name>.c`, and a rule in `test/Makefile` that compiles it with the source and the mocks it needs. If the source includes an SDK header that has no stub yet, add a minimal one to `stubs/`.
- **A `static` helper:** add `--func <name>` to the matching `extract.py` call in the `Makefile`, and include the generated `.inc` in the test. If the helper is renamed, the extraction fails loudly.
- **Test macros** (`test.h`):
  - `CHECK(cond)`, `CHECK_INT(a, b)`, `CHECK_STR(a, b)` and `CHECK_MEM(a, b, n)` for assertions;
  - `RUN(test_fn)` to run a test;
  - `KNOWN_BUG(cond, why)` to record a confirmed bug without failing the run.

## Not covered

These need the SDK, a network or hardware, and are tested on the device:

- the MQTT client lifecycle and topic handling (`mqtt_manager.c`, including the `config/set` parser);
- the HTTP handlers themselves;
- Wi-Fi;
- the FreeRTOS tasks (`gateway.c`, `main.c`);
- the SK9822 LED;
- real radio timing.

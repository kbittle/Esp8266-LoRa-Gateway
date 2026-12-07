#include "webserver.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "tcpip_adapter.h"
#include "logger.h"
#include "configuration.h"
#include "mqtt_manager.h"
#include "timeutil.h"
#include "jsonw.h"
#include "gateway.h"
#include "lora.h"
#include "esp_ota_ops.h"

#ifndef HTTPD_RESP_USE_STRLEN
#define HTTPD_RESP_USE_STRLEN -1
#endif

#define FORM_BODY_MAX 1536   // largest accepted POST body
#define SEND_BUF_SIZE 256    // RAM staging buffer for flash-resident HTML

static const char *TAG = "webserver";

// Set when the user pressed "Disconnect Wi-Fi": suppresses the auto-reconnect in the
// disconnect event handler until new credentials are saved.
static volatile bool s_sta_user_disconnected = false;

/* -------------------------------------------------------------------------- */
/*          Setup access point: on for SETUP_AP_WINDOW_MS after boot          */
/* -------------------------------------------------------------------------- */
// The setup AP (ESP8266-Gateway-Config) runs from boot. Once the window has passed it is
// turned off as soon as the station has an IP and no client is on the AP; if the station
// is not connected it stays on. Power-cycling opens a new window.
#define SETUP_AP_WINDOW_MS (5 * 60 * 1000)

// Posted by the window timer so every decision runs on the event loop task, in order
// with the Wi-Fi events.
static esp_event_base_t const SETUP_AP_EVENT = "SETUP_AP_EVENT";

// Written only on the event loop task; read by /api/status.
static volatile bool s_ap_on = true;
static volatile bool s_ap_window_over = false;
static volatile bool s_sta_has_ip = false;
static volatile int s_ap_clients = 0;

static bool setup_ap_should_stop(bool ap_on, bool window_over, bool sta_has_ip, int ap_clients) {
    return ap_on && window_over && sta_has_ip && ap_clients <= 0;
}

static void setup_ap_check(void) {
    if (!setup_ap_should_stop(s_ap_on, s_ap_window_over, s_sta_has_ip, s_ap_clients)) return;
    esp_err_t err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err == ESP_OK) {
        s_ap_on = false;
        s_ap_clients = 0;
        LOGI(TAG, "Setup access point turned off (power-cycle to turn it back on)");
    } else {
        LOGW(TAG, "Could not turn off the setup access point: %s", esp_err_to_name(err));
    }
}

static void setup_ap_timer_cb(void *arg) {
    (void)arg;
    esp_event_post(SETUP_AP_EVENT, 0, NULL, 0, 0);
}

/* WiFi Event Handler */
static void wifi_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data) {
    if (event_base == SETUP_AP_EVENT) {
        s_ap_window_over = true;
        if (s_ap_on && !s_sta_has_ip) {
            LOGI(TAG, "Setup window over; access point stays on until the station connects");
        }
        setup_ap_check();
    } else if (event_base == WIFI_EVENT) {
        switch (event_id) {
            case WIFI_EVENT_STA_START: {
                wifi_config_state_t cfg;
                config_get_wifi(&cfg);
                if (cfg.sta_ssid[0] != '\0') {
                    LOGI(TAG, "Station started, connecting...");
                    esp_wifi_connect();
                } else {
                    LOGI(TAG, "Station started, no SSID configured");
                }
                break;
            }
            case WIFI_EVENT_STA_CONNECTED: {
                wifi_event_sta_connected_t *event = (wifi_event_sta_connected_t *)event_data;
                LOGI(TAG, "Station connected to AP: %.*s", event->ssid_len, event->ssid);
                break;
            }
            case WIFI_EVENT_STA_DISCONNECTED: {
                wifi_event_sta_disconnected_t *event = (wifi_event_sta_disconnected_t *)event_data;
                // Status only: this event repeats every retry while the AP is unreachable,
                // so it must not write the credentials to flash.
                config_set_wifi_status(false, NULL);
                s_sta_has_ip = false;

                wifi_config_state_t cfg;
                config_get_wifi(&cfg);
                if (s_sta_user_disconnected || cfg.sta_ssid[0] == '\0') {
                    LOGI(TAG, "Station disconnected (reason %d)", event->reason);
                } else {
                    LOGI(TAG, "Station disconnected from AP, reason: %d, retrying...", event->reason);
                    esp_wifi_connect();
                }
                break;
            }
            case WIFI_EVENT_AP_STACONNECTED: {
                wifi_event_ap_staconnected_t *event = (wifi_event_ap_staconnected_t *)event_data;
                LOGI(TAG, "Station connected to SoftAP, AID: %d", event->aid);
                s_ap_clients++;
                break;
            }
            case WIFI_EVENT_AP_STADISCONNECTED: {
                wifi_event_ap_stadisconnected_t *event = (wifi_event_ap_stadisconnected_t *)event_data;
                LOGI(TAG, "Station disconnected from SoftAP, AID: %d", event->aid);
                if (s_ap_clients > 0) s_ap_clients--;
                setup_ap_check();
                break;
            }
            default:
                break;
        }
    } else if (event_base == IP_EVENT) {
        if (event_id == IP_EVENT_STA_GOT_IP) {
            ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
            char ip[16];
            snprintf(ip, sizeof(ip), IPSTR, IP2STR(&event->ip_info.ip));
            LOGI(TAG, "Got IP: %s", ip);
            config_set_wifi_status(true, ip);
            char gw[16];
            snprintf(gw, sizeof(gw), IPSTR, IP2STR(&event->ip_info.gw));
            time_sync_start(gw);
            s_sta_has_ip = true;
            setup_ap_check();
        }
    }
}

/* Standard ESP-IDF embedded file symbols */
extern const uint8_t index_html_start[] asm("_binary_index_html_start");
extern const uint8_t index_html_end[]   asm("_binary_index_html_end");

/* -------------------------------------------------------------------------- */
/*                              In-RAM Log Buffer                             */
/* -------------------------------------------------------------------------- */
#define LOG_MAX_ENTRIES 32   // 4 KB of RAM; warnings/errors also go to MQTT
#define LOG_ENTRY_LEN 128
static char g_logs[LOG_MAX_ENTRIES][LOG_ENTRY_LEN] = {0};
static int g_log_head = 0;
static SemaphoreHandle_t g_log_mutex = NULL;

void app_log_init(void) {
    if (g_log_mutex == NULL) {
        g_log_mutex = xSemaphoreCreateMutex();
    }
}

// Every task logs through here, so the ring buffer must be locked. Before
// app_log_init() runs only app_main exists, so an unlocked write is safe then.
void app_log_add(const char *msg) {
    if (!msg) return;
    uint32_t uptime_sec = (uint32_t)(esp_timer_get_time() / 1000000ULL);
    if (g_log_mutex) xSemaphoreTake(g_log_mutex, portMAX_DELAY);
    snprintf(g_logs[g_log_head], LOG_ENTRY_LEN, "[%lu] %s", (unsigned long)uptime_sec, msg);
    g_log_head = (g_log_head + 1) % LOG_MAX_ENTRIES;
    if (g_log_mutex) xSemaphoreGive(g_log_mutex);
}

/* Copy one log slot (oldest first, index 0..LOG_MAX_ENTRIES-1) out under the lock. */
static bool app_log_copy(int age, char *out, size_t out_len) {
    if (g_log_mutex) xSemaphoreTake(g_log_mutex, portMAX_DELAY);
    int idx = (g_log_head + age) % LOG_MAX_ENTRIES;
    snprintf(out, out_len, "%s", g_logs[idx]);
    if (g_log_mutex) xSemaphoreGive(g_log_mutex);
    return out[0] != '\0';
}

/* -------------------------------------------------------------------------- */
/*                              Response helpers                              */
/* -------------------------------------------------------------------------- */

/* Send bytes that may live in flash by staging them through a RAM buffer. */
static void send_raw(httpd_req_t *req, const char *src, size_t len) {
    char buf[SEND_BUF_SIZE];
    while (len > 0) {
        size_t n = (len > sizeof(buf)) ? sizeof(buf) : len;
        memcpy(buf, src, n);
        httpd_resp_send_chunk(req, buf, n);
        src += n;
        len -= n;
    }
}

/*
 * Send a string HTML-escaped. Required for anything user- or radio-controlled
 * (config strings, log lines containing received LoRa payloads): without it a
 * value containing a quote breaks the form, and an over-the-air packet containing
 * "<script>" would execute in the admin's browser.
 */
static void send_escaped(httpd_req_t *req, const char *s) {
    char buf[SEND_BUF_SIZE];
    size_t n = 0;
    for (; *s; s++) {
        const char *rep = NULL;
        switch (*s) {
            case '&':  rep = "&amp;";  break;
            case '<':  rep = "&lt;";   break;
            case '>':  rep = "&gt;";   break;
            case '"':  rep = "&quot;"; break;
            case '\'': rep = "&#39;";  break;
            default: break;
        }
        size_t rl = rep ? strlen(rep) : 1;
        if (n + rl > sizeof(buf)) {
            httpd_resp_send_chunk(req, buf, n);
            n = 0;
        }
        if (rep) {
            memcpy(&buf[n], rep, rl);
        } else {
            buf[n] = *s;
        }
        n += rl;
    }
    if (n > 0) {
        httpd_resp_send_chunk(req, buf, n);
    }
}

/* Send template text up to the next occurrence of token and skip the token itself. */
static bool send_until_token(httpd_req_t *req, const char **cursor, const char *end, const char *token) {
    const char *pos = strstr(*cursor, token);
    if (!pos || pos >= end) {
        LOGW(TAG, "Template token %s not found", token);
        return false;
    }
    send_raw(req, *cursor, pos - *cursor);
    *cursor = pos + strlen(token);
    return true;
}

/* Replace the next occurrence of token. escape=false only for trusted markup. */
static void send_template_chunk(httpd_req_t *req, const char **cursor, const char *end,
                                const char *token, const char *value, bool escape) {
    if (send_until_token(req, cursor, end, token) && value && value[0]) {
        if (escape) {
            send_escaped(req, value);
        } else {
            httpd_resp_send_chunk(req, value, HTTPD_RESP_USE_STRLEN);
        }
    }
}

static uint32_t s_httpd_stack_free = 0;
static void track_stack(void);

uint32_t webserver_stack_free(void) {
    return s_httpd_stack_free;
}

/* Helper to send HTTP 303 Redirect cleanly */
static esp_err_t send_redirect(httpd_req_t *req, const char *location) {
    const char *resp = "Redirecting...";
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", location);
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_send(req, resp, strlen(resp));
}

static esp_err_t send_bad_request(httpd_req_t *req, const char *msg) {
    LOGW(TAG, "Rejected request to %s: %s", req->uri, msg);
    httpd_resp_set_status(req, "400 Bad Request");
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_send(req, msg, strlen(msg));
}

/* "915000000" -> "915", "868100000" -> "868.1" */
static void format_freq_mhz(char *out, size_t out_len, uint32_t hz) {
    snprintf(out, out_len, "%lu.%06lu", (unsigned long)(hz / 1000000UL), (unsigned long)(hz % 1000000UL));
    char *p = out + strlen(out) - 1;
    while (*p == '0') *p-- = '\0';
    if (*p == '.') *p = '\0';
}

/* -------------------------------------------------------------------------- */
/*                               GET Handler                                  */
/* -------------------------------------------------------------------------- */

static esp_err_t root_get_handler(httpd_req_t *req) {
    led_config_t led_cfg;
    lora_config_t lora_cfg;
    mqtt_config_t mqtt_cfg;
    wifi_config_state_t wifi_cfg;
    gateway_stats_t stats;

    config_get_led(&led_cfg);
    config_get_lora(&lora_cfg);
    config_get_mqtt(&mqtt_cfg);
    config_get_wifi(&wifi_cfg);
    config_get_stats(&stats);

    httpd_resp_set_type(req, "text/html");

    const char *cursor = (const char *)index_html_start;
    const char *end = (const char *)index_html_end;
    // EMBED_TXTFILES appends a NUL terminator that is included in _end; don't send it.
    if (end > cursor && end[-1] == '\0') {
        end--;
    }
    char val_buf[256];

    // Placeholders are substituted strictly in document order; each call consumes the
    // next occurrence, so tokens that appear twice in index.html are handled twice.

    // --- Header / System Status Card ---
    send_template_chunk(req, &cursor, end, "%GATEWAY_ID%", mqtt_cfg.gateway_id[0] ? mqtt_cfg.gateway_id : "01", true);

    uint32_t uptime_sec = (uint32_t)(esp_timer_get_time() / 1000000ULL);
    snprintf(val_buf, sizeof(val_buf), "%lu", (unsigned long)uptime_sec);
    send_template_chunk(req, &cursor, end, "%UPTIME%", val_buf, false);

    snprintf(val_buf, sizeof(val_buf), "%u", (unsigned int)(esp_get_free_heap_size() / 1024));
    send_template_chunk(req, &cursor, end, "%HEAP%", val_buf, false);

    send_template_chunk(req, &cursor, end, "%WIFI_STATUS_BOX%", wifi_cfg.sta_connected
        ? "<span style=\"color:#00ff00;\">Connected</span>"
        : "<span style=\"color:#ff4444;\">Disconnected</span>", false);

    send_template_chunk(req, &cursor, end, "%MQTT_STATUS_BOX%", mqtt_cfg.connected
        ? "<span style=\"color:#00ff00;\">Connected</span>"
        : "<span style=\"color:#ff4444;\">Disconnected</span>", false);

    snprintf(val_buf, sizeof(val_buf), "%u", (unsigned int)stats.mqtt_pub_count);
    send_template_chunk(req, &cursor, end, "%MQTT_PUB%", val_buf, false);

    // --- RGB LED Control Card ---
    snprintf(val_buf, sizeof(val_buf),
             "<option value=\"0\" %s>Off</option>"
             "<option value=\"1\" %s>Solid</option>"
             "<option value=\"2\" %s>Rainbow</option>",
             (led_cfg.mode == LED_MODE_OFF) ? "selected" : "",
             (led_cfg.mode == LED_MODE_SOLID) ? "selected" : "",
             (led_cfg.mode == LED_MODE_RAINBOW) ? "selected" : "");
    send_template_chunk(req, &cursor, end, "%LED_MODE_OPTIONS%", val_buf, false);

    snprintf(val_buf, sizeof(val_buf), "#%02X%02X%02X", led_cfg.r, led_cfg.g, led_cfg.b);
    send_template_chunk(req, &cursor, end, "%LED_HEX%", val_buf, false);

    // %BRIGHTNESS% appears twice: the label text and the slider's value attribute.
    snprintf(val_buf, sizeof(val_buf), "%u", led_cfg.brightness);
    send_template_chunk(req, &cursor, end, "%BRIGHTNESS%", val_buf, false);
    send_template_chunk(req, &cursor, end, "%BRIGHTNESS%", val_buf, false);

    // --- LoRa Diagnostics Tab ---
    char freq_buf[24];
    format_freq_mhz(freq_buf, sizeof(freq_buf), lora_cfg.frequency_hz);
    send_template_chunk(req, &cursor, end, "%FREQ%", freq_buf, false);

    snprintf(val_buf, sizeof(val_buf), "%d", lora_cfg.power_dbm);
    send_template_chunk(req, &cursor, end, "%POWER%", val_buf, false);

    snprintf(val_buf, sizeof(val_buf), "%u / %u", (unsigned int)stats.lora_rx_count, (unsigned int)stats.lora_tx_count);
    send_template_chunk(req, &cursor, end, "%LORA_RX_TX%", val_buf, false);

    snprintf(val_buf, sizeof(val_buf), "%u", (unsigned int)stats.lora_crc_err_count);
    send_template_chunk(req, &cursor, end, "%LORA_CRC%", val_buf, false);

    snprintf(val_buf, sizeof(val_buf), "%u", (unsigned int)stats.lora_tx_timeout_count);
    send_template_chunk(req, &cursor, end, "%LORA_TIMEOUT%", val_buf, false);

    snprintf(val_buf, sizeof(val_buf), "%u", (unsigned int)stats.lora_init_fail_count);
    send_template_chunk(req, &cursor, end, "%LORA_INIT_FAIL%", val_buf, false);

    // --- LoRa Config Tab (FREQ / POWER second occurrences) ---
    send_template_chunk(req, &cursor, end, "%FREQ%", freq_buf, false);

    snprintf(val_buf, sizeof(val_buf), "%d", lora_cfg.power_dbm);
    send_template_chunk(req, &cursor, end, "%POWER%", val_buf, false);

    if (send_until_token(req, &cursor, end, "%SF_OPTIONS%")) {
        for (int sf = 7; sf <= 12; sf++) {
            snprintf(val_buf, sizeof(val_buf), "<option value=\"%d\" %s>SF%d</option>",
                     sf, (lora_cfg.sf == sf) ? "selected" : "", sf);
            httpd_resp_send_chunk(req, val_buf, HTTPD_RESP_USE_STRLEN);
        }
    }

    if (send_until_token(req, &cursor, end, "%BW_OPTIONS%")) {
        static const char *const bw_labels[] = {
            "7.8 kHz", "10.4 kHz", "15.6 kHz", "20.8 kHz", "31.25 kHz",
            "41.7 kHz", "62.5 kHz", "125 kHz", "250 kHz", "500 kHz"
        };
        for (int i = 0; i < 10; i++) {
            snprintf(val_buf, sizeof(val_buf), "<option value=\"%d\" %s>%s</option>",
                     i, ((int)lora_cfg.bw == i) ? "selected" : "", bw_labels[i]);
            httpd_resp_send_chunk(req, val_buf, HTTPD_RESP_USE_STRLEN);
        }
    }

    if (send_until_token(req, &cursor, end, "%CR_OPTIONS%")) {
        static const char *const cr_labels[] = { "4/5", "4/6", "4/7", "4/8" };
        for (int i = 0; i < 4; i++) {
            snprintf(val_buf, sizeof(val_buf), "<option value=\"%d\" %s>%s</option>",
                     i + 1, ((int)lora_cfg.cr == i + 1) ? "selected" : "", cr_labels[i]);
            httpd_resp_send_chunk(req, val_buf, HTTPD_RESP_USE_STRLEN);
        }
    }

    snprintf(val_buf, sizeof(val_buf), "%u", lora_cfg.preamble_length);
    send_template_chunk(req, &cursor, end, "%PREAMBLE%", val_buf, false);

    snprintf(val_buf, sizeof(val_buf),
             "<option value=\"1\" %s>Enabled</option>"
             "<option value=\"0\" %s>Disabled</option>",
             (lora_cfg.crc_on) ? "selected" : "",
             (!lora_cfg.crc_on) ? "selected" : "");
    send_template_chunk(req, &cursor, end, "%CRC_OPTIONS%", val_buf, false);

    // --- MQTT Config Tab ---
    send_template_chunk(req, &cursor, end, "%BROKER%", mqtt_cfg.broker, true);

    snprintf(val_buf, sizeof(val_buf), "%u", mqtt_cfg.port);
    send_template_chunk(req, &cursor, end, "%PORT%", val_buf, false);

    send_template_chunk(req, &cursor, end, "%CLIENT_ID%", mqtt_cfg.client_id, true);
    send_template_chunk(req, &cursor, end, "%GATEWAY_ID%", mqtt_cfg.gateway_id[0] ? mqtt_cfg.gateway_id : "01", true);
    send_template_chunk(req, &cursor, end, "%USERNAME%", mqtt_cfg.username, true);
    send_template_chunk(req, &cursor, end, "%PASSWORD%", mqtt_cfg.password, true);
    send_template_chunk(req, &cursor, end, "%TOPIC_PREFIX%", mqtt_cfg.topic_prefix, true);

    snprintf(val_buf, sizeof(val_buf), "%s/%s", mqtt_cfg.topic_prefix, mqtt_cfg.gateway_id);
    send_template_chunk(req, &cursor, end, "%BASE_TOPIC%", val_buf, true);

    send_template_chunk(req, &cursor, end, "%PAYLOAD_FORMAT_OPTIONS%",
        mqtt_cfg.payload_format == PAYLOAD_FORMAT_BASE64
            ? "<option value=\"hex\">Hex</option><option value=\"base64\" selected>Base64</option>"
            : "<option value=\"hex\" selected>Hex</option><option value=\"base64\">Base64</option>", false);

    send_template_chunk(req, &cursor, end, "%HA_CHECKED%", mqtt_cfg.ha_discovery ? "checked" : "", false);

    // Save is always available (it applies immediately and reconnects); Disconnect is
    // added while connected. Previously a connected client showed only Disconnect, so
    // settings could not be changed without disconnecting first.
    send_template_chunk(req, &cursor, end, "%MQTT_BUTTON%", mqtt_cfg.connected
        ? "<button type=\"submit\" class=\"submit-btn\">Save &amp; Reconnect</button>"
          "<button type=\"submit\" class=\"submit-btn\" style=\"background:#e74c3c;\" formaction=\"/disconnect_mqtt\">Disconnect MQTT</button>"
        : "<button type=\"submit\" class=\"submit-btn\">Save &amp; Connect</button>", false);

    // --- Wi-Fi Config Tab ---
    send_template_chunk(req, &cursor, end, "%SSID%", wifi_cfg.sta_ssid, true);
    send_template_chunk(req, &cursor, end, "%PASSWORD%", wifi_cfg.sta_password, true);

    send_template_chunk(req, &cursor, end, "%WIFI_BUTTON%", wifi_cfg.sta_connected
        ? "<button type=\"submit\" class=\"submit-btn\">Save &amp; Reconnect</button>"
          "<button type=\"submit\" class=\"submit-btn\" style=\"background:#e74c3c;\" formaction=\"/disconnect_wifi\">Disconnect Wi-Fi</button>"
        : "<button type=\"submit\" class=\"submit-btn\">Connect Wi-Fi</button>", false);

    // --- System Logs ---
    // Streamed entry by entry (escaped): avoids a 6.4 KB heap allocation, and the
    // previous strcat into exactly LOG_MAX_ENTRIES * LOG_ENTRY_LEN bytes overflowed by
    // one byte (the terminator) when every entry was full length.
    if (send_until_token(req, &cursor, end, "%LOGS%")) {
        bool empty = true;
        char entry[LOG_ENTRY_LEN];
        for (int i = 0; i < LOG_MAX_ENTRIES; i++) {
            if (app_log_copy(i, entry, sizeof(entry))) {
                send_escaped(req, entry);
                httpd_resp_send_chunk(req, "\n", 1);
                empty = false;
            }
        }
        if (empty) {
            httpd_resp_send_chunk(req, "System initialized.", HTTPD_RESP_USE_STRLEN);
        }
    }

    // Flush remaining HTML tail
    if (cursor < end) {
        send_raw(req, cursor, end - cursor);
    }

    httpd_resp_send_chunk(req, NULL, 0);

    track_stack();
    return ESP_OK;
}

/* -------------------------------------------------------------------------- */
/*                               Form Parsers                                 */
/* -------------------------------------------------------------------------- */

/*
 * Read the entire request body. A single httpd_req_recv() returns only what is in the
 * socket so far, and the old fixed 256-byte buffer could not hold a full MQTT form, so
 * trailing fields (topic prefix, password) were silently dropped or truncated.
 * Returns a malloc'd NUL-terminated buffer or NULL.
 */
static char *read_body(httpd_req_t *req) {
    size_t total = req->content_len;
    if (total == 0 || total > FORM_BODY_MAX) {
        return NULL;
    }
    char *buf = malloc(total + 1);
    if (!buf) {
        return NULL;
    }
    size_t received = 0;
    int timeouts = 0;
    while (received < total) {
        int r = httpd_req_recv(req, buf + received, total - received);
        // Bounded retries: a client that stalls mid-body must not hold the single
        // httpd task forever.
        if (r == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 3) {
            continue;
        }
        if (r <= 0) {
            free(buf);
            return NULL;
        }
        received += r;
    }
    buf[total] = '\0';
    return buf;
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

typedef enum { FORM_MISSING = 0, FORM_OK, FORM_TOO_LONG } form_result_t;

/*
 * Find key in an application/x-www-form-urlencoded body and URL-decode its value.
 * The key must match a whole field name (at the start or after '&'), so e.g. "cr" never
 * matches inside "crc" or inside an encoded value.
 */
static form_result_t form_get(const char *body, const char *key, char *out, size_t out_len) {
    size_t klen = strlen(key);
    const char *p = body;
    while (p && *p) {
        if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
            const char *v = p + klen + 1;
            size_t j = 0;
            while (*v && *v != '&') {
                char c;
                if (*v == '%' && hex_val(v[1]) >= 0 && hex_val(v[2]) >= 0) {
                    c = (char)((hex_val(v[1]) << 4) | hex_val(v[2]));
                    v += 3;
                } else if (*v == '+') {
                    c = ' ';
                    v++;
                } else {
                    c = *v++;
                }
                if (j + 1 >= out_len) {
                    out[0] = '\0';
                    return FORM_TOO_LONG;
                }
                out[j++] = c;
            }
            out[j] = '\0';
            return FORM_OK;
        }
        p = strchr(p, '&');
        if (p) p++;
    }
    return FORM_MISSING;
}

/* Parse a whole decimal integer in [min,max]. */
static bool form_get_int(const char *body, const char *key, long min, long max, long *out) {
    char val[16];
    if (form_get(body, key, val, sizeof(val)) != FORM_OK || val[0] == '\0') {
        return false;
    }
    char *endp;
    long v = strtol(val, &endp, 10);
    if (*endp != '\0' || v < min || v > max) {
        return false;
    }
    *out = v;
    return true;
}

/* Parse "868.1" style MHz into Hz without floating point. */
static bool parse_mhz(const char *s, uint32_t *hz_out) {
    uint32_t mhz = 0, frac = 0, scale = 1000000;
    int int_digits = 0;
    while (isdigit((unsigned char)*s)) {
        if (++int_digits > 4) return false;
        mhz = mhz * 10 + (*s++ - '0');
    }
    if (int_digits == 0) return false;
    if (*s == '.') {
        s++;
        while (isdigit((unsigned char)*s)) {
            if (scale == 1) return false; // more than 1 Hz resolution requested
            scale /= 10;
            frac += (*s++ - '0') * scale;
        }
    }
    if (*s != '\0') return false;
    if (mhz < 137 || mhz > 1020) return false; // SX1276/77/78 synthesizer range
    *hz_out = mhz * 1000000UL + frac;
    return true;
}

static esp_err_t save_led_handler(httpd_req_t *req) {
    char *body = read_body(req);
    if (!body) return send_bad_request(req, "Invalid request body");

    led_config_t cfg;
    config_get_led(&cfg);

    // A field that is present but invalid is an error; a missing field keeps its value.
    const char *err = NULL;
    char val[16];
    long v;
    if (form_get(body, "mode", val, sizeof(val)) != FORM_MISSING) {
        if (form_get_int(body, "mode", LED_MODE_OFF, LED_MODE_RAINBOW, &v)) cfg.mode = (led_mode_t)v;
        else err = "Invalid LED mode";
    }

    // Browsers send the color picker value URL-encoded ("%23rrggbb"); form_get decodes it.
    char color[16];
    form_result_t cres = form_get(body, "color", color, sizeof(color));
    if (!err && cres != FORM_MISSING) {
        const char *hex = (color[0] == '#') ? color + 1 : color;
        unsigned int red, green, blue;
        if (cres == FORM_OK && strlen(hex) == 6 && strspn(hex, "0123456789abcdefABCDEF") == 6 &&
            sscanf(hex, "%2x%2x%2x", &red, &green, &blue) == 3) {
            cfg.r = (uint8_t)red;
            cfg.g = (uint8_t)green;
            cfg.b = (uint8_t)blue;
        } else {
            err = "Color must be #RRGGBB";
        }
    }

    if (!err && form_get(body, "brightness", val, sizeof(val)) != FORM_MISSING) {
        if (form_get_int(body, "brightness", 0, 31, &v)) cfg.brightness = (uint8_t)v;
        else err = "Brightness must be 0-31";
    }
    free(body);

    if (err) {
        return send_bad_request(req, err);
    }

    config_set_led(&cfg);

    LOGI(TAG, "LED settings updated via Webserver (mode: %d, RGB: %d,%d,%d, brightness %d)",
         cfg.mode, cfg.r, cfg.g, cfg.b, cfg.brightness);

    return send_redirect(req, "/");
}

static esp_err_t save_lora_handler(httpd_req_t *req) {
    char *body = read_body(req);
    if (!body) return send_bad_request(req, "Invalid request body");

    lora_config_t cfg;
    config_get_lora(&cfg);

    const char *err = NULL;
    char val[16];
    long v;

    if (form_get(body, "frequency", val, sizeof(val)) == FORM_OK && val[0]) {
        if (!parse_mhz(val, &cfg.frequency_hz)) err = "Frequency must be 137-1020 MHz";
    }
    if (!err && form_get(body, "power", val, sizeof(val)) == FORM_OK && val[0]) {
        if (form_get_int(body, "power", 2, 20, &v)) cfg.power_dbm = (int8_t)v;
        else err = "Power must be 2-20 dBm";
    }
    // SF6 needs implicit header mode and different detection settings; not supported.
    if (!err && form_get(body, "sf", val, sizeof(val)) == FORM_OK) {
        if (form_get_int(body, "sf", 7, 12, &v)) cfg.sf = (lora_sf_t)v;
        else err = "Spreading factor must be 7-12";
    }
    if (!err && form_get(body, "bw", val, sizeof(val)) == FORM_OK) {
        if (form_get_int(body, "bw", 0, 9, &v)) cfg.bw = (lora_bw_t)v;
        else err = "Invalid bandwidth";
    }
    if (!err && form_get(body, "cr", val, sizeof(val)) == FORM_OK) {
        if (form_get_int(body, "cr", 1, 4, &v)) cfg.cr = (lora_cr_t)v;
        else err = "Invalid coding rate";
    }
    if (!err && form_get(body, "preamble", val, sizeof(val)) == FORM_OK && val[0]) {
        if (form_get_int(body, "preamble", 6, 65535, &v)) cfg.preamble_length = (uint16_t)v;
        else err = "Preamble must be 6-65535";
    }
    if (!err && form_get(body, "crc", val, sizeof(val)) == FORM_OK) {
        cfg.crc_on = (strcmp(val, "1") == 0);
    }
    free(body);

    if (err) return send_bad_request(req, err);

    config_set_lora(&cfg); // the LoRa task picks this up and reconfigures the radio

    LOGI(TAG, "LoRa settings updated");

    return send_redirect(req, "/");
}

static esp_err_t save_mqtt_handler(httpd_req_t *req) {
    char *body = read_body(req);
    if (!body) return send_bad_request(req, "Invalid request body");

    mqtt_config_t cfg;
    config_get_mqtt(&cfg);

    struct { const char *key; char *dst; size_t size; } fields[] = {
        { "broker",       cfg.broker,       sizeof(cfg.broker) },
        { "client_id",    cfg.client_id,    sizeof(cfg.client_id) },
        { "gateway_id",   cfg.gateway_id,   sizeof(cfg.gateway_id) },
        { "username",     cfg.username,     sizeof(cfg.username) },
        { "password",     cfg.password,     sizeof(cfg.password) },
        { "topic_prefix", cfg.topic_prefix, sizeof(cfg.topic_prefix) },
    };
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
        if (form_get(body, fields[i].key, fields[i].dst, fields[i].size) == FORM_TOO_LONG) {
            free(body);
            return send_bad_request(req, "A field value is too long");
        }
    }

    char val[16];
    long port;
    if (form_get(body, "port", val, sizeof(val)) == FORM_OK && val[0]) {
        if (!form_get_int(body, "port", 1, 65535, &port)) {
            free(body);
            return send_bad_request(req, "Port must be 1-65535");
        }
        cfg.port = (uint16_t)port;
    }

    // Checkboxes are followed by a hidden "0" input, so the first value wins.
    if (form_get(body, "ha_discovery", val, sizeof(val)) == FORM_OK) cfg.ha_discovery = (strcmp(val, "1") == 0);
    if (form_get(body, "payload_format", val, sizeof(val)) == FORM_OK) {
        cfg.payload_format = (strcmp(val, "base64") == 0) ? PAYLOAD_FORMAT_BASE64 : PAYLOAD_FORMAT_HEX;
    }

    free(body);

    const char *err = config_validate_mqtt(&cfg);
    if (err) {
        return send_bad_request(req, err);
    }

    config_set_mqtt(&cfg);
    mqtt_client_request_reconnect(); // apply now, even if currently connected

    LOGI(TAG, "MQTT settings updated");

    return send_redirect(req, "/");
}

static esp_err_t save_wifi_handler(httpd_req_t *req) {
    char *body = read_body(req);
    if (!body) return send_bad_request(req, "Invalid request body");

    wifi_config_state_t cfg;
    config_get_wifi(&cfg);

    if (form_get(body, "ssid", cfg.sta_ssid, sizeof(cfg.sta_ssid)) == FORM_TOO_LONG ||
        form_get(body, "password", cfg.sta_password, sizeof(cfg.sta_password)) == FORM_TOO_LONG) {
        free(body);
        return send_bad_request(req, "SSID or password too long");
    }
    free(body);

    config_set_wifi(&cfg);
    wifi_apply_sta_config();

    return send_redirect(req, "/");
}

void wifi_apply_sta_config(void) {
    wifi_config_state_t cfg;
    config_get_wifi(&cfg);

    wifi_config_t sta_config;
    memset(&sta_config, 0, sizeof(wifi_config_t));
    snprintf((char*)sta_config.sta.ssid, sizeof(sta_config.sta.ssid), "%s", cfg.sta_ssid);
    snprintf((char*)sta_config.sta.password, sizeof(sta_config.sta.password), "%s", cfg.sta_password);
    // No authmode threshold: forcing WPA2 here (but not at boot) rejected open and WPA
    // networks only when configured through the web UI.
    sta_config.sta.pmf_cfg.capable = true;
    sta_config.sta.pmf_cfg.required = false;

    esp_wifi_set_config(WIFI_IF_STA, &sta_config);

    if (cfg.sta_ssid[0] == '\0') {
        s_sta_user_disconnected = true;
        esp_wifi_disconnect();
        LOGI(TAG, "Wi-Fi station SSID cleared");
    } else {
        s_sta_user_disconnected = false;
        if (cfg.sta_connected) {
            // The disconnect event handler reconnects using the new config.
            esp_wifi_disconnect();
        } else {
            esp_wifi_connect();
        }
        LOGI(TAG, "Wi-Fi station connecting to: %s", cfg.sta_ssid);
    }
}

static esp_err_t disconnect_wifi_handler(httpd_req_t *req) {
    // Without this flag the disconnect event handler immediately reconnected.
    s_sta_user_disconnected = true;
    esp_wifi_disconnect();
    config_set_wifi_status(false, NULL);

    LOGI(TAG, "Wi-Fi station disconnected by user");

    return send_redirect(req, "/");
}

static esp_err_t disconnect_mqtt_handler(httpd_req_t *req) {
    // Actually stop the client; previously only the displayed flag was cleared.
    mqtt_client_request_disconnect();
    config_set_mqtt_connected(false);

    LOGI(TAG, "MQTT disconnected by user");

    return send_redirect(req, "/");
}

/* -------------------------------------------------------------------------- */
/*                         JSON API (used by the page's JS)                   */
/* -------------------------------------------------------------------------- */

static void track_stack(void) {
    UBaseType_t free_now = uxTaskGetStackHighWaterMark(NULL);
    if (s_httpd_stack_free == 0 || free_now < s_httpd_stack_free) {
        s_httpd_stack_free = free_now;
    }
}

static esp_err_t send_json(httpd_req_t *req, jw_t *w) {
    const char *out = jw_result(w);
    track_stack();
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    if (!out) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_send(req, "{}", 2);
    }
    return httpd_resp_send(req, out, strlen(out));
}

static void hex_encode(const uint8_t *in, size_t n, char *out) {
    static const char digits[] = "0123456789ABCDEF";
    for (size_t i = 0; i < n; i++) {
        out[2 * i] = digits[in[i] >> 4];
        out[2 * i + 1] = digits[in[i] & 0x0F];
    }
    out[2 * n] = '\0';
}

#define STATUS_JSON_MAX 3072

/* GET /api/status: everything the page refreshes without reloading. */
static esp_err_t api_status_handler(httpd_req_t *req) {
    char *buf = malloc(STATUS_JSON_MAX);
    gateway_rx_rec_t *rx = malloc(sizeof(gateway_rx_rec_t) * GATEWAY_RX_HISTORY);
    if (!buf || !rx) {
        free(buf);
        free(rx);
        httpd_resp_set_status(req, "503 Service Unavailable");
        return httpd_resp_send(req, "out of memory", HTTPD_RESP_USE_STRLEN);
    }

    lora_config_t lora;
    mqtt_config_t mq;
    wifi_config_state_t wifi;
    gateway_stats_t st;
    gateway_tx_result_t last_tx;
    config_get_lora(&lora);
    config_get_mqtt(&mq);
    config_get_wifi(&wifi);
    config_get_stats(&st);
    gateway_last_tx(&last_tx);
    size_t nrx = gateway_rx_history(rx, GATEWAY_RX_HISTORY);

    jw_t w;
    jw_init(&w, buf, STATUS_JSON_MAX);
    jw_obj_begin(&w, NULL);
    jw_uint(&w, "uptime", (unsigned long)(esp_timer_get_time() / 1000000ULL));
    char iso[32];
    if (time_iso8601(iso, sizeof(iso))) jw_str(&w, "time", iso);
    else jw_null(&w, "time");
    jw_uint(&w, "heap", esp_get_free_heap_size());
    jw_uint(&w, "heap_min", esp_get_minimum_free_heap_size());
    jw_str(&w, "fw", esp_ota_get_app_description()->version);
    jw_str(&w, "mac", config_mac_str());

    jw_obj_begin(&w, "wifi");
    jw_bool(&w, "connected", wifi.sta_connected);
    jw_str(&w, "ssid", wifi.sta_ssid);
    jw_str(&w, "ip", wifi.sta_connected ? wifi.ip_addr : "");
    wifi_ap_record_t ap;
    if (wifi.sta_connected && esp_wifi_sta_get_ap_info(&ap) == ESP_OK) jw_int(&w, "rssi", ap.rssi);
    else jw_null(&w, "rssi");
    jw_bool(&w, "setup_ap", s_ap_on);
    jw_obj_end(&w);

    char base[96];
    snprintf(base, sizeof(base), "%s/%s", mq.topic_prefix, mq.gateway_id);
    jw_obj_begin(&w, "mqtt");
    jw_bool(&w, "connected", mq.connected);
    jw_str(&w, "base", base);
    jw_obj_end(&w);

    jw_obj_begin(&w, "radio");
    jw_uint(&w, "freq_hz", lora.frequency_hz);
    jw_uint(&w, "sf", lora.sf);
    jw_uint(&w, "bw", lora.bw);
    jw_uint(&w, "cr", lora.cr);
    jw_int(&w, "power", lora.power_dbm);
    jw_uint(&w, "preamble", lora.preamble_length);
    jw_bool(&w, "crc", lora.crc_on);
    jw_obj_end(&w);

    jw_obj_begin(&w, "stats");
    jw_uint(&w, "rx", st.lora_rx_count);
    jw_uint(&w, "tx", st.lora_tx_count);
    jw_uint(&w, "crc_err", st.lora_crc_err_count);
    jw_uint(&w, "tx_timeout", st.lora_tx_timeout_count);
    jw_uint(&w, "init_fail", st.lora_init_fail_count);
    jw_uint(&w, "radio_reset", st.lora_radio_reset_count);
    jw_uint(&w, "mqtt_pub", st.mqtt_pub_count);
    jw_obj_end(&w);

    jw_obj_begin(&w, "stack_free");
    jw_uint(&w, "lora", gateway_stack_free());
    jw_uint(&w, "httpd", s_httpd_stack_free);
    jw_obj_end(&w);

    if (last_tx.valid) {
        jw_obj_begin(&w, "last_tx");
        jw_str(&w, "id", last_tx.id);
        jw_bool(&w, "ok", last_tx.ok);
        jw_uint(&w, "airtime_ms", last_tx.airtime_ms);
        jw_uint(&w, "uptime", last_tx.uptime_s);
        jw_obj_end(&w);
    } else {
        jw_null(&w, "last_tx");
    }

    jw_arr_begin(&w, "rx");
    char hex[GATEWAY_RX_SNIP * 2 + 1];
    for (size_t i = 0; i < nrx; i++) {
        size_t n = rx[i].len < GATEWAY_RX_SNIP ? rx[i].len : GATEWAY_RX_SNIP;
        hex_encode(rx[i].data, n, hex);
        jw_obj_begin(&w, NULL);
        jw_uint(&w, "seq", rx[i].seq);
        jw_uint(&w, "uptime", rx[i].uptime_s);
        jw_int(&w, "rssi", rx[i].rssi);
        jw_int(&w, "snr", rx[i].snr);
        jw_uint(&w, "len", rx[i].len);
        jw_str(&w, "hex", hex);
        jw_obj_end(&w);
    }
    jw_arr_end(&w);
    jw_obj_end(&w);

    esp_err_t r = send_json(req, &w);
    free(rx);
    free(buf);
    return r;
}

/* GET /api/logs: the log ring as plain text, oldest first (the page sets textContent). */
static esp_err_t api_logs_handler(httpd_req_t *req) {
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    char entry[LOG_ENTRY_LEN];
    for (int i = 0; i < LOG_MAX_ENTRIES; i++) {
        if (app_log_copy(i, entry, sizeof(entry))) {
            httpd_resp_send_chunk(req, entry, HTTPD_RESP_USE_STRLEN);
            httpd_resp_send_chunk(req, "\n", 1);
        }
    }
    track_stack();
    return httpd_resp_send_chunk(req, NULL, 0);
}

static bool hex_decode_str(const char *s, uint8_t *out, size_t cap, size_t *n_out) {
    size_t n = 0;
    while (*s) {
        if (isspace((unsigned char)*s)) { s++; continue; }
        int hi = hex_val(s[0]);
        int lo = (hi >= 0 && s[1]) ? hex_val(s[1]) : -1;
        if (lo < 0 || n >= cap) return false;
        out[n++] = (uint8_t)((hi << 4) | lo);
        s += 2;
    }
    *n_out = n;
    return true;
}

/*
 * POST /api/tx (form): payload=<hex>, optional freq (MHz), sf, bw, power override the
 * configured radio settings for this packet only. Returns {"id","airtime_ms"} at once;
 * the page polls /api/status until last_tx.id matches.
 */
static esp_err_t api_tx_handler(httpd_req_t *req) {
    static uint32_t s_web_tx_seq = 0;

    char *body = read_body(req);
    if (!body) return send_bad_request(req, "Invalid request body");

    gateway_tx_req_t *tx = calloc(1, sizeof(*tx));
    char *hex = malloc(2 * 255 + 64);   // room for whitespace between bytes
    const char *err = NULL;
    if (!tx || !hex) {
        err = "Out of memory";
    }

    if (!err) {
        size_t n = 0;
        form_result_t fr = form_get(body, "payload", hex, 2 * 255 + 64);
        if (fr == FORM_TOO_LONG || (fr == FORM_OK && !hex_decode_str(hex, tx->data, sizeof(tx->data), &n))) {
            err = "Payload must be hex, at most 255 bytes";
        } else if (n == 0) {
            err = "Payload is empty";
        }
        tx->len = (uint8_t)n;
    }

    lora_config_t radio;
    config_get_lora(&radio);
    bool override = false;
    char val[16];
    long v;
    if (!err && form_get(body, "freq", val, sizeof(val)) == FORM_OK && val[0]) {
        if (parse_mhz(val, &radio.frequency_hz)) override = true;
        else err = "Frequency must be 137-1020 MHz";
    }
    if (!err && form_get(body, "sf", val, sizeof(val)) == FORM_OK && val[0]) {
        if (form_get_int(body, "sf", 7, 12, &v)) { radio.sf = (lora_sf_t)v; override = true; }
        else err = "Spreading factor must be 7-12";
    }
    if (!err && form_get(body, "bw", val, sizeof(val)) == FORM_OK && val[0]) {
        if (form_get_int(body, "bw", 0, 9, &v)) { radio.bw = (lora_bw_t)v; override = true; }
        else err = "Invalid bandwidth";
    }
    if (!err && form_get(body, "power", val, sizeof(val)) == FORM_OK && val[0]) {
        if (form_get_int(body, "power", 2, 20, &v)) { radio.power_dbm = (int8_t)v; override = true; }
        else err = "Power must be 2-20 dBm";
    }
    free(body);

    if (!err && override) {
        err = config_validate_lora(&radio);
        tx->has_radio = true;
        tx->radio = radio;
    }

    char id[16];
    snprintf(id, sizeof(id), "web-%lu", (unsigned long)++s_web_tx_seq);
    uint32_t airtime = 0;
    if (!err) {
        snprintf(tx->id, sizeof(tx->id), "%s", id);
        airtime = lora_airtime_ms(&radio, tx->len);
        if (!gateway_submit_tx(tx)) err = "Radio not ready or TX queue full";
    }
    free(hex);
    free(tx);
    if (err) return send_bad_request(req, err);

    char buf[96];
    jw_t w;
    jw_init(&w, buf, sizeof(buf));
    jw_obj_begin(&w, NULL);
    jw_str(&w, "id", id);
    jw_uint(&w, "airtime_ms", airtime);
    jw_obj_end(&w);
    return send_json(req, &w);
}

/* GET /api/scan: nearby access points (blocks the httpd task for ~2 s). */
#define SCAN_MAX_APS 15
static esp_err_t api_scan_handler(httpd_req_t *req) {
    // Allocate first: the SDK's result list is only freed by get_ap_records().
    wifi_ap_record_t *aps = malloc(sizeof(wifi_ap_record_t) * SCAN_MAX_APS);
    char *buf = malloc(1536);
    const char *err = (!aps || !buf) ? "Out of memory" : NULL;
    uint16_t n = SCAN_MAX_APS;
    if (!err) {
        wifi_scan_config_t sc = { .show_hidden = false };
        esp_err_t e = esp_wifi_scan_start(&sc, true);
        if (e != ESP_OK) {
            LOGW(TAG, "Wi-Fi scan failed: %s", esp_err_to_name(e));
            err = "Wi-Fi is busy (connecting?), try again";
        } else if (esp_wifi_scan_get_ap_records(&n, aps) != ESP_OK) {
            err = "Scan failed";
        }
    }
    if (err) {
        free(aps);
        free(buf);
        httpd_resp_set_status(req, "503 Service Unavailable");
        httpd_resp_set_type(req, "text/plain");
        return httpd_resp_send(req, err, HTTPD_RESP_USE_STRLEN);
    }

    jw_t w;
    jw_init(&w, buf, 1536);
    jw_arr_begin(&w, NULL);
    for (uint16_t i = 0; i < n; i++) {
        if (aps[i].ssid[0] == '\0') continue;
        jw_obj_begin(&w, NULL);
        jw_strn(&w, "ssid", (const char *)aps[i].ssid, strnlen((const char *)aps[i].ssid, sizeof(aps[i].ssid)));
        jw_int(&w, "rssi", aps[i].rssi);
        jw_uint(&w, "ch", aps[i].primary);
        jw_bool(&w, "secure", aps[i].authmode != WIFI_AUTH_OPEN);
        jw_obj_end(&w);
    }
    jw_arr_end(&w);
    esp_err_t r = send_json(req, &w);
    free(aps);
    free(buf);
    return r;
}

/* POST /api/reboot and /api/factory_reset (the latter requires confirm=1). */
static esp_err_t api_reboot_handler(httpd_req_t *req) {
    LOGI(TAG, "Reboot requested from the web UI");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, "{\"ok\":true}", HTTPD_RESP_USE_STRLEN);
    vTaskDelay(pdMS_TO_TICKS(500)); // let the response go out
    esp_restart();
    return ESP_OK;
}

static esp_err_t api_factory_reset_handler(httpd_req_t *req) {
    char *body = read_body(req);
    char val[4] = "";
    bool confirmed = body && form_get(body, "confirm", val, sizeof(val)) == FORM_OK && strcmp(val, "1") == 0;
    free(body);
    if (!confirmed) return send_bad_request(req, "confirm=1 is required");

    LOGW(TAG, "Factory reset requested from the web UI");
    if (config_factory_reset() != ESP_OK) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_send(req, "erase failed", HTTPD_RESP_USE_STRLEN);
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, "{\"ok\":true}", HTTPD_RESP_USE_STRLEN);
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_restart();
    return ESP_OK;
}

/* -------------------------------------------------------------------------- */
/*                               Initialization                               */
/* -------------------------------------------------------------------------- */

void wifi_init_apsta(void) {
    tcpip_adapter_init();
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(tcpip_adapter_set_default_wifi_handlers());

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(SETUP_AP_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL));

    wifi_config_t ap_config;
    memset(&ap_config, 0, sizeof(wifi_config_t));
    snprintf((char*)ap_config.ap.ssid, sizeof(ap_config.ap.ssid), "ESP8266-Gateway-Config");
    ap_config.ap.ssid_len = strlen((char*)ap_config.ap.ssid);
    ap_config.ap.channel = 1;
    snprintf((char*)ap_config.ap.password, sizeof(ap_config.ap.password), "12345678");
    ap_config.ap.max_connection = 4;
    ap_config.ap.authmode = WIFI_AUTH_WPA2_PSK;

    wifi_config_state_t sta_cfg;
    config_get_wifi(&sta_cfg);
    wifi_config_t sta_config;
    memset(&sta_config, 0, sizeof(wifi_config_t));
    if (sta_cfg.sta_ssid[0] != '\0') {
        snprintf((char*)sta_config.sta.ssid, sizeof(sta_config.sta.ssid), "%s", sta_cfg.sta_ssid);
        snprintf((char*)sta_config.sta.password, sizeof(sta_config.sta.password), "%s", sta_cfg.sta_password);
    }

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_config));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    static esp_timer_handle_t s_setup_ap_timer;
    const esp_timer_create_args_t timer_args = { .callback = setup_ap_timer_cb, .name = "setup_ap" };
    if (esp_timer_create(&timer_args, &s_setup_ap_timer) != ESP_OK ||
        esp_timer_start_once(s_setup_ap_timer, (uint64_t)SETUP_AP_WINDOW_MS * 1000ULL) != ESP_OK) {
        LOGW(TAG, "Setup access point timer failed; the access point stays on");
    }

    LOGI(TAG, "Wi-Fi APSTA initialized. AP SSID: %s (on for at least %d min)",
         ap_config.ap.ssid, SETUP_AP_WINDOW_MS / 60000);
    if (sta_cfg.sta_ssid[0] != '\0') {
        LOGI(TAG, "Station will connect to: %s", sta_cfg.sta_ssid);
    }
}

httpd_handle_t start_webserver(void) {
    httpd_handle_t server = NULL;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    // Measured with webserver_stack_free() (reported in MQTT stats); 8 KB was oversized
    // on a device that runs with ~15 KB of free heap.
    config.stack_size = 6144;
    config.max_open_sockets = 4;
    config.lru_purge_enable = true;  // drop the oldest idle connection instead of refusing
    config.max_uri_handlers = 16;     // default 8 is fewer than the handlers below

    if (httpd_start(&server, &config) == ESP_OK) {
        httpd_uri_t root_uri = { .uri = "/", .method = HTTP_GET, .handler = root_get_handler };
        httpd_register_uri_handler(server, &root_uri);

        httpd_uri_t led_uri = { .uri = "/save_led", .method = HTTP_POST, .handler = save_led_handler };
        httpd_register_uri_handler(server, &led_uri);

        httpd_uri_t lora_uri = { .uri = "/save_lora", .method = HTTP_POST, .handler = save_lora_handler };
        httpd_register_uri_handler(server, &lora_uri);

        httpd_uri_t mqtt_uri = { .uri = "/save_mqtt", .method = HTTP_POST, .handler = save_mqtt_handler };
        httpd_register_uri_handler(server, &mqtt_uri);

        httpd_uri_t wifi_uri = { .uri = "/save_wifi", .method = HTTP_POST, .handler = save_wifi_handler };
        httpd_register_uri_handler(server, &wifi_uri);

        httpd_uri_t disconnect_wifi_uri = { .uri = "/disconnect_wifi", .method = HTTP_POST, .handler = disconnect_wifi_handler };
        httpd_register_uri_handler(server, &disconnect_wifi_uri);

        httpd_uri_t disconnect_mqtt_uri = { .uri = "/disconnect_mqtt", .method = HTTP_POST, .handler = disconnect_mqtt_handler };
        httpd_register_uri_handler(server, &disconnect_mqtt_uri);

        static const httpd_uri_t api[] = {
            { .uri = "/api/status",        .method = HTTP_GET,  .handler = api_status_handler },
            { .uri = "/api/logs",          .method = HTTP_GET,  .handler = api_logs_handler },
            { .uri = "/api/tx",            .method = HTTP_POST, .handler = api_tx_handler },
            { .uri = "/api/scan",          .method = HTTP_GET,  .handler = api_scan_handler },
            { .uri = "/api/reboot",        .method = HTTP_POST, .handler = api_reboot_handler },
            { .uri = "/api/factory_reset", .method = HTTP_POST, .handler = api_factory_reset_handler },
        };
        for (size_t i = 0; i < sizeof(api) / sizeof(api[0]); i++) {
            httpd_register_uri_handler(server, &api[i]);
        }

        LOGI(TAG, "Webserver started.");
        return server;
    }
    return NULL;
}

void stop_webserver(httpd_handle_t server) {
    if (server) {
        httpd_stop(server);
    }
}

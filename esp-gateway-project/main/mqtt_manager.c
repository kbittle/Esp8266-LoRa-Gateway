#include "mqtt_manager.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_ota_ops.h"
#include "mqtt_client.h"
#include "esp_timer.h"
#include "cJSON.h"
#include "mbedtls/base64.h"
#include "configuration.h"
#include "gateway.h"
#include "jsonw.h"
#include "logger.h"
#include "lora.h"
#include "timeutil.h"
#include "webserver.h"

static const char *TAG = "mqtt_manager";

// g_mqtt_client and g_base_topic are only changed by mqtt_task while holding
// g_mqtt_mutex, and every publish holds the same mutex, so a publish can never use a
// destroyed client.
static esp_mqtt_client_handle_t g_mqtt_client = NULL;
static EventGroupHandle_t g_mqtt_event_group = NULL;
static volatile bool g_mqtt_connected = false;
static SemaphoreHandle_t g_mqtt_mutex = NULL;
static char g_base_topic[64] = "";

static char g_fw_version[33] = "";
static char g_fw_built[32] = "";

#define MQTT_STOP_BIT       BIT1
#define MQTT_RECONFIG_BIT   BIT2   // settings changed / user asked to connect
#define MQTT_DISCONNECT_BIT BIT3   // user asked to disconnect
#define MQTT_ONLINE_BIT     BIT4   // client connected: subscribe + announce from mqtt_task
#define MQTT_INBOX_BIT      BIT5   // incoming message queued
#define MQTT_LOG_BIT        BIT6   // log line queued
#define MQTT_ALL_BITS       (MQTT_STOP_BIT | MQTT_RECONFIG_BIT | MQTT_DISCONNECT_BIT | \
                             MQTT_ONLINE_BIT | MQTT_INBOX_BIT | MQTT_LOG_BIT)

// Incoming messages are handed from the esp-mqtt task to mqtt_task, which owns all
// processing. Handling them in the event handler could deadlock: mqtt_task holds
// g_mqtt_mutex while esp_mqtt_client_stop() waits for the esp-mqtt task to exit.
#define INBOX_DEPTH    8
#define INBOX_MAX_LEN  1024
typedef struct {
    char topic[112];
    int len;
    char data[];
} inbox_msg_t;
static QueueHandle_t g_inbox = NULL;
static inbox_msg_t *s_partial = NULL;  // message being reassembled (esp-mqtt task only)

#define LOG_DEPTH 8
#define STATS_INTERVAL_MS 30000
typedef struct {
    char level;
    char tag[16];
    char msg[104];
} log_entry_t;
static QueueHandle_t g_logq = NULL;

static inline void mqtt_lock(void) {
    if (g_mqtt_mutex) xSemaphoreTake(g_mqtt_mutex, portMAX_DELAY);
}

static inline void mqtt_unlock(void) {
    if (g_mqtt_mutex) xSemaphoreGive(g_mqtt_mutex);
}

static void set_connected(bool connected) {
    g_mqtt_connected = connected;
    config_set_mqtt_connected(connected); // RAM only, no flash write
}

bool mqtt_client_is_connected(void) {
    return g_mqtt_connected && g_mqtt_client != NULL;
}

/* -------------------------------------------------------------------------- */
/*                               Publish helpers                              */
/* -------------------------------------------------------------------------- */

static bool publish_abs(const char *topic, const char *data, int qos, bool retain) {
    bool ok = false;
    mqtt_lock();
    if (mqtt_client_is_connected()) {
        ok = esp_mqtt_client_publish(g_mqtt_client, topic, data, 0, qos, retain) >= 0;
    }
    mqtt_unlock();
    return ok;
}

/* Publish to <base>/<suffix>. */
static bool publish_sub(const char *suffix, const char *data, int qos, bool retain) {
    bool ok = false;
    mqtt_lock();
    if (mqtt_client_is_connected()) {
        char topic[128];
        snprintf(topic, sizeof(topic), "%s/%s", g_base_topic, suffix);
        ok = esp_mqtt_client_publish(g_mqtt_client, topic, data, 0, qos, retain) >= 0;
    }
    mqtt_unlock();
    return ok;
}

static void jw_time(jw_t *w) {
    char iso[32];
    if (time_iso8601(iso, sizeof(iso))) {
        jw_str(w, "time", iso);
    } else {
        jw_null(w, "time");
    }
}

static const char *led_mode_name(led_mode_t m) {
    switch (m) {
        case LED_MODE_OFF:   return "off";
        case LED_MODE_SOLID: return "solid";
        default:             return "rainbow";
    }
}

/* {"ok":..,"error":..,"id":..} on <base>/<suffix> */
static void publish_result(const char *suffix, bool ok, const char *error, const char *id) {
    char buf[256];
    jw_t w;
    jw_init(&w, buf, sizeof(buf));
    jw_obj_begin(&w, NULL);
    if (id) jw_str(&w, "id", id);
    jw_bool(&w, "ok", ok);
    if (error) jw_str(&w, "error", error);
    jw_time(&w);
    jw_obj_end(&w);
    const char *out = jw_result(&w);
    if (out) publish_sub(suffix, out, 1, false);
}

/* -------------------------------------------------------------------------- */
/*                        Retained state / config / LED                       */
/* -------------------------------------------------------------------------- */

static void publish_state(void) {
    const size_t cap = 512;
    char *buf = malloc(cap);
    if (!buf) return;

    wifi_config_state_t wifi;
    config_get_wifi(&wifi);

    jw_t w;
    jw_init(&w, buf, cap);
    jw_obj_begin(&w, NULL);
    jw_str(&w, "fw", g_fw_version);
    jw_str(&w, "built", g_fw_built);
    jw_str(&w, "mac", config_mac_str());
    jw_str(&w, "ip", wifi.ip_addr);
    jw_str(&w, "ssid", wifi.sta_ssid);
    wifi_ap_record_t ap;
    if (wifi.sta_connected && esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        jw_int(&w, "wifi_rssi", ap.rssi);
    } else {
        jw_null(&w, "wifi_rssi");
    }
    jw_int(&w, "reset_reason", (long)esp_reset_reason());
    jw_bool(&w, "time_synced", time_is_synced());
    jw_time(&w);
    jw_obj_end(&w);

    const char *out = jw_result(&w);
    if (out) publish_sub("state", out, 1, true);
    free(buf);
}

/* Full configuration, passwords omitted. */
static void publish_config(void) {
    const size_t cap = 900;
    char *buf = malloc(cap);
    if (!buf) return;

    lora_config_t lora;
    led_config_t led;
    mqtt_config_t mq;
    wifi_config_state_t wifi;
    config_get_lora(&lora);
    config_get_led(&led);
    config_get_mqtt(&mq);
    config_get_wifi(&wifi);

    jw_t w;
    jw_init(&w, buf, cap);
    jw_obj_begin(&w, NULL);

    jw_obj_begin(&w, "lora");
    jw_uint(&w, "freq_hz", lora.frequency_hz);
    jw_int(&w, "sf", lora.sf);
    jw_int(&w, "bw", lora.bw);
    jw_uint(&w, "bw_hz", lora_bw_hz(lora.bw));
    jw_int(&w, "cr", lora.cr);
    jw_int(&w, "power", lora.power_dbm);
    jw_uint(&w, "preamble", lora.preamble_length);
    jw_bool(&w, "crc", lora.crc_on);
    jw_obj_end(&w);

    jw_obj_begin(&w, "led");
    jw_str(&w, "mode", led_mode_name(led.mode));
    jw_uint(&w, "brightness", led.brightness);
    jw_uint(&w, "r", led.r);
    jw_uint(&w, "g", led.g);
    jw_uint(&w, "b", led.b);
    jw_obj_end(&w);

    jw_obj_begin(&w, "mqtt");
    jw_str(&w, "broker", mq.broker);
    jw_uint(&w, "port", mq.port);
    jw_str(&w, "client_id", mq.client_id);
    jw_str(&w, "gateway_id", mq.gateway_id);
    jw_str(&w, "username", mq.username);
    jw_str(&w, "topic_prefix", mq.topic_prefix);
    jw_bool(&w, "ha_discovery", mq.ha_discovery);
    jw_str(&w, "payload_format", mq.payload_format == PAYLOAD_FORMAT_BASE64 ? "base64" : "hex");
    jw_obj_end(&w);

    jw_obj_begin(&w, "wifi");
    jw_str(&w, "ssid", wifi.sta_ssid);
    jw_obj_end(&w);

    jw_obj_end(&w);

    const char *out = jw_result(&w);
    if (out) publish_sub("config", out, 1, true);
    else LOGW(TAG, "config JSON too large");
    free(buf);
}

/* LED state in the Home Assistant JSON light schema. */
static void publish_led_state(void) {
    led_config_t led;
    config_get_led(&led);

    char buf[192];
    jw_t w;
    jw_init(&w, buf, sizeof(buf));
    jw_obj_begin(&w, NULL);
    jw_str(&w, "state", led.mode == LED_MODE_OFF ? "OFF" : "ON");
    jw_uint(&w, "brightness", led.brightness);
    jw_str(&w, "color_mode", "rgb");
    jw_obj_begin(&w, "color");
    jw_uint(&w, "r", led.r);
    jw_uint(&w, "g", led.g);
    jw_uint(&w, "b", led.b);
    jw_obj_end(&w);
    if (led.mode != LED_MODE_OFF) jw_str(&w, "effect", led_mode_name(led.mode));
    jw_obj_end(&w);

    const char *out = jw_result(&w);
    if (out) publish_sub("led", out, 1, true);
}

/* -------------------------------------------------------------------------- */
/*                         Home Assistant MQTT discovery                      */
/* -------------------------------------------------------------------------- */

typedef struct {
    const char *obj;
    const char *name;
    const char *state;        // suffix under base
    const char *tpl;
    const char *unit;
    const char *dev_class;
    const char *state_class;
    const char *ent_cat;
} ha_sensor_t;

static const ha_sensor_t s_ha_sensors[] = {
    { "rssi",      "Last packet RSSI", "rx",    "{{ value_json.rssi }}",      "dBm", "signal_strength", "measurement",      NULL },
    { "snr",       "Last packet SNR",  "rx",    "{{ value_json.snr }}",       "dB",  NULL,              "measurement",      NULL },
    { "rx_count",  "Packets received", "stats", "{{ value_json.rx }}",        NULL,  NULL,              "total_increasing", NULL },
    { "tx_count",  "Packets sent",     "stats", "{{ value_json.tx }}",        NULL,  NULL,              "total_increasing", NULL },
    { "crc_err",   "CRC errors",       "stats", "{{ value_json.crc_err }}",   NULL,  NULL,              "total_increasing", "diagnostic" },
    { "heap",      "Free heap",        "stats", "{{ value_json.heap }}",      "B",   NULL,              "measurement",      "diagnostic" },
    { "uptime",    "Uptime",           "stats", "{{ value_json.uptime }}",    "s",   "duration",        "total_increasing", "diagnostic" },
    { "wifi_rssi", "Wi-Fi RSSI",       "stats", "{{ value_json.wifi_rssi }}", "dBm", "signal_strength", "measurement",      "diagnostic" },
};

/* Node id is MAC based so entities survive a gateway_id change. */
static void ha_node_id(char *out, size_t len) {
    snprintf(out, len, "lora_gw_%s", config_mac_suffix());
}

static void ha_common(jw_t *w, const char *node, const char *obj, const char *name) {
    char uid[48];
    char topic[96];
    snprintf(uid, sizeof(uid), "%s_%s", node, obj);
    jw_str(w, "name", name);
    jw_str(w, "unique_id", uid);
    snprintf(topic, sizeof(topic), "%s/status", g_base_topic);
    jw_str(w, "availability_topic", topic);

    mqtt_config_t mq;
    config_get_mqtt(&mq);
    char dev_name[48];
    snprintf(dev_name, sizeof(dev_name), "LoRa Gateway %s", mq.gateway_id);

    jw_obj_begin(w, "device");
    jw_arr_begin(w, "identifiers");
    jw_str(w, NULL, node);
    jw_arr_end(w);
    jw_str(w, "name", dev_name);
    jw_str(w, "model", "ESP8266 + Ra-01H");
    jw_str(w, "manufacturer", "DIY");
    jw_str(w, "sw_version", g_fw_version);
    jw_obj_end(w);
}

static void ha_publish(const char *component, const char *node, const char *obj, const char *payload) {
    char topic[96];
    snprintf(topic, sizeof(topic), "homeassistant/%s/%s/%s/config", component, node, obj);
    publish_abs(topic, payload, 1, true);
}

/* Publish discovery configs, or (enable=false) clear any previously published ones. */
static void ha_discovery_publish(bool enable) {
    char node[32];
    ha_node_id(node, sizeof(node));

    const size_t cap = 768;
    char *buf = malloc(cap);
    if (!buf) return;
    char topic[96];
    jw_t w;

    for (size_t i = 0; i < sizeof(s_ha_sensors) / sizeof(s_ha_sensors[0]); i++) {
        const ha_sensor_t *s = &s_ha_sensors[i];
        if (!enable) {
            ha_publish("sensor", node, s->obj, "");
            continue;
        }
        jw_init(&w, buf, cap);
        jw_obj_begin(&w, NULL);
        ha_common(&w, node, s->obj, s->name);
        snprintf(topic, sizeof(topic), "%s/%s", g_base_topic, s->state);
        jw_str(&w, "state_topic", topic);
        jw_str(&w, "value_template", s->tpl);
        if (s->unit) jw_str(&w, "unit_of_measurement", s->unit);
        if (s->dev_class) jw_str(&w, "device_class", s->dev_class);
        if (s->state_class) jw_str(&w, "state_class", s->state_class);
        if (s->ent_cat) jw_str(&w, "entity_category", s->ent_cat);
        jw_obj_end(&w);
        if (jw_result(&w)) ha_publish("sensor", node, s->obj, buf);
    }

    // Status LED as a JSON-schema light
    if (enable) {
        jw_init(&w, buf, cap);
        jw_obj_begin(&w, NULL);
        ha_common(&w, node, "led", "Status LED");
        jw_str(&w, "schema", "json");
        snprintf(topic, sizeof(topic), "%s/led", g_base_topic);
        jw_str(&w, "state_topic", topic);
        snprintf(topic, sizeof(topic), "%s/led/set", g_base_topic);
        jw_str(&w, "command_topic", topic);
        jw_bool(&w, "brightness", true);
        jw_int(&w, "brightness_scale", 31);
        jw_arr_begin(&w, "supported_color_modes");
        jw_str(&w, NULL, "rgb");
        jw_arr_end(&w);
        jw_bool(&w, "effect", true);
        jw_arr_begin(&w, "effect_list");
        jw_str(&w, NULL, "solid");
        jw_str(&w, NULL, "rainbow");
        jw_arr_end(&w);
        jw_obj_end(&w);
        if (jw_result(&w)) ha_publish("light", node, "led", buf);
    } else {
        ha_publish("light", node, "led", "");
    }

    // Reboot button
    if (enable) {
        jw_init(&w, buf, cap);
        jw_obj_begin(&w, NULL);
        ha_common(&w, node, "reboot", "Reboot");
        snprintf(topic, sizeof(topic), "%s/cmd/reboot", g_base_topic);
        jw_str(&w, "command_topic", topic);
        jw_str(&w, "payload_press", "1");
        jw_str(&w, "device_class", "restart");
        jw_str(&w, "entity_category", "config");
        jw_obj_end(&w);
        if (jw_result(&w)) ha_publish("button", node, "reboot", buf);
    } else {
        ha_publish("button", node, "reboot", "");
    }

    free(buf);
}

/* -------------------------------------------------------------------------- */
/*                           Public publish functions                         */
/* -------------------------------------------------------------------------- */

static const char *cr_name(uint8_t cr) {
    static const char *const names[] = { "4/5", "4/6", "4/7", "4/8" };
    return (cr >= 1 && cr <= 4) ? names[cr - 1] : "?";
}

bool mqtt_client_publish_lora_packet(const uint8_t *payload, uint8_t length, const mqtt_rx_meta_t *meta) {
    if (!mqtt_client_is_connected()) return false;

    mqtt_config_t mq;
    config_get_mqtt(&mq);
    bool b64 = (mq.payload_format == PAYLOAD_FORMAT_BASE64);

    // Encode the payload first (hex: 2 chars/byte, base64: 4 per 3 bytes)
    char *enc = malloc(2 * 255 + 1);
    const size_t cap = 900;
    char *buf = malloc(cap);
    if (!enc || !buf) {
        free(enc);
        free(buf);
        LOGE(TAG, "Out of memory building LoRa packet message");
        return false;
    }
    size_t enc_len = 0;
    if (b64) {
        if (mbedtls_base64_encode((unsigned char *)enc, 2 * 255 + 1, &enc_len, payload, length) != 0) {
            enc_len = 0;
        }
    } else {
        static const char hexd[] = "0123456789ABCDEF";
        for (int i = 0; i < length; i++) {
            enc[enc_len++] = hexd[payload[i] >> 4];
            enc[enc_len++] = hexd[payload[i] & 0x0F];
        }
    }
    enc[enc_len] = '\0';

    jw_t w;
    jw_init(&w, buf, cap);
    jw_obj_begin(&w, NULL);
    jw_uint(&w, "seq", meta->seq);
    jw_time(&w);
    jw_uint(&w, "uptime", (unsigned long)(esp_timer_get_time() / 1000000ULL));
    jw_str(&w, "enc", b64 ? "base64" : "hex");
    jw_strn(&w, "payload", enc, enc_len);
    jw_uint(&w, "len", length);
    jw_int(&w, "rssi", meta->rssi);
    jw_int(&w, "snr", meta->snr);
    jw_bool(&w, "crc", meta->crc_present);
    jw_uint(&w, "freq_hz", meta->freq_hz);
    jw_uint(&w, "sf", meta->sf);
    jw_uint(&w, "bw_hz", meta->bw_hz);
    jw_str(&w, "cr", cr_name(meta->cr));
    jw_obj_end(&w);

    bool ok = false;
    const char *out = jw_result(&w);
    if (out) {
        ok = publish_sub("rx", out, 1, false);
        if (!ok) LOGE(TAG, "Failed to publish LoRa packet");
    }
    free(enc);
    free(buf);
    return ok;
}

/* Called from mqtt_task only (it reports mqtt_task's own stack). */
static bool publish_stats(void) {
    if (!mqtt_client_is_connected()) return false;

    gateway_stats_t stats;
    config_get_stats(&stats);
    wifi_config_state_t wifi;
    config_get_wifi(&wifi);

    char buf[384];
    jw_t w;
    jw_init(&w, buf, sizeof(buf));
    jw_obj_begin(&w, NULL);
    jw_time(&w);
    jw_uint(&w, "uptime", (unsigned long)(esp_timer_get_time() / 1000000ULL));
    jw_uint(&w, "heap", esp_get_free_heap_size());
    jw_uint(&w, "heap_min", esp_get_minimum_free_heap_size());
    wifi_ap_record_t ap;
    if (wifi.sta_connected && esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        jw_int(&w, "wifi_rssi", ap.rssi);
    } else {
        jw_null(&w, "wifi_rssi");
    }
    jw_uint(&w, "rx", stats.lora_rx_count);
    jw_uint(&w, "tx", stats.lora_tx_count);
    jw_uint(&w, "crc_err", stats.lora_crc_err_count);
    jw_uint(&w, "tx_timeout", stats.lora_tx_timeout_count);
    jw_uint(&w, "init_fail", stats.lora_init_fail_count);
    jw_uint(&w, "mqtt_pub", stats.mqtt_pub_count);
    jw_uint(&w, "radio_reset", stats.lora_radio_reset_count);
    jw_obj_begin(&w, "stack_free");
    jw_uint(&w, "lora", gateway_stack_free());
    jw_uint(&w, "mqtt", uxTaskGetStackHighWaterMark(NULL));
    jw_uint(&w, "httpd", webserver_stack_free());
    jw_obj_end(&w);
    jw_obj_end(&w);

    const char *out = jw_result(&w);
    // Telemetry: QoS 0, not retained, so subscribers never see stale counters.
    return out && publish_sub("stats", out, 0, false);
}

void mqtt_client_publish_tx_result(const char *id, bool ok, uint32_t airtime_ms, const char *error) {
    char buf[192];
    jw_t w;
    jw_init(&w, buf, sizeof(buf));
    jw_obj_begin(&w, NULL);
    jw_str(&w, "id", id ? id : "");
    jw_bool(&w, "ok", ok);
    if (ok) jw_uint(&w, "airtime_ms", airtime_ms);
    if (error) jw_str(&w, "error", error);
    jw_time(&w);
    jw_obj_end(&w);
    const char *out = jw_result(&w);
    if (out) publish_sub("tx/result", out, 1, false);
}

void mqtt_client_log(esp_log_level_t level, const char *tag, const char *msg) {
    if (g_logq == NULL || level > ESP_LOG_WARN || level == ESP_LOG_NONE) return;
    log_entry_t e;
    e.level = (level == ESP_LOG_ERROR) ? 'E' : 'W';
    snprintf(e.tag, sizeof(e.tag), "%s", tag ? tag : "");
    snprintf(e.msg, sizeof(e.msg), "%s", msg ? msg : "");
    // Never block: logging must work from any task, including while MQTT is down.
    if (xQueueSend(g_logq, &e, 0) == pdTRUE && g_mqtt_event_group) {
        xEventGroupSetBits(g_mqtt_event_group, MQTT_LOG_BIT);
    }
}

static void drain_logs(void) {
    log_entry_t e;
    char buf[256];
    while (mqtt_client_is_connected() && xQueueReceive(g_logq, &e, 0) == pdTRUE) {
        jw_t w;
        jw_init(&w, buf, sizeof(buf));
        jw_obj_begin(&w, NULL);
        jw_time(&w);
        jw_uint(&w, "uptime", (unsigned long)(esp_timer_get_time() / 1000000ULL));
        jw_str(&w, "level", e.level == 'E' ? "error" : "warn");
        jw_str(&w, "tag", e.tag);
        jw_str(&w, "msg", e.msg);
        jw_obj_end(&w);
        const char *out = jw_result(&w);
        // No logging on failure here: it would just queue another log line.
        if (out) publish_sub("log", out, 0, false);
    }
}

/* -------------------------------------------------------------------------- */
/*                         Incoming message handling                          */
/* -------------------------------------------------------------------------- */

static char s_errbuf[112];

static const char *errf(const char *fmt, const char *a, const char *b) {
    snprintf(s_errbuf, sizeof(s_errbuf), fmt, a, b);
    return s_errbuf;
}

/* Returns true if present and valid; on an invalid value sets *err. */
static bool j_int(const cJSON *obj, const char *sec, const char *key, long min, long max,
                  long *out, const char **err) {
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!it || *err) return false;
    if (!cJSON_IsNumber(it) || it->valuedouble < (double)min || it->valuedouble > (double)max ||
        it->valuedouble != (double)(long)it->valuedouble) {
        snprintf(s_errbuf, sizeof(s_errbuf), "%s%s%s must be an integer %ld-%ld",
                 sec, sec[0] ? "." : "", key, min, max);
        *err = s_errbuf;
        return false;
    }
    *out = (long)it->valuedouble;
    return true;
}

static bool j_bool(const cJSON *obj, const char *sec, const char *key, bool *out, const char **err) {
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!it || *err) return false;
    if (!cJSON_IsBool(it)) {
        *err = errf("%s.%s must be true or false", sec, key);
        return false;
    }
    *out = cJSON_IsTrue(it);
    return true;
}

static bool j_str(const cJSON *obj, const char *sec, const char *key, char *out, size_t out_len,
                  const char **err) {
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!it || *err) return false;
    if (!cJSON_IsString(it)) {
        *err = errf("%s.%s must be a string", sec, key);
        return false;
    }
    if (strlen(it->valuestring) >= out_len) {
        *err = errf("%s.%s is too long", sec, key);
        return false;
    }
    strcpy(out, it->valuestring);
    return true;
}

/* Reject keys not in the allowed list (catches typos instead of silently ignoring them). */
static const char *check_keys(const cJSON *obj, const char *sec, const char *const *allowed) {
    const cJSON *it;
    cJSON_ArrayForEach(it, obj) {
        bool known = false;
        for (const char *const *a = allowed; *a; a++) {
            if (strcmp(it->string, *a) == 0) {
                known = true;
                break;
            }
        }
        if (!known) {
            return errf("unknown field %s%s", sec[0] ? sec : "", it->string);
        }
    }
    return NULL;
}

/* Radio fields shared by config/set "lora" and tx overrides. */
static bool parse_lora_fields(const cJSON *obj, const char *sec, lora_config_t *cfg, const char **err) {
    bool any = false;
    long v;

    if (j_int(obj, sec, "freq_hz", 137000000L, 1020000000L, &v, err)) {
        cfg->frequency_hz = (uint32_t)v;
        any = true;
    }
    const cJSON *mhz = cJSON_GetObjectItemCaseSensitive(obj, "freq_mhz");
    if (mhz && !*err) {
        if (!cJSON_IsNumber(mhz) || mhz->valuedouble < 137.0 || mhz->valuedouble > 1020.0) {
            *err = errf("%s.%s must be 137-1020", sec, "freq_mhz");
        } else {
            cfg->frequency_hz = (uint32_t)(mhz->valuedouble * 1000000.0 + 0.5);
            any = true;
        }
    }
    if (j_int(obj, sec, "sf", 7, 12, &v, err)) { cfg->sf = (lora_sf_t)v; any = true; }
    if (j_int(obj, sec, "bw", 0, 9, &v, err)) { cfg->bw = (lora_bw_t)v; any = true; }
    if (j_int(obj, sec, "bw_hz", 7800, 500000, &v, err)) {
        bool found = false;
        for (int i = 0; i <= LORA_BW_500_KHZ; i++) {
            if (lora_bw_hz((lora_bw_t)i) == (uint32_t)v) {
                cfg->bw = (lora_bw_t)i;
                found = true;
            }
        }
        if (!found) *err = errf("%s.%s is not a supported bandwidth", sec, "bw_hz");
        any = true;
    }
    if (j_int(obj, sec, "cr", 1, 4, &v, err)) { cfg->cr = (lora_cr_t)v; any = true; }
    if (j_int(obj, sec, "power", 2, 20, &v, err)) { cfg->power_dbm = (int8_t)v; any = true; }
    if (j_int(obj, sec, "preamble", 6, 65535, &v, err)) { cfg->preamble_length = (uint16_t)v; any = true; }
    bool b;
    if (j_bool(obj, sec, "crc", &b, err)) { cfg->crc_on = b; any = true; }
    return any;
}

static const char *const s_lora_keys[] = {
    "freq_hz", "freq_mhz", "sf", "bw", "bw_hz", "cr", "power", "preamble", "crc", NULL
};

static bool hex_decode(const char *s, uint8_t *out, size_t max, size_t *out_len) {
    size_t n = strlen(s);
    if (n % 2 || n / 2 > max) return false;
    for (size_t i = 0; i < n / 2; i++) {
        int hi = isxdigit((unsigned char)s[2 * i]) ? (isdigit((unsigned char)s[2 * i]) ? s[2 * i] - '0' : (tolower((unsigned char)s[2 * i]) - 'a' + 10)) : -1;
        int lo = isxdigit((unsigned char)s[2 * i + 1]) ? (isdigit((unsigned char)s[2 * i + 1]) ? s[2 * i + 1] - '0' : (tolower((unsigned char)s[2 * i + 1]) - 'a' + 10)) : -1;
        if (hi < 0 || lo < 0) return false;
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    *out_len = n / 2;
    return true;
}

/* base/tx: {"id":"x","payload":"...","enc":"hex"|"base64", optional radio overrides} */
static void handle_tx_request(const char *data) {
    static const char *const keys[] = {
        "id", "payload", "enc",
        "freq_hz", "freq_mhz", "sf", "bw", "bw_hz", "cr", "power", "preamble", "crc", NULL
    };

    const char *err = NULL;
    char id[40] = "";
    gateway_tx_req_t *req = calloc(1, sizeof(*req));
    cJSON *root = cJSON_Parse(data);

    if (!req) {
        err = "out of memory";
    } else if (!cJSON_IsObject(root)) {
        err = "payload must be a JSON object";
    } else {
        err = check_keys(root, "", keys);
        j_str(root, "tx", "id", id, sizeof(id), &err);

        mqtt_config_t mq;
        config_get_mqtt(&mq);
        bool b64 = (mq.payload_format == PAYLOAD_FORMAT_BASE64);
        char enc[8] = "";
        if (j_str(root, "tx", "enc", enc, sizeof(enc), &err)) {
            if (strcmp(enc, "hex") == 0) b64 = false;
            else if (strcmp(enc, "base64") == 0) b64 = true;
            else err = "enc must be hex or base64";
        }

        const cJSON *p = cJSON_GetObjectItemCaseSensitive(root, "payload");
        if (!err && !cJSON_IsString(p)) {
            err = "payload (string) is required";
        }
        if (!err) {
            size_t n = 0;
            bool ok;
            if (b64) {
                ok = mbedtls_base64_decode(req->data, sizeof(req->data), &n,
                                           (const unsigned char *)p->valuestring,
                                           strlen(p->valuestring)) == 0;
            } else {
                ok = hex_decode(p->valuestring, req->data, sizeof(req->data), &n);
            }
            if (!ok) err = "payload is not valid or longer than 255 bytes";
            else if (n == 0) err = "payload is empty";
            req->len = (uint8_t)n;
        }

        if (!err) {
            lora_config_t radio;
            config_get_lora(&radio);
            if (parse_lora_fields(root, "tx", &radio, &err) && !err) {
                err = config_validate_lora(&radio);
                req->has_radio = true;
                req->radio = radio;
            }
        }

        if (!err) {
            snprintf(req->id, sizeof(req->id), "%s", id);
            if (!gateway_submit_tx(req)) {
                err = "radio not ready or TX queue full";
            }
        }
    }

    if (err) {
        LOGW(TAG, "tx rejected: %s", err);
        mqtt_client_publish_tx_result(id, false, 0, err);
    }
    cJSON_Delete(root);
    free(req);
}

/* Section bits for config/set */
#define SEC_LORA 0x01
#define SEC_LED  0x02
#define SEC_MQTT 0x04
#define SEC_WIFI 0x08

/*
 * base/config/set: partial update, e.g. {"lora":{"sf":9}}. All sections are parsed and
 * validated before anything is saved, so a bad field never leaves a half-applied change.
 */
static void handle_config_set(const char *data) {
    static const char *const top_keys[] = { "id", "lora", "led", "mqtt", "wifi", NULL };
    static const char *const led_keys[] = { "mode", "brightness", "r", "g", "b", NULL };
    static const char *const mqtt_keys[] = {
        "broker", "port", "client_id", "gateway_id", "username", "password",
        "topic_prefix", "ha_discovery", "payload_format", NULL
    };
    static const char *const wifi_keys[] = { "ssid", "password", NULL };

    const char *err = NULL;
    uint8_t sections = 0;
    char id[40] = "";

    lora_config_t lora;
    led_config_t led;
    mqtt_config_t mq;
    wifi_config_state_t wifi;
    config_get_lora(&lora);
    config_get_led(&led);
    config_get_mqtt(&mq);
    config_get_wifi(&wifi);

    cJSON *root = cJSON_Parse(data);
    if (!cJSON_IsObject(root)) {
        err = "payload must be a JSON object";
        goto done;
    }
    err = check_keys(root, "", top_keys);
    j_str(root, "", "id", id, sizeof(id), &err);
    if (err) goto done;

    const cJSON *sec;
    long v;
    bool b;

    if ((sec = cJSON_GetObjectItemCaseSensitive(root, "lora")) != NULL) {
        if (!cJSON_IsObject(sec)) { err = "lora must be an object"; goto done; }
        err = check_keys(sec, "lora.", s_lora_keys);
        parse_lora_fields(sec, "lora", &lora, &err);
        if (!err) err = config_validate_lora(&lora);
        if (err) goto done;
        sections |= SEC_LORA;
    }

    if ((sec = cJSON_GetObjectItemCaseSensitive(root, "led")) != NULL) {
        if (!cJSON_IsObject(sec)) { err = "led must be an object"; goto done; }
        err = check_keys(sec, "led.", led_keys);
        const cJSON *m = cJSON_GetObjectItemCaseSensitive(sec, "mode");
        if (m && !err) {
            if (cJSON_IsString(m) && strcmp(m->valuestring, "off") == 0) led.mode = LED_MODE_OFF;
            else if (cJSON_IsString(m) && strcmp(m->valuestring, "solid") == 0) led.mode = LED_MODE_SOLID;
            else if (cJSON_IsString(m) && strcmp(m->valuestring, "rainbow") == 0) led.mode = LED_MODE_RAINBOW;
            else err = "led.mode must be off, solid or rainbow";
        }
        if (j_int(sec, "led", "brightness", 0, 31, &v, &err)) led.brightness = (uint8_t)v;
        if (j_int(sec, "led", "r", 0, 255, &v, &err)) led.r = (uint8_t)v;
        if (j_int(sec, "led", "g", 0, 255, &v, &err)) led.g = (uint8_t)v;
        if (j_int(sec, "led", "b", 0, 255, &v, &err)) led.b = (uint8_t)v;
        if (!err) err = config_validate_led(&led);
        if (err) goto done;
        sections |= SEC_LED;
    }

    if ((sec = cJSON_GetObjectItemCaseSensitive(root, "mqtt")) != NULL) {
        if (!cJSON_IsObject(sec)) { err = "mqtt must be an object"; goto done; }
        err = check_keys(sec, "mqtt.", mqtt_keys);
        j_str(sec, "mqtt", "broker", mq.broker, sizeof(mq.broker), &err);
        if (j_int(sec, "mqtt", "port", 1, 65535, &v, &err)) mq.port = (uint16_t)v;
        j_str(sec, "mqtt", "client_id", mq.client_id, sizeof(mq.client_id), &err);
        j_str(sec, "mqtt", "gateway_id", mq.gateway_id, sizeof(mq.gateway_id), &err);
        j_str(sec, "mqtt", "username", mq.username, sizeof(mq.username), &err);
        j_str(sec, "mqtt", "password", mq.password, sizeof(mq.password), &err);
        j_str(sec, "mqtt", "topic_prefix", mq.topic_prefix, sizeof(mq.topic_prefix), &err);
        if (j_bool(sec, "mqtt", "ha_discovery", &b, &err)) mq.ha_discovery = b;
        char fmt[8];
        if (j_str(sec, "mqtt", "payload_format", fmt, sizeof(fmt), &err)) {
            if (strcmp(fmt, "hex") == 0) mq.payload_format = PAYLOAD_FORMAT_HEX;
            else if (strcmp(fmt, "base64") == 0) mq.payload_format = PAYLOAD_FORMAT_BASE64;
            else err = "mqtt.payload_format must be hex or base64";
        }
        if (!err) err = config_validate_mqtt(&mq);
        if (err) goto done;
        sections |= SEC_MQTT;
    }

    if ((sec = cJSON_GetObjectItemCaseSensitive(root, "wifi")) != NULL) {
        if (!cJSON_IsObject(sec)) { err = "wifi must be an object"; goto done; }
        err = check_keys(sec, "wifi.", wifi_keys);
        j_str(sec, "wifi", "ssid", wifi.sta_ssid, sizeof(wifi.sta_ssid), &err);
        j_str(sec, "wifi", "password", wifi.sta_password, sizeof(wifi.sta_password), &err);
        if (err) goto done;
        sections |= SEC_WIFI;
    }

    // Everything validated: commit.
    if (sections & SEC_LORA) config_set_lora(&lora);
    if (sections & SEC_LED) config_set_led(&led);
    if (sections & SEC_MQTT) config_set_mqtt(&mq);
    if (sections & SEC_WIFI) config_set_wifi(&wifi);

done:
    {
        char buf[256];
        jw_t w;
        jw_init(&w, buf, sizeof(buf));
        jw_obj_begin(&w, NULL);
        if (id[0]) jw_str(&w, "id", id);
        jw_bool(&w, "ok", err == NULL);
        if (err) {
            jw_str(&w, "error", err);
        } else {
            jw_arr_begin(&w, "applied");
            if (sections & SEC_LORA) jw_str(&w, NULL, "lora");
            if (sections & SEC_LED) jw_str(&w, NULL, "led");
            if (sections & SEC_MQTT) jw_str(&w, NULL, "mqtt");
            if (sections & SEC_WIFI) jw_str(&w, NULL, "wifi");
            jw_arr_end(&w);
        }
        jw_time(&w);
        jw_obj_end(&w);
        const char *out = jw_result(&w);
        if (out) publish_sub("config/set/result", out, 1, false);
    }
    if (err) LOGW(TAG, "config/set rejected: %s", err);
    else LOGI(TAG, "config/set applied");

    cJSON_Delete(root);

    // Applied after the result went out, since both drop the current connection.
    if (!err && (sections & SEC_LED)) publish_led_state();
    if (!err && (sections & SEC_MQTT)) mqtt_client_request_reconnect();
    if (!err && (sections & SEC_WIFI)) wifi_apply_sta_config();
}

/* base/led/set in the Home Assistant JSON light schema. */
static void handle_led_set(const char *data) {
    cJSON *root = cJSON_Parse(data);
    if (!cJSON_IsObject(root)) {
        LOGW(TAG, "led/set: payload must be a JSON object");
        cJSON_Delete(root);
        return;
    }

    led_config_t led;
    config_get_led(&led);
    const char *err = NULL;
    long v;

    const cJSON *state = cJSON_GetObjectItemCaseSensitive(root, "state");
    const cJSON *effect = cJSON_GetObjectItemCaseSensitive(root, "effect");
    const cJSON *color = cJSON_GetObjectItemCaseSensitive(root, "color");

    if (j_int(root, "led", "brightness", 0, 31, &v, &err)) led.brightness = (uint8_t)v;
    if (cJSON_IsObject(color)) {
        if (j_int(color, "color", "r", 0, 255, &v, &err)) led.r = (uint8_t)v;
        if (j_int(color, "color", "g", 0, 255, &v, &err)) led.g = (uint8_t)v;
        if (j_int(color, "color", "b", 0, 255, &v, &err)) led.b = (uint8_t)v;
    }

    if (cJSON_IsString(state) && strcmp(state->valuestring, "OFF") == 0) {
        led.mode = LED_MODE_OFF;
    } else if (cJSON_IsString(effect)) {
        if (strcmp(effect->valuestring, "solid") == 0) led.mode = LED_MODE_SOLID;
        else if (strcmp(effect->valuestring, "rainbow") == 0) led.mode = LED_MODE_RAINBOW;
        else err = "unknown effect";
    } else if (cJSON_IsObject(color)) {
        led.mode = LED_MODE_SOLID;              // picking a colour implies a solid colour
    } else if (led.mode == LED_MODE_OFF) {
        led.mode = LED_MODE_RAINBOW;            // plain "ON": back to the default effect
    }

    if (!err) err = config_validate_led(&led);
    if (err) {
        LOGW(TAG, "led/set rejected: %s", err);
    } else {
        config_set_led(&led);
    }
    publish_led_state(); // also tells HA the real state after a rejected command
    cJSON_Delete(root);
}

static void handle_cmd(const char *name) {
    char suffix[64];
    snprintf(suffix, sizeof(suffix), "cmd/%s/result", name);

    if (strcmp(name, "reboot") == 0) {
        LOGI(TAG, "Reboot command received");
        publish_result(suffix, true, NULL, NULL);
        vTaskDelay(pdMS_TO_TICKS(500)); // let the result go out
        esp_restart();
    } else if (strcmp(name, "factory_reset") == 0) {
        LOGW(TAG, "Factory reset command received");
        esp_err_t e = config_factory_reset();
        publish_result(suffix, e == ESP_OK, e == ESP_OK ? NULL : "erase failed", NULL);
        if (e == ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(500));
            esp_restart();
        }
    } else {
        publish_result(suffix, false, "unknown command", NULL);
    }
}

static void route_message(const inbox_msg_t *m) {
    size_t bl = strlen(g_base_topic);
    if (bl == 0 || strncmp(m->topic, g_base_topic, bl) != 0 || m->topic[bl] != '/') {
        return; // e.g. queued for a previous base topic
    }
    const char *sub = m->topic + bl + 1;
    LOGD(TAG, "Message on %s (%d bytes)", sub, m->len);

    if (strcmp(sub, "tx") == 0) handle_tx_request(m->data);
    else if (strcmp(sub, "config/get") == 0) publish_config();
    else if (strcmp(sub, "config/set") == 0) handle_config_set(m->data);
    else if (strcmp(sub, "led/set") == 0) handle_led_set(m->data);
    else if (strncmp(sub, "cmd/", 4) == 0) handle_cmd(sub + 4);
}

static void process_inbox(void) {
    inbox_msg_t *m;
    while (xQueueReceive(g_inbox, &m, 0) == pdTRUE) {
        route_message(m);
        free(m);
    }
}

/* Runs in the esp-mqtt task: reassemble fragmented messages and queue them. */
static void inbox_receive(esp_mqtt_event_handle_t e) {
    if (e->current_data_offset == 0) {
        free(s_partial);
        s_partial = NULL;
        if (e->total_data_len > INBOX_MAX_LEN || e->topic_len <= 0 ||
            e->topic_len >= (int)sizeof(((inbox_msg_t *)0)->topic)) {
            LOGW(TAG, "Dropping MQTT message (%d bytes)", e->total_data_len);
            return;
        }
        s_partial = malloc(sizeof(inbox_msg_t) + e->total_data_len + 1);
        if (!s_partial) {
            LOGW(TAG, "Out of memory for MQTT message");
            return;
        }
        memcpy(s_partial->topic, e->topic, e->topic_len);
        s_partial->topic[e->topic_len] = '\0';
        s_partial->len = e->total_data_len;
    }
    if (!s_partial) {
        return; // remaining fragments of a dropped message
    }
    if (e->current_data_offset + e->data_len > s_partial->len) {
        free(s_partial);
        s_partial = NULL;
        return;
    }
    memcpy(s_partial->data + e->current_data_offset, e->data, e->data_len);
    if (e->current_data_offset + e->data_len == s_partial->len) {
        s_partial->data[s_partial->len] = '\0';
        if (xQueueSend(g_inbox, &s_partial, 0) == pdTRUE) {
            xEventGroupSetBits(g_mqtt_event_group, MQTT_INBOX_BIT);
        } else {
            LOGW(TAG, "MQTT inbox full, message dropped");
            free(s_partial);
        }
        s_partial = NULL;
    }
}

/* -------------------------------------------------------------------------- */
/*                         Client lifecycle (mqtt_task)                       */
/* -------------------------------------------------------------------------- */

/*
 * Runs in the esp-mqtt client task. It must not block on g_mqtt_mutex: mqtt_task holds
 * that mutex while esp_mqtt_client_stop() waits for this very task to exit, so taking
 * it here could deadlock. Anything that needs the client is deferred to mqtt_task.
 */
static esp_err_t mqtt_event_handler(esp_mqtt_event_handle_t event) {
    switch (event->event_id) {
        case MQTT_EVENT_CONNECTED:
            LOGI(TAG, "MQTT Connected");
            set_connected(true);
            xEventGroupSetBits(g_mqtt_event_group, MQTT_ONLINE_BIT);
            break;
        case MQTT_EVENT_DISCONNECTED:
            LOGI(TAG, "MQTT Disconnected");
            set_connected(false);
            break;
        case MQTT_EVENT_SUBSCRIBED:
            LOGD(TAG, "MQTT Subscribed, msg_id=%d", event->msg_id);
            break;
        case MQTT_EVENT_PUBLISHED:
            config_inc_mqtt_pub();
            break;
        case MQTT_EVENT_DATA:
            inbox_receive(event);
            break;
        case MQTT_EVENT_ERROR:
            if (event->error_handle) {
                LOGE(TAG, "MQTT Error: type=%d, connect_rc=%d, tls_err=0x%x",
                     event->error_handle->error_type,
                     event->error_handle->connect_return_code,
                     event->error_handle->esp_tls_last_esp_err);
            } else {
                LOGE(TAG, "MQTT Error");
            }
            break;
        default:
            break;
    }
    return ESP_OK;
}

/* Create and start a client from the saved config. Called from mqtt_task only. */
static void client_create_and_start(void) {
    mqtt_config_t cfg;
    config_get_mqtt(&cfg);

    mqtt_lock();
    snprintf(g_base_topic, sizeof(g_base_topic), "%s/%s", cfg.topic_prefix, cfg.gateway_id);

    // esp-mqtt strdup()s the strings below, so locals are fine here.
    char lwt_topic[96];
    snprintf(lwt_topic, sizeof(lwt_topic), "%s/status", g_base_topic);

    esp_mqtt_client_config_t mqtt_cfg = {0};
    mqtt_cfg.event_handle = mqtt_event_handler;
    mqtt_cfg.host = cfg.broker;
    mqtt_cfg.port = cfg.port;
    mqtt_cfg.client_id = cfg.client_id;
    mqtt_cfg.username = cfg.username[0] ? cfg.username : NULL;
    mqtt_cfg.password = cfg.password[0] ? cfg.password : NULL;
    mqtt_cfg.keepalive = 60;
    mqtt_cfg.disable_clean_session = false;
    mqtt_cfg.lwt_topic = lwt_topic;
    mqtt_cfg.lwt_msg = "offline";
    mqtt_cfg.lwt_qos = 1;
    mqtt_cfg.lwt_retain = 1;
    // Plain TCP only: TLS needs ~35-40 KB of heap and the gateway runs with ~15 KB free.
    mqtt_cfg.transport = MQTT_TRANSPORT_OVER_TCP;

    esp_mqtt_client_handle_t client = esp_mqtt_client_init(&mqtt_cfg);
    if (client == NULL) {
        mqtt_unlock();
        LOGE(TAG, "Failed to initialize MQTT client");
        return;
    }
    if (esp_mqtt_client_start(client) != ESP_OK) {
        mqtt_unlock();
        esp_mqtt_client_destroy(client);
        LOGE(TAG, "Failed to start MQTT client");
        return;
    }
    g_mqtt_client = client;
    mqtt_unlock();

    LOGI(TAG, "MQTT client started, connecting to %s:%u (base topic %s)",
         cfg.broker, cfg.port, g_base_topic);
}

/*
 * Stop and free the client. Called from mqtt_task only.
 * A clean DISCONNECT suppresses the broker's LWT, so "offline" is published explicitly.
 */
static void client_destroy(void) {
    mqtt_lock();
    esp_mqtt_client_handle_t client = g_mqtt_client;
    if (client && g_mqtt_connected) {
        char topic[96];
        snprintf(topic, sizeof(topic), "%s/status", g_base_topic);
        esp_mqtt_client_publish(client, topic, "offline", 0, 1, 1);
        vTaskDelay(pdMS_TO_TICKS(100)); // let the QoS1 publish go out before DISCONNECT
    }
    g_mqtt_client = NULL;
    mqtt_unlock();

    if (client) {
        esp_mqtt_client_destroy(client); // stops the client task first
    }

    free(s_partial);  // the esp-mqtt task is gone, nothing else touches it
    s_partial = NULL;
    set_connected(false);
}

/* Subscribe and announce after a (re)connect. Called from mqtt_task only. */
static void client_on_online(void) {
    static const char *const subs[] = { "tx", "config/get", "config/set", "cmd/+", "led/set" };

    mqtt_lock();
    if (g_mqtt_client && g_mqtt_connected) {
        char topic[128];
        for (size_t i = 0; i < sizeof(subs) / sizeof(subs[0]); i++) {
            snprintf(topic, sizeof(topic), "%s/%s", g_base_topic, subs[i]);
            esp_mqtt_client_subscribe(g_mqtt_client, topic, 1);
        }
        // Overwrite the retained LWT "offline" from any previous unexpected drop.
        snprintf(topic, sizeof(topic), "%s/status", g_base_topic);
        esp_mqtt_client_publish(g_mqtt_client, topic, "online", 0, 1, 1);
    }
    mqtt_unlock();

    LOGI(TAG, "Online, base topic %s", g_base_topic);

    mqtt_config_t cfg;
    config_get_mqtt(&cfg);
    publish_state();
    publish_config();
    publish_led_state();
    ha_discovery_publish(cfg.ha_discovery);
    publish_stats();
}

static bool wifi_sta_connected(void) {
    wifi_config_state_t wifi_cfg;
    config_get_wifi(&wifi_cfg);
    return wifi_cfg.sta_connected;
}

void mqtt_task(void *pvParameters) {
    bool paused = false;            // true after a user-requested disconnect
    uint32_t published_rev = 0;
    bool published_synced = false;
    TickType_t last_stats = xTaskGetTickCount();

    const esp_app_desc_t *desc = esp_ota_get_app_description();
    snprintf(g_fw_version, sizeof(g_fw_version), "%s", desc->version);
    snprintf(g_fw_built, sizeof(g_fw_built), "%s %s", desc->date, desc->time);

    LOGI(TAG, "Waiting for WiFi connection before starting MQTT...");

    while (1) {
        EventBits_t bits = xEventGroupWaitBits(g_mqtt_event_group, MQTT_ALL_BITS,
                                               pdTRUE,   // clear on exit
                                               pdFALSE,  // any bit
                                               pdMS_TO_TICKS(2000));

        if (bits & MQTT_STOP_BIT) {
            break;
        }

        if (bits & MQTT_DISCONNECT_BIT) {
            LOGI(TAG, "MQTT disconnect requested");
            client_destroy();
            paused = true;
        }

        if (bits & MQTT_RECONFIG_BIT) {
            // Applies new broker/credentials/topics immediately, connected or not.
            LOGI(TAG, "MQTT (re)connect requested");
            client_destroy();
            paused = false;
        }

        if (bits & MQTT_ONLINE_BIT) {
            client_on_online();
            published_rev = config_get_revision();
            published_synced = time_is_synced();
        }

        if (bits & MQTT_INBOX_BIT) {
            process_inbox();
        }

        static bool s_logged_sync = false;
        if (!s_logged_sync && time_is_synced()) {
            char iso[32];
            time_iso8601(iso, sizeof(iso));
            LOGI(TAG, "Clock synced: %s", iso);
            s_logged_sync = true;
        }

        drain_logs();

        // Keep retained state/config/LED in step with changes made anywhere (web UI,
        // MQTT, Wi-Fi events) and announce when the clock gets synced.
        if (mqtt_client_is_connected()) {
            uint32_t rev = config_get_revision();
            bool synced = time_is_synced();
            if (rev != published_rev || synced != published_synced) {
                published_rev = rev;
                published_synced = synced;
                publish_state();
                publish_config();
                publish_led_state();
            }
        }

        // Telemetry every 30 s (formerly a separate task; folded in to save its stack).
        if (xTaskGetTickCount() - last_stats >= pdMS_TO_TICKS(STATS_INTERVAL_MS)) {
            last_stats = xTaskGetTickCount();
            publish_stats();
        }

        // Start a client once Wi-Fi is up. While running, esp-mqtt reconnects by itself.
        if (!paused && g_mqtt_client == NULL && wifi_sta_connected()) {
            client_create_and_start();
        }
    }

    client_destroy();
    vTaskDelete(NULL);
}

bool mqtt_client_init(void) {
    if (g_mqtt_event_group == NULL) g_mqtt_event_group = xEventGroupCreate();
    if (g_mqtt_mutex == NULL) g_mqtt_mutex = xSemaphoreCreateMutex();
    if (g_inbox == NULL) g_inbox = xQueueCreate(INBOX_DEPTH, sizeof(inbox_msg_t *));
    if (g_logq == NULL) g_logq = xQueueCreate(LOG_DEPTH, sizeof(log_entry_t));
    return g_mqtt_event_group && g_mqtt_mutex && g_inbox && g_logq;
}

void mqtt_client_stop(void) {
    if (g_mqtt_event_group) {
        xEventGroupSetBits(g_mqtt_event_group, MQTT_STOP_BIT);
    }
    LOGI(TAG, "MQTT client stop requested");
}

void mqtt_client_request_reconnect(void) {
    if (g_mqtt_event_group) {
        xEventGroupSetBits(g_mqtt_event_group, MQTT_RECONFIG_BIT);
    }
}

void mqtt_client_request_disconnect(void) {
    if (g_mqtt_event_group) {
        xEventGroupSetBits(g_mqtt_event_group, MQTT_DISCONNECT_BIT);
    }
}

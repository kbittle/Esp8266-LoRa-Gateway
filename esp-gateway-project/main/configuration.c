#include "configuration.h"
#include <stdio.h>
#include <string.h>
#include "nvs.h"
#include "nvs_flash.h"
#include "esp_log.h"
#include "esp_system.h"

static const char *TAG = "config";
static const char *NVS_NAMESPACE = "gateway_cfg";

static SemaphoreHandle_t g_config_mutex = NULL;

static esp_err_t config_nvs_load_wifi(void);
static esp_err_t config_nvs_save_wifi(const wifi_config_state_t *cfg);
static esp_err_t config_nvs_load_mqtt(void);
static esp_err_t config_nvs_save_mqtt(const mqtt_config_t *cfg);
static void config_nvs_load_blobs(void);
static esp_err_t config_nvs_save_blob(const char *key, const void *data, size_t len);

// In-RAM System State Definitions
static led_config_t g_led_cfg = {
    .mode = LED_MODE_RAINBOW,
    .brightness = 10,
    .r = 30,
    .g = 0,
    .b = 0
};

static lora_config_t g_lora_cfg = LORA_CONFIG_DEFAULT();
static uint32_t g_lora_rev = 0;

// client_id / gateway_id defaults are derived from the MAC in config_init(): a shared
// fixed client ID made two gateways on one broker disconnect each other in a loop.
static mqtt_config_t g_mqtt_cfg = {
    .broker         = "192.168.1.100",
    .port           = 1883,
    .client_id      = "",
    .username       = "",
    .password       = "",
    .gateway_id     = "",
    .topic_prefix   = "lora",
    .ha_discovery   = false,
    .payload_format = PAYLOAD_FORMAT_HEX,
    .connected      = false
};

// Former fixed defaults; a stored value equal to these is replaced by the MAC default.
#define LEGACY_CLIENT_ID  "lora_gateway_01"
#define LEGACY_GATEWAY_ID "01"

static uint32_t g_revision = 0;
static char g_mac_suffix[7] = "000000";
static char g_mac_str[18] = "00:00:00:00:00:00";

static wifi_config_state_t g_wifi_cfg = {
    .sta_ssid      = "",
    .sta_password  = "",
    .sta_connected = false,
    .ip_addr       = "0.0.0.0"
};

static gateway_stats_t g_stats = {0};

#define LOCK()   xSemaphoreTake(g_config_mutex, portMAX_DELAY)
#define UNLOCK() xSemaphoreGive(g_config_mutex)

static void default_gateway_id(char *out, size_t len) { snprintf(out, len, "gw-%s", g_mac_suffix); }
static void default_client_id(char *out, size_t len)  { snprintf(out, len, "lora-gw-%s", g_mac_suffix); }

void config_init(void) {
    if (g_config_mutex == NULL) {
        g_config_mutex = xSemaphoreCreateMutex();
    }

    uint8_t mac[6] = {0};
    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) == ESP_OK) {
        snprintf(g_mac_suffix, sizeof(g_mac_suffix), "%02x%02x%02x", mac[3], mac[4], mac[5]);
        snprintf(g_mac_str, sizeof(g_mac_str), "%02x:%02x:%02x:%02x:%02x:%02x",
                 mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    }
    default_client_id(g_mqtt_cfg.client_id, sizeof(g_mqtt_cfg.client_id));
    default_gateway_id(g_mqtt_cfg.gateway_id, sizeof(g_mqtt_cfg.gateway_id));

    // Runs before any other task exists, so loading without the lock is safe.
    config_nvs_load_wifi();
    config_nvs_load_mqtt();
    config_nvs_load_blobs();

    // Migrate devices that still carry the old shared defaults.
    if (strcmp(g_mqtt_cfg.client_id, LEGACY_CLIENT_ID) == 0 || g_mqtt_cfg.client_id[0] == '\0') {
        default_client_id(g_mqtt_cfg.client_id, sizeof(g_mqtt_cfg.client_id));
    }
    if (strcmp(g_mqtt_cfg.gateway_id, LEGACY_GATEWAY_ID) == 0 || g_mqtt_cfg.gateway_id[0] == '\0') {
        default_gateway_id(g_mqtt_cfg.gateway_id, sizeof(g_mqtt_cfg.gateway_id));
    }
}

uint32_t config_get_revision(void) {
    LOCK();
    uint32_t r = g_revision;
    UNLOCK();
    return r;
}

const char *config_mac_suffix(void) { return g_mac_suffix; }
const char *config_mac_str(void) { return g_mac_str; }

// -----------------------------------------------------------------------------
// LED
// -----------------------------------------------------------------------------
void config_get_led(led_config_t *out_cfg) {
    LOCK();
    *out_cfg = g_led_cfg;
    UNLOCK();
}

void config_set_led(const led_config_t *in_cfg) {
    LOCK();
    g_led_cfg = *in_cfg;
    g_revision++;
    UNLOCK();
    config_nvs_save_blob("led_cfg", in_cfg, sizeof(*in_cfg));
}

// -----------------------------------------------------------------------------
// LoRa
// -----------------------------------------------------------------------------
uint32_t config_get_lora(lora_config_t *out_cfg) {
    LOCK();
    *out_cfg = g_lora_cfg;
    uint32_t rev = g_lora_rev;
    UNLOCK();
    return rev;
}

void config_set_lora(const lora_config_t *in_cfg) {
    LOCK();
    g_lora_cfg = *in_cfg;
    g_lora_rev++;
    g_revision++;
    UNLOCK();
    config_nvs_save_blob("lora_cfg", in_cfg, sizeof(*in_cfg));
}

// -----------------------------------------------------------------------------
// MQTT
// -----------------------------------------------------------------------------
void config_get_mqtt(mqtt_config_t *out_cfg) {
    LOCK();
    *out_cfg = g_mqtt_cfg;
    UNLOCK();
}

void config_set_mqtt(const mqtt_config_t *in_cfg) {
    LOCK();
    bool connected = g_mqtt_cfg.connected; // status is owned by the MQTT manager
    g_mqtt_cfg = *in_cfg;
    g_mqtt_cfg.connected = connected;
    g_revision++;
    mqtt_config_t snapshot = g_mqtt_cfg;
    UNLOCK();
    config_nvs_save_mqtt(&snapshot);
}

void config_set_mqtt_connected(bool connected) {
    LOCK();
    g_mqtt_cfg.connected = connected;
    UNLOCK();
}

// -----------------------------------------------------------------------------
// Wi-Fi
// -----------------------------------------------------------------------------
void config_get_wifi(wifi_config_state_t *out_cfg) {
    LOCK();
    *out_cfg = g_wifi_cfg;
    UNLOCK();
}

void config_set_wifi(const wifi_config_state_t *in_cfg) {
    LOCK();
    memcpy(g_wifi_cfg.sta_ssid, in_cfg->sta_ssid, sizeof(g_wifi_cfg.sta_ssid));
    memcpy(g_wifi_cfg.sta_password, in_cfg->sta_password, sizeof(g_wifi_cfg.sta_password));
    g_revision++;
    wifi_config_state_t snapshot = g_wifi_cfg;
    UNLOCK();
    config_nvs_save_wifi(&snapshot);
}

void config_set_wifi_status(bool connected, const char *ip_addr) {
    LOCK();
    g_wifi_cfg.sta_connected = connected;
    snprintf(g_wifi_cfg.ip_addr, sizeof(g_wifi_cfg.ip_addr), "%s",
             (ip_addr && ip_addr[0]) ? ip_addr : "0.0.0.0");
    g_revision++;
    UNLOCK();
}

// -----------------------------------------------------------------------------
// NVS persistence
// -----------------------------------------------------------------------------
static esp_err_t config_nvs_load_wifi(void) {
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        return err;
    }

    size_t ssid_len = sizeof(g_wifi_cfg.sta_ssid);
    size_t pass_len = sizeof(g_wifi_cfg.sta_password);
    err = nvs_get_str(handle, "sta_ssid", g_wifi_cfg.sta_ssid, &ssid_len);
    if (err == ESP_OK) {
        err = nvs_get_str(handle, "sta_pass", g_wifi_cfg.sta_password, &pass_len);
    }
    nvs_close(handle);
    return err;
}

static esp_err_t config_nvs_save_wifi(const wifi_config_state_t *cfg) {
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err;
    }

    err = nvs_set_str(handle, "sta_ssid", cfg->sta_ssid);
    if (err == ESP_OK) {
        err = nvs_set_str(handle, "sta_pass", cfg->sta_password);
    }
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Saving Wi-Fi config failed: %d", err);
    }
    return err;
}

static esp_err_t config_nvs_load_mqtt(void) {
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        return err;
    }

    // Each key is loaded independently: a missing key keeps its compiled-in default.
    // (Older firmware never managed to store the topic prefix or port - see the key
    // length note in config_nvs_save_mqtt - so those keys may legitimately be absent.)
    struct { const char *key; char *dst; size_t size; } strs[] = {
        { "mqtt_broker",     g_mqtt_cfg.broker,       sizeof(g_mqtt_cfg.broker) },
        { "mqtt_client_id",  g_mqtt_cfg.client_id,    sizeof(g_mqtt_cfg.client_id) },
        { "mqtt_username",   g_mqtt_cfg.username,     sizeof(g_mqtt_cfg.username) },
        { "mqtt_password",   g_mqtt_cfg.password,     sizeof(g_mqtt_cfg.password) },
        { "mqtt_gateway_id", g_mqtt_cfg.gateway_id,   sizeof(g_mqtt_cfg.gateway_id) },
        { "mqtt_topic_pfx",  g_mqtt_cfg.topic_prefix, sizeof(g_mqtt_cfg.topic_prefix) },
    };
    for (size_t i = 0; i < sizeof(strs) / sizeof(strs[0]); i++) {
        char tmp[64];
        size_t len = sizeof(tmp) < strs[i].size ? sizeof(tmp) : strs[i].size;
        if (nvs_get_str(handle, strs[i].key, tmp, &len) == ESP_OK) {
            memcpy(strs[i].dst, tmp, len); // len includes the NUL terminator
        }
    }

    uint16_t port;
    if (nvs_get_u16(handle, "mqtt_port", &port) == ESP_OK && port != 0) {
        g_mqtt_cfg.port = port;
    }
    uint8_t u8;
    if (nvs_get_u8(handle, "mqtt_ha", &u8) == ESP_OK) g_mqtt_cfg.ha_discovery = (u8 != 0);
    if (nvs_get_u8(handle, "mqtt_fmt", &u8) == ESP_OK && u8 <= PAYLOAD_FORMAT_BASE64) {
        g_mqtt_cfg.payload_format = (payload_format_t)u8;
    }
    nvs_close(handle);
    return ESP_OK;
}

static esp_err_t config_nvs_save_mqtt(const mqtt_config_t *cfg) {
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err;
    }

    // NVS keys are limited to 15 characters (NVS_KEY_NAME_MAX_SIZE - 1). The previous
    // key "mqtt_topic_prefix" was 17 chars, so nvs_set_str failed and the port and
    // topic prefix were never persisted.
    err = nvs_set_str(handle, "mqtt_broker", cfg->broker);
    if (err == ESP_OK) {
        err = nvs_set_str(handle, "mqtt_client_id", cfg->client_id);
    }
    if (err == ESP_OK) {
        err = nvs_set_str(handle, "mqtt_username", cfg->username);
    }
    if (err == ESP_OK) {
        err = nvs_set_str(handle, "mqtt_password", cfg->password);
    }
    if (err == ESP_OK) {
        err = nvs_set_str(handle, "mqtt_gateway_id", cfg->gateway_id);
    }
    if (err == ESP_OK) {
        err = nvs_set_str(handle, "mqtt_topic_pfx", cfg->topic_prefix);
    }
    if (err == ESP_OK) {
        err = nvs_set_u16(handle, "mqtt_port", cfg->port);
    }
    if (err == ESP_OK) {
        err = nvs_set_u8(handle, "mqtt_ha", cfg->ha_discovery ? 1 : 0);
    }
    if (err == ESP_OK) {
        err = nvs_set_u8(handle, "mqtt_fmt", (uint8_t)cfg->payload_format);
    }
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Saving MQTT config failed: %d", err);
    }
    return err;
}

static esp_err_t config_nvs_save_blob(const char *key, const void *data, size_t len) {
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_blob(handle, key, data, len);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Saving %s failed: %d", key, err);
    }
    return err;
}

static bool lora_cfg_valid(const lora_config_t *c) {
    return config_validate_lora(c) == NULL;
}

static bool led_cfg_valid(const led_config_t *c) {
    return config_validate_led(c) == NULL;
}

static void config_nvs_load_blobs(void) {
    nvs_handle_t handle;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle) != ESP_OK) {
        return;
    }

    // A size mismatch (struct changed between firmware versions) is rejected by
    // nvs_get_blob / the length check, and the compiled-in defaults are kept.
    lora_config_t lora;
    size_t len = sizeof(lora);
    if (nvs_get_blob(handle, "lora_cfg", &lora, &len) == ESP_OK &&
        len == sizeof(lora) && lora_cfg_valid(&lora)) {
        g_lora_cfg = lora;
    }

    led_config_t led;
    len = sizeof(led);
    if (nvs_get_blob(handle, "led_cfg", &led, &len) == ESP_OK &&
        len == sizeof(led) && led_cfg_valid(&led)) {
        g_led_cfg = led;
    }

    nvs_close(handle);
}

// -----------------------------------------------------------------------------
// Statistics
// -----------------------------------------------------------------------------
void config_get_stats(gateway_stats_t *out_stats) {
    LOCK();
    *out_stats = g_stats;
    UNLOCK();
}

void config_inc_rx(void) {
    LOCK();
    g_stats.lora_rx_count++;
    UNLOCK();
}

void config_inc_tx(void) {
    LOCK();
    g_stats.lora_tx_count++;
    UNLOCK();
}

void config_inc_crc_err(void) {
    LOCK();
    g_stats.lora_crc_err_count++;
    UNLOCK();
}

void config_inc_tx_timeout(void) {
    LOCK();
    g_stats.lora_tx_timeout_count++;
    UNLOCK();
}

void config_inc_init_fail(void) {
    LOCK();
    g_stats.lora_init_fail_count++;
    UNLOCK();
}

void config_inc_mqtt_pub(void) {
    LOCK();
    g_stats.mqtt_pub_count++;
    UNLOCK();
}

void config_inc_radio_reset(void) {
    LOCK();
    g_stats.lora_radio_reset_count++;
    UNLOCK();
}

// -----------------------------------------------------------------------------
// Validation
// -----------------------------------------------------------------------------
const char *config_validate_lora(const lora_config_t *c) {
    if (c->frequency_hz < 137000000UL || c->frequency_hz > 1020000000UL) return "frequency must be 137-1020 MHz";
    if (c->power_dbm < 2 || c->power_dbm > 20) return "power must be 2-20 dBm";
    // SF6 needs implicit header mode and different detection settings; not supported.
    if (c->sf < LORA_SF7 || c->sf > LORA_SF12) return "sf must be 7-12";
    if ((unsigned)c->bw > LORA_BW_500_KHZ) return "bw must be 0-9";
    if (c->cr < LORA_CR_4_5 || c->cr > LORA_CR_4_8) return "cr must be 1-4";
    if (c->preamble_length < 6) return "preamble must be 6-65535";
    return NULL;
}

const char *config_validate_led(const led_config_t *c) {
    if ((unsigned)c->mode > LED_MODE_RAINBOW) return "mode must be off, solid or rainbow";
    if (c->brightness > 31) return "brightness must be 0-31";
    return NULL;
}

const char *config_validate_mqtt(const mqtt_config_t *c) {
    if (c->broker[0] == '\0') return "broker is required";
    if (c->port == 0) return "port must be 1-65535";
    if (c->client_id[0] == '\0') return "client_id is required";
    if (c->gateway_id[0] == '\0') return "gateway_id is required";
    // gateway_id is a topic level and the Home Assistant node id.
    for (const char *p = c->gateway_id; *p; p++) {
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
              (*p >= '0' && *p <= '9') || *p == '-' || *p == '_')) {
            return "gateway_id may only contain letters, digits, '-' and '_'";
        }
    }
    size_t plen = strlen(c->topic_prefix);
    if (plen == 0) return "topic_prefix is required";
    if (strpbrk(c->topic_prefix, "+#") != NULL) return "topic_prefix must not contain '+' or '#'";
    if (c->topic_prefix[0] == '/' || c->topic_prefix[plen - 1] == '/') {
        return "topic_prefix must not start or end with '/'";
    }
    if ((unsigned)c->payload_format > PAYLOAD_FORMAT_BASE64) return "payload_format must be hex or base64";
    return NULL;
}

// -----------------------------------------------------------------------------
// Factory reset
// -----------------------------------------------------------------------------
esp_err_t config_factory_reset(void) {
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;
    err = nvs_erase_all(handle);
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err;
}

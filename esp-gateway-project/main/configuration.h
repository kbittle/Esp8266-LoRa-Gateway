#ifndef CONFIGURATION_H
#define CONFIGURATION_H

#include <stdint.h>
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <stddef.h>
#include "esp_err.h"
#include "lora_defs.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LED_MODE_OFF = 0,
    LED_MODE_SOLID,
    LED_MODE_RAINBOW
} led_mode_t;

typedef struct {
    led_mode_t mode;
    uint8_t brightness;
    uint8_t r;
    uint8_t g;
    uint8_t b;
} led_config_t;

typedef enum {
    PAYLOAD_FORMAT_HEX = 0,
    PAYLOAD_FORMAT_BASE64 = 1
} payload_format_t;

typedef struct {
    char broker[64];
    uint16_t port;
    char client_id[32];
    char username[32];
    char password[32];
    char gateway_id[16];
    char topic_prefix[32];
    bool ha_discovery;              // publish Home Assistant discovery configs
    payload_format_t payload_format;
    bool connected;                 // runtime status, not persisted
} mqtt_config_t;

typedef struct {
    char sta_ssid[32];
    char sta_password[64];
    bool sta_connected;
    char ip_addr[16];
} wifi_config_state_t;

typedef struct {
    uint32_t lora_rx_count;
    uint32_t lora_tx_count;
    uint32_t lora_crc_err_count;
    uint32_t lora_tx_timeout_count;
    uint32_t lora_init_fail_count;
    uint32_t mqtt_pub_count;
    uint32_t lora_radio_reset_count;   // radio found in a lost state and re-initialized
} gateway_stats_t;

// -----------------------------------------------------------------------------
// Configuration API Declarations
// -----------------------------------------------------------------------------
void config_init(void);

/** Revision that increments whenever any setting or the Wi-Fi status changes. */
uint32_t config_get_revision(void);

/** Lower-case 6 hex digit suffix from the station MAC, e.g. "97c964". */
const char *config_mac_suffix(void);
/** Full station MAC, "c8:c9:a3:97:c9:64". */
const char *config_mac_str(void);

/** Erase all stored settings (Wi-Fi, MQTT, LoRa, LED). Takes effect after a reboot. */
esp_err_t config_factory_reset(void);

/** Validators shared by the web UI and MQTT config/set. Return NULL if valid. */
const char *config_validate_lora(const lora_config_t *cfg);
const char *config_validate_led(const led_config_t *cfg);
const char *config_validate_mqtt(const mqtt_config_t *cfg);

// Thread-safe Getters & Setters
// The config setters persist to NVS. Runtime status (connected flags, IP) is not part
// of the persisted config and is only changed through the *_status/_connected setters,
// so link up/down events never write flash.
void config_get_led(led_config_t *out_cfg);
void config_set_led(const led_config_t *in_cfg);

/** Returns a revision number that increments on every config_set_lora(). */
uint32_t config_get_lora(lora_config_t *out_cfg);
void config_set_lora(const lora_config_t *in_cfg);

void config_get_mqtt(mqtt_config_t *out_cfg);
void config_set_mqtt(const mqtt_config_t *in_cfg);      // ignores in_cfg->connected
void config_set_mqtt_connected(bool connected);         // RAM only

void config_get_wifi(wifi_config_state_t *out_cfg);
void config_set_wifi(const wifi_config_state_t *in_cfg); // ignores sta_connected / ip_addr
void config_set_wifi_status(bool connected, const char *ip_addr); // RAM only

void config_get_stats(gateway_stats_t *out_stats);
void config_inc_rx(void);
void config_inc_tx(void);
void config_inc_crc_err(void);
void config_inc_tx_timeout(void);
void config_inc_init_fail(void);
void config_inc_mqtt_pub(void);
void config_inc_radio_reset(void);

#ifdef __cplusplus
}
#endif

#endif // CONFIGURATION_H
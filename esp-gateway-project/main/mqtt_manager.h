#ifndef MQTT_MANAGER_H
#define MQTT_MANAGER_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_log.h"
#include "configuration.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Topic tree (base = <topic_prefix>/<gateway_id>, e.g. lora/gw-97c964):
 *
 *   base/status              retained  "online" / "offline" (LWT)
 *   base/state               retained  fw, mac, ip, ssid, wifi rssi, time sync
 *   base/stats                         counters, heap, stack, every 30 s (QoS 0)
 *   base/rx                            received LoRa packet
 *   base/tx               (sub)        {"id","payload","enc",[radio overrides]}
 *   base/tx/result                     {"id","ok","airtime_ms"|"error"}
 *   base/config              retained  full config, passwords omitted
 *   base/config/get       (sub)        republish base/config
 *   base/config/set       (sub)        partial config JSON
 *   base/config/set/result             {"ok","applied"|"error"}
 *   base/cmd/<name>       (sub)        reboot | factory_reset
 *   base/cmd/<name>/result             {"ok","error"}
 *   base/led                 retained  LED state (Home Assistant JSON light schema)
 *   base/led/set          (sub)        LED command (Home Assistant JSON light schema)
 *   base/log                           WARN / ERROR log lines
 */

/** Metadata published with a received packet. */
typedef struct {
    uint32_t seq;
    int16_t rssi;
    int8_t snr;
    bool crc_present;
    uint32_t freq_hz;
    uint8_t sf;
    uint32_t bw_hz;
    uint8_t cr;
} mqtt_rx_meta_t;

/** Create queues/locks. Call once before starting tasks. */
bool mqtt_client_init(void);

/** MQTT client task function (for xTaskCreate in app_main) */
void mqtt_task(void *pvParameters);

/** Stop MQTT client and end mqtt_task */
void mqtt_client_stop(void);

/** (Re)connect with the current saved MQTT config; also resumes after a disconnect request. */
void mqtt_client_request_reconnect(void);

/** Disconnect and stay disconnected until a reconnect request. */
void mqtt_client_request_disconnect(void);

bool mqtt_client_is_connected(void);

/** Publish a received LoRa packet to base/rx. */
bool mqtt_client_publish_lora_packet(const uint8_t *payload, uint8_t length, const mqtt_rx_meta_t *meta);

/** Publish the outcome of a base/tx request. error may be NULL on success. */
void mqtt_client_publish_tx_result(const char *id, bool ok, uint32_t airtime_ms, const char *error);

/**
 * Queue a log line for base/log. Non-blocking and safe from any task (the line is
 * published later by mqtt_task); only WARN and ERROR are forwarded.
 */
void mqtt_client_log(esp_log_level_t level, const char *tag, const char *msg);

#ifdef __cplusplus
}
#endif

#endif // MQTT_MANAGER_H

#ifndef GATEWAY_H
#define GATEWAY_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "lora_defs.h"

#ifdef __cplusplus
extern "C" {
#endif

/** A downlink request, queued from MQTT and transmitted by the LoRa task. */
typedef struct {
    char id[40];             // caller-chosen id, echoed in tx/result
    uint8_t len;
    uint8_t data[255];
    bool has_radio;          // transmit with these settings, then restore the configured ones
    lora_config_t radio;
} gateway_tx_req_t;

/** Outcome of the most recent transmission (any source), for the web UI to poll. */
typedef struct {
    bool valid;              // false until the first request completes
    char id[40];
    bool ok;
    uint32_t airtime_ms;
    uint32_t uptime_s;       // when it completed
} gateway_tx_result_t;

/** A received packet kept for the web UI (payload truncated to GATEWAY_RX_SNIP bytes). */
#define GATEWAY_RX_HISTORY 8
#define GATEWAY_RX_SNIP    64
typedef struct {
    uint32_t seq;
    uint32_t uptime_s;
    int16_t rssi;
    int8_t snr;
    uint8_t len;             // full packet length
    uint8_t data[GATEWAY_RX_SNIP];
} gateway_rx_rec_t;

/** Copy the last TX result. */
void gateway_last_tx(gateway_tx_result_t *out);

/** Copy up to max received packets, newest first; returns how many were copied. */
size_t gateway_rx_history(gateway_rx_rec_t *out, size_t max);

/** Create the TX queue. Call before starting tasks. */
void gateway_init(void);

/** Queue a packet for transmission. Non-blocking; false if the radio is not up or the queue is full. */
bool gateway_submit_tx(const gateway_tx_req_t *req);

/** Lowest free stack (bytes) the LoRa task has had so far, 0 before it starts. */
uint32_t gateway_stack_free(void);

/** FreeRTOS task: owns the radio, receives packets and services the TX queue. */
void lora_gateway_task(void *pvParameters);

#ifdef __cplusplus
}
#endif

#endif // GATEWAY_H

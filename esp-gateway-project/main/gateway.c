#include "gateway.h"
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "lora.h"
#include "logger.h"
#include "configuration.h"
#include "mqtt_manager.h"

static const char *TAG = "gateway";

#define TX_QUEUE_DEPTH  4
#define RX_POLL_MS      100   // bounds TX latency and how fast new settings are applied
#define HEALTH_CHECK_MS 5000  // how often to verify the radio still holds its config

static QueueHandle_t s_tx_queue = NULL;
static volatile bool s_radio_ready = false;
static TaskHandle_t s_task = NULL;

// Shared with the httpd task (web UI); guarded by s_hist_mutex.
static SemaphoreHandle_t s_hist_mutex = NULL;
static gateway_tx_result_t s_last_tx;
static gateway_rx_rec_t s_rx_hist[GATEWAY_RX_HISTORY];
static size_t s_rx_head = 0;     // next slot to write
static size_t s_rx_count = 0;

static uint32_t uptime_s(void) {
    return (uint32_t)(esp_timer_get_time() / 1000000ULL);
}

void gateway_last_tx(gateway_tx_result_t *out) {
    xSemaphoreTake(s_hist_mutex, portMAX_DELAY);
    *out = s_last_tx;
    xSemaphoreGive(s_hist_mutex);
}

size_t gateway_rx_history(gateway_rx_rec_t *out, size_t max) {
    xSemaphoreTake(s_hist_mutex, portMAX_DELAY);
    size_t n = (s_rx_count < max) ? s_rx_count : max;
    for (size_t i = 0; i < n; i++) {
        out[i] = s_rx_hist[(s_rx_head + GATEWAY_RX_HISTORY - 1 - i) % GATEWAY_RX_HISTORY];
    }
    xSemaphoreGive(s_hist_mutex);
    return n;
}

static void record_tx(const char *id, bool ok, uint32_t airtime) {
    xSemaphoreTake(s_hist_mutex, portMAX_DELAY);
    s_last_tx.valid = true;
    snprintf(s_last_tx.id, sizeof(s_last_tx.id), "%s", id);
    s_last_tx.ok = ok;
    s_last_tx.airtime_ms = airtime;
    s_last_tx.uptime_s = uptime_s();
    xSemaphoreGive(s_hist_mutex);
}

static void record_rx(uint32_t seq, const uint8_t *data, uint8_t len, const lora_rx_info_t *info) {
    xSemaphoreTake(s_hist_mutex, portMAX_DELAY);
    gateway_rx_rec_t *r = &s_rx_hist[s_rx_head];
    r->seq = seq;
    r->uptime_s = uptime_s();
    r->rssi = info->rssi_dbm;
    r->snr = info->snr_db;
    r->len = len;
    memcpy(r->data, data, len < GATEWAY_RX_SNIP ? len : GATEWAY_RX_SNIP);
    s_rx_head = (s_rx_head + 1) % GATEWAY_RX_HISTORY;
    if (s_rx_count < GATEWAY_RX_HISTORY) s_rx_count++;
    xSemaphoreGive(s_hist_mutex);
}

uint32_t gateway_stack_free(void) {
    return s_task ? uxTaskGetStackHighWaterMark(s_task) : 0;
}

void gateway_init(void) {
    if (s_tx_queue == NULL) {
        s_tx_queue = xQueueCreate(TX_QUEUE_DEPTH, sizeof(gateway_tx_req_t));
    }
    if (s_hist_mutex == NULL) {
        s_hist_mutex = xSemaphoreCreateMutex();
    }
}

bool gateway_submit_tx(const gateway_tx_req_t *req) {
    if (s_tx_queue == NULL || !s_radio_ready || req == NULL || req->len == 0) {
        return false;
    }
    return xQueueSend(s_tx_queue, req, 0) == pdTRUE;
}

static void handle_tx(const gateway_tx_req_t *req, const lora_config_t *base) {
    lora_config_t radio = req->has_radio ? req->radio : *base;
    if (req->has_radio) {
        lora_configure(&radio);
    }

    uint32_t airtime = lora_airtime_ms(&radio, req->len);
    bool ok = lora_send_packet(req->data, req->len, airtime * 2 + 1000);
    if (ok) {
        config_inc_tx();
    }

    if (!ok) {
        // A TX timeout usually means the radio reset itself; restore it.
        config_inc_radio_reset();
        lora_recover(base);
    } else if (req->has_radio) {
        lora_configure(base); // back to the configured receive settings
    }

    record_tx(req->id, ok, airtime);
    mqtt_client_publish_tx_result(req->id, ok, airtime, ok ? NULL : "tx timeout");
}

/* Log-safe rendering of a received payload: as text in quotes when every byte is
 * printable ASCII, otherwise as hex. Radio noise and binary payloads must not put raw
 * bytes into the log (it is embedded in the web page and published on MQTT), and a
 * zero byte must not cut the line short. Long payloads end in "...". */
static void format_payload_for_log(const uint8_t *data, size_t len, char *out, size_t out_len) {
    if (out_len == 0) return;
    out[0] = '\0';
    if (out_len < 6) return;  /* room for at least "" or one hex byte plus "..." */

    bool printable = true;
    for (size_t i = 0; i < len; i++) {
        if (data[i] < 0x20 || data[i] > 0x7E) { printable = false; break; }
    }

    size_t pos = 0;
    if (printable) {
        size_t room = out_len - 3;          /* two quotes + terminator */
        bool cut = len > room;
        size_t n = cut ? room - 3 : len;    /* leave space for "..." */
        out[pos++] = '"';
        memcpy(out + pos, data, n);
        pos += n;
        out[pos++] = '"';
        if (cut) { memcpy(out + pos, "...", 3); pos += 3; }
        out[pos] = '\0';
    } else {
        static const char hex[] = "0123456789ABCDEF";
        size_t max_bytes = (out_len - 1) / 2;
        bool cut = len > max_bytes;
        size_t n = cut ? (out_len - 1 - 3) / 2 : len;
        for (size_t i = 0; i < n; i++) {
            out[pos++] = hex[data[i] >> 4];
            out[pos++] = hex[data[i] & 0x0F];
        }
        if (cut) { memcpy(out + pos, "...", 3); pos += 3; }
        out[pos] = '\0';
    }
}

void lora_gateway_task(void *pvParameters) {
    s_task = xTaskGetCurrentTaskHandle();
    LOGI(TAG, "Starting LoRa Gateway");

    lora_config_t lora_cfg;
    uint32_t applied_rev = config_get_lora(&lora_cfg);

    if (lora_init(&lora_cfg) && lora_check_connection()) {
        LOGI(TAG, "LoRa Gateway initialization complete.");
    } else {
        LOGE(TAG, "LoRa Gateway initialization failed.");
        vTaskDelete(NULL);
        return;
    }
    s_radio_ready = true;

    // --- Boot test transmission ---
    const char *msg = "Hello World!";
    if (lora_send_packet((const uint8_t*)msg, strlen(msg), 10000)) {
        config_inc_tx();
    } else {
        config_inc_radio_reset();
        lora_recover(&lora_cfg);
    }

    LOGI(TAG, "LoRa Gateway RX Mode");

    // Max LoRa payload is 255 bytes; +1 for the terminator used when logging.
    static uint8_t rx_buf[256];
    static gateway_tx_req_t tx_req;
    uint32_t seq = 0;
    TickType_t last_check = xTaskGetTickCount();

    while (1) {
        // Apply settings saved from the web UI / MQTT without a reboot.
        uint32_t rev = config_get_lora(&lora_cfg);
        if (rev != applied_rev) {
            applied_rev = rev;
            if (lora_configure(&lora_cfg)) {
                LOGI(TAG, "LoRa settings applied");
            }
        }

        // Detect a radio that silently reset (brown-out) and would otherwise stay deaf.
        if (xTaskGetTickCount() - last_check >= pdMS_TO_TICKS(HEALTH_CHECK_MS)) {
            last_check = xTaskGetTickCount();
            uint8_t op;
            if (!lora_radio_ok(&op)) {
                LOGW(TAG, "Radio lost its state (RegOpMode=0x%02X), re-initializing", op);
                config_inc_radio_reset();
                lora_recover(&lora_cfg);
            }
        }

        // Downlinks queued from MQTT
        while (xQueueReceive(s_tx_queue, &tx_req, 0) == pdTRUE) {
            handle_tx(&tx_req, &lora_cfg);
        }

        uint8_t rx_len = 0;
        lora_rx_info_t info = {0};

        // The radio stays in RX continuous between calls, so nothing arriving between
        // polls is dropped.
        if (lora_receive_packet(rx_buf, sizeof(rx_buf) - 1, &rx_len, &info, RX_POLL_MS)) {
            rx_buf[rx_len] = '\0';
            config_inc_rx();
            seq++;
            static char payload_log[72];  // static: keeps it off the LoRa task's stack
            format_payload_for_log(rx_buf, rx_len, payload_log, sizeof(payload_log));
            LOGI(TAG, "Payload (%u bytes): %s", (unsigned)rx_len, payload_log);
            record_rx(seq, rx_buf, rx_len, &info);

            if (mqtt_client_is_connected()) {
                mqtt_rx_meta_t meta = {
                    .seq = seq,
                    .rssi = info.rssi_dbm,
                    .snr = info.snr_db,
                    .crc_present = info.crc_present,
                    .freq_hz = lora_cfg.frequency_hz,
                    .sf = (uint8_t)lora_cfg.sf,
                    .bw_hz = lora_bw_hz(lora_cfg.bw),
                    .cr = (uint8_t)lora_cfg.cr,
                };
                mqtt_client_publish_lora_packet(rx_buf, rx_len, &meta);
            }
        }
    }
}

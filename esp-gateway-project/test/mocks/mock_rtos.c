/* FreeRTOS, logging and system stand-ins for single-threaded host tests. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_system.h"
#include "mocks.h"

uint32_t g_mock_ms = 0;
void (*g_mock_delay_hook)(uint32_t ms) = NULL;

void vTaskDelay(TickType_t ticks) {
    uint32_t ms = ticks * portTICK_PERIOD_MS;
    g_mock_ms += ms;
    if (g_mock_delay_hook) g_mock_delay_hook(ms);
}

/* Mutex: count outstanding takes so tests can check every lock is released. */
int g_mock_mutex_depth = 0;
static int s_mutex_obj;

SemaphoreHandle_t xSemaphoreCreateMutex(void) { return &s_mutex_obj; }

BaseType_t xSemaphoreTake(SemaphoreHandle_t m, TickType_t wait) {
    (void)wait;
    if (m == NULL) return pdFALSE;
    g_mock_mutex_depth++;
    return pdTRUE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t m) {
    if (m == NULL) return pdFALSE;
    g_mock_mutex_depth--;
    return pdTRUE;
}

/* Logging: keep the last error/warning text, print nothing unless MOCK_LOG_VERBOSE is set. */
char g_mock_last_error[256];
int g_mock_error_count = 0;

static void vlog(esp_log_level_t level, const char *tag, const char *fmt, va_list ap) {
    char msg[200];
    vsnprintf(msg, sizeof(msg), fmt, ap);
    if (level == ESP_LOG_ERROR) {
        snprintf(g_mock_last_error, sizeof(g_mock_last_error), "%s: %s", tag, msg);
        g_mock_error_count++;
    }
    if (getenv("MOCK_LOG_VERBOSE")) printf("    [log %d] %s: %s\n", level, tag, msg);
}

void stub_log(esp_log_level_t level, const char *tag, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vlog(level, tag, fmt, ap);
    va_end(ap);
}

/* logger.h's LOGx macros call this (logger.c itself needs the web log ring). */
void logger_log(esp_log_level_t level, const char *tag, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vlog(level, tag, fmt, ap);
    va_end(ap);
}

uint8_t g_mock_mac[6] = { 0xc8, 0xc9, 0xa3, 0x97, 0xc9, 0x64 };

esp_err_t esp_read_mac(uint8_t *mac, esp_mac_type_t type) {
    (void)type;
    memcpy(mac, g_mock_mac, 6);
    return ESP_OK;
}

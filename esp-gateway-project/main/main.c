#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "esp_system.h"

// Application module drivers
#include "sk9822.h"
#include "lora.h"
#include "webserver.h"
#include "mqtt_manager.h"
#include "logger.h"
#include "configuration.h"
#include "gateway.h"

static const char *TAG = "gateway_main";

static void hsv_to_rgb(uint16_t h, uint8_t s, uint8_t v, uint8_t *r, uint8_t *g, uint8_t *b) {
    uint8_t region = h / 43;
    uint8_t remainder = (h - (region * 43)) * 6;
    uint8_t p = (v * (255 - s)) >> 8;
    uint8_t q = (v * (255 - ((s * remainder) >> 8))) >> 8;
    uint8_t t = (v * (255 - ((s * (255 - remainder)) >> 8))) >> 8;

    switch (region) {
        case 0: *r = v; *g = t; *b = p; break;
        case 1: *r = q; *g = v; *b = p; break;
        case 2: *r = p; *g = v; *b = t; break;
        case 3: *r = p; *g = q; *b = v; break;
        case 4: *r = t; *g = p; *b = v; break;
        default: *r = v; *g = p; *b = q; break;
    }
}

void led_status_task(void *pvParameters) {
    sk9822_init();
    uint16_t hue = 0;
    
    while (1) {
        led_config_t led_cfg;
        config_get_led(&led_cfg);

        switch (led_cfg.mode) {
            case LED_MODE_OFF:
                sk9822_set_color(0, 0, 0, 0);
                break;

            case LED_MODE_SOLID:
                sk9822_set_color(led_cfg.r, led_cfg.g, led_cfg.b, led_cfg.brightness);
                break;

            case LED_MODE_RAINBOW:
            default: {
                uint8_t r, g, b;
                // Full HSV value: dimming is done by the SK9822's 5-bit global
                // brightness (0-31). Passing brightness as V as well applied it twice
                // and on the wrong scale, leaving the rainbow almost black.
                hsv_to_rgb(hue, 255, 255, &r, &g, &b);
                sk9822_set_color(r, g, b, led_cfg.brightness);
                hue = (hue + 5) % 256;
                break;
            }
        }

        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

void network_init_task(void *pvParameters) {
    vTaskDelay(pdMS_TO_TICKS(500));

    LOGI(TAG, "Starting webserver");

    wifi_init_apsta();
    start_webserver();

    vTaskDelete(NULL);
}

void app_main(void) {
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    app_log_init();
    config_init();
    mqtt_client_init();
    gateway_init();

    LOGI(TAG, "Free heap before network init: %d bytes", (unsigned int)esp_get_free_heap_size());

    xTaskCreate(&network_init_task, "net_init", 4096, NULL, 5, NULL);
    xTaskCreate(&led_status_task, "led_task", 1024, NULL, 4, NULL);
    xTaskCreate(&lora_gateway_task, "lora_task", 4096, NULL, 3, NULL);
    // Named "mqtt_mgr": esp-mqtt's own client task is already called "mqtt_task".
    xTaskCreate(&mqtt_task, "mqtt_mgr", 5120, NULL, 3, NULL);

    LOGI(TAG, "Free heap after tasks created: %d bytes", (unsigned int)esp_get_free_heap_size());

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}
#ifndef STUB_ESP_ERR_H
#define STUB_ESP_ERR_H
typedef int esp_err_t;
#define ESP_OK                     0
#define ESP_FAIL                  -1
#define ESP_ERR_INVALID_ARG       0x102
#define ESP_ERR_INVALID_SIZE      0x104
#define ESP_ERR_NVS_BASE          0x1100
#define ESP_ERR_NVS_NOT_FOUND     (ESP_ERR_NVS_BASE + 0x02)
#define ESP_ERR_NVS_INVALID_NAME  (ESP_ERR_NVS_BASE + 0x08)
#define ESP_ERR_NVS_INVALID_LENGTH (ESP_ERR_NVS_BASE + 0x0c)
#endif

#ifndef STUB_SPI_H
#define STUB_SPI_H
#include <stdint.h>
#include "esp_err.h"
#define WORD_ALIGNED_ATTR __attribute__((aligned(4)))
typedef enum { CSPI_HOST = 0, HSPI_HOST = 1 } spi_host_t;
#define SPI_2MHz_DIV 40
typedef struct { uint32_t cs_en; } spi_interface_t;
typedef struct {
    spi_interface_t interface;
    uint32_t clk_div;
} spi_config_t;
typedef struct {
    uint16_t *cmd;
    uint32_t *addr;
    uint32_t *mosi;
    uint32_t *miso;
    struct { uint32_t cmd, addr, mosi, miso; } bits;
} spi_trans_t;
esp_err_t spi_init(spi_host_t host, spi_config_t *cfg);
esp_err_t spi_trans(spi_host_t host, spi_trans_t *trans);
#endif

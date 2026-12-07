#ifndef STUB_SPI_STRUCT_H
#define STUB_SPI_STRUCT_H
#include <stdint.h>
typedef struct { struct { volatile uint32_t usr; } cmd; } spi_dev_t;
extern spi_dev_t SPI1;
#endif

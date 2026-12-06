#ifndef STUB_SEMPHR_H
#define STUB_SEMPHR_H
#include "freertos/FreeRTOS.h"
/* Single-threaded tests: the mutex only checks that take/give are balanced. */
SemaphoreHandle_t xSemaphoreCreateMutex(void);
BaseType_t xSemaphoreTake(SemaphoreHandle_t m, TickType_t wait);
BaseType_t xSemaphoreGive(SemaphoreHandle_t m);
#endif

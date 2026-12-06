#ifndef STUB_TASK_H
#define STUB_TASK_H
#include "freertos/FreeRTOS.h"
/* Implemented in mocks/mock_rtos.c; advances a mock clock instead of sleeping. */
void vTaskDelay(TickType_t ticks);
#endif

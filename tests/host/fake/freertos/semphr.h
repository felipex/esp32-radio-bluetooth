#pragma once
typedef void *SemaphoreHandle_t;
SemaphoreHandle_t xSemaphoreCreateMutex(void);
/* fail the test if the lock is taken twice, which would hang the board */
int xSemaphoreTake(SemaphoreHandle_t lock, TickType_t wait);
int xSemaphoreGive(SemaphoreHandle_t lock);

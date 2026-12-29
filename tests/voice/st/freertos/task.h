#pragma once
#include "FreeRTOS.h"
void vTaskDelay(uint32_t); int xTaskCreate(void(*)(void*),const char*,uint32_t,void*,int,void*); void vTaskDelete(void*);

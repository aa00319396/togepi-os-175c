#pragma once
#include "FreeRTOS.h"
static inline void vTaskDelay(int x){(void)x;}
#define xTaskCreate(f,n,s,a,p,h) ((void)(f),1)
#define vTaskDelete(x)

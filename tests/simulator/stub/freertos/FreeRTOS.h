#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#define pdMS_TO_TICKS(x) (x)
#define portMAX_DELAY 0xffffffffu
#define pdTRUE 1
typedef int BaseType_t; typedef uint32_t TickType_t; typedef void* QueueHandle_t; typedef void* SemaphoreHandle_t; typedef void* TaskHandle_t;

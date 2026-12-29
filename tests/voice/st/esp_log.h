#pragma once
#include <stdio.h>
#include <esp_err.h>
#define ESP_LOGI(t,...) do{(void)t;}while(0)
#define ESP_LOGW(t,...) do{(void)t;printf("W ");printf(__VA_ARGS__);printf("\n");}while(0)
#define ESP_LOGE ESP_LOGW

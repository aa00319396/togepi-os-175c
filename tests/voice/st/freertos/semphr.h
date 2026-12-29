#pragma once
#define xSemaphoreCreateMutex() ((void*)1)
#define xSemaphoreTake(a,b) (void)(a)
#define xSemaphoreGive(a) (void)(a)

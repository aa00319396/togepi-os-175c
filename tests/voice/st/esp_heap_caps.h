#pragma once
#include <stdlib.h>
#include <stdint.h>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define heap_caps_malloc(n,c) malloc(n)
#define heap_caps_calloc(a,b,c) calloc(a,b)
extern size_t sim_free; 
#define heap_caps_get_free_size(c) sim_free

#pragma once
#include <esp_err.h>
#include <stdbool.h>
#include <stddef.h>
typedef struct{const char*base_path,*partition_label;bool format_if_mount_failed,dont_mount;}esp_vfs_littlefs_conf_t;
static inline int esp_vfs_littlefs_register(void*c){return 0;} static inline int esp_littlefs_info(const char*a,size_t*b,size_t*c){return 0;}

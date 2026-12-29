#pragma once
#include <esp_err.h>
#include <stddef.h>
typedef int nvs_handle_t; enum{NVS_READONLY,NVS_READWRITE};
int nvs_get_str(int,const char*,char*,size_t*);int nvs_set_str(int,const char*,const char*);int nvs_erase_key(int,const char*);int nvs_open(const char*,int,nvs_handle_t*);int nvs_set_blob(int,const char*,const void*,size_t);int nvs_get_blob(int,const char*,void*,size_t*);int nvs_commit(int);void nvs_close(int);

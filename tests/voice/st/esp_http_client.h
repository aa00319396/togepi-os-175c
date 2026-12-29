#pragma once
#include <esp_err.h>
#include <stdint.h>
#include <stdbool.h>
typedef void* esp_http_client_handle_t; typedef enum{HTTP_METHOD_GET,HTTP_METHOD_POST}esp_http_client_method_t; enum{HTTP_EVENT_ON_HEADER=4};
typedef struct{int event_id;void*user_data;char*header_key,*header_value;}esp_http_client_event_t;
typedef struct{const char*url;esp_http_client_method_t method;int timeout_ms;esp_err_t(*crt_bundle_attach)(void*);esp_err_t(*event_handler)(esp_http_client_event_t*);void*user_data;int buffer_size,buffer_size_tx;bool disable_auto_redirect;}esp_http_client_config_t;
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t*);esp_err_t esp_http_client_open(void*,int);int esp_http_client_write(void*,const char*,int);int64_t esp_http_client_fetch_headers(void*);int esp_http_client_get_status_code(void*);int esp_http_client_read(void*,char*,int);esp_err_t esp_http_client_close(void*);esp_err_t esp_http_client_cleanup(void*);esp_err_t esp_http_client_set_header(void*,const char*,const char*);

/* tiny test-only stand-in: flat string/bool/number fields */
#pragma once
#include <stdbool.h>
#include <stddef.h>
typedef struct cJSON{struct cJSON*next,*child;int type;char*valuestring,*string;double valuedouble;}cJSON;
cJSON*cJSON_Parse(const char*);cJSON*cJSON_GetObjectItem(const cJSON*,const char*);cJSON*cJSON_CreateObject(void);cJSON*cJSON_AddStringToObject(cJSON*,const char*,const char*);char*cJSON_PrintUnformatted(const cJSON*);void cJSON_Delete(cJSON*);void cJSON_free(void*);
#define cJSON_IsString(x) ((x)&&(x)->type==1)
#define cJSON_IsTrue(x) ((x)&&(x)->type==2)
#define cJSON_IsNumber(x) ((x)&&(x)->type==3)
#define cJSON_ArrayForEach(e,a) for(e=(a)?(a)->child:NULL;e;e=e->next)

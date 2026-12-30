#define _GNU_SOURCE
#include "togepi_cloud.c"
#include <ctype.h>
static cJSON*mk(int t,const char*k,const char*v){cJSON*c=calloc(1,sizeof*c);c->type=t;c->string=k?strdup(k):0;c->valuestring=v?strdup(v):0;return c;}
cJSON*cJSON_CreateObject(void){return mk(0,0,0);} cJSON*cJSON_AddStringToObject(cJSON*o,const char*k,const char*v){cJSON*c=mk(1,k,v);cJSON**p=&o->child;while(*p)p=&(*p)->next;*p=c;return c;}
char*cJSON_PrintUnformatted(const cJSON*o){char*b=calloc(1,9000);strcat(b,"{");for(cJSON*c=o->child;c;c=c->next){strcat(b,"\"");strcat(b,c->string);strcat(b,"\":\"");strcat(b,c->valuestring);strcat(b,c->next?"\",":"\"");}strcat(b,"}");return b;}
void cJSON_Delete(cJSON*o){if(!o)return;cJSON_Delete(o->child);cJSON_Delete(o->next);free(o->string);free(o->valuestring);free(o);} void cJSON_free(void*p){free(p);}
cJSON*cJSON_GetObjectItem(const cJSON*o,const char*k){if(!o)return 0;for(cJSON*c=o->child;c;c=c->next)if(!strcmp(c->string,k))return c;return 0;}
cJSON*cJSON_Parse(const char*s){if(*s!='{')return 0;cJSON*o=mk(0,0,0);cJSON**t=&o->child;s++;while(*s&&*s!='}'){char k[64]={0},v[600]={0};s=strchr(s,'"');if(!s)break;const char*e=strchr(s+1,'"');memcpy(k,s+1,e-s-1);s=strchr(e,':')+1;int ty=0;if(*s=='"'){e=strchr(s+1,'"');memcpy(v,s+1,e-s-1);ty=1;s=e+1;}else{ty=!strncmp(s,"true",4)?2:0;while(*s&&*s!=','&&*s!='}')s++;}*t=mk(ty,k,v);t=&(*t)->next;}return o;}
size_t sim_free=6000000;static int64_t us=1;int64_t esp_timer_get_time(void){return us;} void vTaskDelay(uint32_t ms){us+=ms*1000;} int xTaskCreate(void(*f)(void*),const char*n,uint32_t s,void*a,int p,void*h){(void)worker;return 1;}
QueueHandle_t xQueueCreate(int a,int b){return (void*)1;}static int posted=-1;int xQueueSend(QueueHandle_t q,const void*d,uint32_t w){posted=*(const int*)d;return 1;}int xQueueReceive(QueueHandle_t q,void*d,uint32_t w){return 0;}int uxQueueMessagesWaiting(QueueHandle_t q){return 0;}
int nvs_open(const char*a,int m,int*h){*h=1;return 0;}void nvs_close(int h){} int nvs_commit(int h){return 0;} int nvs_erase_key(int h,const char*k){return -1;} static bool haveurl=true;
int nvs_get_str(int h,const char*k,char*o,size_t*n){if(!strcmp(k,"url")&&haveurl){strcpy(o,"https://script.google.com/x/exec");return 0;}if(!strcmp(k,"secret")){strcpy(o,"pw");return 0;}return -1;}
int esp_crt_bundle_attach(void*c){return 0;}
static const char*B="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
int mbedtls_base64_encode(unsigned char*d,size_t cap,size_t*o,const unsigned char*s,size_t n){size_t k=0;for(size_t i=0;i<n;i+=3){unsigned v=s[i]<<16|(i+1<n?s[i+1]<<8:0)|(i+2<n?s[i+2]:0);d[k++]=B[v>>18];d[k++]=B[v>>12&63];d[k++]=i+1<n?B[v>>6&63]:'=';d[k++]=i+2<n?B[v&63]:'=';}if(k>=cap)abort();*o=k;return 0;}
static char body[700000];static int blen,declared,rpos;static bool get;static esp_http_client_config_t cc;static char ttsb[300000],lastaction[20];static int nreq,httpfail;
static const char*VR="{\"ok\":true,\"heard\":\"五分鐘後提醒我\",\"reply\":\"好，五分鐘後叫你！\",\"cmd\":\"timer\",\"arg\":\"300|提醒\",\"follow\":false}";
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t*c){cc=*c;get=c->method==HTTP_METHOD_GET;rpos=0;if(!get)blen=0;nreq++;if(get&&strcmp(c->url,"https://googleusercontent/echo"))printf("**FAIL** redirect url %s\n",c->url);return (void*)1;}
esp_err_t esp_http_client_open(void*c,int n){if(httpfail)return -1;declared=n;return 0;}int esp_http_client_write(void*c,const char*p,int n){int k=n>700?700:n;memcpy(body+blen,p,k);blen+=k;return k;}
int64_t esp_http_client_fetch_headers(void*c){if(!get){body[blen]=0;if(blen!=declared)printf("**FAIL** length %d %d\n",blen,declared);sscanf(body,"{\"action\":\"%19[^\"]",lastaction);esp_http_client_event_t e={HTTP_EVENT_ON_HEADER,cc.user_data,"Location","https://googleusercontent/echo"};cc.event_handler(&e);}return 0;}
int esp_http_client_get_status_code(void*c){return get?200:302;} int esp_http_client_read(void*c,char*b,int n){const char*s=!strcmp(lastaction,"tts")?ttsb:VR;int l=strlen(s)-rpos;if(l>n)l=n;if(l>1000)l=1000;memcpy(b,s+rpos,l);rpos+=l;return l;}
esp_err_t esp_http_client_close(void*c){return 0;}esp_err_t esp_http_client_cleanup(void*c){return 0;}esp_err_t esp_http_client_set_header(void*c,const char*k,const char*v){return 0;}
static bool on=true,muted;void togepi_hw_get_status(hw_status_t*o){memset(o,0,sizeof*o);o->wifi_connected=on;}bool togepi_hw_is_muted(void){return muted;}void togepi_hw_play_tone(uint32_t a,uint32_t b){}void togepi_hw_audio_hold(bool b){}
static int mpos,talk_from,talk_to;bool togepi_hw_mic_open(void){mpos=0;return true;}void togepi_hw_mic_close(void){}
bool togepi_hw_mic_read(int16_t*o,int n){for(int i=0;i<n;i++,mpos++){float t=mpos/16000.0f;float a=(t>talk_from/10.0f&&t<talk_to/10.0f)?3000:0;o[i]=(int16_t)(a*sinf(t*1500)+(rand()%80)-40+200);}us+=n*1000000LL/16000;return true;}
static size_t slen;static uint8_t s0;static int busy;void togepi_hw_play_speech(const uint8_t*u,size_t n){slen=n;s0=u[0];busy=3;}bool togepi_hw_speech_busy(void){return busy-->0;}void togepi_hw_stop_speech(void){busy=0;}
void togepi_hw_wifi_kick(void){}void togepi_hw_wifi_boot(void){}void togepi_hw_start_wifi_portal(void){}void togepi_hw_restart(bool b){}bool togepi_hw_setup_mode(void){return false;}bool togepi_hw_ble_allowed(void){return true;}void togepi_hw_stage(hw_stage_t s){}void togepi_hw_portal_timeout(void){}void togepi_ancs_start(void){}
#define CHECK(c) printf("%s %s\n",(c)?"PASS":"**FAIL**",#c)
int main(void){voice_info_t v;voice_cmd_t c;togepi_cloud_init();
 {uint8_t raw[9000];for(int i=0;i<9000;i++)raw[i]=i*7+3;size_t o;mbedtls_base64_encode((unsigned char*)ttsb,sizeof ttsb,&o,raw,9000);ttsb[o]=0;}
 talk_from=10;talk_to=30;togepi_voice_start("飽食80");CHECK(posted==CLOUD_JOB_VOICE);run_voice();togepi_voice_get(&v);CHECK(v.state==VOICE_DONE);CHECK(!strcmp(v.heard,"五分鐘後提醒我"));CHECK(togepi_voice_take_cmd(&c)&&!strcmp(c.name,"timer")&&!strcmp(c.arg,"300|提醒"));CHECK(slen==9000&&s0==3);CHECK(nreq==4);
 int64_t t0=us;talk_from=10;talk_to=30;togepi_voice_start("x");int b=record_speech(s_voice_gen);float sec=b/32000.0f;printf("kept %.2fs of audio, stopped %.2fs after start\n",sec,(us-t0)/1e6);CHECK(sec>2.0&&sec<2.9);CHECK((us-t0)/1e6<4.8);
 talk_from=talk_to=999;togepi_voice_start("x");run_voice();togepi_voice_get(&v);CHECK(v.state==VOICE_ERROR);puts(v.reply);
 talk_from=5;talk_to=300;togepi_voice_start("x");b=record_speech(s_voice_gen);CHECK(b<=MAX_REC_S*32000&&b>300000);
 talk_to=20;on=false;togepi_voice_start("x");run_voice();togepi_voice_get(&v);CHECK(v.state==VOICE_ERROR);puts(v.reply);on=true;
 haveurl=false;togepi_voice_start("x");run_voice();togepi_voice_get(&v);puts(v.reply);CHECK(v.state==VOICE_ERROR);haveurl=true;httpfail=1;togepi_voice_start("x");run_voice();togepi_voice_get(&v);puts(v.reply);CHECK(v.state==VOICE_ERROR);httpfail=0;
 muted=true;slen=0;togepi_voice_start("x");run_voice();togepi_voice_get(&v);CHECK(v.state==VOICE_DONE&&slen==0);togepi_voice_cancel();togepi_voice_get(&v);CHECK(v.state==VOICE_IDLE);return 0;}

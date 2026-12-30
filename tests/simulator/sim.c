/* Host test: the real app_main.c + gfx on the real LVGL, hardware mocked */
#include <stdint.h>
#include <stdlib.h>
#include <time.h>
#include <sys/time.h>
static time_t sim_epoch=1798544400-0; static int64_t clk=1000000;
static time_t sim_time(time_t*o){time_t v=sim_epoch+clk/1000000; if(o)*o=v; return v;}
#define time(x) sim_time(x)
#include "app_main.c"
size_t sim_free=6000000;
int64_t esp_timer_get_time(void){return clk;}
static uint8_t blob[512];static size_t blobn;
int nvs_open(const char*a,int m,nvs_handle_t*h){*h=1;return 0;} int nvs_commit(int h){return 0;} void nvs_close(int h){}
int nvs_set_blob(int h,const char*k,const void*d,size_t n){memcpy(blob,d,n);blobn=n;return 0;}
int nvs_get_blob(int h,const char*k,void*d,size_t*n){if(!blobn)return -1; if(d)memcpy(d,blob,blobn);*n=blobn;return 0;}
static hw_status_t hs={.battery_pct=76,.screen_on=true}; static hw_event_t evq[8];static int evn; static bool mut; static uint32_t stp; static int bright;
static char lastcry[40]; static int tones;
bool togepi_hw_init(void){return true;} void togepi_hw_lock(void){} void togepi_hw_unlock(void){}
void togepi_hw_display_on(bool on){hs.screen_on=on;} bool togepi_hw_display_is_on(void){return hs.screen_on;} void togepi_hw_set_brightness(int p){bright=p;}
void togepi_hw_play_cry(const char*s){snprintf(lastcry,40,"%s",s);char p[80];snprintf(p,80,"/assets/sfx/%s.wav",s);FILE*f=fopen(p,"rb");if(!f)printf("MISSING CRY %s\n",s);else fclose(f);} void togepi_hw_play_tone(uint32_t f,uint32_t d){tones++;}
void togepi_hw_set_muted(bool m){mut=m;} bool togepi_hw_is_muted(void){return mut;}
hw_event_t togepi_hw_poll_event(void){if(!evn)return 0;hw_event_t e=evq[0];memmove(evq,evq+1,sizeof(evq)-sizeof(evq[0]));evn--;return e;}
void togepi_hw_get_status(hw_status_t*o){*o=hs;} void togepi_hw_set_volume(int v){} int togepi_hw_get_volume(void){return 75;}

uint32_t togepi_hw_take_steps(void){uint32_t s=stp;stp=0;return s;}
static ancs_note_t note;static bool hasnote; bool togepi_ancs_take(ancs_note_t*o){if(!hasnote)return false;*o=note;hasnote=false;return true;}
static bool SETUP;static const char*NOTE="";bool togepi_hw_setup_mode(void){return SETUP;} const char*togepi_hw_crash_note(void){return NOTE;}
static cloud_job_t lastjob=-1; void togepi_cloud_post(cloud_job_t j){lastjob=j;}
static voice_info_t vi;static voice_cmd_t vc;static bool hasvc;static int vstarts;
void togepi_voice_start(const char*c){memset(&vi,0,sizeof vi);vi.state=VOICE_LISTENING;vstarts++;printf("ctx: %s\n",c);} void togepi_voice_finish(void){vi.state=VOICE_THINKING;} void togepi_voice_cancel(void){vi.state=VOICE_IDLE;}
void togepi_voice_get(voice_info_t*o){*o=vi;} bool togepi_voice_take_cmd(voice_cmd_t*o){if(!hasvc)return false;*o=vc;hasvc=false;return true;}
static agenda_t ag; void togepi_agenda_get(agenda_t*o){*o=ag;}
/* display */
static uint16_t scr[466*466];static lv_point_t tp;static bool down;
static void flush(lv_display_t*d,const lv_area_t*a,uint8_t*p){int w=a->x2-a->x1+1;for(int y=a->y1;y<=a->y2;y++){memcpy(&scr[y*466+a->x1],p,w*2);p+=w*2;}lv_display_flush_ready(d);}
static void rd(lv_indev_t*i,lv_indev_data_t*d){d->point=tp;d->state=down?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;}
static uint32_t tick(void){return clk/1000;}
static void run(int ms){for(int k=0;k<ms;k+=10){clk+=10000;lv_timer_handler();}}
static void tap(int x,int y){tp.x=x;tp.y=y;down=true;run(80);down=false;run(150);}
static void key(hw_event_t e){evq[evn++]=e;run(120);}
static void shot(const char*n){run(200);char p[200];snprintf(p,200,"shots/%s.ppm",n);FILE*f=fopen(p,"wb");fprintf(f,"P6 466 466 255\n");for(int y=0;y<466;y++)for(int x=0;x<466;x++){uint16_t c=scr[y*466+x];uint8_t r[3]={(c>>11)*255/31,((c>>5)&63)*255/63,(c&31)*255/31};if((x-233)*(x-233)+(y-233)*(y-233)>233*233)r[0]=r[1]=r[2]=40;fwrite(r,1,3,f);}fclose(f);}
#define CHECKQ(c) do{if(!(c)){printf("**FAIL** %s\n",#c);exit(1);}}while(0)
#define CHECK(c) do{printf("%s  %s\n",(c)?"PASS":"**FAIL**",#c);}while(0)
int main(void){setenv("TZ","CST-8",1);tzset();setvbuf(stdout,0,_IONBF,0);
 lv_init();lv_tick_set_cb(tick);lv_display_t*d=lv_display_create(466,466);static uint8_t b[466*48*2];lv_display_set_flush_cb(d,flush);lv_display_set_buffers(d,b,NULL,sizeof b,LV_DISPLAY_RENDER_MODE_PARTIAL);lv_indev_t*in=lv_indev_create();lv_indev_set_type(in,LV_INDEV_TYPE_POINTER);lv_indev_set_read_cb(in,rd);
 /* old v1.8 save: shorter blob */
 save_state_t o=g;o.coins=777;o.friendship=150;blobn=offsetof(save_state_t,steps_today);memcpy(blob,&o,blobn);
 { struct tm t={.tm_year=126,.tm_mon=11,.tm_mday=29,.tm_hour=10,.tm_min=8};sim_epoch=mktime(&t);} 
 app_main();CHECK(g.coins==777);CHECK(g.brightness==85);
 hs.usb_plugged=true;run(1500);shot("01_room");CHECK(g.season==3);
 key(HW_EVT_BOOT_SHORT);CHECK(s_overlay);shot("02_care");
 key(HW_EVT_BOOT_SHORT);CHECK(!s_overlay);
 key(HW_EVT_BOOT_LONG);shot("03_os");
 tap(150,114);CHECK(s_voice_ui);shot("04_listen_idle");vi.level=70;vi.speech_heard=true;run(500);shot("05_listen");
 vi.state=VOICE_THINKING;shot("06_think");
 strcpy(vi.heard,"明天會下雨嗎？順便提醒我帶傘");strcpy(vi.reply,"明天降雨機率六成，大概十四到十九度，出門記得帶傘，也多穿一件外套喔！我已經幫你設好提醒了，放心去忙吧，需要我再叫我一聲。");vi.state=VOICE_SPEAKING;shot("07_speak");
 vc=(voice_cmd_t){"timer","300|泡麵"};hasvc=true;run(100);CHECK(s_timer_end_ms>0);CHECK(!strcmp(s_timer_name,"泡麵"));
 vc=(voice_cmd_t){"bath",""};hasvc=true;run(200);CHECK(!s_bath);vi.state=VOICE_DONE;run(1200);CHECK(s_bath);CHECK(!s_voice_ui);shot("08_bath");
 g.status=2;g.poops=2;down=true;for(int i=0;i<200&&s_bath;i++){tp.x=233+(i%9);tp.y=310;run(30);}down=false;run(100);CHECK(!s_bath);CHECK(g.status==2);CHECK(g.poops==2);
 g.poops=0;do_dock(2);run(100);CHECK(g.status==0);shot("09_center");tap(233,428);CHECK(s_loc==LOC_ROOM);
 g.lights_off=1;s_in_bed=true;s_want_bed=true;shot("10_night");do_feed(0);run(300);CHECK(!s_in_bed&&!g.lights_off&&s_food_item==0);g.hunger=50;run(9000);CHECK(g.hunger>50);
 int c0=g.items[3];g.energy=100;do_feed(3);CHECK(g.items[3]==c0);
 for(int i=0;i<300;i++)add_item(1,1);CHECK(g.items[1]==99);
 g.stage=1;g.friendship=150;open_status_menu();shot("11_status");tap(310,297);CHECK(g.stage==1);shot("12_toast_over_menu");CHECK(!lv_obj_has_flag(s_toast_lbl,LV_OBJ_FLAG_HIDDEN));
 g.friendship=210;tap(310,297);CHECK(g.stage==2);run(1500);shot("13_stage2");
 g.lights_off=0;do_sleep();run(9000);shot("14_stage2_sleep");CHECK(s_in_bed);wake_pet();
 start_guess_game();shot("15_guess");key(HW_EVT_BOOT_SHORT);CHECK(s_mode==MODE_PET);
 start_berry_game();int64_t t0=now_ms();run(600);shot("72_count");CHECK(s_mg_time==24.0f&&s_drop_cnt==0);s_mg_tx=300;run(5600);score_pop(2,300,300);shot("16_berry");while(s_mode==MODE_MINI_BERRY)run(100);int64_t el=now_ms()-t0;printf("berry %lld ms\n",(long long)el);CHECK(el>25500&&el<27800);CHECK(s_overlay);shot("16b_result");CHECK(g.best[0]>0||s_mg_score==0);tap(303,318);CHECK(!s_overlay);
 start_bubble_game();run(5600);score_pop(3,190,200);shot("17_bubble");s_mode=MODE_PET;g.stage=1;
 ag=(agenda_t){.valid=true,.n_events=2,.n_mails=1,.n_tasks=2};strcpy(ag.status,"10:08 更新");strcpy(ag.events[0].when,"12/29 14:00");strcpy(ag.events[0].title,"五年級會議");ag.events[0].ts=sim_time(0)+4000;strcpy(ag.events[1].when,"12/30 09:00");strcpy(ag.events[1].title,"量販店採買與整理教室");ag.events[1].ts=sim_time(0)+90000;strcpy(ag.tasks[0],"批改作業");strcpy(ag.tasks[1],"繳電話費");strcpy(ag.mails[0].from,"教務處");strcpy(ag.mails[0].text,"期末成績請於週五前登錄完成");
 {uint8_t os=g.eevee_everstone;(void)os;}
 key(HW_EVT_BOOT_LONG);shot("03_os");tap(317,266);CHECK(s_overlay&&s_mode==MODE_PET);shot("71_from_os_settings");close_overlay();
 {bool u=hs.usb_plugged;g.muted=0;key(HW_EVT_BOOT_LONG);tap(149,340);CHECK(g.muted==1&&mut);shot("77_muted");run(2500);close_overlay();run(700);shot("78_hud_muted");
 s_timer_end_ms=now_ms()+300;run(700);CHECK(s_alarm_until_ms!=0);{int lo=0,hi=0;for(int i=0;i<30;i++){run(60);if(bright==12)lo=1;if(bright==100)hi=1;}CHECK(lo&&hi);}close_overlay();
 key(HW_EVT_BOOT_LONG);tap(149,340);CHECK(g.muted==0&&!mut);tap(317,340);CHECK(!hs.screen_on&&s_doze&&!s_overlay);
 key(HW_EVT_LIFT_WAKE);CHECK(!hs.screen_on);strcpy(note.app,"jp.naver.line");note.is_call=false;hasnote=true;s_care_call=true;run(300);CHECK(!hs.screen_on&&!hasnote);
 tap(233,250);CHECK(hs.screen_on&&!s_doze);run(300);screen_set(false);s_doze=true;key(HW_EVT_BOOT_SHORT);CHECK(hs.screen_on&&!s_overlay);
 screen_set(false);s_doze=true;note.is_call=true;hasnote=true;run(300);CHECK(hs.screen_on&&s_overlay);note.is_call=false;close_overlay();
 screen_set(false);s_doze=true;s_timer_end_ms=now_ms()+300;run(700);CHECK(hs.screen_on&&s_alarm_until_ms);close_overlay();screen_set(false);key(HW_EVT_LIFT_WAKE);CHECK(hs.screen_on);hs.usb_plugged=u;}
 open_agenda();CHECK(lastjob==CLOUD_JOB_SYNC);shot("18_agenda");close_overlay();
 s_timer_end_ms=0;s_mode=MODE_WATCH;run(700);shot("19_watch");hs.usb_plugged=false;run(21000);CHECK(bright==25);tp=(lv_point_t){233,150};down=true;run(700);down=false;run(100);CHECK(s_voice_ui);key(HW_EVT_BOOT_SHORT);CHECK(!s_voice_ui);
 hs.usb_plugged=true;s_mode=MODE_PET;open_timer_menu();run(100);tap(125,197);run(300);shot("20_timer");close_overlay();run(61000);CHECK(s_overlay&&s_alarm_until_ms);shot("21_alarm");close_overlay();
 open_settings_menu();shot("22_settings");close_overlay();open_portal_screen();shot("23_portal");lastjob=-1;tap(233,304);CHECK(lastjob==CLOUD_JOB_OPEN_PORTAL);shot("74_restarting");close_overlay();SETUP=true;open_portal_screen();hs.portal_on=true;run(300);shot("75_setup");{bool u=hs.usb_plugged;hs.usb_plugged=false;run(90000);CHECK(hs.screen_on&&s_overlay);hs.usb_plugged=u;}lastjob=-1;tap(233,397);run(200);CHECK(lastjob==CLOUD_JOB_LEAVE_SETUP);SETUP=false;hs.portal_on=false;NOTE="上次異常：啟動熱點（電壓不足）";hs.free_ram_kb=87;open_settings_menu();shot("76_note");NOTE="";close_overlay();
 strcpy(note.app,"jp.naver.line");strcpy(note.title,"小美");strcpy(note.body,"明天早上八點校門口集合，記得帶水壺和帽子喔！車子八點十分準時出發。");hs.screen_on=false;hasnote=true;run(300);CHECK(hs.screen_on&&s_overlay);shot("24_note");run(26000);CHECK(!s_overlay);
 hs.usb_plugged=false;g.sleep_sec=30;run(35000);CHECK(!hs.screen_on);
 /* waking touch must not press anything */
 s_loc=LOC_HOME_EEVEE;tap(233,428);CHECK(hs.screen_on);CHECK(s_loc==LOC_HOME_EEVEE);run(300);shot("25_visit");
 open_pet_dock();run(65000);CHECK(!hs.screen_on&&!s_overlay);key(HW_EVT_BOOT_SHORT);CHECK(hs.screen_on&&!s_overlay);
 s_loc=LOC_ROOM;open_shop_menu();shot("26_shop");open_buddy_bond_menu();shot("27_gift");uint8_t pf=g.items[2];g.eevee_sylveon=0;g.buddy_bond[2]=50;tap(155,134);CHECK(g.items[2]==pf-1&&g.buddy_bond[2]==65&&!g.eevee_sylveon);g.items[2]=3;tap(155,134);CHECK(g.eevee_sylveon&&s_loc==LOC_HOME_EEVEE);
 
 uint32_t cs=g.coins;stp=40;run(200);CHECK(g.steps_today==40&&g.coins==cs+2);
 key(HW_EVT_FACE_DOWN);CHECK(!hs.screen_on);key(HW_EVT_PWR_SHORT);CHECK(hs.screen_on);

 if(s_overlay)close_overlay();g.status=0;g.energy=90;go_room();
 open_games_menu();shot("30_games");tap(233,149);CHECK(s_mode==MODE_MINI_BERRY);s_mode=MODE_PET;run(9000);
 /* day change, streak, missions */
 {g.streak=3;sim_epoch+=86400;run(6000);CHECK(g.streak==4&&g.steps_today==0);sim_epoch+=3*86400;run(6000);CHECK(g.streak==1);}
 {int id[3];mission_ids(id);CHECK(id[0]!=id[1]&&id[1]!=id[2]&&id[0]!=id[2]);uint32_t c=g.coins;int need=0;for(int i=0;i<3;i++)for(int k=0;k<MISSIONS[id[i]].goal;k++){mission_event(id[i]);need++;}CHECK(g.mission_bonus==1&&g.coins>=c+180);c=g.coins;mission_event(id[0]);CHECK(g.coins==c);open_missions();shot("35_missions");close_overlay();}
 run(12000);open_achievements();shot("36_ach");tp=(lv_point_t){233,330};down=true;for(int i=0;i<20;i++){tp.y-=8;run(20);}down=false;run(400);shot("37_ach2");close_overlay();
 {int l=g.level;g.xp=0;add_xp(xp_need());CHECK(g.level==l+1&&g.xp==0);}g.hunger=20;s_routine_slot=1;g.lights_off=0;s_want_bed=s_in_bed=false;clk+=0;while((now_ms()%9000)>1000)run(50);shot("38_thought");g.hunger=80;hs.wifi_connected=hs.ble_connected=true;hs.usb_plugged=true;run(700);shot("39_hud");open_status_menu();shot("40_status");close_overlay();
 state_save();state_save_flush_now();{save_state_t k=g;g.xp=999;state_load();CHECK(!memcmp(&k,&g,sizeof g));}
 /* one simulated day of needs */
 g.hunger=g.clean=g.energy=g.happy=100;g.status=0;g.poops=0;s_in_bed=false;g.lights_off=0;int m;for(m=1;g.hunger>=18;m++)care_minute(m);printf("hungry after %d min\n",m);CHECK(m>240);
 {char w[300];const char*T[]={"來到瑪力露小屋，獲得橙橙果和體力！","還沒有設定 Google 雲端橋接網址。請到「系統設定」開啟熱點。","\xe4\xb8","ABCDEFGHIJKLMNOPQRSTUVWXYZABCDEFGHIJKLMNOPQRSTUVWXYZ","","第一行\n第二行"};for(int i=0;i<6;i++){char c[200];memset(c,0,200);strcpy(c,T[i]);wrap_text(w,sizeof w,c,&togepi_font_tc_16,238,true);char f[300];int n=0;for(char*q=w;*q;q++)if(*q!='\n'||i==5)f[n++]=*q;f[n]=0;char d[300];n=0;for(char*q=c;*q;q++)if(*q!=' ')d[n++]=*q;d[n]=0;char e[300];n=0;for(char*q=f;*q;q++)if(*q!=' ')e[n++]=*q;e[n]=0;CHECK(!strcmp(d,e)||i==2);CHECK(!strstr(w,"\n，")&&!strstr(w,"\n。")&&!strstr(w,"「\n"));}wrap_text(w,20,T[0],&togepi_font_tc_16,238,true);CHECK(strlen(w)<20);}
 /* every menu, for a visual check */
 if(s_overlay)close_overlay();hs.usb_plugged=true;screen_set(true);go_room();g.status=0;g.hunger=60;g.energy=70;g.stage=1;run(5000);
 open_feed_menu();shot("50_feed");open_play_menu();shot("51_play");open_visit_menu();shot("52_visit_menu");open_buddy_menu();shot("53_buddy");open_pet_dock();shot("54_dock");close_overlay();
 do_visit(LOC_HOME_CERULEAN);run(1500);shot("55_misty");run(9000);do_visit(LOC_HOME_MARILL);run(60);shot("73_iris");run(700);shot("56_marill");do_visit(LOC_HOME_PIKACHU);run(5000);shot("57_pika");go_room();do_dock(1);shot("58_bath");go_room();do_dock(2);shot("59_center");go_room();hide_dialog();
 start_game(1);shot("60_guess");tap(120,360);CHECK(s_mg_phase==1);shot("61_guess_rev");s_mode=MODE_PET;go_room();g.stage=3;open_status_menu();tap(310,297);shot("62_adopt");close_overlay();g.stage=1;
 g.items[2]=0;open_buddy_bond_menu();tap(155,134);shot("63_toast_menu");close_overlay();
 open_voice();vi.state=VOICE_ERROR;strcpy(vi.reply,"還沒有設定 Google 雲端橋接網址。請到「系統設定」開啟熱點，用手機填入。");shot("66_voice_err");close_overlay();
 show_alert("行程提醒","量販店採買與整理教室","再 10 分鐘開始","rotom");shot("67_alert");close_overlay();
 g.status=2;g.poops=3;g.hunger=10;g.clean=10;run(3000);shot("68_sick");g.status=0;g.poops=0;g.hunger=g.clean=90;g.lights_off=1;s_in_bed=true;s_px=ROOM_BED_X;s_py=ROOM_BED_Y;shot("69_night");wake_pet();
 {struct tm x={.tm_year=70,.tm_mday=1};time_t keep=sim_epoch;sim_epoch=mktime(&x);s_mode=MODE_WATCH;run(800);shot("70_watch_notime");s_mode=MODE_PET;sim_epoch=keep;run(300);}
 /* random monkey */
 srand(getenv("SEED")?atoi(getenv("SEED")):5);g.sleep_sec=30;for(int i=0;i<4000;i++){int r=rand()%24;hs.usb_plugged=(i/200)%2;hs.battery_pct=rand()%101;if(r==20){key(HW_EVT_PWR_SHORT);continue;}if(r==21){key(HW_EVT_FACE_DOWN);key(HW_EVT_LIFT_WAKE);continue;}if(r==22){strcpy(note.app,"com.google.Gmail");strcpy(note.title,"測試");strcpy(note.body,"內容");note.is_call=rand()%2;hasnote=true;run(200);continue;}if(r==23){if(rand()%8==0)run(70000);else start_timer(5,"測試");care_minute(rand());continue;}if(r<14)tap(60+rand()%346,60+rand()%346);else if(r<16)key(HW_EVT_BOOT_SHORT);else if(r==16)key(HW_EVT_BOOT_LONG);else if(r==17)key(HW_EVT_BOOT_DOUBLE);else if(r==18)key(HW_EVT_SHAKE);else{ if(vi.state==VOICE_LISTENING){vi.state=rand()%2?VOICE_DONE:VOICE_ERROR;strcpy(vi.reply,"好");static const char*N[]={"feed","visit","game","agenda","sleep","flashlight","clock","heal"};strcpy(vc.name,N[rand()%8]);strcpy(vc.arg,"");hasvc=true;}run(300);} if(g.hunger>100||g.happy>100||g.clean>100||g.energy>100||g.poops>3||g.items[0]>99||g.level>99){printf("**FAIL** range\n");break;} if(!s_overlay&&s_voice_ui){printf("**FAIL** voice state\n");break;}}
 printf("monkey done stage %d coins %lu\n",g.stage,(unsigned long)g.coins);return 0;}

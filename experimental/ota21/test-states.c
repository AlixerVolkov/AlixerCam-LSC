
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
typedef void mbedtls_ssl_context;
typedef struct {int fd;} mbedtls_net_context;
static int mbedtls_ssl_check_pending(void *s){return s!=NULL;}
#define LSC_PWM_PATH "/test/pwm"
static int en=0,duty=500000,published,fail;
static int read_number(const char *p,unsigned long *v){
 if(strstr(p,"/enable"))*v=en;
 else if(strstr(p,"/period"))*v=1000000;
 else if(strstr(p,"/duty_cycle"))*v=duty;else return -1;
 return 0;
}
static int native_publish(mbedtls_ssl_context *s,const char *base,const char *suffix,const char *value){
 (void)s;(void)base;(void)suffix;(void)value;
 if(fail)return -1;
 published++;return 0;
}
static int white_cached=-1,white_brightness=-1;
static int white_read(int *enabled,int *brightness){
    unsigned long en,period,duty;
    if(read_number(LSC_PWM_PATH "/enable",&en)||en>1)return -1;
    *enabled=(int)en;*brightness=0;
    if(!en)return 0;
    if(read_number(LSC_PWM_PATH "/period",&period)||period!=1000000||
       read_number(LSC_PWM_PATH "/duty_cycle",&duty)||duty>period)return -1;
    *brightness=duty>=990000?100:(int)(duty/10000);
    return 0;
}
static int publish_white_state(mbedtls_ssl_context *s,const char *base,int force){
    int en,brightness;char val[16];
    if(white_read(&en,&brightness))return 0;
    if(!force&&en==white_cached&&brightness==white_brightness)return 0;
    snprintf(val,sizeof(val),"%d",brightness);
    if(native_publish(s,base,"status/white_light",en?"ON":"OFF")||
       native_publish(s,base,"status/white_light/brightness",val))return -1;
    white_cached=en;white_brightness=brightness;return 0;
}

static struct {const char *topic;char value[64];int valid;} state_cache[]={
 {"status/ptz_calibrated",{0},0},{"status/ptz_moving",{0},0},
 {"status/vision_policy",{0},0},{"status/night_mode",{0},0},
 {"status/ir_led",{0},0},{"ptz/position",{0},0},
 {"status/status_led",{0},0},{"status/rtsp",{0},0},
 {"status/onvif",{0},0},{"status/wsd",{0},0},{"status/ip",{0},0}
};
static int publish_changed(mbedtls_ssl_context *s,const char *base,const char *suffix,const char *value,int force){
    for(size_t i=0;i<sizeof(state_cache)/sizeof(state_cache[0]);i++){
        if(strcmp(suffix,state_cache[i].topic))continue;
        if(!force&&state_cache[i].valid&&!strcmp(value,state_cache[i].value))return 0;
        if(strlen(value)>=sizeof(state_cache[i].value))return -1;
        if(native_publish(s,base,suffix,value))return -1;
        strcpy(state_cache[i].value,value);state_cache[i].valid=1;return 0;
    }
    return -1;
}
static int mqtt_ready(mbedtls_ssl_context *ssl,mbedtls_net_context *net,int tcp){
    if(!tcp&&mbedtls_ssl_check_pending(ssl))return 1;
    if(net->fd<0||net->fd>=FD_SETSIZE)return -1;
    fd_set fds;FD_ZERO(&fds);FD_SET(net->fd,&fds);
    struct timeval t={0,100000};
    int r=select(net->fd+1,&fds,NULL,NULL,&t);
    return r<0&&errno==EINTR?0:r;
}
static long long mono_ms(void){
    struct timespec t;
    return clock_gettime(CLOCK_MONOTONIC,&t)==0?(long long)t.tv_sec*1000+t.tv_nsec/1000000:-1;
}

int main(void){
 size_t count=sizeof(state_cache)/sizeof(state_cache[0]);
 assert(count==11);
 for(size_t i=0;i<count;i++){
  const char *t=state_cache[i].topic;
  int initial=published;
  assert(!publish_changed(NULL,"fixture",t,"old",1));
  assert(published==initial+1);
  assert(!publish_changed(NULL,"fixture",t,"old",0));
  assert(published==initial+1);
  assert(!publish_changed(NULL,"fixture",t,"new",0));
  assert(published==initial+2);
  fail=1;assert(publish_changed(NULL,"fixture",t,"failed",0)==-1);fail=0;
  assert(!strcmp(state_cache[i].value,"new"));
  assert(!publish_changed(NULL,"fixture",t,"new",1));
  assert(published==initial+3);
 }
 assert(publish_changed(NULL,"fixture","invalid","x",0)==-1);
 puts("PASS all 11 cached state topics: initial, change, deduplication, publish failure, resync");
 int initial=published;
 assert(!publish_white_state(NULL,"fixture",1)&&published==initial+2);
 assert(!publish_white_state(NULL,"fixture",0)&&published==initial+2);
 en=1;assert(!publish_white_state(NULL,"fixture",0)&&published==initial+4);
 duty=990000;assert(!publish_white_state(NULL,"fixture",0)&&published==initial+6);
 en=0;assert(!publish_white_state(NULL,"fixture",0)&&published==initial+8);
 puts("PASS white light ON/OFF/brightness actual readback and deduplication");
 int pair[2];assert(!socketpair(AF_UNIX,SOCK_STREAM,0,pair));
 mbedtls_net_context net={pair[0]};
 long long a=mono_ms();assert(mqtt_ready(NULL,&net,1)==0);
 long long elapsed=mono_ms()-a;assert(elapsed>=80&&elapsed<500);
 assert(write(pair[1],"x",1)==1);
 assert(mqtt_ready(NULL,&net,1)==1);
 char ch;assert(read(pair[0],&ch,1)==1&&ch=='x');
 assert(mqtt_ready((void*)1,&net,0)==1);
 close(pair[0]);close(pair[1]);
 printf("PASS packet-boundary readiness: %lld ms idle, immediate readable TCP and buffered TLS\n",elapsed);
}

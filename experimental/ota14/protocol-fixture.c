/* Synthetic protocol fixture. No camera, GPIO, motor, or SDK access. */
#include "ipcd.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <time.h>
#include <pthread.h>
#include <signal.h>
static volatile sig_atomic_t running;
static pthread_t producer;
int cfgfile_get_creds(char *u,size_t un,char *p,size_t pn){
    snprintf(u,un,"fixture");snprintf(p,pn,"fixture-pass-14");return 0;
}
int cfgfile_set_creds(const char *u,const char *p){(void)u;(void)p;return -1;}
void capture_cfg_get(struct capture_cfg *c){
    memset(c,0,sizeof(*c));c->rtsp_port=18554;c->fps=10;
    c->main_kbps=1500;c->sub_kbps=300;c->enable_main=c->enable_sub=1;
}
int onvif_events_init(void){return -1;}
void onvif_events_shutdown(void){}
int onvif_wsd_start(void){return -1;}
void onvif_wsd_stop(void){}
int onvif_events_dispatch(const char *op,const char *query,const char *body,const char *host,int port,char *out,size_t cap,size_t *n){
    (void)op;(void)query;(void)body;(void)host;(void)port;(void)out;(void)cap;*n=0;return -1;
}
int audio_in_is_available(void){return 1;}
int audio_in_acquire(void){return 0;}
void audio_in_release(void){}
int audio_in_read_frame(uint8_t *b,size_t *n,uint64_t *cursor){
    struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);
    uint64_t slot=(uint64_t)t.tv_sec*50+t.tv_nsec/20000000;
    if(*cursor==slot||*n<160){*n=0;return -1;}
    *cursor=slot;*n=160;memset(b,0x7f,160);return 0;
}
extern size_t lsc_backchannel_read(uint8_t *,size_t,int *);
static uint64_t returned;
static pthread_mutex_t totals=PTHREAD_MUTEX_INITIALIZER;
uint64_t fixture_returned(void){
    pthread_mutex_lock(&totals);uint64_t n=returned;pthread_mutex_unlock(&totals);return n;
}
static void *pump(void *unused){
    (void)unused;
    /* Synthetic NALs, used for RTSP/RTP framing only, not video decode. */
    static const uint8_t sps[]={0x67,0x42,0x00,0x1f,0x95,0xa8,0x14,0x01,0x6e,0x40};
    static const uint8_t pps[]={0x68,0xce,0x06,0xe2};
    static const uint8_t idr[]={0x65,0x88,0x84,0x00,0x20,0xff};
    const uint8_t *nal[]={sps,pps,idr};size_t len[]={sizeof(sps),sizeof(pps),sizeof(idr)};
    unsigned tick=0;
    while(running){
        struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);
        if(tick++%10==0)for(int i=0;i<2;i++)rtsp_server_push_au(i,(uint64_t)t.tv_sec*1000+t.tv_nsec/1000000,nal,len,3,RTSP_AU_IDR);
        uint8_t b[1600];int busy=0;size_t n=lsc_backchannel_read(b,sizeof(b),&busy);
        pthread_mutex_lock(&totals);returned+=n;pthread_mutex_unlock(&totals);
        usleep(10000);
    }
    return NULL;
}
int fixture_start(void){
    auth_init();enum rtsp_codec codecs[]={RTSP_CODEC_H264,RTSP_CODEC_H264};
    if(rtsp_server_init(18554,codecs))return -1;
    running=1;return pthread_create(&producer,NULL,pump,NULL);
}
void fixture_stop(void){running=0;pthread_join(producer,NULL);rtsp_server_shutdown();}

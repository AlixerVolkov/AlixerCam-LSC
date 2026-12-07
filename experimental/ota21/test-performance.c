/* Tests the production performance collector without using real camera data. */
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <errno.h>
#include <sys/stat.h>
#include <fcntl.h>
typedef void mbedtls_ssl_context;
#define MAX_FIELD 512
#define PERF_MEDIA_FILE "performance-media"
static int publish_text(mbedtls_ssl_context *s,const char *topic,const char *data,int retain){
    (void)s;(void)topic;(void)data;(void)retain;return 0;
}
#include "performance.h"
int main(void){
    unsigned long long total,idle;
    assert(!perf_parse_cpu("cpu 100 20 30 400 50 10 5 5 80 20",&total,&idle));
    assert(total==620&&idle==450);
    assert(perf_parse_cpu("cpu0 1 2 3 4",&total,&idle));
    assert(perf_parse_cpu("cpu 1 2 3",&total,&idle));
    char line[]="42 (ipcd-lab) S 1 1 1 0 -1 0 0 0 0 0 100 25 0 0 20 0 1 0 900 123456 42";
    struct perf_proc p;
    assert(!perf_parse_proc(line,42,99,&p));
    assert(p.pid==42&&p.group==0&&p.ticks==125&&p.start==900&&p.rss_pages==42);
    char strange[]="99 (a name ) with spaces) S 1 1 1 0 -1 0 0 0 0 0 100 25 0 0 20 0 1 0 900 123456 42";
    assert(!perf_parse_proc(strange,99,99,&p)&&p.group==1);
    char portal[]="43 (lsc-https) S 1 1 1 0 -1 0 0 0 0 0 100 25 40 10 20 0 1 0 901 123456 42";
    assert(!perf_parse_proc(portal,43,99,&p)&&p.group==3&&p.ticks==175&&p.rss_pages==42);
    char request[]="44 (lsc-https-req) S 43 1 1 0 -1 0 0 0 0 0 100 25 0 0 20 0 1 0 901 123456 42";
    assert(perf_parse_proc(request,44,99,&p)==1);
    char aux[]="45 (telnetd) S 1 1 1 0 -1 0 0 0 0 0 100 25 40 10 20 0 1 0 901 123456 42";
    assert(!perf_parse_proc(aux,45,99,&p)&&p.group==2&&p.ticks==125);
    puts("PASS independent portal and auxiliary classification; reaped HTTPS request CPU counted once");
    struct perf_sample a={0},b={0};
    a.cpu_valid=b.cpu_valid=a.process_valid=b.process_valid=1;
    b.total=1000;b.idle=600;a.total=2000;a.idle=1300;
    a.count=b.count=1;b.p[0]=(struct perf_proc){42,900,100,100,0};
    a.p[0]=(struct perf_proc){42,900,200,120,0};
    perf_page_kib=4;
    assert(perf_system_pct(&a,&b)==30);
    assert(perf_group_pct(&a,&b,0)==10);
    assert(perf_group_pct(&a,&b,1)<0);
    assert(perf_group_rss(&a,0)==480);
    a.p[0].start++;assert(perf_group_pct(&a,&b,0)<0);a.p[0].start--;
    a.media_valid=b.media_valid=1;
    a.media.pid=b.media.pid=42;a.media.stamp=160;b.media.stamp=100;
    a.media.enabled[0]=b.media.enabled[0]=1;a.media.frames[0]=700;b.media.frames[0]=100;
    a.media.bytes[0]=7600000;b.media.bytes[0]=100000;a.media.fails[0]=2;
    a.media.clients=2;
    char json[2048];double load[]={0.1,0.2,0.3};
    assert(!perf_json(json,sizeof(json),&a,&b,load));
    assert(strstr(json,"\"cpu_pct\":30.00")&&strstr(json,"\"cpu_media\":10.00"));
    assert(strstr(json,"\"main_fps\":10.00")&&strstr(json,"\"main_kbps\":1000.00"));
    assert(strstr(json,"\"sub_fps\":null"));
    assert(strstr(json,"\"rtsp_connections\":2")&&strstr(json,"\"main_push_fails\":2"));
    a.p[0].start++;assert(!perf_json(json,sizeof(json),&a,&b,load));
    assert(strstr(json,"\"main_fps\":null")&&strstr(json,"\"cpu_media\":null"));a.p[0].start--;
    a.media.frames[0]=1;assert(!perf_json(json,sizeof(json),&a,&b,load));
    assert(strstr(json,"\"main_fps\":null"));
    char d[]="/tmp/lsc-perf-test.XXXXXX";assert(mkdtemp(d)&&!chdir(d));umask(077);
    FILE *f=fopen(PERF_MEDIA_FILE,"w");assert(f);fputs("v1 100 42 1 100 100000 2 0 0 0 0 3\n",f);assert(!fclose(f));
    assert(!perf_media_read(&b,110)&&b.media.clients==3);
    assert(perf_media_read(&b,131));assert(perf_media_read(&b,99));
    assert(!chmod(PERF_MEDIA_FILE,0644));assert(perf_media_read(&b,110));
    assert(!unlink(PERF_MEDIA_FILE));assert(!symlink("missing",PERF_MEDIA_FILE));assert(perf_media_read(&b,110));
    assert(!unlink(PERF_MEDIA_FILE));assert(!chdir("/"));assert(!rmdir(d));
    puts("PASS CPU delta, proc identity/RSS, media rates, PID reuse, counter reset, stale and unsafe snapshot rejection");
    return 0;
}

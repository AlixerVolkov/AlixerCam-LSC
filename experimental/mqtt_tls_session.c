/* Experimental persistent MQTT TLS session: exact-topic subscription and availability. No actuator execution. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <time.h>
#include "mbedtls/ssl.h"
#include "mbedtls/platform_util.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/x509_crt.h"

static int write_all(mbedtls_ssl_context *s, const unsigned char *p, size_t n) {
    while (n) {
        int r = mbedtls_ssl_write(s, p, n);
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (r <= 0) return -1;
        p += r; n -= (size_t)r;
    }
    return 0;
}
static int read_all(mbedtls_ssl_context *s, unsigned char *p, size_t n) {
    while (n) {
        int r = mbedtls_ssl_read(s, p, n);
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (r <= 0) return -1;
        p += r; n -= (size_t)r;
    }
    return 0;
}
/* Deliberately bounded: ASCII identifiers, binary payload/password files. */
#define MAX_FIELD 512
#define MAX_PAYLOAD 4096
#define MAX_PACKET 8192
static int ascii_field(const char *s, size_t max) {
    size_t i, n=strlen(s);
    if (!n || n>max) return 0;
    for(i=0;i<n;i++) if ((unsigned char)s[i]<32 || (unsigned char)s[i]>126) return 0;
    return 1;
}
static int read_file(const char *path, unsigned char *buf, size_t max, size_t *n) {
    FILE *f=fopen(path,"rb");
    int extra, bad;
    if (!f) return -1;
    *n=fread(buf,1,max,f);
    extra=fgetc(f); bad=ferror(f);
    fclose(f);
    return extra==EOF && !bad ? 0 : -1;
}
static void field(unsigned char *p, size_t *n, const void *v, size_t len) {
    p[(*n)++]=(unsigned char)(len>>8); p[(*n)++]=(unsigned char)len;
    memcpy(p+*n,v,len); *n+=len;
}
static int packet(mbedtls_ssl_context *s, unsigned char type, const unsigned char *p, size_t n) {
    unsigned char h[5]; size_t k=1, v=n;
    h[0]=type;
    do { h[k]=(unsigned char)(v%128); v/=128; if(v) h[k]|=128; k++; } while(v);
    return write_all(s,h,k) || write_all(s,p,n);
}
static volatile sig_atomic_t stopping;
static long monotonic_sec(void) {
    struct timespec ts;
    return clock_gettime(CLOCK_MONOTONIC,&ts)==0 ? (long)ts.tv_sec : -1;
}
static void stop_signal(int sig) { (void)sig; stopping=1; }
static int recv_packet(mbedtls_ssl_context *s, unsigned char *type, unsigned char *p, size_t *n) {
    unsigned char b; size_t v=0,m=1,i;
    int r;
    do { r=mbedtls_ssl_read(s,type,1); } while(r==MBEDTLS_ERR_SSL_WANT_READ || r==MBEDTLS_ERR_SSL_WANT_WRITE);
    if(r==MBEDTLS_ERR_SSL_TIMEOUT) return 1;
    if(r!=1) return -1;
    for(i=0;i<4;i++) {
        if(read_all(s,&b,1)) return -1;
        v+=(b&127)*m;
        if(!(b&128)) {
            if(v>MAX_PACKET || (i && !(b&127))) return -1;
            *n=v; return v ? read_all(s,p,v) : 0;
        }
        m*=128;
    }
    return -1;
}
static int publish_status(mbedtls_ssl_context *s, const char *topic, const char *value) {
    unsigned char buf[MAX_FIELD+8]; size_t n=0;
    field(buf,&n,topic,strlen(topic)); memcpy(buf+n,value,strlen(value)); n+=strlen(value);
    return packet(s,0x31,buf,n);
}
int main(int argc, char **argv) {
    int r, rc = 1;
    unsigned char type, password[MAX_FIELD], body[MAX_PACKET], incoming[MAX_PACKET];
    size_t passlen=0, n=0, received=0;
    int ping_pending=0;
    long last_ping;
    /* Clean session, retained QoS 0 will, username and password. */
    const unsigned char proto[]={0,4,'M','Q','T','T',4,0xe6,0,15};
    const unsigned char disconnect[] = {0xe0,0};
    const unsigned char ping[] = {0xc0,0};
    mbedtls_net_context net;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt ca;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context rng;
    if (argc != 9 || !argv[1][0] ||
        !ascii_field(argv[4],23) || !ascii_field(argv[5],MAX_FIELD) ||
        !ascii_field(argv[7],MAX_FIELD) || !ascii_field(argv[8],MAX_FIELD) ||
        strpbrk(argv[7],"#+") || strpbrk(argv[8],"#+") || !strcmp(argv[7],argv[8])) {
        fprintf(stderr,"Usage: %s HOST PORT CA CLIENT_ID USER PASSWORD_FILE STATUS_TOPIC COMMAND_TOPIC\n",argv[0]); return 2;
    }
    if (read_file(argv[6],password,sizeof(password),&passlen)) {
        mbedtls_platform_zeroize(password,sizeof(password));
        fprintf(stderr,"Cannot read bounded password file\n"); return 2;
    }
    signal(SIGPIPE,SIG_IGN); signal(SIGTERM,stop_signal); signal(SIGINT,stop_signal);
    alarm(20);
    mbedtls_net_init(&net); mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&conf); mbedtls_x509_crt_init(&ca);
    mbedtls_entropy_init(&entropy); mbedtls_ctr_drbg_init(&rng);
    if ((r=mbedtls_ctr_drbg_seed(&rng,mbedtls_entropy_func,&entropy,
            (const unsigned char *)"alixercam-probe",15)) != 0) goto fail;
    if ((r=mbedtls_x509_crt_parse_file(&ca,argv[3])) != 0) goto fail;
    if ((r=mbedtls_ssl_config_defaults(&conf,MBEDTLS_SSL_IS_CLIENT,
            MBEDTLS_SSL_TRANSPORT_STREAM,MBEDTLS_SSL_PRESET_DEFAULT)) != 0) goto fail;
    mbedtls_ssl_conf_authmode(&conf,MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_min_tls_version(&conf,MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_ca_chain(&conf,&ca,NULL);
    mbedtls_ssl_conf_rng(&conf,mbedtls_ctr_drbg_random,&rng);
    mbedtls_ssl_conf_read_timeout(&conf,1000);
    if ((r=mbedtls_ssl_setup(&ssl,&conf)) != 0) goto fail;
    if ((r=mbedtls_ssl_set_hostname(&ssl,argv[1])) != 0) goto fail;
    if ((r=mbedtls_net_connect(&net,argv[1],argv[2],MBEDTLS_NET_PROTO_TCP)) != 0) goto fail;
    mbedtls_ssl_set_bio(&ssl,&net,mbedtls_net_send,mbedtls_net_recv,mbedtls_net_recv_timeout);
    do { r=mbedtls_ssl_handshake(&ssl); }
    while (r==MBEDTLS_ERR_SSL_WANT_READ || r==MBEDTLS_ERR_SSL_WANT_WRITE);
    if (r != 0) goto fail;
    if (mbedtls_ssl_get_verify_result(&ssl) != 0) { r=-1; goto fail; }
    printf("TLS verified: %s\n",mbedtls_ssl_get_version(&ssl));
    memcpy(body,proto,sizeof(proto)); n=sizeof(proto);
    field(body,&n,argv[4],strlen(argv[4]));
    field(body,&n,argv[7],strlen(argv[7])); field(body,&n,"OFF",3);
    field(body,&n,argv[5],strlen(argv[5])); field(body,&n,password,passlen);
    if (packet(&ssl,0x10,body,n) || recv_packet(&ssl,&type,incoming,&received) ||
        type!=0x20 || received!=2 || incoming[0]!=0 || incoming[1]!=0) { r=-2; goto fail; }
    mbedtls_platform_zeroize(password,sizeof(password)); mbedtls_platform_zeroize(body,sizeof(body));
    n=0; body[n++]=0; body[n++]=1; field(body,&n,argv[8],strlen(argv[8])); body[n++]=1;
    if (packet(&ssl,0x82,body,n) || recv_packet(&ssl,&type,incoming,&received) ||
        type!=0x90 || received!=3 || incoming[0]!=0 || incoming[1]!=1 || incoming[2]>1) { r=-3; goto fail; }
    if (publish_status(&ssl,argv[7],"ON")) { r=-4; goto fail; }
    alarm(0);
    last_ping=monotonic_sec();
    if(last_ping<0) { r=-12; goto fail; }
    puts("MQTT session online"); fflush(stdout);
    while (!stopping) {
        size_t topiclen, offset; unsigned qos; unsigned char ack[2];
        /* Bound writes and partial packets; timeouts at packet boundaries trigger keepalive. */
        long now=monotonic_sec();
        alarm(20);
        if(now<0 || (ping_pending && now-last_ping>=10)) { r=-5; goto fail; }
        if(!ping_pending && now-last_ping>=5) {
            if(write_all(&ssl,ping,sizeof(ping))) { r=-5; goto fail; }
            ping_pending=1; last_ping=now;
        }
        r=recv_packet(&ssl,&type,incoming,&received);
        if(stopping) break;
        if(r==1) continue;
        if(r) goto fail;
        if(type==0xd0 && received==0 && ping_pending) { ping_pending=0; continue; }
        if((type&0xf0)!=0x30 || received<2) { r=-6; goto fail; }
        qos=(type>>1)&3; topiclen=((size_t)incoming[0]<<8)|incoming[1]; offset=2+topiclen;
        if(qos>1 || !topiclen || offset>received ||
           topiclen!=strlen(argv[8]) || memcmp(incoming+2,argv[8],topiclen)) { r=-7; goto fail; }
        if(qos==1) {
            if(received-offset<2 || !(incoming[offset]||incoming[offset+1])) { r=-8; goto fail; }
            ack[0]=incoming[offset++]; ack[1]=incoming[offset++];
        }
        if(received-offset>MAX_PAYLOAD) { r=-9; goto fail; }
        /* Intentionally do not execute or log command content. Ignore retained commands. */
        printf("Command received (%lu bytes, retained=%u); no actuator action\n",(unsigned long)(received-offset),type&1); fflush(stdout);
        if(qos==1 && packet(&ssl,0x40,ack,2)) { r=-10; goto fail; }
    }
    alarm(10);
    if (publish_status(&ssl,argv[7],"OFF") || write_all(&ssl,disconnect,sizeof(disconnect))) { r=-11; goto fail; }
    rc=0; goto done;
fail:
    fprintf(stderr,"TLS/MQTT probe failed: %d\n",r);
done:
    if (rc==0) (void)mbedtls_ssl_close_notify(&ssl);
    mbedtls_net_free(&net); mbedtls_ssl_free(&ssl); mbedtls_ssl_config_free(&conf);
    mbedtls_x509_crt_free(&ca); mbedtls_ctr_drbg_free(&rng); mbedtls_entropy_free(&entropy);
    mbedtls_platform_zeroize(password,sizeof(password));
    mbedtls_platform_zeroize(body,sizeof(body));
    alarm(0); return rc;
}

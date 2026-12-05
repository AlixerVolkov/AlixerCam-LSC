/* Experimental authenticated MQTT 3.1.1 TLS QoS 1 one-shot publisher. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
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
int main(int argc, char **argv) {
    int r, rc = 1;
    unsigned char reply[4];
    unsigned char password[MAX_FIELD], payload[MAX_PAYLOAD], body[MAX_PACKET];
    size_t passlen=0, payloadlen=0, n=0;
    const unsigned char proto[]={0,4,'M','Q','T','T',4,0xc2,0,30};
    const unsigned char disconnect[] = {0xe0,0};
    mbedtls_net_context net;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt ca;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context rng;
    if (argc != 10 || !argv[1][0] ||
        !ascii_field(argv[4],23) || !ascii_field(argv[5],MAX_FIELD) ||
        !ascii_field(argv[7],MAX_FIELD) || strpbrk(argv[7],"#+") ||
        (strcmp(argv[9],"0") && strcmp(argv[9],"1"))) {
        fprintf(stderr,"Usage: %s HOST PORT CA CLIENT_ID USER PASSWORD_FILE TOPIC PAYLOAD_FILE RETAIN_0_OR_1\n",argv[0]); return 2;
    }
    if (read_file(argv[6],password,sizeof(password),&passlen) ||
        read_file(argv[8],payload,sizeof(payload),&payloadlen)) {
        fprintf(stderr,"Cannot read bounded password/payload file\n"); return 2;
    }
    signal(SIGPIPE, SIG_IGN);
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
    mbedtls_ssl_conf_read_timeout(&conf,5000);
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
    field(body,&n,argv[5],strlen(argv[5]));
    field(body,&n,password,passlen);
    if (packet(&ssl,0x10,body,n) || read_all(&ssl,reply,sizeof(reply))) {
        r=-2; goto fail;
    }
    if (reply[0]!=0x20 || reply[1]!=2 || reply[2]!=0 || reply[3]!=0) {
        fprintf(stderr,"MQTT connection rejected or invalid CONNACK\n"); goto done;
    }
    n=0;
    field(body,&n,argv[7],strlen(argv[7]));
    body[n++]=0; body[n++]=1; /* QoS 1 packet ID */
    memcpy(body+n,payload,payloadlen); n+=payloadlen;
    if (packet(&ssl,(unsigned char)(0x32 | (argv[9][0]=='1')),body,n) ||
        read_all(&ssl,reply,sizeof(reply))) { r=-4; goto fail; }
    if (memcmp(reply,"\x40\x02\x00\x01",4)) { r=-5; goto fail; }
    if (write_all(&ssl,disconnect,sizeof(disconnect))) { r=-3; goto fail; }
    puts("MQTT PUBACK accepted"); rc=0; goto done;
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

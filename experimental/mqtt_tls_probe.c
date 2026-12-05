/* Experimental MQTT 3.1.1 TLS connection probe. No credentials or publishing. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include "mbedtls/ssl.h"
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
int main(int argc, char **argv) {
    int r, rc = 1;
    unsigned char reply[4];
    /* CONNECT: clean session, keepalive 30, client ID "lsc-probe". */
    const unsigned char connect[] = {0x10,21,0,4,'M','Q','T','T',4,2,0,30,0,9,'l','s','c','-','p','r','o','b','e'};
    const unsigned char disconnect[] = {0xe0,0};
    mbedtls_net_context net;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt ca;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context rng;
    if (argc != 4 || !argv[1][0]) {
        fprintf(stderr, "Usage: %s HOST PORT CA_PEM\n", argv[0]); return 2;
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
    if (write_all(&ssl,connect,sizeof(connect)) || read_all(&ssl,reply,sizeof(reply))) {
        r=-2; goto fail;
    }
    if (reply[0]!=0x20 || reply[1]!=2 || reply[2]!=0 || reply[3]!=0) {
        fprintf(stderr,"MQTT connection rejected or invalid CONNACK\n"); goto done;
    }
    if (write_all(&ssl,disconnect,sizeof(disconnect))) { r=-3; goto fail; }
    puts("MQTT CONNACK accepted"); rc=0; goto done;
fail:
    fprintf(stderr,"TLS/MQTT probe failed: %d\n",r);
done:
    if (rc==0) (void)mbedtls_ssl_close_notify(&ssl);
    mbedtls_net_free(&net); mbedtls_ssl_free(&ssl); mbedtls_ssl_config_free(&conf);
    mbedtls_x509_crt_free(&ca); mbedtls_ctr_drbg_free(&rng); mbedtls_entropy_free(&entropy);
    alarm(0); return rc;
}

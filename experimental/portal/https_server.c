/* Minimal HTTPS configuration listener: fixed routes, no generic CGI or file serving. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <errno.h>
#include "mbedtls/ssl.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/pk.h"
#define HEADER_MAX 4096
#define BODY_MAX 49152
#define PAGE_MAX 16384
int portal_main(int,char **);
static int send_all(mbedtls_ssl_context *ssl,const void *data,size_t len){
    const unsigned char *p=data;
    while(len){int r=mbedtls_ssl_write(ssl,p,len);if(r==MBEDTLS_ERR_SSL_WANT_READ||r==MBEDTLS_ERR_SSL_WANT_WRITE)continue;if(r<=0)return -1;p+=r;len-=(size_t)r;}return 0;
}
static int read_byte(mbedtls_ssl_context *ssl,char *c){
    int r;do{r=mbedtls_ssl_read(ssl,(unsigned char*)c,1);}while(r==MBEDTLS_ERR_SSL_WANT_READ||r==MBEDTLS_ERR_SSL_WANT_WRITE);return r==1?0:-1;
}
static int response(mbedtls_ssl_context *s,const char *status,const char *type,const char *body,size_t n){
    char h[512];int k=snprintf(h,sizeof(h),"HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %lu\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\nReferrer-Policy: no-referrer\r\n\r\n",status,type,(unsigned long)n);
    return k<0||(size_t)k>=sizeof(h)||send_all(s,h,(size_t)k)||send_all(s,body,n);
}
static int error_response(mbedtls_ssl_context *s,const char *status){
    return response(s,status,"text/plain; charset=utf-8",status,strlen(status));
}
static int page(mbedtls_ssl_context *s,const char *path){
    char buf[PAGE_MAX];size_t n;int extra;FILE *f=fopen(path,"rb");if(!f)return error_response(s,"503 Service Unavailable");
    n=fread(buf,1,sizeof(buf),f);extra=fgetc(f);if(ferror(f)||extra!=EOF){fclose(f);return error_response(s,"503 Service Unavailable");}fclose(f);
    return response(s,"200 OK","text/html; charset=utf-8",buf,n);
}
static int cgi(mbedtls_ssl_context *s,FILE *input,size_t length,const char *dir,const char *apply){
    FILE *out=tmpfile();pid_t p;int st;char size[32],line[256],buf[1024];size_t n;
    if(!out)return error_response(s,"503 Service Unavailable");
    snprintf(size,sizeof(size),"%lu",(unsigned long)length);rewind(input);
    p=fork();
    if(p==0){
        int fd;char *args[]={"portal",(char*)dir,(char*)apply,NULL};
        alarm(0);alarm(60);
        if(dup2(fileno(input),0)<0||dup2(fileno(out),1)<0)_exit(1);
        for(fd=3;fd<256;fd++)close(fd);
        setenv("HTTPS","on",1);setenv("REQUEST_METHOD","POST",1);
        setenv("CONTENT_TYPE","application/x-www-form-urlencoded",1);setenv("CONTENT_LENGTH",size,1);
        st=portal_main(apply?3:2,args);fflush(stdout);_exit(st);
    }
    if(p<0){fclose(out);return error_response(s,"503 Service Unavailable");}
    while(waitpid(p,&st,0)<0){if(errno!=EINTR){fclose(out);return -1;}}
    rewind(out);
    if(!WIFEXITED(st)||WEXITSTATUS(st)||!fgets(line,sizeof(line),out)||strncmp(line,"Status: ",8)||strlen(line)<14){
        fclose(out);return error_response(s,"500 Internal Server Error");
    }
    if(send_all(s,"HTTP/1.1 ",9)||send_all(s,line+8,strlen(line+8))||send_all(s,"Connection: close\r\nX-Frame-Options: DENY\r\n",strlen("Connection: close\r\nX-Frame-Options: DENY\r\n"))){fclose(out);return -1;}
    while((n=fread(buf,1,sizeof(buf),out))!=0)if(send_all(s,buf,n)){fclose(out);return -1;}
    fclose(out);return 0;
}
static int request(mbedtls_ssl_context *s,const char *html,const char *dir,const char *apply){
    char hdr[HEADER_MAX+1],*save,*line,*v;size_t n=0,len=0,i;int post,cl=0,ct=0,host=0;FILE *in;
    while(n<HEADER_MAX){if(read_byte(s,hdr+n))return -1;n++;if(n>=4&&!memcmp(hdr+n-4,"\r\n\r\n",4))break;}
    if(n==HEADER_MAX||memchr(hdr,0,n))return error_response(s,"400 Bad Request");
    hdr[n]=0;line=strtok_r(hdr,"\r\n",&save);if(!line)return -1;
    if(!strcmp(line,"GET / HTTP/1.1")||!strcmp(line,"GET / HTTP/1.0"))post=0;
    else if(!strcmp(line,"POST /api/tls_settings_service HTTP/1.1")||!strcmp(line,"POST /api/tls_settings_service HTTP/1.0"))post=1;
    else return error_response(s,"404 Not Found");
    while((line=strtok_r(NULL,"\r\n",&save))){
        v=strchr(line,':');if(!v||line[0]==' '||line[0]=='\t')return error_response(s,"400 Bad Request");
        *v++=0;while(*v==' '||*v=='\t')v++;
        if(!strcasecmp(line,"Transfer-Encoding")||!strcasecmp(line,"Expect"))return error_response(s,"400 Bad Request");
        if(!strcasecmp(line,"Host")){if(host++||!*v)return error_response(s,"400 Bad Request");}
        if(!strcasecmp(line,"Content-Length")){
            char *end;unsigned long l;if(cl++||!*v||strspn(v,"0123456789")!=strlen(v))return error_response(s,"400 Bad Request");
            errno=0;l=strtoul(v,&end,10);if(errno||*end||l>BODY_MAX)return error_response(s,"413 Payload Too Large");len=(size_t)l;
        }
        if(!strcasecmp(line,"Content-Type")){if(ct++||strcmp(v,"application/x-www-form-urlencoded"))return error_response(s,"415 Unsupported Media Type");}
    }
    if(!host)return error_response(s,"400 Bad Request");
    if(!post){if(len)return error_response(s,"400 Bad Request");return page(s,html);}
    if(!cl||!len||!ct)return error_response(s,"400 Bad Request");
    in=tmpfile();if(!in)return error_response(s,"503 Service Unavailable");
    for(i=0;i<len;i++){char b;if(read_byte(s,&b)||fputc((unsigned char)b,in)==EOF){fclose(in);return -1;}}
    if(fflush(in)){fclose(in);return -1;}
    alarm(70);i=cgi(s,in,len,dir,apply);fclose(in);return (int)i;
}
static int connection(mbedtls_net_context *net,const char *cert,const char *key,const char *html,const char *dir,const char *apply){
    mbedtls_ssl_context ssl;mbedtls_ssl_config conf;mbedtls_x509_crt crt;mbedtls_pk_context pk;mbedtls_ctr_drbg_context rng;mbedtls_entropy_context ent;int r;
    mbedtls_ssl_init(&ssl);mbedtls_ssl_config_init(&conf);mbedtls_x509_crt_init(&crt);mbedtls_pk_init(&pk);mbedtls_ctr_drbg_init(&rng);mbedtls_entropy_init(&ent);
    if((r=mbedtls_ctr_drbg_seed(&rng,mbedtls_entropy_func,&ent,(const unsigned char*)"lsc-https",9)))goto done;
    if((r=mbedtls_x509_crt_parse_file(&crt,cert)))goto done;
    if((r=mbedtls_pk_parse_keyfile(&pk,key,NULL,mbedtls_ctr_drbg_random,&rng)))goto done;
    if((r=mbedtls_ssl_config_defaults(&conf,MBEDTLS_SSL_IS_SERVER,MBEDTLS_SSL_TRANSPORT_STREAM,MBEDTLS_SSL_PRESET_DEFAULT)))goto done;
    mbedtls_ssl_conf_rng(&conf,mbedtls_ctr_drbg_random,&rng);
    mbedtls_ssl_conf_min_tls_version(&conf,MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_read_timeout(&conf,3000);
    if((r=mbedtls_ssl_conf_own_cert(&conf,&crt,&pk))||(r=mbedtls_ssl_setup(&ssl,&conf)))goto done;
    mbedtls_ssl_set_bio(&ssl,net,mbedtls_net_send,mbedtls_net_recv,mbedtls_net_recv_timeout);
    do{r=mbedtls_ssl_handshake(&ssl);}while(r==MBEDTLS_ERR_SSL_WANT_READ||r==MBEDTLS_ERR_SSL_WANT_WRITE);
    if(!r){r=request(&ssl,html,dir,apply);(void)mbedtls_ssl_close_notify(&ssl);}
done:
    mbedtls_ssl_free(&ssl);mbedtls_ssl_config_free(&conf);mbedtls_x509_crt_free(&crt);mbedtls_pk_free(&pk);mbedtls_ctr_drbg_free(&rng);mbedtls_entropy_free(&ent);return r;
}
int https_main(int argc,char **argv){
    mbedtls_net_context listener,client;int r;pid_t p;int st;
    if(argc!=7&&argc!=8){fprintf(stderr,"Usage: --https BIND PORT CERT KEY HTML CONFIG_DIR [APPLY_HELPER]\n");return 2;}
    signal(SIGPIPE,SIG_IGN);umask(077);mbedtls_net_init(&listener);mbedtls_net_init(&client);
    if((r=mbedtls_net_bind(&listener,argv[1],argv[2],MBEDTLS_NET_PROTO_TCP))){fprintf(stderr,"HTTPS bind failed: %d\n",r);return 1;}
    puts("HTTPS configuration listener ready");fflush(stdout);
    while(1){
        r=mbedtls_net_accept(&listener,&client,NULL,0,NULL);if(r){if(r==MBEDTLS_ERR_SSL_WANT_READ)continue;break;}
        p=fork();if(!p){close(listener.fd);listener.fd=-1;alarm(15);r=connection(&client,argv[3],argv[4],argv[5],argv[6],argc==8?argv[7]:NULL);mbedtls_net_free(&client);_exit(r?1:0);}
        close(client.fd);client.fd=-1;if(p<0)break;
        while(waitpid(p,&st,0)<0&&errno==EINTR){}
    }
    mbedtls_net_free(&listener);return 1;
}

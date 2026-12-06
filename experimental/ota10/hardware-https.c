/* Independent, authenticated HTTPS hardware panel. Never handles OTA or secrets export. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include "mbedtls/ssl.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/pk.h"
#include "mbedtls/base64.h"
#include "mbedtls/platform_util.h"
#ifndef S
#define S "/tmp/lsc/state/"
#endif
#ifndef PROFILE
#define PROFILE "/etc/config/ipcd.conf"
#endif
#ifndef DISPATCH
#define DISPATCH "/usr/local/lsc/scripts/hardware-dispatch.sh"
#endif
#define MAX_HEADER 4096
#define MAX_BODY 1600
static volatile sig_atomic_t stopping;
static void term(int n){(void)n;stopping=1;}
static int flag(const char *p){struct stat s;return !lstat(p,&s)&&S_ISREG(s.st_mode)&&s.st_uid==0&&!(s.st_mode&077);}
static int textfile(const char *p,char *b,size_t cap){
    int fd=open(p,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);if(fd<0)return -1;
    struct stat s;if(fstat(fd,&s)||!S_ISREG(s.st_mode)){close(fd);return -1;}
    ssize_t n=read(fd,b,cap-1);close(fd);if(n<=0||n==(ssize_t)(cap-1))return -1;
    b[n]=0;b[strcspn(b,"\r\n")]=0;return 0;
}
static void state(const char *p,char *b,size_t cap){
    if(textfile(p,b,cap)||!b[0]||strspn(b,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_,")!=strlen(b))snprintf(b,cap,"unknown");
}
static int number(const char *p,int max){
    char b[40],*e;if(textfile(p,b,sizeof(b)))return -1;
    errno=0;long v=strtol(b,&e,10);return errno||e==b||*e||v<0||v>max?-1:(int)v;
}
static int valid(const char *s,size_t min,size_t max,const char *chars){
    size_t n=strlen(s);return n>=min&&n<=max&&strspn(s,chars)==n;
}
static const char *u_chars="abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-";
static const char *p_chars="abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.~-";
static int credentials(char u[33],char p[65]){
    struct stat s;int fd=open(PROFILE,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
    if(fd<0)return -1;
    if(fstat(fd,&s)||!S_ISREG(s.st_mode)||s.st_uid!=0||(s.st_mode&077)||s.st_size>8192||s.st_size<=0){close(fd);return -1;}
    FILE *f=fdopen(fd,"r");if(!f){close(fd);return -1;}
    char line[256];int nu=0,np=0,rc=-1;
    while(fgets(line,sizeof(line),f)){
        if(!strchr(line,'\n')&&!feof(f))goto out;
        char *k=line,*v=strchr(k,'=');if(!v)continue;*v++=0;
        while(*k==' '||*k=='\t')k++;char *z=k+strlen(k);
        while(z>k&&(z[-1]==' '||z[-1]=='\t'))*--z=0;
        while(*v==' '||*v=='\t')v++;v[strcspn(v,"\r\n")]=0;z=v+strlen(v);
        while(z>v&&(z[-1]==' '||z[-1]=='\t'))*--z=0;
        if(!strcmp(k,"http_user")){if(nu++||!valid(v,1,32,u_chars))goto out;strcpy(u,v);}
        if(!strcmp(k,"http_pass")){if(np++||!valid(v,16,64,p_chars))goto out;strcpy(p,v);}
    }
    if(!ferror(f)&&nu==1&&np==1)rc=0;
out:
    mbedtls_platform_zeroize(line,sizeof(line));fclose(f);return rc;
}
static int authorized(const char *h){
    char u[33]={0},p[65]={0},expected[100]={0};unsigned char raw[120]={0};
    size_t n=0;int rc=-1;
    if(credentials(u,p)){rc=-2;goto done;}
    if(!h||strncmp(h,"Basic ",6)||mbedtls_base64_decode(raw,sizeof(raw),&n,(const unsigned char*)h+6,strlen(h+6)))goto done;
    int m=snprintf(expected,sizeof(expected),"%s:%s",u,p);
    if(m<0||(size_t)m!=n)goto done;
    unsigned diff=0;for(size_t i=0;i<n;i++)diff|=raw[i]^(unsigned char)expected[i];
    rc=diff?-1:0;
done:
    mbedtls_platform_zeroize(u,sizeof(u));mbedtls_platform_zeroize(p,sizeof(p));mbedtls_platform_zeroize(expected,sizeof(expected));mbedtls_platform_zeroize(raw,sizeof(raw));return rc;
}
static int send_all(mbedtls_ssl_context *s,const void *data,size_t n){
    const unsigned char *p=data;while(n){int r=mbedtls_ssl_write(s,p,n);
        if(r==MBEDTLS_ERR_SSL_WANT_READ||r==MBEDTLS_ERR_SSL_WANT_WRITE)continue;
        if(r<=0)return -1;p+=r;n-=r;}return 0;
}
static int read_all(mbedtls_ssl_context *s,void *data,size_t n){
    unsigned char *p=data;while(n){int r=mbedtls_ssl_read(s,p,n);
        if(r==MBEDTLS_ERR_SSL_WANT_READ||r==MBEDTLS_ERR_SSL_WANT_WRITE)continue;
        if(r<=0)return -1;p+=r;n-=r;}return 0;
}
static int reply(mbedtls_ssl_context *s,const char *status,const char *type,const void *body,size_t n,int auth){
    char h[1024];int k=snprintf(h,sizeof(h),
      "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %lu\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\nReferrer-Policy: no-referrer\r\nContent-Security-Policy: default-src 'self'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; connect-src 'self'; object-src 'none'; frame-ancestors 'none'\r\n%s\r\n",
      status,type,(unsigned long)n,auth?"WWW-Authenticate: Basic realm=\"AlixerCam hardware\", charset=\"UTF-8\"\r\n":"");
    return k<0||(size_t)k>=sizeof(h)||send_all(s,h,k)||send_all(s,body,n);
}
static int msg(mbedtls_ssl_context *s,const char *status,const char *b){return reply(s,status,"text/plain; charset=utf-8",b,strlen(b),0);}
static int page(mbedtls_ssl_context *s,const char *path){
    FILE *f=fopen(path,"rb");if(!f)return msg(s,"503 Service Unavailable","Hardware UI unavailable\n");
    char b[16000];size_t n=fread(b,1,sizeof(b),f);int bad=ferror(f)||!feof(f);fclose(f);
    return bad?msg(s,"503 Service Unavailable","Hardware UI unavailable\n"):reply(s,"200 OK","text/html; charset=utf-8",b,n,0);
}
static int status(mbedtls_ssl_context *s){
    char vision[32],policy[32],media[40],speaker[32],mic[32],b[1024];
    state(S "night-mode",vision,sizeof(vision));state(S "night-mode-policy",policy,sizeof(policy));state(S "media",media,sizeof(media));state(S "speaker-state",speaker,sizeof(speaker));state(S "microphone-state",mic,sizeof(mic));
    int pwm=number("/sys/class/pwm/pwmchip0/pwm0/enable",1);
    int duty=number("/sys/class/pwm/pwmchip0/pwm0/duty_cycle",1000000);
    int n=snprintf(b,sizeof(b),"{\"media\":\"%s\",\"vision\":\"%s\",\"policy\":\"%s\",\"speaker\":\"%s\",\"microphone\":\"%s\",\"adc\":%d,\"blue\":%d,\"ir\":%d,\"white\":%d,\"brightness\":%d,\"ptz_calibrated\":%s,\"ptz_network\":%s,\"ptz_moving\":%s,\"microphone_enabled\":%s,\"speaker_enabled\":%s,\"presets\":[%s,%s,%s,%s]}\n",
      media,vision,policy,speaker,mic,number("/sys/bus/iio/devices/iio:device0/in_voltage0_raw",4095),
      number("/sys/class/leds/state_led/brightness",255),number("/sys/class/leds/ir_led/brightness",255),pwm,pwm==0?0:duty<0?-1:duty>=990000?100:duty/10000,
      flag(S "ptz-calibrated")?"true":"false",flag(S "ptz-network-enable")?"true":"false",flag(S "ptz-moving")?"true":"false",
      flag("/etc/config/alixer-audio-enable")?"true":"false",flag("/etc/config/alixer-speaker-enable")?"true":"false",
      flag(S "ptz-preset-1")?"true":"false",flag(S "ptz-preset-2")?"true":"false",flag(S "ptz-preset-3")?"true":"false",flag(S "ptz-preset-4")?"true":"false");
    return n<0||(size_t)n>=sizeof(b)?-1:reply(s,"200 OK","application/json",b,n,0);
}
static int match(const char *v,const char *allowed){
    size_t n=strlen(v);const char *p=allowed;while(*p){const char *e=strchr(p,'|');if(!e)e=p+strlen(p);if((size_t)(e-p)==n&&!memcmp(p,v,n))return 1;p=*e?e+1:e;}return 0;
}
static int command_ok(const char *k,const char *v){
    if(!strcmp(k,"audio"))return match(v,"mic-on|mic-off|speaker-on|speaker-off");
    if(!strcmp(k,"vision"))return match(v,"day|ir|color|auto|manual");
    if(!strcmp(k,"status_led")||!strcmp(k,"white_light"))return match(v,"ON|OFF");
    if(!strcmp(k,"white_light/brightness"))return strlen(v)>=1&&strlen(v)<=3&&strspn(v,"0123456789")==strlen(v)&&atoi(v)<=100;
    if(!strcmp(k,"ptz"))return match(v,"left|right|up|down|stop");
    if(!strcmp(k,"home"))return !strcmp(v,"1");
    if(!strcmp(k,"preset"))return match(v,"save1|save2|save3|save4|go1|go2|go3|go4|delete1|delete2|delete3|delete4");
    return 0;
}
static int dispatch(const char *k,const char *v){
    pid_t pid=fork();if(pid<0)return -1;
    if(!pid){
        if(setsid()<0)_exit(1);pid_t ch=fork();if(ch<0)_exit(1);if(ch>0)_exit(0);
        int null=open("/dev/null",O_RDWR);if(null<0)_exit(1);
        for(int i=0;i<3;i++)if(dup2(null,i)<0)_exit(1);
        for(int i=3;i<256;i++)close(i);
        execl("/bin/sh","sh",DISPATCH,k,v,(char *)0);_exit(127);
    }
    int st;pid_t w;do{w=waitpid(pid,&st,0);}while(w<0&&errno==EINTR);
    return w==pid&&WIFEXITED(st)&&!WEXITSTATUS(st)?0:-1;
}
static int talkback(const unsigned char *b,size_t n){
    if(!flag("/etc/config/alixer-speaker-enable")||access("/tmp/alixer-media-stop",F_OK)==0)return -1;
    char media[32];state(S "media",media,sizeof(media));if(strcmp(media,"healthy"))return -1;
    char tmp[]=S ".talkback.XXXXXX";int f=mkstemp(tmp);if(f<0)return -1;
    int ok=write(f,b,n)==(ssize_t)n;if(close(f))ok=0;
    /* No overwrite: at most one audio packet can wait in RAM. */
    if(ok&&link(tmp,S "talkback.g711")==0){unlink(tmp);return 0;}
    unlink(tmp);return -1;
}
static int request(mbedtls_ssl_context *s,const char *html){
    char h[MAX_HEADER+1],host[256]="",origin[264]="",action[40]="",auth[300]="",type[80]="";
    size_t used=0,n=0;int cl=0,ct=0,ha=0,ho=0,or=0,ac=0;
    while(used<MAX_HEADER){if(read_all(s,h+used,1))return -1;used++;if(used>=4&&!memcmp(h+used-4,"\r\n\r\n",4))break;}
    if(used==MAX_HEADER||memchr(h,0,used))return msg(s,"400 Bad Request","Invalid header\n");
    h[used]=0;char *save,*line=strtok_r(h,"\r\n",&save);int route=0;
    if(!line)return -1;
    if(!strcmp(line,"GET / HTTP/1.1"))route=1;
    else if(!strcmp(line,"GET /api/status HTTP/1.1"))route=2;
    else if(!strcmp(line,"POST /api/control HTTP/1.1"))route=3;
    else if(!strcmp(line,"POST /api/talkback HTTP/1.1"))route=4;
    else return msg(s,"404 Not Found","Not found\n");
    while((line=strtok_r(NULL,"\r\n",&save))){
        char *v=strchr(line,':');if(!v||*line==' '||*line=='\t')goto bad;*v++=0;while(*v==' '||*v=='\t')v++;
        if(!strcasecmp(line,"Transfer-Encoding")||!strcasecmp(line,"Expect"))goto bad;
        if(!strcasecmp(line,"Host")){if(ho++||!valid(v,1,255,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.:-"))goto bad;strcpy(host,v);}
        if(!strcasecmp(line,"Origin")){if(or++||strlen(v)>=sizeof(origin))goto bad;strcpy(origin,v);}
        if(!strcasecmp(line,"Authorization")){if(ha++||strlen(v)>=sizeof(auth))goto bad;strcpy(auth,v);}
        if(!strcasecmp(line,"X-Alixer-Action")){if(ac++||strlen(v)>=sizeof(action))goto bad;strcpy(action,v);}
        if(!strcasecmp(line,"Content-Type")){if(ct++||strlen(v)>=sizeof(type))goto bad;strcpy(type,v);}
        if(!strcasecmp(line,"Content-Length")){if(cl++||!valid(v,1,5,"0123456789"))goto bad;n=(size_t)strtoul(v,NULL,10);if(n>MAX_BODY)goto bad;}
    }
    if(!ho)goto bad;
    int ar=authorized(auth);mbedtls_platform_zeroize(auth,sizeof(auth));mbedtls_platform_zeroize(h,sizeof(h));
    if(ar==-2)return msg(s,"503 Service Unavailable","Configure private http_user and http_pass in /etc/config/ipcd.conf first.\n");
    if(ar){const char b[]="Authentication required\n";return reply(s,"401 Unauthorized","text/plain",b,sizeof(b)-1,1);}
    if(route<=2){if(n)goto bad;return route==1?page(s,html):status(s);}
    char expected[264];snprintf(expected,sizeof(expected),"https://%s",host);
    if(!or||strcmp(origin,expected)||!ac||strcmp(action,route==3?"hardware":"talkback"))
        return msg(s,"403 Forbidden","Same-origin explicit action required\n");
    if(!cl||!n||!ct)goto bad;
    unsigned char b[MAX_BODY+1];if(read_all(s,b,n))return -1;b[n]=0;
    if(route==4){
        if(strcmp(type,"application/octet-stream"))goto bad;
        return talkback(b,n)?msg(s,"409 Conflict","Audio unavailable or busy\n"):msg(s,"202 Accepted","Queued\n");
    }
    if(strcmp(type,"text/plain")||n>64||memchr(b,0,n))goto bad;
    char *k=(char*)b,*v=strchr(k,' ');if(!v)goto bad;*v++=0;
    if(!command_ok(k,v))goto bad;
    if((!strcmp(k,"ptz")&&strcmp(v,"stop"))||!strcmp(k,"home")||!strcmp(k,"preset")){
        if(!flag(S "ptz-calibrated")||!flag(S "ptz-network-enable"))return msg(s,"409 Conflict","PTZ calibration/authorization required\n");
        if(flag(S "ptz-moving"))return msg(s,"409 Conflict","PTZ busy\n");
    }
    if(access("/tmp/alixer-media-stop",F_OK)==0)return msg(s,"503 Service Unavailable","Maintenance active\n");
    return dispatch(k,v)?msg(s,"503 Service Unavailable","Dispatch unavailable\n"):msg(s,"202 Accepted","Command accepted; verify live state\n");
bad:
    mbedtls_platform_zeroize(h,sizeof(h));mbedtls_platform_zeroize(auth,sizeof(auth));
    return msg(s,"400 Bad Request","Invalid request\n");
}
static int connection(mbedtls_net_context *net,const char *cert,const char *key,const char *html){
    mbedtls_ssl_context ssl;mbedtls_ssl_config conf;mbedtls_x509_crt crt;mbedtls_pk_context pk;mbedtls_ctr_drbg_context rng;mbedtls_entropy_context ent;int r;
    mbedtls_ssl_init(&ssl);mbedtls_ssl_config_init(&conf);mbedtls_x509_crt_init(&crt);mbedtls_pk_init(&pk);mbedtls_ctr_drbg_init(&rng);mbedtls_entropy_init(&ent);
    if((r=mbedtls_ctr_drbg_seed(&rng,mbedtls_entropy_func,&ent,(const unsigned char*)"lsc-hw-https",12)))goto done;
    if((r=mbedtls_x509_crt_parse_file(&crt,cert)))goto done;
    if((r=mbedtls_pk_parse_keyfile(&pk,key,NULL,mbedtls_ctr_drbg_random,&rng)))goto done;
    if((r=mbedtls_ssl_config_defaults(&conf,MBEDTLS_SSL_IS_SERVER,MBEDTLS_SSL_TRANSPORT_STREAM,MBEDTLS_SSL_PRESET_DEFAULT)))goto done;
    mbedtls_ssl_conf_rng(&conf,mbedtls_ctr_drbg_random,&rng);
    mbedtls_ssl_conf_min_tls_version(&conf,MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_read_timeout(&conf,3000);
    if((r=mbedtls_ssl_conf_own_cert(&conf,&crt,&pk))||(r=mbedtls_ssl_setup(&ssl,&conf)))goto done;
    mbedtls_ssl_set_bio(&ssl,net,mbedtls_net_send,mbedtls_net_recv,mbedtls_net_recv_timeout);
    do{r=mbedtls_ssl_handshake(&ssl);}while(r==MBEDTLS_ERR_SSL_WANT_READ||r==MBEDTLS_ERR_SSL_WANT_WRITE);
    if(!r){r=request(&ssl,html);(void)mbedtls_ssl_close_notify(&ssl);}
done:
    mbedtls_ssl_free(&ssl);mbedtls_ssl_config_free(&conf);mbedtls_x509_crt_free(&crt);mbedtls_pk_free(&pk);mbedtls_ctr_drbg_free(&rng);mbedtls_entropy_free(&ent);return r;
}
int hardware_https_main(int argc,char **argv){
    if(argc==1){puts("lsc hardware HTTPS 1.0");return 0;}
    if(argc!=6)return 2;
    umask(077);signal(SIGPIPE,SIG_IGN);struct sigaction sa={0};sa.sa_handler=term;sigaction(SIGTERM,&sa,NULL);sigaction(SIGINT,&sa,NULL);
    mbedtls_net_context listener,client;mbedtls_net_init(&listener);mbedtls_net_init(&client);
    int r=mbedtls_net_bind(&listener,argv[1],argv[2],MBEDTLS_NET_PROTO_TCP);
    if(r)return 1;
    puts("Authenticated hardware HTTPS listener ready");fflush(stdout);
    while(!stopping){
        r=mbedtls_net_accept(&listener,&client,NULL,0,NULL);if(r){if(r==MBEDTLS_ERR_SSL_WANT_READ)continue;break;}
        pid_t pid=fork();
        if(!pid){close(listener.fd);listener.fd=-1;alarm(8);r=connection(&client,argv[3],argv[4],argv[5]);mbedtls_net_free(&client);_exit(r?1:0);}
        close(client.fd);client.fd=-1;if(pid<0)break;
        int st;while(waitpid(pid,&st,0)<0&&errno==EINTR){if(stopping)kill(pid,SIGTERM);}
    }
    mbedtls_net_free(&listener);return stopping?0:1;
}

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
#include <sys/prctl.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include "mbedtls/ssl.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/pk.h"
#include "mbedtls/base64.h"
#include "mbedtls/platform_util.h"
#include "credentials.h"
#include "lsc-speaker-volume.h"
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
#define MAX_BODY 16384
#define IDENTITY_HELPER "/usr/local/lsc/scripts/identity-config.sh"
#ifndef MIC_FLAG
#define MIC_FLAG "/etc/config/alixer-audio-enable"
#endif
#ifndef SPEAKER_FLAG
#define SPEAKER_FLAG "/etc/config/alixer-speaker-enable"
#endif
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
static int credentials(char u[33],char p[65]){
    return lsc_credentials_read(PROFILE,u,p)==1?0:-1;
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
    char b[24576];size_t n=fread(b,1,sizeof(b),f);int bad=ferror(f)||!feof(f);fclose(f);
    return bad?msg(s,"503 Service Unavailable","Hardware UI unavailable\n"):reply(s,"200 OK","text/html; charset=utf-8",b,n,0);
}
static int status(mbedtls_ssl_context *s){
    char vision[32],policy[32],media[40],speaker[32],mic[32],restart[32],orientation[32],orientation_result[32],b[1400];
    state(S "media-restart",restart,sizeof(restart));
    state(S "orientation",orientation,sizeof(orientation));state(S "orientation-result",orientation_result,sizeof(orientation_result));
    state(S "night-mode",vision,sizeof(vision));state(S "night-mode-policy",policy,sizeof(policy));state(S "media",media,sizeof(media));state(S "speaker-state",speaker,sizeof(speaker));state(S "microphone-state",mic,sizeof(mic));
    int pwm=number("/sys/class/pwm/pwmchip0/pwm0/enable",1);
    int duty=number("/sys/class/pwm/pwmchip0/pwm0/duty_cycle",1000000);
    int n=snprintf(b,sizeof(b),"{\"media\":\"%s\",\"vision\":\"%s\",\"policy\":\"%s\",\"speaker\":\"%s\",\"microphone\":\"%s\",\"restart\":\"%s\",\"orientation\":\"%s\",\"orientation_result\":\"%s\",\"adc\":%d,\"blue\":%d,\"ir\":%d,\"white\":%d,\"brightness\":%d,\"ptz_calibrated\":%s,\"ptz_network\":%s,\"ptz_moving\":%s,\"microphone_enabled\":%s,\"speaker_enabled\":%s,\"speaker_volume_db\":%d,\"presets\":[%s,%s,%s,%s]}\n",
      media,vision,policy,speaker,mic,restart,orientation,orientation_result,number("/sys/bus/iio/devices/iio:device0/in_voltage0_raw",4095),
      number("/sys/class/leds/state_led/brightness",255),number("/sys/class/leds/ir_led/brightness",255),pwm,pwm==0?0:duty<0?-1:duty>=990000?100:duty/10000,
      flag(S "ptz-calibrated")?"true":"false",flag(S "ptz-network-enable")?"true":"false",flag(S "ptz-moving")?"true":"false",
      flag(MIC_FLAG)?"true":"false",flag(SPEAKER_FLAG)?"true":"false",lsc_volume_read(),
      flag("/etc/config/alixer-ptz-preset-1")?"true":"false",flag("/etc/config/alixer-ptz-preset-2")?"true":"false",flag("/etc/config/alixer-ptz-preset-3")?"true":"false",flag("/etc/config/alixer-ptz-preset-4")?"true":"false");
    return n<0||(size_t)n>=sizeof(b)?-1:reply(s,"200 OK","application/json",b,n,0);
}
static int match(const char *v,const char *allowed){
    size_t n=strlen(v);const char *p=allowed;while(*p){const char *e=strchr(p,'|');if(!e)e=p+strlen(p);if((size_t)(e-p)==n&&!memcmp(p,v,n))return 1;p=*e?e+1:e;}return 0;
}
static int command_ok(const char *k,const char *v){
    if(!strcmp(k,"speaker_volume"))return lsc_volume_valid(v);
    if(!strcmp(k,"audio"))return match(v,"mic-on|mic-off|speaker-on|speaker-off|tone");
    if(!strcmp(k,"media"))return !strcmp(v,"restart");
    if(!strcmp(k,"vision"))return match(v,"day|ir|color|auto|manual");
    if(!strcmp(k,"status_led")||!strcmp(k,"white_light"))return match(v,"ON|OFF");
    if(!strcmp(k,"white_light/brightness"))return strlen(v)>=1&&strlen(v)<=3&&strspn(v,"0123456789")==strlen(v)&&atoi(v)<=100;
    if(!strcmp(k,"ptz"))return match(v,"left|right|up|down|stop");
    if(!strcmp(k,"home"))return match(v,"1|save");
    if(!strcmp(k,"orientation"))return match(v,"normal|flip|mirror|rotate180");
    if(!strcmp(k,"preset"))return match(v,"save1|save2|save3|save4|go1|go2|go3|go4|delete1|delete2|delete3|delete4");
    return 0;
}
static int dispatch(const char *k,const char *v){
    int slow=!strcmp(k,"ptz")||(!strcmp(k,"home")&&strcmp(v,"save"))||!strcmp(k,"preset")||!strcmp(k,"media");
    pid_t pid=fork();if(pid<0)return -1;
    if(!pid){
        if(slow){if(setsid()<0)_exit(1);pid_t ch=fork();if(ch<0)_exit(1);if(ch>0)_exit(0);}
        int null=open("/dev/null",O_RDWR);if(null<0)_exit(1);
        for(int i=0;i<3;i++)if(dup2(null,i)<0)_exit(1);
        for(int i=3;i<256;i++)close(i);
        execl("/bin/sh","sh",DISPATCH,k,v,(char *)0);_exit(127);
    }
    int st;pid_t w;do{w=waitpid(pid,&st,0);}while(w<0&&errno==EINTR);
    return w==pid&&WIFEXITED(st)&&!WEXITSTATUS(st)?0:-1;
}
static int talkback(const unsigned char *b,size_t n){
    if(!flag(SPEAKER_FLAG)||access("/tmp/alixer-media-stop",F_OK)==0)return -1;
    char media[32];state(S "media",media,sizeof(media));if(strcmp(media,"healthy"))return -1;
    char tmp[]=S ".talkback.XXXXXX";int f=mkstemp(tmp);if(f<0)return -1;
    int ok=write(f,b,n)==(ssize_t)n;if(close(f))ok=0;
    /* No overwrite: at most one audio packet can wait in RAM. */
    if(ok&&link(tmp,S "talkback.g711")==0){unlink(tmp);return 0;}
    unlink(tmp);return -1;
}

static int listen_chunk(mbedtls_ssl_context *s){
    char media[32];state(S "media",media,sizeof(media));
    if(!flag(MIC_FLAG)||strcmp(media,"healthy")||access("/tmp/alixer-media-stop",F_OK)==0)
        return msg(s,"409 Conflict","Microphone disabled or media unavailable\n");
    char tmp[]=S ".listen.XXXXXX";int f=mkstemp(tmp);
    if(f<0)return msg(s,"503 Service Unavailable","Cannot renew microphone lease\n");
    int ok=write(f,"1\n",2)==2;if(close(f))ok=0;
    if(!ok||rename(tmp,S "listen.request")){unlink(tmp);return msg(s,"503 Service Unavailable","Cannot renew microphone lease\n");}
    unsigned char data[4004];struct stat st;
    f=open(S "microphone.chunk",O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
    if(f<0)return reply(s,"204 No Content","application/octet-stream","",0,0);
    ssize_t n=-1;
    if(!fstat(f,&st)&&S_ISREG(st.st_mode)&&st.st_uid==0&&!(st.st_mode&077)&&st.st_size==sizeof(data)&&time(NULL)-st.st_mtime>=0&&time(NULL)-st.st_mtime<=3)
        n=read(f,data,sizeof(data));
    close(f);
    if(n!=sizeof(data))return reply(s,"204 No Content","application/octet-stream","",0,0);
    return reply(s,"200 OK","application/octet-stream",data,sizeof(data),0);
}

static int identity_read(mbedtls_ssl_context *s){
    char b[2048];FILE *f=popen(IDENTITY_HELPER " read","r");if(!f)return -1;
    size_t n=fread(b,1,sizeof(b)-1,f);int rc=pclose(f);
    if(rc||n==sizeof(b)-1)return msg(s,"503 Service Unavailable","Cannot read settings\n");
    return reply(s,"200 OK","text/plain",b,n,0);
}
static int identity_apply(mbedtls_ssl_context *s,const unsigned char *b,size_t n,int hostname_only){
    if(access("/tmp/alixer-ota-stage",F_OK)==0)return msg(s,"503 Service Unavailable","Maintenance active\n");
    char dir[]="/tmp/lsc/settings-ui.XXXXXX",path[160];
    if(!mkdtemp(dir))return msg(s,"503 Service Unavailable","Cannot create private staging area\n");
    snprintf(path,sizeof(path),"%s/%s",dir,hostname_only?"hostname":"lsc_tls_candidate.conf");
    int f=open(path,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,0600),ok=0,status=-1;
    if(f>=0){ok=write(f,b,n)==(ssize_t)n;if(close(f))ok=0;}
    if(ok){
        pid_t child=fork();
        if(child==0){
            int nullfd=open("/dev/null",O_RDWR);
            if(nullfd<0)_exit(126);
            dup2(nullfd,0);dup2(nullfd,1);dup2(nullfd,2);
            for(int i=3;i<256;i++)close(i);
            execl(IDENTITY_HELPER,IDENTITY_HELPER,hostname_only?"hostname":"apply",hostname_only?path:dir,(char*)0);
            _exit(127);
        }
        if(child>0){pid_t w;do{w=waitpid(child,&status,0);}while(w<0&&errno==EINTR);ok=w==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0;}
        else ok=0;
    }
    unlink(path);snprintf(path,sizeof(path),"%s/normalized",dir);unlink(path);rmdir(dir);
    return ok?msg(s,"200 OK",hostname_only?"Hostname saved; reboot to apply\n":"MQTT configuration validated and saved\n"):
              msg(s,"409 Conflict","Validation failed; previous configuration preserved\n");
}

static int ota_error(mbedtls_ssl_context *s,const char *status){
    return msg(s,status,status);
}
static int ota_response(mbedtls_ssl_context *s,const char *status,const char *type,const char *b,size_t n){
    return reply(s,status,type,b,n,0);
}
static long available_kb(void){FILE *f=fopen("/proc/meminfo","r");char b[128];long n=-1;if(!f)return -1;while(fgets(b,sizeof(b),f))if(sscanf(b,"MemAvailable: %ld kB",&n)==1)break;fclose(f);return n;}
/* Read-only differential rehearsal; temporary input and rollback journal. */
int delta_rehearse_fd(int,const char *,int);
#define STAGE "/tmp/alixer-ota-stage"
static void clean_stage(void){unlink(STAGE "/package");unlink(STAGE "/worker");unlink(STAGE "/maintenance.sh");rmdir(STAGE);}
static int copy_stream(FILE *in,const char *path,mode_t mode){
    unsigned char b[4096];size_t n;int fd=open(path,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,mode),rc=0;FILE *out;
    if(fd<0)return -1;out=fdopen(fd,"wb");if(!out){close(fd);return -1;}
    while((n=fread(b,1,sizeof(b),in))!=0)if(fwrite(b,1,n,out)!=n){rc=-1;break;}
    if(ferror(in)||fflush(out)||fsync(fd))rc=-1;
    if(fclose(out))rc=-1;return rc;
}
static int copy_fixed(const char *src,const char *dst,mode_t mode){FILE *f=fopen(src,"rb");int rc;if(!f)return -1;rc=copy_stream(f,dst,mode);fclose(f);return rc;}
static int stage_install(mbedtls_ssl_context *s,FILE *f,size_t len){
    struct statvfs space;pid_t p;int st,rc;
    if(statvfs("/etc/config",&space)||(unsigned long long)space.f_bavail*space.f_frsize<24576||available_kb()<(long)((len+1023)/1024+2560))return ota_error(s,"503 Insufficient maintenance reserve");
    if(mkdir(STAGE,0700))return ota_error(s,"409 Update already staged; reboot clears stale RAM stage");
    if(fseek(f,0,SEEK_SET)||copy_stream(f,STAGE "/package",0600)||copy_fixed("/usr/local/lsc/bin/mqtt_tls_session",STAGE "/worker",0700)||copy_fixed("/usr/alixer-ota/maintenance.sh",STAGE "/maintenance.sh",0700)){clean_stage();return ota_error(s,"503 Cannot prepare signed update");}
    /* Launch only a fixed local maintenance entry point, never user commands. */
    p=fork();if(p<0){clean_stage();return ota_error(s,"503 Cannot start update");}
    if(!p){int nullfd,i;pid_t child;alarm(0);if(setsid()<0)_exit(1);child=fork();if(child<0)_exit(1);if(child>0)_exit(0);
        nullfd=open("/dev/null",O_RDWR);if(nullfd<0)_exit(1);for(i=0;i<3;i++)if(dup2(nullfd,i)<0)_exit(1);for(i=3;i<256;i++)close(i);
        sleep(3);chdir("/");execl("/bin/sh","sh",STAGE "/maintenance.sh",(char*)NULL);_exit(1);
    }
    do{rc=waitpid(p,&st,0);}while(rc<0&&errno==EINTR);
    if(rc<0||!WIFEXITED(st)||WEXITSTATUS(st)){clean_stage();return ota_error(s,"503 Cannot start maintenance");}
    {const char msg[]="Paquete firmado aceptado. Mantenimiento programado; no desconectar la alimentacion. Consultar el resultado tras el reinicio.";return ota_response(s,"202 Accepted","text/plain; charset=utf-8",msg,sizeof(msg)-1);}
}
static int delta_receive(mbedtls_ssl_context *s,size_t len,int install){
    unsigned char b[4096];char temp[]="/tmp/alixer-delta.XXXXXX";int fd;FILE *f;size_t left=len;
    if(len<4492||len>5248392||(len-392)%4100)return ota_error(s,"422 Invalid delta package size");
    if(available_kb()<(long)((2*len+1023)/1024+2048))return ota_error(s,"503 Insufficient delta staging memory");
    fd=mkstemp(temp);if(fd<0)return ota_error(s,"503 Staging unavailable");
    if(unlink(temp)){close(fd);return ota_error(s,"503 Staging unavailable");}
    f=fdopen(fd,"w+b");if(!f){close(fd);return ota_error(s,"503 Staging unavailable");}
    alarm(120);
    while(left){size_t n=left>sizeof(b)?sizeof(b):left;if(read_all(s,b,n)||fwrite(b,1,n,f)!=n||available_kb()<2048){fclose(f);return ota_error(s,"503 Upload incomplete");}left-=n;}
    if(fflush(f)||fsync(fd)||delta_rehearse_fd(fd,NULL,-1)){fclose(f);return ota_error(s,"422 Delta or recovery journal rejected");}
    if(install){
        /* Only the signed differential, verified against live APP, reaches staging. */
        int rc=stage_install(s,f,len);fclose(f);return rc;
    }
    fclose(f);{const char msg[]="OTA diferencial verificada contra APP fisica. Copia de los bloques originales comprobada en RAM. Sin escritura SPI.";return ota_response(s,"200 OK","text/plain; charset=utf-8",msg,sizeof(msg)-1);}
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
    else if(!strcmp(line,"POST /api/listen HTTP/1.1"))route=5;
    else if(!strcmp(line,"GET /api/identity HTTP/1.1"))route=6;
    else if(!strcmp(line,"POST /api/mqtt-settings HTTP/1.1"))route=7;
    else if(!strcmp(line,"POST /api/hostname HTTP/1.1"))route=8;
    else if(!strcmp(line,"GET /api/ota_status HTTP/1.1"))route=9;
    else if(!strcmp(line,"POST /api/ota_delta_check HTTP/1.1"))route=10;
    else if(!strcmp(line,"POST /api/ota_install HTTP/1.1"))route=11;
    else return msg(s,"404 Not Found","Not found\n");
    while((line=strtok_r(NULL,"\r\n",&save))){
        char *v=strchr(line,':');if(!v||*line==' '||*line=='\t')goto bad;*v++=0;while(*v==' '||*v=='\t')v++;
        if(!strcasecmp(line,"Transfer-Encoding")||!strcasecmp(line,"Expect"))goto bad;
        if(!strcasecmp(line,"Host")){if(ho++||!valid(v,1,255,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.:-"))goto bad;strcpy(host,v);}
        if(!strcasecmp(line,"Origin")){if(or++||strlen(v)>=sizeof(origin))goto bad;strcpy(origin,v);}
        if(!strcasecmp(line,"Authorization")){if(ha++||strlen(v)>=sizeof(auth))goto bad;strcpy(auth,v);}
        if(!strcasecmp(line,"X-Alixer-Action")){if(ac++||strlen(v)>=sizeof(action))goto bad;strcpy(action,v);}
        if(!strcasecmp(line,"Content-Type")){if(ct++||strlen(v)>=sizeof(type))goto bad;strcpy(type,v);}
        if(!strcasecmp(line,"Content-Length")){if(cl++||!valid(v,1,7,"0123456789"))goto bad;n=(size_t)strtoul(v,NULL,10);if(n>((route==10||route==11)?5248392:MAX_BODY))goto bad;}
    }
    if(!ho)goto bad;
    int ar=authorized(auth);mbedtls_platform_zeroize(auth,sizeof(auth));mbedtls_platform_zeroize(h,sizeof(h));
    /* Recovery remains available if CONFIG has no usable media credentials.
     * With configured credentials all routes require authentication. */
    if(ar==-2 && (route==1||route>=9))ar=0;
    if(ar==-2)return msg(s,"503 Service Unavailable","Configure private http_user and http_pass in /etc/config/ipcd.conf first.\n");
    if(ar){const char b[]="Authentication required\n";return reply(s,"401 Unauthorized","text/plain",b,sizeof(b)-1,1);}
    if(route==9){
        char b[160];size_t k=0;
        if(n)goto bad;
        FILE *f=fopen("/etc/config/alixer-ota-status","r");
        if(f){k=fread(b,1,sizeof(b)-1,f);fclose(f);}
        if(!k){strcpy(b,"ready");k=5;}
        return reply(s,"200 OK","text/plain",b,k,0);
    }
    if(route<=2||route==6){if(n)goto bad;return route==6?identity_read(s):route==1?page(s,html):status(s);}
    char expected[264];snprintf(expected,sizeof(expected),"https://%s",host);
    if(!or||strcmp(origin,expected)||!ac||strcmp(action,route==3?"hardware":route==4?"talkback":route==5?"listen":route==10?"validate":route==11?"install":"identity"))
        return msg(s,"403 Forbidden","Same-origin explicit action required\n");
    if(!cl||!n||!ct)goto bad;
    if(route==10||route==11){
        if(strcmp(type,"application/octet-stream"))goto bad;
        if(access(STAGE,F_OK)==0)return msg(s,"409 Conflict","OTA maintenance already staged\n");
        return delta_receive(s,n,route==11);
    }
    unsigned char b[MAX_BODY+1];if(read_all(s,b,n))return -1;b[n]=0;
    if(route==7||route==8){
        if(strcmp(type,"text/plain")||memchr(b,0,n)||(route==8&&n>64))goto bad;
        alarm(55);int rc=identity_apply(s,b,n,route==8);mbedtls_platform_zeroize(b,sizeof(b));return rc;
    }
    if(n>1600)goto bad;
    if(route==5){if(strcmp(type,"application/octet-stream")||n!=1||b[0]!=1)goto bad;return listen_chunk(s);}
    if(route==4){
        if(strcmp(type,"application/octet-stream"))goto bad;
        return talkback(b,n)?msg(s,"409 Conflict","Audio unavailable or busy\n"):msg(s,"202 Accepted","Queued\n");
    }
    if((strcmp(type,"text/plain")&&strcasecmp(type,"text/plain;charset=UTF-8")&&strcasecmp(type,"text/plain; charset=UTF-8"))||n>64||memchr(b,0,n))goto bad;
    char *k=(char*)b,*v=strchr(k,' ');if(!v)goto bad;*v++=0;
    if(!command_ok(k,v))goto bad;
    if((!strcmp(k,"ptz")&&strcmp(v,"stop"))||!strcmp(k,"home")||!strcmp(k,"preset")){
        if(!flag(S "ptz-calibrated")||!flag(S "ptz-network-enable"))return msg(s,"409 Conflict","PTZ calibration/authorization required\n");
        if(flag(S "ptz-moving"))return msg(s,"409 Conflict","PTZ busy\n");
    }
    if(access("/tmp/alixer-ota-stage",F_OK)==0 || (strcmp(k,"media") && access("/tmp/alixer-media-stop",F_OK)==0))return msg(s,"503 Service Unavailable","Maintenance active\n");
    if(!strcmp(k,"audio")&&!strcmp(v,"tone")){
        /* 1 second, bounded amplitude, exact existing queue; no browser mic. */
        unsigned char tone[8000];
        for(unsigned i=0;i<sizeof(tone);i++)tone[i]=(i*880U/8000U)%2?175:47;
        return talkback(tone,sizeof(tone))?msg(s,"409 Conflict","Speaker disabled, media unavailable or queue busy\n"):msg(s,"202 Accepted","Test tone queued\n");
    }

    if(dispatch(k,v))return msg(s,"503 Service Unavailable","Dispatcher rejected command; check media state\n");
    if(!strcmp(k,"white_light")||!strcmp(k,"white_light/brightness")){
        int wanted=!strcmp(k,"white_light")?(!strcmp(v,"ON")):(atoi(v)>0);
        int wanted_duty=!strcmp(k,"white_light/brightness")?(atoi(v)==100?990000:atoi(v)*10000):-1;
        for(int i=0;i<15;i++){
            int en=number("/sys/class/pwm/pwmchip0/pwm0/enable",1);
            int duty=number("/sys/class/pwm/pwmchip0/pwm0/duty_cycle",1000000);
            if(en==wanted&&(!wanted||wanted_duty<0||duty==wanted_duty))
                return msg(s,"200 OK","White light state confirmed\n");
            usleep(100000);
        }
        /* The command was queued but we cannot claim hardware readback. */
        return msg(s,"202 Accepted","White light requested; readback not yet confirmed\n");
    }
    return msg(s,"202 Accepted","Command submitted; verify live state\n");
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
    puts("AlixerCam unified HTTPS listener ready");fflush(stdout);
    while(!stopping){
        r=mbedtls_net_accept(&listener,&client,NULL,0,NULL);if(r){if(r==MBEDTLS_ERR_SSL_WANT_READ)continue;break;}
        if(available_kb()<4096){mbedtls_net_free(&client);continue;}
        pid_t pid=fork();
        if(!pid){(void)prctl(PR_SET_NAME,"lsc-https-req",0,0,0);close(listener.fd);listener.fd=-1;alarm(8);r=connection(&client,argv[3],argv[4],argv[5]);mbedtls_net_free(&client);_exit(r?1:0);}
        close(client.fd);client.fd=-1;if(pid<0)break;
        int st;while(waitpid(pid,&st,0)<0&&errno==EINTR){if(stopping)kill(pid,SIGTERM);}
    }
    mbedtls_net_free(&listener);return stopping?0:1;
}

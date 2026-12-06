/* Experimental persistent MQTT TLS session: exact-topic subscription and availability. No actuator execution. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <time.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <net/if.h>
#include <arpa/inet.h>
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
/* Optional, read-only HA diagnostic. No physical commands are executed. */
static int safe_id(const char *s) {
    size_t i,n=strlen(s);
    if(!n || n>64) return 0;
    for(i=0;i<n;i++) if(!((s[i]>='a'&&s[i]<='z')||(s[i]>='A'&&s[i]<='Z')||
        (s[i]>='0'&&s[i]<='9')||s[i]=='_'||s[i]=='-')) return 0;
    return 1;
}
static int publish_text(mbedtls_ssl_context *s,const char *topic,const char *value,int retain) {
    unsigned char buf[MAX_FIELD+MAX_PAYLOAD+2]; size_t n=0,len=strlen(value);
    if(strlen(topic)>MAX_FIELD || len>MAX_PAYLOAD) return -1;
    field(buf,&n,topic,strlen(topic)); memcpy(buf+n,value,len); n+=len;
    return packet(s,retain?0x31:0x30,buf,n);
}
static int publish_uptime(mbedtls_ssl_context *s,const char *topic) {
    FILE *f=fopen("/proc/uptime","r"); unsigned long seconds; char value[32]; int ok;
    if(!f) return -1;
    ok=fscanf(f,"%lu",&seconds); fclose(f);
    if(ok!=1) return -1;
    snprintf(value,sizeof(value),"%lu",seconds);
    return publish_text(s,topic,value,1);
}
static int publish_memory(mbedtls_ssl_context *s,const char *topic) {
    FILE *f=fopen("/proc/meminfo","r"); char line[128], value[32]; unsigned long kb;
    int found=0;
    if(!f) return -1;
    while(fgets(line,sizeof(line),f)) {
        if(sscanf(line,"MemAvailable: %lu kB",&kb)==1) { found=1; break; }
    }
    fclose(f);
    if(!found) return 0; /* Do not invent a value on old kernels. */
    snprintf(value,sizeof(value),"%lu",kb);
    return publish_text(s,topic,value,1);
}
/* Legacy identity: preserve discovery unique IDs and exact topic paths. */
struct legacy_entity { const char *component,*id,*name,*state,*command,*extra; int actuator; };
static const struct legacy_entity legacy_entities[]={
 {"binary_sensor","rtsp","RTSP","status/rtsp",NULL,",\"payload_on\":\"ON\",\"payload_off\":\"OFF\"",0},
 {"binary_sensor","onvif","ONVIF","status/onvif",NULL,",\"payload_on\":\"ON\",\"payload_off\":\"OFF\"",0},
 {"binary_sensor","wsd","WS Discovery","status/wsd",NULL,",\"payload_on\":\"ON\",\"payload_off\":\"OFF\"",0},
 {"sensor","ip","IP","status/ip",NULL,"",0},
 {"sensor","position","PTZ Position (steps)","ptz/position",NULL,"",0},
 {"button","home","PTZ Home",NULL,"cmd/home",",\"payload_press\":\"1\"",1},
 {"button","left","PTZ Left",NULL,"cmd/ptz",",\"payload_press\":\"left\"",1},
 {"button","right","PTZ Right",NULL,"cmd/ptz",",\"payload_press\":\"right\"",1},
 {"button","up","PTZ Up",NULL,"cmd/ptz",",\"payload_press\":\"up\"",1},
 {"button","down","PTZ Down",NULL,"cmd/ptz",",\"payload_press\":\"down\"",1},
 {"sensor","night_mode","Vision nocturna","status/night_mode",NULL,"",0},
 {"sensor","vision_policy","Politica de vision","status/vision_policy",NULL,"",0},
 {"binary_sensor","ptz_moving","PTZ en movimiento","status/ptz_moving",NULL,",\"payload_on\":\"ON\",\"payload_off\":\"OFF\"",0},
 {"button","ptz_stop","PTZ Stop",NULL,"cmd/ptz",",\"payload_press\":\"stop\"",1},
 {"button","preset_save1","Guardar preset 1",NULL,"cmd/preset",",\"payload_press\":\"save1\"",1},
 {"button","preset_save2","Guardar preset 2",NULL,"cmd/preset",",\"payload_press\":\"save2\"",1},
 {"button","preset_save3","Guardar preset 3",NULL,"cmd/preset",",\"payload_press\":\"save3\"",1},
 {"button","preset_save4","Guardar preset 4",NULL,"cmd/preset",",\"payload_press\":\"save4\"",1},
 {"button","preset_go1","Ir a preset 1",NULL,"cmd/preset",",\"payload_press\":\"go1\"",1},
 {"button","preset_go2","Ir a preset 2",NULL,"cmd/preset",",\"payload_press\":\"go2\"",1},
 {"button","preset_go3","Ir a preset 3",NULL,"cmd/preset",",\"payload_press\":\"go3\"",1},
 {"button","preset_go4","Ir a preset 4",NULL,"cmd/preset",",\"payload_press\":\"go4\"",1},
 {"sensor","ambient_raw","Luminosidad ADC","status/ambient_raw",NULL,"",0},
 {"binary_sensor","ptz_calibrated","PTZ calibrado","status/ptz_calibrated",NULL,",\"payload_on\":\"ON\",\"payload_off\":\"OFF\"",0},
 {"binary_sensor","ir_led","Infrarrojos","status/ir_led",NULL,",\"payload_on\":\"ON\",\"payload_off\":\"OFF\"",0},
 {"button","vision_day","Vision dia",NULL,"cmd/vision",",\"payload_press\":\"day\"",1},
 {"button","vision_ir","Vision infrarroja",NULL,"cmd/vision",",\"payload_press\":\"ir\"",1},
 {"button","vision_color","Vision color",NULL,"cmd/vision",",\"payload_press\":\"color\"",1},
 {"button","vision_auto","Vision automatica",NULL,"cmd/vision",",\"payload_press\":\"auto\"",1},
 {"button","vision_manual","Vision manual",NULL,"cmd/vision",",\"payload_press\":\"manual\"",1},
 {"switch","status_led","LED Estado","status/status_led","cmd/status_led",",\"payload_on\":\"ON\",\"payload_off\":\"OFF\"",1},
 {"light","white_light","Luz Blanca","status/white_light","cmd/white_light",",\"payload_on\":\"ON\",\"payload_off\":\"OFF\",\"brightness_scale\":100",1}
};
static int publish_legacy_discovery(mbedtls_ssl_context *s,const char *id,const char *base,const char *availability,int controls){
    size_t i;
    for(i=0;i<sizeof(legacy_entities)/sizeof(legacy_entities[0]);i++){
        const struct legacy_entity *e=&legacy_entities[i];
        char topic[200],json[2048],state[650]="",cmd[650]="",brightness[1300]="";
        int k;
        if(e->actuator&&(!controls || (controls==2&&!strcmp(e->component,"button")&&strncmp(e->id,"vision_",7))))continue;
        if(e->state){k=snprintf(state,sizeof(state),",\"state_topic\":\"%s/%s\"",base,e->state);if(k<0||(size_t)k>=sizeof(state))return -1;}
        if(e->command){k=snprintf(cmd,sizeof(cmd),",\"command_topic\":\"%s/%s\"",base,e->command);if(k<0||(size_t)k>=sizeof(cmd))return -1;}
        if(!strcmp(e->id,"white_light")){
            k=snprintf(brightness,sizeof(brightness),",\"brightness_command_topic\":\"%s/cmd/white_light/brightness\",\"brightness_state_topic\":\"%s/status/white_light/brightness\"",base,base);
            if(k<0||(size_t)k>=sizeof(brightness))return -1;
        }
        k=snprintf(topic,sizeof(topic),"homeassistant/%s/%s/%s/config",e->component,id,e->id);
        if(k<0||(size_t)k>=sizeof(topic))return -1;
        k=snprintf(json,sizeof(json),"{\"name\":\"%s\",\"unique_id\":\"%s_%s\",\"availability_topic\":\"%s\",\"payload_available\":\"ON\",\"payload_not_available\":\"OFF\",\"device\":{\"identifiers\":[\"%s\"],\"name\":\"AlixerCam LSC\",\"manufacturer\":\"LSC\",\"model\":\"3206233\"}%s%s%s%s}",e->name,id,e->id,availability,id,state,cmd,brightness,e->extra);
        if(k<0||(size_t)k>=sizeof(json)||publish_text(s,topic,json,1))return -1;
    }
    return 0;
}
#ifdef LSC_TEST_BUILD
static int publish_fixture_states(mbedtls_ssl_context *s,const char *base){
    #ifndef LSC_STATE_SCRIPT
#define LSC_STATE_SCRIPT "/usr/local/lsc/scripts/legacy-state.sh"
#endif
    const char *script=LSC_STATE_SCRIPT;
    const char *fixture=getenv("LSC_TEST_STATE_SCRIPT");
    FILE *f;char line[180],topic[MAX_FIELD+1];int failed=0;
    /* Fixed local command; fixture override is restricted to test builds. */
#ifdef LSC_TEST_BUILD
    if(fixture&&*fixture)script=fixture;
#else
    (void)fixture;
#endif
    f=popen(script,"r");if(!f)return -1;
    while(fgets(line,sizeof(line),f)){
        char *val=strchr(line,'=');size_t n;int k;
        if(!val)continue;
        *val++=0;n=strlen(val);
        if(!n||val[n-1]!='\n')continue;
        val[--n]=0;
        if(!strcmp(line,"status/rtsp")||!strcmp(line,"status/onvif")||!strcmp(line,"status/wsd")||!strcmp(line,"status/events")||!strcmp(line,"status/status_led")||!strcmp(line,"status/white_light")){
            if(strcmp(val,"ON")&&strcmp(val,"OFF"))continue;
        }else if(!strcmp(line,"status/ip")){
            if(!n||n>15||strspn(val,"0123456789.")!=n)continue;
        }else if(!strcmp(line,"ptz/position")){
            if(!n||n>40||strspn(val,"0123456789,-")!=n)continue;
        }else if(!strcmp(line,"status/white_light/brightness")){
            if(!n||n>3||strspn(val,"0123456789")!=n||atoi(val)>100)continue;
        }else continue;
        k=snprintf(topic,sizeof(topic),"%s/%s",base,line);
        if(k<0||(size_t)k>=sizeof(topic)||publish_text(s,topic,val,1)){failed=1;break;}
    }
    if(pclose(f)!=0)fprintf(stderr,"Some local states unavailable\n");
    return failed?-1:0;
}

#endif
/* Native, read-only collection: no subprocesses, no sysfs writes. */
static long available_kb(void){
    FILE *f=fopen("/proc/meminfo","r");char line[128];long n=-1;
    if(!f)return -1;
    while(fgets(line,sizeof(line),f))if(sscanf(line,"MemAvailable: %ld kB",&n)==1)break;
    fclose(f);return n;
}
static int read_number(const char *path,unsigned long *v){
    FILE *f=fopen(path,"r");int ok;if(!f)return -1;ok=fscanf(f,"%lu",v);fclose(f);return ok==1?0:-1;
}
static int port_state(const char *path,unsigned port,unsigned state){
    FILE *f=fopen(path,"r");char line[512];unsigned p,st;
    if(!f)return -1;
    while(fgets(line,sizeof(line),f)){
        if(sscanf(line," %*u: %*8[0-9A-Fa-f]:%x %*8[0-9A-Fa-f]:%*x %x",&p,&st)==2&&p==port&&st==state){fclose(f);return 1;}
    }
    if(ferror(f)){fclose(f);return -1;}fclose(f);return 0;
}
static int native_publish(mbedtls_ssl_context *s,const char *base,const char *suffix,const char *value){
    char topic[MAX_FIELD+1];int n=snprintf(topic,sizeof(topic),"%s/%s",base,suffix);
    return n<0||(size_t)n>=sizeof(topic)||publish_text(s,topic,value,1)?-1:0;
}
/* Read the motor driver's raw steps; never open a motor device for writes. */
#ifndef LSC_MOTOR0_POS
#define LSC_MOTOR0_POS "/sys/devices/platform/motor0/motor/current_pos"
#define LSC_MOTOR1_POS "/sys/devices/platform/motor1/motor/current_pos"
#endif
static int motor_position(const char *path,long *v){
    FILE *f=fopen(path,"r");char line[64],tail;int ok;
    if(!f)return -1;
    ok=fgets(line,sizeof(line),f)!=NULL;fclose(f);
    if(!ok||sscanf(line,"current-pos:%ld %c",v,&tail)!=1||*v<0||*v>1000000)return -1;
    return 0;
}
static int publish_legacy_states(mbedtls_ssl_context *s,const char *base){
#ifdef LSC_TEST_BUILD
    if(getenv("LSC_TEST_STATE_SCRIPT"))return publish_fixture_states(s,base);
#endif
    const char *names[]={"status/rtsp","status/onvif","status/wsd"};
    unsigned ports[]={8554,8080,3702};size_t i;unsigned long led,en,period,duty;char val[32];int st,fd;
    struct ifreq req;
    long pan,tilt;
    struct stat mark;
    int calibrated=lstat("/tmp/lsc/state/ptz-calibrated",&mark)==0 && S_ISREG(mark.st_mode) && mark.st_uid==0 && !(mark.st_mode&077);
    if(native_publish(s,base,"status/ptz_calibrated",calibrated?"ON":"OFF"))return -1;
    int moving=lstat("/tmp/lsc/state/ptz-moving",&mark)==0 && S_ISREG(mark.st_mode) && mark.st_uid==0;
    if(native_publish(s,base,"status/ptz_moving",moving?"ON":"OFF"))return -1;
    FILE *policy=fopen("/tmp/lsc/state/night-mode-policy","r");
    if(policy){
        if(fgets(val,sizeof(val),policy)){val[strcspn(val,"\r\n")]=0;
            if(!strcmp(val,"manual")||!strcmp(val,"auto"))
                if(native_publish(s,base,"status/vision_policy",val)){fclose(policy);return -1;}
        }
        fclose(policy);
    }
    FILE *mode=fopen("/tmp/lsc/state/night-mode","r");
    if(mode){
        if(fgets(val,sizeof(val),mode)){val[strcspn(val,"\r\n")]=0;
            if(!strcmp(val,"day")||!strcmp(val,"ir")||!strcmp(val,"color")||!strcmp(val,"manual")||!strcmp(val,"error")||!strcmp(val,"auto-waiting")||!strcmp(val,"adc-unavailable")||!strcmp(val,"invalid-request"))
                if(native_publish(s,base,"status/night_mode",val)){fclose(mode);return -1;}
        }
        fclose(mode);
    }
    unsigned long adc;
    if(!read_number("/sys/bus/iio/devices/iio:device0/in_voltage0_raw",&adc)&&adc<=4095){
        snprintf(val,sizeof(val),"%lu",adc);if(native_publish(s,base,"status/ambient_raw",val))return -1;
    }
    if(!read_number("/sys/class/leds/ir_led/brightness",&led)&&native_publish(s,base,"status/ir_led",led?"ON":"OFF"))return -1;
    if(calibrated&&!motor_position(LSC_MOTOR0_POS,&pan)&&!motor_position(LSC_MOTOR1_POS,&tilt)){
        snprintf(val,sizeof(val),"%ld,%ld",pan,tilt);
        if(native_publish(s,base,"ptz/position",val))return -1;
    }else if(native_publish(s,base,"ptz/position","unknown"))return -1;
    for(i=0;i<3;i++){
        st=port_state(i==2?"/proc/net/udp":"/proc/net/tcp",ports[i],i==2?7:10);
        if(st>=0&&native_publish(s,base,names[i],st?"ON":"OFF"))return -1;
    }
    fd=socket(AF_INET,SOCK_DGRAM,0);
    if(fd>=0){memset(&req,0,sizeof(req));strcpy(req.ifr_name,"wlan0");
        if(!ioctl(fd,SIOCGIFADDR,&req)&&inet_ntop(AF_INET,&((struct sockaddr_in*)&req.ifr_addr)->sin_addr,val,sizeof(val))){close(fd);if(native_publish(s,base,"status/ip",val))return -1;}
        else close(fd);
    }
    if(!read_number("/sys/class/leds/state_led/brightness",&led)&&native_publish(s,base,"status/status_led",led?"ON":"OFF"))return -1;
    if(!read_number("/sys/class/pwm/pwmchip0/pwm0/enable",&en)&&en<=1){
        if(native_publish(s,base,"status/white_light",en?"ON":"OFF"))return -1;
        if(!en){if(native_publish(s,base,"status/white_light/brightness","0"))return -1;}
        else if(!read_number("/sys/class/pwm/pwmchip0/pwm0/period",&period)&&period==1000000&&!read_number("/sys/class/pwm/pwmchip0/pwm0/duty_cycle",&duty)&&duty<=period){
            snprintf(val,sizeof(val),"%lu",duty>=990000?100:duty/10000);if(native_publish(s,base,"status/white_light/brightness",val))return -1;
        }
    }
    return 0;
}

/* Exact topics only, no shell interpolation, one bounded hardware worker. */
static const char *control_names[]={"ptz","home","status_led","white_light","white_light/brightness","vision","preset"};
#define CONTROL_COUNT 7
static int control_value(unsigned index,const unsigned char *p,size_t n,char value[16]) {
    size_t i; unsigned number=0;
    if(!n || n>=16 || memchr(p,0,n))return 0;
    memcpy(value,p,n);value[n]=0;
    switch(index) {
      case 0: return !strcmp(value,"left")||!strcmp(value,"right")||!strcmp(value,"up")||!strcmp(value,"down")||!strcmp(value,"stop");
      case 1: return !strcmp(value,"1");
      case 2: case 3: return !strcmp(value,"ON")||!strcmp(value,"OFF");
      case 6:
        return (n==5&&!strncmp(value,"save",4)&&value[4]>='1'&&value[4]<='4')||
               (n==3&&!strncmp(value,"go",2)&&value[2]>='1'&&value[2]<='4');
      case 5: return !strcmp(value,"day")||!strcmp(value,"ir")||!strcmp(value,"color")||!strcmp(value,"auto")||!strcmp(value,"manual");
      case 4:
        if(n>3)return 0;
        for(i=0;i<n;i++){if(p[i]<'0'||p[i]>'9')return 0;number=number*10+(unsigned)(p[i]-'0');}
        return number<=100;
    }
    return 0;
}

/* Native light control: no shell or process allocation. Only the known SC2336 board interfaces. */
#ifndef LSC_LED_PATH
#define LSC_LED_PATH "/sys/class/leds/state_led"
#endif
#ifndef LSC_PWM_PATH
#define LSC_PWM_PATH "/sys/class/pwm/pwmchip0/pwm0"
#endif
static int write_value(const char *path,const char *value){
    FILE *f=fopen(path,"w");int ok;
    if(!f)return -1;
    ok=fputs(value,f)>=0;
    if(fclose(f))ok=0;
    return ok?0:-1;
}
static int native_light(unsigned index,const char *value){
    unsigned long period,en,duty;char buf[32];int pct;
    if(index==2){
        if(write_value(LSC_LED_PATH "/trigger","none"))return -1;
        return write_value(LSC_LED_PATH "/brightness",!strcmp(value,"ON")?"1":"0");
    }
    if(index!=3&&index!=4)return -1;
    if(read_number(LSC_PWM_PATH "/enable",&en)||en>1)return -1;
    /* OFF remains available even if the vendor PWM mode has changed. */
    if((index==3&&!strcmp(value,"OFF"))||(index==4&&!strcmp(value,"0")))
        return write_value(LSC_PWM_PATH "/enable","0");
    if(read_number(LSC_PWM_PATH "/period",&period)||period!=1000000)return -1;
    if(index==3){
        if(read_number(LSC_PWM_PATH "/duty_cycle",&duty)||duty>period)return -1;
        if(!duty&&write_value(LSC_PWM_PATH "/duty_cycle","500000"))return -1;
    }else{
        pct=atoi(value);if(pct<0||pct>100)return -1;
        if(!pct)return write_value(LSC_PWM_PATH "/enable","0");
        snprintf(buf,sizeof(buf),"%lu",pct==100?990000UL:(unsigned long)pct*10000UL);
        if(write_value(LSC_PWM_PATH "/duty_cycle",buf))return -1;
    }
    return en?0:write_value(LSC_PWM_PATH "/enable","1");
}
/* Vision and white PWM are serialized in the media owner, not the
 * possibly long-running PTZ child. Requests are root-only and one-shot. */
static int native_queue(unsigned index,const char *value){
    const char *dst=index==5?"/tmp/lsc/state/night-mode.request":"/tmp/lsc/state/white-light.request";
    char tmp[]="/tmp/lsc/state/.mqtt-control.XXXXXX",line[24],state[24];
    if(access("/tmp/alixer-media-stop",F_OK)==0)return -1;
    FILE *f=fopen("/tmp/lsc/state/media","r");if(!f)return -1;
    int ready=fgets(state,sizeof(state),f)!=NULL&&!strcmp(state,"healthy\n");fclose(f);
    if(!ready)return -1;
    int fd=mkstemp(tmp);if(fd<0)return -1;
    int n=snprintf(line,sizeof(line),"%s\n",value);
    int ok=n>0&&n<(int)sizeof(line)&&write(fd,line,n)==n;
    if(close(fd))ok=0;
    if(ok&&rename(tmp,dst)==0)return 0;
    unlink(tmp);return -1;
}
static int start_control(pid_t *worker,unsigned index,const unsigned char *p,size_t n) {
    char value[16]; pid_t pid;
    if(!control_value(index,p,n,value))return 0;
    if(*worker>0){pid_t w=waitpid(*worker,NULL,WNOHANG);if(w==*worker||(w<0&&errno==ECHILD))*worker=0;}
    if(index==0&&!strcmp(value,"stop")&&*worker>0) {
        int f=open("/tmp/lsc/state/ptz-stop",O_WRONLY|O_CREAT|O_NOFOLLOW,0600);
        if(f>=0)close(f);
        return f<0?-1:0;
    }
    if(*worker>0)return 0;
    pid=fork();
    if(pid<0)return -1;
    if(pid==0){
        #ifndef LSC_DISPATCH_SCRIPT
#define LSC_DISPATCH_SCRIPT "/usr/local/lsc/scripts/hardware-dispatch.sh"
#endif
        const char *script=LSC_DISPATCH_SCRIPT;
        /* Local fixture only, never populated from MQTT. */
        const char *fixture=getenv("LSC_TEST_DISPATCH");
        #ifdef LSC_TEST_BUILD
        if(fixture&&*fixture)script=fixture;
#else
        (void)fixture;
#endif
        /* Child must not hold the parent's TLS socket or keepalive timer. */
        int fd; alarm(0); for(fd=3;fd<256;fd++)close(fd);
        execl("/bin/sh","sh",script,control_names[index],value,(char *)0);
        _exit(127);
    }
    *worker=pid;return 0;
}
int main(int argc, char **argv) {
    int r, rc = 1;
    unsigned char type, password[MAX_FIELD], body[MAX_PACKET], incoming[MAX_PACKET];
    size_t passlen=0, n=0, received=0;
    int ping_pending=0;
    long last_ping, last_telemetry=0;
    int check_only=argc==10 && !strcmp(argv[9],"--check");
    int diagnostic=argc==10 && !check_only;
    int controls=!check_only && getenv("LSC_CONTROL_ENABLE") && !strcmp(getenv("LSC_CONTROL_ENABLE"),"1");
    if(controls && getenv("LSC_LIGHTS_ONLY") && !strcmp(getenv("LSC_LIGHTS_ONLY"),"1"))controls=2;
    int legacy=diagnostic && getenv("LSC_LEGACY_ENABLE") && !strcmp(getenv("LSC_LEGACY_ENABLE"),"1");
    char legacy_base[MAX_FIELD+1];
    char control_topics[CONTROL_COUNT][MAX_FIELD+1];
    pid_t worker=0;
    char telemetry[MAX_FIELD+1], discovery[160], config[2048];
    char memory[MAX_FIELD+1], memory_discovery[160], memory_config[2048];
    /* Clean session, retained QoS 0 will, username and password. */
    unsigned char proto[]={0,4,'M','Q','T','T',4,0xe6,0,15};
    const unsigned char disconnect[] = {0xe0,0};
    const unsigned char ping[] = {0xc0,0};
    mbedtls_net_context net;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt ca;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context rng;
    if ((argc != 9 && argc != 10) || !argv[1][0] ||
        !ascii_field(argv[4],23) || !ascii_field(argv[5],MAX_FIELD) ||
        !ascii_field(argv[7],MAX_FIELD) || !ascii_field(argv[8],MAX_FIELD) ||
        strpbrk(argv[7],"#+") || strpbrk(argv[8],"#+") || !strcmp(argv[7],argv[8])) {
        fprintf(stderr,"Usage: %s HOST PORT CA CLIENT_ID USER PASSWORD_FILE STATUS_TOPIC COMMAND_TOPIC [DEVICE_ID|--check]\n",argv[0]); return 2;
    }
    if(controls) {
        const char suffix[]="/cmd/ptz";
        size_t len=strlen(argv[8]),tail=sizeof(suffix)-1;
        unsigned i;
        if(len<=tail || strcmp(argv[8]+len-tail,suffix))return 2;
        for(i=0;i<CONTROL_COUNT;i++){
            int k=snprintf(control_topics[i],sizeof(control_topics[i]),"%.*s/cmd/%s",(int)(len-tail),argv[8],control_names[i]);
            if(k<0 || (size_t)k>=sizeof(control_topics[i]))return 2;
        }
    }
    if(diagnostic) {
        const char suffix[]="/status/online";
        size_t len=strlen(argv[7]), tail=sizeof(suffix)-1;
        int k;
        /* Restrict interpolation into JSON; normal MQTT topics can be wider. */
        if(!safe_id(argv[9]) || strpbrk(argv[7],"\\\"") ||
            len<=tail || strcmp(argv[7]+len-tail,suffix)) {
            fprintf(stderr,"Diagnostic requires safe device ID and BASE/status/online\n"); return 2;
        }
        if(legacy){
            if(len-tail>128 || strspn(argv[7],"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_/-")!=len)return 2;
            memcpy(legacy_base,argv[7],len-tail);legacy_base[len-tail]=0;
        }
        k=snprintf(telemetry,sizeof(telemetry),"%.*s/status/uptime",(int)(len-tail),argv[7]);
        if(k<0 || (size_t)k>=sizeof(telemetry)) return 2;
        k=snprintf(discovery,sizeof(discovery),"homeassistant/sensor/%s/uptime/config",argv[9]);
        if(k<0 || (size_t)k>=sizeof(discovery)) return 2;
        k=snprintf(config,sizeof(config),
            "{\"name\":\"Uptime\",\"unique_id\":\"%s_uptime\",\"state_topic\":\"%s\","
            "\"availability_topic\":\"%s\",\"payload_available\":\"ON\",\"payload_not_available\":\"OFF\","
            "\"device_class\":\"duration\",\"unit_of_measurement\":\"s\",\"entity_category\":\"diagnostic\","
            "\"device\":{\"identifiers\":[\"%s\"],\"name\":\"AlixerCam LSC\"}}",
            argv[9],telemetry,argv[7],argv[9]);
        if(k<0 || (size_t)k>=sizeof(config)) return 2;
        k=snprintf(memory,sizeof(memory),"%.*s/status/memory_available",(int)(len-tail),argv[7]);
        if(k<0 || (size_t)k>=sizeof(memory)) return 2;
        k=snprintf(memory_discovery,sizeof(memory_discovery),"homeassistant/sensor/%s/memory_available/config",argv[9]);
        if(k<0 || (size_t)k>=sizeof(memory_discovery)) return 2;
        k=snprintf(memory_config,sizeof(memory_config),
            "{\"name\":\"Available memory\",\"unique_id\":\"%s_memory_available\",\"state_topic\":\"%s\","
            "\"availability_topic\":\"%s\",\"payload_available\":\"ON\",\"payload_not_available\":\"OFF\","
            "\"device_class\":\"data_size\",\"unit_of_measurement\":\"kB\",\"entity_category\":\"diagnostic\","
            "\"device\":{\"identifiers\":[\"%s\"],\"name\":\"AlixerCam LSC\"}}",
            argv[9],memory,argv[7],argv[9]);
        if(k<0 || (size_t)k>=sizeof(memory_config)) return 2;
    }
    {long kb=available_kb();if(kb>=0&&kb<4096){fprintf(stderr,"Low memory: TLS startup deferred (%ld kB)\n",kb);return 75;}}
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
    if(check_only) body[7]=0xc2;
    else { field(body,&n,argv[7],strlen(argv[7])); field(body,&n,"OFF",3); }
    field(body,&n,argv[5],strlen(argv[5])); field(body,&n,password,passlen);
    if (packet(&ssl,0x10,body,n) || recv_packet(&ssl,&type,incoming,&received) ||
        type!=0x20 || received!=2 || incoming[0]!=0 || incoming[1]!=0) { r=-2; goto fail; }
    mbedtls_platform_zeroize(password,sizeof(password)); mbedtls_platform_zeroize(body,sizeof(body));
    if(check_only) {
        if(write_all(&ssl,disconnect,sizeof(disconnect))) { r=-11; goto fail; }
        puts("MQTT authentication verified"); rc=0; goto done;
    }
    n=0; body[n++]=0; body[n++]=1;
    {
        unsigned i,count=controls==2?CONTROL_COUNT-2:controls?CONTROL_COUNT:1;
        for(i=0;i<count;i++){
            const char *topic=controls?control_topics[i+(controls==2?2:0)]:argv[8];
            field(body,&n,topic,strlen(topic));body[n++]=1;
        }
        if(packet(&ssl,0x82,body,n)||recv_packet(&ssl,&type,incoming,&received)||
           type!=0x90 || received!=2+count || incoming[0]!=0 || incoming[1]!=1){r=-3;goto fail;}
        for(i=0;i<count;i++)if(incoming[2+i]>1){r=-3;goto fail;}
    }
    if (publish_status(&ssl,argv[7],"ON")) { r=-4; goto fail; }
    alarm(0);
    last_ping=monotonic_sec();
    if(last_ping<0) { r=-12; goto fail; }
    if(diagnostic) {
        alarm(20);
        if(publish_text(&ssl,discovery,config,1) || publish_uptime(&ssl,telemetry) ||
            publish_text(&ssl,memory_discovery,memory_config,1) || publish_memory(&ssl,memory)) { r=-13; goto fail; }
        if(legacy && (publish_legacy_discovery(&ssl,argv[9],legacy_base,argv[7],controls) || publish_legacy_states(&ssl,legacy_base))){r=-15;goto fail;}
        last_telemetry=last_ping;
    }
    puts("MQTT session online"); fflush(stdout);
    while (!stopping) {
        size_t topiclen, offset; unsigned qos,command_index=0; unsigned char ack[2];
        /* Bound writes and partial packets; timeouts at packet boundaries trigger keepalive. */
        long now=monotonic_sec();
        if(worker>0 && waitpid(worker,NULL,WNOHANG)==worker){worker=0;if(legacy)last_telemetry=0;}
        alarm(20);
        if(now<0 || (ping_pending && now-last_ping>=10)) { r=-5; goto fail; }
        if(!ping_pending && now-last_ping>=5) {
            if(write_all(&ssl,ping,sizeof(ping))) { r=-5; goto fail; }
            ping_pending=1; last_ping=now;
        }
        if(now-last_telemetry>=10 && diagnostic) {
            long kb=available_kb();if(kb>=0&&kb<2048){fprintf(stderr,"Low memory: closing MQTT gracefully (%ld kB)\n",kb);break;}
            if(publish_uptime(&ssl,telemetry) || publish_memory(&ssl,memory)) { r=-13; goto fail; }
            if(legacy && worker==0 && publish_legacy_states(&ssl,legacy_base)){r=-15;goto fail;}
            last_telemetry=now;
        }
        r=recv_packet(&ssl,&type,incoming,&received);
        if(stopping) break;
        if(r==1) continue;
        if(r) goto fail;
        if(type==0xd0 && received==0 && ping_pending) { ping_pending=0; continue; }
        if((type&0xf0)!=0x30 || received<2) { r=-6; goto fail; }
        qos=(type>>1)&3; topiclen=((size_t)incoming[0]<<8)|incoming[1]; offset=2+topiclen;
        if(qos>1 || !topiclen || offset>received) { r=-7; goto fail; }
        {
            unsigned count=controls?CONTROL_COUNT:1;
            for(command_index=controls==2?2:0;command_index<count;command_index++){
                const char *topic=controls?control_topics[command_index]:argv[8];
                if(topiclen==strlen(topic)&&!memcmp(incoming+2,topic,topiclen))break;
            }
            if(command_index==count){r=-7;goto fail;}
        }
        if(qos==1) {
            if(received-offset<2 || !(incoming[offset]||incoming[offset+1])) { r=-8; goto fail; }
            ack[0]=incoming[offset++]; ack[1]=incoming[offset++];
        }
        if(received-offset>MAX_PAYLOAD) { r=-9; goto fail; }
        /* Drop retained and DUP deliveries; never execute arbitrary payloads. */
        if(controls && (controls!=2 || command_index>=2) && !(type&9)) {
            char value[16];
            if(control_value(command_index,incoming+offset,received-offset,value)){
#ifdef LSC_TEST_BUILD
                if(getenv("LSC_TEST_DISPATCH")){if(start_control(&worker,command_index,incoming+offset,received-offset)){r=-14;goto fail;}}
                else
#endif
                if(command_index==2){if(native_light(command_index,value))fprintf(stderr,"Light command rejected by local hardware\n");else if(legacy)last_telemetry=0;}
                else if(command_index==3||command_index==4||command_index==5){if(native_queue(command_index,value))fprintf(stderr,"Media control unavailable\n");else if(legacy)last_telemetry=0;}
                else if(start_control(&worker,command_index,incoming+offset,received-offset)){r=-14;goto fail;}
            }
        }
        printf("Command received (%lu bytes, retained=%u); %s\n",(unsigned long)(received-offset),type&1,controls?"opt-in controls":"no actuator action"); fflush(stdout);
        if(qos==1 && packet(&ssl,0x40,ack,2)) { r=-10; goto fail; }
    }
    alarm(10);
    if (publish_status(&ssl,argv[7],"OFF") || write_all(&ssl,disconnect,sizeof(disconnect))) { r=-11; goto fail; }
    rc=0; goto done;
fail:
    fprintf(stderr,"TLS/MQTT probe failed: %d\n",r);
done:
    /* Let the bounded adapter finish; no overlapping workers. */
    if(worker>0){kill(worker,SIGTERM);alarm(20);while(waitpid(worker,NULL,0)<0&&errno==EINTR){}}
    if (rc==0) (void)mbedtls_ssl_close_notify(&ssl);
    mbedtls_net_free(&net); mbedtls_ssl_free(&ssl); mbedtls_ssl_config_free(&conf);
    mbedtls_x509_crt_free(&ca); mbedtls_ctr_drbg_free(&rng); mbedtls_entropy_free(&entropy);
    mbedtls_platform_zeroize(password,sizeof(password));
    mbedtls_platform_zeroize(body,sizeof(body));
    alarm(0); return rc;
}

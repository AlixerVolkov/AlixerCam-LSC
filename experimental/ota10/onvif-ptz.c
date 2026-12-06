/* Calibrated LSC-only ONVIF PTZ. The legacy upstream motor driver is not used. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <math.h>
#include "ipcd.h"
#define S "/tmp/lsc/state/"
#define TOOL "/usr/local/lsc/bin/lsc-ptz"
#define ENV "<?xml version=\"1.0\" encoding=\"UTF-8\"?><s:Envelope xmlns:s=\"http://www.w3.org/2003/05/soap-envelope\" xmlns:tt=\"http://www.onvif.org/ver10/schema\" xmlns:tptz=\"http://www.onvif.org/ver20/ptz/wsdl\"><s:Body>"
#define END "</s:Body></s:Envelope>"
#define ABS "http://www.onvif.org/ver10/tptz/PanTiltSpaces/PositionGenericSpace"
#define REL "http://www.onvif.org/ver10/tptz/PanTiltSpaces/TranslationGenericSpace"
#define RANGE "<tt:XRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:XRange><tt:YRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:YRange>"
#define SPACES "<tt:AbsolutePanTiltPositionSpace><tt:URI>" ABS "</tt:URI>" RANGE "</tt:AbsolutePanTiltPositionSpace><tt:RelativePanTiltTranslationSpace><tt:URI>" REL "</tt:URI>" RANGE "</tt:RelativePanTiltTranslationSpace>"
#define CFG "<tt:Name>LSC PanTilt</tt:Name><tt:UseCount>2</tt:UseCount><tt:NodeToken>ptznode0</tt:NodeToken><tt:DefaultAbsolutePanTiltPositionSpace>" ABS "</tt:DefaultAbsolutePanTiltPositionSpace><tt:DefaultRelativePanTiltTranslationSpace>" REL "</tt:DefaultRelativePanTiltTranslationSpace><tt:PanTiltLimits><tt:Range><tt:URI>" ABS "</tt:URI>" RANGE "</tt:Range></tt:PanTiltLimits>"
#define NODE "<tt:Name>LSC PanTilt</tt:Name><tt:SupportedPTZSpaces>" SPACES "</tt:SupportedPTZSpaces><tt:MaximumNumberOfPresets>4</tt:MaximumNumberOfPresets><tt:HomeSupported>true</tt:HomeSupported>"
static int flag(const char *p){struct stat s;return !lstat(p,&s)&&S_ISREG(s.st_mode)&&s.st_uid==0&&!(s.st_mode&077);}
int lsc_ptz_enabled(void){
    return auth_is_configured()&&flag(S "ptz-calibrated")&&flag(S "ptz-network-enable")&&access("/tmp/alixer-media-stop",F_OK)!=0;
}
const char *lsc_ptz_profile_xml(void){
    return lsc_ptz_enabled()?"<tt:PTZConfiguration token=\"ptzcfg0\">" CFG "</tt:PTZConfiguration>":"";
}
static size_t done(int n,size_t cap){return n>0&&(size_t)n<cap?(size_t)n:0;}
static size_t fault(char *o,size_t c,const char *why){
    return done(snprintf(o,c,ENV "<s:Fault><s:Code><s:Value>s:Sender</s:Value></s:Code><s:Reason><s:Text xml:lang=\"en\">%s</s:Text></s:Reason></s:Fault>" END,why),c);
}
static size_t response(char *o,size_t c,const char *op){
    return done(snprintf(o,c,ENV "<tptz:%sResponse/>" END,op),c);
}
/* Match a local name, not a substring; callers accept only validated tokens. */
static const char *tag(const char *s,const char *name,const char **end){
    size_t n=strlen(name);
    while((s=strchr(s,'<'))){
        ++s;if(*s=='/'||*s=='?'||*s=='!')continue;
        const char *a=s,*b=s;
        while(*b&&*b!='>'&&*b!='/'&&*b!=' '&&*b!='\t'&&*b!='\r'&&*b!='\n'){if(*b==':')a=b+1;++b;}
        if((size_t)(b-a)==n&&!memcmp(a,name,n)){*end=strchr(b,'>');return *end?b:NULL;}
        s=b;
    }
    return NULL;
}
static int value(const char *s,const char *name,char *b,size_t cap){
    const char *e,*p=tag(s,name,&e);if(!p||e[-1]=='/')return -1;
    p=e+1;e=strchr(p,'<');if(!e||e[1]!='/'||e==p||(size_t)(e-p)>=cap)return -1;
    memcpy(b,p,e-p);b[e-p]=0;return 0;
}
static int coord(const char *p,const char *e,char axis,double *v){
    while(p<e){
        while(p<e&&strchr(" \t\r\n",*p))p++;
        const char *key=p;while(p<e&&!strchr("= \t\r\n/>",*p))p++;
        size_t k=p-key;
        while(p<e&&strchr(" \t\r\n",*p))p++;
        if(p>=e||*p++!='=')return -1;
        while(p<e&&strchr(" \t\r\n",*p))p++;
        if(p>=e||(*p!='"'&&*p!='\''))return -1;
        char q=*p++;const char *a=p;while(p<e&&*p!=q)p++;
        if(p>=e)return -1;
        if(k==1&&*key==axis){
            char b[40],*tail;if(p==a||(size_t)(p-a)>=sizeof(b))return -1;
            memcpy(b,a,p-a);b[p-a]=0;errno=0;double x=strtod(b,&tail);
            if(errno||tail==b||*tail||!isfinite(x)||x< -1.0||x>1.0)return -1;
            *v=x;return 0;
        }
        p++;
    }
    return -1;
}
static int xy(const char *s,double *x,double *y){
    const char *end,*p=tag(s,"PanTilt",&end);return !p||coord(p,end,'x',x)||coord(p,end,'y',y)?-1:0;
}
static int pos(int axis){
    const char *p=axis?"/sys/devices/platform/motor1/motor/current_pos":"/sys/devices/platform/motor0/motor/current_pos";
    FILE *f=fopen(p,"r");int v=-1;
    if(f){if(fscanf(f,"current-pos:%d",&v)!=1)v=-1;fclose(f);}
    return v>=100&&v<=(axis?1037:3768)?v:-1;
}
static double norm(int axis,int v){double x=2.0*(v-100)/(axis?937:3668)-1.0;return axis?x:-x;}
static int raw(int axis,double x){if(!axis)x=-x;return 100+(int)((x+1.0)*(axis?937:3668)/2.0+0.5);}
static int preset(int slot,int *p,int *t){
    char path[80],extra;snprintf(path,sizeof(path),S "ptz-preset-%d",slot);
    if(!flag(path))return -1;FILE *f=fopen(path,"r");if(!f)return -1;
    int n=fscanf(f,"%d %d %c",p,t,&extra);fclose(f);
    return n==2&&*p>=100&&*p<=3768&&*t>=100&&*t<=1037?0:-1;
}
static int execute(const char *cmd,const char *a,const char *b,int async){
    if(!lsc_ptz_enabled())return -1;
    if(strcmp(cmd,"stop")&&flag(S "ptz-moving"))return -1;
    pid_t pid=fork();if(pid<0)return -1;
    if(!pid){
        if(async){if(setsid()<0)_exit(1);pid_t ch=fork();if(ch<0)_exit(1);if(ch>0)_exit(0);}
        int null=open("/dev/null",O_RDWR);
        if(null<0)_exit(1);for(int i=0;i<3;i++)if(dup2(null,i)<0)_exit(1);
        for(int i=3;i<256;i++)close(i);
        execl(TOOL,TOOL,cmd,a,b,(char *)0);_exit(127);
    }
    int st;pid_t w;do{w=waitpid(pid,&st,0);}while(w<0&&errno==EINTR);
    return w==pid&&WIFEXITED(st)&&WEXITSTATUS(st)==0?0:-1;
}
/* UsernameToken digest is already verified. Reject duplicate writes during
 * the complete accepted timestamp window. Never log the digest. */
static int unique_write(const char *body){
    static struct {char digest[40];time_t until;} used[128];
    const char *sec=strstr(body,"Security");if(!sec)return -1;
    while(sec>body&&*sec!='<')sec--;
    char d[40];if(value(sec,"Password",d,sizeof(d))||strlen(d)!=28)return -1;
    struct timespec ts;if(clock_gettime(CLOCK_MONOTONIC,&ts))return -1;
    int free_slot=-1;
    for(int i=0;i<128;i++){if(used[i].until<=ts.tv_sec){if(free_slot<0)free_slot=i;}else if(!strcmp(used[i].digest,d))return -1;}
    if(free_slot<0)return -1;
    strcpy(used[free_slot].digest,d);used[free_slot].until=ts.tv_sec+601;return 0;
}
size_t onvif_ptz_dispatch(const char *op,const char *body,char *o,size_t c){
    if(!lsc_ptz_enabled())return fault(o,c,"PTZ calibration and authorization required");
    if(!strcmp(op,"GetNodes")||!strcmp(op,"GetNode")){
        const char *tagname=!strcmp(op,"GetNodes")?"PTZNode":"PTZNode";
        return done(snprintf(o,c,ENV "<tptz:%sResponse><tptz:%s token=\"ptznode0\">" NODE "</tptz:%s></tptz:%sResponse>" END,op,tagname,tagname,op),c);
    }
    if(!strcmp(op,"GetConfigurations")||!strcmp(op,"GetConfiguration")){
        const char *t=!strcmp(op,"GetConfigurations")?"PTZConfiguration":"PTZConfiguration";
        return done(snprintf(o,c,ENV "<tptz:%sResponse><tptz:%s token=\"ptzcfg0\">" CFG "</tptz:%s></tptz:%sResponse>" END,op,t,t,op),c);
    }
    if(!strcmp(op,"GetConfigurationOptions"))
        return done(snprintf(o,c,ENV "<tptz:GetConfigurationOptionsResponse><tptz:PTZConfigurationOptions><tt:Spaces>" SPACES "</tt:Spaces></tptz:PTZConfigurationOptions></tptz:GetConfigurationOptionsResponse>" END),c);
    if(!strcmp(op,"GetServiceCapabilities"))
        return done(snprintf(o,c,ENV "<tptz:GetServiceCapabilitiesResponse><tptz:Capabilities MoveStatus=\"true\" StatusPosition=\"true\" EFlip=\"false\" Reverse=\"false\"/></tptz:GetServiceCapabilitiesResponse>" END),c);
    char profile[24];
    if(value(body,"ProfileToken",profile,sizeof(profile))||(strcmp(profile,"main")&&strcmp(profile,"sub")))return fault(o,c,"Invalid profile token");
    if(!strcmp(op,"GetStatus")){
        int p=pos(0),t=pos(1);if(p<0||t<0)return fault(o,c,"Position unavailable");
        time_t now=time(NULL);struct tm tm;char utc[32];if(!gmtime_r(&now,&tm)||!strftime(utc,sizeof(utc),"%Y-%m-%dT%H:%M:%SZ",&tm))return 0;
        return done(snprintf(o,c,ENV "<tptz:GetStatusResponse><tptz:PTZStatus><tt:Position><tt:PanTilt x=\"%.5f\" y=\"%.5f\" space=\"" ABS "\"/></tt:Position><tt:MoveStatus><tt:PanTilt>%s</tt:PanTilt></tt:MoveStatus><tt:UtcTime>%s</tt:UtcTime></tptz:PTZStatus></tptz:GetStatusResponse>" END,norm(0,p),norm(1,t),flag(S "ptz-moving")?"MOVING":"IDLE",utc),c);
    }
    if(!strcmp(op,"GetPresets")){
        int n=snprintf(o,c,ENV "<tptz:GetPresetsResponse>");if(!done(n,c))return 0;size_t used=n;
        for(int i=1;i<=4;i++){int p,t;if(preset(i,&p,&t))continue;
            n=snprintf(o+used,c-used,"<tptz:Preset token=\"%d\"><tt:Name>Preset %d</tt:Name><tt:PTZPosition><tt:PanTilt x=\"%.5f\" y=\"%.5f\" space=\"" ABS "\"/></tt:PTZPosition></tptz:Preset>",i,i,norm(0,p),norm(1,t));
            if(!done(n,c-used))return 0;used+=n;}
        n=snprintf(o+used,c-used,"</tptz:GetPresetsResponse>" END);return done(n,c-used)?used+n:0;
    }
    if(!strcmp(op,"ContinuousMove"))return fault(o,c,"ContinuousMove not enabled; use RelativeMove");
    if(unique_write(body))return fault(o,c,"Repeated or exhausted authorization");
    if(!strcmp(op,"Stop"))return execute("stop",NULL,NULL,1)?fault(o,c,"Stop rejected"):response(o,c,op);
    if(!strcmp(op,"GotoHomePosition"))return execute("home",NULL,NULL,1)?fault(o,c,"Home rejected"):response(o,c,op);
    if(!strcmp(op,"AbsoluteMove")||!strcmp(op,"RelativeMove")){
        double x,y;int p,t;if(xy(body,&x,&y))return fault(o,c,"Invalid PanTilt");
        if(!strcmp(op,"AbsoluteMove")){p=raw(0,x);t=raw(1,y);}
        else{p=pos(0);t=pos(1);if(p<0||t<0)return fault(o,c,"Position unavailable");p-=(int)(x*1834.0);t+=(int)(y*468.5);}
        if(p<100||p>3768||t<100||t>1037)return fault(o,c,"Target outside calibrated limits");
        char a[16],b[16];snprintf(a,sizeof(a),"%d",p);snprintf(b,sizeof(b),"%d",t);
        return execute("goto",a,b,1)?fault(o,c,"Motion rejected"):response(o,c,op);
    }
    if(!strcmp(op,"SetPreset")||!strcmp(op,"GotoPreset")||!strcmp(op,"RemovePreset")){
        char token[8];int slot=0;
        if(!value(body,"PresetToken",token,sizeof(token))){if(strlen(token)!=1||token[0]<'1'||token[0]>'4')return fault(o,c,"Invalid preset");slot=token[0]-'0';}
        else if(!strcmp(op,"SetPreset")){for(int i=1;i<=4;i++){int p,t;if(preset(i,&p,&t)){slot=i;break;}}}
        if(!slot)return fault(o,c,"No preset slot");
        token[0]='0'+slot;token[1]=0;
        if(!strcmp(op,"SetPreset")){
            if(execute("preset-save",token,NULL,0))return fault(o,c,"Save rejected");
            return done(snprintf(o,c,ENV "<tptz:SetPresetResponse><tptz:PresetToken>%s</tptz:PresetToken></tptz:SetPresetResponse>" END,token),c);
        }
        if(!strcmp(op,"GotoPreset")){int p,t;if(preset(slot,&p,&t))return fault(o,c,"Preset missing");}
        return execute(!strcmp(op,"GotoPreset")?"preset-goto":"preset-delete",token,NULL,!strcmp(op,"GotoPreset"))?fault(o,c,"Preset action rejected"):response(o,c,op);
    }
    return fault(o,c,"Operation not supported");
}

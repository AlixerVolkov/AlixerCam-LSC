#!/usr/bin/env python3
"""Independent illumination, supervised PTZ reference, persistent local authorization.
Never restore a position or move motors automatically on boot."""
from pathlib import Path
import sys
a=Path(sys.argv[1])
def rep(p,old,new):
    p=Path(p);s=p.read_text();assert s.count(old)==1,(str(p),old,s.count(old));p.write_text(s.replace(old,new))
p=Path("src/main.c")
rep(p,"static time_t hw_transition=0;","static time_t hw_transition=0;\nstatic int hw_white_manual=0;\nstatic time_t hw_white_off_since=0;")
# Explicit vision mode commands reset the manual override; automatic transitions never
# unexpectedly override a manually lit scene. Self-light invalidates the ADC measurement.
rep(p,'    if(hw_white(0)) goto fail;\n    hw_white_owned=1;', '    if(!hw_white_manual){if(hw_white(0))goto fail;hw_white_owned=1;}')
rep(p,'    if(rc>0) {\n        hw_auto=0; hw_hits=0;', '    if(rc>0) {\n        hw_auto=0; hw_hits=0;\n        if(!strcmp(b,"day")||!strcmp(b,"ir")||!strcmp(b,"color")){hw_white_manual=0;hw_white_off_since=0;}')
rep(p,'    if(!hw_auto) return;\n    int v, wanted=-1;',r'''    if(!hw_auto) return;
    /* A lamp shining onto the scene biases the photocell. Preserve AUTO,
     * hold current day/night while manually lit, then resume after settling. */
    if(hw_white_manual&&hw_white_off_since==0){hw_hits=0;return;}
    if(hw_white_off_since&&time(NULL)-hw_white_off_since<10){hw_hits=0;return;}
    int v, wanted=-1;''')
rep(p,'    hw_auto=0;hw_hits=0;hw_active=-1;\n    if(!en)rc=hw_white(0);','    if(!en)rc=hw_white(0);')
rep(p,'    if(!rc)hw_white_owned=1;\n    hw_status(rc?"error\\n":"manual\\n");',r'''    if(!rc){
        hw_white_owned=1;hw_white_manual=1;hw_hits=0;
        hw_white_off_since=en?0:time(NULL);
    }
    hw_state("/tmp/lsc/state/white-control-result",rc?"error\n":"ok\n");
    /* Leave the selected vision policy and the actual ISP mode untouched. */''')
p=a/"hardware.html"
rep(p,"OTA14 · Control local autenticado","OTA15 · Control local autenticado")
rep(p,"La regulación manual de luz blanca desactiva el automático.","La luz blanca no desactiva el modo automático. Con luz blanca manual encendida se conserva el modo de visión; al apagarla, el sensor vuelve a evaluarse.")
# Persistent network permission is explicit, local and independent of reference.
p=Path("lsc-ptz.c")
rep(p,'#define LOCK "/tmp/lsc-ptz.lock"','#define LOCK "/tmp/lsc-ptz.lock"\n#define NET_CONFIG "/etc/config/alixer-ptz-network-enable"\n#define NET_RUNTIME STATE "ptz-network-enable"')
rep(p,'static int number(const char *s,int min,int max,int *n){',r'''static int permit_read(void){
    struct stat s;
    return lstat(NET_CONFIG,&s)==0&&S_ISREG(s.st_mode)&&s.st_uid==0&&
        !(s.st_mode&077)&&s.st_nlink==1&&s.st_size==0;
}
static int permit_restore(void){
    if(permit_read()&&flag(MARK))return mark(NET_RUNTIME);
    return 0;
}
static int number(const char *s,int min,int max,int *n){''')
rep(p,'puts("lsc-ptz 1.2")','puts("lsc-ptz 1.3")')
rep(p,'    if(stopping){rc=stop_all(fd);unlink(STOP_MARK);goto done;}',r'''    if(stopping){rc=stop_all(fd);unlink(STOP_MARK);goto done;}
    /* Local console only. This permission never establishes a reference. */
    if(argc==2&&!strcmp(argv[1],"network-disable")){
        int a=unlink(NET_CONFIG),ae=errno;
        int b=unlink(NET_RUNTIME),be=errno;
        sync();rc=(a&&ae!=ENOENT)||(b&&be!=ENOENT)?1:0;goto done;
    }
    if(argc==3&&!strcmp(argv[1],"network-enable")&&!strcmp(argv[2],"persistent")){
        if(!flag(MARK)||!good(0,s[0])||!good(1,s[1]))goto done;
        if(!permit_read()){
            int f=open(NET_CONFIG,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,0600);
            if(f<0)goto done;
            int err=fsync(f);if(close(f))err=1;
            if(err){unlink(NET_CONFIG);goto done;}sync();
        }
        if(!permit_restore()){puts("Persistent network permission saved; valid reference still required");rc=0;}
        goto done;
    }''')
rep(p,'        if(!mark(MARK)){puts("Coordinates initialized; no motion performed");rc=0;}',r'''        if(!mark(MARK)){
            if(permit_restore()){unlink(MARK);unlink(NET_RUNTIME);goto done;}
            puts("Coordinates initialized; no motion performed");rc=0;
        }''')
# Existing manual reference command remains the supervised reference procedure.
# Test production permission logic with isolated temporary paths and no motor calls.
s=p.read_text()
prefix=s[s.index("static int flag("):s.index("static int number(")]
Path("test-ota15-ptz-permission.c").write_text(r'''
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <string.h>
#define MARK "calibrated"
#define NET_CONFIG "permission"
#define NET_RUNTIME "network"
'''+prefix.replace("s.st_uid==0","s.st_uid==geteuid()").replace("s.st_uid!=0","s.st_uid!=geteuid()")+r'''
int main(void){
    char d[]="/tmp/lsc-ptz-permission.XXXXXX";assert(mkdtemp(d));assert(!chdir(d));umask(077);
    assert(!permit_read());assert(!permit_restore());assert(!flag(NET_RUNTIME));
    assert(!mark(NET_CONFIG));assert(permit_read());
    assert(!permit_restore());assert(!flag(NET_RUNTIME));
    assert(!mark(MARK));assert(!permit_restore());assert(flag(NET_RUNTIME));
    assert(!unlink(NET_RUNTIME));assert(!unlink(MARK));assert(!permit_restore());assert(!flag(NET_RUNTIME));
    assert(!chmod(NET_CONFIG,0644));assert(!permit_read());assert(!mark(MARK));assert(!permit_restore());assert(!flag(NET_RUNTIME));
    assert(!unlink(NET_CONFIG));assert(!unlink(MARK));assert(!chdir("/"));assert(!rmdir(d));
    puts("PASS persistent PTZ permission requires a valid fresh calibration and private file");
}
''')
# Compile actual illumination handler with mocked hardware: assert policy survives
# successful on/off and failed hardware calls; no actual PWM or IR access.
s=Path("src/main.c").read_text()
fn=s[s.index("static void hw_white_poll(void)"):s.index("static int hw_local_flag(")]
Path("test-ota15-white.c").write_text(r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#define HW_PWM "/mock/"
static int hw_auto=1,hw_hits=3,hw_active=1,hw_white_owned,hw_white_manual;
static time_t hw_white_off_since;
static int fail;static char input[16],result[16];
static int hw_read_request(const char *p,char *b,size_t n){(void)p;snprintf(b,n,"%s",input);return 1;}
static int hw_white(int n){(void)n;return fail?-1:0;}
static int hw_number(const char *p,int *n){*n=strstr(p,"period")?1000000:500000;return fail?-1:0;}
static int hw_write(const char *p,const char *s){(void)p;(void)s;return fail?-1:0;}
static void hw_state(const char *p,const char *s){assert(strstr(p,"white-control-result"));snprintf(result,sizeof(result),"%s",s);}
'''+fn+r'''
int main(void){
    strcpy(input,"ON");hw_white_poll();assert(hw_auto==1&&hw_active==1&&hw_white_manual==1&&!hw_white_off_since&&!strcmp(result,"ok\n"));
    strcpy(input,"OFF");hw_white_poll();assert(hw_auto==1&&hw_active==1&&hw_white_off_since>0);
    fail=1;strcpy(input,"ON");hw_white_poll();assert(hw_auto==1&&hw_active==1&&!strcmp(result,"error\n"));
    puts("PASS white light on/off/error preserves automatic vision policy and actual mode");
}
''')
print("PASS OTA15 independent light and local PTZ authorization source anchors")

#!/usr/bin/env python3
"""OTA16 supervised OEM homing with explicit boot opt-in and fail latch.
The OEM motor driver is open loop. Driver completion is not physical feedback.
No motion occurs during installation, build, or unless the operator authorizes it."""
from pathlib import Path
import sys
a=Path(sys.argv[1])
def rep(p,old,new):
    p=Path(p);s=p.read_text();assert s.count(old)==1,(str(p),old,s.count(old));p.write_text(s.replace(old,new))
p=Path("lsc-ptz.c")
rep(p,"#define STOP 0x40046d42","#define STOP 0x40046d42\n#define OEM_HOME 0x40046d60") if False else None
rep(p,"#define STOP 0x40046d42".replace("STOP ","STOP "),"#define STOP 0x40046d42\n#define OEM_HOME 0x40046d60") if "#define STOP 0x40046d42" in p.read_text() else rep(p,"#define STOP 0x40046d42".replace("STOP ","STOP  "),"#define STOP  0x40046d42\n#define OEM_HOME 0x40046d60")
rep(p,'#define NET_RUNTIME STATE "ptz-network-enable"',r'''#define NET_RUNTIME STATE "ptz-network-enable"
#define BOOT_HOME "/etc/config/alixer-ptz-boot-home"
#define HOME_PENDING "/etc/config/alixer-ptz-home-pending"
#define HOME_OBSERVED STATE "ptz-homing-observed"
#define HOME_DONE STATE "ptz-homing-done"
#define HOME_SAVED STATE "ptz-homing-home-saved"''')
rep(p,'static int permit_read(void){',r'''
static int private_empty(const char *p){
    struct stat s;
    return lstat(p,&s)==0&&S_ISREG(s.st_mode)&&s.st_uid==0&&
        !(s.st_mode&077)&&s.st_nlink==1&&s.st_size==0;
}
static int persistent_mark(const char *path){
    if(private_empty(path))return 0;
    int f=open(path,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,0600);
    if(f<0)return -1;
    int err=fsync(f);if(close(f))err=1;
    if(err){unlink(path);return -1;}sync();return 0;
}
static int boot_requested(void){
    struct stat st;
    return private_empty(BOOT_HOME)&&lstat(HOME_PENDING,&st)!=0&&errno==ENOENT;
}
static int permit_read(void){''')
# OEM kernel command returns [travel, position] and sets position at total - boundary.
# This is a timed mechanical sweep, NOT sensed position. Do not retry on failure.
rep(p,'static int save_preset(int slot,int p,int t){',r'''
static int homing_abort(void){
    return cancelled||flag(STOP_MARK)||access("/tmp/alixer-ota-stage",F_OK)==0||
        access("/tmp/alixer-media-stop",F_OK)==0;
}
static int reference_axis(int fd,int axis,int32_t s[8]){
    if(s[0]!=0||s[4]!=4096||homing_abort())return -1;
    int32_t cfg[5]={totals[axis]/2,200,4096,totals[axis],50};
    if(ioctl(fd,INIT,cfg)||get(fd,s)||!good(axis,s)||s[1]!=cfg[0])return -1;
    int32_t ref[2]={-1,-1};
    struct timespec begin,end;
    if(clock_gettime(CLOCK_MONOTONIC,&begin))return -1;
    if(ioctl(fd,OEM_HOME,ref)||clock_gettime(CLOCK_MONOTONIC,&end)||
       end.tv_sec-begin.tv_sec>90||homing_abort())return -1;
    if(ref[0]!=totals[axis]||ref[1]!=totals[axis]-50||get(fd,s)||
       s[0]!=0||s[1]!=ref[1]||s[2]!=200||s[4]!=4096||s[5]!=totals[axis]||s[6]!=50)return -1;
    /* Retreat from the OEM 50-step boundary into the 100-step guarded
     * operating range, using the normal move ioctl (never bypass bounds). */
    for(int k=0;k<2;k++){
        if(homing_abort())return -1;
        int32_t delta=-32;int expected=s[1]+delta;
        if(ioctl(fd,MOVE,&delta))return -1;
        int idle=0;
        for(int n=0;n<100;n++){
            if(homing_abort())return -1;
            usleep(20000);
            if(get(fd,s))return -1;
            if(!s[0]){idle=1;break;}
        }
        if(!idle||s[1]!=expected||s[2]!=200||s[4]!=4096||
           s[5]!=totals[axis]||s[6]!=50)return -1;
    }
    return good(axis,s)?0:-1;
}
static int save_preset(int slot,int p,int t){''')
rep(p,'puts("lsc-ptz 1.3")','puts("lsc-ptz 1.4")')
rep(p,'    int stopping=argc==2&&!strcmp(argv[1],"stop");',r'''
    int boot=argc==2&&!strcmp(argv[1],"boot-home");
    int supervised=argc==3&&!strcmp(argv[1],"supervised-home")&&!strcmp(argv[2],"I_AM_PRESENT_AND_TRAVEL_IS_CLEAR");
    if(boot&&!boot_requested())return 0;
    int stopping=argc==2&&!strcmp(argv[1],"stop");''')
rep(p,'    int fd[2]={-1,-1},rc=1,moving=0;int32_t s[2][8];',r'''
    int fd[2]={-1,-1},rc=1,moving=0;int32_t s[2][8];
    int homing=0;''')
rep(p,'    /* Local console only. This permission never establishes a reference. */',r'''
    /* First supervised run: no network commands, no old Home coordinates.
     * Confirm the resulting physical center locally before enabling boot. */
    if(argc==2&&!strcmp(argv[1],"boot-home-disable")){
        int n=unlink(BOOT_HOME),e=errno;sync();rc=n&&e!=ENOENT?1:0;goto done;
    }
    if(argc==3&&!strcmp(argv[1],"homing-confirm")&&!strcmp(argv[2],"I_VERIFIED_PHYSICAL_CENTER")){
        if(!flag(HOME_DONE)||!good(0,s[0])||!good(1,s[1])||
            s[0][1]!=totals[0]/2||s[1][1]!=totals[1]/2)goto done;
        if(mark(MARK)||mark(HOME_OBSERVED)||permit_restore()){unlink(MARK);unlink(NET_RUNTIME);unlink(HOME_OBSERVED);goto done;}
        if(unlink(HOME_PENDING)&&errno!=ENOENT){unlink(MARK);unlink(NET_RUNTIME);unlink(HOME_OBSERVED);goto done;}
        sync();unlink(HOME_DONE);puts("Physical reference confirmed; save your preferred Home after moving");rc=0;goto done;
    }
    if(argc==3&&!strcmp(argv[1],"boot-home-enable")&&!strcmp(argv[2],"I_VERIFIED_SUPERVISED_HOMING")){
        if(!flag(HOME_OBSERVED)||!flag(HOME_SAVED)||!flag(MARK)||!good(0,s[0])||!good(1,s[1]))goto done;
        int h[2];if(load_preset(0,&h[0],&h[1])){fputs("Save a verified Home before enabling boot homing\n",stderr);goto done;}
        if(persistent_mark(BOOT_HOME))goto done;
        puts("Boot homing enabled: OEM mechanical sweep then saved Home; no retry on failed attempt");rc=0;goto done;
    }
    if(boot||supervised){
        if(boot&&(!boot_requested()||flag(MARK))){rc=0;goto done;}
        if(homing_abort()||flag(MOVING))goto done;
        /* Failure or interrupted power leaves the persistent latch present.
         * Never automatically retry a potentially jammed mechanism. */
        if(persistent_mark(HOME_PENDING))goto done;
        homing=1;unlink(MARK);unlink(NET_RUNTIME);unlink(HOME_OBSERVED);unlink(HOME_DONE);unlink(HOME_SAVED);
        if(mark(MOVING))goto done;moving=1;
        int target[2]={totals[0]/2,totals[1]/2};
        if(boot&&load_preset(0,&target[0],&target[1]))goto done;
        for(int i=0;i<2;i++){
            fprintf(stderr,"OEM reference axis %d (open loop; no position sensor)\n",i);
            if(reference_axis(fd[i],i,s[i]))goto done;
        }
        if(homing_abort()||mark(MARK))goto done;
        for(int i=0;i<2;i++){
            if(homing_abort()||move_to(fd[i],i,target[i],s[i]))goto done;
        }
        if(homing_abort())goto done;
        if(supervised){
            unlink(MARK);unlink(NET_RUNTIME);
            if(mark(HOME_DONE))goto done;
            puts("Sweep complete. Inspect physical center before homing-confirm. Network motion remains blocked.");
            /* Keep pending latch until the operator explicitly confirms. */
        }else{
            if(permit_restore()||unlink(HOME_PENDING))goto done;
            sync();puts("OEM boot homing completed and saved Home restored (open-loop)");
        }
        rc=0;show(0,s[0]);show(1,s[1]);goto done;
    }
    /* Local console only. This permission never establishes a reference. */''')
rep(p,'        unlink(MARK);unlink(STATE "ptz-network-enable");', '        unlink(MARK);unlink(STATE "ptz-network-enable");unlink(HOME_DONE);unlink(HOME_OBSERVED);unlink(HOME_SAVED);')
rep(p,'done:\n    if(moving){',r'''done:
    if(homing&&rc){
        stop_all(fd);unlink(MARK);unlink(NET_RUNTIME);unlink(HOME_DONE);unlink(HOME_OBSERVED);
        fputs("Homing failed or interrupted; automatic retry inhibited. Inspect locally.\n",stderr);
    }
    if(moving){''')
rep(p,'    if(argc==2&&!strcmp(argv[1],"home-save")){rc=save_preset(0,target[0],target[1])?1:0;goto done;}',r'''    if(argc==2&&!strcmp(argv[1],"home-save")){
        rc=save_preset(0,target[0],target[1])?1:0;
        if(!rc&&flag(HOME_OBSERVED)&&mark(HOME_SAVED))rc=1;
        goto done;
    }''')
# No automatic permission to home from HTTP, ONVIF or MQTT. Existing local
# network-enable command is distinct from boot-home-enable.
p=a/"hardware.html"
rep(p,"OTA15 · Control local autenticado","OTA16 · Control local autenticado")
# Regression of boot eligibility and failure latch without touching real devices.
s=Path("lsc-ptz.c").read_text()
fn=s[s.index("static int private_empty("):s.index("static int permit_read(")]
Path("test-ota16-home-policy.c").write_text(r'''
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <errno.h>
#define BOOT_HOME "boot"
#define HOME_PENDING "pending"
'''+fn.replace("s.st_uid==0","s.st_uid==geteuid()")+r'''
int main(void){
    char d[]="/tmp/lsc-home-policy.XXXXXX";assert(mkdtemp(d));assert(!chdir(d));umask(077);
    assert(!boot_requested());assert(!persistent_mark(BOOT_HOME));assert(boot_requested());
    assert(!persistent_mark(HOME_PENDING));assert(!boot_requested());
    assert(!unlink(HOME_PENDING));assert(boot_requested());
    assert(!symlink("missing",HOME_PENDING));assert(!boot_requested());assert(!unlink(HOME_PENDING));
    assert(!chmod(BOOT_HOME,0644));assert(!boot_requested());
    assert(!unlink(BOOT_HOME));assert(!chdir("/"));assert(!rmdir(d));
    puts("PASS explicit boot homing opt-in and persistent interrupted-attempt latch");
}
''')
# Verify exact production reference_axis against simulated driver state.
s=Path("lsc-ptz.c").read_text()
fn=s[s.index("static int reference_axis("):s.index("static int save_preset(")]
Path("test-ota16-homing.c").write_text(r'''
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#define GET 0x40046d43
#define INIT 0x40046d00
#define MOVE 0x40046d40
#define OEM_HOME 0x40046d60
static const int totals[]={3868,1137};
static int32_t state[8];static int axis,steps,calls,fail,abort_now;
static int homing_abort(void){return abort_now;}
static int get(int fd,int32_t s[8]){(void)fd;memcpy(s,state,32);return 0;}
static int good(int i,const int32_t s[8]){
    return !s[0]&&s[2]==200&&s[4]==4096&&s[5]==totals[i]&&s[6]==50&&s[1]>=100&&s[1]<=totals[i]-100;
}
static void usleep(unsigned n){(void)n;}
static int ioctl(int fd,unsigned long cmd,int32_t *p){
    (void)fd;calls++;
    if(cmd==INIT){assert(p[0]==totals[axis]/2&&p[1]==200&&p[2]==4096&&p[3]==totals[axis]&&p[4]==50);
        state[1]=p[0];state[2]=p[1];state[4]=p[2];state[5]=p[3];state[6]=p[4];return 0;}
    if(cmd==OEM_HOME){assert(p[0]==-1&&p[1]==-1);p[0]=totals[axis];p[1]=totals[axis]-50;state[1]=p[1];if(fail)p[0]--;return 0;}
    if(cmd==MOVE){assert(*p==-32);steps+=32;state[1]+=*p;return 0;}
    assert(0);return -1;
}
'''+fn+r'''
int main(void){
    int32_t s[8];
    for(axis=0;axis<2;axis++){
        memset(state,0,sizeof(state));state[4]=4096;get(0,s);calls=steps=0;
        assert(!reference_axis(0,axis,s));assert(calls==4&&steps==64&&s[1]==totals[axis]-114&&good(axis,s));
    }
    axis=0;get(0,s);calls=steps=0;fail=1;assert(reference_axis(0,axis,s));assert(calls==2&&!steps);
    fail=0;abort_now=1;calls=0;assert(reference_axis(0,axis,s));assert(!calls);
    puts("PASS OEM homing ABI, guarded retreat, invalid result and abort handling (mock driver)");
}
''')
print("PASS OTA16 supervised OEM homing and boot authorization anchors")

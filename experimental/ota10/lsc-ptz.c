/* LSC3206233 motor driver: exact 20/32-byte INIT/GET ABI. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <stdint.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#define GET  0x40046d43
#define INIT 0x40046d00
#define MOVE 0x40046d40
#define STOP 0x40046d42
#define STATE "/tmp/lsc/state/"
#define MARK STATE "ptz-calibrated"
#define STOP_MARK STATE "ptz-stop"
#define MOVING STATE "ptz-moving"
#define LOCK "/tmp/lsc-ptz.lock"
static const char *devs[]={"/dev/motor0","/dev/motor1"};
static const int totals[]={3868,1137};
static volatile sig_atomic_t cancelled;
static void term(int s){(void)s;cancelled=1;}
static int flag(const char *p){
    struct stat s;
    return lstat(p,&s)==0 && S_ISREG(s.st_mode) && s.st_uid==0 && !(s.st_mode&077);
}
static int mark(const char *p){
    int f=open(p,O_WRONLY|O_CREAT|O_NOFOLLOW,0600);
    if(f<0)return -1;
    struct stat s;int rc=fstat(f,&s)||!S_ISREG(s.st_mode)||s.st_uid!=0||(s.st_mode&077);
    if(close(f))rc=1;
    return rc?-1:0;
}
static int number(const char *s,int min,int max,int *n){
    char *end;errno=0;long d=strtol(s,&end,10);
    if(errno||end==s||*end||d<min||d>max)return -1;
    *n=(int)d;return 0;
}
static int get(int fd,int32_t st[8]){memset(st,0,32);return ioctl(fd,GET,st);}
static int good(int axis,const int32_t s[8]){
    return s[0]==0&&s[2]==200&&s[4]==4096&&s[5]==totals[axis]&&s[6]==50&&
           s[1]>=100&&s[1]<=totals[axis]-100;
}
static int target_ok(int i,int p){return p>=100&&p<=totals[i]-100;}
static void show(int i,const int32_t s[8]){
    printf("axis=%d state=%d pos=%d speed_steps=%d circle=%d total=%d boundary=%d driver_field=%d\n",
      i,s[0],s[1],s[2],s[4],s[5],s[6],s[7]);
}
static int stop_all(int fd[2]){
    int rc=0;for(int i=0;i<2;i++)if(fd[i]>=0&&ioctl(fd[i],STOP,0))rc=1;return rc;
}
static int move_to(int fd,int axis,int target,int32_t s[8]){
    if(!target_ok(axis,target)||!good(axis,s))return -1;
    struct timespec start,now;
    if(clock_gettime(CLOCK_MONOTONIC,&start))return -1;
    while(s[1]!=target){
        if(cancelled||flag(STOP_MARK)||!flag(MARK))return -1;
        if(clock_gettime(CLOCK_MONOTONIC,&now)||now.tv_sec-start.tv_sec>=60)return -1;
        int goal=target-s[1];if(goal>32)goal=32;if(goal< -32)goal=-32;
        int expected=s[1]+goal;int32_t steps=goal;
        if(ioctl(fd,MOVE,&steps))return -1;
        int idle=0;
        for(int n=0;n<100;n++){
            if(cancelled||flag(STOP_MARK)||!flag(MARK))return -1;
            usleep(20000);
            if(get(fd,s))return -1;
            if(s[0]==0){idle=1;break;}
        }
        if(!idle||!good(axis,s)||s[1]!=expected)return -1;
    }
    return 0;
}
static int save_preset(int slot,int p,int t){
    char dst[100],tmp[120],b[64];
    snprintf(dst,sizeof(dst),STATE "ptz-preset-%d",slot);
    snprintf(tmp,sizeof(tmp),STATE ".ptz-preset-%d.XXXXXX",slot);
    int f=mkstemp(tmp);if(f<0)return -1;
    int n=snprintf(b,sizeof(b),"%d %d\n",p,t);
    int ok=write(f,b,n)==n;if(close(f))ok=0;
    if(ok&&rename(tmp,dst)==0)return 0;
    unlink(tmp);return -1;
}
static int load_preset(int slot,int *p,int *t){
    char path[100],buf[64],tail;struct stat st;
    snprintf(path,sizeof(path),STATE "ptz-preset-%d",slot);
    int fd=open(path,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
    if(fd<0)return -1;
    if(fstat(fd,&st)||!S_ISREG(st.st_mode)||st.st_uid!=0||(st.st_mode&077)||
       st.st_nlink!=1||st.st_size<4||st.st_size>=(off_t)sizeof(buf)){close(fd);return -1;}
    ssize_t n=read(fd,buf,sizeof(buf)-1);close(fd);
    if(n<=0)return -1;buf[n]=0;
    return sscanf(buf,"%d %d %c",p,t,&tail)==2&&target_ok(0,*p)&&target_ok(1,*t)?0:-1;
}
int main(int argc,char **argv){
    if(argc==2&&!strcmp(argv[1],"--version")){puts("lsc-ptz 1.1");return 0;}
    if(argc==2&&!strcmp(argv[1],"--selftest")){
        int n;int32_t s[8]={0,1934,200,0,4096,3868,50,0};
        if(!good(0,s)||good(1,s)||!target_ok(1,568)||target_ok(1,1137)||number("32",1,32,&n)||n!=32||!number("33",1,32,&n))return 1;
        s[0]=1;if(good(0,s))return 1;puts("PTZ bounds and idle ABI PASS");return 0;
    }
    if(geteuid()!=0||argc<2)return 2;
    umask(077);signal(SIGTERM,term);signal(SIGINT,term);signal(SIGHUP,term);
    int stopping=argc==2&&!strcmp(argv[1],"stop");
    if(stopping&&mark(STOP_MARK))return 1;
    int lock=open(LOCK,O_CREAT|O_RDWR|O_NOFOLLOW,0600);
    if(lock<0)return 3;
    if(flock(lock,LOCK_EX|LOCK_NB)){close(lock);return stopping?0:3;}
    int fd[2]={-1,-1},rc=1,moving=0;int32_t s[2][8];
    for(int i=0;i<2;i++){fd[i]=open(devs[i],O_RDONLY|O_NOFOLLOW);if(fd[i]<0||get(fd[i],s[i]))goto done;}
    if(stopping){rc=stop_all(fd);unlink(STOP_MARK);goto done;}
    if(argc==2&&!strcmp(argv[1],"status")){show(0,s[0]);show(1,s[1]);rc=0;goto done;}
    if(argc==3&&!strcmp(argv[1],"calibrate-center")&&!strcmp(argv[2],"I_HAVE_VERIFIED_MECHANICAL_CENTER")){
        unlink(MARK);unlink(STATE "ptz-network-enable");
        for(int i=0;i<2;i++){
            if(s[i][0]!=0)goto done;
            int32_t cfg[5]={totals[i]/2,200,4096,totals[i],50};
            if(ioctl(fd[i],INIT,cfg)||get(fd[i],s[i])||!good(i,s[i])||s[i][1]!=cfg[0])goto done;
        }
        for(int i=1;i<=4;i++){char b[100];snprintf(b,sizeof(b),STATE "ptz-preset-%d",i);unlink(b);}
        if(!mark(MARK)){puts("Coordinates initialized; no motion performed");rc=0;}
        goto done;
    }
    if(!flag(MARK)||!good(0,s[0])||!good(1,s[1]))goto done;
    int target[2]={s[0][1],s[1][1]},slot;
    if(argc==3&&!strcmp(argv[1],"preset-save")&&!number(argv[2],1,4,&slot)){
        rc=save_preset(slot,target[0],target[1])?1:0;goto done;
    }
    if(argc==3&&!strcmp(argv[1],"preset-delete")&&!number(argv[2],1,4,&slot)){
        char b[100];snprintf(b,sizeof(b),STATE "ptz-preset-%d",slot);rc=unlink(b)&&errno!=ENOENT?1:0;goto done;
    }
    if(argc==3&&!strcmp(argv[1],"preset-goto")&&!number(argv[2],1,4,&slot)){
        if(load_preset(slot,&target[0],&target[1]))goto done;
    }else if(argc==2&&!strcmp(argv[1],"home")){
        target[0]=totals[0]/2;target[1]=totals[1]/2;
    }else if(argc==4&&!strcmp(argv[1],"goto")){
        if(number(argv[2],100,totals[0]-100,&target[0])||number(argv[3],100,totals[1]-100,&target[1]))goto done;
    }else if(argc==4&&!strcmp(argv[1],"jog")){
        int i=!strcmp(argv[2],"pan")?0:!strcmp(argv[2],"tilt")?1:-1,d;
        if(i<0||number(argv[3],-32,32,&d)||!d)goto done;target[i]+=d;
    }else if(argc==4&&!strcmp(argv[1],"relative")){
        int d[2];if(number(argv[2],-32,32,&d[0])||number(argv[3],-32,32,&d[1]))goto done;
        target[0]+=d[0];target[1]+=d[1];
    }else goto done;
    if(!target_ok(0,target[0])||!target_ok(1,target[1]))goto done;
    unlink(STOP_MARK);if(mark(MOVING))goto done;moving=1;
    if(move_to(fd[0],0,target[0],s[0])||move_to(fd[1],1,target[1],s[1]))goto done;
    rc=0;show(0,s[0]);show(1,s[1]);
done:
    if(moving){if(rc){stop_all(fd);unlink(MARK);unlink(STATE "ptz-network-enable");}unlink(MOVING);unlink(STOP_MARK);}
    for(int i=0;i<2;i++)if(fd[i]>=0)close(fd[i]);
    close(lock);return rc;
}

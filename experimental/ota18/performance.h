/* OTA18: bounded, read-only performance sampler, existing MQTT session.
 * CPU percentages are fractions of total CPU capacity. RSS is not PSS.
 * All persistent history belongs to Home Assistant, not the camera flash. */
#ifndef LSC_PERFORMANCE_H
#define LSC_PERFORMANCE_H
#include <dirent.h>
#include <stdint.h>
#include <limits.h>
#include <ctype.h>
#include <stdarg.h>
#include <sys/types.h>
#ifndef PERF_MEDIA_FILE
#define PERF_MEDIA_FILE "/tmp/lsc/state/performance-media"
#endif
#ifndef PERF_INTERVAL
#define PERF_INTERVAL 60
#endif
#define PERF_GROUPS 4
#define PERF_MAXPROC 32
struct perf_proc {
    long pid;
    unsigned long long start,ticks,rss_pages;
    int group;
};
struct perf_media {
    long stamp,pid;
    int enabled[2],clients;
    unsigned long long frames[2],bytes[2],fails[2];
};
struct perf_sample {
    unsigned long long total,idle;
    int cpu_valid,process_valid,count,media_valid;
    struct perf_proc p[PERF_MAXPROC];
    struct perf_media media;
};
static struct perf_sample perf_previous;
static long perf_page_kib;
static const char *perf_groups[PERF_GROUPS]={"media","mqtt","portal","recovery"};

static int perf_parse_u64(const char *s,unsigned long long *v){
    if(!s||!*s||!isdigit((unsigned char)*s))return -1;
    char *e;errno=0;*v=strtoull(s,&e,10);
    return errno||*e?-1:0;
}
static int perf_parse_cpu(const char *line,unsigned long long *total,unsigned long long *idle){
    unsigned long long a[8]={0};
    /* First eight fields only: guest times are already in user/nice. */
    int n=sscanf(line,"cpu %llu %llu %llu %llu %llu %llu %llu %llu",
        &a[0],&a[1],&a[2],&a[3],&a[4],&a[5],&a[6],&a[7]);
    if(strncmp(line,"cpu ",4)||n<4)return -1;
    *total=0;
    for(int i=0;i<8;i++){if(ULLONG_MAX-*total<a[i])return -1;*total+=a[i];}
    *idle=a[3]+a[4];return *total&&*idle<=*total?0:-1;
}
static int perf_cpu(struct perf_sample *s){
    FILE *f=fopen("/proc/stat","r");char line[512];if(!f)return -1;
    int ok=fgets(line,sizeof(line),f)!=NULL;fclose(f);
    return ok?perf_parse_cpu(line,&s->total,&s->idle):-1;
}
/* /proc/PID/stat comm is parenthesized and can contain spaces/parentheses.
 * Never read command lines or environments (which can carry private values). */
static int perf_parse_proc(char *line,long expected,long self,struct perf_proc *p){
    char *left=strchr(line,'('),*right=strrchr(line,')'),*save=NULL,*tok,*end;
    if(!left||!right||right<=left||right[1]!=' ')return -1;
    errno=0;long pid=strtol(line,&end,10);
    if(errno||pid!=expected||end+1!=left||pid<=0)return -1;
    *right=0;const char *name=left+1;int group=-1;
    if(!strcmp(name,"ipcd-lab"))group=0;
    else if(!strcmp(name,"mqtt-hardware")||pid==self)group=pid==self?1:2;
    else if(!strcmp(name,"mqtt_tls_sessio")||!strcmp(name,"mqtt_tls_session"))group=3;
    if(group<0)return 1;
    unsigned long long u=0,st=0,start=0,rss=0;
    tok=strtok_r(right+2," \t\r\n",&save);
    for(int field=3;field<=24;field++){
        if(!tok)return -1;
        if(field==14&&perf_parse_u64(tok,&u))return -1;
        if(field==15&&perf_parse_u64(tok,&st))return -1;
        if(field==22&&perf_parse_u64(tok,&start))return -1;
        if(field==24&&perf_parse_u64(tok,&rss))return -1;
        tok=strtok_r(NULL," \t\r\n",&save);
    }
    if(!start||ULLONG_MAX-u<st)return -1;
    *p=(struct perf_proc){.pid=pid,.start=start,.ticks=u+st,.rss_pages=rss,.group=group};
    return 0;
}
static void perf_processes(struct perf_sample *s){
    DIR *d=opendir("/proc");struct dirent *e;unsigned examined=0;
    if(!d)return;
    s->process_valid=1;long self=(long)getpid();
    while((e=readdir(d))){
        if(!isdigit((unsigned char)e->d_name[0]))continue;
        char *end;errno=0;long pid=strtol(e->d_name,&end,10);
        if(errno||*end||pid<=0)continue;
        if(++examined>512){s->process_valid=0;break;}
        char path[64],line[2048];struct perf_proc p;
        int n=snprintf(path,sizeof(path),"/proc/%ld/stat",pid);
        if(n<0||n>=(int)sizeof(path))continue;
        FILE *f=fopen(path,"r");if(!f)continue;
        int ok=fgets(line,sizeof(line),f)!=NULL;fclose(f);
        if(!ok||perf_parse_proc(line,pid,self,&p))continue;
        if(s->count>=PERF_MAXPROC){s->process_valid=0;break;}
        s->p[s->count++]=p;
    }
    closedir(d);
}
static int perf_media_read(struct perf_sample *s,long now){
    int fd=open(PERF_MEDIA_FILE,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
    if(fd<0)return -1;
    struct stat st;char line[384],extra;
    if(fstat(fd,&st)||!S_ISREG(st.st_mode)||st.st_uid!=geteuid()||
       (st.st_mode&077)||st.st_nlink!=1||st.st_size<=0||st.st_size>=(off_t)sizeof(line)){close(fd);return -1;}
    ssize_t n=read(fd,line,sizeof(line)-1);close(fd);
    if(n<=0||n!=st.st_size)return -1;line[n]=0;
    struct perf_media *m=&s->media;
    if(sscanf(line,"v1 %ld %ld %d %llu %llu %llu %d %llu %llu %llu %d %c",
        &m->stamp,&m->pid,&m->enabled[0],&m->frames[0],&m->bytes[0],&m->fails[0],
        &m->enabled[1],&m->frames[1],&m->bytes[1],&m->fails[1],&m->clients,&extra)!=11)return -1;
    if(m->stamp<0||m->stamp>now||now-m->stamp>30||m->pid<=0||
       m->clients<0||m->clients>64||m->enabled[0]<0||m->enabled[0]>1||
       m->enabled[1]<0||m->enabled[1]>1||!s->process_valid)return -1;
    for(int i=0;i<s->count;i++)if(s->p[i].pid==m->pid&&s->p[i].group==0)return 0;
    return -1;
}
static int perf_same_media(const struct perf_sample *a,const struct perf_sample *b){
    if(!a->media_valid||!b->media_valid||a->media.pid!=b->media.pid||
       a->media.stamp<=b->media.stamp||a->media.stamp-b->media.stamp>180)return 0;
    for(int i=0;i<a->count;i++)if(a->p[i].pid==a->media.pid)
        for(int j=0;j<b->count;j++)if(b->p[j].pid==b->media.pid&&a->p[i].start==b->p[j].start)return 1;
    return 0;
}
static double perf_system_pct(const struct perf_sample *a,const struct perf_sample *b){
    if(!a->cpu_valid||!b->cpu_valid||a->total<=b->total||a->idle<b->idle)return -1;
    unsigned long long dt=a->total-b->total,di=a->idle-b->idle;
    if(di>dt)return -1;
    return 100.0*(double)(dt-di)/(double)dt;
}
static double perf_group_pct(const struct perf_sample *a,const struct perf_sample *b,int group){
    if(!a->process_valid||!b->process_valid||perf_system_pct(a,b)<0)return -1;
    int na=0,nb=0;unsigned long long delta=0;
    for(int j=0;j<b->count;j++)if(b->p[j].group==group)nb++;
    for(int i=0;i<a->count;i++){
        const struct perf_proc *p=&a->p[i];if(p->group!=group)continue;
        na++;int found=0;
        for(int j=0;j<b->count;j++){
            const struct perf_proc *q=&b->p[j];
            if(q->group==group&&q->pid==p->pid&&q->start==p->start&&p->ticks>=q->ticks){
                if(ULLONG_MAX-delta<p->ticks-q->ticks)return -1;
                delta+=p->ticks-q->ticks;found=1;break;
            }
        }
        if(!found)return -1;
    }
    unsigned long long dt=a->total-b->total;
    return na&&na==nb&&delta<=dt?100.0*(double)delta/(double)dt:-1;
}
static double perf_group_rss(const struct perf_sample *s,int group){
    if(!s->process_valid||perf_page_kib<=0)return -1;
    int count=0;double sum=0;
    for(int i=0;i<s->count;i++)if(s->p[i].group==group){
        count++;sum+=(double)s->p[i].rss_pages*perf_page_kib;
    }
    return count?sum:-1;
}
static int perf_load(double v[3]){
    FILE *f=fopen("/proc/loadavg","r");if(!f)return -1;
    int n=fscanf(f,"%lf %lf %lf",&v[0],&v[1],&v[2]);fclose(f);
    if(n!=3)return -1;
    for(int i=0;i<3;i++)if(!(v[i]>=0&&v[i]<=10000))return -1;
    return 0;
}
/* Temperature only when sysfs exposes an explicitly identified SoC/CPU
 * thermal zone, in the Linux millidegree-Celsius ABI. */
static double perf_temperature(void){
    static const char *types[]={"cpu","soc","cpu-thermal","soc-thermal","cpu_thermal","soc_thermal"};
    for(int i=0;i<8;i++){
        char path[96],type[64],tail;long raw;
        snprintf(path,sizeof(path),"/sys/class/thermal/thermal_zone%d/type",i);
        FILE *f=fopen(path,"r");if(!f)continue;
        int ok=fgets(type,sizeof(type),f)!=NULL;fclose(f);
        if(!ok)continue;type[strcspn(type,"\r\n")]=0;ok=0;
        for(size_t j=0;j<sizeof(types)/sizeof(types[0]);j++)if(!strcmp(type,types[j]))ok=1;
        if(!ok)continue;
        snprintf(path,sizeof(path),"/sys/class/thermal/thermal_zone%d/temp",i);
        f=fopen(path,"r");if(!f)continue;
        ok=fscanf(f,"%ld %c",&raw,&tail)==1;fclose(f);
        if(ok&&raw>=0&&raw<=125000)return raw/1000.0;
    }
    return -1;
}
static int perf_add(char *json,size_t cap,size_t *pos,const char *key,double v,int digits){
    int n;
    if(v>=0&&v<=1.0e15)n=snprintf(json+*pos,cap-*pos,"%s\"%s\":%.*f",*pos>1?",":"",key,digits,v);
    else n=snprintf(json+*pos,cap-*pos,"%s\"%s\":null",*pos>1?",":"",key);
    if(n<0||(size_t)n>=cap-*pos)return -1;*pos+=(size_t)n;return 0;
}
static int perf_json(char *json,size_t cap,const struct perf_sample *cur,
                     const struct perf_sample *prev,const double load[3],double temp){
    if(cap<3)return -1;size_t pos=1;json[0]='{';char key[64];
#define PF(k,v,d) do{if(perf_add(json,cap,&pos,(k),(v),(d)))return -1;}while(0)
    PF("cpu_pct",perf_system_pct(cur,prev),2);
    PF("load_1",load[0],2);PF("load_5",load[1],2);PF("load_15",load[2],2);
    for(int i=0;i<PERF_GROUPS;i++){
        snprintf(key,sizeof(key),"cpu_%s",perf_groups[i]);PF(key,perf_group_pct(cur,prev,i),2);
        snprintf(key,sizeof(key),"rss_%s",perf_groups[i]);PF(key,perf_group_rss(cur,i),0);
    }
    PF("soc_temperature",temp,1);
    int same=perf_same_media(cur,prev);
    for(int i=0;i<2;i++){
        const char *name=i?"sub":"main";double fps=-1,kbps=-1,fails=-1;
        if(cur->media_valid&&cur->media.enabled[i]){
            fails=(double)cur->media.fails[i];
            if(same&&prev->media.enabled[i]&&cur->media.frames[i]>=prev->media.frames[i]&&cur->media.bytes[i]>=prev->media.bytes[i]){
                double dt=(double)(cur->media.stamp-prev->media.stamp);
                fps=(cur->media.frames[i]-prev->media.frames[i])/dt;
                kbps=(cur->media.bytes[i]-prev->media.bytes[i])*8.0/1000.0/dt;
                if(fps>60||kbps>50000)fps=kbps=-1;
            }
        }
        snprintf(key,sizeof(key),"%s_fps",name);PF(key,fps,2);
        snprintf(key,sizeof(key),"%s_kbps",name);PF(key,kbps,2);
        snprintf(key,sizeof(key),"%s_push_fails",name);PF(key,fails,0);
    }
    PF("rtsp_connections",cur->media_valid?cur->media.clients:-1,0);
#undef PF
    if(pos+2>cap)return -1;json[pos++]='}';json[pos]=0;return 0;
}
static int publish_performance(mbedtls_ssl_context *ssl,const char *base,long now){
    struct perf_sample cur={0};
    double load[3]={-1,-1,-1};
    if(!perf_page_kib){long page=sysconf(_SC_PAGESIZE);if(page>=1024)perf_page_kib=page/1024;}
    cur.cpu_valid=perf_cpu(&cur)==0;
    perf_processes(&cur);
    cur.media_valid=perf_media_read(&cur,now)==0;
    if(perf_load(load))load[0]=load[1]=load[2]=-1;
    char json[2048],topic[MAX_FIELD+1];
    if(perf_json(json,sizeof(json),&cur,&perf_previous,load,perf_temperature()))return 0;
    perf_previous=cur;
    int n=snprintf(topic,sizeof(topic),"%s/status/performance",base);
    if(n<0||(size_t)n>=sizeof(topic))return 0;
    /* Non-retained snapshot: HA does not reuse an old measurement after reboot. */
    return publish_text(ssl,topic,json,0);
}
#endif

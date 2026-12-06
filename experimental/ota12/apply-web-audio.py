from pathlib import Path
import sys
a=Path(sys.argv[1]).resolve()
def change(p,x,y):
    s=p.read_text(); assert s.count(x)==1,(str(p),x,s.count(x));p.write_text(s.replace(x,y))
p=a/"hardware-dispatch.sh"
change(p,'tmp="$S/.control.$"','tmp="$S/.control.$$"')
change(p,'tmp="$flag.new.$"','tmp="$flag.new.$$"')
# Short operations must report the dispatcher result; long PTZ stays detached.
p=a/"hardware-https.c"
change(p,'static int dispatch(const char *k,const char *v){','''static int dispatch(const char *k,const char *v){
    int slow=!strcmp(k,"ptz")||!strcmp(k,"home")||!strcmp(k,"preset");''')
change(p,'        if(setsid()<0)_exit(1);pid_t ch=fork();if(ch<0)_exit(1);if(ch>0)_exit(0);','        if(slow){if(setsid()<0)_exit(1);pid_t ch=fork();if(ch<0)_exit(1);if(ch>0)_exit(0);}')
change(p,'if(strcmp(type,"text/plain")||n>64||memchr(b,0,n))goto bad;','if((strcmp(type,"text/plain")&&strcasecmp(type,"text/plain;charset=UTF-8")&&strcasecmp(type,"text/plain; charset=UTF-8"))||n>64||memchr(b,0,n))goto bad;')
change(p,'return dispatch(k,v)?msg(s,"503 Service Unavailable","Dispatch unavailable\\n"):msg(s,"202 Accepted","Command accepted; verify live state\\n");','return dispatch(k,v)?msg(s,"503 Service Unavailable","Dispatcher rejected command; check media state\\n"):msg(s,"202 Accepted","Command submitted; verify live state\\n");')
# New server-side one second tone, uses same tested G.711 queue.
change(p,'if(!strcmp(k,"audio"))return match(v,"mic-on|mic-off|speaker-on|speaker-off");','if(!strcmp(k,"audio"))return match(v,"mic-on|mic-off|speaker-on|speaker-off|tone");')
change(p,'    return dispatch(k,v)?msg(s,','''    if(!strcmp(k,"audio")&&!strcmp(v,"tone")){
        /* 1 second, bounded amplitude, exact existing queue; no browser mic. */
        unsigned char tone[8000];
        for(unsigned i=0;i<sizeof(tone);i++)tone[i]=(i*880U/8000U)%2?175:47;
        return talkback(tone,sizeof(tone))?msg(s,"409 Conflict","Speaker disabled, media unavailable or queue busy\\n"):msg(s,"202 Accepted","Test tone queued\\n");
    }
    return dispatch(k,v)?msg(s,''')
# Explicit browser listening is leased by authenticated POST; no storage outside RAM.
change(p,'#define MAX_BODY 1600','#define MAX_BODY 1600\n#ifndef MIC_FLAG\n#define MIC_FLAG "/etc/config/alixer-audio-enable"\n#endif')
change(p,'static int request(mbedtls_ssl_context *s,const char *html){',r'''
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
    if(!fstat(f,&st)&&S_ISREG(st.st_mode)&&st.st_uid==0&&!(st.st_mode&077)&&st.st_size==sizeof(data))
        n=read(f,data,sizeof(data));
    close(f);
    if(n!=sizeof(data))return reply(s,"204 No Content","application/octet-stream","",0,0);
    return reply(s,"200 OK","application/octet-stream",data,sizeof(data),0);
}
static int request(mbedtls_ssl_context *s,const char *html){''')
change(p,'    else if(!strcmp(line,"POST /api/talkback HTTP/1.1"))route=4;','    else if(!strcmp(line,"POST /api/talkback HTTP/1.1"))route=4;\n    else if(!strcmp(line,"POST /api/listen HTTP/1.1"))route=5;')
change(p,'strcmp(action,route==3?"hardware":"talkback")','strcmp(action,route==3?"hardware":route==4?"talkback":"listen")')
change(p,'    if(route==4){','    if(route==5){if(strcmp(type,"application/octet-stream")||n!=1||b[0]!=1)goto bad;return listen_chunk(s);}\n    if(route==4){')
# Media: dynamic enable/disable, lease, and bounded audio fan-out.
p=Path("include/ipcd.h")
change(p,'#define IPCD_VERSION "0.3.0-lsc-ota11-auth"','#define IPCD_VERSION "0.3.0-lsc-ota12-web-audio"')
change(p,'int  audio_in_get_frame(uint8_t *out, size_t *len);','int audio_in_get_frame(uint8_t *out,size_t *len);\nint audio_in_read_frame(uint8_t *out,size_t *len,uint64_t *cursor);')
p=Path("src/audio_in.c")
change(p,'static int g_audio_in_enable = 1;','static int g_audio_in_enable = 0;\nstatic pthread_t pump_tid;\nstatic volatile int pump_running;\nstatic void *audio_pump(void *unused);\n#define FAN_SLOTS 32\n#define FAN_BYTES 2048\nstatic pthread_mutex_t fan_lock=PTHREAD_MUTEX_INITIALIZER;\nstatic uint64_t fan_seq;\nstatic struct {size_t n;uint8_t b[FAN_BYTES];} fan[FAN_SLOTS];')
# Preserve refcount and make re-enable reopen chain for new subscribers; old RTSP audio threads exit when disabled.
change(p,'    if (g_ai.refcount == 0) {\n        if (chain_start_locked() != 0) {','    if (!g_ai.streaming) {\n        if (chain_start_locked() != 0) {')
change(p,'    if (prev && !g_audio_in_enable && g_ai.streaming) {','    if (prev && !g_audio_in_enable && g_ai.initialized) {')
change(p,'        pthread_mutex_unlock(&g_ai.mtx);\n    }\n}\n\nint audio_in_get_enable','        pthread_mutex_unlock(&g_ai.mtx);\n        pthread_mutex_lock(&fan_lock); memset(fan,0,sizeof(fan));fan_seq+=FAN_SLOTS;pthread_mutex_unlock(&fan_lock);\n    }\n}\n\nint audio_in_get_enable')
change(p,'    g_ai.initialized = 1;\n    fprintf(stderr, "[audio_in] init OK','    g_ai.initialized = 1;\n    pump_running=1;\n    if(pthread_create(&pump_tid,NULL,audio_pump,NULL)){pump_running=0;g_ai.initialized=0;pthread_mutex_destroy(&g_ai.mtx);return -1;}\n    fprintf(stderr, "[audio_in] init OK')
change(p,'    if (!g_ai.initialized) return;\n    pthread_mutex_lock(&g_ai.mtx);\n    chain_stop_locked();','    if (!g_ai.initialized) return;\n    pump_running=0;pthread_join(pump_tid,NULL);\n    pthread_mutex_lock(&g_ai.mtx);\n    chain_stop_locked();')
p.write_text(p.read_text()+r'''
/* One SDK reader, independent cursors for all clients; no frame stealing. */
static void *audio_pump(void *unused){
    (void)unused;
    while(pump_running){
        uint8_t b[FAN_BYTES];size_t n=sizeof(b);
        if(!g_audio_in_enable||audio_in_get_frame(b,&n)||!n){usleep(10000);continue;}
        pthread_mutex_lock(&fan_lock);
        if(g_audio_in_enable){size_t i=(size_t)(fan_seq%FAN_SLOTS);memcpy(fan[i].b,b,n);fan[i].n=n;fan_seq++;}
        pthread_mutex_unlock(&fan_lock);
    }
    return NULL;
}
int audio_in_read_frame(uint8_t *out,size_t *len,uint64_t *cursor){
    if(!out||!len||!cursor||!g_audio_in_enable)return -1;
    pthread_mutex_lock(&fan_lock);
    if(*cursor==UINT64_MAX||*cursor>fan_seq||fan_seq-*cursor>FAN_SLOTS)*cursor=fan_seq;
    if(*cursor==fan_seq){pthread_mutex_unlock(&fan_lock);*len=0;return -1;}
    size_t i=(size_t)((*cursor)++%FAN_SLOTS),n=fan[i].n;
    if(n>*len)n=*len;
    if(n)memcpy(out,fan[i].b,n);
    pthread_mutex_unlock(&fan_lock);*len=n;return n?0:-1;
}
''')
p=Path("src/rtsp_server.c")
change(p,'    int empty_streak = 0;\n\n    while (!g_shutdown && c->state == CS_PLAYING) {','    int empty_streak = 0;\n    uint64_t audio_cursor=UINT64_MAX;\n\n    while (!g_shutdown && c->state == CS_PLAYING && audio_in_is_available()) {')
change(p,'int rc = audio_in_get_frame(pcm_frame, &got);','int rc = audio_in_read_frame(pcm_frame,&got,&audio_cursor);')
p=Path("src/main.c")
# Keep SDK implementation and volume intact; allow one-second tone.
change(p,'unsigned char b[1600];ssize_t n=-1;','unsigned char b[8000];ssize_t n=-1;')
change(p,'static void hw_audio_poll(int mic)\n{\n    if(mic&&audio_in_get_enable()&&!hw_local_flag("/etc/config/alixer-audio-enable")){\n        audio_in_set_enable(0);\n        hw_state("/tmp/lsc/state/microphone-state","disabled\\n");\n    }',r'''
static int web_mic=0;
static uint64_t web_cursor=UINT64_MAX;
static unsigned char web_chunk[4004];static size_t web_used;
static uint32_t web_seq;
static time_t web_until;
static time_t mono_sec(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec;}
static void web_close(void){
    if(web_mic)audio_in_release();
    web_mic=0;web_until=0;web_used=0;web_cursor=UINT64_MAX;
    unlink("/tmp/lsc/state/microphone.chunk");unlink("/tmp/lsc/state/listen.request");
}
static void web_mic_poll(void){
    char req[8];time_t now=mono_sec();
    if(hw_read_request("/tmp/lsc/state/listen.request",req,sizeof(req))>0&&!strcmp(req,"1"))web_until=now+3;
    if(!audio_in_is_available()||now>=web_until){if(web_mic||web_used)web_close();return;}
    if(!web_mic){if(audio_in_acquire()!=0){hw_state("/tmp/lsc/state/microphone-state","capture-error\n");web_until=0;return;}web_mic=1;web_cursor=UINT64_MAX;web_used=0;}
    for(int i=0;i<24;i++){
        unsigned char b[2048];size_t n=sizeof(b);
        if(audio_in_read_frame(b,&n,&web_cursor))break;
        size_t off=0;
        while(off<n){
            size_t take=4000-web_used;if(take>n-off)take=n-off;
            memcpy(web_chunk+4+web_used,b+off,take);web_used+=take;off+=take;
            if(web_used==4000){
                uint32_t v=++web_seq;for(int j=0;j<4;j++)web_chunk[j]=(unsigned char)(v>>(24-8*j));
                char tmp[]="/tmp/lsc/state/.mic.XXXXXX";int f=mkstemp(tmp);
                if(f>=0){int ok=write(f,web_chunk,sizeof(web_chunk))==sizeof(web_chunk);if(close(f))ok=0;if(!ok||rename(tmp,"/tmp/lsc/state/microphone.chunk"))unlink(tmp);}
                web_used=0;hw_state("/tmp/lsc/state/microphone-state","capturing\n");
            }
        }
    }
}
static void hw_audio_poll(int mic)
{
    (void)mic;
    int wanted=auth_is_configured()&&hw_local_flag("/etc/config/alixer-audio-enable");
    if(wanted!=audio_in_get_enable()){
        if(!wanted)web_close();
        audio_in_set_enable(wanted);
        hw_state("/tmp/lsc/state/microphone-state",wanted?"enabled\n":"disabled\n");
    }
    if(wanted)web_mic_poll();
''')
# Init module once, whether opt-in or not; open SDK only on explicit listeners.
s=p.read_text();start=s.index('static int hw_audio_start(void)');end=s.index('\n}',start)+2
s=s[:start]+r'''static int hw_audio_start(void){
    audio_in_set_aec_enable(0);
    audio_in_set_enable(0);
    if(audio_in_init()!=0)return 0;
    audio_in_set_enable(auth_is_configured()&&hw_local_flag("/etc/config/alixer-audio-enable"));
    return 1;
}'''+s[end:];p.write_text(s)
change(p,'lsc_mic?"enabled\\n":"disabled\\n"','audio_in_get_enable()?"enabled\\n":"disabled\\n"')
change(p,'    hw_speaker_close();\n    hw_shutdown();','    web_close();\n    hw_speaker_close();\n    hw_shutdown();')
change(p,'    unlink("/tmp/lsc/state/talkback.g711");\n    hw_status','    unlink("/tmp/lsc/state/talkback.g711");\n    unlink("/tmp/lsc/state/microphone.chunk");unlink("/tmp/lsc/state/listen.request");\n    hw_status')
# Preserve verified microphone controls even if the SDK module init fails; do not pretend active.
change(p,'    int wanted=auth_is_configured()&&hw_local_flag','    int wanted=mic&&auth_is_configured()&&hw_local_flag')
# Fix strict profile validation diagnostics without logging secrets.
p=a/"media-supervisor.sh"
change(p,'alixer-ota11-media.state','alixer-ota12-media.state')
change(p,'if(k in c)bad=1;c[k]=v','if(k in c){bad=1;print "duplicate media key" > "/dev/stderr"}c[k]=v')
change(p,'if(k !~ /^(fps|main_kbps|sub_kbps|main_codec|sub_codec|enable_main|enable_sub|rtsp_port|feed_watchdog|ir_enable|sensor_cfg|http_user|http_pass)$/)bad=1','if(k !~ /^(fps|main_kbps|sub_kbps|main_codec|sub_codec|enable_main|enable_sub|rtsp_port|feed_watchdog|ir_enable|sensor_cfg)$/){bad=1;print "unknown media key" > "/dev/stderr"}')
change(p,'c["sensor_cfg"]!="/etc/config/isp_sc2336_mipi_2lane_h3b.conf")exit 1','c["sensor_cfg"]!="/etc/config/isp_sc2336_mipi_2lane_h3b.conf"){print "invalid media profile: required key missing or value outside supported range" > "/dev/stderr";exit 1}')

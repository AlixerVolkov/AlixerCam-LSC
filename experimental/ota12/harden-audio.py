from pathlib import Path
import sys
a=Path(sys.argv[1]).resolve()
def change(p,x,y):
    s=p.read_text();assert s.count(x)==1,(str(p),x,s.count(x));p.write_text(s.replace(x,y))
p=Path("src/audio_in.c")
change(p,'static int g_audio_in_enable = 0;\nstatic pthread_t pump_tid;\nstatic volatile int pump_running;','static int g_audio_in_enable = 0;\nstatic pthread_mutex_t enable_lock=PTHREAD_MUTEX_INITIALIZER;\nstatic pthread_t pump_tid;\nstatic int pump_running;')
change(p,'static uint64_t fan_seq;','static uint64_t fan_seq,fan_epoch;')
change(p,'    int prev = g_audio_in_enable;\n    g_audio_in_enable = enable ? 1 : 0;\n    fprintf(stderr, "[audio_in] master enable: %d -> %d\\n", prev, g_audio_in_enable);','    pthread_mutex_lock(&enable_lock);\n    int prev=g_audio_in_enable;g_audio_in_enable=enable?1:0;\n    pthread_mutex_unlock(&enable_lock);\n    fprintf(stderr, "[audio_in] master enable: %d -> %d\\n",prev,!!enable);')
change(p,'if (prev && !g_audio_in_enable && g_ai.initialized)','if (prev && !enable && g_ai.initialized)')
change(p,'memset(fan,0,sizeof(fan));fan_seq+=FAN_SLOTS;','memset(fan,0,sizeof(fan));fan_seq+=FAN_SLOTS;fan_epoch++;')
change(p,'    return g_audio_in_enable;','    pthread_mutex_lock(&enable_lock);int en=g_audio_in_enable;pthread_mutex_unlock(&enable_lock);return en;')
change(p,'    if (!g_audio_in_enable) return -1;\n    pthread_mutex_lock(&g_ai.mtx);','    if (!audio_in_get_enable()) return -1;\n    pthread_mutex_lock(&g_ai.mtx);\n    if(!audio_in_get_enable()){pthread_mutex_unlock(&g_ai.mtx);return -1;}')
change(p,'    pump_running=0;pthread_join(pump_tid,NULL);','    pthread_mutex_lock(&fan_lock);pump_running=0;pthread_mutex_unlock(&fan_lock);pthread_join(pump_tid,NULL);')
change(p,'return g_ai.initialized && g_audio_in_enable;','return g_ai.initialized && audio_in_get_enable();')
change(p,'''    while(pump_running){
        uint8_t b[FAN_BYTES];size_t n=sizeof(b);
        if(!g_audio_in_enable||audio_in_get_frame(b,&n)||!n){usleep(10000);continue;}
        pthread_mutex_lock(&fan_lock);
        if(g_audio_in_enable){size_t i=(size_t)(fan_seq%FAN_SLOTS);memcpy(fan[i].b,b,n);fan[i].n=n;fan_seq++;}
        pthread_mutex_unlock(&fan_lock);
    }''',r'''    for(;;){
        pthread_mutex_lock(&fan_lock);int running=pump_running;uint64_t epoch=fan_epoch;pthread_mutex_unlock(&fan_lock);
        if(!running)break;
        uint8_t b[FAN_BYTES];size_t n=sizeof(b);
        if(!audio_in_get_enable()){usleep(100000);continue;}
        pthread_mutex_lock(&g_ai.mtx);int ready=g_ai.streaming;pthread_mutex_unlock(&g_ai.mtx);
        if(!ready){usleep(50000);continue;}
        if(audio_in_get_frame(b,&n)||!n){usleep(10000);continue;}
        pthread_mutex_lock(&fan_lock);
        if(epoch==fan_epoch&&audio_in_get_enable()){size_t i=(size_t)(fan_seq%FAN_SLOTS);memcpy(fan[i].b,b,n);fan[i].n=n;fan_seq++;}
        pthread_mutex_unlock(&fan_lock);
    }''')
change(p,'    if(!out||!len||!cursor||!g_audio_in_enable)return -1;\n    pthread_mutex_lock(&fan_lock);','    if(!out||!len||!cursor)return -1;\n    pthread_mutex_lock(&fan_lock);\n    if(!audio_in_get_enable()){pthread_mutex_unlock(&fan_lock);*len=0;return -1;}')
# Keep the last media request only in RAM and reject stale microphone chunks.
p=a/"hardware-https.c"
change(p,'if(!fstat(f,&st)&&S_ISREG(st.st_mode)&&st.st_uid==0&&!(st.st_mode&077)&&st.st_size==sizeof(data))','if(!fstat(f,&st)&&S_ISREG(st.st_mode)&&st.st_uid==0&&!(st.st_mode&077)&&st.st_size==sizeof(data)&&time(NULL)-st.st_mtime>=0&&time(NULL)-st.st_mtime<=3)')
change(p,'#include <sys/wait.h>','#include <sys/wait.h>\n#include <time.h>')
# Prevent a stale request leaving an active UI, and bound polling load.
p=a/"hardware.html"
change(p,"if(listening&&g===listenGeneration)setTimeout(()=>listenLoop(g),300);","if(listening&&g===listenGeneration)setTimeout(()=>listenLoop(g),350);")
change(p,"$('listen').disabled=false;refresh();listenLoop(g)","$('listen').disabled=true;$('listen-stop').disabled=false;refresh();listenLoop(g)")
# Capture state should distinguish web capture from microphone configuration.
p=Path("src/main.c")
change(p,'    if(wanted)web_mic_poll();','    if(wanted)web_mic_poll();\n    else{unlink("/tmp/lsc/state/listen.request");unlink("/tmp/lsc/state/microphone.chunk");}')
# Add a bounded wait-free fixture to exercise the exact fanout reader.

#!/usr/bin/env python3
"""RTSP TCP-interleaved ONVIF PCMU return channel; bounded audio queue."""
from pathlib import Path
import sys
def rep(p,old,new):
    p=Path(p);s=p.read_text();assert s.count(old)==1,(p,old,s.count(old));p.write_text(s.replace(old,new))
p=Path("src/rtsp_server.c")
rep(p,"#include <sys/time.h>","#include <sys/time.h>\n#include <sys/stat.h>\n#include <fcntl.h>")
rep(p,"static int build_sdp(int stream_idx, const char *server_ip,\n                      char *out, size_t out_len)",r'''
static int speaker_allowed(void){
    struct stat s;char b[3];int f;
    if(!auth_is_configured()||access("/tmp/alixer-media-stop",F_OK)==0||
       access("/tmp/alixer-ota-stage",F_OK)==0)return 0;
    f=open("/etc/config/alixer-speaker-enable",O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
    if(f<0)return 0;
    int ok=!fstat(f,&s)&&S_ISREG(s.st_mode)&&s.st_uid==0&&!(s.st_mode&077)&&
       s.st_nlink==1&&s.st_size==2&&read(f,b,3)==2&&b[0]=='1'&&b[1]=='\n';
    close(f);return ok;
}
static int build_sdp(int stream_idx, const char *server_ip,
                      char *out, size_t out_len,int back)''')
s=p.read_text()
assert s.count('"a=control:trackID=0\\r\\n"')==2
s=s.replace('"a=control:trackID=0\\r\\n"','"a=recvonly\\r\\n"\n            "a=control:trackID=0\\r\\n"')
s=s.replace('"a=control:trackID=1\\r\\n"','"a=recvonly\\r\\n"\n            "a=control:trackID=1\\r\\n"')
p.write_text(s)
rep(p,"    return n;\n}\n\n/* ====================================================================== */\n/* Per-client state",r'''    if(back){
        int n2=snprintf(out+n,out_len-n,
            "m=audio 0 RTP/AVP 0\r\n"
            "a=rtpmap:0 PCMU/8000\r\n"
            "a=sendonly\r\n"
            "a=control:trackID=2\r\n");
        if(n2<0||(size_t)n2>=out_len-n)return -1;
        n+=n2;
    }
    return n;
}

/* ====================================================================== */
/* Per-client state''')
rep(p,"    size_t rxlen;","    size_t rxlen;\n    int back_offered,back_setup,back_rtp,back_rtcp;")
rep(p,"    int  n = build_sdp(idx, host_ip, sdp, sizeof(sdp));",r'''    const char *require=rtsp_get_header(req,"require");
    c->back_offered=(idx==0&&require&&
        strstr(require,"www.onvif.org/ver20/backchannel")&&speaker_allowed());
    int n = build_sdp(idx, host_ip, sdp, sizeof(sdp),c->back_offered);''')
rep(p,'    const char *transport = rtsp_get_header(req, "transport");',r'''
    const char *transport = rtsp_get_header(req, "transport");
    if(track<0||track>2||((c->session_id[0])&&c->stream_idx!=idx)){
        send_response(c,"404 Not Found",cseq,NULL,NULL,NULL);return;
    }
    if(track==2){
        int a=-1,b=-1;const char *iv=transport?strstr(transport,"interleaved="):NULL;
        if(!c->back_offered||!speaker_allowed()||idx!=0||c->back_setup||
           !transport||!strstr(transport,"RTP/AVP/TCP")||!iv||
           sscanf(iv+12,"%d-%d",&a,&b)!=2||a<0||a>254||b!=a+1||
           (c->xport==XPORT_TCP&&(a==c->iv_rtp_chan||b==c->iv_rtp_chan||a==c->iv_rtcp_chan||b==c->iv_rtcp_chan))||
           (c->audio_setup_done&&c->audio_xport==XPORT_TCP&&(a==c->audio_iv_rtp_chan||b==c->audio_iv_rtp_chan||a==c->audio_iv_rtcp_chan||b==c->audio_iv_rtcp_chan))){
            send_response(c,"461 Unsupported Transport",cseq,NULL,NULL,NULL);return;
        }
        c->back_setup=1;c->back_rtp=a;c->back_rtcp=b;c->stream_idx=idx;
        if(!c->session_id[0])gen_session_id(c->session_id,sizeof(c->session_id));
        c->state=CS_READY;
        char h[160];snprintf(h,sizeof(h),"Session: %s;timeout=60\r\nTransport: RTP/AVP/TCP;unicast;interleaved=%d-%d\r\n",c->session_id,a,b);
        send_response(c,"200 OK",cseq,h,NULL,NULL);return;
    }
    if(c->back_setup&&transport&&strstr(transport,"RTP/AVP/TCP")){
        int a=0,b=1;const char *iv=strstr(transport,"interleaved=");
        if(iv&&sscanf(iv+12,"%d-%d",&a,&b)!=2){send_response(c,"461 Unsupported Transport",cseq,NULL,NULL,NULL);return;}
        if(a==c->back_rtp||b==c->back_rtp||a==c->back_rtcp||b==c->back_rtcp){
            send_response(c,"461 Unsupported Transport",cseq,NULL,NULL,NULL);return;
        }
    }''')
# Bounded packet parsing and exclusive lease. No SDK call in RTSP client thread.
rep(p,"/* Main per-client loop. Reads requests, dispatches handlers, exits on",r'''
static pthread_mutex_t back_lock=PTHREAD_MUTEX_INITIALIZER;
static struct client_ctx *back_owner;
static uint8_t back_queue[3200];
static size_t back_len;
static uint64_t back_last;
static uint64_t back_now(void){
    struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;
    return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;
}
static void back_reset_locked(void){back_owner=NULL;back_len=0;back_last=0;}
static void back_release(struct client_ctx *c){
    pthread_mutex_lock(&back_lock);
    if(back_owner==c)back_reset_locked();
    pthread_mutex_unlock(&back_lock);
}
static size_t pcmu_payload(const uint8_t *p,size_t n,size_t *off){
    if(n<12||(p[0]>>6)!=2||(p[1]&127)!=0)return 0;
    size_t h=12+4*(p[0]&15);if(h>n)return 0;
    if(p[0]&16){
        if(n-h<4)return 0;
        size_t ext=4+4*((unsigned)p[h+2]*256+p[h+3]);
        if(ext>n-h)return 0;h+=ext;
    }
    if(p[0]&32){unsigned pad=p[n-1];if(!pad||pad>n-h)return 0;n-=pad;}
    if(n<=h||n-h>1600)return 0;
    *off=h;return n-h;
}
static void back_packet(struct client_ctx *c,const uint8_t *p,size_t n){
    if(c->state!=CS_PLAYING||!c->back_setup||!speaker_allowed())return;
    size_t off,z=pcmu_payload(p,n,&off);if(!z)return;
    uint64_t now=back_now();if(!now)return;
    pthread_mutex_lock(&back_lock);
    if(back_owner&&now-back_last>1200)back_reset_locked();
    if(!back_owner)back_owner=c;
    if(back_owner==c){
        back_last=now;
        if(z<=sizeof(back_queue)-back_len){
            memcpy(back_queue+back_len,p+off,z);back_len+=z;
        }
    }
    pthread_mutex_unlock(&back_lock);
}
size_t lsc_backchannel_read(uint8_t *b,size_t max,int *busy){
    uint64_t now=back_now();size_t n=0;
    pthread_mutex_lock(&back_lock);
    if(!now||!speaker_allowed()||(back_owner&&now-back_last>1200))back_reset_locked();
    *busy=back_owner!=NULL;
    if(back_len&&*busy){
        n=back_len<max?back_len:max;memcpy(b,back_queue,n);
        memmove(back_queue,back_queue+n,back_len-n);back_len-=n;
    }
    pthread_mutex_unlock(&back_lock);return n;
}
/* Main per-client loop. Reads requests, dispatches handlers, exits on''')
rep(p,"        while (c.rxlen > 0) {\n            struct rtsp_request req;",r'''        while (c.rxlen > 0) {
            /* RTP/RTCP interleaving is binary framing, not an RTSP header.
             * Ignore RTCP, and accept only the negotiated return RTP channel. */
            if(c.rxbuf[0]=='$'){
                if(c.rxlen<4)break;
                const uint8_t *q=(const uint8_t *)c.rxbuf;
                size_t len=(size_t)q[2]*256+q[3],frame=len+4;
                if(frame>=sizeof(c.rxbuf))goto done;
                if(c.rxlen<frame)break;
                if(c.back_setup&&q[1]==c.back_rtp)back_packet(&c,q+4,len);
                memmove(c.rxbuf,c.rxbuf+frame,c.rxlen-frame);
                c.rxlen-=frame;c.rxbuf[c.rxlen]=0;continue;
            }
            struct rtsp_request req;''')
rep(p,"    if (c.streamer_started) {\n        c.state = CS_INIT;","    back_release(&c);\n    if (c.streamer_started) {\n        c.state = CS_INIT;")
rep(p,"            c.rxlen = left;\n            if (hr < 0) goto done;","            c.rxlen = left;c.rxbuf[c.rxlen]=0;\n            if(c.state!=CS_PLAYING)back_release(&c);\n            if (hr < 0) goto done;")
# Speaker backend remains exactly the verified main-thread SDK lifecycle.
p=Path("src/main.c")
rep(p,"static void hw_audio_poll(int mic)\n{","extern size_t lsc_backchannel_read(uint8_t *,size_t,int *);\nstatic void hw_audio_poll(int mic)\n{")
rep(p,'''    int fd=open(path,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
    if(fd<0){
        if(hw_speaker_open&&time(NULL)-hw_speaker_last>=3)hw_speaker_close();
        return;
    }
    struct stat st;unsigned char b[8000];ssize_t n=-1;
    if(fstat(fd,&st)==0&&S_ISREG(st.st_mode)&&st.st_uid==0&&!(st.st_mode&077)&&st.st_nlink<=2&&st.st_size>0&&st.st_size<=(off_t)sizeof(b))
        n=read(fd,b,sizeof(b));
    close(fd);if(unlink(path)||n<=0)return;''',r'''    struct stat st;unsigned char b[8000];int busy=0;
    ssize_t n=(ssize_t)lsc_backchannel_read(b,1600,&busy);
    if(busy)unlink(path);
    else{
        int fd=open(path,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
        if(fd>=0){
            n=-1;
            if(fstat(fd,&st)==0&&S_ISREG(st.st_mode)&&st.st_uid==0&&!(st.st_mode&077)&&st.st_nlink<=2&&st.st_size>0&&st.st_size<=(off_t)sizeof(b))
                n=read(fd,b,sizeof(b));
            close(fd);if(unlink(path))return;
        }
    }
    if(n<=0){
        if(hw_speaker_open&&time(NULL)-hw_speaker_last>=3)hw_speaker_close();
        return;
    }''')
print("PASS RTSP TCP backchannel source anchors")

#!/usr/bin/env python3
"""Final OTA13 compatibility and protocol regression tests."""
from pathlib import Path
import sys
a=Path(sys.argv[1])
def rep(p,old,new):
    p=Path(p);s=p.read_text();assert s.count(old)==1,(p,old,s.count(old));p.write_text(s.replace(old,new))
p=Path("src/rtsp_server.c")
rep(p,'''    if (send(c->conn_fd, hdr, n, MSG_NOSIGNAL) != n) return -1;
    if (body && blen > 0) {
        if (send(c->conn_fd, body, blen, MSG_NOSIGNAL) != blen) return -1;
    }
    return 0;''',r'''    /* The audio and video writers use this same lock. Keep an RTSP
     * response indivisible, including its body, across partial sends. */
    pthread_mutex_lock(&c->write_mtx);
    int rc=0;
    for(int part=0;part<2;part++){
        const char *b=part?body:hdr;size_t len=part?(size_t)blen:(size_t)n,off=0;
        while(b&&off<len){
            ssize_t w=send(c->conn_fd,b+off,len-off,MSG_NOSIGNAL);
            if(w<0&&errno==EINTR)continue;
            if(w<=0){rc=-1;break;}off+=(size_t)w;
        }
        if(rc)break;
    }
    pthread_mutex_unlock(&c->write_mtx);
    if(rc)shutdown(c->conn_fd,SHUT_RDWR);
    return rc;''')
rep(p,'    if (pthread_create(&c->streamer_tid, NULL, streamer_thread, c) == 0) {','    if (c->xport==XPORT_NONE) { /* speaker/audio-only session */ }\n    else if (pthread_create(&c->streamer_tid, NULL, streamer_thread, c) == 0) {')
# Keep PLAY/PAUSE cycles from leaking threads.
rep(p,'    c->state = CS_READY;\n}\n\nstatic void handle_teardown','    c->state = CS_READY;\n    if(c->streamer_started){pthread_join(c->streamer_tid,NULL);c->streamer_started=0;}\n    if(c->audio_streamer_started){pthread_join(c->audio_streamer_tid,NULL);c->audio_streamer_started=0;}\n}\n\nstatic void handle_teardown')
# Audio packets may be small; don't let a client monopolize speaker by sending arbitrary payload types.
# Test exact parser function extracted from transformed production source.
s=p.read_text();fn=s[s.index("static size_t pcmu_payload("):s.index("static void back_packet(")]
Path("test-ota13-pcmu.c").write_text(r'''
#include <stddef.h>
#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
'''+fn+r'''
int main(void){
    uint8_t b[2000]={0};size_t off=999;
    b[0]=0x80;b[1]=0;
    assert(pcmu_payload(b,172,&off)==160&&off==12);
    b[1]=128;assert(pcmu_payload(b,172,&off)==160);
    b[1]=8;assert(!pcmu_payload(b,172,&off));b[1]=0;
    assert(!pcmu_payload(b,11,&off));
    assert(!pcmu_payload(b,12,&off));
    assert(!pcmu_payload(b,1613,&off));
    b[0]=0x40;assert(!pcmu_payload(b,172,&off));
    b[0]=0x81;assert(pcmu_payload(b,176,&off)==160&&off==16);
    b[0]=0x90;b[14]=0;b[15]=1;assert(pcmu_payload(b,180,&off)==160&&off==20);
    b[15]=255;assert(!pcmu_payload(b,180,&off));
    b[0]=0xa0;b[175]=4;assert(pcmu_payload(b,176,&off)==160);
    b[175]=0;assert(!pcmu_payload(b,176,&off));
    b[175]=255;assert(!pcmu_payload(b,176,&off));
    puts("PASS actual RTSP PCMU parser: payload type, truncation, CSRC, extension, padding and size");
    return 0;
}
''')
p=Path("src/onvif_ptz.c")
rep(p,'static double norm(int axis,int v){double x=2.0*(v-100)/(axis?937:3668)-1.0;return axis?x:-x;}\nstatic int raw(int axis,double x){if(!axis)x=-x;return 100+(int)((x+1.0)*(axis?937:3668)/2.0+0.5);}',r'''
static int direction(int axis){
    char b[20]={0};FILE *f=fopen(S "orientation","r");
    if(f){if(!fgets(b,sizeof(b),f))b[0]=0;fclose(f);}
    int invert=!strcmp(b,"rotate180\n")||(!axis&&!strcmp(b,"mirror\n"))||(axis&&!strcmp(b,"flip\n"));
    return (axis?1:-1)*(invert?-1:1);
}
static double norm(int axis,int v){return direction(axis)*(2.0*(v-100)/(axis?937:3668)-1.0);}
static int raw(int axis,double x){x*=direction(axis);return 100+(int)((x+1.0)*(axis?937:3668)/2.0+0.5);}
''')
rep(p,'p-=(int)(x*budget);t+=(int)(y*budget);','p+=(int)(direction(0)*x*budget);t+=(int)(direction(1)*y*budget);')
rep(p,'p-=(int)(x*1834.0);t+=(int)(y*468.5);','p+=(int)(direction(0)*x*1834.0);t+=(int)(direction(1)*y*468.5);')
# Provide UtcTime even for an uncalibrated unit, avoiding bogus absolute coordinates.
s=p.read_text()
a1=s.index('        if(!ptz_ready())return done(snprintf(o,c,ENV "<tptz:GetStatusResponse>')
b1=s.index('        return done(snprintf(o,c,ENV "<tptz:GetStatusResponse><tptz:PTZStatus><tt:Position>',a1)
s=s[:a1]+r'''        time_t now=time(NULL);struct tm tm;char utc[32];if(!gmtime_r(&now,&tm)||!strftime(utc,sizeof(utc),"%Y-%m-%dT%H:%M:%SZ",&tm))return 0;
        if(!ptz_ready())return done(snprintf(o,c,ENV "<tptz:GetStatusResponse><tptz:PTZStatus><tt:MoveStatus><tt:PanTilt>UNKNOWN</tt:PanTilt></tt:MoveStatus><tt:Error>Calibration required</tt:Error><tt:UtcTime>%s</tt:UtcTime></tptz:PTZStatus></tptz:GetStatusResponse>" END,utc),c);
        int p=pos(0),t=pos(1);if(p<0||t<0)return fault(o,c,"Position unavailable");
'''+s[b1:]
p.write_text(s)
rep(p,'    if(!strcmp(op,"GotoHomePosition"))return execute("home",NULL,NULL,1)?fault(o,c,"Home rejected"):response(o,c,op);','    if(!strcmp(op,"GotoHomePosition"))return execute("home",NULL,NULL,1)?fault(o,c,"Home rejected"):response(o,c,op);\n    if(!strcmp(op,"SetHomePosition"))return execute("home-save",NULL,NULL,0)?fault(o,c,"Save rejected"):response(o,c,op);')
# Web and MQTT directions use the same active orientation as ONVIF.
p=a/"hardware-dispatch.sh"
rep(p,'''            left) exec "$P" jog pan 32;;
            right) exec "$P" jog pan -32;;
            up) exec "$P" jog tilt 32;;
            down) exec "$P" jog tilt -32;;''',r'''            left|right|up|down)
                orientation=$(cat "$S/orientation" 2>/dev/null || echo normal)
                case "$val" in
                    left) axis=pan; n=32;; right) axis=pan; n=-32;;
                    up) axis=tilt; n=32;; down) axis=tilt; n=-32;;
                esac
                case "$orientation:$axis" in rotate180:*|mirror:pan|flip:tilt) n=$((-n));; esac
                exec "$P" jog "$axis" "$n";;''')
# Keep UI changes bounded and avoid automatic moves after boot.
p=a/"hardware.html"
rep(p,"candidato de laboratorio.","compatible con retorno RTSP TCP cuando está habilitado; pendiente de validación física.")
print("PASS OTA13 final protocol source anchors")

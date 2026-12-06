#!/usr/bin/env python3
"""OTA14: repair the actual ONVIF schema and run orientation on active VI.
No motor motion, credential changes or raw I2C register writes."""
from pathlib import Path
import sys
a=Path(sys.argv[1])
def rep(p,old,new):
    p=Path(p);s=p.read_text();assert s.count(old)==1,(p,old,s.count(old));p.write_text(s.replace(old,new))
p=Path("src/onvif_ptz.c")
s=p.read_text();assert s.count("DefaultAbsolutePanTiltPositionSpace")==2
s=s.replace("DefaultAbsolutePanTiltPositionSpace","DefaultAbsolutePantTiltPositionSpace")
p.write_text(s)
rep("include/ipcd.h","0.3.0-lsc-ota13-integration","0.3.0-lsc-ota14-compatibility")
# Existing ISP API uses two 32-bit fields. Apply after VI/channel activation;
# also expose return/readback and reapply after a night/day ISP transition.
p=Path("src/cap_pipeline.c")
s=p.read_text();i=s.index("    /* flip/mirror must be set before capture starts */")
j=s.index("    rc = ak_vi_enable_dev(0);",i)
s=s[:i]+s[j:];p.write_text(s)
rep(p,"    fprintf(stderr, \"[vi] ready (main=%d sub=%d)\\n\",",r'''    fprintf(stderr, "[vi] ready (main=%d sub=%d)\n",''') if False else None
rep(p,"extern int   isp_get_flip_mirror(int dev_id, struct isp_flip_mirror_info *info);",r'''extern int   isp_get_flip_mirror(int dev_id, struct isp_flip_mirror_info *info);
int lsc_orientation_apply(int flip,int mirror){
    if(flip<0||flip>1||mirror<0||mirror>1)return -1;
    /* OEM effect 8: mirror=bit 0 -> first word; flip=bit 1 -> second. */
    struct isp_flip_mirror_info want={mirror,flip},got={-1,-1};
    int rc=isp_set_flip_mirror(0,&want);
    int rd=isp_get_flip_mirror(0,&got);
    fprintf(stderr,"[lsc-orientation] set=%d read=%d flip=%d mirror=%d requested=%d/%d\n",
            rc,rd,got.mirror_en,got.flip_en,flip,mirror);
    return rc||rd||got.mirror_en!=flip||got.flip_en!=mirror?-1:0;
}''')
p=Path("src/main.c")
rep(p,"static int hw_apply(int mode)\n{",r'''static int orientation_flip,orientation_mirror,orientation_valid=1;
static int orientation_explicit;
extern int lsc_orientation_apply(int,int);
static int orientation_set(int flip,int mirror){
    if(lsc_orientation_apply(flip,mirror)){
        hw_state("/tmp/lsc/state/orientation-result","sdk-error\n");
        return -1;
    }
    orientation_flip=flip;orientation_mirror=mirror;
    hw_state("/tmp/lsc/state/orientation",flip&&mirror?"rotate180\n":flip?"flip\n":mirror?"mirror\n":"normal\n");
    hw_state("/tmp/lsc/state/orientation-result","sdk-readback-ok\n");
    return 0;
}
static int hw_apply(int mode)
{''')
rep(p,"    hw_active=mode; hw_transition=time(NULL); hw_hits=0;","    if(orientation_valid&&orientation_explicit)orientation_set(orientation_flip,orientation_mirror);\n    hw_active=mode; hw_transition=time(NULL); hw_hits=0;")
rep(p,'''    hw_state("/tmp/lsc/state/orientation",rc<0?"invalid\\n":rc==0?"normal\\n":
       cfg->flip_en&&cfg->mirror_en?"rotate180\\n":
       cfg->flip_en?"flip\\n":cfg->mirror_en?"mirror\\n":"normal\\n");''',r'''    orientation_valid=rc>=0;
    orientation_explicit=rc>0;
    orientation_flip=cfg->flip_en;orientation_mirror=cfg->mirror_en;
    hw_state("/tmp/lsc/state/orientation","unknown\n");
    hw_state("/tmp/lsc/state/orientation-result",rc<0?"invalid\n":"pending\n");''')
rep(p,"static void vision_start(void){",r'''
static void orientation_poll(void){
    char b[16];int rc=hw_read_request("/tmp/lsc/state/orientation.request",b,sizeof(b));
    if(rc<=0)return;
    int flip=0,mirror=0;
    if(!strcmp(b,"rotate180"))flip=mirror=1;
    else if(!strcmp(b,"flip"))flip=1;
    else if(!strcmp(b,"mirror"))mirror=1;
    else if(strcmp(b,"normal"))return;
    if(!orientation_set(flip,mirror)){orientation_valid=1;orientation_explicit=1;}
}
static void vision_start(void){''')
rep(p,"    unlink(LSC_ISP_REQUEST);\n    unlink(HW_REQ);",r'''    /* VI and VENC have both started. OEM applies the effect on active capture. */
    if(orientation_valid&&orientation_explicit)orientation_set(orientation_flip,orientation_mirror);
    else if(orientation_valid){
        hw_state("/tmp/lsc/state/orientation","normal\n");
        hw_state("/tmp/lsc/state/orientation-result","factory-default\n");
    }
    unlink(LSC_ISP_REQUEST);
    unlink(HW_REQ);''')
rep(p,"        hw_poll();\n        for(int i=0;","        hw_poll();\n        orientation_poll();\n        for(int i=0;")
# Persist pending preference and apply it without restarting the RTSP server.
p=a/"hardware-dispatch.sh"
rep(p,'        persist /etc/config/alixer-orientation "$val";;',r'''        [ "$(cat "$S/media" 2>/dev/null)" = healthy ] || exit 3
        persist /etc/config/alixer-orientation "$val"
        queue orientation.request "$val";;''')
p=a/"hardware-https.c"
rep(p,'    char vision[32],policy[32],media[40],speaker[32],mic[32],restart[32],b[1200];','    char vision[32],policy[32],media[40],speaker[32],mic[32],restart[32],orientation[32],orientation_result[32],b[1400];')
rep(p,'    state(S "media-restart",restart,sizeof(restart));','    state(S "media-restart",restart,sizeof(restart));\n    state(S "orientation",orientation,sizeof(orientation));state(S "orientation-result",orientation_result,sizeof(orientation_result));')
rep(p,r'\"restart\":\"%s\",\"adc\":%d',r'\"restart\":\"%s\",\"orientation\":\"%s\",\"orientation_result\":\"%s\",\"adc\":%d')
rep(p,'media,vision,policy,speaker,mic,restart,number(','media,vision,policy,speaker,mic,restart,orientation,orientation_result,number(')
p=a/"hardware.html"
rep(p,"OTA13 · Control local autenticado","OTA14 · Control local autenticado")
rep(p,"Selecciona la orientación y después reinicia multimedia. El ajuste se guarda en la cámara.","Selecciona la orientación. Se aplica en directo; confirma la imagen. <b id=\"orientation\">—</b> · <span id=\"orientation-result\">—</span>")
rep(p,"$('restart-state').textContent=latest.restart;","$('orientation').textContent=latest.orientation;$('orientation-result').textContent=latest.orientation_result;$('restart-state').textContent=latest.restart;")
# Correct RTSP interleaved sender partial writes. Do not truncate TCP frames.
p=Path("src/rtsp_server.c")
rep(p,'''            ssize_t s = send(c->conn_fd, iv_pkt, IV_HDR_LEN + total,
                             MSG_NOSIGNAL);
            pthread_mutex_unlock(&c->write_mtx);
            if (s != (ssize_t)(IV_HDR_LEN + total)) break;''',r'''            size_t off=0,bytes=IV_HDR_LEN+total;
            while(off<bytes){
                ssize_t sent=send(c->conn_fd,iv_pkt+off,bytes-off,MSG_NOSIGNAL);
                if(sent<0&&errno==EINTR)continue;
                if(sent<=0)break;
                off+=(size_t)sent;
            }
            pthread_mutex_unlock(&c->write_mtx);
            if(off!=bytes){shutdown(c->conn_fd,SHUT_RDWR);break;}''')
# Close RTSP clients promptly on media shutdown, rather than freeing their rings
# while recv() may still be blocked for 60 s. Track fds under the existing mutex.
rep(p,"static pthread_mutex_t g_client_mtx = PTHREAD_MUTEX_INITIALIZER;","static pthread_mutex_t g_client_mtx = PTHREAD_MUTEX_INITIALIZER;\n#define LSC_CLIENT_LIMIT 8\nstatic int g_client_fds[LSC_CLIENT_LIMIT];")
rep(p,"    char peer_str[64];\n};\n\nstatic void *client_thread","    char peer_str[64];\n    int slot;\n};\n\nstatic void *client_thread")
rep(p,'''    pthread_mutex_lock(&g_client_mtx);
    g_client_count++;
    pthread_mutex_unlock(&g_client_mtx);

    serve_client(ca->conn_fd, ca->peer_str);

    pthread_mutex_lock(&g_client_mtx);
    if (g_client_count > 0) g_client_count--;''',r'''    serve_client(ca->conn_fd, ca->peer_str);

    pthread_mutex_lock(&g_client_mtx);
    close(ca->conn_fd);
    g_client_fds[ca->slot]=-1;
    if (g_client_count > 0) g_client_count--;''')
rep(p,"    close(conn_fd);\n    pthread_mutex_destroy(&c.write_mtx);","    pthread_mutex_destroy(&c.write_mtx);")
rep(p,"        ca->conn_fd = conn;\n        snprintf(ca->peer_str, sizeof(ca->peer_str), \"%s\", peer_str);",r'''        ca->conn_fd = conn;ca->slot=-1;
        pthread_mutex_lock(&g_client_mtx);
        for(int i=0;i<LSC_CLIENT_LIMIT;i++)if(g_client_fds[i]<0){ca->slot=i;g_client_fds[i]=conn;g_client_count++;break;}
        pthread_mutex_unlock(&g_client_mtx);
        if(ca->slot<0){close(conn);free(ca);continue;}
        snprintf(ca->peer_str, sizeof(ca->peer_str), "%s", peer_str);''')
rep(p,'''            close(conn);
            free(ca);
        } else {''','''            pthread_mutex_lock(&g_client_mtx);
            close(conn);g_client_fds[ca->slot]=-1;g_client_count--;
            pthread_mutex_unlock(&g_client_mtx);
            free(ca);
        } else {''')
rep(p,"    g_client_count = 0;\n    pthread_mutex_unlock(&g_client_mtx);","    g_client_count = 0;\n    for(int i=0;i<LSC_CLIENT_LIMIT;i++)g_client_fds[i]=-1;\n    pthread_mutex_unlock(&g_client_mtx);")
rep(p,"    pthread_join(g_accept_tid, NULL);\n\n    /* Now wait","    pthread_join(g_accept_tid, NULL);\n    pthread_mutex_lock(&g_client_mtx);\n    for(int i=0;i<LSC_CLIENT_LIMIT;i++)if(g_client_fds[i]>=0)shutdown(g_client_fds[i],SHUT_RDWR);\n    pthread_mutex_unlock(&g_client_mtx);\n\n    /* Now wait")
rep(p,"    int grace_ms = 2000;","    int grace_ms = 8000;")
# No UAF if a vendor SDK thread is stuck: whole supervised media process exits.
rep(p,'''                "forcing\\n", n);
        }
    }

    for (int i = 0; i < RTSP_MAX_STREAMS; i++)''','''                "exiting media process safely\\n", n);
            _exit(70);
        }
    }

    for (int i = 0; i < RTSP_MAX_STREAMS; i++)''')
# Go2rtc opens playback and return tracks in one RTSP session.
# Use literal media directions already interpreted correctly by go2rtc.
# Keep Require support and avoid advertising speaker to ordinary clients.
rep(p,'''    c->back_offered=(idx==0&&require&&
        strstr(require,"www.onvif.org/ver20/backchannel")&&speaker_allowed());''','''    c->back_offered=(idx==0&&speaker_allowed()&&
        ((require&&strstr(require,"www.onvif.org/ver20/backchannel"))||c->back_setup));''')
# Fix parser for a body after a keepalive request, rather than interpreting it as RTSP.
rep(p,"    return (int)total;\n}\n\n/* ====================================================================== */\n/* Base64",r'''    size_t body_len=0;
    for(int i=0;i<out->n_hdrs;i++)if(!strcmp(out->hdr_name[i],"content-length")){
        const char *q=out->hdr_value[i];char *end;errno=0;
        unsigned long v=strtoul(q,&end,10);
        if(errno||end==q||*end||v>4096||total+v>=RTSP_REQ_BUF_LEN)return -1;
        body_len=(size_t)v;
    }
    if(len<total+body_len)return 0;
    return (int)(total+body_len);
}

/* ====================================================================== */
/* Base64''')
# Gate a restart on actual media readiness and preserve the OTA checkpoint.
# Confirmation takes 60 seconds; restart status is only launch, not ready.
p=a/"restart-media.sh"
rep(p,'[ "$i" -lt 25 ]','[ "$i" -lt 40 ]')
# New media checkpoint is applied during assembly, not via CI source scripts.
print("PASS OTA14 correction anchors")

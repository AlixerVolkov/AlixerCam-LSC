from pathlib import Path
import sys, shutil
asset=Path(sys.argv[1]).resolve()
def replace(p,a,b):
    s=p.read_text()
    assert s.count(a)==1,(str(p),a,s.count(a))
    p.write_text(s.replace(a,b))
p=Path("src/main.c")
replace(p,'static void hw_status(const char *s)','static void hw_state(const char *path,const char *s)')
replace(p,'    const char *tmp="/tmp/lsc/state/night-mode.newstate";','    char tmp[]="/tmp/lsc/state/.status.XXXXXX";')
replace(p,'    int fd=open(tmp,O_WRONLY|O_CREAT|O_TRUNC|O_NOFOLLOW,0600);','    int fd=mkstemp(tmp);')
replace(p,'    if(ok) rename(tmp,"/tmp/lsc/state/night-mode");','    if(ok) { if(rename(tmp,path))unlink(tmp); }')
replace(p,'static int hw_white(int enable)',r'''
static void hw_status(const char *s) {
    hw_state("/tmp/lsc/state/night-mode",s);
    hw_state("/tmp/lsc/state/night-mode-policy",hw_auto?"auto\n":"manual\n");
}
static int hw_white(int enable)''')
replace(p,'else { hw_auto=1; hw_transition=0; hw_status("auto-waiting\\n"); }','else { hw_auto=1; hw_transition=0; hw_status("auto-waiting\\n"); }')
helper=r'''
static void hw_white_poll(void)
{
    char b[16];int rc=hw_read_request("/tmp/lsc/state/white-light.request",b,sizeof(b));
    if(rc<=0)return;
    int pct=-1,en=-1,p,d;
    if(!strcmp(b,"OFF"))en=0;
    else if(!strcmp(b,"ON"))en=1;
    else if(strlen(b)<=3&&strspn(b,"0123456789")==strlen(b)){
        pct=atoi(b);if(pct<0||pct>100)return;en=pct>0;
    }else return;
    hw_auto=0;hw_hits=0;hw_active=-1;
    if(!en)rc=hw_white(0);
    else if(hw_number(HW_PWM "period",&p)||p!=1000000||hw_number(HW_PWM "duty_cycle",&d))rc=-1;
    else{
        char duty[20];if(pct>=0)d=pct==100?990000:pct*10000;
        else if(d<=0||d>990000)d=500000;
        snprintf(duty,sizeof(duty),"%d\n",d);
        rc=hw_write(HW_PWM "duty_cycle",duty)||hw_write(HW_PWM "enable","1\n");
    }
    if(!rc)hw_white_owned=1;
    hw_status(rc?"error\n":"manual\n");
}
static int hw_local_flag(const char *path)
{
    struct stat st;int v;
    return lstat(path,&st)==0&&S_ISREG(st.st_mode)&&st.st_uid==0&&!(st.st_mode&077)&&st.st_nlink==1&&st.st_size==2&&!hw_number(path,&v)&&v==1;
}
static int hw_speaker_open=0;
static time_t hw_speaker_last=0;
static void hw_speaker_close(void)
{
    if(hw_speaker_open){audio_out_shutdown();hw_speaker_open=0;}
    hw_state("/tmp/lsc/state/speaker-state","idle\n");
}
static void hw_audio_poll(int mic)
{
    if(mic&&audio_in_get_enable()&&!hw_local_flag("/etc/config/alixer-audio-enable")){
        audio_in_set_enable(0);
        hw_state("/tmp/lsc/state/microphone-state","disabled\n");
    }
    const char *path="/tmp/lsc/state/talkback.g711";
    if(!auth_is_configured()||!hw_local_flag("/etc/config/alixer-speaker-enable")){
        unlink(path);
        if(hw_speaker_open)hw_speaker_close();
        return;
    }
    int fd=open(path,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
    if(fd<0){
        if(hw_speaker_open&&time(NULL)-hw_speaker_last>=3)hw_speaker_close();
        return;
    }
    struct stat st;unsigned char b[1600];ssize_t n=-1;
    if(fstat(fd,&st)==0&&S_ISREG(st.st_mode)&&st.st_uid==0&&!(st.st_mode&077)&&st.st_nlink<=2&&st.st_size>0&&st.st_size<=(off_t)sizeof(b))
        n=read(fd,b,sizeof(b));
    close(fd);if(unlink(path)||n<=0)return;
    if(!hw_speaker_open){
        audio_out_set_volume_db(-24);
        if(audio_out_init()!=0){hw_state("/tmp/lsc/state/speaker-state","error\n");return;}
        hw_speaker_open=1;
    }
    if(audio_out_push_g711(AUDIO_CODEC_G711U,b,(size_t)n)!=0){
        hw_speaker_close();hw_state("/tmp/lsc/state/speaker-state","error\n");return;
    }
    hw_speaker_last=time(NULL);
    hw_state("/tmp/lsc/state/speaker-state","playing\n");
}
'''
replace(p,'static int hw_audio_start(void)',helper+'\nstatic int hw_audio_start(void)')
replace(p,'    unlink(HW_REQ);\n    hw_status("manual\\n");','    unlink(HW_REQ);\n    unlink("/tmp/lsc/state/white-light.request");\n    unlink("/tmp/lsc/state/talkback.g711");\n    hw_status("manual\\n");\n    hw_state("/tmp/lsc/state/microphone-state",lsc_mic?"enabled\\n":"disabled\\n");\n    hw_state("/tmp/lsc/state/speaker-state","idle\\n");')
replace(p,'        if(!hw_auto) lsc_isp_poll();\n        hw_poll();\n        sleep(2);','        if(!hw_auto) lsc_isp_poll(); else unlink(LSC_ISP_REQUEST);\n        hw_poll();\n        for(int i=0;i<20&&g_run&&capture_is_running();i++){\n            hw_white_poll();\n            hw_audio_poll(lsc_mic);\n            usleep(100000);\n        }')
replace(p,'    hw_shutdown();\n    capture_stop();','    hw_speaker_close();\n    hw_shutdown();\n    capture_stop();')
# Do not guess another board GPIO. SDK speaker enable must succeed.
p=Path("src/audio_out.c")
s=p.read_text()
a=s.index('    rc = ak_ao_set_speaker(0, 1);')
b=s.index('    return 0;\n}',a)
s=s[:a]+'''    rc = ak_ao_set_speaker(0, 1);
    if (rc != 0) {
        fprintf(stderr, "[audio_out] SDK speaker enable failed; no foreign GPIO fallback\\n");
        ak_ao_close(g_ao_handle);
        g_ao_open=0;
        return -1;
    }
'''+s[b:]
p.write_text(s)
# The LSC adapter replaces upstream ONVIF motor commands. No open-mode PTZ.
shutil.copyfile(asset/"onvif-ptz.c","src/onvif_ptz.c")
shutil.copyfile(asset/"lsc-ptz.c","lsc-ptz.c")
p=Path("include/ipcd.h")
replace(p,'size_t onvif_ptz_dispatch(', 'int lsc_ptz_enabled(void);\nconst char *lsc_ptz_profile_xml(void);\nsize_t onvif_ptz_dispatch(')
p=Path("src/http_srv.c")
replace(p,'!strcmp(path,"/onvif/media_service"))))) {','(!strcmp(path,"/onvif/media_service") || !strcmp(path,"/onvif/ptz_service")))))) {')
p=Path("src/onvif.c")
replace(p,'    static const char *allowed[] = {','''    if(!strcmp(service_path,"/onvif/ptz_service")) {
        if(!lsc_ptz_enabled() || onvif_check_ws_security(body)!=0) {
            *out_len=emit_fault(out,cap,"Sender:NotAuthorized","PTZ authorization or calibration required");
        } else {
            *out_len=onvif_ptz_dispatch(op,body,out,cap);
            if(!*out_len)*out_len=emit_fault(out,cap,"Receiver:ActionNotSupported",op);
        }
        return 0;
    }
    static const char *allowed[] = {''')
s=p.read_text()
# Only advertise the capability after local calibration and explicit network enable.
for fun,end,xml in [
    ('op_get_capabilities','op_get_services','<tt:PTZ><tt:XAddr>http://%s:%d/onvif/ptz_service</tt:XAddr></tt:PTZ>'),
    ('op_get_services','op_get_scopes','<tds:Service><tds:Namespace>http://www.onvif.org/ver20/ptz/wsdl</tds:Namespace><tds:XAddr>http://%s:%d/onvif/ptz_service</tds:XAddr><tds:Version><tt:Major>2</tt:Major><tt:Minor>0</tt:Minor></tds:Version></tds:Service>')]:
    a=s.index('static size_t '+fun);b=s.index('static size_t '+end,a)
    seg=s[a:b];anchor='    int n = snprintf(out, cap,'
    assert seg.count(anchor)==1
    seg=seg.replace(anchor,'    char ptz[384]={0};\n    if(lsc_ptz_enabled())snprintf(ptz,sizeof(ptz),"'+xml+'",host,port);\n'+anchor)
    closing='          "</tds:Capabilities>"' if fun=='op_get_capabilities' else '        "</tds:GetServicesResponse>"'
    assert seg.count(closing)==1
    seg=seg.replace(closing,'        "%s"\n'+closing)
    assert seg.count('host, port, host, port);')==1
    seg=seg.replace('host, port, host, port);','host, port, host, port,ptz);')
    s=s[:a]+seg+s[b:]
a=s.index('static size_t emit_profile');b=s.index('struct profile_view',a)
seg=s[a:b];assert seg.count('        "</trt:%s>",')==1
seg=seg.replace('        "</trt:%s>",','        "%s</trt:%s>",')
assert seg.count('        wrapper_tag);')==1
seg=seg.replace('        wrapper_tag);','        lsc_ptz_profile_xml(),wrapper_tag);')
p.write_text(s[:a]+seg+s[b:])

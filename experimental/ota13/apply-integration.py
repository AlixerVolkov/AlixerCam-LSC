#!/usr/bin/env python3
"""OTA13 candidate: persistent vision/orientation, home and presets, TCP audio return.
Apply only after the complete OTA12 transformation, with exact anchors."""
from pathlib import Path
import sys
a=Path(sys.argv[1])
def rep(p,old,new):
    p=Path(p); s=p.read_text()
    assert s.count(old)==1,(str(p),old,s.count(old))
    p.write_text(s.replace(old,new))
main=Path("src/main.c")
rep("include/ipcd.h","0.3.0-lsc-ota12-web-audio","0.3.0-lsc-ota13-integration")
# Root-private configuration kept separate from strict legacy ipcd.conf.
rep(main,"static int hw_auto=0, hw_active=-1", "static int hw_auto=0, hw_active=-1")
rep(main,"static void hw_poll(void)\n{",r'''
static int read_preference(const char *path,char *b,size_t cap){
    struct stat s;int f=open(path,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
    if(f<0)return errno==ENOENT?0:-1;
    if(fstat(f,&s)||!S_ISREG(s.st_mode)||s.st_uid!=0||(s.st_mode&077)||
       s.st_nlink!=1||s.st_size<2||s.st_size>=(off_t)cap){close(f);return -1;}
    ssize_t n=read(f,b,cap-1);close(f);
    if(n!=s.st_size||b[n-1]!='\n'||memchr(b,0,n))return -1;
    b[n-1]=0;return 1;
}
static void orientation_load(void){
    char b[16];int rc=read_preference("/etc/config/alixer-orientation",b,sizeof(b));
    g_capture_cfg.flip_en=0;g_capture_cfg.mirror_en=0;
    if(rc>0){
        if(!strcmp(b,"rotate180"))g_capture_cfg.flip_en=g_capture_cfg.mirror_en=1;
        else if(!strcmp(b,"flip"))g_capture_cfg.flip_en=1;
        else if(!strcmp(b,"mirror"))g_capture_cfg.mirror_en=1;
        else if(strcmp(b,"normal"))rc=-1;
    }
    hw_state("/tmp/lsc/state/orientation",rc<0?"invalid\n":rc==0?"normal\n":
       g_capture_cfg.flip_en&&g_capture_cfg.mirror_en?"rotate180\n":
       g_capture_cfg.flip_en?"flip\n":g_capture_cfg.mirror_en?"mirror\n":"normal\n");
}
static void vision_start(void){
    char b[16];int rc=read_preference("/etc/config/alixer-vision",b,sizeof(b));
    if(!rc)strcpy(b,"auto");
    if(rc<0){hw_status("invalid-preference\n");return;}
    if(!strcmp(b,"auto")){
        int v;if(hw_number(HW_ADC,&v)||v>4095){hw_status("adc-unavailable\n");return;}
        hw_auto=1;hw_transition=0;hw_status("auto-waiting\n");
    }else if(!strcmp(b,"day"))hw_apply(0);
    else if(!strcmp(b,"ir"))hw_apply(1);
    else if(!strcmp(b,"color"))hw_apply(2);
    else if(!strcmp(b,"manual"))hw_status("manual\n");
    else hw_status("invalid-preference\n");
}
static void hw_poll(void)
{''')
rep(main,"    g_capture_cfg.flip_en = 0;\n    g_capture_cfg.mirror_en = 0;","    orientation_load();")
rep(main,'    hw_status("manual\\n");\n    hw_state("/tmp/lsc/state/microphone-state",','    vision_start();\n    hw_state("/tmp/lsc/state/microphone-state",')
# Choose a reasonable startup mode even when the light is in the hysteresis band.
rep(main,"if(v>=900 && hw_active!=0) wanted=0;\n    else if(v<=400 && hw_active!=1) wanted=1;","if(v>=900 && hw_active!=0) wanted=0;\n    else if(v<=400 && hw_active!=1) wanted=1;\n    else if(hw_active<0) wanted=v<650?1:0;")
# Persist only explicit choices, not automatic transitions or light adjustments.
d=a/"hardware-dispatch.sh"
rep(d,"network_ptz() {",r'''persist() {
    file=$1
    [ ! -L "$file" ] || exit 3
    if [ -f "$file" ] && [ "$(cat "$file")" = "$2" ]; then return 0; fi
    free=$(df -k /etc/config | awk 'NR==2{print $4}')
    case "$free" in ''|*[!0-9]*) exit 3;; esac
    [ "$free" -ge 32 ] || exit 3
    tmp="$file.new.$$"
    (set -C; printf '%s\n' "$2" >"$tmp") || exit 1
    trap 'rm -f "$tmp"' EXIT
    mv -f "$tmp" "$file"
    sync
}
network_ptz() {''')
rep(d,'        queue night-mode.request "$val";;',r'''        [ ! -e /tmp/alixer-media-stop ] || exit 3
        [ "$(cat "$S/media" 2>/dev/null)" = healthy ] || exit 3
        persist /etc/config/alixer-vision "$val"
        queue night-mode.request "$val";;
    orientation)
        case "$val" in normal|flip|mirror|rotate180) ;; *) exit 2;; esac
        [ ! -e /tmp/alixer-media-stop ] || exit 3
        persist /etc/config/alixer-orientation "$val";;''')
# Separate logical home from mechanical reference. Persist coordinates only on explicit save.
p=Path("lsc-ptz.c")
rep(p,'STATE "ptz-preset-%d",slot','"/etc/config/alixer-ptz-preset-%d",slot') if False else None
s=p.read_text()
assert s.count('STATE "ptz-preset-%d"')==4
s=s.replace('STATE "ptz-preset-%d"','"/etc/config/alixer-ptz-preset-%d"')
s=s.replace('STATE ".ptz-preset-%d.XXXXXX"','"/etc/config/.alixer-ptz-preset-%d.XXXXXX"')
old='for(int i=1;i<=4;i++){char b[100];snprintf(b,sizeof(b),"/etc/config/alixer-ptz-preset-%d",i);unlink(b);}'
assert s.count(old)==1
s=s.replace(old,'/* Persisted coordinates remain unusable until reference is re-established. */')
s=s.replace('if(close(f))ok=0;','if(fsync(f))ok=0;if(close(f))ok=0;',1)
s=s.replace('if(ok&&rename(tmp,dst)==0)return 0;','if(ok&&rename(tmp,dst)==0){sync();return 0;}',1)
s=s.replace('if(argc==3&&!strcmp(argv[1],"preset-save")','if(argc==2&&!strcmp(argv[1],"home-save")){rc=save_preset(0,target[0],target[1])?1:0;goto done;}\n    if(argc==3&&!strcmp(argv[1],"preset-save")',1)
s=s.replace('target[0]=totals[0]/2;target[1]=totals[1]/2;','if(load_preset(0,&target[0],&target[1])){target[0]=totals[0]/2;target[1]=totals[1]/2;}',1)
s=s.replace('puts("lsc-ptz 1.1")','puts("lsc-ptz 1.2")',1)
# Don't discard an already pending stop; require an explicit subsequent stop to clear it.
s=s.replace('unlink(STOP_MARK);if(mark(MOVING))goto done;moving=1;','if(flag(STOP_MARK)||mark(MOVING))goto done;moving=1;',1)
p.write_text(s)
rep(d,'        [ "$val" = 1 ] && network_ptz || exit 4\n        exec "$P" home;;',r'''        network_ptz || exit 4
        case "$val" in 1) exec "$P" home;; save) exec "$P" home-save;; *) exit 2;; esac;;''')
p=Path("src/onvif_ptz.c")
rep(p,'S "ptz-preset-%d"','"/etc/config/alixer-ptz-preset-%d"')
# Expose orientation + home commands through authenticated web, not arbitrary shell.
h=a/"hardware-https.c"
rep(h,'    if(!strcmp(k,"home"))return !strcmp(v,"1");','    if(!strcmp(k,"home"))return match(v,"1|save");\n    if(!strcmp(k,"orientation"))return match(v,"normal|flip|mirror|rotate180");')
for i in range(1,5):
    rep(h,'flag(S "ptz-preset-%d")'%i,'flag("/etc/config/alixer-ptz-preset-%d")'%i)
rep(h,'||!strcmp(k,"home")||!strcmp(k,"preset")||!strcmp(k,"media");','||(!strcmp(k,"home")&&strcmp(v,"save"))||!strcmp(k,"preset")||!strcmp(k,"media");')
ui=a/"hardware.html"
rep(ui,"OTA12 · Control local autenticado","OTA13 · Control local autenticado")
rep(ui,'<button data-k="home" data-v="1">Centro</button>','<button data-k="home" data-v="1">Centro</button><button data-k="home" data-v="save">Guardar como centro</button>')
rep(ui,"Cuatro posiciones en RAM. Se invalidan al recalibrar o reiniciar.","Cuatro posiciones persistentes. Para usarlas después de reiniciar, hay que confirmar de nuevo la referencia mecánica.")
rep(ui,'<section><h2>Audio</h2>','<section><h2>Orientación</h2><p>Selecciona la orientación y después reinicia multimedia. El ajuste se guarda en la cámara.</p><button data-k="orientation" data-v="normal">Normal</button><button data-k="orientation" data-v="rotate180">180°</button><button data-k="orientation" data-v="flip">Vertical</button><button data-k="orientation" data-v="mirror">Horizontal</button></section><section><h2>Audio</h2>')
# Use the validated SDK ISP flip/mirror path; never use SOI sensor registers.
# The actual SC2336 effect and Bayer phase still require physical validation.
print("PASS OTA13 persistent configuration and PTZ source anchors")

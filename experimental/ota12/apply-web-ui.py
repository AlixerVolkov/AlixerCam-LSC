from pathlib import Path
import sys,shutil
src=Path(sys.argv[1]).resolve();a=Path(sys.argv[2]).resolve()
def change(p,x,y):
    s=p.read_text();assert s.count(x)==1,(str(p),x,s.count(x));p.write_text(s.replace(x,y))
p=a/"hardware-https.c"
change(p,'#define MIC_FLAG "/etc/config/alixer-audio-enable"\n#endif','#define MIC_FLAG "/etc/config/alixer-audio-enable"\n#endif\n#ifndef SPEAKER_FLAG\n#define SPEAKER_FLAG "/etc/config/alixer-speaker-enable"\n#endif')
s=p.read_text().replace('flag("/etc/config/alixer-audio-enable")','flag(MIC_FLAG)').replace('flag("/etc/config/alixer-speaker-enable")','flag(SPEAKER_FLAG)')
p.write_text(s)
change(p,'    char vision[32],policy[32],media[40],speaker[32],mic[32],b[1024];','    char vision[32],policy[32],media[40],speaker[32],mic[32],restart[32],b[1200];\n    state(S "media-restart",restart,sizeof(restart));')
change(p,r'\"microphone\":\"%s\",\"adc\":%d',r'\"microphone\":\"%s\",\"restart\":\"%s\",\"adc\":%d')
change(p,'      media,vision,policy,speaker,mic,number(','      media,vision,policy,speaker,mic,restart,number(')
change(p,'    if(!strcmp(k,"audio"))return match(v,"mic-on|mic-off|speaker-on|speaker-off|tone");','    if(!strcmp(k,"audio"))return match(v,"mic-on|mic-off|speaker-on|speaker-off|tone");\n    if(!strcmp(k,"media"))return !strcmp(v,"restart");')
change(p,'int slow=!strcmp(k,"ptz")||!strcmp(k,"home")||!strcmp(k,"preset");','int slow=!strcmp(k,"ptz")||!strcmp(k,"home")||!strcmp(k,"preset")||!strcmp(k,"media");')
change(p,'    if(access("/tmp/alixer-media-stop",F_OK)==0)return msg(s,"503 Service Unavailable","Maintenance active\\n");','    if(access("/tmp/alixer-ota-stage",F_OK)==0 || (strcmp(k,"media") && access("/tmp/alixer-media-stop",F_OK)==0))return msg(s,"503 Service Unavailable","Maintenance active\\n");')
# Add real status confirmation for short PWM commands by observing the current media owner.
change(p,'    return dispatch(k,v)?msg(s,"503 Service Unavailable","Dispatcher rejected command; check media state\\n"):msg(s,"202 Accepted","Command submitted; verify live state\\n");',r'''
    if(dispatch(k,v))return msg(s,"503 Service Unavailable","Dispatcher rejected command; check media state\n");
    if(!strcmp(k,"white_light")||!strcmp(k,"white_light/brightness")){
        int wanted=!strcmp(k,"white_light")?(!strcmp(v,"ON")):(atoi(v)>0);
        int wanted_duty=!strcmp(k,"white_light/brightness")?(atoi(v)==100?990000:atoi(v)*10000):-1;
        for(int i=0;i<15;i++){
            int en=number("/sys/class/pwm/pwmchip0/pwm0/enable",1);
            int duty=number("/sys/class/pwm/pwmchip0/pwm0/duty_cycle",1000000);
            if(en==wanted&&(!wanted||wanted_duty<0||duty==wanted_duty))
                return msg(s,"200 OK","White light state confirmed\n");
            usleep(100000);
        }
        /* The command was queued but we cannot claim hardware readback. */
        return msg(s,"202 Accepted","White light requested; readback not yet confirmed\n");
    }
    return msg(s,"202 Accepted","Command submitted; verify live state\n");''')
# Stop listening automatically, report actual camera capture state rather than stale capture.
p=Path("src/main.c")
change(p,'    if(web_mic)audio_in_release();','    if(web_mic){audio_in_release();hw_state("/tmp/lsc/state/microphone-state",audio_in_get_enable()?"enabled\\n":"disabled\\n");}')
change(p,'static time_t web_until;','static time_t web_until,web_progress;')
change(p,'web_mic=1;web_cursor=UINT64_MAX;web_used=0;}','web_mic=1;web_cursor=UINT64_MAX;web_used=0;web_progress=now;}')
change(p,'        if(audio_in_read_frame(b,&n,&web_cursor))break;\n        size_t off=0;','        if(audio_in_read_frame(b,&n,&web_cursor))break;\n        web_progress=now;size_t off=0;')
change(p,'    }\n}\nstatic void hw_audio_poll(int mic)','    }\n    if(web_mic&&now-web_progress>=4){web_close();hw_state("/tmp/lsc/state/microphone-state","capture-error\\n");}\n}\nstatic void hw_audio_poll(int mic)')
# Avoid reading secrets on stderr and retain useful error lines through log rotation.
p=a/"media-supervisor.sh"
change(p,'        printf \'%s\\n\' "$line" >>"$log"','''        printf '%s\\n' "$line" >>"$log"
        case "$line" in
            "[audio_in]"*|"[audio_out]"*|"[lsc-audio]"*|"[lsc-vision]"*)
                printf '%s\\n' "$line" >>"$run/logs/hardware-audio.log"
                size_audio=$(wc -c <"$run/logs/hardware-audio.log")
                if [ "$size_audio" -ge 32768 ]; then mv -f "$run/logs/hardware-audio.log" "$run/logs/hardware-audio.log.1"; fi;;
        esac''')
p=a/"hardware-dispatch.sh"
change(p,'    audio)\n','    media)\n        [ "$val" = restart ] || exit 2\n        exec /bin/sh /usr/local/lsc/scripts/restart-media.sh;;\n    audio)\n')
shutil.copyfile(src/"restart-media.sh",a/"restart-media.sh")
# Browser: same-origin control, explicit listen lease, queued tone and real errors.
p=a/"hardware.html"
change(p,'OTA10 · Control local autenticado','OTA12 · Control local autenticado')
change(p,'<p>La activación del micrófono requiere reiniciar el proceso multimedia o la cámara; desconexión de clientes antiguos al cambiar SDP.</p>','<p>El micrófono se activa sin reiniciar. Los clientes RTSP anteriores deben reconectar para recibir la nueva pista de audio.</p><button id="listen">Escuchar cámara</button><button id="listen-stop" class="stop" disabled>Dejar de escuchar</button><small id="listen-state">Escucha detenida.</small>')
change(p,'<b id="media">—</b>','<b id="media">—</b>')
change(p,'<p>Vídeo RTSP principal y secundario, ONVIF y JPEG. El portal de recuperación es independiente.</p>','<p>Vídeo RTSP principal y secundario, ONVIF y JPEG. El portal de recuperación es independiente.</p><button id="restart">Reiniciar multimedia</button><p>Reinicio del servicio: <b id="restart-state">—</b></p>')
change(p,"let latest={},talking=false,ctx=null,stream=null,node=null,sink=null,pending=false;","let latest={},talking=false,ctx=null,stream=null,node=null,sink=null,pending=false,listening=false,listenCtx=null,listenSeq=0,listenNext=0,listenGeneration=0;")
change(p,"async function cmd(k,v){try{const r=await fetch('/api/control',{method:'POST',headers:{'Content-Type':'text/plain','X-Alixer-Action':'hardware'},body:k+' '+v,cache:'no-store',credentials:'same-origin'});log(await r.text(),!r.ok);await refresh()}catch(e){log('Error de comunicación',true)}}",r'''async function cmd(k,v){try{const r=await fetch('/api/control',{method:'POST',headers:{'Content-Type':'text/plain; charset=UTF-8','X-Alixer-Action':'hardware'},body:k+' '+v,cache:'no-store',credentials:'same-origin'});log('HTTP '+r.status+' · '+await r.text(),!r.ok);await refresh();return r.ok}catch(e){log('Error de comunicación: '+e.message,true);return false}}''')
change(p,"$('test-tone').disabled=talking||!latest.speaker_enabled;","$('test-tone').disabled=talking||!latest.speaker_enabled||latest.media!=='healthy';$('listen').disabled=listening||talking||!latest.microphone_enabled||latest.media!=='healthy';$('listen-stop').disabled=!listening;$('restart-state').textContent=latest.restart;$('restart').disabled=latest.restart==='stopping'||latest.restart==='launching';")
change(p,"if(!r.ok&&r.status!==409)log(await r.text(),true)","if(!r.ok)log('Audio HTTP '+r.status+' · '+await r.text(),true)")
change(p,"$('test-tone').onclick=()=>{const b=new Uint8Array(1600);for(let i=0;i<b.length;i++)b[i]=ulaw(.12*Math.sin(2*Math.PI*440*i/8000));sendAudio(b)};","$('test-tone').onclick=()=>cmd('audio','tone');")
change(p,"$('talk').onclick=async()=>{if(talking)return;try{","$('talk').onclick=async()=>{if(talking)return;stopListen();try{")
change(p,"$('talk-stop').onclick=stopTalk;window.addEventListener('pagehide',()=>{if(stream)stream.getTracks().forEach(t=>t.stop())});refresh();setInterval(refresh,2000);",r'''
function decodeUlaw(u){u=(~u)&255;let t=((u&15)<<3)+132;t<<=(u&112)>>4;return ((u&128)?132-t:t-132)/32768}
async function listenLoop(g){
    if(!listening||g!==listenGeneration)return;
    try{
        const r=await fetch('/api/listen',{method:'POST',headers:{'Content-Type':'application/octet-stream','X-Alixer-Action':'listen'},body:Uint8Array.of(1),cache:'no-store',credentials:'same-origin'});
        if(!listening||g!==listenGeneration)return;
        if(r.status===200){
            const raw=await r.arrayBuffer();
            if(!listening||g!==listenGeneration)return;
            if(raw.byteLength!==4004)throw Error('Paquete de micrófono incorrecto');
            const seq=new DataView(raw).getUint32(0,false);
            if(seq!==listenSeq){
                const b=new Uint8Array(raw,4);const sound=listenCtx.createBuffer(1,b.length,8000);const samples=sound.getChannelData(0);
                for(let i=0;i<b.length;i++)samples[i]=decodeUlaw(b[i]);
                const now=listenCtx.currentTime;if(listenNext<now||listenNext>now+1.5||seq!==((listenSeq+1)>>>0))listenNext=now+.06;
                const src=listenCtx.createBufferSource();src.buffer=sound;src.connect(listenCtx.destination);src.start(listenNext);listenNext+=sound.duration;listenSeq=seq;
                $('listen-state').textContent='Recibiendo audio de la cámara';
            }
        }else if(r.status===204){$('listen-state').textContent='Esperando audio de la cámara…'}
        else{throw Error('HTTP '+r.status+' · '+await r.text())}
    }catch(e){if(listening&&g===listenGeneration){stopListen();log('Escucha: '+e.message,true)}return}
    if(listening&&g===listenGeneration)setTimeout(()=>listenLoop(g),300);
}
function stopListen(){
    listening=false;listenGeneration++;if(listenCtx){listenCtx.close().catch(()=>{});listenCtx=null}listenNext=0;listenSeq=0;
    $('listen-state').textContent='Escucha detenida';$('listen-stop').disabled=true;
}
$('listen').onclick=async()=>{if(listening||talking)return;try{listenCtx=new AudioContext();await listenCtx.resume();listening=true;const g=++listenGeneration;$('listen').disabled=false;refresh();listenLoop(g)}catch(e){stopListen();log('No se pudo iniciar reproducción: '+e.message,true)}};
$('listen-stop').onclick=()=>{stopListen();refresh()};
$('restart').onclick=()=>{if(confirm('¿Reiniciar solo el servicio multimedia? Se interrumpirá temporalmente el vídeo.')){stopListen();stopTalk();cmd('media','restart')}};
$('talk-stop').onclick=stopTalk;window.addEventListener('pagehide',()=>{stopListen();if(stream)stream.getTracks().forEach(t=>t.stop())});refresh();setInterval(refresh,2000);
''')
# Host integration covers the actual HTTP return status, binary queue, and microphone lease.
p=a/"test-integration.py"
change(p,'dispatch.write_text(\'#!/bin/sh\\nprintf "%s %s\\\\n" "$1" "$2" >> "\'+str(calls)+\'"\\n\');dispatch.chmod(0o700)',r'''dispatch.write_text('#!/bin/sh\n[ "$1:$2" != "vision:manual" ] || exit 3\nprintf "%s %s\\n" "$1" "$2" >> "'+str(calls)+'"\n');dispatch.chmod(0o700)''')
change(p,'    assert calls.read_text()=="vision day\\n"',r'''    assert calls.read_text()=="vision day\n"
    assert req("POST","/api/control",b"vision manual",h)[0]==503
    assert req("POST","/api/control",b"vision ir",dict(h,**{"Content-Type":"text/plain; charset=UTF-8"}))[0]==202
    assert calls.read_text()=="vision day\nvision ir\n"
    (d/"state"/"media").write_text("healthy\n")
    assert req("POST","/api/control",b"audio tone",h)[0]==409
    speaker=d/"speaker-enable";speaker.write_text("1\n");speaker.chmod(0o600)
    assert req("POST","/api/control",b"audio tone",h)[0]==202
    tone=d/"state"/"talkback.g711"
    assert len(tone.read_bytes())==8000 and set(tone.read_bytes())=={47,175}
    assert req("POST","/api/control",b"audio tone",h)[0]==409
    tone.unlink();speaker.unlink()
    listen=dict(h,**{"X-Alixer-Action":"listen","Content-Type":"application/octet-stream"})
    assert req("POST","/api/listen",b"\1",listen)[0]==409
    microphone=d/"microphone-enable";microphone.write_text("1\n");microphone.chmod(0o600)
    assert req("POST","/api/listen",b"\1",dict(listen,Origin="https://other.invalid"))[0]==403
    assert req("POST","/api/listen",b"\1",listen)[0]==204
    assert (d/"state"/"listen.request").read_bytes()==b"1\n"
    chunk=b"\0\0\0\1"+b"\xff"*4000
    f=d/"state"/"microphone.chunk";f.write_bytes(chunk);f.chmod(0o600)
    assert req("POST","/api/listen",b"\1",listen)==(200,chunk)
    microphone.unlink()
    assert req("POST","/api/listen",b"\1",listen)[0]==409
    print("PASS dispatch exit status, browser content type, bounded test tone, authenticated microphone lease and chunk")''')

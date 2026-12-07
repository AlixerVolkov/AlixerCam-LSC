#!/bin/sh
# OTA7: native BusyBox, bounded software supervision, no hardware watchdog.
set -u
PATH=/bin:/sbin:/usr/bin:/usr/sbin
umask 077
root=/usr/local/lsc
run=/tmp/lsc
lock=/tmp/alixer-media-supervisor.lock
stop=/tmp/alixer-media-stop
stage=/tmp/alixer-ota-stage
state=/etc/config/alixer-ota18-media.state
cfg=/etc/config/ipcd.conf
[ "$#" -eq 1 ] || exit 2
case "$1" in --boot|--manual) mode=$1;; *) exit 2;; esac
case "$0" in
    /tmp/alixer-media-supervisor.*.sh) ;;
    *) ram=/tmp/alixer-media-supervisor.$$.sh
       cp "$0" "$ram" && chmod 700 "$ram" || exit 1
       exec /bin/sh "$ram" "$mode";;
esac
[ ! -d "$stage" ] || { rm -f "$0"; exit 3; }
mkdir "$lock" || { rm -f "$0"; exit 4; }
child= logger=
cleanup(){
    rm -f "$lock/fifo" "$lock/main" "$lock/sub" "$lock/main.new" "$lock/sub.new"
    rmdir "$lock" 2>/dev/null || :
    rm -f "$0"
}
trap cleanup EXIT
mkdir -p "$run/logs" "$run/state" || exit 1
log="$run/logs/media.log"
runtime="$run/state/media"
status(){ printf '%s\n' "$1" >"$runtime.new" && mv -f "$runtime.new" "$runtime"; }
persist(){
    [ ! -L "$state" ] || return 1
    printf '%s\n' "$1" >"$state.$$" && mv -f "$state.$$" "$state" && sync
}
clock(){ read -r up rest </proc/uptime; printf '%s\n' "${up%%.*}"; }
alive(){ [ -n "$child" ] && kill -0 "$child" 2>/dev/null; }
halt_child(){
    if alive; then
        kill -TERM "$child" 2>/dev/null || :
        n=0
        while alive && [ "$n" -lt 15 ]; do sleep 1; n=$((n+1)); done
    fi
    if alive; then status hung; return 1; fi
    if [ -n "$child" ]; then wait "$child" 2>/dev/null || :; fi
    child=
    if [ -n "$logger" ]; then wait "$logger" 2>/dev/null || :; fi
    logger=
    return 0
}
terminate(){ : >"$stop"; }
trap terminate TERM INT
if [ "$mode" = --manual ]; then
    rm -f "$stop" || exit 1
else
    [ ! -e "$stop" ] || { status stopped; exit 0; }
    if [ -f "$state" ]; then
        read -r old <"$state" || old=invalid
        case "$old" in stable) ;; *) status recovery-only; exit 0;; esac
    fi
fi
[ ! -L "$cfg" ] && [ ! -L "$state" ] || { status invalid-config; exit 5; }
netstat -lnt 2>/dev/null | grep -q ':8443 ' || { status no-https; exit 6; }
[ -s /etc/config/isp_sc2336_mipi_2lane_h3b.conf ] || { status no-calibration; exit 7; }
pgrep -x ipcd-lab >/dev/null 2>&1 && { status already-running; exit 8; }
if [ ! -e "$cfg" ]; then
    cat >"$cfg.$$" <<'CONF'
fps=10
main_kbps=1500
sub_kbps=300
main_codec=h264
sub_codec=h264
enable_main=1
enable_sub=1
rtsp_port=8554
feed_watchdog=0
ir_enable=0
sensor_cfg=/etc/config/isp_sc2336_mipi_2lane_h3b.conf
CONF
    mv -f "$cfg.$$" "$cfg" && sync || { status config-write-failed; exit 9; }
fi
# Check credentials with the exact same parser as the portal and media process.
[ -f "$cfg" ] && [ ! -L "$cfg" ] || { status invalid-config; exit 10; }
chmod 600 "$cfg" || { status config-permissions-failed; exit 10; }
"$root/bin/mqtt-hardware" --check-credentials "$cfg" || { status invalid-credentials; exit 10; }
# Accept only known, tested media settings. Credentials were checked above.
profile=$(awk '
function trim(s){sub(/^[ \t\r]+/,"",s);sub(/[ \t\r]+$/,"",s);return s}
{
    # Credential values are opaque, including # and =.
    if($0 ~ /^[ \t]*http_(user|pass)[ \t]*=/)next
    sub(/#.*/,""); if(trim($0)=="")next
    n=split($0,a,"="); if(n!=2){bad=1;next}
    k=trim(a[1]);v=trim(a[2]);if(k in c){bad=1;print "duplicate media key" > "/dev/stderr"}c[k]=v
    if(k !~ /^(fps|main_kbps|sub_kbps|main_codec|sub_codec|enable_main|enable_sub|rtsp_port|feed_watchdog|ir_enable|sensor_cfg)$/){bad=1;print "unknown media key" > "/dev/stderr"}
}
END{
    if(bad || c["fps"] !~ /^(5|10)$/ ||
       c["main_kbps"] !~ /^[0-9]+$/ || c["main_kbps"]+0<500 || c["main_kbps"]+0>1500 ||
       c["sub_kbps"] !~ /^[0-9]+$/ || c["sub_kbps"]+0<100 || c["sub_kbps"]+0>300 ||
       c["main_codec"]!="h264" || c["sub_codec"]!="h264" ||
       c["enable_main"] !~ /^(0|1)$/ || c["enable_sub"] !~ /^(0|1)$/ ||
       c["enable_main"]+c["enable_sub"]==0 || c["rtsp_port"]!="8554" ||
       c["feed_watchdog"]!="0" || c["ir_enable"]!="0" ||
       c["sensor_cfg"]!="/etc/config/isp_sc2336_mipi_2lane_h3b.conf"){print "invalid media profile: required key missing or value outside supported range" > "/dev/stderr";exit 1}
    printf "%s %s",c["enable_main"],c["enable_sub"]
}' "$cfg") || { status invalid-config; exit 10; }
chmod 600 "$cfg" || { status config-permissions-failed; exit 10; }
main=${profile% *}; sub=${profile#* }
mkfifo "$lock/fifo" || exit 11
# Keep the latest two ~64 KiB logs. Observe actual encoded frame counters.
log_reader(){
    lines=0
    while IFS= read -r line; do
        printf '%s\n' "$line" >>"$log"
        case "$line" in
            "[audio_in]"*|"[audio_out]"*|"[lsc-audio]"*|"[lsc-vision]"*)
                printf '%s\n' "$line" >>"$run/logs/hardware-audio.log"
                size_audio=$(wc -c <"$run/logs/hardware-audio.log")
                if [ "$size_audio" -ge 32768 ]; then mv -f "$run/logs/hardware-audio.log" "$run/logs/hardware-audio.log.1"; fi;;
        esac
        case "$line" in
            "[s0] "*" f ("*) stream=main;;
            "[s1] "*" f ("*) stream=sub;;
            *) stream=;;
        esac
        if [ -n "$stream" ]; then
            rest=${line#*: }; frames=${rest%% *}
            case "$frames" in ''|*[!0-9]*) ;; *)
                if [ "$frames" -gt 0 ]; then
                    clock >"$lock/$stream.new" && mv -f "$lock/$stream.new" "$lock/$stream"
                fi;;
            esac
        fi
        lines=$((lines+1))
        if [ "$lines" -ge 64 ]; then
            lines=0
            size=$(wc -c <"$log")
            if [ "$size" -ge 65536 ]; then mv -f "$log" "$log.1"; fi
        fi
    done
}
fresh(){
    [ "$1" = 0 ] && return 0
    [ -s "$lock/$2" ] || return 1
    read -r stamp <"$lock/$2" || return 1
    case "$stamp" in ''|*[!0-9]*) return 1;; esac
    [ "$now" -ge "$stamp" ] && [ $((now-stamp)) -le 20 ]
}
cd /tmp
ulimit -c 0
export LD_LIBRARY_PATH="$root/sdk"
export LD_BIND_NOW=1
attempt=0
while [ "$attempt" -lt 3 ] && [ ! -e "$stop" ] && [ ! -d "$stage" ]; do
    attempt=$((attempt+1))
    persist pending || { status checkpoint-failed; exit 12; }
    status "starting-$attempt"
    rm -f "$lock/main" "$lock/sub"
    printf '=== media attempt %s ===\n' "$attempt" >>"$log"
    log_reader <"$lock/fifo" &
    logger=$!
    "$root/bin/ipcd-lab" --no-watchdog --no-ir < /dev/null >"$lock/fifo" 2>&1 &
    child=$!
    start=$(clock); confirmed=0
    while alive && [ ! -e "$stop" ]; do
        sleep 2
        now=$(clock)
        elapsed=$((now-start))
        if fresh "$main" main && fresh "$sub" sub; then
            if [ "$confirmed" -eq 0 ] && [ "$elapsed" -ge 60 ]; then
                persist stable || { halt_child || :; status checkpoint-failed; exit 13; }
                confirmed=1; status healthy
            fi
        elif [ "$elapsed" -ge 35 ]; then
            status frame-timeout
            break
        fi
    done
    if ! halt_child; then persist failed || :; exit 14; fi
    if [ -e "$stop" ] || [ -d "$stage" ]; then
        # A controlled OTA stop should not leave a failed-start latch.
        persist stable || :
        status stopped
        exit 0
    fi
    status "retry-$attempt"
    sleep 5
done
if [ -e "$stop" ] || [ -d "$stage" ]; then status stopped; exit 0; fi
persist failed || :
status recovery-only
exit 15

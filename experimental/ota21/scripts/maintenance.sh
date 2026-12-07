#!/bin/sh
# Detached maintenance task. The package and executable are in RAM.
set -u
PATH=/bin:/sbin
d=/tmp/alixer-ota-stage
cd /
umask 077
# On preflight rejection only, release our own staging directory.
cleanup_preflight(){ rm -f "$d/package" "$d/worker" "$d/maintenance.sh"; rmdir "$d" 2>/dev/null || :; }
trap cleanup_preflight EXIT
free=$(df -k /etc/config | awk 'NR==2{print $4}')
case "$free" in ''|*[!0-9]*) exit 1;; esac
[ "$free" -ge 24 ] || exit 1
log=/etc/config/alixer-ota.log
[ ! -L "$log" ] || exit 1
: > "$log" || exit 1
chmod 600 "$log" || exit 1
exec >>"$log" 2>&1
echo "BEGIN $(date)"
trace(){ printf "OTA_STAGE: %s\n" "$*"; /bin/sync; }
[ "$#" -eq 0 ] || exit 2
[ -x "$d/worker" ] && [ -f "$d/package" ] || exit 1
status(){
    pstatus=/etc/config/.alixer-ota-status.new
    [ ! -L "$pstatus" ] || return 1
    printf '%s\n' "$*" > "$pstatus" && chmod 600 "$pstatus" && mv -f "$pstatus" /etc/config/alixer-ota-status && /bin/sync
}
"$d/worker" --inspect "$d/package" || { status rejected; exit 1; }
base=$(/bin/busybox od -A n -v -t x1 -j 40 -N 32 "$d/package" | awk '{for(i=1;i<=NF;i++)printf "%s",$i}')
target=$(/bin/busybox od -A n -v -t x1 -j 72 -N 32 "$d/package" | awk '{for(i=1;i<=NF;i++)printf "%s",$i}')
[ "${#base}" -eq 64 ] && [ "${#target}" -eq 64 ] || exit 1
case "$base$target" in *[!0-9a-f]*) exit 1;; esac
[ "$(sha256sum /dev/mtd7ro | awk '{print $1}')" = "$base" ] || exit 1
echo 'Signed delta and original blocks verified'
daemon=''
for p in /proc/[0-9]*/exe; do
    [ "$(readlink "$p" 2>/dev/null)" = /usr/bin/daemon ] || continue
    [ -z "$daemon" ] || exit 1
    daemon=$(basename "$(dirname "$p")")
done
# Local OTA6 does not open the hardware watchdog.
if [ -z "$daemon" ]; then
    for f in /proc/[0-9]*/fd/*; do
        [ "$(readlink "$f" 2>/dev/null)" != /dev/watchdog ] || { status rejected; exit 1; }
    done
fi
status "installing $target" || exit 1
# Keep all recovery data once service shutdown begins.
trap - EXIT
restart_original(){
    echo "Maintenance aborted; verifying original APP before restart"
    old=$(sha256sum /dev/mtd7ro | awk '{print $1}')
    if [ "$old" = "$base" ]; then
        echo "Original APP intact; restarting"
        status "aborted $base" || :
        /bin/sync
        /sbin/reboot -f
    fi
    status uncertain || :
    echo "Unexpected APP digest; no automatic restart"
    exit 1
}
# Stop RAM-based media supervisor before the existing process and mount audit.
: >/tmp/alixer-media-stop || restart_original
: >/tmp/lsc/state/ptz-stop || restart_original
ptz_wait=0
while [ -e /tmp/lsc/state/ptz-moving ] && [ "$ptz_wait" -lt 12 ]; do sleep 1; ptz_wait=$((ptz_wait+1)); done
[ ! -e /tmp/lsc/state/ptz-moving ] || restart_original
i=0
while [ -d /tmp/alixer-media-supervisor.lock ] && [ "$i" -lt 25 ]; do
    sleep 1
    i=$((i+1))
done
[ ! -d /tmp/alixer-media-supervisor.lock ] || restart_original
trace "media supervisor stopped"
# Stop the known TLS supervisor first; its signal handler stops its descendants.
for f in /proc/[0-9]*/fd/10; do
    [ "$(readlink "$f" 2>/dev/null)" = /usr/local/lsc/scripts/reload-manager.sh ] || continue
    p=$(basename "$(dirname "$(dirname "$f")")")
    kill -TERM "$p" || restart_original
    trace "stopping TLS reload manager"
done
sleep 5
# Exact remaining TLS executable (HTTPS listener or MQTT session).
for f in /proc/[0-9]*/exe; do
    case "$(readlink "$f" 2>/dev/null)" in /usr/local/lsc/bin/mqtt_tls_session|/usr/local/lsc/bin/mqtt-hardware) ;; *) continue;; esac
    p=$(basename "$(dirname "$f")")
    kill -TERM "$p" 2>/dev/null || :
done
sleep 10
if [ -n "$daemon" ]; then
    trace "requesting OEM watchdog release"
    kill -12 "$daemon" || restart_original
    sleep 5
    for f in /proc/"$daemon"/fd/*; do
        [ "$(readlink "$f" 2>/dev/null)" != /dev/watchdog ] || restart_original
    done
fi
trace "watchdog descriptor released or not armed"
if [ -r /var/run/wsd_watchdog.pid ]; then
    p=$(cat /var/run/wsd_watchdog.pid)
    case "$p" in ''|*[!0-9]*) restart_original;; esac
    if [ -r /proc/"$p"/cmdline ] && grep -aq '/usr/local/lsc/scripts/wsd_watchdog.sh' /proc/"$p"/cmdline; then
        kill -TERM "$p" || restart_original
        sleep 1
        if [ -r /proc/"$p"/cmdline ] && grep -aq '/usr/local/lsc/scripts/wsd_watchdog.sh' /proc/"$p"/cmdline; then kill -KILL "$p" || restart_original; fi
    fi
fi
if [ -n "$daemon" ] && [ "$(readlink /proc/"$daemon"/exe 2>/dev/null)" = /usr/bin/daemon ]; then
    kill -TERM "$daemon" || restart_original
fi
sleep 1
for path in /usr/local/lsc/bin/ipcd-lab /usr/local/bin/lighttpd /usr/local/bin/wsd_simple_server /usr/local/bin/onvif_notify_server /usr/bin/anyka_ipc; do
    for p in /proc/[0-9]*/exe; do
        [ "$(readlink "$p" 2>/dev/null)" = "$path" ] || continue
        pid=$(basename "$(dirname "$p")")
        kill -TERM "$pid" 2>/dev/null || :
    done
    trace "stopping $path"
    sleep 1
    for p in /proc/[0-9]*/exe; do
        [ "$(readlink "$p" 2>/dev/null)" = "$path" ] || continue
        pid=$(basename "$(dirname "$p")")
        kill -KILL "$pid" 2>/dev/null || :
    done
done
# Check all mount holders before disconnecting Wi-Fi. Do not kill unknown processes.
check_holders(){
    blocked=0
    for p in /proc/[0-9]*; do
        [ "$(readlink "$p/exe" 2>/dev/null)" != /usr/bin/wpa_supplicant ] || continue
        for f in "$p"/exe "$p"/cwd "$p"/root "$p"/fd/*; do
            x=$(readlink "$f" 2>/dev/null)
            case "$x" in /usr|/usr/*) printf "APP_HOLDER %s %s\n" "$f" "$x"; blocked=1;; esac
        done
        if grep -q ' /usr/' "$p/maps" 2>/dev/null; then printf "APP_MAPPED %s\n" "$p"; blocked=1; fi
    done
    [ "$blocked" -eq 0 ]
}
trace "pre-disconnect holder audit"
if ! check_holders; then
    sleep 3
    if ! check_holders; then
        trace "ERROR unexpected APP holders; aborting before Wi-Fi disconnect"
        sleep 25
        restart_original
    fi
fi
trace "only expected Wi-Fi holder remains"
sleep 4
for p in /proc/[0-9]*/exe; do
    [ "$(readlink "$p" 2>/dev/null)" = /usr/bin/wpa_supplicant ] || continue
    pid=$(basename "$(dirname "$p")")
    kill -TERM "$pid" 2>/dev/null || :
done
sleep 1
for p in /proc/[0-9]*/exe; do
    [ "$(readlink "$p" 2>/dev/null)" = /usr/bin/wpa_supplicant ] || continue
    pid=$(basename "$(dirname "$p")")
    kill -KILL "$pid" 2>/dev/null || :
done
sleep 1
trace "attempting global APP unmount"
if ! /bin/umount /usr; then
    trace "ERROR APP unmount failed"
    for p in /proc/[0-9]*; do
        for f in "$p"/exe "$p"/cwd "$p"/root "$p"/fd/*; do
            x=$(readlink "$f" 2>/dev/null)
            case "$x" in /usr|/usr/*) printf "APP_HOLDER %s %s\n" "$f" "$x";; esac
        done
    done
    restart_original
fi
if grep -q ' 31:7 ' /proc/1/mountinfo; then restart_original; fi
echo 'APP globally unmounted'
"$d/worker" --install "$d/package"
rc=$?
echo "Worker exit $rc"
case "$rc" in
    0) echo 'APP installed and verified'; [ "$(sha256sum /dev/mtd7ro | awk '{print $1}')" = "$target" ] || { echo "Final digest mismatch; no automatic reboot"; exit 1; }; status "committed $target" || :; /bin/sync; /sbin/reboot -f;;
    3|1) restart_original;;
    *) status uncertain || :; echo 'Uncertain state: no automatic reboot'; exit 1;;
esac

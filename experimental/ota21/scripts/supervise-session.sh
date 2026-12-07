#!/bin/sh
# Experimental supervisor: requires a separately synchronized clock.
# Usage: supervise-session.sh /path/to/mqtt_tls_session HOST PORT CA ID USER PW_FILE STATUS_TOPIC CMD_TOPIC
set -u
{ [ "$#" -eq 9 ] || [ "$#" -eq 10 ]; } || { echo "Invalid session arguments" >&2; exit 2; }
# This floor only rejects a reset RTC; it does not prove correct time.
MIN_EPOCH=1767225600
child=''
stop() {
    if [ -n "$child" ]; then
        kill -TERM "$child" 2>/dev/null || :
        wait "$child" 2>/dev/null || :
    fi
    exit 0
}
trap stop TERM INT
delay=1
while :; do
    now=$(date +%s) || exit 1
    case "$now" in ''|*[!0-9]*) exit 1;; esac
    if [ "${LSC_MQTT_TRANSPORT:-tls}" = tls ] && [ "$now" -lt "$MIN_EPOCH" ]; then
        echo "Clock invalid; MQTT TLS not started" >&2
        sleep 30 & child=$!; wait "$child" || :; child=''
        continue
    fi
    free=$(awk '/^MemAvailable:/{print $2;exit}' /proc/meminfo)
    case "$free" in ''|*[!0-9]*) free=0;; esac
    if [ "$free" -lt 4096 ]; then
        echo "Low memory; delaying MQTT startup (${free} kB)" >&2
        sleep 60 & child=$!; wait "$child" || :; child=''
        continue
    fi
    start=$now
    "$@" & child=$!
    wait "$child"; result=$?; child=''
    [ "$result" -eq 2 ] && exit 2
    now=$(date +%s) || exit 1
    if [ "$now" -ge "$start" ] && [ "$((now-start))" -ge 60 ]; then delay=1; fi
    echo "Session exited ($result); retry in ${delay}s" >&2
    sleep "$delay" & child=$!; wait "$child" || :; child=''
    delay=$((delay*2)); [ "$delay" -le 60 ] || delay=60
done

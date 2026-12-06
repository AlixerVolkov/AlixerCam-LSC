#!/bin/sh
# Foreground boot entry point. New TLS configuration must exist.
# Never falls back to the legacy plaintext client.
set -u
[ "$#" -eq 6 ] || exit 2
dir=$1; runtime=$2; service=$3; sync=$4; supervisor=$5; lock=$6
umask 077
mkdir "$lock" 2>/dev/null || { echo "TLS boot already running or lock unavailable" >&2; exit 1; }
child=''
cleanup() {
    if [ -n "$child" ]; then
        kill -TERM "$child" 2>/dev/null || :
        wait "$child" 2>/dev/null || :
    fi
    rmdir "$lock" 2>/dev/null || :
}
trap cleanup EXIT
trap 'exit 0' HUP INT TERM
while :; do
    [ -f "$dir/lsc_tls_active.conf" ] || { echo "MQTT TLS not provisioned"; exit 0; }
    "$runtime" run "$dir" "$service" "$sync" "$supervisor" & child=$!
    wait "$child"; rc=$?; child=''
    case "$rc" in
        0) exit 0;;
        2) echo "Invalid active TLS configuration" >&2; exit 2;;
    esac
    echo "TLS startup failed; retry in 30s" >&2
    sleep 30 & child=$!
    wait "$child" || :
    child=''
done

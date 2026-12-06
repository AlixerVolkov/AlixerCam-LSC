#!/bin/sh
# Experimental supervisor; no network, GPIO, flash or system reboot actions.
set -eu
umask 077
[ "$#" -ge 3 ] || exit 2
run=$1; limit=$2; delay=$3; shift 3
[ "$#" -ge 1 ] || exit 2
case "$limit" in ''|*[!0-9]*) exit 2;; esac
case "$delay" in ''|*[!0-9]*) exit 2;; esac
[ "$limit" -ge 1 ] && [ "$limit" -le 10 ] || exit 2
[ "$delay" -ge 1 ] && [ "$delay" -le 60 ] || exit 2
mkdir "$run" || exit 5
child=''
state() {
    printf '%s\n' "$1" > "$run/.state"
    mv -f "$run/.state" "$run/state"
}
cleanup() {
    if [ -n "$child" ]; then
        kill -TERM "$child" 2>/dev/null || :
        wait "$child" 2>/dev/null || :
    fi
}
trap cleanup 0
trap 'state stopped; exit 0' HUP INT TERM
attempt=0
while [ "$attempt" -lt "$limit" ]; do
    attempt=$((attempt+1))
    state "starting $attempt"
    "$@" & child=$!
    state "running $attempt"
    rc=0
    wait "$child" || rc=$?
    child=''
    state "exited $attempt $rc"
    if [ "$attempt" -lt "$limit" ]; then
        sleep "$delay" & child=$!
        wait "$child" || :
        child=''
    fi
done
state exhausted
exit 1

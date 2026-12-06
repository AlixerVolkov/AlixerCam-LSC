#!/bin/sh
# Laboratory coordinator only; not installed as init entry point.
# All stages must be explicitly supplied by the test environment.
set -eu
umask 077
[ "$#" -eq 6 ] && [ "$1" = --boot-lab ] || exit 2
run=$2; network=$3; recovery=$4; mqtt=$5; media=$6
for stage in "$network" "$recovery" "$mqtt" "$media"; do
    [ -x "$stage" ] || exit 3
done
mkdir "$run" || exit 5
state() {
    printf '%s\n' "$1" > "$run/.state"
    mv -f "$run/.state" "$run/state"
}
# Network and recovery stages return only after readiness, not just launch.
state network
if ! "$network"; then state network_failed; exit 10; fi
state recovery
if ! "$recovery"; then state recovery_failed; exit 11; fi
# Failure of optional services must never stop the recovery stage.
state mqtt
if ! "$mqtt"; then
    printf '%s\n' failed > "$run/mqtt"
else
    printf '%s\n' ready > "$run/mqtt"
fi
state media
if ! "$media"; then
    state recovery_only
    exit 12
fi
state dispatched

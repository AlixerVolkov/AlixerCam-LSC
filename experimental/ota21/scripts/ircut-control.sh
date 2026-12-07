#!/bin/sh
# LSC3206233 only. OEM board config: dual-line IR-CUT, A=42 B=41.
# 500ms pulse; finish with equal levels. No raw register access.
set -eu
PATH=/bin:/sbin:/usr/bin:/usr/sbin
umask 077
gpio=/sys/class/gpio
dt=/sys/firmware/devicetree/base/ircut
lock=/tmp/alixer-ircut.lock
owned=/tmp/alixer-ircut.owned
state=/tmp/lsc/state/ircut
[ "$#" -eq 1 ] || exit 2
case "$1" in day|night|status) mode=$1;; *) exit 2;; esac
if [ "$mode" = status ]; then
    if [ -f "$state" ]; then cat "$state"; else echo unknown; fi
    exit 0
fi
# Check the actual board description, not only the presence of GPIOs.
[ "$(cat "$dt/ircut-a")" = 42 ] &&
[ "$(cat "$dt/ircut-b")" = 41 ] &&
[ "$(cat "$dt/ircut-a-day-level")" = 0 ] &&
[ "$(cat "$dt/ircut-b-day-level")" = 1 ] || exit 3
mkdir "$lock" || exit 4
a="$gpio/gpio42"
b="$gpio/gpio41"
armed=0
cleanup(){
    if [ "$armed" = 1 ]; then
        printf '0\n' >"$a/value" 2>/dev/null || :
        printf '0\n' >"$b/value" 2>/dev/null || :
        rm -f "$state"
    fi
    rmdir "$lock" 2>/dev/null || :
}
trap cleanup EXIT
trap 'exit 1' INT TERM HUP
if [ ! -f "$owned" ]; then
    # Refuse to take over GPIOs already exported by another owner.
    [ ! -e "$a" ] && [ ! -e "$b" ] || exit 5
    printf '42\n' >"$gpio/export"
    printf '41\n' >"$gpio/export" || {
        printf '42\n' >"$gpio/unexport" 2>/dev/null || :
        exit 6
    }
    [ -w "$a/direction" ] && [ -w "$b/direction" ] || exit 6
    printf 'low\n' >"$a/direction"
    printf 'low\n' >"$b/direction"
    : >"$owned"
fi
[ "$(cat "$a/direction")" = out ] &&
[ "$(cat "$b/direction")" = out ] || exit 7
av=$(cat "$a/value")
bv=$(cat "$b/value")
case "$av:$bv" in 0:0|1:1) ;; *) exit 7;; esac
mkdir -p /tmp/lsc/state
rm -f "$state"
armed=1
case "$mode" in
    day)
        printf '0\n' >"$a/value"
        printf '1\n' >"$b/value"
        usleep 500000
        printf '1\n' >"$a/value"
        expected=1;;
    night)
        printf '1\n' >"$a/value"
        printf '0\n' >"$b/value"
        usleep 500000
        printf '0\n' >"$a/value"
        expected=0;;
esac
[ "$(cat "$a/value")" = "$expected" ] &&
[ "$(cat "$b/value")" = "$expected" ] || exit 8
armed=0
printf '%s\n' "$mode" >"$state.new"
mv -f "$state.new" "$state"
printf 'IR-CUT command completed: %s (position not independently sensed)\n' "$mode"

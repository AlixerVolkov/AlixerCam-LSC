#!/bin/sh
# Monitor atomic configuration replacement, without sourcing secrets.
set -u
[ "$#" -eq 8 ] || exit 2
dir=$1; boot=$2; runtime=$3; service=$4; sync=$5; supervisor=$6; lock=$7; bootlock=$8
mkdir "$lock" 2>/dev/null || exit 1
child=''; sleeper=''
stop_child(){
    [ -z "$child" ] || { kill -TERM "$child" 2>/dev/null || :; wait "$child" 2>/dev/null || :; child=''; }
}
cleanup(){
    [ -z "$sleeper" ] || { kill "$sleeper" 2>/dev/null || :; wait "$sleeper" 2>/dev/null || :; }
    stop_child
    rmdir "$lock" 2>/dev/null || :
}
trap cleanup EXIT
trap 'exit 0' HUP INT TERM
last=initial
while :; do
    now=absent; active="$dir"
    if [ ! -e "$dir/lsc_tls_active.conf" ] && [ "$dir" = /etc/config ] && [ -f /tmp/lsc/bootstrap/lsc_tls_active.conf ]; then active=/tmp/lsc/bootstrap; fi
    if [ -f "$active/lsc_tls_active.conf" ]; then
        sum=$(cksum < "$active/lsc_tls_active.conf") && now="$active:$sum" || now=unreadable
    fi
    if [ "$now" != "$last" ]; then
        stop_child
        last=$now
        case "$now" in
            absent|unreadable) ;;
            *) "$boot" "$active" "$runtime" "$service" "$sync" "$supervisor" "$bootlock" & child=$!;;
        esac
    fi
    sleep 3 & sleeper=$!; wait "$sleeper" || :; sleeper=''
done

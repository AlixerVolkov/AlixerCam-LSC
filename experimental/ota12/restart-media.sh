#!/bin/sh
set -eu
PATH=/bin:/sbin:/usr/bin:/usr/sbin
umask 077
S=/tmp/lsc/state
L=/tmp/alixer-media-restart.lock
M=/tmp/alixer-media-supervisor.lock
STOP=/tmp/alixer-media-stop
STAGE=/tmp/alixer-ota-stage
[ "$#" = 0 ] && [ "$(id -u)" = 0 ] || exit 2
[ -d "$S" ] && [ ! -d "$STAGE" ] && [ ! -e "$S/ptz-moving" ] || exit 3
case "$0" in
    /tmp/alixer-media-restart.*.sh) ;;
    *) ram=/tmp/alixer-media-restart.$$.sh
       cp "$0" "$ram" && chmod 700 "$ram" || exit 1
       exec /bin/sh "$ram";;
esac
mkdir "$L" || { rm -f "$0"; exit 4; }
trap 'rmdir "$L" 2>/dev/null || :; rm -f "$0" "$S/.restart.$$"' EXIT
status(){ printf '%s\n' "$1" >"$S/.restart.$$" && mv -f "$S/.restart.$$" "$S/media-restart"; }
[ ! -d "$STAGE" ] || { status maintenance; exit 3; }
status stopping
: >"$STOP"
i=0
while [ -d "$M" ] && [ "$i" -lt 25 ]; do
    [ ! -d "$STAGE" ] || { status maintenance; exit 3; }
    sleep 1
    i=$((i+1))
done
[ ! -d "$M" ] && ! pgrep -x ipcd-lab >/dev/null 2>&1 || { status stop-timeout; exit 5; }
[ ! -d "$STAGE" ] || { status maintenance; exit 3; }
status launching
/bin/sh /usr/local/lsc/scripts/media-supervisor.sh --manual </dev/null >>/tmp/lsc/logs/media-supervisor.log 2>&1 &
i=0
while [ "$i" -lt 5 ]; do
    [ ! -d "$STAGE" ] || { status maintenance; exit 3; }
    if [ -d "$M" ]; then status launched; exit 0; fi
    sleep 1
    i=$((i+1))
done
status launch-failed
exit 6

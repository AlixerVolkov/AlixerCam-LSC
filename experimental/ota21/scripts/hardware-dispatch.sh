#!/bin/sh
# One command vocabulary for local, authenticated HTTPS and MQTT callers.
set -eu
PATH=/bin:/sbin:/usr/bin:/usr/sbin
umask 077
S=/tmp/lsc/state
P=/usr/local/lsc/bin/lsc-ptz
[ "$(id -u)" = 0 ] && [ -d "$S" ] && [ "$#" = 2 ] || exit 2
cmd=$1 val=$2
queue() {
    [ ! -e /tmp/alixer-media-stop ] || exit 3
    [ "$(cat "$S/media" 2>/dev/null)" = healthy ] || exit 3
    tmp="$S/.control.$$"
    (set -C; printf '%s\n' "$2" >"$tmp") || exit 1
    trap 'rm -f "$tmp"' EXIT
    mv -f "$tmp" "$S/$1"
}
persist() {
    file=$1
    [ ! -L "$file" ] || exit 3
    if [ -f "$file" ] && [ "$(cat "$file")" = "$2" ]; then return 0; fi
    free=$(df -k /etc/config | awk 'NR==2{print $4}')
    case "$free" in ''|*[!0-9]*) exit 3;; esac
    [ "$free" -ge 32 ] || exit 3
    tmp="$file.new.$$"
    (set -C; printf '%s\n' "$2" >"$tmp") || exit 1
    trap 'rm -f "$tmp"' EXIT
    mv -f "$tmp" "$file"
    sync
}
network_ptz() {
    [ -f "$S/ptz-calibrated" ] && [ ! -L "$S/ptz-calibrated" ] &&
    [ -f "$S/ptz-network-enable" ] && [ ! -L "$S/ptz-network-enable" ] &&
    [ ! -e /tmp/alixer-media-stop ]
}
case "$cmd" in
    vision)
        case "$val" in day|ir|color|auto|manual) ;; *) exit 2;; esac
        [ ! -e /tmp/alixer-media-stop ] || exit 3
        [ "$(cat "$S/media" 2>/dev/null)" = healthy ] || exit 3
        persist /etc/config/alixer-vision "$val"
        queue night-mode.request "$val";;
    orientation)
        case "$val" in normal|flip|mirror|rotate180) ;; *) exit 2;; esac
        [ ! -e /tmp/alixer-media-stop ] || exit 3
        [ "$(cat "$S/media" 2>/dev/null)" = healthy ] || exit 3
        persist /etc/config/alixer-orientation "$val"
        queue orientation.request "$val";;
    white_light)
        case "$val" in ON|OFF) ;; *) exit 2;; esac
        queue white-light.request "$val";;
    white_light/brightness)
        case "$val" in ''|*[!0-9]*) exit 2;; esac
        [ "${#val}" -le 3 ] && [ "$val" -le 100 ] || exit 2
        queue white-light.request "$val";;
    status_led)
        case "$val" in ON) n=1;; OFF) n=0;; *) exit 2;; esac
        printf 'none\n' >/sys/class/leds/state_led/trigger
        printf '%s\n' "$n" >/sys/class/leds/state_led/brightness;;
    ptz)
        case "$val" in
            stop) exec "$P" stop;;
            left|right|up|down) network_ptz || exit 4;;
            *) exit 2;;
        esac
        case "$val" in
            left|right|up|down)
                orientation=$(cat "$S/orientation" 2>/dev/null || echo normal)
                case "$val" in
                    left) axis=pan; n=32;; right) axis=pan; n=-32;;
                    up) axis=tilt; n=32;; down) axis=tilt; n=-32;;
                esac
                case "$orientation:$axis" in rotate180:*|mirror:pan|flip:tilt) n=$((-n));; esac
                exec "$P" jog "$axis" "$n";;
        esac;;
    home)
        network_ptz || exit 4
        case "$val" in 1) exec "$P" home;; save) exec "$P" home-save;; *) exit 2;; esac;;
    preset)
        network_ptz || exit 4
        case "$val" in
            save[1-4]) exec "$P" preset-save "${val#save}";;
            go[1-4]) exec "$P" preset-goto "${val#go}";;
            delete[1-4]) exec "$P" preset-delete "${val#delete}";;
            *) exit 2;;
        esac;;
    media)
        [ "$val" = restart ] || exit 2
        exec /bin/sh /usr/local/lsc/scripts/restart-media.sh;;
    speaker_volume)
        case "$val" in 0|-[1-9]|-[1-3][0-9]|-40) ;; *) exit 2;; esac
        [ ! -e /tmp/alixer-media-stop ] || exit 3
        [ "$(cat "$S/media" 2>/dev/null)" = healthy ] || exit 3
        persist /etc/config/alixer-speaker-volume-db "$val";;
    audio)
        case "$val" in
            mic-on|mic-off) flag=/etc/config/alixer-audio-enable;;
            speaker-on|speaker-off) flag=/etc/config/alixer-speaker-enable;;
            *) exit 2;;
        esac
        [ ! -e /tmp/alixer-media-stop ] || exit 3
        [ ! -L "$flag" ] || exit 3
        case "$val" in
            *-off) rm -f "$flag";;
            *-on)
                [ ! -e "$flag" ] || exit 0
                free=$(df -k /etc/config | awk 'NR==2{print $4}')
                case "$free" in ''|*[!0-9]*) exit 3;; esac
                [ "$free" -ge 32 ] || exit 3
                tmp="$flag.new.$$"
                (set -C; printf '1\n' >"$tmp") || exit 1
                trap 'rm -f "$tmp"' EXIT
                mv -f "$tmp" "$flag";;
        esac
        sync;;
    *) exit 2;;
esac

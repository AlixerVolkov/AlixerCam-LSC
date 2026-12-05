#!/bin/sh
# Experimental adapter for LSC v0.9 hardware interfaces.
# Only call with validated, non-retained, non-replayed commands.
set -u
[ "$#" -eq 2 ] || exit 2
[ "${LSC_CONTROL_ENABLE:-0}" = 1 ] || exit 3
root=${LSC_TEST_SCRIPT_ROOT:-/usr/local/lsc/scripts}
command -v timeout >/dev/null 2>&1 || exit 1
case "$1" in
    ptz)
        case "$2" in
            left|right|up|down) timeout 3 "$root/ptz_move" -m "$2" -s 0.10 ;;
            stop) timeout 3 "$root/ptz_move" -m stop ;;
            *) exit 2 ;;
        esac ;;
    home)
        [ "$2" = 1 ] || exit 2
        timeout 15 "$root/ptz_move" -h ;;
    status_led|white_light)
        case "$2" in
            ON) timeout 3 "$root/hardware_control.sh" "$1" on ;;
            OFF) timeout 3 "$root/hardware_control.sh" "$1" off ;;
            *) exit 2 ;;
        esac ;;
    white_light/brightness)
        case "$2" in ''|*[!0-9]*) exit 2;; esac
        [ "${#2}" -le 3 ] || exit 2
        [ "$2" -le 100 ] 2>/dev/null || exit 2
        timeout 3 "$root/hardware_control.sh" white_light brightness "$2" ;;
    *) exit 2 ;;
esac

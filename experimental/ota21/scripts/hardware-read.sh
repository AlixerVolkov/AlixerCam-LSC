#!/bin/sh
# Read-only sysfs diagnostics. No PWM export or reconfiguration.
set -u
[ "$#" -eq 1 ] || exit 2
root=${LSC_TEST_SYSFS_ROOT:-/sys}
read_num() {
    v=$(cat "$1" 2>/dev/null) || return 1
    case "$v" in ''|*[!0-9]*) return 1;; esac
    [ "${#v}" -le 9 ] || return 1
    printf '%s\n' "$v"
}
case "$1" in
    status_led)
        v=$(read_num "$root/class/leds/state_led/brightness") || exit 1
        if [ "$v" -gt 0 ]; then echo ON; else echo OFF; fi ;;
    white_light)
        p="$root/class/pwm/pwmchip0/pwm0"
        en=$(read_num "$p/enable") || exit 1
        case "$en" in
            0) echo 'OFF 0';;
            1)
                period=$(read_num "$p/period") || exit 1
                duty=$(read_num "$p/duty_cycle") || exit 1
                [ "$period" = 1000000 ] && [ "$duty" -le "$period" ] || exit 1
                if [ "$duty" -ge 990000 ]; then echo 'ON 100'; else echo "ON $((duty/10000))"; fi ;;
            *) exit 1;;
        esac ;;
    *) exit 2;;
esac

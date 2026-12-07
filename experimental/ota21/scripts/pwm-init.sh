#!/bin/sh
# LSC3206233: initialize white LED PWM from the verified board DT.
# No enable-on-boot; do not overwrite a channel already in use.
set -eu
PATH=/bin:/sbin:/usr/bin:/usr/sbin
chip=/sys/class/pwm/pwmchip0
p="$chip/pwm0"
lock=/tmp/alixer-pwm-init.lock
mkdir "$lock" || exit 2
trap 'rmdir "$lock" 2>/dev/null || :' EXIT
[ -r "$chip/npwm" ] || exit 3
n=$(cat "$chip/npwm")
case "$n" in ''|*[!0-9]*) exit 3;; esac
[ "$n" -ge 1 ] || exit 3
if [ ! -d "$p" ]; then
    printf '0\n' >"$chip/export" || [ -d "$p" ] || exit 4
    i=0
    while [ ! -r "$p/enable" ] && [ "$i" -lt 3 ]; do
        sleep 1
        i=$((i+1))
    done
fi
en=$(cat "$p/enable")
period=$(cat "$p/period")
duty=$(cat "$p/duty_cycle")
polarity=$(cat "$p/polarity")
[ "$polarity" = normal ] || exit 5
case "$period:$duty" in *[!0-9:]*) exit 5;; esac
[ -n "$period" ] && [ -n "$duty" ] || exit 5
case "$en" in
    1) [ "$period" = 1000000 ] || exit 6
       [ "$duty" -le 990000 ] || exit 6
       echo "PWM already active; unchanged"
       exit 0;;
    0) ;;
    *) exit 5;;
esac
if [ "$period" != 1000000 ]; then
    # A newly exported channel has period=0. Linux PWM rejects
    # duty writes while period=0, including duty=0.
    if [ "$period" != 0 ] && [ "$duty" -gt 1000000 ]; then
        printf '0\n' >"$p/duty_cycle"
    fi
    printf '1000000\n' >"$p/period"
fi
# Safe initial duty while disabled, consistent with board config.
if [ "$duty" = 0 ] || [ "$period" != 1000000 ] || [ "$duty" -gt 990000 ]; then
    printf '500000\n' >"$p/duty_cycle"
fi
[ "$(cat "$p/enable")" = 0 ] && [ "$(cat "$p/period")" = 1000000 ] || exit 7
echo "PWM ready, white LED OFF"

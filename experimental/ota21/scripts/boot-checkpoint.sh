#!/bin/sh
set -u
PATH=/bin:/sbin:/usr/bin:/usr/sbin
case "$1" in
    boot-start|wifi-start|wifi-fallback|wifi-failed|wifi-dispatched|ip-ready|https-failed|https-ready|media-trial|media-confirmed) ;;
    *) exit 2;;
esac
d=/etc/config
umask 077
[ ! -L "$d/alixer-ota6-boot" ] || exit 1
t="$d/.alixer-ota6-boot.$$"
printf '%s\n' "$1" > "$t" && mv -f "$t" "$d/alixer-ota6-boot" && sync

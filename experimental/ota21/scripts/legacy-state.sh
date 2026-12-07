#!/bin/sh
# Collect read-only state. Port checks indicate listeners, not successful streaming.
set -u
root=/usr/local/lsc
read_adapter=${LSC_READ_ADAPTER:-$root/scripts/hardware-read.sh}
tcp=$(netstat -lnt 2>/dev/null) || tcp=''
udp=$(netstat -lun 2>/dev/null) || udp=''
if [ -n "$tcp" ]; then
    for pair in rtsp:88 onvif:8080; do
        name=$(printf '%s' "$pair" | cut -d: -f1)
        port=$(printf '%s' "$pair" | cut -d: -f2)
        if printf '%s\n' "$tcp" | grep -q ":$port "; then v=ON; else v=OFF; fi
        printf 'status/%s=%s\n' "$name" "$v"
    done
fi
if [ -n "$udp" ]; then
    if printf '%s\n' "$udp" | grep -q ':3702 '; then echo status/wsd=ON; else echo status/wsd=OFF; fi
fi
ip=$(ifconfig wlan0 2>/dev/null | sed -n 's/.*inet addr:\([0-9.]*\).*/\1/p' | head -1)
[ -z "$ip" ] || printf 'status/ip=%s\n' "$ip"
# Do not call get_position wrapper: it fabricates a default if ptzctl is missing.
if [ -x "$root/bin/ptzctl" ]; then
    pos=$(timeout 2 "$root/bin/ptzctl" --get-position 2>/dev/null) && [ -n "$pos" ] && printf 'ptz/position=%s\n' "$pos"
fi
led=$(timeout 2 "$read_adapter" status_led 2>/dev/null) || led=''
case "$led" in ON|OFF) printf 'status/status_led=%s\n' "$led";; esac
white=$(timeout 2 "$read_adapter" white_light 2>/dev/null) || white=''
case "$white" in
 ON\ *|OFF\ *) printf 'status/white_light=%s\n' "$(printf '%s' "$white" | cut -d' ' -f1)"
              printf 'status/white_light/brightness=%s\n' "$(printf '%s' "$white" | cut -d' ' -f2)";;
esac
exit 0

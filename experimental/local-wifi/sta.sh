#!/bin/sh
# LSC SSV6x5x station bootstrap. Only for explicit laboratory invocation.
# Requires initialized wlan0 and a locally provisioned WPA configuration.
set -eu
PATH=/bin:/sbin:/usr/bin:/usr/sbin
umask 077
cfg=/etc/config/alixer-wpa.conf
run=/tmp/alixer-wifi
[ "${1:-}" = --start-lab ] || { echo 'Explicit laboratory invocation required' >&2; exit 2; }
[ -s "$cfg" ] || { echo 'Local WPA configuration missing' >&2; exit 3; }
[ "$(stat -c %a "$cfg")" = 600 ] || { echo 'Local WPA configuration must have mode 600' >&2; exit 3; }
[ -x /usr/share/udhcpc/default.script ] || exit 4
ifconfig wlan0 >/dev/null 2>&1 || exit 4
if ifconfig wlan0 | grep -Eq 'inet addr:([1-9][0-9]*\.|0\.[1-9])'; then
    echo 'Existing IP address; refusing to alter active interface' >&2
    exit 5
fi
# Do not compete with OEM networking or change a working connection.
for proc in anyka_ipc wpa_supplicant udhcpc hostapd udhcpd; do
    if pidof "$proc" >/dev/null 2>&1; then
        echo 'Existing network owner detected; refusing to start' >&2
        exit 5
    fi
done
mkdir "$run" || { echo "Existing laboratory run directory" >&2; exit 5; }
cleanup() {
    if [ -f "$run/dhcp.pid" ]; then
        read -r pid < "$run/dhcp.pid"
        case "$pid" in ''|*[!0-9]*) ;; *) kill "$pid" 2>/dev/null || : ;; esac
        rm -f "$run/dhcp.pid"
    fi
    if [ -f "$run/wpa.pid" ]; then
        read -r pid < "$run/wpa.pid"
        case "$pid" in ''|*[!0-9]*) ;; *) kill "$pid" 2>/dev/null || : ;; esac
        rm -f "$run/wpa.pid"
    fi
    rmdir "$run" 2>/dev/null || :
}
trap cleanup 0
trap 'exit 1' HUP INT TERM
ifconfig wlan0 up
wpa_supplicant -B -i wlan0 -D nl80211 -c "$cfg" -P "$run/wpa.pid" -C "$run"
i=0
while [ "$i" -lt 45 ]; do
    if wpa_cli -p "$run" -i wlan0 status 2>/dev/null | grep -qx 'wpa_state=COMPLETED'; then
        break
    fi
    i=$((i+1))
    sleep 1
done
[ "$i" -lt 45 ] || { echo 'Association timed out' >&2; exit 6; }
udhcpc -i wlan0 -s /usr/share/udhcpc/default.script -p "$run/dhcp.pid" -n -t 5 -T 3
ifconfig wlan0 | grep -q 'inet addr:' || { echo 'DHCP address missing' >&2; exit 7; }
trap - 0 HUP INT TERM
echo 'Local station initialized'

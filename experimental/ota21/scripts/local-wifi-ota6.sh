#!/bin/sh
set -eu
PATH=/bin:/sbin:/usr/bin:/usr/sbin:/usr/local/bin:/usr/local/sbin
umask 077
cfg=/etc/config/custom_wifi.conf
[ -f "$cfg" ] && [ ! -L "$cfg" ] || exit 10
get(){ awk -v k="$1" 'index($0,k "=")==1 {n++; v=substr($0,length(k)+2); sub(/\r$/,"",v)} END {if(n!=1)exit 1; printf "%s",v}' "$cfg"; }
mode=$(get MODE); security=$(get SECURITY); dhcp=$(get DHCP)
[ "$mode" = sta ] && [ "$dhcp" = 1 ] || exit 11
case "$security" in 3|4|5|6) ;; *) exit 12;; esac
ssid=$(get SSID); pass=$(get PASS)
[ "${#ssid}" -ge 1 ] && [ "${#ssid}" -le 32 ] || exit 13
case "$pass" in *[!0-9a-fA-F]*) ishex=0;; *) ishex=1;; esac
if [ "${#pass}" -eq 64 ] && [ "$ishex" -eq 1 ]; then
    psk=$pass
else
    [ "${#pass}" -ge 8 ] && [ "${#pass}" -le 63 ] || exit 14
    escaped=$(printf '%s' "$pass" | sed 's/\\/\\\\/g;s/"/\\"/g')
    psk=$(printf '"%s"' "$escaped")
fi
ssidhex=$(printf '%s' "$ssid" | od -An -v -tx1 | awk '{for(i=1;i<=NF;i++)printf "%s",$i}')
[ "${#ssidhex}" -eq $((2 * ${#ssid})) ] || exit 15
case "$ssidhex" in *[!0-9a-f]*) exit 15;; esac
mkdir -p /var/run/wpa_supplicant
{
  printf 'ctrl_interface=/var/run/wpa_supplicant\nupdate_config=0\nnetwork={\n'
  printf 'ssid=%s\nscan_ssid=1\nkey_mgmt=WPA-PSK\npsk=%s\n}\n' "$ssidhex" "$psk"
} >/tmp/alixer-wpa.conf
unset pass psk escaped ssid
if ! ifconfig wlan0 >/dev/null 2>&1; then
    /usr/sbin/wifi_driver_ssv6x5x6355.sh sta >/tmp/alixer-wifi-driver.log 2>&1 || exit 16
fi
ifconfig wlan0 up
/usr/bin/wpa_supplicant -B -iwlan0 -Dnl80211 -P /var/run/alixer-wpa.pid -c /tmp/alixer-wpa.conf || exit 17
i=0
while [ "$i" -lt 90 ]; do
    if /usr/bin/wpa_cli -iwlan0 status 2>/dev/null | grep -q '^wpa_state=COMPLETED$'; then
        /sbin/udhcpc -b -i wlan0 -p /var/run/alixer-udhcpc.pid -s /usr/share/udhcpc/default.script || exit 19
        exit $?
    fi
    i=$((i+1)); sleep 2
done
exit 18

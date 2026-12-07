#!/bin/sh
# Boot hook appended to OEM anyka_ipc.sh AFTER normal anyka_ipc launch.
# Never changes Wi-Fi settings or invokes SD update/recovery logic.
PATH=/bin:/sbin:/usr/bin:/usr/sbin:/usr/local/bin:/usr/local/sbin
ROOT=/usr/local/lsc
RUN=/tmp/lsc
mkdir -p "$RUN/logs" "$RUN/state" || exit 1
chmod 700 "$RUN/state" || exit 1
[ -e /tmp/.lsc_spi_hook_started ] && exit 0
: >/tmp/.lsc_spi_hook_started
exec >>"$RUN/logs/boot.log" 2>&1
echo "SD-to-SPI boot hook: $(date)"
# Wait for OEM Wi-Fi stack to establish an IP; DO NOT start or reset Wi-Fi.
i=0
ipaddr=''
while [ "$i" -lt 90 ]; do
    ipaddr="$(ifconfig wlan0 2>/dev/null | sed -n 's/.*inet addr:\([0-9.]*\).*/\1/p')"
    [ -n "$ipaddr" ] && break
    i=$((i+1))
    sleep 2
done
[ -n "$ipaddr" ] || { /bin/sh "$ROOT/scripts/boot-checkpoint.sh" wifi-failed || :; echo "No WLAN IP"; rm -f /tmp/.lsc_spi_hook_started; exit 1; }
/bin/sh "$ROOT/scripts/boot-checkpoint.sh" ip-ready || :
echo "wlan0=$ipaddr"
# Confirm actual booted APP before exposing the final OTA result.
if [ -f /etc/config/alixer-ota-status ]; then
    read state expected < /etc/config/alixer-ota-status
    if [ "$state" = committed ] && [ "${#expected}" = 64 ]; then
        actual=$(sha256sum /dev/mtd7ro | awk '{print $1}')
        if [ "$actual" = "$expected" ]; then
            (umask 077; printf 'booted %s\n' "$actual" > /etc/config/.alixer-ota-status.boot && mv -f /etc/config/.alixer-ota-status.boot /etc/config/alixer-ota-status && sync) || :
        fi
    fi
fi
# Exact behavior of previously working SD Telnet: TCP 24, /bin/sh.
if ! ps 2>/dev/null | grep -v grep | grep -q 'telnetd -p 24'; then
    /sbin/telnetd -p 24 -l /bin/sh >>"$RUN/logs/telnet.log" 2>&1 &
fi
# Start recovery before optional MQTT or capture.
 /bin/sh "$ROOT/scripts/portal-https.sh" "$ipaddr" >>"$RUN/logs/portal_start.log" 2>&1 &
portal_pid=$!
i=0
while [ "$i" -lt 30 ]; do
    netstat -lnt 2>/dev/null | grep -q ':8443 ' && break
    i=$((i+1)); sleep 1
done
if ! netstat -lnt 2>/dev/null | grep -q ':8443 '; then
    kill -TERM "$portal_pid" 2>/dev/null || :
    wait "$portal_pid" 2>/dev/null || :
    echo "Unified HTTPS unavailable; starting signed recovery on same port"
    /bin/sh "$ROOT/scripts/portal-https.sh" "$ipaddr" recovery >>"$RUN/logs/portal_start.log" 2>&1 &
    i=0
    while [ "$i" -lt 30 ]; do
        netstat -lnt 2>/dev/null | grep -q ':8443 ' && break
        i=$((i+1)); sleep 1
    done
fi
netstat -lnt 2>/dev/null | grep -q ':8443 ' || { /bin/sh "$ROOT/scripts/boot-checkpoint.sh" https-failed || :; echo "Recovery HTTPS did not start"; exit 1; }
/bin/sh "$ROOT/scripts/boot-checkpoint.sh" https-ready || :
# Initialize white PWM while disabled, before MQTT can receive commands.
/bin/sh "$ROOT/scripts/pwm-init.sh" >>"$RUN/logs/pwm-init.log" 2>&1 || echo "White PWM unavailable; continuing recovery"
# First boot: use existing OEM credentials and a verified public CA when
# CONFIG has no provisioned TLS profile. No persistent write is required.
if [ ! -e /etc/config/lsc_tls_active.conf ]; then
    echo 'MQTT unprovisioned; use authenticated local settings portal'
fi
/bin/sh "$ROOT/scripts/reload-manager.sh" /etc/config "$ROOT/scripts/boot-tls.sh" "$ROOT/scripts/config-runtime.sh" "$ROOT/bin/mqtt-hardware" "$ROOT/scripts/sync-clock.sh" "$ROOT/scripts/supervise-session.sh" "$RUN/tls_manager.lock" "$RUN/tls_boot.lock" >>"$RUN/logs/mqtt_start.log" 2>&1 &
# Recovery is listening; media is optional and cannot prevent its initial startup.
/bin/sh "$ROOT/scripts/media-supervisor.sh" --boot </dev/null >>"$RUN/logs/media-supervisor.log" 2>&1 &
# Local opt-in only; pending latch prevents automatic retries.
"$ROOT/bin/lsc-ptz" boot-home </dev/null >>"$RUN/logs/ptz-home.log" 2>&1 &
echo 'OTA20 local services dispatched' 

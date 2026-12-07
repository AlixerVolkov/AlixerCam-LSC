#!/bin/sh

PIDFILE=/var/run/wsd_watchdog.pid
LOG=/tmp/lsc/logs/wsd_watchdog.log

if [ -f "$PIDFILE" ]; then
    OLDPID="$(cat "$PIDFILE" 2>/dev/null)"
    if [ -n "$OLDPID" ] && kill -0 "$OLDPID" 2>/dev/null; then
        exit 0
    fi
    rm -f "$PIDFILE"
fi

echo $$ > "$PIDFILE"

cleanup() {
    rm -f "$PIDFILE"
}

trap cleanup EXIT INT TERM

echo "$(date) watchdog started PID=$$" >> "$LOG"

while true; do
    IP="$(ifconfig wlan0 2>/dev/null | \
        sed -n 's/.*inet addr:\([0-9.]*\).*/\1/p')"

    if [ -n "$IP" ]; then
        if ! pgrep wsd_simple_server >/dev/null 2>&1; then
            echo "$(date) wlan0=$IP - starting WSD" >> "$LOG"

            rm -f /var/run/wsd_simple_server.pid

            /usr/local/bin/wsd_simple_server \
                -i wlan0 \
                -x 'http://%s:8080/onvif/device_service' \
                -m LSC3206233 \
                -n LSC \
                -p /var/run/wsd_simple_server.pid \
                -d 3

            sleep 2

            if pgrep wsd_simple_server >/dev/null 2>&1; then
                echo "$(date) WSD started OK" >> "$LOG"
            else
                echo "$(date) WSD start FAILED" >> "$LOG"
            fi
        fi
    fi

    sleep 30
done

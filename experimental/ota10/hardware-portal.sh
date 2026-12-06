#!/bin/sh
# Independent authenticated hardware HTTPS listener. Recovery stays on 8443.
set -eu
PATH=/bin:/sbin:/usr/bin:/usr/sbin
ROOT=/usr/local/lsc
cert=/etc/config/lsc_https_cert.pem
key=/etc/config/lsc_https_key.pem
for d in /etc/config/lsc-https-identity /tmp/lsc/https-identity; do
    if [ -s "$d/cert.pem" ] && [ -s "$d/key.pem" ] && [ ! -L "$d" ]; then
        cert="$d/cert.pem"; key="$d/key.pem"; break
    fi
done
[ -s "$cert" ] && [ -s "$key" ] && [ ! -L "$cert" ] && [ ! -L "$key" ] || exit 1
exec "$ROOT/bin/mqtt-hardware" --hardware-https 0.0.0.0 8444 "$cert" "$key" "$ROOT/web/hardware/index.html"

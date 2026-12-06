#!/bin/sh
# Foreground recovery endpoint, for the LSC candidate only.
# Reuses the existing OTA-enabled executable and existing certificate.
set -eu
umask 077
[ "$#" -eq 1 ] && [ "$1" = --recovery-lab ] || exit 2
root=/usr/local/lsc
dir=/etc/config
helper="$root/scripts/recovery-identity.sh"
service="$root/bin/mqtt_tls_session"
[ -x "$service" ] && [ -f "$helper" ] || exit 3
[ -f "$root/web/experimental/index.html" ] && [ -f "$root/scripts/apply-portal.sh" ] || exit 3
pair=$(sh "$helper" "$dir") || exit 4
cert=$(printf '%s\n' "$pair" | sed -n '1p')
key=$(printf '%s\n' "$pair" | sed -n '2p')
[ -n "$cert" ] && [ -n "$key" ] || exit 4
LSC_STAGE_DIR=/tmp/lsc/settings
mkdir -p "$LSC_STAGE_DIR"
chmod 700 "$LSC_STAGE_DIR"
export LSC_STAGE_DIR
exec "$service" --https 0.0.0.0 8443 "$cert" "$key" "$root/web/experimental/index.html" "$dir" "$root/scripts/apply-portal.sh"

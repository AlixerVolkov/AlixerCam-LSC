#!/bin/sh
# Called only by authenticated HTTPS handler after strict candidate validation.
set -u
[ "$#" -eq 1 ] && [ "$1" = /etc/config ] || exit 2
root=/usr/local/lsc
exec "$root/scripts/config-runtime.sh" apply "$1" "$root/bin/mqtt_tls_session" "$root/scripts/sync-clock.sh" "$root/scripts/supervise-session.sh"

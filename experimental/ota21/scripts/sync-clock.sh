#!/bin/sh
# Experimental one-shot NTP bootstrap; opt-in, local configured peer.
# No default Internet peer; no certificate verification bypass.
set -u
[ "$#" -eq 1 ] || { echo "Usage: sync-clock.sh NTP_PEER" >&2; exit 2; }
peer=$1
case "$peer" in ''|-*|*[!a-zA-Z0-9._-]*) echo "Invalid NTP peer" >&2; exit 2;; esac
command -v timeout >/dev/null 2>&1 || exit 1
command -v ntpd >/dev/null 2>&1 || exit 1
timeout 30 ntpd -n -q -p "$peer" || { echo "NTP synchronization failed" >&2; exit 1; }
now=$(date +%s) || exit 1
case "$now" in ''|*[!0-9]*) exit 1;; esac
[ "$now" -ge 1767225600 ] || { echo "Clock still invalid" >&2; exit 1; }
echo "Clock synchronized; TLS still requires normal certificate validation"

#!/bin/sh
# Read-only identity selection. Never generate or replace a certificate.
set -eu
[ "$#" -eq 1 ] || exit 2
dir=$1
for pair in "$dir/lsc-https-identity" "$dir"; do
    if [ "$pair" = "$dir" ]; then
        cert="$pair/lsc_https_cert.pem"; key="$pair/lsc_https_key.pem"
    else
        cert="$pair/cert.pem"; key="$pair/key.pem"
    fi
    if [ -f "$cert" ] && [ -f "$key" ] && [ -s "$cert" ] && [ -s "$key" ] && [ ! -L "$cert" ] && [ ! -L "$key" ] && [ ! -L "$pair" ]; then
        printf '%s\n%s\n' "$cert" "$key"
        exit 0
    fi
done
echo 'No complete persistent HTTPS identity' >&2
exit 3

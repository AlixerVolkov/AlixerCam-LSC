#!/bin/sh
# Permanent staging entry point. Verification only; never writes SPI.
set -eu
PATH=/bin:/sbin
umask 077
[ "$#" -eq 1 ] || { echo 'Usage: ota-prepare.sh signed-package'; exit 2; }
[ -f "$1" ] && [ ! -L "$1" ] || exit 1
size=$(wc -c < "$1")
[ "$size" -ge 4492 ] && [ "$size" -le 5248392 ] || exit 1
free=$(awk '/^MemAvailable:/{print $2;exit}' /proc/meminfo)
[ "$free" -ge $(( (2*size+1023)/1024+2560 )) ] || { echo 'Insufficient RAM'; exit 1; }
d=/tmp/alixer-ota-stage
mkdir "$d" || { echo 'Existing staging directory; review before reuse'; exit 1; }
trap 'rm -f "$d/worker" "$d/package"; rmdir "$d"' EXIT
cp /usr/alixer-ota/ota-worker "$d/worker"
chmod 700 "$d/worker"
cp "$1" "$d/package"
chmod 600 "$d/package"
"$d/worker" --geometry-check
"$d/worker" --inspect "$d/package"
sha256sum "$d/package"
trap - EXIT
echo 'Signed package staged; no SPI write performed'

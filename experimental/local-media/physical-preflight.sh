#!/bin/sh
# Run only from a manually staged laboratory bundle. No service changes.
set -eu
[ "$#" -eq 1 ] || exit 2
cd "$1"
[ -f SHA256SUMS ] && [ -x ./ipcd-lab ] && [ -d lib ] || exit 3
sha256sum -c SHA256SUMS
echo '=== physical preflight ==='
uname -m
grep -E 'MemTotal|MemAvailable|MemFree' /proc/meminfo
df -k /tmp
for device in /dev/isp-param-0 /dev/v4l-subdev0 /dev/video-0-0 /dev/ion /dev/uio0; do
    [ -c "$device" ] || { echo "Missing device: $device"; exit 4; }
done
[ -s /etc/config/isp_sc2336_mipi_2lane_h3b.conf ] || exit 5
echo '=== executable loader ==='
LD_LIBRARY_PATH="$PWD/lib" LD_BIND_NOW=1 ./ipcd-lab --version
LD_LIBRARY_PATH="$PWD/lib" LD_BIND_NOW=1 ./ipcd-lab --help
echo 'PREFLIGHT_OK: no capture started; no services stopped'

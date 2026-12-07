#!/usr/bin/env bash
# Build the public source, not a flash image. Supply a matching mbedTLS 3.6.8
# static library directory and include tree. Vendor SDK stays local.
set -euo pipefail
src="$(cd "$(dirname "$0")" && pwd)"
mode="${1:-host}"
out="${2:?usage: build.sh host|arm output-directory}"
mkdir -p "$out"; out="$(cd "$out" && pwd)"
: "${MBEDTLS_DIR:?path to mbedTLS 3.6.8 source tree}"
: "${MBEDTLS_LIB_DIR:?path to matching static libraries}"
cc="${CC:-gcc}"
flags=(-std=gnu99 -Os -I"$MBEDTLS_DIR/include")
link=()
if [[ "$mode" == arm ]]; then
 : "${CROSS_GCC:?path to Anyka ARMv5TE uClibc GCC}"
 cc="$CROSS_GCC"
 flags+=(-march=armv5te -mfloat-abi=soft -flto -ffunction-sections -fdata-sections "-DMBEDTLS_CONFIG_FILE=\"$src/mbedtls_config.h\"")
 link+=(-Wl,--gc-sections -s)
elif [[ "$mode" != host ]]; then
 echo "Unknown mode: $mode" >&2; exit 2
fi
cd "$out"
"$cc" "${flags[@]}" -Dmain=mqtt_main -c "$src/mqtt-session.c" -o mqtt.o
"$cc" "${flags[@]}" -c "$src/hardware-https.c" -o https.o
"$cc" "${flags[@]}" -Dmain=ota_worker_main -c "$src/ota-worker.c" -o ota-worker.o
name=mqtt-hardware; [[ "$mode" != host ]] || name=hardware-host
"$cc" "${flags[@]}" "${link[@]}" "$src/hardware-main.c" mqtt.o https.o ota-worker.o -L "$MBEDTLS_LIB_DIR" -lmbedtls -lmbedx509 -lmbedcrypto -o "$name"
if [[ "$mode" == host ]]; then
 "$cc" -std=gnu99 -Os "$src/test-performance.c" -o test-performance
 "$cc" -std=gnu99 -Os "$src/test-states.c" -o test-states
 ./test-performance
 ./test-states
 python3 "$src/test-transport.py"
fi

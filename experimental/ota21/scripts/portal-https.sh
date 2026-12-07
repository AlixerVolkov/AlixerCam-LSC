#!/bin/sh
# Start HTTPS without requiring extra writable flash for server identity.
set -u
root=/usr/local/lsc
dir=/etc/config
run=/tmp/lsc/https-identity
service="$root/bin/mqtt_tls_session"
umask 077
[ "$#" -eq 1 ] || { [ "$#" -eq 2 ] && [ "$2" = recovery ]; } || exit 2
ip=$1
case "$ip" in ''|*[!0-9.]*) exit 2;; esac
cert="$dir/lsc_https_cert.pem"
key="$dir/lsc_https_key.pem"
if [ -s "$dir/lsc-https-identity/cert.pem" ] && [ -s "$dir/lsc-https-identity/key.pem" ] && [ ! -L "$dir/lsc-https-identity" ]; then
    cert="$dir/lsc-https-identity/cert.pem"
    key="$dir/lsc-https-identity/key.pem"
fi
if [ ! -s "$cert" ] || [ ! -s "$key" ]; then
    # Until CONFIG has sufficient free space, use a per-boot identity.
    peer=$(awk '/^ca_pem_begin$/{exit} /^ntp=/{print substr($0,5);exit}' "$dir/lsc_tls_active.conf" 2>/dev/null)
    [ -n "$peer" ] || peer=$(awk '/^ca_pem_begin$/{exit} /^ntp=/{print substr($0,5);exit}' /tmp/lsc/bootstrap/lsc_tls_active.conf 2>/dev/null)
    [ -n "$peer" ] || peer=$(route -n 2>/dev/null | awk '$1=="0.0.0.0" && $2!="0.0.0.0"{print $2;exit}')
    case "$peer" in ''|-*|*[!a-zA-Z0-9.-]*) echo "No NTP peer configured"; exit 1;; esac
    "$root/scripts/sync-clock.sh" "$peer" || exit 1
    # Generate the key on the camera. Persist the pair atomically when space permits.
    permanent="$dir/lsc-https-identity"
    if [ -s "$permanent/cert.pem" ] && [ -s "$permanent/key.pem" ]; then
        cert="$permanent/cert.pem"; key="$permanent/key.pem"
    else
        free=$(df -k "$dir" | awk 'NR==2{print $4}')
        case "$free" in ''|*[!0-9]*) free=0;; esac
        stage="$dir/.lsc-https-identity.$$"
        if [ "$free" -ge 24 ] && [ ! -e "$permanent" ] && mkdir "$stage"; then
            chmod 700 "$stage"
            if "$service" --identity "$ip" "$stage/cert.pem" "$stage/key.pem" && sync && mv "$stage" "$permanent" && sync; then
                cert="$permanent/cert.pem"; key="$permanent/key.pem"
                echo 'Persistent HTTPS identity ready'
            else
                rm -f "$stage/cert.pem" "$stage/key.pem"; rmdir "$stage" 2>/dev/null || :
            fi
        fi
    fi
    if [ ! -s "$cert" ] || [ ! -s "$key" ]; then
    mkdir -p "$run" || exit 1
    chmod 700 "$run" || exit 1
    cert="$run/cert.pem"; key="$run/key.pem"
    if [ ! -s "$cert" ] || [ ! -s "$key" ]; then
        [ ! -e "$cert" ] && [ ! -e "$key" ] || { echo "Incomplete temporary identity"; exit 1; }
        "$service" --identity "$ip" "$cert" "$key" || exit 1
    fi
    fi
fi
[ ! -L "$cert" ] && [ ! -L "$key" ] || exit 1
LSC_STAGE_DIR=/tmp/lsc/settings
mkdir -p "$LSC_STAGE_DIR" || exit 1
chmod 700 "$LSC_STAGE_DIR" || exit 1
export LSC_STAGE_DIR
if [ "${2:-}" = recovery ]; then
    exec "$service" --https 0.0.0.0 8443 "$cert" "$key" "$root/web/experimental/index.html" "$dir" "$root/scripts/apply-portal.sh"
fi
exec "$root/bin/mqtt-hardware" --hardware-https 0.0.0.0 8443 "$cert" "$key" "$root/web/hardware/index.html"

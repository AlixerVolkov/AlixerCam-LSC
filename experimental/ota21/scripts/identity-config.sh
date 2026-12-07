#!/bin/sh
set -eu
umask 077
mode=$1
case "$mode" in
read)
    f=/etc/config/lsc_tls_active.conf
    printf 'hostname=%s\n' "$(hostname)"
    [ -f "$f" ] || exit 0
    awk '$0=="ca_pem_begin"{pem=1;next} pem {if($0 ~ /^-----BEGIN CERTIFICATE-----/) ca=1;next} /^(host|port|user|client|base|ntp|enabled|discovery|transport)=/{print} END{print "ca_present=" (ca?1:0)}' "$f"
    ;;
hostname)
    IFS= read -r name < "$2"
    case "$name" in ''|-*|*-|*[!a-zA-Z0-9-]*) exit 2;; esac
    [ "${#name}" -le 63 ] || exit 2
    [ "$(wc -l < "$2")" = 1 ] || exit 2
    temp=/etc/config/.alixer-hostname.$$
    trap 'rm -f "$temp"' EXIT
    printf '%s\n' "$name" > "$temp"
    sync
    mv -f "$temp" /etc/config/alixer-hostname
    sync
    ;;
apply)
    d=$2
    f="$d/lsc_tls_candidate.conf"
    active=/etc/config/lsc_tls_active.conf
    # Preserve active password only when explicit keep flag and username matches.
    if grep -qx 'password_keep=1' "$f"; then
        [ -f "$active" ] || exit 2
        olduser=$(awk '$0=="ca_pem_begin"{exit} /^user=/{print substr($0,6);exit}' "$active")
        newuser=$(awk '$0=="ca_pem_begin"{exit} /^user=/{print substr($0,6);exit}' "$f")
        [ -n "$olduser" ] && [ "$olduser" = "$newuser" ] || exit 2
        # Both files remain private. No password in process arguments.
        awk 'FNR==NR {if($0=="ca_pem_begin") pem=1; if(!pem&&/^password=/) pw=$0;next} /^password_keep=1$/{next} /^password=$/{if(pw=="")exit 2; print pw;next} {print}' "$active" "$f" > "$d/normalized"
        mv "$d/normalized" "$f"
    fi
    # Empty PEM body means reuse existing CA, including while using TCP.
    if ! awk '$0=="ca_pem_begin"{p=1;next} p&&NF{found=1} END{exit !found}' "$f"; then
        if [ -f "$active" ]; then
            awk 'p{print} $0=="ca_pem_begin"{p=1}' "$active" >> "$f"
        fi
    fi
    export LSC_STAGE_DIR="$d"
    root=/usr/local/lsc
    exec "$root/scripts/config-runtime.sh" apply /etc/config "$root/bin/mqtt-hardware" "$root/scripts/sync-clock.sh" "$root/scripts/supervise-session.sh"
    ;;
*) exit 2;;
esac

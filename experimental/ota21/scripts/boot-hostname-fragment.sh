#!/bin/sh
# Local device identity, before OEM network services.
# Device name is mutable CONFIG data, not firmware identity.
device_name=""
if [ -f /etc/config/alixer-hostname ] && [ ! -L /etc/config/alixer-hostname ]; then
    IFS= read -r device_name < /etc/config/alixer-hostname
elif [ -f /etc/config/lsc_tls_active.conf ]; then
    # Migration: preserve the previously configured client name without changing IDs.
    device_name=$(awk '$0=="ca_pem_begin"{exit} /^client=/{print substr($0,8);exit}' /etc/config/lsc_tls_active.conf)
fi
case "$device_name" in
    ""|-*|*-|*[!a-zA-Z0-9-]*) ;;
    *) [ "${#device_name}" -le 63 ] && /bin/hostname "$device_name" ;;
esac
unset device_name

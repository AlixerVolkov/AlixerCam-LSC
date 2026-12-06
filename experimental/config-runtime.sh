#!/bin/sh
# Experimental config preflight and atomic promotion. Never sources config as code.
# Arguments: MODE (check|apply|run) CONFIG_DIR SERVICE SYNC_SCRIPT SUPERVISOR
# "apply" promotes only after authentication; service restart is separate.
set -u
[ "$#" -eq 5 ] || exit 2
mode=$1; dir=$2; service=$3; sync=$4; supervisor=$5
case "$mode" in check|apply|run) ;; *) exit 2;; esac
umask 077
runtime=$(mktemp -d /tmp/lsc-runtime.XXXXXX) || exit 1
stage=''; lock=''; child=''
cleanup() {
    [ -z "$child" ] || { kill -TERM "$child" 2>/dev/null || :; wait "$child" 2>/dev/null || :; }
    [ -z "$stage" ] || rm -f "$stage"
    [ -z "$lock" ] || rmdir "$lock" 2>/dev/null || :
    rm -f "$runtime/config" "$runtime/ca.pem" "$runtime/password"
    rmdir "$runtime" 2>/dev/null || :
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
case "$mode" in
    run) source="$dir/lsc_tls_active.conf";;
    *) source="$dir/lsc_tls_candidate.conf";;
esac
if [ "$mode" = apply ]; then
    mkdir "$dir/.lsc_tls_apply_lock" 2>/dev/null || { echo "Apply already running" >&2; exit 1; }
    lock="$dir/.lsc_tls_apply_lock"
fi
[ -f "$source" ] && [ ! -L "$source" ] || exit 2
cp "$source" "$runtime/config" || exit 1
# Validate exact keys and one PEM marker, then extract individual values.
awk '
BEGIN { split("host port user password client base ntp enabled discovery",a," "); for(i in a) allowed[a[i]]=1 }
$0=="ca_pem_begin" && !pem { pem=1; next }
pem { next }
{ n=index($0,"="); if(!n) { bad=1; next }; k=substr($0,1,n-1); if(!(k in allowed)||seen[k]++) bad=1 }
END { for(k in allowed) if(seen[k]!=1) bad=1; exit (bad||!pem) }
' "$runtime/config" || exit 2
get() { awk -v key="$1" '$0=="ca_pem_begin"{exit} index($0,key "=")==1{print substr($0,length(key)+2);exit}' "$runtime/config"; }
host=$(get host); port=$(get port); user=$(get user); client=$(get client)
base=$(get base); ntp=$(get ntp); enabled=$(get enabled); discovery=$(get discovery)
case "$host" in ''|-*|*[!a-zA-Z0-9.-]*) exit 2;; esac
case "$ntp" in ''|-*|*[!a-zA-Z0-9.-]*) exit 2;; esac
case "$client" in ''|*[!a-zA-Z0-9_-]*) exit 2;; esac
[ "${#client}" -le 23 ] || exit 2
case "$base" in ''|/*|*/|*//*|*[!a-zA-Z0-9_/-]*) exit 2;; esac
case "$user" in ''|*[!a-zA-Z0-9._@-]*) exit 2;; esac
[ "$port" = 8883 ] || exit 2
case "$enabled:$discovery" in 0:0|0:1|1:0|1:1) ;; *) exit 2;; esac
# printf avoids adding a newline to the MQTT password.
password=$(get password); [ -n "$password" ] || exit 2
printf '%s' "$password" > "$runtime/password" || exit 1
unset password
awk 'pem{print} $0=="ca_pem_begin"{pem=1}' "$runtime/config" > "$runtime/ca.pem" || exit 1
[ -s "$runtime/ca.pem" ] || exit 2
if [ "$enabled" = 1 ]; then
    "$sync" "$ntp" || exit 1
    if [ "$mode" != run ]; then
        "$service" "$host" "$port" "$runtime/ca.pem" "lsc-check-$$" "$user" "$runtime/password" "$base/status/online" "$base/cmd/ptz" --check || exit 1
    fi
fi
case "$mode" in
    check) echo "Configuration preflight accepted";;
    apply)
        stage=$(mktemp "$dir/.lsc_tls_active.XXXXXX") || exit 1
        cat "$runtime/config" > "$stage" || exit 1
        mv -f "$stage" "$dir/lsc_tls_active.conf" || exit 1
        stage=''
        echo "Configuration promoted; restart pending"
        ;;
    run)
        [ "$enabled" = 1 ] || exit 0
        set -- "$service" "$host" "$port" "$runtime/ca.pem" "$client" "$user" "$runtime/password" "$base/status/online" "$base/cmd/ptz"
        [ "$discovery" = 0 ] || set -- "$@" "$client"
        "$supervisor" "$@" & child=$!
        wait "$child"; rc=$?; child=''; exit "$rc"
        ;;
esac

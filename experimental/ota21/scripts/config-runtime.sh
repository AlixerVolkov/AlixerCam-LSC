#!/bin/sh
# Experimental config preflight and atomic promotion. Never sources config as code.
# Arguments: MODE (check|apply|run) CONFIG_DIR SERVICE SYNC_SCRIPT SUPERVISOR
# "apply" promotes only after authentication; service restart is separate.
set -u
[ "$#" -eq 5 ] || exit 2
mode=$1; dir=$2; service=$3; sync=$4; supervisor=$5
case "$mode" in check|apply|run) ;; *) exit 2;; esac
umask 077
runtime=/tmp/lsc-runtime.$$
mkdir "$runtime" 2>/dev/null || exit 1
stage=''; stage_dir=''; lock=''; child=''
cleanup() {
    [ -z "$child" ] || { kill -TERM "$child" 2>/dev/null || :; wait "$child" 2>/dev/null || :; }
    [ -z "$stage" ] || rm -f "$stage"
    [ -z "$stage_dir" ] || rmdir "$stage_dir" 2>/dev/null || :
    [ -z "$lock" ] || rmdir "$lock" 2>/dev/null || :
    rm -f "$runtime/config" "$runtime/ca.pem" "$runtime/password"
    rmdir "$runtime" 2>/dev/null || :
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
case "$mode" in
    run) source="$dir/lsc_tls_active.conf";;
    *) source="${LSC_STAGE_DIR:-$dir}/lsc_tls_candidate.conf";;
esac
if [ "$mode" = apply ]; then
    if [ "$dir" = /etc/config ]; then lock_path=/tmp/lsc/settings-apply.lock; else lock_path="$dir/.lsc_tls_apply_lock"; fi
    mkdir "$lock_path" 2>/dev/null || { echo "Apply already running" >&2; exit 1; }
    lock="$lock_path"
fi
[ -f "$source" ] && [ ! -L "$source" ] || exit 2
cp "$source" "$runtime/config" || exit 1
# Validate exact keys and one PEM marker, then extract individual values.
awk '
BEGIN { split("host port user password client base ntp enabled discovery",a," "); for(i in a) allowed[a[i]]=1; allowed["transport"]=1 }
$0=="ca_pem_begin" && !pem { pem=1; next }
pem { next }
{ n=index($0,"="); if(!n) { bad=1; next }; k=substr($0,1,n-1); if(!(k in allowed)||seen[k]++) bad=1 }
END { for(k in allowed) if(k!="transport"&&seen[k]!=1) bad=1; exit (bad||!pem) }
' "$runtime/config" || exit 2
get() { awk -v key="$1" '$0=="ca_pem_begin"{exit} index($0,key "=")==1{print substr($0,length(key)+2);exit}' "$runtime/config"; }
host=$(get host); port=$(get port); user=$(get user); client=$(get client)
base=$(get base); ntp=$(get ntp); enabled=$(get enabled); discovery=$(get discovery)
transport=$(get transport); transport=${transport:-tls}
case "$transport" in tls|tcp) ;; *) exit 2;; esac
export LSC_MQTT_TRANSPORT="$transport"
case "$host" in ''|-*|*[!a-zA-Z0-9.-]*) exit 2;; esac
case "$ntp" in ''|-*|*[!a-zA-Z0-9.-]*) exit 2;; esac
case "$client" in ''|*[!a-zA-Z0-9_-]*) exit 2;; esac
[ "${#client}" -le 23 ] || exit 2
case "$base" in ''|/*|*/|*//*|*[!a-zA-Z0-9_/-]*) exit 2;; esac
case "$user" in *[!a-zA-Z0-9._@-]*) exit 2;; esac
case "$port" in ''|*[!0-9]*) exit 2;; esac
[ "${#port}" -le 5 ] && [ "$port" -ge 1 ] && [ "$port" -le 65535 ] || exit 2
case "$enabled:$discovery" in 0:0|0:1|1:0|1:1) ;; *) exit 2;; esac
# printf avoids adding a newline to the MQTT password.
password=$(get password)
if [ -n "$user" ]; then [ -n "$password" ] || exit 2; else [ -z "$password" ] || exit 2; fi
printf '%s' "$password" > "$runtime/password" || exit 1
unset password
awk 'pem{print} $0=="ca_pem_begin"{pem=1}' "$runtime/config" > "$runtime/ca.pem" || exit 1
# Validate CA format and trust-anchor constraints even if MQTT is disabled.
if [ -s "$runtime/ca.pem" ]; then
    if grep -q '[^[:space:]]' "$runtime/ca.pem"; then
        awk '
        {sub(/\r$/,"")}
        /^-----BEGIN CERTIFICATE-----$/{if(open||++count>4)bad=1;open=1;next}
        /^-----END CERTIFICATE-----$/{if(!open)bad=1;open=0;next}
        /^[[:space:]]*$/{next}
        {if(!open||$0 !~ /^[A-Za-z0-9+\/=]+$/)bad=1}
        END{exit (bad||open||count<1)}
        ' "$runtime/ca.pem" || exit 2
        "$service" --check-ca "$runtime/ca.pem" || exit 2
    else
        [ "$transport" = tcp ] || exit 2
    fi
else
    [ "$transport" = tcp ] || exit 2
fi
if [ "$enabled" = 1 ]; then
    if [ "$transport" = tls ]; then "$sync" "$ntp" || exit 1; fi
    if [ "$mode" != run ]; then
        "$service" "$host" "$port" "$runtime/ca.pem" "lsc-check-$$" "$user" "$runtime/password" "$base/status/online" "$base/cmd/ptz" --check || exit 1
    fi
fi
case "$mode" in
    check) echo "Configuration preflight accepted";;
    apply)
        if [ -f "$dir/lsc_tls_active.conf" ] && cmp -s "$runtime/config" "$dir/lsc_tls_active.conf"; then
            echo "Configuration unchanged; no flash write or restart"; exit 0
        fi
        if [ "$dir" = /etc/config ]; then
            free=$(df -k "$dir" | awk 'NR==2{print $4}')
            case "$free" in ''|*[!0-9]*) exit 1;; esac
            bytes=$(wc -c < "$runtime/config") || exit 1
            need=$((8+(bytes+1023)/1024))
            [ "$free" -ge "$need" ] || { echo "Insufficient CONFIG flash reserve" >&2; exit 1; }
        fi
        stage_dir="$dir/.lsc_tls_stage.$$"
        if ! mkdir "$stage_dir" 2>/dev/null; then stage_dir=''; exit 1; fi
        stage="$stage_dir/config"
        cat "$runtime/config" > "$stage" || exit 1
        if [ "$dir" = /etc/config ]; then sync || exit 1; fi
        mv -f "$stage" "$dir/lsc_tls_active.conf" || exit 1
        if [ "$dir" = /etc/config ]; then sync || exit 1; fi
        stage=''
        echo "Configuration promoted; restart pending"
        ;;
    run)
        [ "$enabled" = 1 ] || exit 0
        set -- "$service" "$host" "$port" "$runtime/ca.pem" "$client" "$user" "$runtime/password" "$base/status/online" "$base/cmd/ptz"
        if [ "$discovery" = 1 ]; then
            identity="$client"
            if [ "$dir" = /etc/config ]; then
                ident=/etc/config/alixer-discovery-id
                if [ ! -e "$ident" ]; then
                    (umask 077; printf '%s\n' "$client" > "$ident.$$" && mv "$ident.$$" "$ident" && sync) || exit 1
                fi
                [ -f "$ident" ] && [ ! -L "$ident" ] || exit 2
                IFS= read -r identity < "$ident" || exit 2
                case "$identity" in ''|*[!a-zA-Z0-9_-]*) exit 2;; esac
                [ "${#identity}" -le 64 ] || exit 2
            fi
            set -- "$@" "$identity"
        fi
        export LSC_LEGACY_ENABLE=1
        export LSC_CONTROL_ENABLE=1 LSC_LIGHTS_ONLY=0
        "$supervisor" "$@" & child=$!
        wait "$child"; rc=$?; child=''; exit "$rc"
        ;;
esac

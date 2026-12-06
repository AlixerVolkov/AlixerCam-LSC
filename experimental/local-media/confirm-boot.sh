#!/bin/sh
# Laboratory helper: only confirms a committed APP after exact readback.
# Does not write flash directly. Status file resides in persistent CONFIG.
set -eu
umask 077
[ "$#" -eq 3 ] && [ "$1" = --confirm-lab ] || exit 2
status=$2
app=$3
[ -f "$status" ] && [ ! -L "$status" ] || exit 3
read -r state expected extra < "$status" || exit 3
[ "$state" = committed ] || exit 0
[ -z "$extra" ] && [ "${#expected}" -eq 64 ] || exit 4
case "$expected" in *[!0-9a-f]*) exit 4;; esac
actual=$(sha256sum "$app") || exit 5
actual=${actual%% *}
[ "$actual" = "$expected" ] || exit 6
# Unique temporary directory on the same filesystem for atomic replacement.
tmp=$(mktemp -d "${status}.confirm.XXXXXX") || exit 7
trap 'rm -f "$tmp/status"; rmdir "$tmp"' 0
printf 'booted %s\n' "$actual" > "$tmp/status"
# Refuse to overwrite a changed state.
[ "$(cat "$status")" = "committed $expected" ] || exit 8
sync
mv -f "$tmp/status" "$status"
sync

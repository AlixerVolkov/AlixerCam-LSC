#!/bin/sh
[ "$#" -eq 1 ] && [ "$1" = --trial ] || exit 2
exec /bin/sh /usr/local/lsc/scripts/media-supervisor.sh --manual

#!/bin/sh
# Legacy launcher; existing build commands still work.
set -eu
BASE=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
exec "$BASE/rebuild-minibanana.sh" "$@"

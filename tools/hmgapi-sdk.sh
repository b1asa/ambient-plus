#!/bin/sh
# Builds HMG-API's mod SDK from the HMG-API checkout (HMGAPI_DIR), for test/mod_engine_test.sh, and prints its folder.
# Built outside this project (AP_HMGAPI_OUT, default ~/.cache/ambient-plus/hmgapi-out): HMG-API's build puts its output
# folder on Java classpaths, which a ':' in the path (as in this project's) would split.
# Ambient+ has no native patches, so where HMG-API's lpatch can't be built here (it needs lld), a stand-in that
# always fails takes its place: the engine test never runs it.
set -e
H=$(cd "${HMGAPI_DIR:?set HMGAPI_DIR to an HMG-API checkout}" && pwd)
O=${AP_HMGAPI_OUT:-$HOME/.cache/ambient-plus/hmgapi-out}
case "$O" in *:*) echo "hmgapi-sdk: $O has a ':' (Java classpaths would split it)"; exit 1 ;; esac
mkdir -p "$O"
if [ ! -x "$O/lpatch-host" ]; then
    if ! (cd "$H" && OUT="$O" sh build.sh lpatch) >/dev/null 2>&1; then
        printf '#!/bin/sh\necho "lpatch stand-in (not built here: no lld)" >&2\nexit 1\n' > "$O/lpatch-host"
        chmod +x "$O/lpatch-host"
    fi
fi
(cd "$H" && OUT="$O" sh build.sh sdk) >/dev/null
echo "$O/sdk"

# source tools/dev-env.sh — the toolchain this checkout is built and tested with on the Mac.
#   ziglang + numpy in a venv outside the project folder (its path has a ':', which venvs refuse),
#   the Android SDK, an HMG-API checkout beside this one, and signing keys kept outside the repo.
# Then: ./build.sh test
_ap_here=$(cd "$(dirname "${BASH_SOURCE[0]:-${(%):-%x}}")/.." && pwd)
AP_VENV=${AP_VENV:-$HOME/.venvs/reactive-lights}
if [ ! -x "$AP_VENV/bin/python3" ]; then
    python3 -m venv "$AP_VENV" && "$AP_VENV/bin/pip" install -q "ziglang==0.17.1" "numpy==2.5.5"
fi
export PATH="$AP_VENV/bin:$PATH"
export ANDROID_HOME=${ANDROID_HOME:-$HOME/Library/Android/sdk}
export HMGAPI_DIR=${HMGAPI_DIR:-$_ap_here/../HMG-API}
export HMGAPI_KEY=${HMGAPI_KEY:-$_ap_here/../keys/author.key}
export AP_APP_KEYSTORE=${AP_APP_KEYSTORE:-$_ap_here/../keys/ambient-plus-app.keystore}
# HMG-API's mod SDK, for the engine test (tools/hmgapi-sdk.sh builds it)
for _d in "$HOME/.cache/ambient-plus/hmgapi-out/sdk"; do
    [ -z "${HMGAPI_SDK:-}" ] && [ -d "$_d" ] && export HMGAPI_SDK=$_d
done; unset _d
[ -d "$HMGAPI_DIR" ] || echo "dev-env: no HMG-API checkout at $HMGAPI_DIR (git clone https://github.com/Open-HMG/HMG-API)"
[ -f "$HMGAPI_KEY" ] || echo "dev-env: no mod signing key at $HMGAPI_KEY (see docs/BUILDING.md)"
unset _ap_here

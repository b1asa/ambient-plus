#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Every part of test/test_lamp.c side by side: they play music in real time, over a minute one after another.
#   test/lamp_parts.sh build/test_lamp
set -u
BIN=$1
OUT=$(mktemp -d "${TMPDIR:-/tmp}/ap-parts.XXXXXX"); trap 'rm -rf "$OUT"' EXIT
PARTS=("logic" "songs auto" "songs beat" "timing beat" "timing auto" "timing rainbow" "fast changes")
PIDS=()
for i in "${!PARTS[@]}"; do
    # shellcheck disable=SC2086
    "$BIN" ${PARTS[$i]} > "$OUT/$i" 2>&1 &
    PIDS+=($!)
done
failed=0
for i in "${!PARTS[@]}"; do wait "${PIDS[$i]}" || failed=1; cat "$OUT/$i"; done
exit $failed

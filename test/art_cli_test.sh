#!/bin/bash
# Album artwork colours, end to end on the Mac: the host build's --analyze runs the real decoder child, palette and
# drive() over the synthetic song with each test cover. ./build.sh test runs it after building build/ambientd-host.
#   test/art_cli_test.sh [build/ambientd-host] [build/song.raw]
set -u
BIN=${1:-build/ambientd-host}; SONG=${2:-build/song.raw}
T=$(mktemp -d "${TMPDIR:-/tmp}/ap-art.XXXXXX"); trap 'rm -rf "$T"' EXIT
fails=0; checks=0
check() { checks=$((checks + 1)); if [ "$2" != "$3" ]; then fails=$((fails + 1)); echo "FAIL: $1: got [$2], want [$3]"; fi; }

conf() {   # conf <name> key=value...: a settings dir
    local d="$T/$1"; shift; mkdir -p "$d"
    for kv in "$@"; do echo "${kv#*=}" > "$d/${kv%%=*}"; done
    echo "$d"
}
export AP_FAST=25      # every colour is sent: without the pacing of fast light changes
run() { "$BIN" --analyze "$SONG" "$@" 2>&1; }
dry() { grep -o 'DRY rgb [0-9 ]*' | sort; }
# the wheel indexes of the cover's palette, from the "artwork: ..." line
art_idx() { grep -m1 'artwork' | grep -o '#[0-9]*' | tr -d '#' | sort -n | tr '\n' ' '; }
# the wheel indexes the music modes sent (debug logs "colour #N: r g b")
sent_idx() { grep -o 'colour #[0-9]*[: ]' | grep -o '[0-9]*' | sort -n | uniq | tr '\n' ' '; }
subset() { for i in $1; do case " $2 " in *" $i "*) ;; *) echo no; return; esac; done; echo yes; }

for pal in kia hyundai; do
    for mode in spectrum beat pulse; do
        d=$(conf "$pal-$mode" mode=$mode palette=$pal debug=1 flash_on_beat=1)
        for cover in two.png sunset.jpg photo.jpg accent.png alpha.png; do
            out=$(run "$d" "test/art/$cover")
            want=$(echo "$out" | art_idx); got=$(echo "$out" | sent_idx)
            check "$pal $mode $cover: colours sent are the cover's ($want)" "$(subset "$got" "$want")" yes
            [ -n "$got" ] || check "$pal $mode $cover: some colour sent" none some
        done
        # the dominant colour leads: pulse shows only it, spectrum gives it the lowest bands
        out=$(run "$d" test/art/two.png)
        first=$(echo "$out" | grep -m1 'artwork' | grep -o '#[0-9]*' | head -1 | tr -d '#')
        [ $mode = pulse ] && check "$pal pulse two.png: only the dominant colour" "$(echo "$out" | sent_idx)" "$first "
        # a black-and-white cover lights white, the Kia wheel's #35 (255,255,255), and what goes with it (Pulse, which
        # shows a cover's first colour only, just white). The Hyundai wheel has no white, so there it's a cover with no
        # usable colour
        base=$(run "$d" | dry | shasum)
        out=$(run "$d" test/art/mono.jpg)
        if [ $pal = kia ]; then
            want=$(echo "$out" | art_idx); got=$(echo "$out" | sent_idx)
            check "kia $mode mono.jpg: white and two colours" "$(echo "$want" | wc -w | tr -d ' ') $(subset 35 "$want")" "3 yes"
            [ $mode = pulse ] && want="35 "
            check "kia $mode mono.jpg: colours sent are the cover's ($want)" "$(subset "$got" "$want")" yes
            [ $mode = beat ] || check "kia $mode mono.jpg: white shows" "$(subset 35 "$got")" yes
        else
            check "hyundai $mode mono.jpg: falls back to the preset" "$(echo "$out" | dry | shasum)" "$base"
        fi
        # broken covers: exactly the preset's own lamp commands
        for cover in bad/truncated.jpg bad/notimage.jpg bad/fakemagic.jpg bad/bomb.png bad/toomany.png bad/cover.gif; do
            out=$(run "$d" "test/art/$cover")
            check "$pal $mode $cover: falls back to the preset" "$(echo "$out" | dry | shasum)" "$base"
        done
    done
done

# what the log says about unusable covers
check "grey cover explained" "$(run "$(conf g mode=spectrum)" test/art/mono.jpg | grep -c 'white for black, white or grey artwork')" 1
check "grey cover, no white on the wheel, explained" "$(run "$(conf gh mode=spectrum palette=hyundai)" test/art/mono.jpg | grep -c 'and no white on this wheel')" 1
check "broken cover explained" "$(run "$(conf b mode=spectrum)" test/art/bad/truncated.jpg | grep -c 'artwork not used: decode failed')" 1
check "huge cover refused" "$(run "$(conf h mode=spectrum)" test/art/bad/toomany.png | grep -c 'too large (4000x4000)')" 1
check "missing cover" "$(run "$(conf m mode=spectrum)" "$T/none.jpg" | grep -c 'artwork not used: unreadable')" 1

# art_max_colors and the drive-mode colour (Pulse with -2 keeps the car's drive-mode colour: no RGB at all)
out=$(run "$(conf one mode=spectrum art_max_colors=1 debug=1)" test/art/sunset.jpg)
check "art_max_colors=1: one colour" "$(echo "$out" | sent_idx | wc -w | tr -d ' ')" 1
out=$(run "$(conf dm mode=pulse pulse_color=-2 debug=1)" test/art/sunset.jpg)
check "pulse in the drive-mode colour ignores the cover" "$(echo "$out" | dry | grep -c rgb)" 0

# a big (2500x2500) cover decodes, within the time a track change allows
s=$(date +%s); out=$(run "$(conf big mode=beat debug=1)" test/art/big.png); e=$(date +%s)
check "big cover: two colours" "$(echo "$out" | art_idx | wc -w | tr -d ' ')" 2
[ $((e - s)) -le 5 ] || check "big cover run time ($((e - s)) s)" slow fast

echo "artwork CLI tests: $checks checks, $fails failed"
[ $fails = 0 ]

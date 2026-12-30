#!/bin/sh
# Tests that need no board. Usage: tests/run.sh [mdns|icy|mp3|stations|page]...
cd "$(dirname "$0")/.." || exit 1
out=$(mktemp -d) || exit 1
trap 'rm -rf "$out"' EXIT
helix=managed_components/chmorgan__esp-libhelix-mp3/libhelix-mp3
cc="gcc -g -O1 -Wall -Wextra -Wno-sign-compare -fsanitize=address -Imain -Itests/host"
failed=0

run() {
    case $1 in
    mdns) $cc -fsanitize=undefined tests/host/test_mdns.c main/mdns_answer.c -o "$out/mdns" && "$out/mdns" ;;
    icy) $cc -fsanitize=undefined tests/host/test_icy.c main/icy.c -o "$out/icy" && "$out/icy" ;;
    mp3)
        [ -d $helix ] || { echo "run idf.py build first, to download the MP3 decoder"; return 1; }
        # the warnings of the decoder are not ours to fix
        gcc -g -O1 -w -fsanitize=address -include tests/host/helix_pc.h -I$helix/pub -I$helix/real -r -nostdlib \
            $helix/*.c $helix/real/*.c -o "$out/helix.o" &&
            $cc -I$helix/pub -Icomponents/audio_stream tests/host/test_mp3.c components/audio_stream/mp3_stream.c "$out/helix.o" -o "$out/mp3" && "$out/mp3" ;;
    stations)
        $cc -Wno-format-truncation -fsanitize=undefined -Itests/host/fake -Icomponents/bt_speaker/include '-DCONFIG_WEBRADIO_EXTRA_STATION_URL=""' tests/host/test_stations.c \
            -o "$out/stations" && "$out/stations" ;;
    page) python3 tests/page.py ;;
    *) echo "unknown test"; return 1 ;;
    esac
}

for t in ${*:-mdns icy mp3 stations page}; do
    if run "$t"; then echo "ok      $t"; else echo "FAILED  $t"; failed=1; fi
done
exit $failed

# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Overview

ESP-IDF project (Bluedroid, Classic Bluetooth) in which the ESP32 acts as an A2DP **source** and plays audio received over Wi-Fi on a Bluetooth speaker. The audio comes from MP3 web radios, controlled from a phone through a web page. It connects to the speaker by configured MAC or, if that is empty, by name. Derived from Espressif's `a2dp_source` example. Developed and tested on ESP32 with ESP-IDF 6.1.0; the ESP32-S31 (preview target) builds only with `CONFIG_PARTITION_TABLE_CUSTOM=y` and 16 MB of flash instead of the partition table in `sdkconfig.defaults.esp32s31`, and has never run on a board.

## Commands

If `idf.py` is not on the PATH, activate the environment first: `source ~/.espressif/tools/activate_idf_v6.1.sh`.

```
idf.py build
idf.py -p PORT flash monitor     # Ctrl-] exits the monitor
idf.py menuconfig                # target speaker name and SSP: "Web Radio"
idf.py set-target esp32          # regenerates sdkconfig, discarding local menuconfig changes
```

Tests (there is no lint setup; `sdkconfig.ci.test` only overrides the peer name for Espressif's CI):

```
tests/run.sh                     # on the PC: C modules (gcc, ASan) and the web page (Chrome, fake board)
tests/run.sh icy                 # only one: mdns, icy, mp3, stations or page
tests/board.py /dev/ttyUSB0      # with the board and the speaker on; restarts the board
tests/check_private.py           # before every commit: no Wi-Fi or speaker data in what is staged
```

The connection to the speaker (`components/bt_speaker`) is only covered by `board.py`. Losing the link, or turning the speaker off and on, must be tried by hand.

## Configuration

- `sdkconfig.defaults` only seeds a new `sdkconfig`; editing it does not change an existing one. Persistent settings should go in both.
- `CONFIG_WEBRADIO_SPEAKER_NAME` (default `ESP_SPEAKER`) must match the sink's advertised name exactly.
- `CONFIG_WEBRADIO_SPEAKER_ADDR`, when set, skips discovery: the app starts in UNCONNECTED and connects to that MAC about 1 s later. The name is then unused.
- `CMakeLists.txt` sets `MINIMAL_BUILD`, so a newly used ESP-IDF component must be added to `PRIV_REQUIRES` in the `CMakeLists.txt` of the component that uses it.

- `CONFIG_WEBRADIO_WIFI_SSID` empty means no Wi-Fi: the app plays the test tone. The Wi-Fi password lives only in `sdkconfig` as plain text; do not copy it to `sdkconfig.defaults` or print it. The repository is public: the speaker name and MAC also stay only in `sdkconfig`.

## Architecture

**Parts**: `components/bt_speaker` is everything about Bluetooth, and knows nothing about the rest of the project: no `CONFIG_WEBRADIO_*`, no Wi-Fi, no texts for the user. It is meant to be reused, so keep it that way. Its only public header is `bt_speaker.h`: the application gives it the speaker and a function that supplies PCM, and gets events. Inside, `connection.c` has the state machine, `codec.c` the SBC configuration, and `volume.c` AVRCP. `components/audio_stream` is the path of the audio, `radio.c` receives the station, and `main.c` only puts the parts together. `texts.c` and `texts.h` have every text (Portuguese) that the user reads, except the page and the stations: the logic uses codes, such as `radio_error_t`.

**Task dispatch (`bt_app_core.c`)**: A2DP and AVRCP callbacks do not do the work themselves. They call `bt_app_work_dispatch()`, which copies the params to the heap and queues them (10 entries) for `BtAppTask`, which runs the handler and frees the copy. The copy is shallow: event params containing pointers need a `p_copy_cback`, with a matching `p_free_cback`.

The exceptions are:
- `bt_app_gap_cb` (discovery, pairing) runs directly in the Bluetooth stack's callback context and also writes `s_a2d_state`, so that state is modified from two tasks.
- `bt_app_a2d_data_cb` is called by the stack to fetch PCM and must not block. It calls `read_pcm` of the configuration: `audio_stream_read()` or, without Wi-Fi configured, `test_tone_read()` (441 Hz). The format is 16-bit, 44.1 kHz, stereo, matching the preferred codec configuration.

**State machine (`connection.c`)**: `bt_app_av_sm_hdlr` dispatches on `s_a2d_state` and receives both A2DP events and `BT_APP_HEART_BEAT_EVT`, posted by a 1 s timer. `s_wait` counts the heartbeats left until the next action in the current state:

- DISCOVERING → DISCOVERED → CONNECTING happens in the GAP callback. A device is accepted only if its Class of Device has the Rendering bit **and** its EIR name matches. Discovery restarts until one is found.
- UNCONNECTED waits for a call from the speaker (connectable) and, after a few seconds, calls the saved address, without rediscovering (CONNECTING, not connectable). The two alternate and must never overlap: when the calls crossed, Bluedroid lost track of the link and every later attempt failed with `Conn Exists`. If attempts fail without any link event, `attempt_failed()` sends `BT_SPEAKER_STUCK`, and `main.c` restarts the board, which is the only thing that clears that state.
- Being connectable matters: the speaker used in the tests calls the board when it loses the link and does not answer meanwhile. Refusing it (upstream behaviour) made reconnection take 30-80 s. Only the chosen speaker is accepted (`is_peer()`), and pairing requests from others are refused.
- CONNECTED has a sub-state, `s_media_state` (IDLE → STARTING → STARTED), handled in `bt_app_av_media_proc`. Streaming is continuous; if the sink suspends it, does not confirm the start, or audio stops being requested, it is started again (`media_failed()`), and after 4 failures in a row the connection is made again. The upstream demo cycle (suspend, disconnect and reconnect after ~100 s) was removed.

`bt_events.c` keeps the latest connection events in RAM, with the disconnection reason, and `GET /log` shows them without the serial port. They are lost on a restart.

The task watchdog restarts the board after 30 s, not the default 5: four clients loading the page non-stop can starve the idle task for more than 5 s. It only notices a task that keeps one core busy, such as the Bluetooth ones, pinned to core 0: a busy loop in the web server, which moves between cores, went unnoticed, and so would a task that waits forever.

A new A2DP event must be handled in every state handler where it can arrive, otherwise it is logged as "unhandled event".

**Audio path (`components/audio_stream`)**: also reusable and independent of the rest. `radio_task` is the only writer of its stream buffer and `audio_stream_read()`, called from the BTC task, the only reader, which is why only the reader may empty it (`audio_stream_flush()` just asks for it). MP3 is buffered compressed and decoded (Helix, managed component) in the BTC task, whose default 3 KB stack leaves about 2 KB unused. RAM is the limiting resource on this board (no PSRAM). Wi-Fi sustains only ~41 kB/s while Bluetooth is streaming. Opening the serial port resets the board. A former mode that played the PC audio over TCP is in the git history, up to commit 3c0264f.

**Mute (`audio_stream.c`)**: only zeroes the PCM; the station goes on. It survives a restart in RTC memory, because `main.c` restarts the board by itself when Bluetooth is stuck. There is no pause because the buffer holds only ~1 s of music, and a sleep timer was tried and dropped at the user's request.

**Stations (`station_list.c`)**: the list, the favorites and which station is chosen, in NVS; it knows nothing about playing. Numbered as: those of `stations.h`, up to 10 favorites, and one custom station chosen by address (`CONFIG_WEBRADIO_EXTRA_STATION_URL` is its initial value). Favorites are read from NVS on demand, not cached, to save RAM. Adding or removing one renumbers the stations without interrupting the music, so `radio.c` looks up the chosen one again on every connection, and the page sends `station_list_version()` with each edit.

**Web radio (`radio.c`)**: connects to the chosen station. The button and the web page call `radio_select()`, `radio_next()` or `radio_play_url()`, never `station_list_select*()` directly, because those also clear the error and the mute; `radio_task` notices the new `station_list_choice()` and reconnects. `icy.c` removes the song titles (ICY metadata) from the stream before it is buffered; the text is UTF-8 or Latin-1 depending on the station. Only plain HTTP, MP3 at 44.1 kHz; HTTPS is disabled in `sdkconfig.defaults` for lack of memory. Anything else sets `radio_error()`, shown on the page. The radio does not know the button nor the page: `main.c` starts them.

`icy.c`, `mp3_stream.c` and `station_list.c` are tested on the PC: the first has no ESP-IDF dependency, the second uses a portable replacement for Helix's `assembly.h`, and the third the fake NVS of `tests/host/fake`.

**Web page (`web.c`, `index.html`, `radio.h`)**: port 80. The page is embedded in the firmware and polls `/status` every 3 s. Station search runs in the browser, which queries the Radio Browser catalog directly; the board only gets `POST /play` (address and name, one per line). The time of the song is estimated in the page too: `elapsed` in `/status` (-1 if the song had started before the station was opened), the SomaFM song list for the start, and the iTunes search for the length, accepted only if artist and title match. Omit `countrycode` to search all countries: an empty value matches only stations without a country. The POST routes require the `X-Radio` header, which stops other sites from controlling the board. It is embedded compressed (gzip, see `main/CMakeLists.txt`).

**Memory**: the Bluetooth stack allocates 4 KB blocks for the audio and silently drops audio when there is none, which `underruns` does not count: after any change, load the page from two clients while playing and look for `malloc failed` in the serial log, besides the free heap and largest block in the `RADIO: received` line. `wait_for_memory()` in `web.c` holds the page back for this reason, and the Wi-Fi and TCP buffers in `sdkconfig.defaults` are small. Two clients in normal use are fine; four loading the page non-stop still cause drops.

**Name on the network (`local_name.c`, `mdns_answer.c`)**: a minimal mDNS responder for `http://<CONFIG_WEBRADIO_HOSTNAME>.local`, running in lwIP callbacks. The `espressif/mdns` component was tried and took ~8 KB of RAM. It does not detect name conflicts. `mdns_answer.c` has no ESP-IDF dependency and is tested on the PC.

**Codec negotiation**: when the sink reports its capabilities, `codec_set_preferred()` requests a preferred SBC configuration, provided the sink supports it. This project requests joint stereo with max bitpool 40 (53 is the usual high-quality value). Mono with bitpool 35 was used before and needs less radio time, which Wi-Fi and Bluetooth share.

**AVRCP**: only the controller role is used. The volume reported by the sink is kept in `s_volume` (-1 if unknown), and `bt_speaker_volume()` and `bt_speaker_set_volume()` let the web page read and set it. The board never changes the volume by itself; the upstream demo behaviour of raising it by 5 each time was removed.

## Limitations (from the upstream example)

- At most one A2DP sink connection at a time, and source and sink roles cannot be used together. Coexistence with SPP/HFP is possible.
- The internal codec supports only SBC; AAC requires an external codec with registered Stream Endpoints.
- Keep the ACL connection count at 2, not 1: one is used for A2DP and the other for AVRCP.

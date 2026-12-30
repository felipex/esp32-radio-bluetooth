# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Overview

ESP-IDF project (Bluedroid, Classic Bluetooth) in which the ESP32 acts as an A2DP **source** and plays audio received over Wi-Fi on a Bluetooth speaker. The audio comes either from MP3 web radios or from the PC (`tools/send_audio.py`), chosen at build time. It connects to the speaker by configured MAC or, if that is empty, by name. Derived from Espressif's `a2dp_source` example. Developed and tested on ESP32 with ESP-IDF 6.1.0; the ESP32-S31 defaults come from the example and are untested here.

## Commands

If `idf.py` is not on the PATH, activate the environment first: `source ~/.espressif/tools/activate_idf_v6.1.sh`.

```
idf.py build
idf.py -p PORT flash monitor     # Ctrl-] exits the monitor
idf.py menuconfig                # target speaker name and SSP: "A2DP Example Configuration"
idf.py set-target esp32          # regenerates sdkconfig, discarding local menuconfig changes
```

There are no automated tests or lint setup. `sdkconfig.ci.test` only overrides the peer name for Espressif's CI. Checking behaviour requires a board, an A2DP sink and the serial log.

## Configuration

- `sdkconfig.defaults` only seeds a new `sdkconfig`; editing it does not change an existing one. Persistent settings should go in both.
- `CONFIG_EXAMPLE_PEER_DEVICE_NAME` (default `ESP_SPEAKER`) must match the sink's advertised name exactly.
- `CONFIG_EXAMPLE_PEER_DEVICE_ADDR`, when set, skips discovery: the app starts in UNCONNECTED and the first heartbeat connects to that MAC. The name is then unused.
- `CMakeLists.txt` sets `MINIMAL_BUILD`, so a newly used ESP-IDF component must be added to `PRIV_REQUIRES` in `main/CMakeLists.txt`.

- `CONFIG_EXAMPLE_WIFI_SSID` empty means no Wi-Fi: the app plays the test tone. The Wi-Fi password lives only in `sdkconfig` as plain text; do not copy it to `sdkconfig.defaults` or print it.

## Architecture

**Task dispatch (`bt_app_core.c`)**: A2DP and AVRCP callbacks do not do the work themselves. They call `bt_app_work_dispatch()`, which copies the params to the heap and queues them (10 entries) for `BtAppTask`, which runs the handler and frees the copy. The copy is shallow: event params containing pointers need a `p_copy_cback`, with a matching `p_free_cback`.

The exceptions are:
- `bt_app_gap_cb` (discovery, pairing) runs directly in the Bluetooth stack's callback context and also writes `s_a2d_state`, so that state is modified from two tasks.
- `bt_app_a2d_data_cb` is called by the stack to fetch PCM and must not block. It currently generates a 441 Hz test tone (16-bit, 44.1 kHz, stereo, matching the preferred codec configuration); this is where a real audio source plugs in.

**State machine (`main.c`)**: `bt_app_av_sm_hdlr` dispatches on `s_a2d_state` and receives both A2DP events and `BT_APP_HEART_BEAT_EVT`, posted by a 10 s timer. The heartbeat drives progress; stack events alone do not:

- DISCOVERING → DISCOVERED → CONNECTING happens in the GAP callback. A device is accepted only if its Class of Device has the Rendering bit **and** its EIR name matches. Discovery restarts until one is found.
- CONNECTING falls back to UNCONNECTED after 2 heartbeats; UNCONNECTED reconnects to the saved address on the next heartbeat, without rediscovering.
- CONNECTED has a sub-state, `s_media_state` (IDLE → STARTING → STARTED), handled in `bt_app_av_media_proc`. Streaming is continuous; if the sink suspends it, the next heartbeat restarts it. The upstream demo cycle (suspend, disconnect and reconnect after ~100 s) was removed.

A new A2DP event must be handled in every state handler where it can arrive, otherwise it is logged as "unhandled event".

**Audio sources**: `audio_source.h` is the interface used by `main.c`; `main/CMakeLists.txt` builds one implementation according to `CONFIG_EXAMPLE_AUDIO_SOURCE_*`. Build both after changing shared code. `wifi.c` is common to both. In either one, the network task is the only writer of a stream buffer and `audio_source_read()`, called from the BTC task, the only reader. RAM is the limiting resource on this board (no PSRAM).

**Web radio (`source_radio.c`, `mp3_stream.c`)**: MP3 is buffered compressed and decoded (Helix, managed component) in the BTC task, whose default 3 KB stack leaves about 2 KB unused. `mp3_stream.c` has no ESP-IDF dependency and can be tested on the PC, given a portable replacement for Helix's `assembly.h`. Stations are numbered as: those of `stations.h`, up to 10 favorites, and one custom station chosen by address (`radio_play_url()`, saved in NVS; `CONFIG_EXAMPLE_RADIO_URL` is its initial value). Favorites are read from NVS on demand, not cached, to save RAM. Adding or removing one renumbers the stations without interrupting the music, so `radio_task` looks up `s_station` again on every connection, and the page sends `radio_list_version()` with each edit. The button timer and the web server only change `s_station` and then `s_change`; `radio_task` reconnects, and the reader empties the buffer (`s_flush`), because only it may read. Only plain HTTP, MP3 at 44.1 kHz; HTTPS is disabled in `sdkconfig.defaults` for lack of memory. Anything else sets `radio_error()`, whose text (Portuguese) is shown on the page.

**Web page (`web.c`, `index.html`, `radio.h`)**: radio mode only, port 80. The page is embedded in the firmware and polls `/status` every 3 s. Station search runs in the browser, which queries the Radio Browser catalog directly; the board only gets `POST /play` (address and name, one per line). Omit `countrycode` to search all countries: an empty value matches only stations without a country. The POST routes require the `X-Radio` header, which stops other sites from controlling the board. Check the `min` free heap in the `RADIO: received` log line after any change here: page load is the worst case (8 KB left with 4 parallel clients, 22 KB in normal use), which is why the transmit buffers in `sdkconfig.defaults` are small.

**PC audio (`source_pc.c`)**: a TCP server (default port 5000) receives 386-byte self-contained IMA ADPCM frames (44.1 kHz; mid at full rate and side at half rate, layout in `adpcm.h`) into a 48 KB stream buffer (~1.45 s; heap is the limit: with 56 KB and a 23 KB TCP window, free heap dropped to 3 KB after a Wi-Fi stall). The PC sends in real time, so the usable reserve against Wi-Fi stalls is `PREBUFFER_BYTES`, not the buffer size. Full-rate left/right (44.8 kB/s) was tried and exceeds what Wi-Fi sustains while Bluetooth is streaming (~41 kB/s). `bt_app_a2d_data_cb` drains and decodes it through `audio_source_read()`. The TCP task is the only writer and the data callback the only reader; both handle whole frames only. Missing audio becomes silence until the buffer refills to the prebuffer level. On the PC, `tools/send_audio.py IP` sends whatever is playing (`--tone` sends a test tone) and prints the board statistics sent back every 10 s; prefer that to the monitor, since opening the serial port resets the board. The encoder there and `adpcm.c` must stay in sync, as must the SBC channel mode and sample rate.

**Codec negotiation**: when the sink reports its capabilities, `bt_app_a2d_set_pref_mcc` requests a preferred SBC configuration, provided the sink supports it. This project requests joint stereo with max bitpool 40 (53 is the usual high-quality value). Mono with bitpool 35 was used before and needs less radio time, which Wi-Fi and Bluetooth share.

**AVRCP**: only the controller role is used. Volume changes reported by the sink are only logged in `bt_av_notify_evt_handler`; the upstream demo behaviour of raising the volume by 5 each time was removed.

## Limitations (from the upstream example)

- At most one A2DP sink connection at a time, and source and sink roles cannot be used together. Coexistence with SPP/HFP is possible.
- The internal codec supports only SBC; AAC requires an external codec with registered Stream Endpoints.
- Keep the ACL connection count at 2, not 1: one is used for A2DP and the other for AVRCP.

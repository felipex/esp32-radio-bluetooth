#!/usr/bin/env python3
"""Send the audio playing on this PC to the ESP32 (PulseAudio/PipeWire, needs parec).

Usage: send_audio.py IP [--port 5000] [--tone]
"""
import argparse
import array
import fcntl
import math
import select
import socket
import struct
import subprocess
import sys
import termios
import time
import warnings

RATE = 44100
FRAME_SAMPLES = 504             # one frame, 386 bytes when encoded: see main/adpcm.h
FRAME_PCM = FRAME_SAMPLES * 4   # the same frame as 16-bit stereo
CHUNK = FRAME_PCM * 3           # 34 ms, 1158 bytes when encoded: fits in one packet
TCP_THIN_LINEAR_TIMEOUTS = 16   # Linux option, not named in the socket module
MAGIC_MID, MAGIC_SIDE = 0xB1, 0xB2
PIPE_BYTES = 1024 * 1024        # the default 64 KB holds less than MAX_BACKLOG
MAX_BACKLOG = RATE * 5 // 2 * 4 # 2.5 s: Wi-Fi stalls become delay; beyond this, skip audio
SKIP = RATE * 4 // CHUNK * CHUNK # about 1 s


def pc_audio():
    """Yield what is playing on the default output."""
    cmd = ["parec", "--device=@DEFAULT_MONITOR@", "--format=s16le", f"--rate={RATE}",
           "--channels=2", "--latency-msec=40", "--client-name=esp32-a2dp"]
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE)
    fcntl.fcntl(proc.stdout, getattr(fcntl, "F_SETPIPE_SZ", 1031), PIPE_BYTES)
    try:
        while True:
            waiting = struct.unpack("i", fcntl.ioctl(proc.stdout, termios.FIONREAD, b"\0" * 4))[0]
            if waiting > MAX_BACKLOG:
                proc.stdout.read(SKIP)
                print(f"speaker not playing or network slow, skipped {SKIP * 250 // RATE} ms", flush=True)
            data = proc.stdout.read(CHUNK)
            if len(data) < CHUNK:
                sys.exit("parec stopped")
            yield data
    finally:
        proc.terminate()
        proc.wait()


def tone():
    """Yield a quiet 441 Hz tone in real time, one second on each side, to test without parec."""
    wave = [int(2000 * math.sin(2 * math.pi * i / 100)) for i in range(100)]
    samples = array.array("h")
    for i in range(RATE * 2):
        left = i < RATE
        samples.extend((wave[i % 100] if left else 0, 0 if left else wave[i % 100]))
    samples = samples.tobytes()
    pos, start, sent = 0, time.monotonic(), 0
    while True:
        yield (samples[pos:pos + CHUNK] + samples[:max(0, pos + CHUNK - len(samples))])
        pos = (pos + CHUNK) % len(samples)
        sent += CHUNK // 4
        time.sleep(max(0, start + sent / RATE - time.monotonic()))


INDEX_ADJUST = (-1, -1, -1, -1, 2, 4, 6, 8)
STEPS = (
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
    107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
    5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623,
    27086, 29794, 32767)


def ima_encode(pcm, state):
    """Same result as audioop.lin2adpcm(pcm, 2, state), which Python 3.13 removed."""
    predictor, index = state
    out = bytearray()
    high = None
    for sample in array.array("h", pcm):
        step = STEPS[index]
        diff = sample - predictor
        code = 0
        if diff < 0:
            code = 8
            diff = -diff
        change = step >> 3
        if diff >= step:
            code |= 4
            diff -= step
            change += step
        if diff >= step >> 1:
            code |= 2
            diff -= step >> 1
            change += step >> 1
        if diff >= step >> 2:
            code |= 1
            change += step >> 2
        predictor = max(-32768, predictor - change) if code & 8 else min(32767, predictor + change)
        index = min(88, max(0, index + INDEX_ADJUST[code & 7]))
        if high is None:
            high = code << 4
        else:
            out.append(high | code)
            high = None
    return bytes(out), (predictor, index)


try:
    with warnings.catch_warnings():
        warnings.simplefilter("ignore", DeprecationWarning)
        import audioop

    def encode(pcm, state):
        return audioop.lin2adpcm(pcm, 2, state)
except ImportError:
    encode = ima_encode


class Encoder:
    """Turn interleaved stereo into frames of mid (full rate) and side (half rate)."""

    DELAY = 16      # samples: 8 from the filter below, 8 from the interpolation on the board

    def __init__(self):
        self.mid = [0] * self.DELAY
        self.side = [0] * 16
        self.mid_state = self.side_state = (0, 0)

    def frames(self, pcm):
        samples = array.array("h", pcm)
        left, right = samples[0::2], samples[1::2]
        mid = self.mid + [(a + b) >> 1 for a, b in zip(left, right)]
        x = self.side + [(a - b) >> 1 for a, b in zip(left, right)]
        self.mid, self.side = mid[-self.DELAY:], x[-16:]
        # low-pass and keep every other sample; the centre is 8 samples behind the newest input
        half = [(2048 * x[c] + 1225 * (x[c - 1] + x[c + 1]) - 245 * (x[c - 3] + x[c + 3])
                 + 49 * (x[c - 5] + x[c + 5]) - 5 * (x[c - 7] + x[c + 7]) + 2048) >> 12
                for c in range(8, 8 + len(left), 2)]
        half = [max(-32768, min(32767, v)) for v in half]

        out = bytearray()
        for pos in range(0, len(left), FRAME_SAMPLES):
            block = array.array("h", mid[pos:pos + FRAME_SAMPLES]).tobytes()
            out += struct.pack("<hBB", *self.mid_state, MAGIC_MID)
            data, self.mid_state = encode(block, self.mid_state)
            out += data
            block = array.array("h", half[pos // 2:(pos + FRAME_SAMPLES) // 2]).tobytes()
            out += struct.pack("<hBB", *self.side_state, MAGIC_SIDE)
            data, self.side_state = encode(block, self.side_state)
            out += data
        return bytes(out)


def show_board_stats(sock):
    if select.select([sock], [], [], 0)[0]:
        text = sock.recv(1024)
        if not text:
            raise ConnectionError("the ESP32 closed the connection")
        print("ESP32:", text.decode("ascii", "replace").strip(), flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("ip", help="address shown in the ESP32 log")
    parser.add_argument("--port", type=int, default=5000)
    parser.add_argument("--tone", action="store_true", help="send a test tone, alternating left and right, instead of the PC audio")
    args = parser.parse_args()

    while True:
        source = None
        try:
            with socket.create_connection((args.ip, args.port), timeout=5) as sock:
                sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                # retry lost packets at a steady pace: doubling the wait each time outlasts the board buffer
                sock.setsockopt(socket.IPPROTO_TCP, TCP_THIN_LINEAR_TIMEOUTS, 1)
                sock.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 64 * 1024)
                print(f"sending to {args.ip}:{args.port} (Ctrl-C to stop)", flush=True)
                source = tone() if args.tone else pc_audio()
                encoder = Encoder()
                for pcm in source:
                    sock.sendall(encoder.frames(pcm))
                    show_board_stats(sock)
        except OSError as err:
            print(f"{err}; retrying in 3 s", flush=True)
            time.sleep(3)
        finally:
            if source is not None:
                source.close()


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass

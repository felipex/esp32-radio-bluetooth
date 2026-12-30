#!/usr/bin/env python3
"""Checks the real board, with the speaker on. Restarts it. Usage: tests/board.py [port] [address]

Needs pyserial. Takes about a minute and a half, and gives the station, volume and mute back at the end.
"""
import json
import sys
import threading
import time
import urllib.error
import urllib.request

import serial

PORT = sys.argv[1] if len(sys.argv) > 1 else '/dev/ttyUSB0'
BASE = 'http://' + (sys.argv[2] if len(sys.argv) > 2 else 'radio.local')
PLAYING = 2

log = []
failures = []
start = time.time()


def read_serial(port):
    while True:
        line = port.readline().decode('utf-8', 'replace').rstrip()
        if line:
            log.append(line)
            if 'RADIO: received' in line:
                print(f'{time.time() - start:5.1f}  {line}', flush=True)


def check(what, ok, detail=''):
    print(f'{time.time() - start:5.1f}  {"ok    " if ok else "FAILED"}  {what} {detail}', flush=True)
    if not ok:
        failures.append(what)


def fetch(path, post=False, header=True):
    """returns the body, or the HTTP status if it is an error, or None without an answer"""
    request = urllib.request.Request(BASE + path, data=b'' if post else None, headers={'X-Radio': '1'} if header else {})
    try:
        return urllib.request.urlopen(request, timeout=8).read()
    except urllib.error.HTTPError as e:
        return e.code
    except OSError:
        return None


def status():
    body = fetch('/status')
    return json.loads(body) if isinstance(body, bytes) else {}


def wait_playing(limit):
    began = time.time()
    while time.time() - began < limit:
        if status().get('state') == PLAYING:
            return True
        time.sleep(0.3)
    return False


def load(clients, rounds, pause):
    """open the page from several phones at once; returns how many requests failed"""
    failed = []

    def phone():
        for _ in range(rounds):
            for path in ('/', '/status', '/stations', '/status'):
                if not isinstance(fetch(path), bytes):
                    failed.append(path)
                time.sleep(pause)
    threads = [threading.Thread(target=phone) for _ in range(clients)]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    return len(failed)


def count(text):
    return sum(text in line for line in log)


port = serial.Serial()
port.port, port.baudrate, port.timeout = PORT, 115200, 0.3
port.dtr = port.rts = False
port.open()
port.rts = True
time.sleep(0.1)
port.rts = False
threading.Thread(target=read_serial, args=(port,), daemon=True).start()

if not wait_playing(80):
    sys.exit('not playing: is the speaker on? Last lines:\n' + '\n'.join(log[-15:]))
first = status()
station, volume = first['station'], first['volume']
check('plays after a restart', True, first['name'])

check('refuses commands from other sites', fetch('/mute?on=1', True, header=False) == 400)
check('refuses invalid values', all(fetch(p, True) == 400 for p in (
    '/mute?on=2', '/mute', '/select?station=99', '/select?station=-1', '/volume?percent=101', '/play', '/favorite?station=0&list=0')))

fetch('/mute?on=1', True)
check('mute, and the station goes on', status().get('muted') == 1 and status().get('state') == PLAYING)
if volume >= 0:
    fetch(f'/volume?percent={volume}', True)
    check('volume brings the sound back', status().get('muted') == 0)
fetch('/mute?on=1', True)
other = 1 if station == 0 else 0
fetch(f'/select?station={other}', True)
check('another station brings the sound back', status().get('muted') == 0)
check('plays another station', wait_playing(15) and status().get('station') == other)
fetch(f'/select?station={station}', True)
check('plays the first one again', wait_playing(15) and status().get('station') == station)

check('two phones: all requests answered', load(2, 3, 1.5) == 0)
time.sleep(5)
check('two phones: no audio dropped', count('malloc failed') == 0, f'{count("malloc failed")} failures')

load(4, 8, 0)
time.sleep(5)
check('four phones non-stop: still playing', wait_playing(15), f'({count("malloc failed")} blocks of audio dropped, which is expected)')
check('no crash or restart', count('BT_AV: Own address') == 1 and not any(count(t) for t in ('Guru', 'Backtrace', 'abort()')))

if volume >= 0:
    fetch(f'/volume?percent={volume}', True)
end = status()
check('left as it was', (end.get('station'), end.get('muted')) == (station, 0))
sys.exit(1 if failures else 0)

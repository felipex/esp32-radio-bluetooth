#!/usr/bin/env python3
"""Operates the web page in Chrome, against a fake board. Nothing leaves the computer."""
import http.server
import json
import pathlib
import shutil
import subprocess
import sys
import tempfile
import threading
import urllib.parse

PAGE = pathlib.Path(__file__).parent.parent / 'main' / 'index.html'
BUILTIN = ['Groove Salad (ambiente)', 'Bossa Beyond (bossa nova)']

SCRIPT = r'''<script>
{
const wait = ms => new Promise(r => setTimeout(r, ms))
const board = window.fetch, bad = []
window.confirm = () => true
window.alert = t => bad.push('alert: ' + t)
/* the catalogs on the internet */
window.fetch = async (url, opt) => {
  if (url.startsWith('/')) return board(url, opt)
  const found = [{name: 'Nova FM', url_resolved: 'http://nova.example/mp3', stationuuid: 'u', state: 'SP', country: 'Brazil', tags: 'mpb', bitrate: 128, clickcount: 5},
                 {name: 'Segura', url_resolved: 'https://segura.example/mp3', stationuuid: 'v', state: '', country: '', tags: '', bitrate: 128, clickcount: 9}]
  if (url.includes('/stations/search')) return new Response(JSON.stringify(found))
  if (url.includes('itunes')) return new Response(JSON.stringify({results: [{artistName: 'Gal Costa', trackName: 'Baby', trackTimeMillis: 200000}]}))
  return new Response('{}')
}
const text = id => $(id).textContent
async function check(what, ok) {
  for (let i = 0; i < 50; i++) { if (ok()) return; await wait(100) }
  bad.push(what)
}
const pressed = () => document.querySelector('#list [aria-pressed=true]')?.firstChild.data
const click = label => document.querySelector(`[aria-label^="${label}"]`).click()
;(async () => {
  await check('name', () => text('name') === 'Bossa Beyond')
  await check('playing', () => text('state') === 'Tocando agora' && text('title') === 'Gal Costa - Baby')
  await check('time', () => /^0:\d\d \/ 3:20$/.test(text('clock')) && !$('time').hidden)
  $('mute').click()
  await check('mute', () => text('state') === 'Tocando sem som' && $('mute').getAttribute('aria-pressed') === 'true')
  $('level').value = 40; $('level').oninput()
  await check('volume brings the sound back', () => text('percent') === '40%' && $('mute').getAttribute('aria-pressed') === 'false')
  document.querySelector('[data-n="0"]').click()
  await check('station', () => text('name') === 'Groove Salad' && text('state') === 'Tocando agora' && pressed() === 'Groove Salad')
  $('q').value = 'nova'; $('form').onsubmit(new Event('submit'))
  await check('search shows only http', () => document.querySelectorAll('#results li').length === 1)
  document.querySelector('#results button').click()
  await check('searched station', () => pressed() === 'Nova FM')
  click('Guardar Nova FM')
  await check('add favorite', () => document.querySelector('[aria-label="Remover Nova FM"]'))
  click('Remover Nova FM')
  await check('remove favorite', () => document.querySelector('[aria-label="Guardar Nova FM"]'))
  await board('/test-fail', {method: 'POST'})
  await check('board error', () => text('state') === 'Formato não suportado')
  await check('volume unknown', () => $('level').hidden && $('mute').offsetParent !== null)
  board('/test-done', {method: 'POST', body: JSON.stringify(bad)})
})()
}
</script>'''


class Board(http.server.BaseHTTPRequestHandler):
    favorites, custom = [], []
    status = dict(station=1, state=2, muted=0, list=1, builtin=2, volume=80, title='Gal Costa - Baby', elapsed=5, error='')
    refused, result, done = [], None, threading.Event()

    def log_message(self, *args):
        pass

    def reply(self, body, kind='application/json', code=200):
        self.send_response(code)
        self.send_header('Content-Type', kind + '; charset=utf-8')
        self.end_headers()
        self.wfile.write(body.encode())

    def send_status(self):
        c = Board
        name = (BUILTIN + c.favorites + c.custom)[c.status['station']]
        self.reply(json.dumps(dict(c.status, favorites=len(c.favorites), name=name)))

    def do_GET(self):
        if self.path == '/':
            self.reply(PAGE.read_text().replace('</body>', SCRIPT + '</body>'), 'text/html')
        elif self.path == '/stations':
            self.reply('\n'.join(BUILTIN + Board.favorites + Board.custom) + '\n', 'text/plain')
        elif self.path == '/url':
            self.reply('http://x.example/', 'text/plain')
        else:
            self.send_status()

    def do_POST(self):
        c, s = Board, Board.status
        body = self.rfile.read(int(self.headers.get('Content-Length') or 0)).decode()
        url = urllib.parse.urlsplit(self.path)
        arg = {k: int(v[0]) for k, v in urllib.parse.parse_qs(url.query).items()}
        if url.path == '/test-done':
            c.result = json.loads(body)
            self.reply('')
            c.done.set()
            return
        if url.path == '/test-fail':
            s.update(state=3, error='Formato não suportado', volume=-1, title='')
        elif self.headers.get('X-Radio') is None:
            c.refused.append(self.path)
        elif url.path == '/mute':
            s['muted'] = arg['on']
        elif url.path == '/volume':
            s.update(volume=arg['percent'], muted=0)
        elif url.path == '/select':
            s.update(station=arg['station'], muted=0)
        elif url.path == '/play':
            c.custom[:] = [body.split('\n')[1]]
            s.update(station=len(BUILTIN + c.favorites), list=s['list'] + 1)
        elif url.path in ('/favorite', '/unfavorite') and arg['list'] == s['list']:
            a, b = (c.custom, c.favorites) if url.path == '/favorite' else (c.favorites, c.custom)
            b.append(a.pop())
            s['list'] += 1
        self.send_status()


def main():
    chrome = next(filter(None, map(shutil.which, ('google-chrome', 'chromium', 'chromium-browser'))), None)
    if chrome is None:
        sys.exit('Chrome or Chromium not found')
    server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Board)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as profile:
        browser = subprocess.Popen(
            [chrome, '--headless=new', '--no-first-run', '--user-data-dir=' + profile, '--remote-debugging-port=0',
             '--host-resolver-rules=MAP * ~NOTFOUND , EXCLUDE 127.0.0.1', f'http://127.0.0.1:{server.server_port}/'],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        finished = Board.done.wait(60)
        browser.terminate()
        browser.wait()
    if not finished:
        sys.exit('the page did not finish')
    problems = Board.result + ['without X-Radio: ' + p for p in Board.refused]
    if problems:
        sys.exit('failed: ' + '; '.join(problems))


main()

#!/usr/bin/env python3
"""Fails if what is staged for commit has the Wi-Fi network, its password or the speaker, which are only in sdkconfig."""
import pathlib
import re
import subprocess
import sys


def git(*args):
    return subprocess.run(['git', *args], capture_output=True, check=True).stdout


root = pathlib.Path(__file__).parent.parent
config = (root / 'sdkconfig').read_text()
staged = git('-C', str(root), 'diff', '--cached').lower()
found = []
for key in ('WIFI_SSID', 'WIFI_PASSWORD', 'SPEAKER_NAME', 'SPEAKER_ADDR'):
    match = re.search(rf'^CONFIG_WEBRADIO_{key}="(.*)"$', config, re.M)
    if not match:
        sys.exit(f'CONFIG_WEBRADIO_{key} is not in sdkconfig: nothing was checked')
    value = re.sub(r'\\(.)', r'\1', match[1])
    if value and value != 'ESP_SPEAKER' and value.lower().encode() in staged:
        found.append(key)
if {'sdkconfig', 'sdkconfig.old'} & set(git('-C', str(root), 'diff', '--cached', '--name-only').decode().split()):
    found.append('the file sdkconfig')
sys.exit('PRIVATE DATA in the commit: ' + ', '.join(found) if found else 0)

#!/usr/bin/env python3
"""5.95.2: a GitHub download that stalls or drops is asked again.

Get latest from GitHub failed "ZigmonGateway-1.15.8.zip: The read operation timed out": raw.githubusercontent.com stopped
sending for 60 s in the middle of the 15 MB source zip (not a rate limit - that is a 403 / 429). esp_gh_get now asks
again, ESP_GH_TRIES in all with a pause between, when the read stalls, the connection drops or GitHub answers 429 /
5xx; a 404 or a refusal of ours (a redirect off GitHub, too big) is not asked again.

Fails before: a stalled read failed the file at once.

    python3 test/review5952_gh_retry.py < /dev/null
"""
import socket
import sys
import urllib.error
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE))
import zigmon  # noqa: E402

bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)


calls, pauses = [], []
plan = []


def once(url, limit, into=None):
    calls.append(url)
    e = plan.pop(0) if plan else None
    if e is not None:
        raise e
    return b'the bytes'


zigmon._esp_gh_get_once = once
URL = 'https://raw.githubusercontent.com/o/r/main/esp32/dist/ZigmonGateway-9.9.9.zip'

plan[:] = [socket.timeout('The read operation timed out')]
check(zigmon.esp_gh_get(URL, 100, pause=pauses.append) == b'the bytes' and len(calls) == 2 and pauses == [3],
      'a stalled read asked again: %r %r' % (calls, pauses))

calls.clear(); pauses.clear()
plan[:] = [ConnectionResetError('reset'), urllib.error.HTTPError(URL, 503, 'busy', {}, None)]
check(zigmon.esp_gh_get(URL, 100, pause=pauses.append) == b'the bytes' and len(calls) == 3 and pauses == [3, 10],
      'a dropped connection and a 503 asked again: %r %r' % (calls, pauses))

calls.clear(); pauses.clear()
plan[:] = [socket.timeout('t')] * 3
try:
    zigmon.esp_gh_get(URL, 100, pause=pauses.append)
    check(False, 'three stalls taken')
except socket.timeout:
    check(len(calls) == zigmon.ESP_GH_TRIES, 'asked %d times' % len(calls))

for e, words in ((urllib.error.HTTPError(URL, 404, 'Not Found', {}, None), '404'),
                 (ValueError('sent on to evil.example - a redirect off github is not followed'), 'a redirect off GitHub'),
                 (urllib.error.HTTPError(URL, 403, 'rate limit', {}, None), '403')):
    calls.clear(); pauses.clear()
    plan[:] = [e]
    try:
        zigmon.esp_gh_get(URL, 100, pause=pauses.append)
        check(False, '%s taken' % words)
    except Exception:                                   # noqa: BLE001
        check(len(calls) == 1 and not pauses, '%s asked again: %d calls' % (words, len(calls)))

print('review5952 GitHub downloads asked again: %s' % ('all good' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)

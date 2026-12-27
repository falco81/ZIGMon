#!/usr/bin/env python3
"""(5.93.3) The audio gateways' own roads in nginx: /gw/audio-fetch and /gw/audio-chunk.

A gateway on a network of its own (an IoT VLAN, not in the dashboard's allow lines) got HTTP 403 from nginx for
every sound - nginx's own deny all, the daemon never saw it - and the speaker stayed silent. Now:

  * nginx-zigmon.conf ships both roads, each with its own list (marks GWAUDIO-ALLOW-BEGIN/END), handing PHP the
    road and its token only, GET / POST only; the root helper's fixed text is the same text;
  * "The gateways' audio" is a fourth list under Who may reach the pages: by default the audio gateways' addresses,
    kept in step (a gateway that moves changes what root is asked for, so root_drift puts it in again), with
    addresses more, or everybody; it goes to root even before the page lists were ever saved, once the Audio tab
    is on; the web item of the firewall is not widened by it;
  * the sound's address takes /gw/<road>?t= once nginx has the roads (root's look), else index.php as before;
  * a gateway that reports "ZIGMon answered HTTP 403" gets a hint on its strip; the firewall's audio item says
    whether the roads are in;
  * install.sh adds the roads to a file without them (the helper's own text), leaving the allow lines alone.

    python3 test/review5933_gw_audio_road.py < /dev/null
"""
import importlib.util
import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-review5933gw-'))
sys.path.insert(0, str(HERE))
sys.argv = ['zigmon']
import zigmon                                            # noqa: E402

spec = importlib.util.spec_from_file_location('zigmon_root_t', str(HERE / 'deploy' / 'zigmon_root.py'))
root = importlib.util.module_from_spec(spec)
spec.loader.exec_module(root)

bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


conf = (HERE / 'deploy' / 'nginx-zigmon.conf').read_text()
print('the shipped file')
fetch, chunk = root.gw_audio_block(conf, root.GW_AUDIO_HEADS[0]), root.gw_audio_block(conf, root.GW_AUDIO_HEADS[1])
check(fetch and chunk, 'the shipped file has no /gw/ roads')
a, b = conf.index(root.GW_AUDIO_HEADS[0]), conf.index('    location ~ \\.php$ {')
check(conf[a:b].rstrip('\n') + '\n' == root.GW_AUDIO_BLOCKS, 'the helper\'s fixed text is not the shipped one')
check(root.GW_AUDIO_ZONE in conf, 'the rate zone is not in the shipped file')
for blk, road, meth in ((fetch, 'audio-fetch', 'GET'), (chunk, 'audio-chunk', 'POST')):
    check('fastcgi_param  QUERY_STRING    api=%s&t=$arg_t;' % road in blk and '$args' not in blk,
          '%s: PHP is handed more than its road and token' % road)
    check('if ($request_method != %s) {' % meth in blk, '%s: not %s only' % (road, meth))
    check(blk.count('# GWAUDIO-ALLOW-BEGIN') == 1 and 'deny  all;' in blk and 'allow all' not in blk,
          '%s: no list of its own, or open to everybody' % road)
check('fastcgi_buffering    off;' in fetch and 'fastcgi_read_timeout 3700s;' in fetch, 'the fetch is buffered or cut short')
check('client_max_body_size 20k;' in chunk, 'a piece of a recording does not fit')

print('the helper: put in where missing, nothing else touched')
bare = (conf[:a] + conf[b:]).replace(root.GW_AUDIO_ZONE + '\n', '')
check(root.gw_audio_state(bare) == 'missing' and root.gw_audio_state(conf) == 'present', 'the state is not read')
new, said = root.gw_audio_into(bare)
check(root.gw_audio_state(new) == 'present' and said and root.gw_audio_into(new) == (new, []), 'not put in once')
check(new.count('zone=zigmon_gwaudio:') == 1 and new.index(root.GW_AUDIO_ZONE) < new.index('server {'),
      'the zone is not above the servers, once')
before = re.findall(r'(?m)^\s*allow [^;]+;', bare)
dash = lambda t: t.split('server {')[2].split('location')[0]
check(dash(new) == dash(bare) and all(new.count(x) >= bare.count(x) for x in set(before)),
      'an allow line of the file changed')
own = bare.replace('unix:/run/php-fpm/www.sock', 'unix:/run/php/php8.2-fpm.sock')
check('fastcgi_pass   unix:/run/php/php8.2-fpm.sock;' in root.gw_audio_block(root.gw_audio_into(own)[0], root.GW_AUDIO_HEADS[0]),
      'the file\'s own php-fpm socket is not used')
acc = root.access_checked({'gwaudio': {'any': False, 'from': []}})
check(acc == {'gwaudio': {'any': False, 'from': []}}, 'the gateways\' audio for nobody but this machine refused: %r' % acc)
try:
    root.access_checked({'sms': {'any': False, 'from': []}})
    check(False, 'the other lists may now be for nobody')
except root.Refused:
    pass

print('install.sh')
inst = (HERE / 'install.sh').read_text()
m = re.search(r"gwaudio_state=\"\$\(python3 - \"\$NGINX_CONF\" \"\$SOURCE_DIR/deploy/zigmon_root.py\" <<'PATCH'\n(.*?)\nPATCH\n",
              inst, re.S)
if check(m, 'install.sh does not add the roads'):
    script = W / 'patch.py'
    script.write_text(m.group(1))
    live = W / 'zigmon.conf'
    live.write_text(bare)
    run = lambda: subprocess.run([sys.executable, str(script), str(live), str(HERE / 'deploy' / 'zigmon_root.py')],
                                 capture_output=True, text=True)
    r = run()
    check(r.stdout.strip() == 'added' and root.gw_audio_state(live.read_text()) == 'present',
          'install.sh did not add them: %r' % (r.stdout + r.stderr)[-300:])
    check(all(live.read_text().count(x) >= bare.count(x) for x in set(before)), 'install.sh changed an allow line')
    r = run()
    check(r.stdout.strip() == 'same', 'install.sh twice: %r' % r.stdout)
check("5.93.3|nginx-zigmon.conf|new: the audio gateways' roads" in inst, 'the upgrade does not name the change')
check('cp -a "$NGINX_CONF.zigmon-before" "$NGINX_CONF"' in inst[inst.index('local gwaudio_state'):inst.index('local gwaudio_state') + 3000], 'install.sh puts nothing back')

print('PHP')
page = (HERE / 'web' / 'index.php').read_text()
check("$zigmon_road === '/gw/audio-fetch' || $zigmon_road === '/gw/audio-chunk'" in page
      and "$_GET = ['api' => $zigmon_road === '/gw/audio-fetch' ? 'audio-fetch' : 'audio-chunk', 't' =>" in page,
      'index.php does not pin the roads to their api and token')
check("'X-Gw-Path: ' . substr(preg_replace('/[^\\x21-\\x7e]/', '', (string) ($_SERVER['REQUEST_URI'] ?? ''))" in page,
      'the signed path is not REQUEST_URI')

print('the daemon')
zigmon.load_config()
zigmon.CONFIG.update({'db_file': str(W / 'z.db'), 'api_port': 21733, 'token_file': str(W / 'token'),
                      'plugs': [], 'sensors': [], 'weather': False, 'state_dir': str(W), 'sensor_listen': False,
                      'audio': True, 'audio_url': ''})
d = zigmon.Daemon()
try:
    AUD = {'modules': [{'id': 'audio', 'enabled': True}]}

    def gws(*rows):
        d.store.set_meta('esp_gateways', json.dumps([dict(r, id='a1b2c3d4e5%02x' % i) for i, r in enumerate(rows)]))
    gws({'address': '10.77.1.20', 'described': AUD}, {'address': '10.77.1.21', 'described': {'modules': [{'id': 'blesense'}]}})
    body, digest = d.apply_body()
    check(body['access'] == {'gwaudio': {'any': False, 'from': ['10.77.1.20']}},
          'never saved: only the gateways\' audio, with the audio gateway: %r' % body['access'])
    gws({'address': '10.77.1.25', 'described': AUD})
    body2, digest2 = d.apply_body()
    check(body2['access']['gwaudio']['from'] == ['10.77.1.25'] and digest2 != digest,
          'a gateway that moved is not followed (root_drift would not put it in again)')
    web = next(x for x in d.fw_auto(access=body2['access']) if x['key'] == 'web')
    check(all(r['source'] == '' for r in web['rules']), 'the web item was narrowed or widened by the gateways\' audio')
    d.store.set_meta('web_access', json.dumps(d.access_clean({
        'dashboard': {'any': False, 'from': ['192.168.99.0/24']},
        'gwaudio': {'any': False, 'auto': True, 'from': ['10.88.0.0/24']}})))
    body3, _ = d.apply_body()
    check(body3['access']['dashboard'] == {'any': False, 'from': ['192.168.99.0/24']}
          and body3['access']['gwaudio'] == {'any': False, 'from': ['10.77.1.25', '10.88.0.0/24']},
          'saved: the dashboard as it was, the gateways and the addresses more: %r' % body3['access'])
    web = next(x for x in d.fw_auto(access=body3['access']) if x['key'] == 'web')
    check(sorted({r['source'] for r in web['rules']}) == ['192.168.99.0/24'],
          'the web item takes the gateways\' audio list too: %r' % web['rules'])
    d.store.set_meta('web_access', json.dumps(d.access_clean({'gwaudio': {'any': False, 'auto': False, 'from': []}})))
    check(d.apply_body()[0]['access']['gwaudio'] == {'any': False, 'from': []}, 'auto off: the gateways still put in')
    d.store.set_meta('web_access', json.dumps(d.access_clean({'gwaudio': {'any': True, 'auto': True, 'from': []}})))
    check(d.apply_body()[0]['access']['gwaudio']['any'] is True, 'everybody not kept')
    zigmon.CONFIG['audio'] = False
    d.store.set_meta('web_access', 'null')
    check(d.apply_body()[0]['access'] is None, 'the Audio tab off and nothing saved: root is asked for something new')
    zigmon.CONFIG['audio'] = True

    print('the address of a sound')
    row = {'id': 'a1b2c3d4e500', 'address': '127.0.0.1'}
    (W / 'root').mkdir(exist_ok=True)
    d.root_dir = lambda name: W / 'root' / name
    (W / 'root' / 'look.json').write_text(json.dumps({'access': {'gwaudio': {'present': False}}}))
    d._aud_road_seen = None
    u = d._aud_url(row, 'audio-fetch', 'T' * 24)
    check(u.endswith('/index.php?api=audio-fetch&t=' + 'T' * 24), 'no road in nginx: not the old address: %r' % u)
    (W / 'root' / 'look.json').write_text(json.dumps({'access': {'gwaudio': {'present': True}}}))
    d._aud_road_seen = None
    u = d._aud_url(row, 'audio-fetch', 'T' * 24)
    check(re.match(r'^https://[0-9.]+/gw/audio-fetch\?t=T{24}$', u), 'the road in nginx: not taken: %r' % u)
    check(d._aud_url(row, 'audio-chunk', 'C' * 24).endswith('/gw/audio-chunk?t=' + 'C' * 24), 'the chunk road')
    zigmon.CONFIG['audio_url'] = 'https://zigmon.example/index.php'
    check(d._aud_url(row, 'audio-fetch', 'T' * 24) == 'https://zigmon.example/index.php?api=audio-fetch&t=' + 'T' * 24,
          'audio_url naming index.php is not kept as it is')
    zigmon.CONFIG['audio_url'] = ''

    print('the hint and the firewall item')
    gw = {'id': 'a1b2c3d4e500', 'address': '10.77.1.25'}
    d._aud_road_seen = (zigmon.time.time(), False)
    h = d._aud_refused_hint(gw, 'ZIGMon answered HTTP 403')
    check('10.77.1.25' in h and "The gateways' audio" in h, 'no hint for a 403: %r' % h)
    check(d._aud_refused_hint(gw, 'ZIGMon answered HTTP 404') == '', 'a hint for something else')
    ui = page
    check("function fwAccGwAudio(d, st)" in ui and "'The audio gateways'" in ui and 'g.hint' in ui,
          'the page has no row for the gateways\' audio, or shows no hint')
    (W / 'root' / 'look.json').write_text(json.dumps({'at': zigmon.time.time() + 3600,
                                                      'access': {'gwaudio': {'present': False}}}))
    d.root_installed = lambda: False
    st = d.firewall_state()
    it = next((x for x in st['nodes'][0]['auto'] if x['key'] == 'audio'), None)
    check(it is not None and it.get('road') == 'missing' and 'no /gw/ roads yet' in it['why'],
          'the audio item does not say the roads are missing: %r' % it)
    check(st['access'].get('gwaudio') == {'any': False, 'auto': True, 'from': []} and st['audio_hosts'] == ['10.77.1.25'],
          'the page is not given the gateways\' audio and its gateways: %r' % [st['access'].get('gwaudio'), st.get('audio_hosts')])
    check(any(p['key'] == 'gwaudio' for p in st['pages']), 'no fourth list on the page')
finally:
    try:
        d.store.close()
    except Exception:                                    # noqa: BLE001
        pass
    shutil.rmtree(W, ignore_errors=True)
print('review5933_gw_audio_road: ' + ('all good' if not bad else '%d FAILED' % len(bad)))
sys.exit(1 if bad else 0)

#!/usr/bin/env python3
"""(5.90) nginx's audio-only plain-HTTP server (deploy/nginx-zigmon.conf, port 8008) for the ESP32-WROOM-32.

The real block is cut out of the shipped file and run by a real nginx in front of a fake FastCGI PHP:
  - nginx starts with it (a fault in the file stops the whole web server);
  - only api=audio-fetch / audio-chunk with a token of the right shape reach PHP, and PHP is handed exactly
    api=<road>&t=<token> - never the caller's own query (PHP keeps the last of two parameters of one name);
  - every other address and method is refused;
  - the block sits on a port of its own, away from the port-80 redirect that Automatic certificates edits.
Skipped (not failed) where no nginx is installed.
"""
import os, re, shutil, socket, struct, subprocess, sys, tempfile, threading, time, urllib.request, urllib.error
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CONF = (ROOT / 'deploy' / 'nginx-zigmon.conf').read_text()
bad = []


def check(ok, what):
    print(('  ok: ' if ok else '  FAILED: ') + what)
    if not ok:
        bad.append(what)


i = CONF.find('listen      8008;')
check(i > 0, 'the audio server is in the shipped file, on 8008')
start = CONF.rfind('\nserver {', 0, i) + 1
depth, j = 0, start
for j in range(start, len(CONF)):
    if CONF[j] == '{':
        depth += 1
    elif CONF[j] == '}':
        depth -= 1
        if depth == 0:
            break
block = CONF[start:j + 1]
check('return 301' not in block and 'ACME' not in block, 'not the port-80 block Automatic certificates edits')
check('ssl' not in block and 'fastcgi_param  QUERY_STRING    api=$arg_api&t=$arg_t;' in block, 'plain, and PHP gets two parameters only')

nginx = shutil.which('nginx') or ('/usr/sbin/nginx' if os.path.exists('/usr/sbin/nginx') else None)
if not nginx:
    print('no nginx here: the run is skipped')
    sys.exit(1 if bad else 0)

tmp = Path(tempfile.mkdtemp(prefix='ngaudio-', dir=os.environ.get('TMPDIR')))
seen = []


def fcgi_server(sock):
    """A FastCGI responder that records the QUERY_STRING and REQUEST_METHOD it was handed."""
    while True:
        try:
            c, _ = sock.accept()
        except OSError:
            return
        try:
            params, buf = {}, b''
            c.settimeout(5)
            done = False
            while not done:
                head = b''
                while len(head) < 8:
                    got = c.recv(8 - len(head))
                    if not got:
                        raise EOFError
                    head += got
                ver, typ, rid, clen, plen, _ = struct.unpack('>BBHHBB', head)
                body = b''
                while len(body) < clen + plen:
                    body += c.recv(clen + plen - len(body))
                body = body[:clen]
                if typ == 4 and body:
                    buf += body
                elif typ == 4:
                    k = 0
                    while k < len(buf):
                        lens = []
                        for _ in range(2):
                            n = buf[k]
                            if n >> 7:
                                n = struct.unpack('>I', buf[k:k + 4])[0] & 0x7fffffff
                                k += 4
                            else:
                                k += 1
                            lens.append(n)
                        name = buf[k:k + lens[0]].decode(); k += lens[0]
                        params[name] = buf[k:k + lens[1]].decode(errors='replace'); k += lens[1]
                elif typ == 5 and not body:
                    done = True
            seen.append((params.get('REQUEST_METHOD'), params.get('QUERY_STRING'), params.get('SCRIPT_FILENAME'),
                         params.get('HTTPS')))
            out = b'Content-Type: text/plain\r\n\r\nphp'
            rec = struct.pack('>BBHHBB', 1, 6, rid, len(out), 0, 0) + out
            rec += struct.pack('>BBHHBB', 1, 6, rid, 0, 0, 0)
            rec += struct.pack('>BBHHBB', 1, 3, rid, 8, 0, 0) + b'\0' * 8
            c.sendall(rec)
        except (OSError, EOFError, struct.error):
            pass
        finally:
            c.close()


# over TCP: nginx's workers run as another user and may not reach a socket file in this folder
srv = socket.socket()
srv.bind(('127.0.0.1', 0))
fpm = '127.0.0.1:%d' % srv.getsockname()[1]
srv.listen(8)
threading.Thread(target=fcgi_server, args=(srv,), daemon=True).start()

s = socket.socket()
s.bind(('127.0.0.1', 0))
port = s.getsockname()[1]
s.close()
mine = block.replace('listen      8008;', 'listen      127.0.0.1:%d;' % port).replace('listen      [::]:8008;', '')
mine = mine.replace('unix:/run/php-fpm/www.sock', fpm).replace('/var/www/zigmon', str(tmp))
(tmp / 'fastcgi_params').write_text('fastcgi_param QUERY_STRING $query_string;\nfastcgi_param REQUEST_METHOD $request_method;\n'
                                    'fastcgi_param SCRIPT_FILENAME $document_root$fastcgi_script_name;\n')
mine = mine.replace('include        fastcgi_params;', 'include        %s/fastcgi_params;' % tmp)
(tmp / 'nginx.conf').write_text('''daemon off; pid %(t)s/nginx.pid; error_log %(t)s/error.log;
events {}
http { access_log off; client_body_temp_path %(t)s; fastcgi_temp_path %(t)s; proxy_temp_path %(t)s;
       uwsgi_temp_path %(t)s; scgi_temp_path %(t)s;
%(b)s
}
''' % {'t': tmp, 'b': mine})
t = subprocess.run([nginx, '-t', '-p', str(tmp), '-c', str(tmp / 'nginx.conf')], capture_output=True, text=True)
check(t.returncode == 0, 'nginx -t accepts the block: %s' % t.stderr.strip()[-300:])
proc = subprocess.Popen([nginx, '-p', str(tmp), '-c', str(tmp / 'nginx.conf')], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
try:
    for _ in range(50):
        try:
            socket.create_connection(('127.0.0.1', port), 0.2).close()
            break
        except OSError:
            time.sleep(0.1)

    def get(path, method='GET', data=None):
        req = urllib.request.Request('http://127.0.0.1:%d%s' % (port, path), data=data, method=method)
        try:
            with urllib.request.urlopen(req, timeout=5) as r:
                return r.status, r.read()
        except urllib.error.HTTPError as e:
            return e.code, e.read()

    tok = 'A' * 32
    n = len(seen)
    code, body = get('/zigmon-audio?api=audio-fetch&t=' + tok)
    check(code == 200 and body == b'php' and seen[n:] and seen[-1][1] == 'api=audio-fetch&t=' + tok
          and seen[-1][2].endswith('/index.php') and seen[-1][3] == 'off', 'a fetch reaches index.php with its two parameters: %s %r' % (code, seen[n:]))
    n = len(seen)
    code, body = get('/zigmon-audio?api=audio-chunk&t=' + tok, 'POST', b'\0' * 1000)
    check(code == 200 and seen[n:] and seen[-1][0] == 'POST' and seen[-1][1] == 'api=audio-chunk&t=' + tok, 'a chunk is posted through: %s %r' % (code, seen[n:]))
    n = len(seen)
    code, _ = get('/zigmon-audio?api=audio-fetch&t=%s&api=status' % tok)
    check(not seen[n:] or seen[-1][1] == 'api=audio-fetch&t=' + tok, 'a second api= in the query never reaches PHP: %s %r' % (code, seen[n:]))
    for path, why in (('/zigmon-audio?api=status&t=' + tok, 'another road'),
                      ('/zigmon-audio?api=audio-fetch&t=short', 'a token of the wrong shape'),
                      ('/zigmon-audio?api=audio-fetch', 'no token'),
                      ('/index.php?api=status', 'the dashboard'),
                      ('/', 'the root')):
        n = len(seen)
        code, _ = get(path)
        check(code == 404 and not seen[n:], 'refused, PHP never asked: %s (%s)' % (why, code))
    n = len(seen)
    code, _ = get('/zigmon-audio?api=audio-fetch&t=' + tok, 'DELETE')
    check(code in (403, 405) and not seen[n:], 'another method refused: %s' % code)
    code, _ = get('/zigmon-audio?api=audio-chunk&t=' + tok, 'POST', b'\0' * 40000)
    check(code == 413, 'a body past one chunk refused: %s' % code)
finally:
    proc.terminate()
    try:
        proc.wait(5)
    except subprocess.TimeoutExpired:
        proc.kill()
    srv.close()
    shutil.rmtree(tmp, ignore_errors=True)

print('all passed' if not bad else '%d FAILED' % len(bad))
sys.exit(1 if bad else 0)

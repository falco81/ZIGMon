#!/usr/bin/env python3
"""Apple TVs (tvOS 15+, the Companion protocol), against a fake Apple TV (test/mockappletv.py).

  * the crypto and the codecs, against their RFCs' vectors - with the cryptography package and in
    plain Python both: ChaCha20-Poly1305 (RFC 8439), Poly1305, ChaCha20, HKDF (RFC 5869, and
    SHA-512 as HAP derives with it), SRP-6a (RFC 5054 appendix B, and HAP's 3072-bit SHA-512
    vector), Ed25519's signature (RFC 8032), TLV8 (items longer than 255), OPACK both ways (the
    fake's pointers too, endless collections, what is not OPACK refused);
  * discovery over mDNS (_companion-link, _airplay, _device-info: the name, "Apple TV 4K (3rd
    gen)", the port); adding by address (the port asked of the TV itself);
  * pairing: the PIN the TV shows typed in - right, wrong (the TV ends that try), too late (the
    PIN no longer waited for), the TV busy; re-pairing; the keys kept as a secret ("set" and its
    last two characters) and never in the log, the events, the status or an answer;
  * control: the Siri Remote's buttons (_hidC, pressed and let go; Home twice), media commands
    (_mcc), the apps (FetchLaunchableApplicationsEvent, _launchApp by bundle id or name), wake and
    sleep, the power from FetchAttentionState and from SystemStatus events (and from the events
    alone where tvOS no longer answers it); text and mute refused, said why;
  * the connection: one per Apple TV, pair-verified, kept; opened again after a drop; another
    Apple TV at its address (another identity) refused - a crit security event, nothing sent;
    a TV that forgot ZIGMon: "pair it again";
  * rules, scenes and scripts: tv:<id> with power:, key:, app:, volume:; the Stream Deck: the
    item under cap "tv" (off by default), its keys and brand in the catalogue, presses and the dial;
  * permissions: Settings is an administrator's, the remote an operator's, a viewer neither.

    python3 test/review561_appletv.py < /dev/null

Ports 20850 (the API), 20851 (the fake's Companion) and 20852 (its mDNS, UDP).
"""
import hashlib
import json
import socket
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-atv-'))
API_PORT, ATV_PORT, MDNS_PORT = 20850, 20851, 20852
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def port_free(port, udp=False):
    for _ in range(60):
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM if udp else socket.SOCK_STREAM)
        try:
            s.bind(('127.0.0.1', port))
            s.close()
            return True
        except OSError:
            s.close()
            time.sleep(2)
    return False


def until(fn, secs=10.0, step=0.05):
    end = time.time() + secs
    while time.time() < end:
        try:
            got = fn()
        except Exception:                                   # noqa: BLE001
            got = None
        if got:
            return got
        time.sleep(step)
    return None


for p in (API_PORT, ATV_PORT):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)
if not port_free(MDNS_PORT, udp=True):
    print('port %d (udp) stays busy' % MDNS_PORT)
    sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockappletv                                          # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never'})
z = zigmon
LIB = z.PUSH_LIB_FOUND


def both(fn):
    """fn run with the cryptography package (when it is here) and in plain Python."""
    for lib in ([LIB] if LIB else []) + ['']:
        z.PUSH_LIB = lib
        try:
            fn(lib or 'plain')
        finally:
            z.PUSH_LIB = LIB


# ---- 1. the crypto, against the vectors -----------------------------------------------------
print('the crypto and the codecs (%s and plain Python)' % (LIB or 'no library'))


def chacha_vectors(how):
    # RFC 8439 2.4.2: ChaCha20
    key = bytes(range(32))
    nonce = bytes.fromhex('000000000000004a00000000')
    pt = (b"Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, "
          b"sunscreen would be it.")
    ct = z.chacha20_xor(key, 1, nonce, pt)
    check(ct.hex().startswith('6e2e359a2568f98041ba0728dd0d6981e97e7aec1d4360c20a27afccfd9fae0b')
          and ct.hex().endswith('b40b8eedf2785e42874d'), '%s: ChaCha20 (RFC 8439 2.4.2): %s' % (how, ct.hex()[:32]))
    # 2.5.2: Poly1305
    tag = z.poly1305_mac(bytes.fromhex('85d6be7857556d337f4452fe42d506a80103808afb0db2fd4abff6af4149f51b'),
                         b'Cryptographic Forum Research Group')
    check(tag.hex() == 'a8061dc1305136c6c22b8baf0c0127a9', '%s: Poly1305 (2.5.2): %s' % (how, tag.hex()))
    # 2.8.2: the AEAD
    key = bytes(range(0x80, 0xa0))
    nonce = bytes.fromhex('070000004041424344454647')
    aad = bytes.fromhex('50515253c0c1c2c3c4c5c6c7')
    sealed = z.chacha_seal(key, nonce, pt, aad)
    check(sealed[:16].hex() == 'd31a8d34648e60db7b86afbc53ef7ec2' and sealed[-16:].hex() == '1ae10b594f09e26a7e902ecbd0600691',
          '%s: ChaCha20-Poly1305 (2.8.2): %s' % (how, sealed[-16:].hex()))
    check(z.chacha_open(key, nonce, sealed, aad) == pt, '%s: opened again' % how)
    for broken in (sealed[:-1] + bytes([sealed[-1] ^ 1]), bytes([sealed[0] ^ 1]) + sealed[1:]):
        try:
            z.chacha_open(key, nonce, broken, aad)
            check(False, '%s: a broken seal opened' % how)
        except ValueError:
            pass
    try:
        z.chacha_open(key, nonce, sealed, aad + b'x')
        check(False, '%s: another AAD opened' % how)
    except ValueError:
        pass
    # A.5: the decryption vector
    k5 = bytes.fromhex('1c9240a5eb55d38af333888604f6b5f0473917c1402b80099dca5cbc207075c0')
    n5 = bytes.fromhex('000000000102030405060708')
    a5 = bytes.fromhex('f33388860000000000004e91')
    c5 = bytes.fromhex(
        '64a0861575861af460f062c79be643bd5e805cfd345cf389f108670ac76c8cb24c6cfc18755d43eea09ee94e382d26b0bdb7b73c321b0100'
        'd4f03b7f355894cf332f830e710b97ce98c8a84abd0b948114ad176e008d33bd60f982b1ff37c8559797a06ef4f0ef61c186324e2b3506383'
        '606907b6a7c02b0f9f6157b53c867e4b9166c767b804d46a59b5216cde7a4e99040c5a40433225ee282a1b0a06c523eaf4534d7f83fa1155'
        'b0047718cbc546a0d072b04b3564eea1b422273f548271a0bb2316053fa76991955ebd63159434ecebb4e466dae5a1073a6727627097a1049'
        'e617d91d361094fa68f0ff77987130305beaba2eda04df997b714d6c6f2c29a6ad5cb4022b02709b'
        'eead9d67890cbb22392336fea1851f38')
    pt5 = z.chacha_open(k5, n5, c5, a5)
    check(pt5.startswith(b'Internet-Drafts are draft documents valid for a maximum of six months'),
          '%s: ChaCha20-Poly1305 (A.5): %r' % (how, pt5[:30]))
    # RFC 8032 7.1, test 1 and 2: Ed25519's signature
    seed = bytes.fromhex('9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60')
    sig = z.push_ed25519_sign(seed, b'')
    check(sig.hex() == ('e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46b'
                        'd25bf5f0595bbe24655141438e7a100b'), '%s: Ed25519 (RFC 8032 test 1): %s' % (how, sig.hex()[:16]))
    seed2 = bytes.fromhex('4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb')
    sig2 = z.push_ed25519_sign(seed2, b'\x72')
    check(sig2.hex().startswith('92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da')
          and z.push_ed25519_verify(z.push_ed25519_public(seed2), sig2, b'\x72'), '%s: Ed25519 (test 2)' % how)


both(chacha_vectors)

# HKDF: RFC 5869 A.1 (SHA-256, as push_hkdf does it) and SHA-512 against the library's own
prk_ikm = bytes.fromhex('0b' * 22)
okm = z.push_hkdf(prk_ikm, bytes.fromhex('000102030405060708090a0b0c'), bytes.fromhex('f0f1f2f3f4f5f6f7f8f9'), 42)
check(okm.hex() == '3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b887185865',
      'HKDF-SHA256 (RFC 5869 A.1): %s' % okm.hex()[:20])
# A.3: no salt, no info - an empty salt is HashLen noughts
okm3 = z.push_hkdf(prk_ikm, b'', b'', 42)
check(okm3.hex() == '8da4e775a563c18f715f802a063c5a31b8a11f5c5ee1879ec3454e5f3c738d2d9d201395faa4b61a96c8',
      'HKDF-SHA256 (RFC 5869 A.3)')
try:
    from cryptography.hazmat.primitives import hashes as _h
    from cryptography.hazmat.primitives.kdf.hkdf import HKDF as _HKDF
    for salt, info, n in ((b'Pair-Setup-Encrypt-Salt', b'Pair-Setup-Encrypt-Info', 32), (b'', b'ClientEncrypt-main', 32),
                          (b'x' * 200, b'y', 100)):
        want = _HKDF(algorithm=_h.SHA512(), length=n, salt=salt or None, info=info).derive(b'secret key')
        check(z.hkdf_sha512(b'secret key', salt, info, n) == want, 'HKDF-SHA512 against the library: %r' % info)
except ImportError:
    pass
# a SHA-512 HKDF vector computed by hand from RFC 5869's definitions (HMAC-SHA512 of the standard library)
import hmac as _hmac                                         # noqa: E402
prk = _hmac.new(b'salt', b'ikm', hashlib.sha512).digest()
t1 = _hmac.new(prk, b'info\x01', hashlib.sha512).digest()
check(z.hkdf_sha512(b'ikm', 'salt', 'info', 64) == t1, 'HKDF-SHA512 by its definition')

# SRP-6a: RFC 5054 appendix B (1024-bit, SHA-1) and HAP's (3072-bit, SHA-512)
N1024 = int('EEAF0AB9ADB38DD69C33F80AFA8FC5E86072618775FF3C0B9EA2314C9C256576D674DF7496EA81D3383B4813D692C6E0E0D5D8E250B98BE4'
            '8E495C1D6089DAD15DC7D7B46154D6B6CE8EF4AD69B15D4982559B297BCF1885C529F566660E57EC68EDBC3C05726CC02FD4CBF4976EAA9A'
            'FD5138FE8376435B9FC61D2FC0EB06E3', 16)
c = z.SrpClient('alice', 'password123', n=N1024, g=2, hash_name='sha1',
                a=bytes.fromhex('60975527035CF2AD1989806F0407210BC81EDC04E2762A56AFD529DDDA2D4393'))
check('%x' % c.k == '7556aa045aef2cdd07abaf0f665c3e818913186f', 'SRP k (RFC 5054 B): %x' % c.k)
check(c.big_a.hex().startswith('61d5e490f6f1b79547b0704c436f523dd0e560f0c64115bb72557ec4'), 'SRP A (RFC 5054 B)')
B1024 = bytes.fromhex('BD0C61512C692C0CB6D041FA01BB152D4916A1E77AF46AE105393011BAF38964DC46A0670DD125B95A981652236F99D9B681CBF87837EC99'
                      '6C6DA04453728610D0C6DDB58B318885D7D82C7F8DEB75CE7BD4FBAA37089E6F9C6059F388838E7A00030B331EB76840910440B1B27AAEAE'
                      'EB4012B7D7665238A8E3FB004B117B58')
c.process(bytes.fromhex('BEB25379D1A8581EB5A727673A2441EE'), B1024)
check('%x' % c.u == 'ce38b9593487da98554ed47d70a7ae5f462ef019' and '%x' % c.x == '94b7555aabe9127cc58ccf4993db6cf84d16c124',
      'SRP u, x (RFC 5054 B)')
check(c.premaster.hex().startswith('b0dc82babcf30674ae450c0287745e7990a3381f63b387aaf271a10d'), 'SRP premaster (RFC 5054 B)')
HAP_A = ('FAB6F5D2615D1E323512E7991CC37443F487DA604CA8C9230FCB04E541DCE6280B27CA4680B0374F179DC3BDC7553FE62459798C701AD864'
         'A91390A28C93B644ADBF9C00745B942B79F9012A21B9B78782319D83A1F8362866FBD6F46BFC0DDB2E1AB6E4B45A9906B82E37F05D6F97F6'
         'A3EB6E182079759C4F6847837B62321AC1B4FA68641FCB4BB98DD697A0C73641385F4BAB25B793584CC39FC8D48D4BD867A9A3C10F8EA121'
         '70268E34FE3BBE6FF89998D60DA2F3E4283CBEC1393D52AF724A57230C604E9FBCE583D7613E6BFFD67596AD121A8707EEC469449570336'
         '86A155F644D5C5863B48F61BDBF19A53EAB6DAD0A186B8C152E5F5D8CAD4B0EF8AA4EA5008834C3CD342E5E0F167AD04592CD8BD279639398'
         'EF9E114DFAAAB919E14E850989224DDD98576D79385D2210902E9F9B1F2D86CFA47EE244635465F71058421A0184BE51DD10CC9D079E6F16'
         '04E7AA9B7CF7883C7D4CE12B06EBE16081E23F27A231D18432D7D1BB55C28AE21FFCF005F57528D15A88881BB3BBB7FE')
HAP_B = ('40F57088A482D4C7733384FE0D301FDDCA9080AD7D4F6FDF09A01006C3CB6D562E41639AE8FA21DE3B5DBA7585B275589BDB279863C56280'
         '7B2B99083CD1429CDBE89E25BFBD7E3CAD3173B2E3C5A0B174DA6D5391E6A06E465F037A4006254839A56BF76DA84B1C94E0AE208576156F'
         'E5C140A4BA4FFC9E38C3B07B88845FC6F7DDDA93381FE0CA6084C4CD2D336E5451C464CCB6EC65E7D16E548A273E826284AF2559B6264274'
         '215960FFF47BDD63D3AFF064D6137AF769661C9D4FEE47382603C88EAA0980581D07758461B777E4356DDA5835198B51FEEA308D70F75450'
         'B71675C08C7D8302FD7539DD1FF2A11CB4258AA70D234436AA42B6A0615F3F915D55CC3B966B2716B36E4D1A06CE5E5D2EA3BEE5A1270E87'
         '51DA45B60B997B0FFDB0F9962FEE4F03BEE780BA0A845B1D9271421783AE6601A61EA2E342E4F2E8BC935A409EAD19F221BD1B74E2964DD1'
         '9FC845F60EFC09338B60B6B256D8CAC889CCA306CC370A0B18C8B886E95DA0AF5235FEF4393020D2B7F30569047590 42'.replace(' ', ''))
h = z.SrpClient('alice', 'password123', a=bytes.fromhex('60975527035CF2AD1989806F0407210BC81EDC04E2762A56AFD529DDDA2D4393'))
check('%x' % h.k == 'a9c2e2559bf0ebb53f0cbbf62282906bede7f2182f00678211fbd5bde5b285033a4993503b87397f9be5ec02080fedbc0835587ad039060879b8621e8c3659e0',
      'HAP SRP k')
check(h.big_a.hex() == HAP_A.lower(), 'HAP SRP A')
h.process(bytes.fromhex('BEB25379D1A8581EB5A727673A2441EE'), bytes.fromhex(HAP_B))
check('%x' % h.x == 'b149ecb0946b0b206d77e73d95deb7c41bd12e86a5e2eea3893d5416591a002ff94bfea384dc0e1c550f7ed4d5a9d2ad1f1526f01c56b5c10577730cc4a4d709',
      'HAP SRP x')
check(h.u == int('03AE5F3C3FA9EFF1A50D7DBB8D2F60A1EA66EA712D50AE976EE34641A1CD0E51C4683DA383E8595D6CB56A15D5FBC7543E07FBDDD316217E01A391A18EF06DFF', 16),
      'HAP SRP u')
check(h.premaster.hex().startswith('f1036fecd017c8239c0d5af7e0fcf0d408b009e36411618a60b23aabbfc38339'), 'HAP SRP S')
check(h.key.hex() == ('5cbc219db052138ee1148c71cd4498963d682549ce91ca24f098468f06015beb6af245c2093f98c3651bca83ab8cab2b'
                      '580bbf02184fefdf26142f73df95ac50'), 'HAP SRP K')
check(h.m1.hex() == ('5f7c14ab57ed0e94fd1d78c6b4dd09ed7e340b7e05d419a9fd760f6b35e523d1310777a1ae1d2826f596f3a85116cc45'
                     '7c7c964d4f44ded5559da818c88b617f'), 'HAP SRP M1')
try:
    z.SrpClient('alice', 'x').process(b'salt', b'\x00' * 384)
    check(False, 'a B of nought taken')
except ValueError:
    pass

# TLV8
items = [(1, b'abc'), (3, bytes(range(256)) * 2), (6, b'\x05'), (10, b'')]
raw = z.tlv8_write(items)
check(raw.startswith(b'\x01\x03abc\x03\xff') and raw.count(b'\x03\xff') >= 2, 'TLV8 split at 255')
back = z.tlv8_read(raw)
check(back[3] == bytes(range(256)) * 2 and back[1] == b'abc' and back[6] == b'\x05' and back[10] == b'', 'TLV8 read back')
try:
    z.tlv8_read(b'\x01\x05ab')
    check(False, 'a cut TLV8 read')
except ValueError:
    pass

# OPACK: round trips, the documents' own examples, the fake's pointers, what is not OPACK
for obj in (None, True, False, 0, 39, 40, 255, 256, 65536, 2 ** 40, -1, -5, 1.5, '', 'a' * 32, 'b' * 33, 'é' * 300,
            b'', b'\x00' * 32, b'\x01' * 33, b'\x02' * 70000, [], [1, 'x'], list(range(20)), {}, {'a': {'b': [True, None]}},
            {('k%d' % i): i for i in range(20)}, {'_i': '_launchApp', '_x': 123, '_t': 2, '_c': {'_bundleID': 'com.x.Y'}}):
    got = z.opack_unpack(z.opack_pack(obj))
    check(got == obj and type(got) is type(obj), 'OPACK round trip of %r: %r' % (str(obj)[:40], str(got)[:40]))
check(z.opack_pack({'_pd': b'\x00\x01\x00\x06\x01\x01', '_pwTy': 1}).hex() == 'e2435f706476000100060101455f7077547909',
      'OPACK: the pair-setup M1 of the documents')
check(z.opack_unpack(bytes.fromhex('E3416102416244746573744163A2')) == {'a': False, 'b': 'test', 'c': 'test'},
      'OPACK: a pointer, as the documents show it')
check(z.opack_unpack(bytes.fromhex('DF416103')) == ['a'] and z.opack_unpack(bytes.fromhex('EF4163416403')) == {'c': 'd'},
      'OPACK: endless collections')
check(z.opack_unpack(bytes.fromhex('D201' '6103666F6F')) == [True, 'foo'], 'OPACK: text with a length byte')
fake = mockappletv.pack({'x': 'repeat', 'y': 'repeat', 'z': [300, 300, b'bb', b'bb'], 'q': 'repeat'})
check(z.opack_unpack(fake) == {'x': 'repeat', 'y': 'repeat', 'z': [300, 300, b'bb', b'bb'], 'q': 'repeat'} and b'\xa0' < fake[-1:] + b'',
      'OPACK: the fake Apple TV\'s pointers')
check(mockappletv.unpack(z.opack_pack({'n': [1, 2.5, 'x', b'y', None]})) == {'n': [1, 2.5, 'x', b'y', None]}, 'OPACK read by the fake')
for broken in (b'', b'\x61\x05ab', b'\xa5', b'\xd3\x01', b'\x00', b'\xe1\xd0\x01', b'\x94\xff\xff\xff\x7f'):
    try:
        z.opack_unpack(broken)
        check(False, 'OPACK took %r' % broken)
    except ValueError:
        pass
deep = b'\xd1' * 40 + b'\x08'
try:
    z.opack_unpack(deep)
    check(False, 'OPACK took one nested 40 deep')
except ValueError:
    pass
check(z.atv_model_name('AppleTV14,1') == 'Apple TV 4K (3rd gen)' and z.atv_model_name('AppleTV5,3') == 'Apple TV HD'
      and z.atv_model_name('AppleTV99,1') == 'Apple TV (AppleTV99,1)', 'the models\' names')

# ---- 2. the daemon, the fake Apple TV ---------------------------------------------------------
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.TV_POLL_S = 0.5
d.TV_BACKOFF_S = (0.3, 1.0)
d.TV_WS_TIMEOUT_S = 2.0
d.ATV_PIN_WAIT_S = 2.5
d.ATV_MDNS_TO = ('127.0.0.1', MDNS_PORT)
d.ATV_MDNS_PORT = MDNS_PORT
atv = mockappletv.FakeAppleTV(ATV_PORT, MDNS_PORT).start()
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)


def call(path, body=None, session=None):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        headers['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=40) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        raw = e.read() or b'{}'
        try:
            return e.code, json.loads(raw)
        except ValueError:
            return e.code, {'error': raw.decode('utf-8', 'replace')[:300]}


ANSWERS = []


def say(path, body=None, session=None):
    code, out = call(path, body, session)
    ANSWERS.append(json.dumps(out))
    return code, out


def events():
    d.store.flush(10)
    with d.store.lock:
        return [r[0] for r in d.store.db.execute('SELECT detail FROM events ORDER BY id').fetchall()]


def admin_tv(session):
    code, out = say('/api/tv', session=session)
    return next((t for t in out.get('tvs') or [] if t.get('brand') == 'apple'), None)


def rt():
    return d._tv_rt_of(TVID)


def pair_state():
    return (rt().get('pair') or {}).get('state')


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('jana', 'operator', 'jana pass 12', must_change=False, quiet=True)
    d.account_add('eva', 'viewer', 'eva pass 1234', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    SO = call('/api/auth/login', {'name': 'jana', 'password': 'jana pass 12'})[1].get('token') or ''
    SV = call('/api/auth/login', {'name': 'eva', 'password': 'eva pass 1234'})[1].get('token') or ''
    check(S and SO and SV, 'the sign-ins')

    # ---- 3. permissions ------------------------------------------------------------------------
    print('permissions')
    for who in (SO, SV, None):
        code, _ = call('/api/tv', {'action': 'discover', 'brand': 'apple', 'seconds': 0.3}, session=who)
        check(code == 403, 'discover for %s: %s' % (who and who[:4], code))
        code, _ = call('/api/tv', {'action': 'probe', 'brand': 'apple', 'address': '127.0.0.1', 'port': ATV_PORT}, session=who)
        check(code == 403, 'probe for %s: %s' % (who and who[:4], code))
    check(atv.connects == [] and atv.mdns_asked == 0, 'the Apple TV was asked by somebody refused')

    # ---- 4. discovery, adding ------------------------------------------------------------------
    print('discovery and adding')
    code, out = say('/api/tv', {'action': 'discover', 'brand': 'apple', 'seconds': 0.8}, S)
    f = (out.get('found') or [{}])[0]
    check(code == 200 and f.get('name') == 'Living Room' and f.get('model') == 'Apple TV 4K (3rd gen)' and f.get('port') == ATV_PORT
          and f.get('host') == '127.0.0.1' and f.get('brand') == 'apple', 'discover: %s %r' % (code, out))
    code, out = say('/api/tv', {'action': 'discover', 'brand': 'sony'}, S)
    check(code == 400, 'a brand nobody knows: %s' % code)
    code, out = say('/api/tv', {'action': 'probe', 'brand': 'apple', 'address': '127.0.0.1', 'port': 20899}, S)
    check(code == 502 and 'does not answer' in out.get('error', ''), 'a port nobody is on: %s %r' % (code, out))
    code, out = say('/api/tv', {'action': 'add', 'brand': 'apple', 'address': '127.0.0.1', 'name': 'Obývák Apple TV'}, S)
    TVID = out.get('id') or ''
    DEV = 'tv:' + TVID
    t = admin_tv(S) or {}
    check(code == 200 and TVID == 'f0b3ec123456' and t.get('brand') == 'apple' and t.get('port') == ATV_PORT
          and t.get('model') == 'Apple TV 4K (3rd gen)' and t.get('paired') is False and t.get('token_set') is False
          and 'KEY_APP_SWITCHER' in (t.get('keys') or []) and 'KEY_MUTE' not in (t.get('keys') or [])
          and t['caps'].get('mute') is False and t['caps'].get('swipe') is True,
          'added (the port found over mDNS): %s %r' % (code, t))
    dev = d.store.device(DEV) or {}
    check(dev.get('vendor') == 'Apple' and dev.get('source') == 'tv', 'the device of the house: %r' % dev)
    check(until(lambda: rt().get('power') == 'on', 5), 'an unpaired Apple TV that answers: on')

    # ---- 5. pairing ----------------------------------------------------------------------------
    print('pairing')
    code, out = say('/api/tv', {'action': 'pair_pin', 'id': TVID, 'pin': '1234'}, S)
    check(code == 400 and 'not waiting' in out.get('error', ''), 'a PIN before pairing began: %s %r' % (code, out))
    code, out = say('/api/tv', {'action': 'pair', 'id': TVID}, SO)
    check(code == 403, 'an operator pairing: %s' % code)
    code, out = say('/api/tv', {'action': 'pair', 'id': TVID}, S)
    check(code == 200 and until(lambda: pair_state() == 'pin', 4) and atv.shown, 'the PIN shown: %s %r' % (code, rt().get('pair')))
    check('Enter the PIN shown on the Apple TV' in (rt().get('pair') or {}).get('words', ''), 'the words of the PIN')
    code, out = say('/api/tv', {'action': 'pair_pin', 'id': TVID, 'pin': '12ab'}, S)
    check(code == 400, 'a PIN that is not four digits: %s' % code)
    code, out = say('/api/tv', {'action': 'pair_pin', 'id': TVID, 'pin': '0000'}, S)
    check(code == 200 and (out.get('pair') or {}).get('state') == 'wrong_pin' and atv.wrong_pins == 1 and not atv.clients,
          'a wrong PIN: %s %r' % (code, out))
    check(any('pairing not finished (a wrong PIN)' in e for e in events()), 'the wrong PIN\'s event')
    code, out = say('/api/tv', {'action': 'pair_pin', 'id': TVID, 'pin': atv.pin}, S)
    check(code == 400, 'the right PIN after the try ended: %s %r' % (code, out))
    # too late: the PIN no longer waited for
    say('/api/tv', {'action': 'pair', 'id': TVID}, S)
    check(until(lambda: pair_state() == 'pin', 4), 'a new PIN')
    check(until(lambda: pair_state() == 'timeout', 5), 'no PIN typed in time: %r' % rt().get('pair'))
    code, out = say('/api/tv', {'action': 'pair_pin', 'id': TVID, 'pin': atv.pin}, S)
    check(code == 400 and not atv.clients, 'a PIN too late: %s %r' % (code, out))
    # busy, and silent
    atv.pair_mode = 'busy'
    say('/api/tv', {'action': 'pair', 'id': TVID}, S)
    check(until(lambda: pair_state() == 'busy', 4), 'the Apple TV busy: %r' % rt().get('pair'))
    atv.pair_mode = 'silent'
    say('/api/tv', {'action': 'pair', 'id': TVID}, S)
    check(until(lambda: pair_state() == 'timeout', 6), 'the Apple TV silent: %r' % rt().get('pair'))
    atv.pair_mode = 'normal'
    # the right one
    d.ATV_PIN_WAIT_S = 60.0
    say('/api/tv', {'action': 'pair', 'id': TVID}, S)
    check(until(lambda: pair_state() == 'pin', 4), 'the PIN again')
    code, out = say('/api/tv', {'action': 'pair_pin', 'id': TVID, 'pin': ' %s ' % atv.pin}, S)
    check(code == 200 and (out.get('pair') or {}).get('state') == 'ok' and len(atv.clients) == 1, 'paired: %s %r' % (code, out))
    row = d.tv_row(TVID)
    CREDS = dict(row.get('creds') or {})
    check(set(CREDS) == {'client_id', 'ltsk', 'atv_id', 'atv_ltpk'} and bytes.fromhex(CREDS['atv_ltpk']) ==
          mockappletv.raw_pub(atv.ltsk) and bytes.fromhex(CREDS['atv_id']) == atv.atv_id, 'the credentials kept: %r' % sorted(CREDS))
    cid = next(iter(atv.clients))
    check(bytes.fromhex(CREDS['client_id']) == cid and atv.clients[cid][1] == 'ZIGMon', 'ZIGMon\'s identity and name at the TV')
    t = admin_tv(S) or {}
    check(t.get('paired') is True and t.get('token_set') is True and t.get('token_hint') == CREDS['atv_ltpk'][-2:]
          and 'creds' not in t, 'the keys shown as set and two: %r' % {k: t.get(k) for k in ('paired', 'token_set', 'token_hint')})
    check(any('Apple TV Obývák Apple TV paired' in e and 'its keys kept as a secret' in e for e in events()), 'the paired event')
    check(until(lambda: rt().get('ws') is not None and not rt()['ws'].closed and atv.verifies and atv.verifies[-1], 6),
          'connected, pair-verified: %r' % atv.verifies)
    check(until(lambda: 'TVRCSessionStart' in atv.requests and '_sessionStart' in atv.requests and '_systemInfo' in atv.requests, 3),
          'the session: %r' % atv.requests[:6])
    check(until(lambda: len((d.tv_row(TVID) or {}).get('apps') or []) == 9, 6), 'the apps read after pairing')
    row = d.tv_row(TVID)
    check(row['favourites'][:3] == ['com.netflix.Netflix', 'com.google.ios.youtube', 'com.apple.TVWatchList'],
          'the first favourites: %r' % row['favourites'])

    # ---- 6. control ------------------------------------------------------------------------------
    print('control')
    for key, want in (('KEY_UP', [(1, 1), (1, 2)]), ('KEY_ENTER', [(6, 1), (6, 2)]), ('KEY_MENU', [(5, 1), (5, 2)]),
                      ('KEY_RETURN', [(5, 1), (5, 2)]), ('KEY_HOME', [(7, 1), (7, 2)]), ('KEY_PLAYPAUSE', [(14, 1), (14, 2)]),
                      ('KEY_VOLUP', [(8, 1), (8, 2)]), ('KEY_APP_SWITCHER', [(7, 1), (7, 2), (7, 1), (7, 2)])):
        n = len(atv.hid)
        code, out = say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': key}, SO)
        check(code == 200 and until(lambda: atv.hid[n:] == want, 3), '%s: %s %r %r' % (key, code, out, atv.hid[n:]))
    n = len(atv.hid)
    t0 = time.time()
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': 'KEY_ENTER@1'}, SO)
    check(code == 200 and atv.hid[n:] == [(6, 1), (6, 2)] and time.time() - t0 >= 0.9, 'a long press of Select')
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': 'KEY_SKIP_BACK'}, SO)
    check(code == 200 and atv.mcc[-1] == {'_mcc': 7, '_skpS': -10.0}, 'skip back: %r' % atv.mcc[-1:])
    say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': 'KEY_PAUSE'}, SO)
    check(atv.mcc[-1] == {'_mcc': 2}, 'pause: %r' % atv.mcc[-1:])
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'volume', 'value': 'down'}, SO)
    check(code == 200 and atv.hid[-2:] == [(9, 1), (9, 2)], 'volume down: %s %r' % (code, out))
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'volume', 'value': 'mute'}, SO)
    check(code == 409 and 'no mute' in out.get('error', ''), 'mute refused, said why: %s %r' % (code, out))
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'text', 'value': 'hello'}, SO)
    check(code == 409 and 'typing' in out.get('error', ''), 'text refused, said why: %s %r' % (code, out))
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': 'KEY_RED'}, SO)
    check(code == 409 and 'no KEY_RED' in out.get('error', ''), 'a key it has not: %s %r' % (code, out))
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'app', 'value': 'Music'}, SO)
    check(code == 200 and atv.launched[-1] == 'com.apple.TVMusic', 'an app by its name: %s %r' % (code, out))
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'app', 'value': 'com.netflix.Netflix'}, SO)
    check(code == 200 and atv.launched[-1] == 'com.netflix.Netflix' and rt().get('app') == 'Netflix', 'an app by its bundle id')
    check(any('Obývák Apple TV: Netflix started from the dashboard (jana)' in e for e in events()), 'the app event: %r' % events()[-2:])
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'app', 'value': 'NoSuchThing'}, SO)
    check(code == 409, 'an app it has not: %s %r' % (code, out))
    # the power: sleep and wake; the state from the events
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'power', 'value': 'off'}, SO)
    check(code == 200 and (12, 2) in atv.hid and until(lambda: rt().get('power') == 'standby', 3), 'put to sleep: %s %r' % (code, out))
    check(until(lambda: any('Apple TV Obývák Apple TV is asleep' in e for e in events()), 3), 'the asleep event')
    check(rt().get('ws') is not None and not rt()['ws'].closed, 'asleep, the connection kept (it is woken over it)')
    dash = next(x for x in d.status()['tv']['tvs'] if x['id'] == TVID)
    check(dash['power'] == 'standby' and dash['can_wake'] is True and dash['brand'] == 'apple' and dash['app'] == '', 'asleep on the page: %r' % dash)
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'app', 'value': 'Music'}, SO)
    check(code == 200 and atv.launched[-1] == 'com.apple.TVMusic', 'an app while asleep (it wakes for it): %s' % code)
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'power', 'value': 'toggle'}, SO)
    check(code == 200 and (13, 2) in atv.hid and until(lambda: rt().get('power') == 'on', 3), 'woken: %s %r' % (code, out))
    entry = d.live.get(DEV) or {}
    check((entry.get('state') or entry.get('payload') or entry).get('power') == 'on' if isinstance(entry, dict) else False,
          'the live state of the house: %r' % entry)
    # the events alone: a newer tvOS that answers no FetchAttentionState
    atv.attention = False
    atv.set_state(1)
    check(until(lambda: rt().get('power') == 'standby', 3), 'the power from SystemStatus alone')
    time.sleep(1.2)
    check(rt().get('power') == 'standby', 'kept by the events while FetchAttentionState is not answered: %r' % rt().get('power'))
    atv.set_state(3)
    check(until(lambda: rt().get('power') == 'on', 3), 'awake again by the event')
    atv.attention = True

    # ---- 7. the connection: a drop, another Apple TV, forgotten ---------------------------------
    print('the connection: reconnect, another identity, forgotten')
    n_conn = len(atv.connects)
    time.sleep(1.0)
    check(len(atv.connects) == n_conn, 'one connection kept, not one a poll: %d more' % (len(atv.connects) - n_conn))
    atv.drop()
    check(until(lambda: len(atv.connects) > n_conn and rt().get('ws') is not None and not rt()['ws'].closed, 6),
          'connected again after a drop')
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': 'KEY_DOWN'}, SO)
    check(code == 200 and atv.hid[-1] == (2, 2), 'a key after the drop: %s %r' % (code, out))
    atv.new_identity()
    atv.drop()
    check(until(lambda: rt().get('kind') == 'cert', 8), 'another Apple TV not noticed: %r' % {k: rt().get(k) for k in ('kind', 'error')})
    until(lambda: any('not the Apple TV paired with' in e for e in events()), 4)
    with d.store.lock:
        lv = d.store.db.execute("SELECT level FROM events WHERE detail LIKE '%not the Apple TV paired with%'").fetchall()
    check(len(lv) == 1 and lv[0][0] == 'crit', 'the crit event, once: %r' % lv)
    n_hid = len(atv.hid)
    code, out = say('/api/tv/command', {'id': DEV, 'action': 'key', 'value': 'KEY_HOME'}, SO)
    check(code == 409 and 'not the Apple TV paired with' in out.get('error', ''), 'a key to another Apple TV: %s %r' % (code, out))
    time.sleep(1.0)
    check(len(atv.hid) == n_hid, 'something sent to another Apple TV')
    check((admin_tv(S) or {}).get('cert_bad') is True, 'shown as another one')
    say('/api/tv', {'action': 'pair', 'id': TVID}, S)
    check(until(lambda: pair_state() == 'pin', 4), 're-pair: the PIN')
    code, out = say('/api/tv', {'action': 'pair_pin', 'id': TVID, 'pin': atv.pin}, S)
    check((out.get('pair') or {}).get('state') == 'ok' and rt().get('kind') == '', 're-paired: %r' % out)
    CREDS2 = dict(d.tv_row(TVID).get('creds') or {})
    check(CREDS2['ltsk'] != CREDS['ltsk'], 'a new key of ZIGMon\'s at re-pairing')
    check(until(lambda: rt().get('ws') is not None and not rt()['ws'].closed, 6), 'connected after re-pairing')
    atv.forget()
    atv.drop()
    check(until(lambda: rt().get('kind') == 'denied', 6), 'forgotten by the TV: %r' % rt().get('error'))
    check('pair it again' in (rt().get('error') or '').lower(), 'forgotten: said to pair again: %r' % rt().get('error'))
    say('/api/tv', {'action': 'pair', 'id': TVID}, S)
    until(lambda: pair_state() == 'pin', 4)
    say('/api/tv', {'action': 'pair_pin', 'id': TVID, 'pin': atv.pin}, S)
    check(until(lambda: rt().get('ws') is not None and not rt()['ws'].closed and rt().get('kind') == '', 6), 'paired a third time')
    CREDS3 = dict(d.tv_row(TVID).get('creds') or {})

    # ---- 8. rules, scenes, scripts --------------------------------------------------------------
    print('rules, scenes and scripts')
    check(d._valid_target(DEV) == DEV and d.target_label(DEV) == 'Obývák Apple TV', 'the target: %r' % d.target_label(DEV))
    tgt = next((x for x in d.status()['switch_targets'] if x['value'] == DEV), {})
    check(tgt.get('tv', {}).get('brand') == 'apple' and tgt['tv']['caps']['mute'] is False, 'the editors\' target: %r' % tgt.get('tv'))
    code, out = say('/api/scenes', {'scenes': [{'name': 'Film night', 'actions': [
        {'target': DEV, 'do': 'app:Netflix'}, {'target': DEV, 'do': 'key:KEY_PLAYPAUSE'}]}]}, S)
    check(code == 200, 'a scene with the Apple TV: %s %r' % (code, out))
    sid = (d.scenes() or [{}])[0].get('id')
    n_l, n_h = len(atv.launched), len(atv.hid)
    code, out = say('/api/scene/run', {'id': sid}, SO)
    check(code == 200 and until(lambda: atv.launched[n_l:] == ['com.netflix.Netflix'] and (14, 2) in atv.hid[n_h:], 6),
          'the scene ran: %r %r' % (atv.launched[n_l:], atv.hid[n_h:]))
    rules = d._validate_rules([{'device': DEV, 'key': 'state', 'op': '==', 'value': 1, 'plug': DEV, 'do': 'power:off'}])
    check(rules and rules[0]['do'] == 'power:off', 'a rule: %r' % rules)
    d._fire_spec(DEV, 'key:KEY_SCREENSAVER', 'rule: the screensaver')
    check(until(lambda: (11, 2) in atv.hid, 4), 'a rule\'s fire')
    d._fire_spec(DEV, 'volume:up', 'rule: louder')
    check(until(lambda: atv.hid[-1] == (8, 2), 4), 'a rule: volume:up')
    out = d.object_call('Obývák Apple TV', 'key', 'KEY_GUIDE', 'a script')
    check('Guide' in out and until(lambda: (17, 2) in atv.hid, 3), 'a script\'s key(): %r' % out)
    d.object_call('Obývák Apple TV', 'launch', 'YouTube', 'a script')
    check(until(lambda: atv.launched[-1] == 'com.google.ios.youtube', 3), 'a script\'s launch()')
    try:
        d.object_call('Obývák Apple TV', 'volume', 'mute', 'a script')
        check(False, 'a script\'s mute taken')
    except ValueError as e:
        check('no mute' in str(e), 'a script\'s mute refused: %s' % e)

    # ---- 9. the Stream Deck ---------------------------------------------------------------------
    print('the Stream Deck')
    caps = zigmon.Daemon.deck_default_caps()
    check(caps.get('tv') == {'on': False, 'all': False, 'targets': [], 'hold': False}, 'the tv cap off by default')
    XL = {'id': 'C0FFEE00XL09', 'type': 2, 'name': 'Stream Deck XL', 'cols': 8, 'rows': 4, 'approved': True}
    inst = lambda c: {'id': 'b1' * 16, 'name': 'DESK', 'decks': [XL], 'caps': c}

    def deck(c, body):
        d._deck_setup()
        d._deck_rates.clear()
        return d.deck_do(inst(c), dict(body, deck=XL['id']))
    code, out = deck(caps, {'id': DEV, 'action': 'key', 'value': 'KEY_UP'})
    check(code == 403 and out.get('cap') == 'tv', 'not granted: %s %r' % (code, out))
    granted = d._deck_clean_caps({'tv': {'on': True, 'all': False, 'targets': [DEV], 'hold': False}})
    cat = {x['id']: x for x in d.deck_catalog(inst(granted), True)['items']}
    ci = cat.get(DEV) or {}
    check(ci.get('allowed') is True and ci['tv']['brand'] == 'apple' and 'KEY_APP_SWITCHER' in ci['tv']['keys']
          and 'KEY_MUTE' not in ci['tv']['keys'] and [a['id'] for a in ci['tv']['apps']][:1] == ['com.netflix.Netflix']
          and ci['state']['attrs']['brand'] == 'apple', 'the Apple TV in the extended catalogue: %r' % ci.get('tv'))
    code, out = deck(granted, {'id': DEV, 'action': 'key', 'value': 'KEY_ENTER'})
    check(code == 200 and atv.hid[-1] == (6, 2), 'a deck key: Select: %s %r' % (code, out))
    code, out = deck(granted, {'id': DEV, 'action': 'key', 'value': 'KEY_PLAYPAUSE'})
    check(code == 200 and atv.hid[-1] == (14, 2), 'a deck dial push: Play / Pause: %s %r' % (code, out))
    code, out = deck(granted, {'id': DEV, 'action': 'volume', 'value': 'up'})
    check(code == 200 and atv.hid[-1] == (8, 2), 'a deck dial turn: %s %r' % (code, out))
    code, out = deck(granted, {'id': DEV, 'action': 'volume', 'value': 'mute'})
    check(code == 400, 'a deck mute to an Apple TV: %s %r' % (code, out))
    code, out = deck(granted, {'id': DEV, 'action': 'app', 'value': 'com.apple.TVMusic'})
    check(code == 200 and atv.launched[-1] == 'com.apple.TVMusic', 'a deck app: %s %r' % (code, out))
    code, out = deck(granted, {'id': DEV, 'action': 'power', 'value': 'off'})
    check(code == 200 and until(lambda: rt().get('power') == 'standby', 4), 'a deck power off: %s %r' % (code, out))
    item = next(x for x in d.deck_items(fresh=True) if x['id'] == DEV)
    check(item['state']['on'] is False and item['state']['attrs']['power'] == 'standby' and item['state']['attrs']['can_wake'] is True,
          'the deck state asleep: %r' % item['state'])
    code, out = deck(granted, {'id': DEV, 'action': 'toggle'})
    check(code == 200 and until(lambda: rt().get('power') == 'on', 4), 'a deck toggle wakes it: %s %r' % (code, out))

    # ---- 10. nothing secret ----------------------------------------------------------------------
    print('no secret anywhere')
    d.store.flush(10)
    texts = {'the log': '\n'.join(LOG), 'the events': '\n'.join(events()), 'the status': json.dumps(d.status()),
             '/api/tv': json.dumps(call('/api/tv', session=S)[1]), 'the answers': '\n'.join(ANSWERS),
             'the export': json.dumps(d.export_settings(secrets=False)),
             'the deck catalogue': json.dumps(d.deck_catalog(inst(granted), True)),
             'the deck state': json.dumps(d.deck_items(fresh=True))}
    for name, text in texts.items():
        low = text.lower()
        for c in (CREDS, CREDS2, CREDS3):
            for k in ('ltsk', 'atv_ltpk', 'client_id', 'atv_id'):
                v = c.get(k) or 'nothing'
                check(v.lower() not in low, 'the Apple TV\'s %s in %s' % (k, name))
            check(bytes.fromhex(c['client_id']).decode().lower() not in low, 'ZIGMon\'s pairing id in %s' % name)
    check(not any(atv.pin in line for line in LOG), 'the PIN in the log')

    # ---- 11. remove ---------------------------------------------------------------------------
    code, out = say('/api/tv', {'action': 'remove', 'id': TVID}, S)
    check(code == 200 and d.tv_row(TVID) is None and any('its keys forgotten' in e for e in events()), 'remove: %s %r' % (code, out))
    check(until(lambda: rt().get('ws') is None, 3), 'its connection closed')
finally:
    try:
        atv.stop()
    except Exception:                                      # noqa: BLE001
        pass
    try:
        d.store.flush(5)
    except Exception:                                      # noqa: BLE001
        pass

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)

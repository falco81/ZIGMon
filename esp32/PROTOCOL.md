# ZIGMon ESP32 Gateway: the contract (protocol v1, ZIGMon 5.59.6, firmware 1.0.3)

This is the contract between the firmware (`esp32/ZigmonGateway/`, an Arduino IDE sketch) and
ZIGMon (`zigmon.py`, `web/index.php`). Both sides build from this document and test against the
vectors in section 7. Anything added later must be additive, so that an older ZIGMon or an older
firmware ignores what it doesn't know.

## 1. What it is

An ESP32 (classic, S3 or C3) on the home Wi-Fi. Its features come as **modules**; the first is
**Yeelock**, which drives Xiaomi Yeelock locks over BLE and handles several locks on one ESP.
ZIGMon pairs with the gateway, **detects** its modules and what they expose (**entities**),
and controls them. An entity is described generically, so a future module (a relay, a reed
contact, an IR blaster, a sensor) needs no change in ZIGMon to be shown and controlled.

## 2. Security

- **Transport: HTTPS only**, on port 443, from `esp_https_server`.
  - On first boot the firmware makes an EC P-256 key and a self-signed certificate with mbedTLS
    (CN `zigmon-gw-<last 6 hex of the MAC>`, valid 20 years) and keeps both in NVS.
  - Its **SHA-256 fingerprint** (of the DER certificate, as 64 lowercase hex) is shown by the
    serial CLI (`fingerprint`) and on the web UI's System page.
  - Port 80 serves only a redirect to https.
- **ZIGMon pins** that fingerprint when it pairs, the same way the Stream Deck plugin pins a
  self-signed certificate. A different certificate later is refused, and ZIGMon offers
  "re-pair" with a clear warning.
- **Pairing:**
  1. On the ESP (web UI → ZIGMon → "Pair with ZIGMon", or the CLI `pair`), the user gets a
     **6-digit code**, valid 10 minutes and used once.
  2. In ZIGMon (Settings → Devices → ESP32 gateways → Add), the user enters the address and
     the code. ZIGMon shows the certificate fingerprint, and the user confirms it matches the
     ESP's.
  3. ZIGMon `POST /zigmon/v1/pair` with
     `{"v":1,"nonce":"<32 hex>","proof":"<hex>","zigmon":"<ZIGMon's name>","key":"<64 hex>"}`, where:
     - `proof = HMAC-SHA256(key = the 6 code digits as ASCII, msg = "zigmon-pair-v1\n" + fingerprint + "\n" + nonce)`;
     - `key` is a fresh random 32-byte **device key** from ZIGMon.
  4. The ESP checks the proof (constant-time compare), keeps the key in NVS and answers
     `{"ok":true,"id":"<gateway id = 12 hex of the MAC>","name":...,"fw":"1.0.0"}`.
  5. The code is spent whether pairing succeeds or fails. Five wrong proofs lock pairing for
     15 minutes.
- **Every later request from ZIGMon** carries these headers:
  - `X-Zigmon-Ts`: Unix seconds;
  - `X-Zigmon-Nonce`: 32 hex characters;
  - `X-Zigmon-Sig`: the signature (below).

  The ESP rejects with 401 when:
  - the time is more than 120 s from its clock, while its clock is set;
  - it has seen the nonce in the last 300 s (it keeps a ring of 64);
  - the signature is wrong.

  While its clock is not set (`time < 1700000000`), the ESP **takes ZIGMon's `X-Zigmon-Ts` as
  its time**, but only after the signature checks. This lets Yeelock work in a home without
  internet NTP.

  The signature:

  ```
  sig = hex(HMAC-SHA256(device key, METHOD + "\n" + PATH + "\n" + TS + "\n" + NONCE + "\n" + hex(SHA256(body))))
  ```

  - PATH includes the query string, exactly as sent.
  - The body is the raw request bytes; an empty body hashes `""`.
- The ESP **signs its answers too**, so a pinned-cert failure can't be papered over:
  - `X-Gw-Sig = hex(HMAC-SHA256(device key, "resp\n" + NONCE + "\n" + status code + "\n" + hex(SHA256(response body))))`.
  - ZIGMon checks it.
- `POST /zigmon/v1/unpair` (signed) forgets the key. Factory reset forgets everything.
- **The web UI is password-protected:**
  - **Setting the password:** none is set at first. Until one is set (from the CLI
    `password`, or the web UI's first-run page), the web UI shows only "Set the admin
    password" and nothing else. The first-run page is only reachable within 10 minutes of a
    boot, or after the CLI `webinit`.
  - **Storing it:** the password is kept as PBKDF2-HMAC-SHA256 (10000 rounds, 16-byte salt),
    never in clear.
  - **Sessions:** a 128-bit random token in a `HttpOnly; Secure; SameSite=Strict` cookie,
    expiring after 12 h. At most 4 sessions; a new one evicts the oldest.
  - **Brute force:** after 5 failed logins, 60 s lockout, doubling up to 1 h.
  - **Single sign-on from ZIGMon** (firmware 1.15.5): a one-time token from the signed `POST /zigmon/v1/sso` makes the
    same session (section 27).
  - **CSRF:** every POST needs the `X-Gw-Csrf` header equal to the session's CSRF token.
  - **Headers:** CSP `default-src 'self'; style-src 'self' 'unsafe-inline'`, plus
    `X-Frame-Options: DENY`.
- **Secrets** are never printed in full anywhere (serial, web, logs, API): Wi-Fi password, admin
  password, device key, Yeelock sign keys. The UI shows "set" and the last 2 characters only.
- **Settings persist in NVS** through `Preferences`, the ESP32's replacement for EEPROM:
  namespace `zgw`, plus one namespace per module (`m_yeelock`). The CLI's `factory-reset`
  (asked twice: `factory-reset` then `factory-reset YES` within 30 s) erases them all, plus the
  certificate, and reboots.

## 3. Serial CLI (115200 baud, line-based, `help` lists all)

| Command | Does |
|---|---|
| `help [cmd]` | every command, one line each |
| `status` | firmware, uptime, Wi-Fi (SSID, IP, RSSI), time synced, paired (ZIGMon name), modules |
| `wifi scan` | the networks around |
| `wifi set <ssid> [password]` | saves and connects. Quotes are allowed for spaces. |
| `wifi forget` | |
| `wifi static <ip> <mask> <gw> [dns]` / `wifi dhcp` | |
| `hostname <name>` | mDNS `<name>.local`; default `zigmon-gw-xxxxxx` |
| `password` | asks for the new admin password twice; never echoed (it echoes `*`) |
| `webinit` | re-opens the first-run password page for 10 minutes |
| `fingerprint` | the certificate SHA-256 |
| `pair` / `unpair` | shows a pairing code / forgets ZIGMon |
| `time [unix]` | shows or sets the clock |
| `net ...` | network and time settings and network tests (firmware 1.0.2; see README section 8b) |
| `mem` | memory: internal RAM, PSRAM, the mbedTLS allocator, task stacks (firmware 1.0.2) |
| `modules` | each module, its version and its entities |
| `<module> ...` | the module's own commands, e.g. `yeelock list`, `yeelock add <name> <SN> <signkeyhex>`, `yeelock del <id>`, `yeelock scan`, `yeelock do <id> open\|unlock\|lock\|battery` |
| `led info\|off\|status\|manual`, `led pin <n>`, `led bright <n>`, `led color <name>`, `led test [colour]` | the Status LED (section 9.2, firmware 1.0.1) |
| `led red info\|on\|off\|status\|identify\|test\|find`, `led red pin <n> [low]` | the second (plain GPIO) LED and its pin finder (section 9.3, firmware 1.0.2) |
| `identify [s]`, `identify off` | blink the LED for s seconds, 1-240 (section 9.1, firmware 1.0.1; 1.7.3: up to 240, `off` stops it) |
| `log [error\|warn\|info\|debug]` | |
| `fw`, `fw rollback`, `fw mark-valid` | the firmware: running and other partition, update state; boot the other one; confirm a pending-verify image (section 10, firmware 1.0.3) |
| `reboot` | |
| `factory-reset` | see above |

(firmware 1.3.2) The same lines run from the web UI too: its Console page (section 11.12), except `webinit` and
`password`; restarts and erasures ask for a typed word there.

## 4. The web UI (HTTPS, a phone-friendly single page served from flash)

It uses a dark theme in ZIGMon's dashboard palette (bg `#0D1117`, panel `#161B22`, line
`#262C37`, text `#E6E9EF`, dim `#8B94A3`, ok `#3FB950`, warn `#D29922`, crit `#F85149`,
info `#58A6FF`), and no external resources.

Pages:
- **Overview:** Wi-Fi, time, ZIGMon pairing, the modules' cards.
- **Wi-Fi:** scan, choose, password.
- **Network** (firmware 1.0.2): DHCP or static IP, DNS automatic or manual (also with DHCP),
  hostname, TX power, power save, the :80 redirect; NTP servers, interval, sync now, the POSIX
  time zone, date and clock formats; network tests (DNS, TCP, HTTPS, NTP, ping). Wi-Fi, address,
  DNS and TX power changes are tried and reverted after 60 s unless the gateway is connected
  again (safe apply). Not part of the ZIGMon API in protocol v1.
- **ZIGMon:** pair (shows the code big, with a countdown), the fingerprint, unpair.
- **Modules:** each module's own page. Every module describes its settings as a small schema,
  so the UI draws forms generically. (Firmware 1.0.2) Entity cards carry controls by type: a
  `select` a segmented choice (or a dropdown for many options), a `number` a slider within its
  `min`/`max`/`step` (sent at most every 300 ms while dragged, and on release), a `switch` an
  on/off toggle. The Status LED page draws one control card per LED instead (section 9.3).
- **System:** firmware, memory (internal RAM, PSRAM, task stacks; firmware 1.0.2), (firmware
  1.1.1) storage: the flash and every partition, the app slots, NVS (section 10.5), change
  password, hostname, reboot, factory reset (typed confirmation), and the log tail.
- **Firmware** (firmware 1.0.3, section 10): the running and the other partition, upload a `.bin`,
  the versions ZIGMon offers (Install asks ZIGMon), roll back, the update's progress.

The Yeelock page:
- the locks, each with its name, S/N, key set/unset (last 2), battery, last action and result,
  plus buttons for Open / Unlock / Lock / Battery;
- "Add lock", with a BLE scan listing nearby `EL_*` devices to pick from;
- edit and delete.

## 5. The ZIGMon API on the ESP (all signed, JSON)

| Method, path | Answer |
|---|---|
| `GET /zigmon/v1/hello` | `{"v":1,"id","name","fw","model":"esp32\|esp32s3\|esp32c3","mac_tail":"a1b2c3","time_set":bool,"uptime":s,"rssi":dBm}` |
| `GET /zigmon/v1/describe` | `{"v":1,"modules":[{"id":"yeelock","name":"Yeelock locks","version":"1.0.0","entities":[ENTITY...]}]}` |
| `GET /zigmon/v1/state` | `{"v":1,"seq":n,"entities":{"<entity id>": STATE}}` |
| `GET /zigmon/v1/events?after=<seq>&wait=<s ≤ 25>` | long poll: `{"v":1,"boot":"<8 hex per boot>","seq":n,"events":[{"seq","entity","state":STATE,"what":"…"}]}`. A changed `boot` means re-describe. |
| `POST /zigmon/v1/command` | `{"entity","action","args":{}}` → `202 {"ok":true,"job":"<id>"}`, then the result as an event; or `4xx {"ok":false,"error":"…"}` (busy 409, unknown 404, bad 400) |
| `POST /zigmon/v1/unpair` | `{"ok":true}` |
| `POST /zigmon/v1/identify` | `{"seconds": 0-240}` → `{"ok":true,"seconds":n}`: blink the LED (section 9.1, firmware 1.0.1; `hello` says `"identify": true`; 1.7.3: 0 stops it, `hello` has `identify_left` while it runs) |
| `POST /zigmon/v1/sso` | `{}` → `{"ok":true,"token":"<43 base64url>","ttl":30}`: a one-time sign-in to the web page (section 27, firmware 1.15.5; `hello` says `"sso": 1`) |
| `POST\|GET /zigmon/v1/known` | what ZIGMon already has by another route, and what the gateway heard of it (11.11) |

ENTITY:

```json
{"id": "yeelock.front", "module": "yeelock", "type": "lock", "name": "Front drawer",
 "actions": ["open", "unlock", "lock", "refresh"],
 "attrs": [{"key": "battery", "label": "Battery", "type": "number", "unit": "%", "min": 0, "max": 100}],
 "confirm": ["open", "unlock"]}
```

- `type` is one of: `lock`, `switch`, `sensor`, `binary_sensor`, `button`, `cover`, `number`,
  `select`, `text`; (11.2) `climate`; (11.9) `light`. Unknown types are shown read-only.
- `confirm` lists actions that ZIGMon should treat as sensitive: hold-to-confirm on the deck,
  a confirm dialog on the dashboard.

STATE:

```json
{"available": true, "value": "locked"|"unlocked"|"unknown", "busy": false, "attrs": {"battery": 87},
 "last": {"action": "open", "ok": true, "at": 1764340000, "msg": "…"}}
```

For a lock, `value` is derived from the last successful command; the lock itself does not report it.

### 5.2 Store-and-forward: events kept while ZIGMon is away (firmware 1.3.0, ZIGMon 5.62, additive)

Only on a gateway whose data partition is switched on (10.6). Nothing changes for a ZIGMon before 5.62: it never asks,
and the gateway keeps at most 512 KB (the oldest quarter goes when it is full).

- **When**: the gateway is paired and ZIGMon has not asked for `/events` for 90 s (a long poll answers within 25 s, so a
  ZIGMon that is there asks far more often). From then on every event of the kinds `state`, `result`, `press` and
  `*_received` is kept in order on the flash - first the ones still in the RAM ring that ZIGMon had not fetched. `busy`,
  `added`, `removed` and `fw_request` are not kept: ZIGMon describes the gateway again and reads its state anyway.
- **`hello`** adds `"store_forward": true` and `"stored": n` (the events waiting).
- **`GET /zigmon/v1/stored?after=<rid>&max=<0-20>`** (signed, as everything): every kept event up to `after` is
  acknowledged (dropped), then the next `max` (default 20) come, oldest first:

  ```json
  {"v":1,"enabled":true,"events":[{"rid":1205,"seq":17,"boot":"9f3a01c2","entity":"blesense.hall_motion",
    "state":{...},"what":"state","at":1795900000,"replayed":true}, ...],"more":true,"count":36,"last":1240,"dropped":0}
  ```

  An event is the object of `/events` (8.4, 11.5.4, 11.10.2: `press`, the received code's keys) plus `rid` (counts up,
  never reused while something is kept), `boot` (the boot it happened in: its `seq` is of that boot), and
  `"replayed": true`. `at` is when it happened (0 / absent when the clock was not set then: ZIGMon drops those).
  A call with `max=0` only acknowledges. A gateway with the data partition off answers `{"v":1,"enabled":false,
  "events":[],"more":false}`. A call counts as ZIGMon being there (nothing more is kept).
- **ZIGMon 5.62** asks right after `hello` when it (re)connects and `stored` > 0, before it reads `/state`: page after
  page, `after` the last `rid` it got, then once more with `max=0`. Each event goes into the history at its `at`: the
  entity's numbers as samples, an input button's press (11.10.2) as an action - and nothing else: no rule, no button
  binding, no notifier edge, no alert runs for a replayed event, and the live state stays what `/state` says. One event
  in ZIGMon's log says how many it took and from when to when.

### 5.3 What a thing is, whatever it is called: the ENTITY's `uid` (additive; GW_FW_VERSION unchanged)

An entity id is made from the name once, when the thing is added, and kept when it is renamed on its page (the
`id` field is `create_only`). A thing deleted and added again under another name - a lock imported again, a sensor
added again - gets a new id. So that ZIGMon still knows it, an ENTITY may carry **`"uid"`**: an opaque string (at most
96 characters, `[A-Za-z0-9_.:@#/+=-]`, compared without regard to case) that names the thing itself and stays the
same under any name and any id on that gateway's module. Firmware with it:

| Module | `uid` |
|---|---|
| `tuyalock` | `uuid:<the lock's uuid>` |
| `yeelock` | `sn:<the lock's serial number>` |
| `blesense` | `mac:<AA:BB:CC:DD:EE:FF>`; its sub-entities (11.10) `mac:<...>#<their part of the id>` (`#button`, `#motion`) |
| `blepresence` | the tag's identity, as `tag` (11.10 6., 11.13) |

Other modules have none (their items are only ever edited, their ids kept): ZIGMon treats a thing without one as before.

ZIGMon (the release after 5.95.2, `esp_detect`), on each `describe`: a thing that went (from what was described before, or from what it
keeps as gone) and one that came under another id are **one thing renamed** when their `uid`s are equal - or, with no
`uid` on either side (an older firmware, or a description kept from before it), when the module, the type and an
address it reports (`mac`, `tag`, 1-Wire `rom`) are equal; and only when exactly one fits each way. A sub-entity
without a `uid` goes with its parent (the same part of the id under the renamed parent). A renamed thing **keeps its
device id** (`esp:<gw>:<the first entity id>`, kept in the gateway's row as `dev_eids`): its history, deck keys (kept by
the Stream Deck app and ZIGMon Notifier on the PCs), rules, scenes, button bindings, rooms and people go on, a command
goes to the new entity id, its state and what was chosen for it in Detect follow, and an event says
"<old> renamed to <new> on ESP32 gateway <gw> (was <old id>)". A new thing that comes under an id a renamed thing's
device keeps gets a device id of its own (`<id>..2`). A rename that keeps the id shows the new name too: a name given
in ZIGMon gives way to it (not when the module's version changed in the same describe - a firmware renaming its own
thing), and scripts and messages that wrote the old name write the new one. Detect's answer adds `renamed`
(`[{id, from, name, was}]`) and `kept_gone`; what ZIGMon could not tell is one thing is re-attached by hand in Detect
("No longer on ... - It is now ...", action `reattach`): the gone one's device stays, the duplicate's readings and every
setting naming it move onto it. A gateway that does not send `uid` loses nothing: the address match, or the hand.

### 5.4 A thing switched off on the gateway itself (additive; Yeelock 1.2.0, Tuya locks 1.3.0)

A lock has its own on/off switch on the gateway's page (its card, Edit's *On* field, `/api/m/<module>/x/enable`
`{id, enabled}`, the CLI's `<module> item <id> on|off`; kept in the module's NVS as `o<n>`, a lock from before is on).
Off: the gateway never connects to it (no command, no check, no battery reading, no scan caching its address; a
connection kept open for it is closed), and it is **not described**: no ENTITY in `describe`, no STATE, a `command`
to it answers `404` (`unknown entity (this lock is switched off on the gateway)`). Instead its module's entry in
`describe` carries **`"off"`**: the entity ids of its things switched off (only the ids; the key is left out when
there are none). Switching off emits `"removed"`, on again `"added"` (an item added switched off emits nothing).

ZIGMon (the release after 5.96.0): a thing in `off` that it had in use is kept as gone with `switched_off` - off on
purpose, as a module switched off (5.60): its device offline without an availability event (so no alert), no "gone"
warning or card, not among the devices that need attention; Detect lists it under "No longer on <gateway>" marked
switched off (no re-attach offered), and what was chosen for it is kept. Never the old half of a rename (5.3). Back in
`describe`, it is the same device (the same id, history, deck keys, rules, scenes), used as before, online without an
"online" alert, and not said as new. An older ZIGMon ignores `off` and treats the lock as gone.

## 6. The Yeelock module (BLE, NimBLE-Arduino 1.4.x)

The device is found by its advertised name `EL_<SN>`. Its address is cached and rescanned on
failure.

| Purpose | UUID |
|---|---|
| Commands (write) | `58af3dca-6fc0-4fa3-9464-74662f043a3b` |
| Notifications | `58af3dca-6fc0-4fa3-9464-74662f043a3a` |
| Battery | service `0x180F`, characteristic `0x2A19` |

The packets are 20 bytes. `ts` is Unix UTC, 4 bytes big-endian. HMAC-SHA1 is keyed with the
sign key's bytes.

- **Time:** `08 40 ts(4) HMAC(bytes 0-5)[0:14]`.
- **Action:** `01 50 ts(4) mode(1) HMAC(bytes 0-6)[0:13]`. The mode is 00 open (unlock, then
  re-lock), 01 unlock or 02 lock.

The flow:
1. Connect and subscribe.
2. Send the time packet.
3. Send the action.
4. Collect notifications for up to 4 s.
5. If one starts with `0x09`, resend the time, then the action, once.
6. A notification not starting with `0x09` counts as the answer.

Rules:
- BLE work runs on its own FreeRTOS task with a queue, so HTTPS and the CLI stay responsive.
- One BLE job at a time across all locks; the others wait in the queue (at most 8, else 409 busy).
- The battery is read on every connection, and every 12 h when idle.
- Sign keys are hex of 8-32 bytes.

## 7. Test vectors (both sides' tests use them)

- **Request signature.** Device key `000102…1f` (bytes 0..31); method `POST`; path
  `/zigmon/v1/command`; ts `1764340000`; nonce `00112233445566778899aabbccddeeff`; body
  `{"action":"unlock","entity":"yeelock.front"}`:
  - body SHA-256 = `718db82c79edadd8a8b3967f1c4d93a9075fc9f46fb21626c56bacd21c1b6ca4`
  - sig = `9477fb4d74063d5884e02f074529b34194f46ebaa6559387c286c87c182ca83b`
- **Pairing proof.** Code `482913`; fingerprint `ab` × 32; nonce `0f` × 16:
  - proof = `268cac3700bba1a1cc76025483c59235fd45de76a55bad403a3d66a597bdd59a`
- **Yeelock packets.** Sign key `00112233445566778899aabbccddeeff` (a fake key); ts `0x5c84ff2f`:
  - time packet = `08405c84ff2f55748c652e3c83fc10a7cddc7c9f`
  - unlock (mode 01) = `01505c84ff2f01674720aeda9918f538e1471bca`
- **Response signature** (additional vector, same device key `000102…1f`): nonce
  `00112233445566778899aabbccddeeff`, status `202`, body `{"ok":true,"job":"j1"}`:
  - X-Gw-Sig = `6824610d10be8ab28a3c1b7e651f4deeba285b2471073559e2db578e0f141325`
- **Yeelock packets, the other modes** (same key and ts): open (mode 00) =
  `01505c84ff2f0079fe2c69af14b432f22845a8e0`, lock (mode 02) = `01505c84ff2f026a65780114a9a0d3e21204a637`.

## 8. Details pinned down

These were left open above; both sides now do exactly this.

1. **Pairing errors.** A wrong, used, expired or missing code answers **401**
   `{"ok":false,"error":"…"}`. While pairing is locked after five wrong proofs, the answer is
   **429** `{"ok":false,"error":"pairing locked for N s","retry_in":N}`. A malformed body
   (bad JSON, wrong field lengths, `v` other than 1) answers **400**. Only a well-formed proof
   spends the code and counts towards the lockout.
2. **The `/pair` answer is not signed** (ZIGMon has no reason yet to trust the key round trip).
   ZIGMon then sends a signed `GET /zigmon/v1/hello` straight away, and a correctly signed
   answer to it is what confirms the pairing.
3. **Error answers are signed too.** Every answer to a request with a well-formed
   `X-Zigmon-Nonce` carries `X-Gw-Sig` whenever the gateway holds a device key, 4xx included
   (401 for a bad signature, 404, 405, 409, 413, …). Unsigned are only: `/pair`, and answers
   while not paired. ZIGMon trusts only the status code of an unsigned non-2xx answer and
   refuses an unsigned 2xx. `/unpair`'s answer is signed with the key it is dropping.
4. **Job ids in events.** The events a command causes carry `"job":"<id>"` (the id its 202
   returned) next to `entity`; `what` is `"busy"` when the job starts and `"result"` when it
   ends, and the result's `state.last.action` is the command's action. ZIGMon may also match by
   entity and action.
5. **`set` and number/select metadata.** A `set` action takes `args: {"value": v}`. An ENTITY may
   carry optional `options` (for `select`: strings, or `{"value","label"}`), and `unit`, `min`,
   `max` and `step` (for `number`).

Additive fields the firmware sends (older ZIGMon ignores them):

- `hello`: `boot` (the same 8 hex as the events' `boot`) and `modules` (the module ids).
- `events`: `"gap": true` when events after `after` were already dropped from the ring (or
  `after` is from another boot); re-read `/state` then. Each event may carry `at` (Unix s).
- `events.what` is also `"state"` (a change not caused by a job), `"added"` and `"removed"` (an
  entity appeared or went away: describe again).
- STATE: `problem` (e.g. `"wrong_key"`: the lock rejected the sign key) and `last.problem`
  (`not_found`, `connect`, `wrong_key`, `protocol`); Yeelock entities also carry the attr `rssi`.
- Yeelock notifications are decoded (from aso824/yeehack): `0x02` UNLOCK_START, `0x03` UNLOCK_CMP,
  `0x04` LOCK_START, `0x05` LOCK_CMP, `0x25 0x40` INVALID_OPCODE, `0xFF` TX_SIGN_INVALID (a wrong
  sign key: the job fails at once, without a retry). `value` follows UNLOCK_CMP / LOCK_CMP; an
  open (mode 00) ends with LOCK_CMP, so it ends `locked`.
- mDNS: `_https._tcp` and `_zigmon-gw._tcp` on port 443, TXT `id`, `v`, `fw`.

## 9. Identify and the Status LED module (firmware 1.0.1, additive)

### 9.1 Identify

`POST /zigmon/v1/identify` (signed, like every request) with `{"seconds": n}`, n 1-240 (firmware 1.7.3: 0 stops it, and identify shows in silent mode too, with the board's own LEDs when the led module does not run); an empty
body or no `seconds` means 10.

- The gateway blinks its LED bright white/cyan (250 ms each, full brightness whatever the
  brightness setting) for n seconds, then the LED shows again what it showed before.
- Answers `200 {"ok":true,"seconds":n}`; `400` for a bad `seconds`; `409` when there is nothing
  to blink (no LED pin set). A new identify while one runs starts the time again.
- `hello` carries `"identify": true` when the gateway can do it (a gateway without it omits the
  field; an older ZIGMon ignores it). ZIGMon shows its Identify button only then.
- The same from the serial CLI (`identify [s]`) and the web UI (System → "Identify (blink the
  LED)", `POST /api/system/identify`).
- While it runs, `led.status`'s attr `identify` holds the seconds left; a `state` event goes out
  when it starts and when it ends.
- (1.6.4) In silent mode identify shows only with `keep_brief` (on by default).

Silent mode (1.6.3, customisable since 1.6.4): the board's LEDs dark - the status RGB LED and the
second LED, the link LED, the RJ45 jack's LEDs - whatever their own settings say.
- `GET /api/system` carries `"silent": true|false` (dark now) and `"silent_set"`: `mode`
  (`off`|`always`|`window`), `from`/`to` (`"HH:MM"`, the daily window, across midnight when `from` is
  later; equal = all day; a window waits for the clock), `keep_status`, `keep_link`, `keep_rj45`,
  `keep_brief` (what stays lit; identify and the LED tests), `active`, `clock_set`, and `leds`
  (`status`, `link`, `rj45`: which this board has).
- `POST /api/system/silent` with any of those keys saves and applies them at once; answers the
  record, or `400 "<key>: why"`. Off by default; the board button's long-press countdown always shows.
- ZIGMon's gateway settings: section `system`, fields `silent_mode`, `silent_from`, `silent_to`,
  `silent_keep_status|link|rj45|brief` (1.6.3's `silent: true|false` is still taken: always / off).

### 9.2 The `led` module (Status LED)

The board's addressable RGB LED (WS2812): **GPIO 48** on the ESP32-S3-DevKitC-1 and most N16R8
boards, **GPIO 38** on some revisions and clones. Settings in NVS namespace `m_led`:

| Setting | Values | Default |
|---|---|---|
| `pin` | -1 (no LED) or a GPIO that may drive it | the board's `RGB_BUILTIN`/`PIN_RGB_LED`, else 48 on the S3, else -1 |
| `mode` | `off`, `status`, `manual` | **`off`** |
| `brightness` | 1-255; every colour and signal is scaled by it | 32 |
| `color` | the manual colour: `white`, `red`, `green`, `blue`, `yellow`, `cyan`, `magenta`, `orange` | `white` |

Pins refused: on the S3 the strapping pins 0, 3, 45, 46, the SPI flash/PSRAM 26-32 and 33-37
(35-37 hold the octal PSRAM of an N16R8), USB 19/20, UART0 43/44 and 22-25 (not there); on the
classic ESP32 6-11, 0, 2, 5, 12, 15, 1, 3, 16, 17, 34-39; on the C3 12-17, 2, 8, 9, 18-21 - except
the board's own LED pin (the C3 DevKitM-1 has it on the strapping pin 8).

At boot the firmware writes the LED dark **first thing in `setup()`**, before anything else, so a
board that lights it at power-up does not stay lit.

Entities (generic types; ZIGMon needs no LED-specific code to show and control them):

| Entity | Type | Actions | `value` |
|---|---|---|---|
| `led.status` "Status LED" | `switch` | `on` (mode `manual`, the manual colour), `off` (mode `off`) | `"on"` unless the mode is `off`; attrs `mode`, `color`, `brightness`, `pin`, `identify` |
| `led.mode` "LED mode" | `select`, options `off`, `status`, `manual` | `set` | the mode |
| `led.color` "LED colour" | `select`, options `off` and the colours | `set`: a colour → that colour, mode `manual`; `off` → mode `off` | the colour while `manual`, else `"off"` |
| `led.brightness` "LED brightness" | `number`, `min` 1, `max` 255, `step` 1 | `set` | 1-255 |

- A command answers `202` with a job as usual; the result event follows at once (8.4), and the
  other three entities get a `state` event. `available` is false while `pin` is -1.
- Changes from ZIGMon **persist in NVS** like those from the CLI and the web UI, but debounced:
  written at most once every 2 s, and always after the last change (a dragged slider does not
  wear the flash).
- Status mode (in order of priority; all scaled by the brightness):

| Signal | Shown |
|---|---|
| no certificate or HTTPS down | red, solid |
| a pairing code is open | white pulse |
| a job failed (e.g. a wrong Yeelock key) | amber blink, for 4 s |
| Wi-Fi connecting | blue blink (1 s) |
| a BLE job running | a short magenta flash |
| Wi-Fi up, not paired with ZIGMon | slow cyan breath |
| paired, ZIGMon not heard for 2 min | dim green, slow breath |
| paired, ZIGMon talking to it | dim green (a third of the brightness), solid |

### 9.3 The second LED: a plain GPIO (firmware 1.0.2, additive)

Besides the RGB LED, the `led` module drives one single-colour LED on a GPIO. **Most often there
is nothing to drive:** on the ESP32-S3-DevKitC-1 and most N16R8 clones the board's red LED is the
**power LED**, wired to 3V3, lit whenever the board has power, and no GPIO reaches it. Some clones
put a user LED on a GPIO (often 2, sometimes 21); a red LED that flickers with serial traffic is
a UART TX/RX light, not switchable either. So the second LED is **off and without a pin** by
default, and a pin finder tells which (if any) GPIO drives it.

Settings (NVS namespace `m_led`, key `cfg2`, a record of its own: a 1.0.1 record stays valid):

| Setting | Values | Default |
|---|---|---|
| `pin2` | -1 (none) or a GPIO: the rules of 9.2 (strapping, flash/PSRAM 26-37 on the S3, USB 19/20, console 43/44), without the board-pin exception, and never the RGB LED's `pin` | **-1** |
| `pin2_active_low` | `false`: lit when the pin is HIGH; `true`: lit when LOW (the LED wired from 3V3 to the pin) | `false` |
| `mode2` | `off`, `on`, `status`, `identify` | `off` |

Entities (generic types, so an older ZIGMon shows them as a switch and a choice):

| Entity | Type | Actions | `value` |
|---|---|---|---|
| `led.red` "Second LED" | `switch` | `on` (mode `on`), `off` (mode `off`) | `"on"` unless `mode2` is `off`; attrs `mode`, `pin`, `active_low` |
| `led.red_mode` "Second LED mode" | `select`, options `off`, `on`, `status`, `identify` | `set` | `mode2` |

`available` is false while `pin2` is -1. Commands, results and the save debounce work as in 9.2;
a command to any `led.*` entity sends a `state` event for the others.

What it shows:
- `off`: dark, always (even during identify);
- `on`: lit;
- `status`: the signal of 9.2 as a pattern - an error (HTTPS down, a job failed) a fast blink
  (150 ms on / 150 ms off), a pairing code open a blink (500 / 500), Wi-Fi connecting a slow
  blink (1 s / 1 s), a BLE job a 60 ms flash every 600 ms, not paired a 100 ms blip every 3 s,
  paired with ZIGMon quiet on with a 150 ms dip every 4 s, paired and talking steadily on;
- `identify`: dark, except while identify runs.
- Identify blinks it (250 ms on / 250 ms off, with the RGB LED's white half) in every mode but
  `off`. `hello`'s `identify` is true when either LED can show it.

Its test and the pin finder (web UI only, `GET`/`POST /api/m/led/x/<name>`, session and CSRF as
every web UI call; not part of the ZIGMon API):
- `POST x/test2` blinks it 200 ms on / 200 ms off for 3 s (`409` without a pin).
- `POST x/find` starts the pin finder, `POST x/find {"stop":true}` stops it, `GET x/find` reads
  it: `{"running", "pin", "index", "count", "step_ms", "left_ms", "pins"}`. It drives every GPIO
  the rules allow (the RGB LED's pin excluded), one after the other for 2 s each, 250 ms HIGH and
  250 ms LOW (so either polarity blinks), then lets each go (an input again, as after reset).
  Nothing is stored; the user sets the pin they saw blink.
- The CLI's `led red find` does the same and prints each GPIO as it is tried, then: "If none lit
  it, the red LED is the power LED and cannot be switched."

## 10. Firmware updates and remote configuration (firmware 1.0.3, ZIGMon 5.59.6, additive)

### 10.1 The firmware marker

Every firmware image embeds one marker string in its rodata, kept by the linker:

```
ZGWFW1|<version>|<chip>|<protocol>|<build unix>|
```

For example, `ZGWFW1|1.0.3|esp32s3|1|1764400000|`.

- `chip` is `esp32`, `esp32s3` or `esp32c3` (later `esp32c5`, `linux` for the Raspberry Pi build, `rp2350` for the
  Raspberry Pi Pico 2 W).
- (Pico 2 W) The `rp2350` update is not the program itself but gzip (deflate) of it, whose header carries the marker as its
  comment (gzip FLG.FCOMMENT, so it is read without inflating): `1f 8b 08 10 <mtime 4> 02 ff ZGWFW1|...|rp2350|...|rpi-pico2w| 00
  <deflate> <crc32> <isize>`. The gateway refuses anything else for that chip before writing (`picoImageProblem`), ZIGMon
  inflates it and checks the CRC, the size (at most 2 MB) and that the program carries the same marker. Its first install
  is a UF2 (firmware.json `large_builds[].uf2`), never sent over the network.
- ZIGMon and the gateway find the marker by scanning the `.bin`, which is the app image that
  Arduino IDE's *Sketch → Export Compiled Binary* writes as `ZigmonGateway.ino.bin`.
- An image without the marker, for another chip, or not starting with the ESP app-image magic
  0xE9, is refused.

### 10.2 Updating (OTA)

The gateway writes the image to the inactive OTA partition (`esp_ota_begin` / `write` /
`end`) and checks the SHA-256 of the whole image against the one announced. Only then does it
set the boot partition and reboot.

**Rollback:**
- The new image boots in pending-verify state.
- It marks itself valid (`esp_ota_mark_app_valid_cancel_rollback`) once Wi-Fi is up and its
  HTTPS server runs, or, if it is paired, once ZIGMon has made a signed request.
- If neither happens within 120 s, it reboots into the previous image.
- This works even where the bootloader has no rollback support, through an NVS flag and
  `esp_ota_set_boot_partition` of the previous partition.

**(Pi, helper 3) 10.2.1 The system files.** The Raspberry Pi program carries a system bundle (the root helper, its
systemd units, the first start reader, the BlueZ policy; esp32/linux/pi/sysbundle.py). At start, and from the System
page (`GET`/`POST /api/system/helper`), the gateway asks its root helper (`system-update {"slot"}`) to put them in when
the bundle the helper put in last is another one. The helper reads the program itself and takes it only when it is the
installed one (root's own, nobody else may write it) or when `fw/signed-<sha256>.json` beside the slots (from GitHub's
firmware.json, or the one ZIGMon sends with `begin`) is signed by a release key it holds and names that SHA-256 and
size; each file goes to its fixed place (written beside it, renamed over it, the helper itself last), never a lower
helper version. A helper older than 3 cannot: the System page then shows the one command that puts the new helper in.

Signed API, at no more than 1 MB/min, and refused while a BLE job runs:

| Method, path | Body / answer |
|---|---|
| `GET /zigmon/v1/firmware` | `{"running":{"version","chip","build","partition"},"other":{"version","build","valid":bool}\|null,"state":"idle"\|"receiving"\|"verifying"\|"rebooting"\|"pending_verify","progress":0-100,"offer":[...],"request":{...}\|null}` |
| `POST /zigmon/v1/firmware/begin` | `{"size":n,"sha256":"64 hex","version":"x.y.z","downgrade":bool}` → `{"ok":true,"chunk":16384}`; 409 when busy; 400 when the chip or size is wrong. `downgrade` must be true when the version is lower than the running one. (Pi, ZIGMon 5.93.2) Optional `"manifest"` and `"manifest_sig"`: the firmware.json naming the image and its signature, base64 - a Raspberry Pi gateway keeps them beside its slots when they are signed by the release key and name its chip, board and this SHA-256, so its root helper can take the system files the image carries (10.2.1); other gateways ignore them. (1.15.8, ZIGMon 5.95.1) Optional `"gentle": true`, a **gentle start**: the gateway keeps it for the image's first start only (NVS `zgw_ota/gentle`), and the new image, while on trial, starts its Wi-Fi at 8.5 dBm (its set TX power when that is lower) and takes its own TX power back once it is confirmed; after a rollback, or on the next start, it is gone. For a board on a weak supply that browns out at the start's peak current - a reset on trial is a rollback. hello says `"ota_gentle": true`. Older gateways ignore it. |
| `POST /zigmon/v1/firmware/chunk?offset=N` | the raw bytes (≤ chunk), signed like any body → `{"ok":true,"received":n}`. Chunks come in order. A wrong offset gives 409 with `{"expect":n}`. |
| `POST /zigmon/v1/firmware/finish` | `{}` → verifies the SHA-256 and the marker, then answers `{"ok":true,"rebooting":true}` and reboots about 1 s later; or 400 with the reason. |
| `POST /zigmon/v1/firmware/abort` | `{}` → abandons the update. |
| `POST /zigmon/v1/firmware/rollback` | `{}` → boots the other partition if it holds a valid image, and reboots. |
| `POST /zigmon/v1/firmware/offer` | `{"versions":[{"version","chip","build","notes","size","sha256"}]}` (≤ 20) → kept in RAM and shown on the gateway's web UI. ZIGMon sends it after each hello and whenever its repository changes. |

**Install requests from the gateway's own web UI:**
- The admin clicks Install on an offered version.
- The gateway puts `request: {"version","at","by":"web"}` into its firmware state and emits an
  event `what:"fw_request"`.
- ZIGMon, if it allows install requests from gateways, runs the update as if started from
  ZIGMon, and logs that it was asked by the gateway.

**ZIGMon's answer to a request** (firmware 1.3.3, ZIGMon 5.63; additive both ways). The hello says
`"request_answers": true`. ZIGMon answers each request in the offer it pushes anyway: `POST /zigmon/v1/firmware/offer`
gains `"request_answer"`, `POST /zigmon/v1/radio-firmware/offer` gains `"request_answer"` (the radio firmware's request) and
`"mode_request_answer"` (a radio mode's image, 14.8):

    {"at":1795000000,"version":"1.3.3"   (or "mode":"zigbee_router","variant":"64children"),
     "state":"refused"|"queued"|"sending"|"failed","code":"not_allowed"|"ignored"|"not_in_repository"|"another_image"|"busy"|"error"|"",
     "reason":"in words (<= 150)","pending":bool}

- It counts only for the request it names (the same `at` and version, or mode and variant); another is ignored, and so is
  the key by an older gateway. ZIGMon pushes the offer once when it answers (only to a gateway whose hello says
  `request_answers`), and every later offer carries the last answer: no new periodic traffic.
- `refused` + `not_allowed` + `"pending":true`: "Allow install requests from gateways" is off; ZIGMon keeps the gateway's
  latest request for an administrator (Send now / Ignore on Settings → Devices and the gateway's card) for 24 hours and never
  runs it without that click. The gateway keeps such a request 24 h (instead of 30 min). Send now answers `sending` (or
  `queued`), Ignore `refused` + `ignored`.
- `queued`: behind another update ZIGMon runs (one gateway at a time); `sending`: started - the progress shows as soon as
  `begin` comes (which clears the request); `failed`: it did not reach the gateway (the reason says why).
- The gateway's `request` / `mode_request` (GET and the web calls) gains `"answer":{"state","code","reason","pending"}|null`,
  `"view":"waiting"|"no_answer"|"awaiting_admin"|"refused"|"queued"|"sending"|"failed"` and `"waited_s"`; `no_answer` after
  120 s without an answer (an older ZIGMon, or one offline): the page says so instead of waiting forever. `mode_request`
  gains `"variant_label"` ("64 children").
- Web calls: `POST /api/fw/request/again`, `fw_request_again`, `fw_mode_request_again` (EFR32 page): the standing request
  asked once more as a new one (a later `at`, the answer forgotten, the event again; its typed confirm was given when it was
  made). A cancel (`/api/fw/request/cancel`, `fw_request_cancel`, `fw_mode_request_cancel`) emits the event with an empty
  `request` (`{}`), so ZIGMon reads the state and lets go of a request it keeps (an older ZIGMon just reads it).

**The web UI's own manual upload** (System → Firmware, admin session plus CSRF) streams to the
same OTA writer, with the same marker, SHA-256 and rollback rules.

### 10.3 Remote configuration

| Method, path | Body / answer |
|---|---|
| `GET /zigmon/v1/config` | `{"sections":[{"id","title","fields":[{"key","label","type":"text"\|"number"\|"bool"\|"select"\|"ip"\|"secret"\|"list","value","options","min","max","help","secret_set":bool,"secret_hint":"..ab"}]}]}`. It covers `net` (address/DNS/radio), `time`, `led`, every module's settings and `system` (name, hostname, log level); (1.1.0) `updates` (section 12). A secret's `value` is never sent. |
| `POST /zigmon/v1/config` | `{"section":"net","values":{...},"safe":true}` → validated with the same validators as the web UI and the CLI. The answer is `{"ok":true,"applied":{...},"pending":{"revert_in":60}\|null}`, or 400 `{"errors":{"key":"why"}}`. Network changes always go through the safe apply (section 8 of the network page). Secrets are write-only. |
| `POST /zigmon/v1/system` | `{"action":"reboot"\|"ntp_sync"\|"factory_reset","confirm":"<gateway id>"}` → `factory_reset` needs `confirm` equal to the gateway id, answers, then wipes and reboots. |
| `POST /zigmon/v1/password` | `{"password":"..."}` (8-64 characters), or `{"generate":true}` → `{"ok":true,"password":"…"}`, given only for generate. Stored as PBKDF2; all web sessions are ended and the lockout cleared. |
| `GET /zigmon/v1/log?lines=200` | the log tail, already free of secrets. |

### 10.4 Details pinned down (firmware 1.0.3)

Section 10 left these open; the firmware and `test/mockesp.py` (ZIGMon's fake gateway) do exactly
this. All of it is additive to 10.1-10.3.

1. **`hello`** carries `"fw_update": true` (the endpoints of 10.2), `"config": true` (10.3),
   `"nettest": true` (item 17) and `"fw_build"` (the running image's build, Unix s). ZIGMon offers updates and remote
   configuration only to a gateway that says so.
2. **The marker** is matched as `ZGWFW1|` + version (`x.y.z`, digits, each part 1-5 of them) + `|`
   + chip (`[a-z0-9]{3,11}`) + `|` + protocol (1-3 digits) + `|` + build (1-10 digits) + `|`; the
   first well-formed one counts. The build time is the compile time (`__DATE__`/`__TIME__` taken as
   UTC) unless the build sets `GW_BUILD_UNIX`. Versions compare numerically, part by part.
3. **The image check** on the first chunk: byte 0 is `0xE9`, the image header's chip id
   (bytes 12-13, little-endian) is the gateway's (`esp32` 0, `esp32c3` 5, `esp32s3` 9), and bytes
   32-35 are `32 54 CD AB` (the magic of `esp_app_desc_t`, which an app image has right after the
   24-byte image header and the 8-byte segment header). That last check refuses a bootloader and
   the S3's/C3's *merged* `.bin` (which starts with the bootloader at 0x0). The first chunk must
   hold at least these 36 bytes. The marker's chip is checked as soon as the
   marker has streamed past, its version at `finish` (it must equal the `version` announced).
4. **`GET /firmware`**, the fields beyond 10.2:
   - `running.protocol`; `other.partition`; `other` is `null` without a second OTA partition, and
     `valid` is false for an empty, broken or rolled-back image;
   - `chunk` (16384), `max_size` (the OTA partition's size), `rollback`: `"bootloader"` (ESP-IDF's
     app rollback) or `"nvs"` (the NVS-flag fallback of 10.2);
   - `update`: `{"version","size","received","by":"zigmon"|"web","downgrade"}` while an update is
     received, verified or rebooting, else `null`;
   - `pending_left`: seconds until the revert, while `pending_verify`;
   - `last`: `{"ok","msg","at"}`, the outcome of the last update, rollback or revert (kept across
     the reboot), or `null`.
   - `progress` is `received * 100 / size` (at most 99) while receiving, 100 after, 0 when idle.
5. **`begin`**: 409 also while `pending_verify` ("not confirmed yet") and while a BLE job runs;
   400 for a `size` outside 4096..`max_size`, a `sha256` that is not 64 hex, a `version` that is
   not `x.y.z`, an optional `"chip"` that is not the gateway's, and a version lower than the
   running one without `"downgrade": true` - that answer carries `"downgrade_required": true`.
   The same version again is allowed (a reinstall). `begin` clears the install `request`.
6. **`chunk?offset=N`**:
   - 409 `{"error"}` (no `expect`) when no update is in progress;
   - 409 `{"error","expect":n}` for a wrong offset (a chunk whose answer was lost: skip to `expect`);
   - 413 for more than `chunk` bytes, 400 for an empty chunk;
   - 400 when the image check fails or the data would pass `size`: the update is abandoned;
   - **The 1 MB/min rate is ZIGMon's to keep** (it paces its chunks). The firmware only has a
     generous safety limit - a bucket of 1 MB refilled at 4 MB/min - that a paced ZIGMon never
     meets; beyond it a chunk answers **429 `{"error","retry_in":s}`** (nothing written: send the
     same chunk again after `retry_in` s). A BLE job running meanwhile does not refuse a chunk
     (only `begin` waits for the radio to be free).
   - An update without a chunk for 60 s is abandoned (`last` says so).
7. **`finish`**: a failed `finish` (incomplete, SHA-256, no marker, chip, version, the image
   does not verify) answers 400 with the reason and abandons the update. 409 when no update is in
   progress.
8. **`abort`** always answers `{"ok":true}` (also when idle). **`rollback`** answers
   `{"ok":true,"rebooting":true}`; 409 while an update runs or when the other partition holds no
   valid image. It is also allowed during `pending_verify` (revert now). The image booted by a
   rollback goes through pending-verify as well.
9. **Pending verify**: the image confirms itself 10 s after Wi-Fi is up and the HTTPS server
   runs (so a crash right after start still counts against it), or at once on a correctly signed
   ZIGMon request, or from the web UI ("Keep this version") and the CLI (`fw mark-valid`). With
   the NVS fallback, a reboot before the confirmation counts as a failed start: the second
   unconfirmed start goes back to the previous image (ESP-IDF's bootloader does the same).
10. **`offer`**: at most 20 entries, else 400; each needs `version` (`x.y.z`), `chip`, `build`
    (integer), `size` (integer > 0) and `sha256` (64 hex); `notes` is optional and cut to 600
    bytes; an invalid entry answers 400 `{"error":"versions[i].<field> is not valid"}`. The answer
    is `{"ok":true,"kept":n}`. The body of `offer` and of `chunk` may be 16 KB, every other body
    8 KB. The gateway's web UI offers Install only for entries of its own chip. An offer without
    the requested version clears the `request`.
11. **The install request**: the event is
    `{"seq","what":"fw_request","request":{"version","at","by":"web"},"at"}`, with no `entity`
    and no `state` (a ZIGMon before 5.59.6 skips an event without an entity). `GET /firmware`
    carries the same `request`. The request stays in
    `GET /firmware` until an update begins, an offer drops that version, the admin cancels it, or
    30 minutes pass.
12. **`GET /config`**: a field carries only the keys that apply: `options` as
    `[{"value","label"}]` for `select`; `min`/`max` (numbers) and `unit` for `number`; `max_len` for
    `text`, `secret` and each item of a `list`, plus `max_items` for a `list` (an array of strings).
    `ip` values are dotted IPv4 or `""` (none). A `secret` has `secret_set` and `secret_hint`
    (`"..ab"`, or `""` when it is short or not set) and never `value`. Sections: `wifi` (`ssid`,
    `password`), `net`, `time`, `system`, then one per module with settings (`yeelock`, `led`);
    a module's collection (the locks and their keys) is not part of it.
13. **`POST /config`**: `values` is a partial object (keys left out keep their value; a secret
    sent as `""` keeps the stored one). An unknown section answers 400 `{"errors":{"section":…}}`,
    an unknown key `{"errors":{"<key>":"unknown setting"}}`; 409 while another network change is
    being tried. `applied` holds each key sent with its value now (a secret as `true`).
    `pending` is `{"revert_in":s}` when a `wifi` or `net` change is being tried. `safe: false`
    is ignored for those two sections.
14. **`POST /system`** answers `{"ok":true,"action":"…"}` before it acts; an unknown action or a
    wrong `confirm` is 400; `ntp_sync` is 409 while Wi-Fi is down.
15. **`POST /password`**: `password` is 8-64 characters without control characters. A generated
    one is 16 characters from `abcdefghijkmnpqrstuvwxyzACDEFGHJKLMNPQRTUVWXY2346789` (no
    look-alikes) with at least one digit, one lower-case and one upper-case letter, grouped
    `xxxx-xxxx-xxxx-xxxx`.
16. **`GET /log?lines=N`** (1-500, default 200) answers `{"ok":true,"lines":["…", …]}`, newest
    last, free of secrets (the log never holds one).
17. **Network tests from ZIGMon** (additive; `hello` says `"nettest": true`): `POST /zigmon/v1/nettest`
    `{"kind":"dns"|"tcp"|"https"|"ntp"|"ping","target":"…","port":n}` starts the same test the web
    UI's Network page runs, on the same network worker: `dns` resolves `target` (a host name),
    `tcp` connects to `target`:`port`, `https` fetches `target` (an `https://` URL), `ntp` asks the
    configured servers (no target), `ping` pings `target` (an IPv4 address; empty = the router).
    It answers **202** with the result object the web UI shows -
    `{"running","kind","target","ok","ms","summary","details":[[k,v],…],"seq","age"}` (`ok` is the
    test's outcome) -
    with `running: true`; `GET /zigmon/v1/nettest` reads it again until `running` is false (a
    test takes at most 12 s). 409 `{"error"}` for a bad input or while another test runs.
    Signed like every request: ZIGMon is admin-equivalent here.
18. **A downgrade asked from the gateway's own web UI**: the admin's Install click there (after
    the page's downgrade warning) is the explicit confirmation; ZIGMon then sends it with
    `"downgrade": true` without asking again.
19. **Firmware 1.0.2 and older have none of section 10**: ZIGMon tells the user to flash 1.0.3 by
    USB once (Arduino IDE, Upload); every later version can come over the network.

### 10.5 The flash and its partitions (firmware 1.1.1, additive)

`GET /zigmon/v1/firmware` (signed, as in 10.2) also carries **`storage`**; the web UI's
`GET /api/system` carries the same object (the System page's *Storage* card). A firmware before
1.1.1 has no `storage`. Sizes and offsets are bytes.

```
"storage": {
  "flash": {"size": 16777216, "mode": "QIO"|"QOUT"|"DIO"|"DOUT"|"FAST_READ"|"SLOW_READ"|"", "speed": 80000000},
  "partitions": [            // the partition table, in its order (esp_partition_find)
    {"label": "nvs", "type": "app"|"data"|"0x40", "subtype": "nvs"|"ota"|"ota_0"|"factory"|"fat"|"0x99"|...,
     "kind": "app"|"nvs"|"otadata"|"coredump"|"phy"|"nvs_keys"|"fs"|"other", "offset": 36864, "size": 20480,
     "encrypted": true?,
     // kind "app" adds:
     "running": bool, "boot": bool, "next": bool,      // next: where an update would go
     "version": "1.1.1"|"",  "image": n,               // the image's length from its headers; 0 = none
     "state": "valid"|"pending_verify"|"invalid"|"new"|"empty",
     // kind "fs" adds:
     "fs": "FAT"|"SPIFFS"|"LittleFS", "mounted": false   // (+ "used", "free" if a later firmware mounts it)
    }, ...],
  "nvs": {"label": "nvs", "used", "free", "available", "total", "namespaces", "used_pct"} | null   // entries (nvs_get_stats)
}
```

- `version` of the running slot is the firmware's own; of another slot what the gateway recorded
  when it wrote it (10.4), or for an image flashed by USB the ESP-IDF's version text.
- `state`: `pending_verify` while the running image is on trial (10.2), `invalid` for one that
  failed or was rolled back, `new` for one written but never booted, `empty` without an image.
- Firmware 1.1.1 mounts no file system: the data partition (`ffat`, 9.9 MB on the 16 MB scheme
  "3MB APP/9.9MB FATFS") is reported with `"mounted": false` and never mounted or formatted for this.
- An NVS entry is 32 bytes; `available` is what can still be written (`free` less the page NVS
  keeps for its garbage collection).

### 10.6 The data partition, the other slot, the core dump, downloads (firmware 1.3.0, additive)

`storage` (10.5) adds:

```
"flash": {..., "source": "bootloader"|"register", "header_size": 16777216}
"data": {"label": "spiffs"|"ffat"|"", "fs": "LittleFS"|"FAT", "size": n, "enabled": bool,
         "state": "off"|"formatting"|"mounted"|"failed", "error"?: "...",
         // mounted: "total", "used", "log_bytes", "queue": {"count","bytes","dropped","first","last","away"}}
```

- `flash.mode` and `flash.speed` are now read from the **bootloader's own image header** (the first bytes of the flash:
  `source: "bootloader"`), which is what runs: a board whose bootloader is not ours (the SLZB-06Mg26U's, SMLIGHT's) may
  run DIO where our image was built for QIO. Without a readable header: the SPI register as before (`"register"`).
- A file-system partition of `partitions[]` has `"mounted": true` and `"used_as": "LittleFS"|"FAT"` while it is the data
  partition in use.
- **The data partition** is off by default and nothing touches it until it is switched on (the web UI's System page,
  the CLI `datafs on erase`): switching on **erases it** (formatted as LittleFS, or FAT for a FAT partition). It then
  holds the persistent log (`/log`, two files of 256 KB), the store-and-forward queue (5.2, 512 KB) and blobs of modules
  (learned IR codes beyond NVS's 6 KB: up to 64 KB). There is no ZIGMon API to switch it: it is the gateway's own.

`GET /zigmon/v1/firmware`'s `other` (10.2) adds, once checked (some 20 s after a start, and after each update):
`"checked": true, "image": n, "zigmon": bool` (our marker `ZGWFW1|` is in it), and for another firmware
`"foreign": true, "foreign_version": "vb01dda1"` (its ESP-IDF version text). SMLIGHT's web flasher writes our image into
one slot and leaves SLZB OS in the other; the next update overwrites it. The web UI offers **Boot the other firmware**
(`POST /api/fw/boot-other {"confirm":true}`: the boot partition set to it, a restart, no trial - the other firmware does
not confirm itself to us). ZIGMon offers no rollback onto another firmware.

The web UI only (no ZIGMon API): `GET /api/system`'s `coredump` (`present`, `task`, `pc`, `cause`, `cause_name`,
`vaddr`, `backtrace`, `reason`, `app_sha`, `ours`), `POST /api/system/coredump/clear`, `POST /api/system/datafs
{"enabled":bool,"confirm":"erase"}`, and downloads: `POST /api/dl {"what":"image"|"part"|"flash"|"log"|"coredump",
"label","nvs","password"}` answers a one-time link `{"url":"/api/dl/<token>","name","size"}` that the same session fetches
once within 60 s (one download at a time; the admin password for the whole flash, NVS and the core dump). File names:
`ZigmonGateway-<version>-<board>-<label>.bin` (our image), `other-firmware-<label>.bin`, `<hostname>-<label>.bin`,
`<hostname>-flash-<yyyymmdd>[-nonvs].bin`. A whole-flash file is restorable with `esptool write-flash 0 <file>`.

## 11. More modules: BLE sensors, BLE presence, IR, 433 MHz (firmware 1.1.0, ZIGMon 5.60, additive)

### 11.1 Every module can be switched on or off

- Every module except the core has a setting **`enabled`** (bool), kept in its NVS namespace.
- **Off is the default** for the four new modules. Yeelock and the Status LED keep their current
  behaviour: on, as before.
- A module that is off:
  - does not start (no task, no BLE scan, no radio, no RAM beyond its descriptor);
  - describes **no entities**;
  - shows in `describe` as `{"id","name","version","enabled":false,"entities":[]}`.
- Switching a module on or off takes effect at once where it safely can, else after an automatic
  reboot. The answer says `{"reboot":true}` when it will reboot.
- The switch lives in `GET`/`POST /zigmon/v1/config`, as the first field of the module's section
  (`{"key":"enabled","type":"bool"}`), in the web UI (a toggle on each module card and on the
  Modules overview) and in the CLI (`<module> on|off`).
- `describe` lists every module the firmware has, on or off, so ZIGMon can offer to switch it on.

### 11.2 New entity type `climate` (air conditioning, and later any thermostat-like device)

```json
{"id":"ir.ac_living","type":"climate","name":"AC living room",
 "actions":["set","on","off"],
 "attrs":[{"key":"mode","type":"select","options":["off","cool","heat","dry","fan","auto"]},
          {"key":"target","type":"number","unit":"°C","min":16,"max":30,"step":1},
          {"key":"fan","type":"select","options":["auto","low","medium","high"]},
          {"key":"swing","type":"select","options":["off","on"]}],
 "confirm":[]}
```

- STATE: `value` is the mode, or "off". `attrs` holds the mode, target, fan and swing, and
  `current` (°C) when the module knows it (e.g. a linked BLE sensor).
- The `set` action takes `args: {"attr": "<key>", "value": v}`; several can be combined in
  `{"values": {...}}`.
- ZIGMon shows it like a thermostat: a tile, history of target and current, rule conditions,
  scenes, and the Stream Deck **Thermostat** action (cap `climate`).

### 11.3 The modules

**`blesense`: BLE sensors.** Passive BLE scan, no pairing. Devices:
- Xiaomi LYWSD03MMC with **ATC1441 / PVVX** custom firmware (both advertising formats);
- Xiaomi MiJia via MiBeacon v2/v3, unencrypted only;
- SwitchBot Meter / Meter Plus / Outdoor;
- Govee H5075 / H5074 / H5101 / H5102 / H5177 / H5179;
- Xiaomi Mi Flora (HHCCJCY01), by its advertisements where it provides them;
- BTHome v2, unencrypted.

Settings: enabled, scan window/duty (default 30 s every 60 s; it pauses while a lock job runs),
the device list, and "learn": a scan that shows the devices it can read, with RSSI, to add.

Each device is a `sensor` entity with attrs as it reports them: `temperature` (°C), `humidity`
(%), `battery` (%), `voltage` (V), `moisture` (%), `conductivity` (µS/cm), `illuminance` (lx),
`rssi` (dBm). The entity's `value` is its temperature when it has one. A device is unavailable
after 15 minutes without a packet.

**`blepresence`: BLE presence.** Passive scan for configured tags.
- Tags are identified by iBeacon UUID+major+minor, or by a static MAC address (a phone's random
  MAC can't be followed).
- Each tag has a name, an RSSI threshold (default -85 dBm), and an "away after" time (default 120 s).
- Each tag is a `binary_sensor` (`value` true = here), with attrs `rssi` and `last_seen`.
- Shares the BLE scan with `blesense` (one scanner, both modules fed).

**`ir`: infrared send and receive.**
- Settings: the send pin (an IR LED through a transistor), the receive pin (a TSOP 38 kHz
  receiver), and "learn".
- Library: IRremoteESP8266, which handles the common protocols and the AC protocols through its
  `IRac` class (Daikin, Mitsubishi, Panasonic, LG, Samsung, Gree, Midea, Fujitsu, Toshiba, Haier,
  Hitachi, Sharp, Coolix, …).
- Entities:
  - **AC units:** each configured with brand/protocol and model; a `climate` entity per unit.
  - **Learned buttons:** a code captured from a remote with "learn", given a name; a `button`
    entity each (action `press`). Several buttons can be grouped as a "remote".
  - A received known code can be raised as an event (`what: "ir_received"`) for ZIGMon's rules,
    when "report received codes" is on.

**`rf433`: 433 MHz** (CC1101 module on SPI, or a simple OOK receiver/transmitter pair).
- Settings: the radio type and pins, and learn.
- Library: rc-switch, plus SmartRC-CC1101-Driver-Lib for the CC1101.
- Entities:
  - learned codes as `button` entities (send);
  - learned on/off code pairs as `switch` entities (remote sockets; the state is assumed from the
    last code sent);
  - received codes from sensors (doorbells, PIR, door contacts) as `binary_sensor` entities
    (true for N seconds after the code, default 5 s) and as `rf_received` events.

### 11.4 Pins and resources

- The modules propose only safe GPIOs (the existing pin rules) and refuse a pin another module
  already uses.
- (Firmware 1.1.0) The firmware keeps a **pin registry** (`core_pins.h`): each module records
  the GPIOs it drives or reads while it runs (with a role: "IR send", "SCK", "RGB LED", ...), and
  clears them when it stops. A module that is off holds no pins; its configured pins are checked
  again when it is switched on (if one is taken by then, switching on is refused with
  `"<key>: GPIO n is used by <module> (<role>)"`, and at boot it stays off with a log line). The
  Status LED joins the registry (its pins are refused to the others, and its pin finder skips
  pins in use). A receiver's data line may use the classic ESP32's input-only GPIO 34-39.
- The BLE modules and Yeelock share NimBLE through the existing BLE task. Scanning is suspended
  during a lock job and resumed after it.

### 11.5 Details pinned down for ZIGMon 5.60 (additive to 11.1-11.4)

ZIGMon's side (and `test/mockesp_modules.py`, its fake of the four modules) does exactly this.

1. **`describe`**: every module carries `"enabled": true|false` (on modules too), and may carry
   `"description"` (one line, at most 160 characters) - ZIGMon shows it beside the module's switch.
   A module that is off has `"entities": []`; ZIGMon keeps its devices, marked gone (their history
   kept), and shows them again when the module is on and describes them.
2. **The switch**: `POST /config {"section":"<module>","values":{"enabled":bool}}` (alone, or with
   the section's other keys). When the change needs a restart, the answer is
   `{"ok":true,"applied":{…},"pending":null,"reboot":true}`, sent before the gateway restarts about
   1 s later (a new `boot`, as for `POST /system reboot`); a module switched at once answers without
   `reboot` (or `"reboot": false`). ZIGMon describes the gateway again after either. Switching only
   the `enabled` of a module whose firmware has no such field answers 400 `{"errors":{"enabled":…}}`
   (ZIGMon says the firmware is older than 1.1.0).
3. **The field type `objects`** in `GET /config`: a module's collection (sensors, tags, AC units,
   learned codes) as a list of objects, each drawn from `item_fields`:

   ```json
   {"key":"devices","label":"Sensors","type":"objects","item_label":"sensor","max_items":16,
    "can_add":true,"help":"…",
    "item_fields":[{"key":"name","label":"Name","type":"text","max_len":40},
                   {"key":"mac","label":"Address","type":"text","max_len":17},
                   {"key":"kind","label":"Kind","type":"select","default":"pvvx",
                    "options":[{"value":"pvvx","label":"PVVX"},{"value":"atc","label":"ATC"}]},
                   {"key":"code","label":"Code","type":"text","readonly":true}],
    "value":[{"name":"Living room","mac":"a4:c1:38:11:22:33","kind":"pvvx"}]}
   ```

   - An item field is `text`, `number`, `bool`, `select`, `ip` or `list` (no `secret`, no nesting),
     with the keys of its type (`options`; `min`/`max`/`step`/`unit`; `max_len`; `max_items`), and
     optionally `help`, `default` (the value a new item starts with) and `readonly` (shown, never
     edited: a learned code, its protocol).
   - `can_add: false`: new items only come from learning on the gateway; ZIGMon edits and removes.
   - `item_label` names one item ("sensor", "AC unit", "code") on ZIGMon's Add button.
   - **POST** sends the whole list: `{"values":{"devices":[{…},{…}]}}`, in its new order. Each item
     that already existed comes back with its `readonly` fields exactly as GET gave them (the
     gateway matches its items by them, so a collection whose identity matters has one: `id`, `mac`,
     `code`); a new item has none. An item with `readonly` values the gateway does not know, under
     `can_add: false`, is refused. Errors come per field key, the item named in the words:
     `{"errors":{"devices":"item 2: not a MAC address"}}`.
   - A `list` field (an array of strings) may carry `max_items` and `max_len` (each entry).
   - A number field may carry `unit` (shown beside it).
4. **Received codes** (11.3, with "report received codes" on): an event without `entity` and
   without `state` (a ZIGMon before 5.60 skips it), with the module and the code:

   ```json
   {"seq":41,"what":"ir_received","module":"ir","at":1795900000,
    "code":{"protocol":"NEC","bits":32,"value":"0x20DF10EF","name":"TV power"},"button":"ir.tv_power"}
   {"seq":42,"what":"rf_received","module":"rf433","at":1795900003,
    "code":{"protocol":"1","bits":24,"value":"5393","name":"Doorbell"},"sensor":"rf433.doorbell"}
   ```

   `code.value` is a string (IR: hex with `0x`; rc-switch: decimal). `code.name`, and `button` /
   `sensor`, only when it matches a learned code. ZIGMon makes each a press of the module's
   receiver (its device `esp:<gw>:<module>.received`), the word being `code.name`, else
   `"<protocol> <value>"` - for its Buttons editor ("when the IR receiver hears TV power, …").
   A sensor whose state changes because of the code says so in its own `state` event as well.
5. **`climate`** (11.2): ZIGMon sends one attr per command, `{"attr":"mode","value":"cool"}`,
   `{"attr":"target","value":22}` (a number, within the attr's `min`/`max`, on its `step`), and the
   plain actions `on` / `off`; it reads `value` as the mode and the attrs `mode`, `target`, `fan`,
   `swing` and `current`. An attr's `type: "select"` carries `options` (strings); `number` carries
   `unit`, `min`, `max`, `step`.
6. **`blesense`**: the entity's `value` is its `temperature` and the same number is in `attrs`;
   ZIGMon records the attrs (temperature, humidity, battery…) as readings and not the value a second
   time. `rssi` is the BLE signal of the sensor (not the gateway's Wi-Fi).
7. **`blepresence`**: `value` is `true` (here) or `false` (away after "away after"); `available`
   false only when the module cannot tell (its scan stopped). ZIGMon lets a person carry a tag:
   home while it is here.

### 11.6 `ir` and `rf433` in firmware 1.1.0 (additive to 11.5)

1. **Off by default**, switched at once (no `reboot` in the answer): their entities appear
   (`"added"` events) or go (`"removed"`). Each describes itself with `enabled` and a
   `description`.
2. **`ir` section** of `GET/POST /config`: `enabled`, `send_pin`, `recv_pin` (-1..48), `carrier`
   (30-56 kHz, for raw codes), `report` (bool), and two `objects` fields:
   - `ac_units` (`item_label` "AC unit", `can_add: true`, at most 6): `id` (readonly; a new unit
     has none, it is made from the name), `name`, `brand` (select: the protocols the installed
     IRremoteESP8266's `IRac` can send, as `typeToString` spells them), `model` (number, -1 = the
     protocol's default), `min`, `max` (°C). The climate state of a unit is kept by its id.
   - `buttons` (`item_label` "button", `can_add: false`, at most 40): `id`, `code` (readonly:
     `PROTO:bits:0xVALUE`, `PROTO:state:<hex>` or `raw:<kHz>:#<n timings>`), `name`, `remote` (the
     group). Left out = deleted.
3. **`rf433` section**: `enabled`, `radio` (`cc1101` | `ook`), `sck`, `miso`, `mosi`, `csn`,
   `gdo0`, `gdo2` (CC1101; `gdo2` optional), `tx_pin`, `rx_pin` (an OOK pair; either optional),
   `freq_khz` (300000-928000; a CC1101 tunes 300-348, 387-464, 779-928 MHz), `repeat` (1-30),
   `report` (bool, default true), and `codes` (`objects`, `item_label` "code", `can_add: false`,
   at most 32): `id`, `kind` (`button` | `switch` | `sensor`), `code` (readonly, rc-switch's
   `protocol:bits:value:pulse`; a switch `ON / OFF`), `name`, `hold_s` (a sensor's hold, 1-3600).
4. **Entities.** `ir.<unit>`: `climate` as 11.2/11.5, actions `set`, `on`, `off` and (additive)
   `resend` - the whole state again, to re-sync a unit changed with its own remote; `set` also
   takes `{"values":{…}}`. No `current` (the module cannot measure it). Additive: the ENTITY's
   `protocol` and `model`, the STATE attrs `power` (bool) and `last_mode` (the mode `on` returns
   to). A `set` while the unit is off is kept and sent with the next `on`. `ir.<button>`: `button`,
   `press`; the ENTITY carries `group` (its remote) when it has one. `rf433.<id>`: `button`
   (`press`), `switch` (`on`/`off`, `value` assumed: the last code sent or heard; attr
   `assumed: true`), `binary_sensor` (no actions; `value` true for `hold` s after its code; attrs
   `last_seen`, `hold`). Commands answer 202 with a job; the frame goes out from the loop task and
   the result event follows; 409 when 6 frames wait already or no transmitter is set.
5. **Received codes** as 11.5.4. IR: an unknown protocol is `"UNKNOWN"`, its `value` a 32-bit hash
   of the timings' shape (`0x` hex; the same code, the same hash). 433 MHz: `code.pulse` (µs) is
   additive; a code of a learned switch carries `"switch":"rf433.<id>","switched":"on"|"off"`
   instead of `button`/`sensor`. A remote's repeated frames (the same code within 700 ms) are one
   event.

### 11.7 The switch, `blesense`, `blepresence` and Yeelock in firmware 1.1.0 (additive)

What the firmware does where 11.1-11.5 leave room (for `ir` and `rf433` see 11.6); `test/mockesp.py`'s `Firmware110` fakes the same.

1. **The switch.** `enabled` is kept in the module's NVS namespace. `blesense`, `blepresence` and
   the Status LED switch at once (both ways); Yeelock switches on at once and off by a restart
   (`"reboot": true`, about 1 s after the answer). Switching emits `"removed"` for each entity that
   goes and `"added"` for each that comes. `GET /config`'s value of `enabled` is the switch as
   saved (what the module is after a pending restart). The web UI's `POST /api/m/<id>/enabled`
   `{"enabled":bool}` answers `{"ok":true,"enabled":bool,"reboot":bool}`. CLI: `<module> on|off`,
   and `enable|disable` for every module (the LED's `led off` stays its mode).
2. **`blesense`** in `GET /config`: `scan_window` (5-600 s), `scan_period` (5-3600 s; not above the
   window = scan all the time), and `devices` (`objects`, `can_add: true`, at most 20): items
   `{name, mac, format, id}`, `format` one of `auto`, `atc1441`, `pvvx`, `mibeacon`, `switchbot`,
   `govee`, `bthome`; `id` read-only (the entity is `blesense.<id>`; an item with a known `id` keeps
   it, an item without one gets an id from its name). STATE: `value` is `attrs.temperature` (or
   `null` without one); `attrs` hold the quantities the device reports (`null` until heard) and
   `rssi`; `available` is false until the first packet and after 15 minutes without one. A sensor
   that starts reporting a quantity it did not describe emits `"added"` (describe again).
3. **`blepresence`** in `GET /config`: `scan_window`, `scan_period` (default 60/60: all the time),
   and `tags` (`objects`, at most 16): items `{name, kind: "ibeacon"|"mac", uuid, major, minor, mac,
   threshold, away, id}`; `major`/`minor` -1 = any; `threshold` -110..-30 dBm (default -85), `away`
   10-3600 s (default 120); `id` read-only. ENTITY carries `device_class: "presence"`. STATE:
   `value` true while here; `attrs.rssi` the smoothed RSSI (or `null`), `attrs.last_seen` Unix s of
   the last packet (or `null`); "here" needs the smoothed RSSI at the threshold, and holds down to
   4 dB below it; away after `away` seconds without an in-range packet.
4. **Yeelock** (1.1.0): the setting `keep_s` (0-120 s, default 20): the connection stays open that
   long after a command (0 = closed at once). While a command runs, STATE carries `step`
   (`scanning`, `connecting`, `sending`, `waiting`, `battery`) and each step emits a `"busy"`
   event with the job's id; `attrs.timing` (text) says where the last command's time went
   (`"connect 1240 ms, send 35 ms, UNLOCK_CMP after 610 ms, total 1.9 s"`). The lock's BLE address
   is kept in NVS; the battery is read after the answer, when older than an hour.
5. **The passive scan** is stopped the moment a BLE job arrives and resumes when the job queue is
   empty and no connection is kept. `describe` gives a `description` for every module.

### 11.8 What a BLE device is (firmware 1.1.1, the web UI only)

The learn lists of `blepresence` (*Find nearby*) and `blesense` (*Find sensors*) say what each
device is (`ble_ident.h`). They are the web UI's (`GET /api/m/<id>/discover`); ZIGMon's API carries
no learn results, so nothing changes for ZIGMon. Each result gains, additively:
`title` (the name, else what it was recognised as, else "<maker> device", else ""), `what`
("AirPods Pro", "Thermometer (PVVX)", ...), `info` (its details: values, a URL, ...), `maker`, or
`company_id` ("0x1234") for a company not in the table, `ident` (`ibeacon`, `eddystone`, `apple`,
`airpods`, `findmy`, `swiftpair`, `ms_cdp`, `fastpair`, `smarttag`, `tile`, `chipolo`, `exposure`,
`sensor`), `category` (`phone`, `computer`, `watch`, `audio`, `keyboard`, `mouse`, `input`, `tag`,
`sensor`, `beacon`, `tv`, `light`, `health`, `appliance`, `unknown`), `addr` (`public`, `static`,
`rpa`, `nrpa`), `rotating` (bool, `rpa`), `tx` (dBm), `appearance`, `services` (names, or
"0xFEED"), `ble_name` (at most 32 bytes of UTF-8). `blepresence` now lists devices on rotating
addresses too (they used to be left out) and its learn scan is active; the scan object says
`"active": true` while it is.

### 11.9 Light remotes and the entity type `light` (firmware 1.2.0, ZIGMon 5.61, additive)

Nothing in 11.1-11.8 changes. A ZIGMon before 5.61 shows a `light` read-only (an unknown type, 5).

1. **The module `lightremote`** ("Light remotes"): lamps driven by 2.4 GHz wireless remotes. Off by
   default, switched at once (no `reboot`), `enabled` first in its section; it keeps its switch in its
   settings as `ir` and `rf433` do (11.6.1). Two radios, each optional:
   - `nrf24`: an nRF24L01+ (or a compatible clone) on SPI - the Mi-Light family by protocol (PL1167
     frames: `rgb_cct` FUT092/FUT096, `fut089` 8 zones, `fut091`, `rgbw`, `cct` FUT007, `rgb`), other
     proprietary 2.4 GHz remotes sniffed and learned raw;
   - `ble`: the ESP32's own radio - BLE-advertisement lamps (LampSmart Pro / FanLamp Pro / ZhiJia
     style; six encoding variants) paired and driven directly, BLE remotes heard and learned raw.
   A remote is **cloned** (its own id: the original keeps working and what it sends updates the state)
   or has an **id of the gateway's own**, paired as one more remote of the lamp (`pair` / `unpair`
   within a few seconds of the lamp's power-on).
2. **`GET`/`POST /config`, section `lightremote`**: `enabled`, `nrf24` (bool, default true), `ble` (bool,
   default false), `sck`, `miso`, `mosi`, `csn`, `ce`, `irq` (-1..48; defaults 12, 13, 11, 17, 16, -1 -
   the SPI lines may be a CC1101's of `rf433` as well, each radio with its own CSN), `pa` (select `0`-`3`,
   default `2`), `repeats` (1-100, default 20), `report` (bool, default true), and two `objects` fields:
   - `remotes` (`item_label` "remote", `can_add: true`, at most 8): `id` (readonly), `name`, `protocol`
     (`milight_rgb_cct` | `milight_rgbw` | `milight_cct` | `milight_fut089` | `milight_fut091` |
     `milight_rgb` | `ble_lamp` | `raw`), `remote_id` (text: `0x1a2b`, a BLE lamp's `0x1a2b3c4d`; empty
     on a new item = a fresh id of the gateway's own; refused when changed on a cloned remote), `variant`
     (a BLE lamp's encoding: `lampsmart_v1`, `lampsmart_v3`, `fanlamp_v2`, `fanlamp_v3`, `zhijia_v1`,
     `zhijia_v2`), `zones` (1..the family's: 4, 8 for fut089, 1 for rgb), `zone_names` (list, at most 8 of
     24), `all` (bool: a light for all zones too), `repeats` (0 = the module's), `cloned` (readonly);
   - `keys` (`item_label` "key", `can_add: false`, at most 40): `id` (readonly), `name`, `remote` (the id of
     a `raw` remote), `zone` (0 = all), `func` (`none`, `on`, `off`, `toggle`, `bright_up`,
     `bright_down`, `warmer`, `cooler`, `night`, `white`, `full`, `half`, `mode`, `speed_up`,
     `speed_down`), `counter` (the byte that counts up per press, -1 = none), `code` (readonly).
3. **Entities.** Each zone of a remote is `lightremote.<remote>_<zone>` (and `<remote>_all` with `all`):
   ```json
   {"id":"lightremote.living_1","module":"lightremote","type":"light","name":"Sofa",
    "actions":["on","off","toggle","set","step","night","white","full","half","mode","speed_up","speed_down","pair","unpair"],
    "attrs":[{"key":"brightness","type":"number","unit":"%","min":0,"max":100,"step":1},
             {"key":"color_temp","type":"number","unit":"mired","min":153,"max":370,"step":1},
             {"key":"hue","type":"number","unit":"°","min":0,"max":359,"step":1},
             {"key":"saturation","type":"number","unit":"%","min":0,"max":100,"step":1},
             {"key":"color","type":"color"},
             {"key":"mode","type":"select","options":["white","color","night"]},
             {"key":"assumed","type":"bool"}],
    "features":["onoff","brightness","brightness_step","color_temp","color_temp_step","color","saturation","night","white","full","half","modes","pair"],
    "protocol":"milight_rgb_cct","remote":"0x1a2b","zone":1,"assumed":true,"confirm":[]}
   ```
   The actions and attrs are what the family has (`features` says it in words; a `raw` remote's lights
   have what their learned keys do: `brightness_step` without `brightness` = only up/down keys). A learned
   raw key is `lightremote.<key>`, `type: "button"`, action `press`, with `group` (its remote) and `func`.
4. **STATE of a light**: `value` `"on"` | `"off"`; `attrs`: `brightness`, `color_temp` (mired) and `kelvin`,
   `hue`, `saturation`, `color` (`#rrggbb` of hue and saturation), `mode`, `night` (bool), **`assumed: true`**
   (the lamp does not report: the state is what was sent, or heard from its own remote), `heard` (Unix s
   the lamp's remote was last heard, or `null`), `source` (`"sent"` | `"heard"` | `"none"`), and a BLE lamp's
   `variant`. Relative keys (brighter, warmer...) move the assumed value in steps of 10 % / a tenth of
   the range.
5. **Commands**: `on`, `off`, `toggle`, `night`, `white`, `full`, `half`, `mode`, `speed_up`, `speed_down`,
   `pair`, `unpair` (no args); `set` with `{"attr","value"}` or `{"values":{...}}` (at most 4): `brightness`
   (0-100; 0 = off), `color_temp` (153-370 mired) or `kelvin`, `hue` (0-359), `saturation` (0-100), `color`
   (`#rrggbb`: its hue and saturation), `mode` (`white` | `color` | `night`), `on` (bool); `set` without
   `attr` is the brightness; `step` with `{"attr","delta"}` from the assumed value. A family that only steps
   (a CCT remote) gets a value as steps from the assumed one. 400 for what the light has not got.
6. **Heard keys**: an event as 11.5.4 - `{"what":"lr_received","module":"lightremote","at",
   "code":{"protocol":"milight_cct","remote":"0x1a2b","zone":1,"key":"off","value"?:40,"name"?:"<a learned
   key's name>"},"light"?:"lightremote.living_1","button"?:"lightremote.<key>"}` - and the light's own
   `"state"` event. ZIGMon makes it a press of the module's receiver (`esp:<gw>:lightremote.received`),
   the word `"<remote> zone <n> <key> [value]"` (or the key's name).
7. **The web UI's calls** (`/api/m/lightremote/x/...`, session and CSRF as the rest): `pins`, `variants`,
   `detect` (GET; POST `{"mode":"detect"|"sniff"|"listen"|"off","sniff"?,"clear"?}` →
   `{"mode","left_s","heard":[...],"sniff":[...],"captures":[...]}`), `clone {"heard"}`, `remote {...}`,
   `remote_delete {"id"}`, `pair {"entity","unpair"?,"next"?}` (`next`: the next BLE variant), `save_key`,
   `key`, `key_delete`, `test {"capture"|"key"}`, `radio_test` (POST starts the nRF24 again and tests it end
   to end, ~2 s on the loop task; GET `{"running","ok","text"}`: "nRF24L01+ (or compatible) found on
   SCK12/MISO13/MOSI11 CE16 CSN17. CE, transmitter and receiver work.", or the first failing step; once a test
   ran also `"done":true,"steps":[{"step":"spi"|"ce_tx"|"rx"|"power","label","level":"ok"|"warn"|"fail"|"skip",
   "text"}],"tx":{"result":"ok"|"no_ce"|"ce_high"|"lost","ch","us","status","fifo_status","ce"},"rx":{"verdict":
   "ok"|"no_rpd"|"deaf"|"ok_no_wifi"|"deaf_no_wifi","wifi","wifi_channel","from","to","samples","rpd_hits",
   "noise","listen_ms"},"measure":"rpd"|"noise"`: one packet sent with a CE pulse - TX_DS proves CE, still in
   the TX FIFO is CE not reaching the chip; RPD hits and promiscuous noise captures on the own Wi-Fi's
   channels ±10 MHz, all channels on Ethernet). CLI: `lightremote info|on|off`, `lightremote detect|sniff [stop]`,
   `lightremote pair <entity> [unpair]`, `lightremote do <entity> <action> [attr value]`.
8. **ZIGMon (5.61)** takes the type `light`: a device of kind Light (its history: `brightness`,
   `color_temp`, `kelvin`, `hue`, `power` as yes/no), a card with its switch, brightness, colour temperature
   (in K, sent in mired), colour and its keys, "assumed" said; the editors' target (`set to …` = brightness;
   `set:color_temp=370`, `set:color=#ff8800`, `set:night`, `step:+10`), scripts (`Sofa.set_color(#ff8800)`),
   and the Stream Deck item as a Zigbee light's (kind `light`, cap `switch`, attrs `brightness`, `color_temp`,
   `hue`, `saturation`, `mode`, `color`). It describes a gateway again after a module section is saved and
   after `added`/`removed` events of an entity it does not have / has.
9. **Verified**: the formats are implemented from the public descriptions of these remotes and checked by
   the native tests (`esp32/tests/test_lightremote.cpp`); they have not been checked against real lamps. A
   cloned Mi-Light remote keeps the last packet heard (unscrambled) as a template for the bytes the
   description only guesses. When a lamp does not answer, its keys learned raw need no knowledge of the format.
10. **(11.9.5) Radio diagnostics** (additive; ZIGMon does not use them). `detect` also answers `"phase"`
   (`"base"` for the first 6 s of a run: nothing pressed; then `"press"`), `"base_left_s"`, `"listening"`
   (what each radio listens on, with its settings, as text), `"counters"` (`nrf24_rx`, `nrf24_decoded`: packets
   at the Mi-Light sync words / decoded; `sniff_rx`, `sniff_known`; `ble_adverts`, `ble_lamp`, `ble_devices`,
   `ble_bursts`), `"bursts"` (BLE advertisers that appeared or advertise >= 3x faster while pressing:
   `n, mac, random, rssi, rssi_max, base, press, base_10s, press_10s, burst, new, data, company?, mfr?, uuid?,
   svc?, name?, payloads, changes` - byte indexes) and, sniffing, `"raw"` (`groups`, `changes`, `counts` as
   below). Calls: `diag` (GET; POST `{"mode"?:"activity"|"target"|"off","channels"?:[ch,...] (target, 1-4),
   "phase"?:"base"|"press","dwell_us"?:200-5000,"measure"?:"auto"|"rpd"|"noise"}`) → `{"mode","left_s","phase",
   "base_left_s","nrf24","plus","measure" (the setting),"radio_test" (as `radio_test`'s, `{"done":false}` before one),
   "wifi_channel","radio":{"read","after","ch","rate","ok","wrong"?,"why"?,"regs":{"CONFIG":"0b",...}},
   "activity":{"phase","measure":"rpd"|"noise" (noise: promiscuous captures per channel, for an RPD-less clone;
   auto follows the last test),"silent" (every channel 0 after >= 10 baseline sweeps: a deaf receiver),"sweeps":[base,press],"dwell_us","threshold_dbm":-64,"level":[126],"base":[126],
   "press":[126] (hits per 1000 sweeps),"flags":"qbmp..." (quiet, busy, more / only while pressing),
   "channels":[{"ch","mhz","flag","base","press","wifi"?,"ble_adv"?}],"wifi":[{"wifi","from","to","own"}],
   "ble_adv":[2,26,80]},"target":{"channels","dwell_ms","listen_ms":[base,press],"rx","known",
   "counts":[{"variant","rate","base","press","base_10s","press_10s"}],"groups":[{"n","variant","rate","chs",
   "count","press","base","stable","real","data","xn297"?,"kind"?}],"changes":[{"variant","rate","len",
   "bytes"}],"raw":[{"n","ago_ms","ch","rate","variant","phase","rpd","data"}]}, ...detect's fields}`;
   `diag_dump` (GET: the same with every raw capture, all BLE devices, `detect`, the learned keys' codes, the
   firmware, the board, the pin and radio settings - no secrets); `diag_capture {"group"|"burst"}` →
   `{"capture":{...}}` (then `save_key`); `layout {"remote"}` → `{"layout":{"len","same","cmd","counter",
   "id_from","id_len","check","check_from"?,"check_at"?},"keys":[{"id","name","data"}]}`;
   `layout_clone {"remote","name"?,"id"? (hex),"id_from"?,"id_len"?,"check"?,"check_from"?,"check_at"?}` →
   a new remote of learned keys with the id bytes replaced and the checksum (`none`, `sum8`, `xor8`,
   `negsum8`, `crc8`, `crc16`, `crc16le`) recomputed - also on every press after the counter moves (a key's
   NVS record then ends in `C5 check from at`). Variants: `promisc_aa`, `promisc_55` (address width 2,
   00 AA / 00 55), `xn297` (the address 71 0F 55), `pl_milight_rgb_cct|rgbw|cct|rgb` (a PL1167 sync word;
   the PL1167's channel n is the nRF24's n + 2). (1.2.x fix) the Mi-Light radios listen and send on n + 2.
11. **(11.9.6, firmware 1.3.0) IKK / EYLM SN-RF002 remotes: receive only** (additive). The family's frames
   (GFSK 1 Mbps, a 4-byte sync word `41 44 29 54` - the setting `rf002_sync`, 8 hex digits -, the nRF24 channels
   12 + 16 k, 18 bytes: a 10-byte ID, a 2-byte key, a 40-bit rolling code, `0x40`) are heard and never sent: the lamp
   rejects a rolling code it has seen. A remote of the protocol `rf002` (`remote_id`: the 20 hex digits of its ID;
   `"receive_only": true` in `items`) is described as an entity `lightremote.<id>` of type `button` with
   `"input": true`, no actions, `"receive_only": true` and `"presses"`: its keys' names (as 11.10.2: a press is a
   `press` event with `"press":"<name>"` beside the state `{value: last press, attrs: {press, presses, at}}`; a key
   not named yet presses as `key_<4 hex digits>`; the repeats of one press - the same rolling code within 150 ms -
   are ONE press). Its lamps (`<id>_<zone>`, zones 1-4 for the groups A-D) are lights with **no actions** and
   `"receive_only": true`, their assumed state moved by the named keys (on, off, full, half, sun = white, night,
   up/down = brightness steps, left/right = warmer/cooler, a_on .. d_off = zone 1-4). A command to either is
   refused: 409 `receive only: this remote uses a rolling code with anti-replay - the gateway can follow it but
   cannot send`; so are `pair`, `layout`, `layout_clone` for it. The keys are learned keys of the backend `rf002`
   (`code`: `rf002 key 3222`; NVS: `data` = the key, 2 bytes; a remote record of the protocol ends in `A2` + the
   10-byte ID). The rolling code is not stored, logged nor reported. Call `rf002` (GET; POST `{"op":"find",
   "seconds"?:0-600}` | `{"op":"add","heard":n,"name","zones"?:1-4}` | `{"op":"learn","remote","names"?:[...]}`
   (the default set: on, off, full, half, sun, night, up, down, left, right, a_on .. d_off) | `{"op":"skip"}` |
   `{"op":"stop"}` | `{"op":"sync","sync":"41442954"}`) → `{"sync","sync_default","channels":[8],"receive_only":true,
   "why","listening","channel"?,"problem"?,"finding","find_left_s"?,"frames","presses","bad","heard":[{"n","id",
   "key","ch","at","presses","remote"?,"name"?}],"learn":{"active","remote","message","asking"?,"index",
   "names":[{"name","key"?,"state":"named"|"skipped"|"asking"|"waiting"}]},"key_set":[...]}`. ZIGMon 5.62 takes the
   remote as any input button (bindings, rules, the action history, the deck) and its lamps as read-only lights.

### 11.10 Firmware 1.3.0: buttons pressed on the gateway, BLE sensors complete, the gateway's health (ZIGMon 5.62, additive)

Nothing in 11.1-11.9 changes. A ZIGMon before 5.62 shows the new entities as they are (a button without actions, a
binary sensor, a sensor) and skips what it does not know.

1. **New modules**, off by default (11.1), switched at once: `button` (the board's button, GPIO 0: the SLZB-06Mg26U's,
   the DevKitC's BOOT button) and `health` (the chip's temperature; with `diagnostics` on, a second sensor). The
   Status LED, `blesense` and `blepresence` change as below.
2. **An input button**: `type: "button"` with `"input": true`, no actions, `"presses": [...]` (the words it sends).
   STATE: `value` the last press (or `null`), attrs `press`, `presses` (a count since boot), `at` (Unix s); a dimmer also
   `steps`. Each press is an event `{"what":"press","press":"double_press","entity",...,"state":{...}}`. Words:
   `press`, `double_press`, `triple_press`, `long_press` (the board button; held 10 s / 20 s it restarts / resets the
   gateway itself when those are switched on, which is no event), and for BTHome devices also `long_double_press`,
   `long_triple_press`, `hold_press`, and for a dimmer `rotate_left` / `rotate_right`. ZIGMon 5.62 makes a press an
   **action** of the button's device (`exposes.action.values` = `presses`): the Buttons editor's bindings, the rules and
   the history take it as any button's. A state event of an input button without `press` is no press. The same presses
   are local events on the gateway (`core_localevents.h`) for its own rules.
3. **`board button` entity**: `button.boot` (name "Gateway button" on the SLZB, "BOOT button" elsewhere).
4. **`health` entities**: `health.temperature` (`sensor`, °C, `device_class: "temperature"`, attr `temperature`; the
   classic ESP32 has no sensor: unavailable), `health.diag` (with `diagnostics` on: `sensor`, `"diagnostic": true`,
   value the free internal RAM in KB, attrs `uptime` s, `heap_free`, `heap_min`, `psram_free` (bytes), `rssi` (Wi-Fi,
   or `null` on Ethernet), `link_mbps` (Ethernet, or `null`), `net`).
5. **`blesense` (BTHome complete, encrypted frames)**:
   - every BTHome v2 object id (bthome.io/format) is read: the numbers as attrs of `blesense.<id>` (the 1.1.0 seven
     and `pressure` hPa, `mass` kg, `mass_lb`, `dew_point`, `count`, `energy` kWh, `power` W, `pm25`, `pm10`, `co2`,
     `tvoc`, `rotation`, `distance` mm, `distance_m`, `duration`, `current`, `speed`, `uv_index`, `volume`,
     `volume_ml`, `flow`, `gas`, `water`, `timestamp`, `acceleration`, `gyroscope`, `volume_storage`, `direction`,
     `precipitation`, `channel`, `rotational_speed`, `frequency`, `light_level`, `progress`, `settings_revision`);
   - its binary sensors are entities `blesense.<id>_<key>`: `binary_sensor`, `device_class` and `parent`; keys
     `generic`, `power`, `opening`, `battery_low` (class `battery`), `charging`, `carbon_monoxide`, `cold`,
     `connectivity`, `door`, `garage_door`, `gas`, `heat`, `light`, `lock` (true = unlocked), `wet` (class
     `moisture`), `motion`, `moving`, `occupancy`, `plug`, `presence`, `problem`, `running`, `safety`, `smoke`,
     `sound`, `tamper`, `vibration`, `window`; the value as BTHome sends it (true = the spec's "on": open, motion...);
   - its buttons: `blesense.<id>_button` (one) or `_button1`..`_button4` (a Wall Switch 4), its dimmer
     `blesense.<id>_dimmer`: input buttons as 2.;
   - they appear when the device first sends them (an `added` event, describe again) and are kept;
   - BTHome's packet id drops a repeated frame; an encrypted frame's counter a replayed one;
   - **encrypted BTHome and Xiaomi MiBeacon v4/v5** (AES-CCM) are read with the device's 16-byte key. In `GET /config`
     the `devices` item field `{"key":"key","type":"secret","max_len":32}` and each item `"key_set": bool,
     "key_hint": "a8"` (its last two hex digits) - never the key. POST: an item's `key` absent or `""` keeps it, `"-"`
     removes it, 32 hex digits set it. The key is never logged or shown again. ZIGMon 5.62 offers it write-only and keeps
     none of it in a template;
   - Shelly BLU devices get their model as `model`/`what` ("Shelly BLU H&T", "Shelly BLU Door/Window", "Shelly BLU
     Motion", "Shelly BLU Button1", "Shelly BLU Wall Switch 4", "Shelly BLU RC Button 4", "Shelly BLU TRV") from their
     advertised name, which the learn scan (Find sensors) now asks for actively.
   ZIGMon 5.62 records a BLE binary sensor also under the key the rest of ZIGMon reads: `motion`/`occupancy` →
   `occupancy`, `window`/`door`/`opening`/`garage_door` → `contact` (inverted: closed = true), `smoke`, `moisture` →
   `water_leak`, `gas`, `carbon_monoxide`, `tamper`, `vibration`, `battery` → `battery_low`.
6. **`blepresence`**: each tag's ENTITY carries `"tag"`: `mac:AA:BB:CC:DD:EE:FF` or `ibeacon:<uuid>:<major>:<minor>`,
   the same on every gateway. ZIGMon 5.62 follows a tag across gateways once switched on for it (Settings): each gateway
   has a room; the gateway with the strongest smoothed signal (and here) has the tag, until another is 6 dB stronger; the
   tag's own device `esp:tag:<hash>` carries `room`, `here`, `gateway`, `rssi` (history, and facts for rules:
   `{Jan's phone.room} is Kitchen`).
7. **The scan's radio time**: `blesense`/`blepresence` settings add `full_duty` (bool, off by default, shared): while
   Ethernet carries the gateway and Wi-Fi is idle, the scanner listens all the time (window = interval = 100 ms) instead
   of 40 ms of 100. Their learn answers' `scan` adds `duty_pct`, `duty_why` (`coexistence`, `wifi in use`, `setting off`,
   `ethernet`), `full_duty`.
8. **The Status LED** on a board without an RGB LED (the SLZB-06Mg26U): its settings are `mode2` (LED1, the status LED)
   and `link_mode` (LED2: `link` - lit while Ethernet has a link, the default -, `off`, `on`, `status`, `identify`); the
   RGB settings are not offered. The entity `led.red` is named after the board's LED ("LED1 (status)"), and `led.link`
   (`select`, the options above) is new on a board with a link LED.
9. **`lightremote`** on a board without a free GPIO header: by default the BLE backend is on and the nRF24 off, no pins.

### 11.11 What ZIGMon already has by another route (additive; GW_FW_VERSION unchanged)

ZIGMon tells each gateway which of its Bluetooth neighbours it already has, so the gateway's BLE lists can say so - a
Shelly BLU **ZB** sensor (SBHT-203C "BLU H&T ZB", SBBT-102C "BLU Button1 ZB", ...) that ZIGMon has as a Zigbee device
and whose Bluetooth is still on (it drains the battery and fills the air), a Shelly Wi-Fi device, a device added on
another gateway, another gateway. A ZIGMon that does not send it and a firmware that does not know it (404) change
nothing. Nothing secret goes either way: addresses, names, models.

1. **The rules** (deterministic, never by name; `ble_known.h`, unit-tested in `tests/test_known.cpp`):
   - `zigbee`: an IEEE address (EUI-64) made from a MAC-48 has `FF:FE` in its middle: `0xC02CEDFFFE2126A8` is
     `C0:2C:ED:21:26:A8`, and that is the address a Shelly BLU ZB device advertises from over Bluetooth (as observed on
     these devices; not found in Shelly's documentation). An EUI-64 without `FF:FE` there matches nothing.
   - `shelly` (Gen2+, ESP32) and `gateway`: the ESP32's base-MAC scheme - Wi-Fi STA = base, AP = +1, Bluetooth = +2,
     Ethernet = +3. ZIGMon sends the Wi-Fi MAC (Shelly: `Shelly.GetDeviceInfo`'s `mac`; a gateway: its id); its + 2
     is the match ZIGMon said, + 1 and + 3 are `likely`. ESP-IDF adds to the last byte (it wraps); the carried sum
     matches too. Gen1 Shellies (ESP8266) have no Bluetooth and are not sent.
   - `ble`: a device added on another gateway (a `blesense` sensor - its ENTITY now carries `"mac"`, additive - or a
     `blepresence` tag `mac:...`): the same address.
     (gateway 1.11.2, ZIGMon 5.88) a lock too: a `tuyalock` lock's entity carries its `"mac"`, a `yeelock` lock's once
     the gateway has found it over the air.
2. **`POST /zigmon/v1/known`** (signed): `{"devices":[{"mac","name","via":"zigbee"|"shelly"|"ble"|"gateway","model"?,
   "match":"exact"|"likely"?,"gw"?}]}`. `mac`: 12 hex digits (separators allowed; a 16-digit EUI-64 is taken as its
   MAC-48, or skipped); `name` ≤ 32 bytes and `model` ≤ 24 (cut on a UTF-8 boundary); `gw` (`ble`): the gateway it is
   added on. The body may be 64 KB (read into PSRAM, parsed outside the gateway lock). The list **replaces** the one
   before; at most `known_max` entries are kept (512 with PSRAM, 64 without; the rest counted as dropped), in RAM only:
   a restart forgets it. Answer: `{"ok":true,"kept":n,"skipped":n,"dropped":n,"max":n}`; 400 for a body without a
   `devices` list, 503 without memory. An unpair forgets it.
3. **`hello`** adds `"known_max": n`.
4. **`GET /zigmon/v1/known`**: what the gateway heard of the list, from every advertisement the scanner hands its
   listeners (passive scans, learn scans, the EFR32's): `{"v":1,"count":n,"max":n,"at":<push, Unix s>,"age":s,
   "seen":[{"mac":"<the entry's 12 hex>","via","ble":"AA:BB:..","rssi","best","match","at","ago","n"}]}` - only entries
   heard, one record each (the last packet's signal and time, the best signal, the packets counted since the push).
5. **The web UI** (`GET /api/m/<id>` items and learn results, `GET|POST /api/m/<id>/discover`): a row whose `mac` is in
   the list carries `"zigmon": {"name","via","model"?,"match","gw"?,"text"}` (`text`: "Already in ZIGMon as Temp-Obyvak
   (Zigbee)", "Probably in ZIGMon as ...", "Already added on Hall as ...", "This is the gateway Hall"). Find sensors /
   Find nearby show a chip and that line with what to do ("switch Bluetooth off on the device (Shelly app / device
   settings) to save its battery"); Add becomes *Add anyway* (it asks first), *Add here too* for a tag on another
   gateway (a tag followed from room to room is meant to be on several), and is gone for a gateway. The sensors' and
   tags' cards say "Also in ZIGMon as ...". The CLI's `blesense found` / `blepresence found` add the same words.
6. **ZIGMon** sends the list after each `hello` and whenever it changes, at most once in 30 s and never unchanged
   (again after the gateway restarts), the gateways first, then Zigbee, Shelly, BLE devices (one entry per address,
   never the gateway itself or its own entities). A 404/405 is remembered until the gateway restarts. With each hello
   (every 5 minutes) it asks `GET /known`; a device a gateway heard shows "also heard over Bluetooth by <gateway>
   (RSSI, when)" on the Devices tab and in `/api/device` (`ble_heard`), and Settings → Devices → ESP32 gateways lists
   them under *Heard over Bluetooth*, with the notice "Bluetooth still on on N Zigbee devices" (off by default; at
   most once a day unless the number changes).

### 11.12 The web console (firmware 1.3.2, the web UI only; additive)

The serial CLI (section 3) from the web UI, for a gateway with no USB cable nearby (an SLZB-06Mg26U on Ethernet):
**Console** (the menu, under System), one line per request. ZIGMon's signed API has none (`/zigmon/v1/console` answers 403).

1. **`POST /api/console`** `{"line","confirm"?,"password"?}` (session cookie + `X-Gw-Csrf`, as every `/api` POST;
   the web UI has one account, the admin): the line runs through the serial console's own dispatcher, in the loop task
   between the serial port's lines (never alongside a serial command; a serial prompt waiting for typed input - `password`,
   a module's secret - does not hold it back and is left as it was: in 1.3.2 it did, and every web command answered 503). Answer `{"ok":true,"out","cut","timed_out","asked","secret_from","restart"?}`: `out` its output (at most
   32 KB, then cut with a note: `cut`); `timed_out` true when it still ran after 10 s (the output so far; what it prints
   later is dropped); `asked` when it wanted a secret typed on the serial port (cancelled); `secret_from` the offset of
   the line's secret argument (`wifi set <ssid> <password>`, `yeelock add|key`, `blesense key`) or -1 - the page masks
   it and keeps such a line out of its history; `restart`: `"reboot"` / `"factory-reset"`, done 1.5 s after the
   answer. A network test (`net test ...`, `net ping`, `net ntp sync`) answers with its result (within the 10 s).
2. **Refused (403, the reason in `error`)**: `webinit` (first run only), `password` (interactive: System > Password),
   `yeelock fetch` (asks the Yeelock password: the Yeelock page's cloud import), and secret dumps (`cert|tls key|export`,
   `<x> export|dump`, `<x> key show|export`). No CLI command prints a key in full (they are masked as on the web UI);
   a PEM private-key block in any output is replaced by `[private key withheld: not shown over the web]`.
3. **A typed word first (428 `{"confirm":"<word>","password":bool}` until it is sent as `confirm`)**: `reboot`
   (`reboot`), `factory-reset` (`FACTORY RESET` and the admin `password`, 403 when wrong), `fw rollback`, `fw boot-other`,
   `fw github install` (`install`), `datafs on` (`erase`), `wifi forget` (`forget`), `unpair` (`unpair`).
4. **409** another console command is still running (one at a time), **429** too fast (8 in a row, then one per
   0.5 s), **503** with the reason in `error`: `out of memory: the console could not allocate <n> bytes for this command ...`,
   or `the gateway's main loop did not pick the command up within 10 s (busy: <step or module id>[, the whole time |,
   for the last <n> ms]; it was blocked ... | it was ready but got no CPU time ... | it was running)` - the loop's step
   each `loop()` pass names (one pointer store) and the loop task's scheduler state; **400** a line over 256 bytes.
5. **`GET /api/console`**: `{"ok":true,"commands":[names..., module ids...],"limit_s":10,"cap":32768,"status":{...}}` for
   the page's Tab completion (asked once, on the first Tab). `status` (also `console` in `GET /api/system`, shown on the
   System page's Gateway card): `{"state":"ready"|"running"|"serial_prompt","serial_prompt":bool,"last_error"?,
   "last_error_ago_s"?}` - the last 503's reason, kept in RAM until the next restart; nothing is polled.
6. **Nothing logged but** `console: a command ran (by admin)` - never the line or its output (they may hold keys).
7. **Free while unused**: no task, timer, poll or stream; nothing allocated at boot. Each command allocates its job and
   its 32 KB capture (PSRAM first) and frees them before the answer is sent; between commands only the busy flag and
   the rate limit's two numbers stay. The page sends a request only for Enter, a chip or the first Tab; its history
   (Up/Down) is the browser session's (`sessionStorage`), its scrollback the open page's.

### 11.13 Phones in BLE presence: the identity key (additive; GW_FW_VERSION unchanged)

A phone advertises from a resolvable private address (RPA) that changes about every 15 minutes, so it cannot be a tag
by its MAC. Its Identity Resolving Key (IRK, 16 bytes), which it hands over when it pairs, recognises it behind every
new address (Bluetooth Core Vol 3 Part H 2.2.2: the RPA's low 24 bits are `e(IRK, 0…0 ‖ prand)` mod 2^24). Nothing
before 11.13 changes; a ZIGMon or firmware without it treats a phone tag as any binary sensor.

1. **A tag kind `irk`** (`blepresence`): items, `GET /config` item fields and the web form add `"kind": "irk"` and the
   item field `{"key":"irk","type":"secret","max_len":48}`. Written as 32 hex digits, most significant byte first (as
   Home Assistant's Private BLE Device and ESPresense write it; `irk:` and separators allowed) or as the base64 of the 16
   bytes as an iPhone's keychain shows them (least significant first: reversed). The key is **write-only**: items carry
   `"irk": "••xx"`, `GET /config` `"irk_set": true, "irk_hint": "xx"` (the last two hex digits) - never the key; it is
   never logged (`blepresence list` says `phone (key ••xx)`), nor in describe. An item's `irk` absent or `""` keeps it.
   The NVS record keeps its size (the key shares the iBeacon UUID's 16 bytes): a firmware before 11.13 skips a phone
   tag it loads.
2. **ENTITY `"tag"`** (11.10 6.) of a phone: `irk:<16 hex>` - the first 8 bytes of `e(IRK, 0^128)`, the same on every
   gateway with the same key, from which the key cannot be had back. ZIGMon 5.63+ takes it as a tag identity (rooms,
   the people below).
3. **Matching** (`blepresence_logic.h`, unit-tested in `tests/test_ble.cpp` with the spec's ah() vector): only a random
   address with the top bits `01`, only while phone tags exist; each address is resolved once against the phone keys (at
   most one AES-128 block per key, at most 16) and the answer kept in a 48-address ring (`RpaMemo`; cleared when the tags
   change), so a phone's packets cost a lookup. The keys are expanded once (`PhoneKeys`, ~3 KB, PSRAM when the board
   has it, only while the module is on). Here/away is the tag's (threshold, hysteresis, `away`).
4. **Getting the key** (`GET|POST /api/m/blepresence/x/<call>`, the web UI's *Add a phone*): the phone pairs once with
   the gateway through the Bluetooth remote (`blehid`, section 19: "Just Works" bonding distributes the IRK);
   `GET x/phones` → `{"remote":{"available","on","ready","pairing":<s left>,"name"},"phones":[{"host","name","has_key",
   "connected","tag"?,"tag_name"?}],"phone_tags":n}` (never a key or an address); `POST x/phone_pair {"seconds"?}` opens
   the remote's pairing window; `POST x/phone_add {"host","name"?,"forget"?,"threshold"?,"away"?}` makes a phone tag from
   the bond's IRK (read from NimBLE's bond store, `ble_store_read_peer_sec`) → `{"id","entity","forgot"?}` plus the
   `x/phones` answer; `"forget": true` then forgets the host as a remote (its bond deleted: the phone no longer connects
   as a keyboard; the tag keeps its copy of the key). CLI: `blepresence phones`, `blepresence phone <host> [name]`,
   `blepresence addphone <name> <IRK>` (the key is masked on the console like any secret argument).
5. **Privacy**: only the tags the user added are followed and kept. *Find nearby* / *Find sensors* hold what they heard
   in RAM while their scan runs and **forget it 10 minutes after** it ends (and at the next scan); nothing of it is
   logged or sent to ZIGMon (it is read only by the web UI's learn dialog). A phone already added shows `"known": true,
   "known_as", "phone": true` in Find nearby; another phone on a rotating address offers *Add a phone*.
6. **ZIGMon 5.63+ (people)**: a person's device list may name one gateway's entity of a tag (`esp:<gw>:blepresence.<id>`);
   the same tag (the same `"tag"` identity) added on other gateways counts too - **home while any gateway sees it**; a
   change on any of them settles the person at once; they are out once none sees it and their grace (*Gone after*) has
   passed. With the UniFi Wi-Fi presence on, the person is home while the Wi-Fi **or** a tag says so. The People
   editor's tag list says *(phone)* and how many gateways have it.

## 12. Updates from GitHub (firmware 1.1.0, ZIGMon 5.60, additive)

Nothing in sections 1-11 changes. Every ZIGMon release carries the compiled firmware in
`esp32/dist/` of the repository (`tools/build-firmware.sh`, `README.md` section 14a):

| File | |
|---|---|
| `firmware.json` | `{"product":"ZIGMon Gateway","name":"ZigmonGateway","version":"x.y.z","proto":1,"builds":[{"chip","file","size","sha256","build","fqbn","board":{...}}],"source":{"file","size","sha256","download_as":"ZigmonGateway.zip"},"built_with":{"core","arduino_cli","libs":{name:version}},"sources_sha256","built_at"}` - one build per chip; a reader ignores what it does not know. (5.61: `"board"` became a string and `"board_builds"` was added, section 13.) |
| `zigmon-radio-<v>.gbl` | (5.62) the EFR32's ZIGMon radio image, listed in `radio_builds` (14.7) |
| `firmware.json.sig` | the Ed25519 signature (64 raw bytes, `openssl pkeyutl -sign -rawin`) of `firmware.json`'s exact bytes by the release key (`deploy/release-keys/`). |
| each `builds[].file` | the app image (`.bin`) with the `ZGWFW1` marker (10.1) of that version and chip. |
| `source.file` | the Arduino IDE source package: one folder `ZigmonGateway/` with exactly the sketch's files. |

Nothing is believed before the signature checks; then every file must be exactly the size and
SHA-256 `firmware.json` names, and an image must carry the marker of that version and chip.

1. **The gateway** (off by default). The core section **`updates`** of `GET /config` (10.3):
   `github` (`bool`, default false) and `github_url` (`text`, at most 160: the `https://` folder
   holding `firmware.json`, ending in `/`; `""` or `"default"` sets the default
   `https://raw.githubusercontent.com/falco81/ZIGMon/main/esp32/dist/`). `POST /zigmon/v1/config`
   `{"section":"updates","values":{...}}` sets them as any section; errors `github_url: ...`.
   The release public key is compiled into the firmware. The web UI's API (session and CSRF as
   for the rest of `/api/`):
   - `GET /api/fw/github` → `{"enabled","url","default_url","available","state":"idle"|"checking"|"downloading","running","chip","latest":{"version","offer":"newer"|"same"|"older","for_this_chip","size","build","sha256","file","checked_at","checked_ago"}|null,"progress":{"received","size"}?,"error"?,"error_at"?}`
   - `POST /api/fw/github/check` `{}`, `POST /api/fw/github/install` `{"downgrade":bool}` → the same
     object; the work goes on in the background (follow it with `GET`). 409 when off, busy, without
     Wi-Fi or with the clock not set.
   - `POST /api/fw/github/settings` `{"github"?:bool,"github_url"?:"...","github_radio_url"?:"..."}`.
     (Firmware 1.3.1) `github_radio_url`: the radio images' own source (the EFR32 page's Images from GitHub: ZIGMon
     radio's build and the modes' pinned images, `radio_third_party`), checked as `github_url` (`https://`, ending in
     `/`); `""` or `"default"` follows `github_url`. The web UI's only (not a field of the `updates` section, so ZIGMon
     cannot set it); NVS `zgw_gh/rurl`. Its firmware.json must still be signed by the release key and every image match
     its pin. The EFR32 module's `fw` and `mode` answers say it in `github.url` (the one used), `github.radio_url`,
     `github.gateway_url`, `github.default_url`; its `fw_github_check` looks at ZIGMon radio's build and every pinned
     image of the same release in one job. CLI: `fw github radio-url <https://.../>|default`.
   An install writes through the same OTA writer as 10.2: `GET /firmware`'s `update.by` (and
   `last.msg`) say `"github"` for it; the trial and the rollback are the same. Redirects are not
   followed; one TLS connection at a time, verified against the core's certificate bundle.
   (Firmware 1.3.0) Every GET (firmware.json, firmware.json.sig, an image) gets a fresh client per try, cleaned up before
   the next opens; a connection that breaks, times out or closes before the status line is tried once more after 1.5 s
   (an out-of-memory TLS set-up once after the web server's sessions are dropped; a refused certificate and an HTTP answer
   other than 5xx never). An error names the cause instead of "HTTP -1" (the status esp_http_client keeps when no status
   line was read): `no answer from <host>: it closed the connection` / `: nothing within 20 s` / `: TLS read failed
   (mbedTLS -0x0050: connection reset; errno 104)`, `no connection to <host> (ESP_ERR_...)`, with the internal RAM at
   the failure (`; RAM free 120 KB, block 40 KB`).
2. **ZIGMon** (5.60). `POST /api/esp` (an administrator's, as the rest of it):
   - `{"action":"fw_github"}` → fetches `esp32/dist/` of the repository `upgrade_url` names (GitHub's
     `https://github.com/O/R/tree/REF/...` → `https://raw.githubusercontent.com/O/R/REF/esp32/dist/`;
     another address → `esp32/dist/` beside its `release` folder), checks the signature against
     its release keys and each image, and keeps each one as the **built-in** entry of the
     firmware repository for its chip: `origin: "github"`, `signed_by` the key's name. A new one
     replaces the previous built-in entry of that chip; an uploaded entry is never changed, and a
     release of a version uploaded by hand is not added beside it. `{"ok","message","added":[ids],"github":{...}}`.
   - `{"action":"fw_source"}` → `{"ok","file":"ZigmonGateway.zip","version","size","sha256","signed_by","data":"<BASE64>"}`,
     the zip checked against the signed SHA-256.
   - `{"action":"fw_settings","github_auto":bool}`: the daily fetch (default off).
   - `GET /api/esp`'s `firmware.repo[]` carries `origin` (`"github"` or `"upload"`) and `signed_by`;
     `firmware.github` the last fetch: `{"at","ok","error","version","signed_by","base","core","libs"}`.
   Redirects are followed only to `https://` on the same host or GitHub's own hosts.

## 13. Board profiles and Ethernet (ZIGMon 5.61, additive)

Nothing in sections 1-12 changes; everything here is additive, and a gateway or a manifest that
says no board is the **generic** board (every gateway and image from before).

1. **The board.** The firmware is built for a board profile (`esp32/ZigmonGateway/core_board.h`):
   `generic` (any ESP32 / ESP32-S3 / ESP32-C3; the default) or `slzb-06mg26u` (the SMLIGHT
   SLZB-06Mg26U: W5500 Ethernet, its EFR32 Zigbee radio held in reset). A board id is
   `[a-z][a-z0-9-]{2,15}`. `hello` carries `"board"` and `"net"` (`"eth"` or `"wifi"`, the network
   that carries the gateway); `describe` carries `"board"`; `GET /firmware`'s `running` carries
   `"board"`.
2. **The marker** (10.1) of a board's own image has a sixth field: `ZGWFW1|<version>|<chip>|<protocol>|<build>|<board>|`,
   e.g. `ZGWFW1|1.1.0|esp32s3|1|1795908796|slzb-06mg26u|`. The generic image's marker is as before
   (five fields, a NUL after it in rodata). A reader of five fields still finds both. The gateway
   reads the sixth field as soon as it has streamed past, and refuses an image for another board
   (no field = generic): `chunk` or `finish` answers 400 `"the image is for the board X, this
   gateway is Y"` and the update is abandoned - whether it comes from ZIGMon, the web UI or GitHub.
3. **The offer** (10.2): an entry may carry `"board"` (missing = generic). ZIGMon offers a gateway only
   the entries of its chip and board, and names the board only when it is not the generic one. The
   gateway's web UI offers Install only for its chip and board; an install request for another
   board's entry answers 404.
4. **firmware.json** (12): every build names its `"board"` (a string; the Arduino IDE settings,
   which 1.1.0 wrote as `"board":{...}`, are now `"ide":{...}`; an object in `"board"` reads as
   generic). **`"builds"`** holds the generic builds, one per chip, exactly as ZIGMon 5.60 and the
   firmware 1.1.0 read it; **`"board_builds"`** holds the other boards' builds (ignored by them, so an
   older reader never picks one). A board build may name its first-flash image:
   `"factory":{"file","size","sha256","offset":0}` (bootloader, partition table, boot_app0 and the
   app, for esptool). A reader takes the one build of its chip **and** board from both lists; two for
   one chip and board are refused. `GET /api/fw/github` (12.1) carries `"board"`.
5. **ZIGMon** (5.61) keeps one built-in entry per chip and board (Get latest from GitHub), refuses an
   upload only when the same version, chip and board is there, and never sends a firmware of another
   board: Update, the automatic and bulk updates and an install request pick the gateway's chip and
   board. `GET /api/esp`: `firmware.repo[]` carries `board` and `board_name`, `firmware.boards` the
   names, each gateway `board`, `board_name` and `fw.board`; a batch carries `board`.
6. **Ethernet.** The priority: `wifi` (Wi-Fi only; the generic board's default), `eth_first` (Ethernet;
   Wi-Fi joins only while Ethernet has had no address for 12 s, and leaves 10 s after it has one
   again; the SLZB-06Mg26U's default, so its first boot without Wi-Fi is on Ethernet with DHCP),
   `eth_only` (the Wi-Fi radio off). Remote configuration (10.3) has two more core sections:
   - **`eth`**: `priority` (select), `mode` (`dhcp`|`static`), `ip`, `mask`, `gw`, `dns_mode`
     (`auto`|`manual`), `dns1`, `dns2` - validated as `net` is, and applied by the same safe apply
     (tried, kept once the gateway has an address again on either network, reverted after 60 s);
     errors map to the same keys.
   - **`board`**: `radio` (`reset`|`run`: the EFR32 held in reset, the default, or released - never
     flashed or talked to), `rj45_leds` (bool), `link_led` (GPIO, -1..48), `eth_sck`, `eth_miso`,
     `eth_mosi`, `eth_cs`, `eth_int`, `eth_rst` (GPIO -1..48; the W5500's, from the next start).
   The web UI's API: `GET /api/net` carries `"eth":{"available","board","pins_set","settings":{the eth
   section},"status":{"started","link","connected","ip","mask","gw","dns1","dns2","mac","speed","full_duplex","error"?},"priorities":[...]}`,
   and `status.active` / `status.wifi_off`; `POST /api/net {"eth":{...}}` (alone) sets the eth
   section; `GET /api/overview` adds `gateway.board`, `net` and `eth`; `GET /api/system` adds `board`
   (the profile, its pins and their source, the settings, `restart_needed`) and `mem.psram_expected`;
   `POST /api/system/board` sets the board section.
7. **Pins.** The pins a board wires to its own parts are claimed for `board` and `eth` (11.4): a module
   that asks for one is refused. On a board without a free GPIO header (`gpio_header: false`) `ir` and
   `rf433` switch on only once one of their pins is set; their `description` says so.

## 14. The EFR32 as a second radio (efr32radio, ZIGMon radio 1.0.0, additive)

Only on a board with an EFR32 wired to the ESP32 (the SLZB-06Mg26U profile; `GW_WITH_EFR32`, which
the generic profile builds out). Nothing in sections 1-13 changes. The EFR32 runs our own firmware,
**ZIGMon radio** (`efr32/`, RAIL only: no Zigbee, no BLE stack), instead of SMLIGHT's Zigbee NCP.

### 14.1 The wiring and the lines

ESP32 GPIO 17 → EFR32 RX, GPIO 18 ← EFR32 TX, GPIO 14 (ESP RTS) → EFR32 CTS, GPIO 15 (ESP CTS) ← EFR32
RTS, GPIO 16 → EFR32 BOOT (low at reset: the Gecko bootloader), GPIO 21 → EFR32 RESET (active low).
UART 460800 8N1 for ZIGMon radio, 115200 for the bootloader and SMLIGHT's firmware. Hardware flow
control is off by default (`UART {flow:1}` switches it on at both ends when both lines were found).

### 14.2 Pin discovery

The EFR32's own UART pins on this board are not published. ZIGMon radio does not guess: at boot all its
free pins (ports A-D, SWD left alone) are inputs, and it counts edges in 40 ms windows. The ESP32, right
after it releases RESET (BOOT high), drives square waves for 600 ms: **1 kHz** on its TX (→ EFR32 RX),
**2 kHz** on its RX line, **4 kHz** on its RTS, **8 kHz** on its CTS line. It drives a line the EFR32
might drive (its RX and CTS lines) only when that line **floats** (follows the ESP32's own pull-down and
pull-up), so two outputs never fight. A pin whose count is within 30 % of a role's (2 edges per period)
gets that role; one role matched twice is left unknown. RX and TX found: the EFR32 waits for 5 ms of a
quiet RX line, starts its UART and sends `EV_BOOT`. Until then it keeps listening.

### 14.3 Frames

`COBS(type seq payload crc16) 0x00` on the wire; CRC-16/CCITT-FALSE (0x1021, init 0xFFFF) over type, seq
and payload, little-endian; payload at most 250 bytes; integers little-endian; MAC addresses in their
printed order. A **request** (0x01-0x7F, the ESP32's seq) is answered by `type|0x80` with the same seq,
its first byte a status: 0 ok, 1 bad length, 2 bad argument, 3 not supported, 4 busy, 5 radio error,
6 unknown request. No answer in 120 ms: the same frame again, 3 times; the EFR32 answers a repeated
`(type, seq)` within 1 s from its kept answer without running it again. **Events** (0xC0-0xFF) carry
their own counting seq; a gap is the number lost (a full UART buffer drops whole events).

| Request | Payload | Answer after the status |
|---|---|---|
| 0x01 PING | any ≤ 64 bytes | the same bytes |
| 0x02 INFO | - | proto, ver[3], caps u16, uptime u32, temp_c10 i16 (0x7FFF none), tx_ddbm i16, antenna, active, rx_adv, rx_gfsk, tx, dropped, bad_frames (u32 each), radio_err, pins[4] (rx tx rts cts, `port<<4\|pin`, 0xFF none), flow, reset_cause, part u32, flash_kb u16 |
| 0x03 SET_RADIO | tx_ddbm i16, antenna u8 (0 only: one antenna) | the power set (i16) |
| 0x04 STOP | - | - |
| 0x05 UART | flow u8 | (switches after the answer) |
| 0x10 BLE_SCAN | on, chmask (bit 0-2: 37-39), dwell_ms u16, rssi_min i8, dedup_ms u16, nf, nf × (len 1-6, prefix) | - |
| 0x11 BLE_ADV | slot (0-1), chmask, interval_ms u16, count u16 (0: until stopped), addr_type, mac[6], pdu (2 NONCONN, 6 SCAN_IND, 0 ADV_IND), n, data[n ≤ 31] | - |
| 0x12 BLE_ADV_STOP | slot (0xFF all) | - |
| 0x20 GFSK_CFG | rate (0 250k, 1 1M, 2 2M), deviation u32, sync_bits (8-32), sync u32 (first bit on air = bit sync_bits-1), len (1-64), flags (1: LSB first), preamble_bits u16 | phy u8, deviation used u32 |
| 0x21 GFSK_RX | dwell_ms u16, n, channels[n ≤ 16] (0-83 = 2400+ch MHz); n = 0 stops | - |
| 0x22 GFSK_TX | repeats u16, gap_us u16, nch, channels, n, data | - (then EV_TXDONE) |
| 0x30 ENERGY | on, start, stop, step (channels as above), dwell_us u16 (50-5000), period_ms u16 (0: one sweep) | - |
| 0x31 SELFTEST | (1.0.1) ch (0-83), rx_ms u16 (10-1500) | rx_status, radio_state, rssi_valid u16, rssi_invalid u16, rssi_min i8, rssi_max i8, rssi_avg i8 (-128: none), tx_status, tx_done (0 none, 1 sent, 2 failed), tx_ms u16, rail_events u32, rx_packets u32, rf_path; (1.0.2, additive) rx_step, tx_step (the step that kept RX / TX from starting, 0 none; rx_status / tx_status 0xFF then: no PHY) - it blocks for rx_ms + ~20 ms (the gateway waits 1.6 s, no retry) |

(ZIGMon radio 1.0.1, additive) INFO's answer grows an extension after `flash_kb` (a reader of the base stops there):
ext (1), rail_init (0: RAIL up, else the step that failed), cal_status, pa_status, power_status, ant_status, rf_path,
rx_status, radio_state, hfxo (bit 0 ready, 1 the system clock, 2 DC-DC regulating, 3 its bypass switch), cpu_mhz,
boot_basepri, boot_primask, then u32 rx_starts, rx_packets (good CRC), rx_crc, rx_lost (queue full), rssi_valid,
rail_events, filtered, dupes, not_adv, last_error (step << 24 | RAIL status), and i16 tx_ddbm_actual. `tx_ddbm` of the
base is **0x7FFF until a power was taken** ("not set"; 1.0.0 sent RAIL's minimum 0x8000, which the gateway also
reads as not set). SET_RADIO's antenna byte is the 2.4 GHz **RF path** (0 or 1, `RAIL_ConfigAntenna`'s default
path). The steps (rail_init, last_error's, SELFTEST's; `ZR_STEP_*` in efr32/src/zr_proto.h, the gateway names them):
1 RAIL_ConfigCal, 2 RAIL_ConfigEvents, 3 RAIL_ConfigTxPower, 4 RAIL_BLE_Init, 5 RAIL_ConfigChannels (our channels 0-83
not all valid after it), 6 RAIL_SetTxPowerDbm, 7 RAIL_ConfigAntenna, 8 RAIL_StartRx, 9 RAIL_StartTx; (1.0.2)
10 RAIL_BLE_ConfigPhy1MbpsViterbi, 11 RAIL_SetStateTiming, 12 RAIL_BLE_ConfigChannelRadioParams, 13 RAIL_ConfigSyncWords,
14 RAIL_Init, 15 RAIL_BLE_Deinit. A RAIL status is an **sl_status_t** (not 0-5): 0x00 ok, 0x02 invalid state, 0x05 in
progress, 0x06 aborted, 0x0E not available (RAIL's "invalid call"), 0x21 invalid parameter (e.g. a channel the loaded
PHY does not have; ZIGMon radio 1.0.1's "RAIL_StartRx 33"); in a byte (rx_status, tx_status, ...) 0xFE stands for one
above 0xFD. From 1.0.2 rail_init goes back to 0 once a later PHY switch works (RAIL_Init's and RAIL_ConfigCal's stay).
The status JSON adds the names: `info.radio.rail_init_step`, `rx_status_name`, `last_error_name`, `self_test.rx_step`,
`tx_step`, `rx_status_name`, `tx_status_name`.

(1.0.2) An energy sweep runs in parts of ~20 ms with the UART served in between (requests are answered while it runs);
BLE and GFSK receive wait until it is done, so the radio switches to the scan's PHY and back once a sweep.

| Event | Payload |
|---|---|
| 0xC0 BOOT | proto, ver[3], reset_cause, pins[4] |
| 0xC1 ADV | ch (37-39), rssi i8, pdu (type \| TxAdd<<6), mac[6], n, AdvData[n] (ADV_IND, ADV_NONCONN_IND, SCAN_RSP, ADV_SCAN_IND; CRC good) |
| 0xC2 TXDONE | kind (1 BLE slot 0, 2 slot 1, 3 GFSK), sent u16, status |
| 0xC3 GFSK | ch, rssi i8, n, data[n] |
| 0xC4 ENERGY | start, step, n, n × (average i8, peak i8) dBm |
| 0xC5 LOG | text |

BLE receive and GFSK receive share the radio in slices (each at least 30 ms); a send or a sweep
interrupts them and they go on after. The filters (RSSI, address prefixes, duplicates by address+data)
run on the EFR32.

### 14.4 The PHYs

BLE: the RAIL library's own BLE 1M PHY in BLE mode (access address 0x8E89BED6, CRC init 0x555555,
whitening on). GFSK: four PHYs made by the Simplicity SDK's radio configurator from
`efr32/radio/zigmon.radioconf` (2400 MHz + n × 1 MHz, n 0-83, MSB first, no CRC, no whitening, a 32-bit
sync word and a fixed length that `GFSK_CFG` sets at run time): 1 Mbps ±250 kHz, 1 Mbps ±200 kHz,
2 Mbps ±400 kHz, 250 kbps ±160 kHz. The EFR32's 2FSK demodulator takes a modulation index of at least
0.4, so the nRF24's ±160 kHz at 1 Mbps (h 0.32) becomes ±200 kHz; `GFSK_CFG` picks the PHY of the rate
nearest in deviation and answers what it used. The energy scan measures RSSI on the 1 Mbps PHY
(about 1.4 MHz wide).

### 14.5 The ESP32's side

- **The shared BLE scanner** (`core_blescan`): `inject(advert)` from the EFR32 task; the listeners
  (blesense, blepresence, Find nearby, lightremote) get those adverts as their own.
  `setEspScan(false)` leaves the ESP32's radio to Wi-Fi and the locks (an active learn scan still uses
  it, for the names). `stats()` adds `external` and `espScan`.
- **Module `efr32radio`** (off by default; off = the EFR32 held in reset): settings `ble_rx`,
  `esp_scan`, `rssi_min` (-110..-20), `dedup_ms` (0-5000), `filters` (MAC prefixes, comma-separated),
  `ble_tx`, `gfsk`, `spectrum`, `sweep_ms` (250-10000), `sweep_step` ("1"|"2"), `tx_power` (-30..20 dBm),
  `beacon` (off|ibeacon|bthome), `beacon_ms`, `ibeacon_uuid`, `ibeacon_major`, `ibeacon_minor` - in the
  web UI, the CLI `efr32radio set <key> <value>` and ZIGMon's Configure (remote configuration, 10.3).
- **Entities** (while on): `efr32radio.status` (sensor: `off|starting|ready|foreign|bootloader|flashing|
  no_answer`; attrs `firmware`, `version`, `temperature`, `tx_power`, `adverts`, `best_zigbee`,
  `best_wifi`), `efr32radio.temperature` (°C) and, while the spectrum runs, `efr32radio.noise_11` ..
  `noise_26` (dBm). Additive: these ENTITYs carry `"category": "diagnostic"`.
- **Web calls** `/api/m/efr32radio/x/`: `status` (GET: state, firmware, note, bootloader version, info,
  counters, install progress, the built-in image, the scanner), `spectrum` (GET: `level`, `peak`, `now`
  per 1 MHz bin, `zigbee[16]`, `wifi[13]`, `best_zigbee`, `best_wifi`, `waterfall`: rows of 84 hex bytes of
  dBm+128, the newest first), `check`, `bootloader`, `install {source: "builtin"|"upload", confirm}`,
  `upload_begin {size ≤ 1 MB}`, `upload_chunk {offset, data: base64 of ≤ 4096 bytes}`, `upload_cancel`.
  Replacing a firmware that is not ZIGMon radio (or installing an upload that is not) needs
  `confirm: "REPLACE"`.
- **Light remotes** (11.9): setting `radio24` (`efr32`|`nrf24`; `efr32` the default on this board): the
  module's 2.4 GHz radio behind one interface (`lr_radio.h`); the EFR32 backend maps the nRF24 terms
  (address in register order, fixed payload, no CRC) to `GFSK_CFG` (the address, on-air order, as the
  sync word; a 5th address byte at the head of the payload). With `ble_tx`, a one-advertisement BLE lamp
  command goes out on the EFR32 (slot 0).

### 14.6 Detection and installing

After a reset into the application: a PING at 460800 for 1.5 s (ZIGMon radio). Else at 115200 the ASH
reset (`1A C0 38 BC 7E`): an RSTACK/ERROR frame with a good CRC = an EmberZNet NCP (Zigbee); an HDLC-lite
frame with a good FCS = an RCP (Spinel); a newline: the bootloader's menu = no application. A firmware
that is not ours is held in reset again. **Installing** (`.gbl`): BOOT low and a RESET pulse, a newline,
the menu (`Gecko Bootloader vX.Y.Z`, `1. upload gbl`), `1`, XMODEM-CRC (128-byte blocks, `C` to start,
ACK/NAK, 10 retries, 2 s per answer, padding 0xFF, EOT), then `Serial upload complete` or `... aborted`
with an error, then BOOT high, a reset and the detection again. A `.gbl` is checked first: the GBL v3
tags, the END CRC-32; one with a BOOTLOADER or SE upgrade tag, or writing below 0x08006000, is refused -
**the bootloader is never written**.

### 14.7 Updating the radio firmware (firmware 1.3.0, ZIGMon 5.62, additive)

The EFR32's firmware (ZIGMon radio, a `.gbl`) is updated the same ways as the gateway's own (section 10): sent by
ZIGMon, offered by ZIGMon and asked for on the gateway's page, fetched from GitHub by the gateway, uploaded on the
EFR32 radio page, or the one built into the gateway firmware. Every way ends in the install of 14.6 (its
refusals unchanged) **with a safety net**, as the EFR32 has no second bank:

- the image that ran before (the last ZIGMon radio this gateway installed, kept in PSRAM and, with the data
  partition on, as `/blob/radio/good`; else the one built in) is at hand before anything is written;
- after a ZIGMon radio image, the EFR32 restarts and must answer a PING **with the version written within 6 s**;
  if it does not, or the transfer broke after it began, the image before is written back and checked the same
  way (`last.restored`); nothing written (the bootloader did not answer) leaves what ran;
- a foreign image (SMLIGHT's Zigbee, "Restore Zigbee") is not pinged: it needs the typed `REPLACE`.

`hello` carries `"radio_fw": true, "radio_target": "efr32mg26"` on a board with the EFR32 (the SLZB-06Mg26U).
Signed API, ZIGMon's (the same rules as `/firmware`: 16 KB chunks, an offer body of 16 KB, every other 8 KB):

| Method, path | Body / answer |
|---|---|
| `GET /zigmon/v1/radio-firmware` | `{"available","module_on","target":"efr32mg26","board","running":{"firmware","label","version"\|null},"builtin":{"version","size","sha256"},"kept":{"version","size","data_partition"}\|null,"chunk":16384,"max_size":1048576,"verify_s":6,"state":"idle"\|"receiving"\|"flashing"\|"verifying"\|"restoring","efr32_state","progress":0-100,"update":{...}\|null,"last":{"ok","msg","at","restored","by","version","from"}\|null,"offer":[...],"request":{"version","at","by":"web"}\|null}` |
| `POST /zigmon/v1/radio-firmware/begin` | `{"size","sha256","version","downgrade"?,"target"?,"board"?}` → `{"ok":true,"chunk":16384}`; 400 for a size outside 64 B..1 MB, a bad sha256 or version, another target or board, an older version without `"downgrade": true` (with `"downgrade_required": true`); 409 when the EFR32 radio module is off, the EFR32 busy, or an upload runs. |
| `POST /zigmon/v1/radio-firmware/chunk?offset=N` | raw bytes, in order, ≤ 16 KB → `{"ok":true,"received":n}`; 409 `{"expect":n}` for a wrong offset. Kept in PSRAM, its SHA-256 as it comes; 60 s without a chunk abandons it. |
| `POST /zigmon/v1/radio-firmware/finish` | `{}` → the SHA-256, the GBL checks (14.6), a ZIGMon radio image of the version announced (ZIGMon sends no other) → `{"ok":true,"installing":true}`, the install going on: follow `GET` until `state` is `idle` and `last` is new. 400 with the reason otherwise. |
| `POST /zigmon/v1/radio-firmware/abort` | `{}` → `{"ok":true}` |
| `POST /zigmon/v1/radio-firmware/offer` | `{"versions":[{"version","target","board"?,"size","sha256","notes"?}],"images"?:[...]}` (≤ 20; other targets left out) → `{"ok":true,"kept":n,"kept_images":n}` |

(Firmware 1.3.2, additive) `offer` may carry **`"images"`**: the radio modes' images of ZIGMon's repository this gateway
takes from it (14.8), `[{"mode":"zigbee_ncp"|"zigbee_router"|"thread_rcp","variant"?,"variant_label"?,"product","version",
"target","board"?,"size","sha256"}]` (≤ 32 sent, ≤ 8 kept, one per mode and variant; another target or board left out; an
offer without the key empties the list). `GET` lists them as `"offer_images"` and the EFR32 page shows them under Images
from ZIGMon, each row as under Images from GitHub (Installed only for exactly the running build, else Install… / Switch…).
Install… there (the typed REPLACE given on the page; web call `fw_mode_request {"mode","variant"?,"confirm":"REPLACE"}`,
`fw_mode_request_cancel`) is kept as `"mode_request":{"mode","variant","version","sha256","at","by":"web"}|null` (forgotten
after 30 min, by `begin` with a mode, or when the offer no longer holds it) and said by the event
`{"seq","what":"radio_mode_request","request":{...}}`. ZIGMon (5.62.2) then sends that image as a switch from its
dashboard does (`begin` with the mode and variant, REPLACE; the gateway checks its SHA-256, GBL and kind as always) - only
when it allows install requests from gateways and only the image of the SHA-256 asked; an older ZIGMon ignores the event.

**Install requests** from the EFR32 radio page: `request` as above and the event
`{"seq","what":"radio_fw_request","request":{...}}` (as `fw_request`, 10.4.11); ZIGMon honours it when it allows
install requests from gateways. A downgrade asked for there is confirmed there.

(firmware 1.3.7, ZIGMon 5.68.1) Firmware 1.3.2 - 1.3.6 kept 15 characters of an event's name: these two events reached
ZIGMon as `"what":"radio_fw_reques"` / `"radio_mode_requ"`, without `"request"` (its keys beside `seq` and `what`, `at` the
event's). ZIGMon 5.68.1 reads either cut name as "a radio request changed" and reads `GET /radio-firmware` for it (the
request with its own `at`); firmware 1.3.7 keeps 23 characters, so the names arrive whole.

**From GitHub** (section 12): `firmware.json` gains **`radio_builds`**:
`[{"target":"efr32mg26","board":"slzb-06mg26u","product":"ZIGMon radio","file":"zigmon-radio-1.0.1.gbl","version":"1.0.1","size","sha256","sources_sha256"}]`
- ignored by every older reader (ZIGMon 5.60/5.61 take `builds`/`board_builds` only, the firmware 1.1-1.2 skip
  unknown keys). The gateway (the same switch "Updates from GitHub", the same URL, the same Ed25519 check) picks the
  build of its target and board, streams it into PSRAM with its SHA-256, checks the size, the SHA-256, the GBL and the
  version, then installs it as above. The web UI's calls (`/api/m/efr32radio/x/`): `fw` (GET: the object above plus
  `github`), `fw_request {version}`, `fw_request_cancel`, `fw_github_check`, `fw_github_install {downgrade}`; `install`
  takes `downgrade: true` for an older ZIGMon radio. Diagnostics: `link_test {n}` (n pings, the round trips) and
  `self_test` (SELFTEST); `status` carries `info.radio`, `info.rx`, `counters.boot_requests/boot_timeouts` (requests
  while the EFR32 was starting: not losses), `link_test`, `self_test`, `kept` and `install.phase/source/version/from/restored`.

### 14.8 Radio modes: a Zigbee coordinator, a Zigbee router, a Thread RCP (additive)

The EFR32 runs one of four **radio modes**; each is a `.gbl` installed as in 14.6-14.7 (the bootloader never written).
Nothing in 14.1-14.7 changes: a gateway that does not know radio modes, or one left in the mode `zigmon` (the default), is
what it was.

| Mode | Firmware | UART | The gateway |
|---|---|---|---|
| `zigmon` | ZIGMon radio (ours, built in) | 460800, COBS frames (14.3) | as before: BLE, GFSK, the spectrum |
| `zigbee_ncp` | an EmberZNet NCP (EZSP over ASH) | 115200 8N1, software flow control (XON/XOFF) | bridges the UART to **TCP 6638** |
| `zigbee_router` | an EmberZNet standalone router (SoC) | 115200, a console at most | lets it run; nothing bridged |
| `thread_rcp` | an OpenThread RCP (Spinel over HDLC-lite) | 460800 8N1, no flow control | bridges the UART to **TCP 6639** |

In every mode but `zigmon` the EFR32's BLE receiver and transmitter, the GFSK radio and the spectrum are off (the ESP32's
own BLE scan takes over; the Light remotes' EFR32 link says why it is not ready).

1. **Detection** (14.6, extended). In `zigbee_ncp` the gateway first sends the ASH reset at 115200 (no pin discovery):
   an RSTACK (`C1`, ASH version, reset code) with a good CRC is the NCP; `detail` carries "ASH v2, reset code 0x0B". In
   `thread_rcp` it first sends, at 460800, the Spinel `CMD_PROP_VALUE_GET(PROP_NCP_VERSION)` (`7E 81 02 02 <FCS> 7E`,
   HDLC-lite, FCS-16 little-endian, `7E 7D 11 13 F8` escaped): a `CMD_PROP_VALUE_IS` answer is the RCP and its version
   string goes into `detail`; its boot notice (`PROP_LAST_STATUS`, `STATUS_RESET_*`) counts too. Otherwise (and in
   `zigmon`, `zigbee_router`) the whole detection of 14.6 runs, plus a newline at 115200 (a text console that is not the
   bootloader's menu: a router's CLI) and the Spinel probe at 460800. A router says nothing of its own: when no other
   firmware answers, it is **assumed** running (`mode_state: "assumed"`). The mode's firmware runs: the chip runs
   (bridged or on its own); another one: held in reset, as before (`mode_state: "needs_image"`).
2. **The TCP bridge** (`zigbee_ncp`, `thread_rcp`). A raw socket (no framing, no Telnet): the bytes pass untouched both
   ways. One client at a time; a new allowed connection **takes over** (the one before is closed and what the EFR32 sent
   for it is dropped, never handed on). Clients are let in only by the module's **allow-list** (`bridge_allow`: IPv4
   addresses or networks /8../32, at most 8; **empty = nobody**, the default), and with `bridge_eth_only` only over
   Ethernet. TCP keepalive (10 s idle, 5 s × 3), `TCP_NODELAY`. What the EFR32 sends waits in a 64 KB ring (PSRAM) for the
   client; the client's bytes are read only as fast as the UART takes them (TCP's window holds it back); after an XOFF
   from the NCP nothing goes to it until XON or 1 s. A ring full nonetheless drops and counts (`overflow`). Default ports:
   6638 (the convention of SLZB OS and Zigbee2MQTT: `serial: {port: tcp://<gateway>:6638, adapter: ember}`) and 6639 for
   the RCP (ours; an OpenThread border router reaches it through a PTY: `socat -d pty,raw,echo=0,link=/tmp/ttyEFR32
   tcp:<gateway>:6639` and `otbr-agent ... 'spinel+hdlc+uart:///tmp/ttyEFR32?uart-baudrate=460800'`).
3. **Switching** installs the mode's image and checks it: the coordinator must answer ASH, the RCP Spinel, within 6 s of
   the restart; if not, ZIGMon radio (the kept or the built-in one) is written back and the mode becomes `zigmon` (`last`
   says so). A router image is taken on trust (detected afterwards). The image comes from: `builtin` (ZIGMon radio only),
   `github` (pinned in the signed `firmware.json`, below), `upload` (the page's upload, 14.5; its GBL kind must be the
   mode's: a Zigbee application for the Zigbee modes, a Thread one for the RCP, ZIGMon radio only for `zigmon`), or `none`
   (nothing written: the mode set, the chip looked at again). Every source that writes, and leaving `zigbee_ncp`,
   `zigbee_router` or `thread_rcp` in any case, needs `confirm: "REPLACE"`; the refusal carries the `warning` (leaving the
   coordinator stops its Zigbee network: its keys live in the NCP's flash).
4. **Third-party images.** The EmberZNet and OpenThread images are not ours and never built into the gateway firmware:
   the community builds of darkxst/silabs-firmware-builder (branch SiSDK, Simplicity SDK 2024.6.3) for the SLZB-06Mg26
   are **shipped with the release** in `esp32/dist/` beside the ZIGMon radio image, unchanged, with their licence note
   (`efr32-third-party-NOTICE.txt`): `slzb06Mg26_zigbee_ncp_8.0.3.0_sw_flow_115200.gbl` (EmberZNet 8.0.3 NCP, 115200,
   XON/XOFF), `slzb06Mg26_zigbee_router_8.0.3.0_115200.gbl` (EmberZNet 8.0.3 router),
   `slzb06Mg26_openthread_rcp_2.5.3.0_GitHub-1fceb225b_gsdk_2024.6.3_460800.gbl` (OpenThread RCP 2.5.3.0, 460800, no flow
   control). `efr32/third_party_images.json` lists them (the one list: mode, kind, version, size, SHA-256, source,
   licence); `firmware.json` (signed) carries them as **`radio_third_party`**:
   `[{"mode","kind","target","board","product","version","file","size","sha256","source","license","third_party":true}]`
   (`kind`: `zigbee_ncp`, `zigbee_router`, `openthread_rcp` - the mode's) - a key of its own, so `radio_builds` keeps one
   build per target and board (firmware 1.3.0 refuses two) and every older reader skips it. An entry without `url` is
   fetched from the folder of `firmware.json` (the same source, `<url>/<file>`); one may name its own https `url`
   instead. The gateway (under the switch "Updates from GitHub") checks the signature, takes the entry of its target,
   board and mode, fetches it (redirects followed, every certificate checked), streams it into PSRAM with its SHA-256, and
   installs it only when the size, the SHA-256, the GBL checks of 14.6 and the kind (the GBL application type: Zigbee for
   the NCP and the router, Thread for the RCP) all match. `tools/build-firmware.sh --check` refuses a release whose
   shipped image is not exactly its entry (size, SHA-256, the GBL checks, the kind) or lacks its licence note.
   **Variants** (firmware 1.3.0): an entry may carry `"variant"` (ZIGMon's own build of the mode from `efr32/manifests`:
   1-23 of `a-z 0-9 _ -`, the first a letter or digit; none or `""` is the standard build) and `"variant_label"` (its
   words, at most 31 characters; the variant itself when none). The release pins
   `slzb06Mg26_zigbee_router_64children_8.0.3.0_115200.gbl` as `{"mode":"zigbee_router","variant":"64children",
   "variant_label":"64 children","product":"EmberZNet router",...}` beside the standard router (6 end-device children).
   Several entries per mode, **at most one per mode and variant** (two for the same pair refuse the whole list, as an
   invalid variant name does); at most 8 per target and board are kept (`efr::MAX_THIRD_PARTY`; more are left out, more
   than 32 entries in all refuse the list); the standard entries come first. `tools/esp32_fw_dist.py` writes the
   `variants` of `efr32/third_party_images.json` into the list (its product without the " (<variant>)" the pin tool adds,
   no `url` when it is `esp32/dist`'s own) and its check refuses a variant's image that is missing or not as pinned.
   A switch names the variant (`mode_set` / `POST /radio-mode` `"variant"`); the gateway fetches exactly that pin (never
   another variant's) and records the variant with the image (NVS `img`: `mode|product|version|file|variant|label`).
5. **Module `efr32radio`**: NVS `mode`; settings `bridge_allow`, `bridge_eth_only`, `bridge_port` (1024-65535, 6638),
   `thread_port` (6639) - in the web UI, the CLI and ZIGMon's Configure. Web calls (`/api/m/efr32radio/x/`): `mode` (GET,
   below), `mode_set {mode, source, confirm, variant?}` (`variant`: which pin of the mode `github` installs, `""` or none
   the standard build; 400 for an invalid name, 409 when the signed release pins none of that mode and variant),
   `mode_check` (the pinned images looked at, every variant listed in `github.images`), `bridge_reset` (the RESET line
   pulsed; the bridge and its client stay, the ring dropped). CLI: `efr32radio mode [<mode> REPLACE]`, `efr32radio
   reset`, `efr32 reset`. `status` carries `mode`; core_efr32's states add `bridge` and `router`.
   (Firmware 1.3.0, additive) `mode` also carries `"chip":"EFR32MG26"`, `"bootloader"` (the Gecko bootloader's version, ""
   when not read) and `"image":{"product","version"?,"file"?,"variant","variant_label"?,"sha256"?,"build_known"}|null` - the image the last switch
   installed for the current mode (from the pin, or from `"name"`, the uploaded file's name, an optional field of `mode_set`
   with `"source":"upload"`; `variant` `""` for the standard build); each of `github.images` carries `"variant"` (and
   `"variant_label"` for a variant). The page offers the update of the installed build only (a 64-children router is never
   offered the standard one as its update), the mode's other builds listed apart;
   `bridge.client` has `"port"`, `bridge.stats` `"to_client_ago_ms"` / `"to_radio_ago_ms"` (how long ago bytes went each way).
   (Firmware 1.3.2) The record (NVS `img`, `"mode|product|version|file|variant|label|sha256"`; four or six fields from
   earlier firmware) is written only once a switch has begun: a pinned image by the GitHub job after its download and checks
   (its pin: version, file, variant, SHA-256), an upload after `switchMode` took it (its file's name and SHA-256), ZIGMon's
   image in `finish` (its variant and SHA-256) - never when a download or a check failed (1.3.1 wrote it when the switch was
   asked: a failed download left a record naming a build that never ran, and the running one's variant was lost). A record
   without its variant is matched against the pins: by its SHA-256 when it has one (only by it), else by its file's name, else
   by a pin's variant named in the file's name (`..._zigbee_router_64children_8.0.3.0_115200.gbl`), else the builder's name
   of a variant in it; what is found is saved. `build_known` false: the record names nothing (no variant, version, file or
   SHA-256) - the page marks no build Installed then and says "build not recorded".
   (Firmware 1.3.2, diagnostics) `mode` and `status` carry `"zigmon_pins":{"rx","tx","rts","cts","at"}` - the EFR32's UART
   pins ZIGMon radio last reported (found by discovery; NVS `zpins`/`zpat`), kept while another mode runs; in a third-party
   mode `mode` adds `"image_pins":{"rx","tx","source"}` (the image's, as its manifest names them: the builder's
   SLZB-06Mg26 manifests, USART0 TX PA05 RX PA06) and `"pins_hint"` when they do not fit ("the image sends on PA05, but this
   board's ESP32 listens on the EFR32's PA06 ...", TX and RX swapped said as such).
   (Firmware 1.3.2) **The UART layout.** On the SLZB-06Mg26U the board wires the ESP32's RX (GPIO 18) <- PA06, TX (GPIO 17)
   -> PA05, CTS (GPIO 15) <- PB00, RTS (GPIO 14) -> PB01 (the EFR32's USART0: TX PA06, RX PA05, CTS PB01, RTS PB00 - SMLIGHT's
   images, the Gecko bootloader). The community images (`slzb06Mg26_*`, built from the builder's manifests for the older
   SLZB-06Mg26: TX PA05, RX PA06, every mode and variant) are swapped for it: the gateway opens its UART the image's way -
   RX on GPIO 17, TX on GPIO 18, RTS and CTS left inputs (never driven) - for the mode's probes, the router's console and
   raw listen, the coordinator's and the RCP's bridges and the check after a switch; the bootloader (installs) and ZIGMon
   radio (and its discovery) keep the board's own. The pins change only while RESET is held (`efr::resetSteps`: BOOT, hold,
   the layout, wait, release); a probe for ZIGMon radio after a mode's image did not answer first checks that the ESP32's TX
   line floats (an image of the swapped layout drives it: nothing is driven there then). `mode` (GET /radio-mode) carries
   `"uart":{"tx","rx","swapped","image_swapped","layout"?}` - the GPIOs in use, whether swapped now, whether the mode's image
   wants it, in words ("image TX PA05 -> ESP GPIO 17, image RX PA06 <- ESP GPIO 18 (swapped for this board)"). The image's
   pins come from a table in the firmware (`efr::imagePins`; firmware.json's pins carry none yet).
   The `efr32radio.status` entity's attributes add `mode`, and for a router whose console answers `zigbee_network` (the
   state below) and `children`.
7. **The Zigbee router's console** (firmware 1.3.0, additive). The router image (darkxst/silabs-firmware-builder
   `src/zigbee_router`, USART0 115200 8N1, no flow control) has a CLI **without local echo** (`SL_CLI_LOCAL_ECHO 0`): an
   empty line gets no answer at all - not even the prompt, which the CLI prints only after a command ran - so the detection
   now asks a real command: after the reset it sends `"\r\nversion\r\n"` (twice, ~0.9 s and ~2.1 s after it) and takes
   `stack ver. [...]`, `No command found` or the prompt `> ` (never the Gecko bootloader's `BL > `) as the router: mode state
   `running`, `detail` "EmberZNet 8.0.3.0 GA build 413", the UART stays open. A router that does not answer stays `assumed`.
   The task then talks to it one command at a time (each answer cut to printable ASCII, at most 8 KB and a few seconds):
   `info`, `plugin stack-diagnostics child-table`, `plugin stack-diagnostics neighbor-table`, `plugin counters simple-print`
   (a refresh: asked by the page every 45 s, at most every 15 s), `plugin network-steering start 0` (join),
   `network leave`, `write 1 0x0003 0x0000 1 0x21 {0A00}` (Identify 10 s: the image blinks its LED). Web calls:
   - `GET router` → `{"running","console","busy","network":{"state":"joined"|"joined_no_parent"|"joining"|"no_network"|"leaving"|"unknown","eui64","node_id"?,"pan_id"?,"ext_pan_id"?,"channel"?,"parent_id"?,"parent_rssi"?,"tx_power"?,"stack"?,"node_type"?,"manufacturer"?}|null,"children":{"used","size","list":[{"eui64","node_id","type","name"?}]}?,"neighbors":{"used","size","list":[{"node_id","eui64","lqi","in_cost","out_cost","age","name"?}]}?,"counters":[{"name","value"}]?,"refreshed_at"?,"refreshed_ago"?,"last_action":{"action","ok","msg","at"}?,"console_last":{"line","answer","at"}?,"events":["what the image printed of its own"],"confirm_leave":"LEAVE"}`
   - `POST router_refresh`, `router_join`, `router_identify` `{}`; `router_leave {"confirm":"LEAVE"}`;
     `router_console {"line"}` (1-120 printable ASCII characters; its answer only in `console_last`, never in the log -
     it may hold keys) → 202 and the object above; 400 (no LEAVE, a bad line), 409 (not the router, its console silent, a
     request still running). "Restart router" is `bridge_reset` (the RESET line pulsed; the detection runs again).
   - `POST router_listen {"reset"?}` (the raw UART listen, 5 s, RESET pulsed first with `reset`) → `router.raw_last`
     `{"bytes","shown","reset","ms","hex","text","at","lines":{"efr_tx_before","efr_tx_after","reset_before","reset_after",
     "boot_after"},"hint"?}`. (Firmware 1.3.2, additive) The same listen also lets go of the ESP32's TX (the EFR32's RX),
     RTS and CTS (inputs, pull-up) and watches them: `"watch":{"esp_tx"|"esp_rts"|"esp_cts":{"gpio","name","before","after",
     "edges","decoded","bytes"}}` (levels as `lines`; `edges` the level changes sampled; on a line that changed, after a
     second reset the UART's RX is moved onto it for 1.5 s and `bytes` counts what it decodes at `"baud"`), and `"watch_hint"`
     ("Bytes on GPIO 17 (the ESP's TX line): the image's TX is swapped with its RX ..."). Afterwards the UART is opened again
     as before: TX, RX, RTS driven low, CTS an input, no pull left on the watched lines.
6. **ZIGMon's API** (signed, `hello` says `"radio_modes": true`):

| Method, path | Body / answer |
|---|---|
| `GET /zigmon/v1/radio-mode` | `{"available","module_on","mode","label","state","mode_state":"running"\|"assumed"\|"needs_image"\|"bootloader"\|"no_answer"\|"starting"\|"off","firmware","firmware_label","detail","note","radio_resets","zigmon_features","switch":{"to","from","phase","progress"}\|null,"last":{"ok","msg","at","restored"},"github":{"enabled","state","known","images":[pins],"error"?},"modes":[{"id","label","product","third_party","bridge","port"?,"baud"?,"flow"?,"image":"builtin"\|"pinned"\|"upload","warning"}],"bridge":{"listening","running","mode","port","port_zigbee","port_thread","allow","allow_count","eth_only","client":{"ip","since"}\|null,"stats":{"to_client","to_radio","overflow","no_client","flushed","accepted","handovers","refused","disconnects","xoffs","xoff_timeouts"},"ring":{"used","size","peak"},"last_refused":{"ip","why"}\|null,"error"?,"frames"?,"per_min"?,"log"?,"now"?},"upload":{...},"confirm_word":"REPLACE"}` (the last four from 1.3.6, below) |
| `POST /zigmon/v1/radio-mode` | `{"mode","source","confirm","variant"?}` (`hello` says `"radio_mode_variants": true` for `variant`) → 202 and the object above; 400 (an unknown mode or source, no REPLACE: `{"error","warning"}`), 409 (the module off, an install running) |
| `POST /zigmon/v1/radio-mode/reset` | `{}` → 202 |
| `POST /zigmon/v1/radio-mode/check` | `{}` → 202 (the pinned images looked at; follow `GET`) |
| `POST /zigmon/v1/radio-firmware/begin` with `"mode"` | (`hello` says `"radio_mode_images": true`) `{"mode":"zigbee_ncp"\|"zigbee_router"\|"thread_rcp","confirm":"REPLACE","size","sha256","version":"8.0.3.0","target"?,"board"?,"variant"?,"variant_label"?}` (`variant` when `hello` says `"radio_mode_variants": true`: which build it is, recorded as the mode's image) - a mode's image sent by ZIGMon (its repository's copy of a shipped image); the chunks, `abort` as in 14.7; `finish` checks the SHA-256, the GBL and the mode's kind (an image naming no application type is refused here) and switches as `mode_set` does (the same install, the same check afterwards). 400 without REPLACE, for `zigmon` or another version text. |

ZIGMon (Settings → Devices → ESP32 gateways) shows the mode on the gateway's card - for the coordinator and the RCP the
bridge's address with a copy button, the Zigbee2MQTT settings (or the border router's lines), the client and the counters
- and switches it from the card or from Configure → EFR32 radio (an administrator's, typed REPLACE; the warning when the
coordinator stops); "Reset radio"; "Allow ZIGMon's host" adds the address ZIGMon reaches the gateway from to the
allow-list. "Get latest from GitHub" (ZIGMon) also fetches the release's `radio_third_party` images (checked as above) into
its firmware repository - radio images of the SLZB-06Mg26U only, never offered as a ZIGMon radio update, kept as
`zgr-<target>-<mode>-<version>-<sha>.gbl` (and in the full backup's `esp_firmware`); the switch dialog then offers
"From ZIGMon's repository" (source `zigmon`), and ZIGMon sends the image to a gateway whose hello says
`radio_mode_images` (the begin above). (Variants) it keeps one image per mode, variant and board (a variant's stored
name is the same pattern: its SHA-256 tells the two apart; its entry says the variant), lists the variant beside the
product, and offers a gateway whose hello says `radio_mode_variants` a "Build" choice (`repo_variants`, and the pins'
variants for `github`), sending `variant` with the begin or `POST /radio-mode`; an earlier 1.3.0 test build without it
gets the standard builds only (a variant asked for it is refused before the gateway is asked).

**(1.3.6) What went over the bridge.** The pump reads what it passes without changing a byte (`efr::FrameScan`): the
frames between `0x7E` flags each way, byte stuffing undone, a `0x1A` (CANCEL) ending a frame unread; for the coordinator
(ASH) each frame by its control byte. `GET /radio-mode`'s `bridge` adds:

- `frames`: `{"kind":"ash"|"hdlc","from_radio":{...},"to_radio":{...}}` - `frames`, `cancelled`, and for ASH `data`,
  `ack`, `nak`, `rst`, `rstack`, `error`, `other` (since the mode started);
- `per_min`: `{"to_client":[60],"to_radio":[60]}` - bytes per minute, the oldest first, the last the current minute;
- `log`: the last 32 events, the newest last - `{"at","what":"connect"|"handover"|"leave"|"refused"|"reset"|
  "xoff_timeout"|"overflow","ip"?,"to_client"?,"to_radio"?,"why"?,"bytes"?}` (`leave`: what its session moved;
  `refused`: why; `overflow`: the bytes dropped, said once a session);
- `now`: the gateway's clock when they were copied (Unix s; the page counts "ago" from it, so a clock not yet set still
  reads right).

The pump copies them for the page at most once a second (and at once on a connect, a leave, a refusal, a reset), so the
bridge's own path stays as it was. The page shows "What went over the bridge": the hour both ways, the frames as tiles
(ASH: data each way, ACK, NAK, resets, errors, and the link's health - clean, NAKs over 2 % of the data, or the NCP's
errors), the log newest first. There is no console in these modes: the radio belongs to the bridge's client, and a
second talker would break its session.

### 14.9 The Zigbee router's network, for ZIGMon (firmware 1.3.8, ZIGMon 5.69, additive)

A gateway whose EFR32 runs the Zigbee router image (14.8) is a router on the house's mesh, as an SLZB-06 in router mode
is. ZIGMon reads it as one of its Zigbee gateways (Settings -> Zigbee -> Zigbee gateways, the gateway's address): its
hello says `"radio_router": true` and

    GET /zigmon/v1/radio-router      (signed, read only)

answers what the router page's `GET router` answers - `running`, `console` (false: its console is silent, assumed
running), `busy`, `network` {`state`, `eui64` (upper-case hex, as the console prints it), `node_id`, `pan_id`,
`ext_pan_id`, `channel`, `parent_id`, `parent_rssi`, `tx_power`, `stack`, `node_type`, `manufacturer`} or null,
`children` and `neighbors` {`used`, `size`, `list`}, `counters` [{`name`, `value`}], `refreshed_at`, `refreshed_ago` -
with `"ok": true`, and asks for a refresh, so the next read is fresh (at most every 15 s; more often, or while the
router is busy, the last read stands). Nothing but the router's read commands is sent to the radio. 404 on a board
without the second radio.

ZIGMon puts what it reads on the Zigbee device whose IEEE address is the router's EUI64 (whatever Zigbee2MQTT calls it):
its network, parent, children and neighbours as readings, and online while the gateway answers - the router image
publishes nothing over Zigbee that would say so. The gateway row's username and password are not used: ZIGMon asks
with the key the gateway was paired with.

### 14.10 ZIGMon radio 1.1.0 and the radio's submodules (firmware 1.5.0, ZIGMon 5.76, additive)

ZIGMon radio 1.1.0 receives the **Zigbee band** (IEEE 802.15.4) promiscuously, **follows extended BLE advertising** on the
1M, 2M and coded (long range) PHYs, measures **how busy** each channel is, and runs a **range test** between two gateways.
Everything is additive: a 1.0.x radio has none of the caps below, and the gateway asks for none of it then.

| Cap (INFO caps) | What it adds |
|---|---|
| 0x2000 ZB_RX (1.1.2; 0x0100 in 1.1.0 / 1.1.1) | request 0x38 ZB_RX, event 0xC6 ZB |
| 0x0200 OCCUPANCY | ENERGY's optional busy_dbm byte; EV_ENERGY then ends with n bytes of busy % (samples at or above it) |
| 0x0400 BLE_EXT | BLE_SCAN's optional ext byte, bit 0: follow AuxPtr chains (secondary 1M / 2M / coded); event 0xC7 ADV_EXT |
| 0x0800 BLE_CODED | ext bit 1: also listen on the coded PHY on the primary channels, every other dwell |
| 0x4000 RANGE (1.1.2; 0x1000 in 1.1.0 / 1.1.1) | request 0x39 RANGE, event 0xC8 RANGE |

| Request | Payload | Answer after the status |
|---|---|---|
| 0x38 ZB_RX | on, dwell_ms u16, n, channels[n] (11-26), [flags: bit 0 also frames whose FCS failed] | - |
| 0x39 RANGE | mode (0 off, 1 send probes, 2 answer, 3 listen), ch (11-26), count u16, interval_ms u16, id[4], peer[4] (0.0.0.0 any) | - |

| Event | Payload |
|---|---|
| 0xC6 ZB | ch, rssi i8, lqi, flags (bit 0 FCS good), time_us u32, n, the MPDU without its FCS (n ≤ 125) |
| 0xC7 ADV_EXT | ch (37-39), phys (primary << 4 \| secondary: 1 1M, 2 2M, 3 coded), rssi i8, props (bit 0 connectable, 1 scannable, 2 directed, 6 chain ended early, 7 data cut), addr_type (0xFF anonymous), mac[6], adi u16 (0xFFFF none), tx_power i8 (127 none), n, AdvData[n ≤ 229] |
| 0xC8 RANGE | kind (1 probe heard, 2 answer heard, 3 probe sent, 4 run ended), n u16, rssi i8, lqi, rssi_far i8, lqi_far (127/0 none), id[4], tx_ddbm_far i16 (0x7FFF none) |

802.15.4 receive shares the radio with BLE and GFSK receive in slices, as those share it with each other; nothing is ever
acknowledged or sent on a Zigbee network. The range test's frames use PAN **0x5A47** and the magic "ZMRT", which no Zigbee
network takes. INFO grows a second extension after the first: ext2 (2), u32 rx_zb, zb_fcs_bad, rx_ext, ext_partial,
aux_scheduled, aux_missed, rt_sent, and u8 ble_phy. New steps: 16 RAIL_IEEE802154_Init, 17 RAIL_IEEE802154_Deinit,
18 RAIL_BLE_ConfigPhyCoded / ConfigPhy2MbpsViterbi, 19 RAIL_ScheduleRx.

**ZIGMon radio 1.1.1** (gateway firmware 1.5.1) says what ended its run before: INFO grows a third extension after the
second - `ext3` (3), `crash_kind` (0 none, 1 hard fault, 2 memory fault, 3 bus fault, 4 usage fault, 5 secure fault,
6 the watchdog), u32 `pc`, `lr`, `cfsr`, `hfsr`, `addr` (MMFAR or BFAR when valid), `crumb`, `count` - and BOOT carries the
same 29 bytes after its pins. The record lives in the EFR32's backup RAM (BURAM, retained over every reset, left alone by
the Gecko bootloader). A fault handler fills it with the stacked PC and LR and resets; a watchdog of 1 s, fed by the main
loop, warns at 0.75 s - before the gateway gives up on a radio after 3 unanswered requests - and its warning interrupt
writes where the loop was stuck. The crumb says what the main loop was doing: `0x01xx` handling request `xx`, `0x0001`
the UART, `0x0002` taking received packets, `0x0010`-`0x0015` advertising, GFSK TX, an energy sweep, the range test, an
extended advertisement, the receive schedule, `0x0020` starting. The gateway writes it to its log once per crash ("ZIGMon
radio 1.1.1 restarted after a bus fault at pc 0x... while handling SET_RADIO"), its reset cause with every "is up", the
request it gave up on, and a RAIL step that failed; the EFR32 radio page shows it as *Last crash*.

**A request's type is below 0x40** (ZIGMon radio 1.1.2, gateway firmware 1.5.2), so its answer (type | 0x80) is never
read as an event (0xC0 and up). 1.1.0 and 1.1.1 had ZB_RX at 0x40 and RANGE at 0x41: their answers came back as 0xC0
(BOOT) and 0xC1 (ADV), the gateway took them for events, called the request unanswered and reset the radio - over and over
(the radio itself never crashed: its reset cause was the gateway's pin). From 1.1.2 they are 0x38 and 0x39 under the new
caps 0x2000 and 0x4000; 0x0100 and 0x1000 are retired, so a 1.5.0 / 1.5.1 gateway never sends 0x40 / 0x41 to a newer radio,
and a 1.5.2 gateway asks a 1.1.0 / 1.1.1 radio for neither. The radio answers no request at 0x40 or above.

**EV_BUSY** (0xC9, ZIGMon radio 1.1.1): a sweep with a busy threshold over more than 82 bins (the gateway's whole-band
spectrum, 84) does not fit one frame with its busy % (3 + 3 x 84 > 250); 1.1.0 dropped such a sweep whole, so the
spectrum and the Interference guard got nothing. Now its EV_ENERGY carries the bins alone and EV_BUSY follows right after:
u8 start, u8 step, u8 n, n x u8 busy %.

**The log in the web UI** (gateway firmware 1.5.1): `GET /api/log?since=N` answers `{"lines":[...],"first":F,"next":X}` -
the lines written since line N (every line has a number, counting from the gateway's start; at most 300). The System page
fetches the new lines every 3 s and keeps up to 3000 in the browser (localStorage, per gateway); the gateway keeps only
its ring (256 lines with PSRAM, 64 without). A line keeps up to 224 characters with PSRAM (was 120), 120 without.

**Submodules.** A module may name a parent (`"parent": "efr32radio"` in `GET /api/modules` and in a module's own JSON, with
`parent_name`, `parent_on`); it can be switched on only while its parent is on (else **409**), and the web UI lists it
under its parent. Each asks the radio for what it needs; the radio merges them. All are **off by default**:

| Module | What it does | Entities (ZIGMon) |
|---|---|---|
| `zbmon` Zigbee monitor | the house's Zigbee channel, frame headers only (never a payload, never a key): the devices heard (by short and IEEE address, learned or named), traffic per minute, air time, the permit-join beacon, a PAN-ID conflict, a device it does not know, a traffic storm; a capture for Wireshark (PCAP, 802.15.4 with FCS) | `zbmon.devices`, `zbmon.traffic`, `zbmon.permit_join`, `zbmon.alert` |
| `rfguard` Interference guard | the channels' noise against a learned baseline and how busy they are: interference on the Zigbee channel, jamming over the whole band, a quieter channel | `rfguard.interference`, `rfguard.jamming`, `rfguard.noise`, `rfguard.busy` |
| `gpower` Green Power | battery-free Zigbee Green Power switches (Hue Tap, Friends of Hue): commissioning, the key (AES-CCM*), their buttons as events | `gpower.<srcid>` |
| `blelr` BLE long range | extended and coded-PHY advertisers the ESP32 does not hear, into the BLE scan | `blelr.advertisers` |
| `radiohist` Radio history | noise, busy % and frames per channel over 24 h and 7 d, heat maps, CSV | 4 sensors |
| `rangetest` Range test | probes between two gateways: loss, RSSI and LQI both ways | - |

ZIGMon raises the alerts `zigbee_new_device`, `zigbee_storm`, `zigbee_permit_join`, `zigbee_pan_conflict`, `jamming` and
`interference` from these (Settings -> Alerts, "radio alerts", on by default; off clears none it raised). A Green Power
device's key is a secret: sealed in a backup, shown as its last 2 hex digits, cleared from the page once sent.

## 15. When the gateway's address changes (ZIGMon 5.62, additive)

ZIGMon pins a gateway by its **identity**: the certificate fingerprint pinned at pairing, the gateway id and the device
key. An address is never trusted alone. A new address is taken only after ZIGMon has connected there and:

1. the TLS certificate's SHA-256 equals the pinned one, and
2. a signed `GET /zigmon/v1/hello` comes back signed with the device key (`X-Gw-Sig`) and says the same `id`.

Then the address is kept, the gateway is asked there at once, and ZIGMon logs an event "ESP32 gateway <name>: address
changed from A to B (checked: same certificate and key)". A refusal changes nothing and says why:

- another certificate there, our key not taken (or not answered under it): "a different device answers there";
- another certificate there, but a signed hello under it answers with our key and the gateway's id: the gateway made a
  new certificate - pair it again to trust it (an address change never moves the pin);
- the pinned certificate, but the answer not signed with the key, ZIGMon's signature refused (401), or another `id`.

There are three ways to a new address; all end in the same check.

### 15.1 By hand

Settings → Devices → ESP32 gateways → a gateway → **Change address…**: an IP or a host name (`*.local` too, where
ZIGMon's machine resolves mDNS names) and the port. `POST /api/esp` `{"action":"address","id","address","port"?}`,
an administrator's (the same lock as every `/api/esp` action), at most 6 tries a minute per gateway. This always works:
it needs nothing of the network beyond ZIGMon → gateway on the gateway's port.

### 15.2 ZIGMon finds it again by itself (on by default per gateway: `{"action":"refind","id","on":bool}`)

When a gateway has been unreachable (a network error, not a certificate) for 2 minutes, at most every 5 minutes ZIGMon
asks, as a "legacy unicast" mDNS query (from a port of its own, so the answers come straight back) to 224.0.0.251:5353:

1. `A <hostname>.local` - `hello` carries `"hostname"` (additive; ZIGMon keeps it at pairing and after each hello);
   the candidate is that address at the gateway's present port; then the system's resolver for the same name;
2. `PTR _zigmon-gw._tcp.local` - the gateway announces `_zigmon-gw._tcp` on its HTTPS port with TXT `id=<gateway
   id>`, `v`, `fw` (section 8, since 1.0.0): the instance whose `id` is the gateway's, at its SRV target's address
   and SRV port.

Every candidate goes through the check above; a different device that answers to the gateway's name or id is
refused and said as a security event. mDNS reaches **one network segment only** (one L2 broadcast domain): across
VLANs it needs an mDNS reflector (Avahi's `enable-reflector`, a router's "mDNS repeater"), else 15.1 or 15.3.

### 15.3 The gateway tells ZIGMon (opt-in on the gateway, firmware 1.3.0, off by default)

The gateway otherwise **never opens a connection to ZIGMon**: ZIGMon always asks it (HTTPS to the gateway, the long poll
included), so a gateway in a VLAN of its own needs no rule towards ZIGMon. With **"Tell ZIGMon when my address
changes"** switched on and **ZIGMon's address** set (the gateway's ZIGMon page, an admin session + CSRF:
`POST /api/zigmon/announce {"on":bool,"url":"https://..."}`, `POST /api/zigmon/announce/now`; the address suggested is
where the last correctly signed ZIGMon request came from), the gateway sends a notice on boot and whenever its address
changes (Wi-Fi or Ethernet, a DHCP renewal with another address). That needs the gateway to reach ZIGMon (HTTPS, 443
unless ZIGMon's address says otherwise): between VLANs an extra firewall rule. `hello` then carries `"announce": true`.

- **When**: an address that has stayed 5 s and that ZIGMon has not confirmed yet; one try at a time, at most one a
  minute; after a failure 60, 120, 240, 480, then 600 s; after 8 failures for one address it waits for the next change
  (or *Send now*).
- **Where**: `POST <ZIGMon's address>/index.php?api=esp-announce` (an address without a path gets this path; one ending
  in `index.php` gets `?api=esp-announce`; another path is taken as it is). HTTP/1.0, `Connection: close`. ZIGMon's
  certificate is not checked (it is often self-signed): the notice carries nothing secret and is signed, ZIGMon's
  answer is signed back, and ZIGMon checks the gateway before it takes the address.
- **The notice**: the body (plain ASCII, at most 2 KB)
  `{"v":1,"id","ip":"a.b.c.d","port":443,"hostname","net":"wifi"|"eth","fw","boot","why":"boot"|"changed"}`; the
  headers `X-Gw-Id` (12 hex), `X-Gw-Ts` (Unix s; `0` while the gateway's clock is not set), `X-Gw-Nonce` (32 hex) and

  ```
  X-Gw-Sig = hex(HMAC-SHA256(device key, "zigmon-gw-announce-v1\n" + id + "\n" + ts + "\n" + nonce + "\n" + hex(SHA256(body))))
  ```

- **ZIGMon** (`/api/esp/announce` behind the relay; no sign-in, no API token: the signature is the authority) answers
  **404** while no gateway says `"announce": true`; **400** for a malformed notice; **403** for a gateway that is not
  paired, switched off or does not announce; **401** for a wrong signature (a security event), a time more than 5
  minutes off (when it is set) or a nonce seen before; **429** `{"retry_in"}` for a second notice of a gateway within
  30 s or more than 30 notices a minute in all. Otherwise **202** `{"ok":true,"result":"checking","sig"}` - the check
  of section 15 runs (a refusal is an event; the address stays) - or **200** with `"result":"same"` when the gateway is
  online at that address already, where

  ```
  sig = hex(HMAC-SHA256(device key, "zigmon-announce-resp\n" + nonce + "\n" + result))
  ```

  The gateway counts a notice as delivered only when that signature checks.

If ZIGMon's own address changes, nothing breaks beyond today: ZIGMon asks the gateway as before; set ZIGMon's new
address on the gateway's ZIGMon page for the notices.

**Vector** (device key `000102…1f`, id `a1b2c3d4e5f6`, ts `1764340000`, nonce `00112233445566778899aabbccddeeff`):
the body `{"v":1,"id":"a1b2c3d4e5f6","ip":"192.168.1.41","port":443,"hostname":"zigmon-gw-d4e5f6","net":"wifi","fw":"1.3.0","boot":"9f3a01c2","why":"changed"}`
(SHA-256 `73f493f28221862099d2fbab3f8361c18a6cca177da9b9d80a43ce8d0281f20d`) →
`X-Gw-Sig = a1b50f7c399962499fcbffcbb2c941f85733c0c79816788dc68be2e5d9b58219`; the answer with result `checking` →
`sig = 307be0deda1510b4e2711329096c65a66385f8f7281d3169801688052ca7ebf3`.

### 15.4 Every connection, its direction and its port

| From → to | Port | When |
|---|---|---|
| ZIGMon → gateway | TCP 443 (HTTPS) | always (required): every request and the long poll |
| browser → gateway | TCP 443, 80 | the gateway's web UI (80 only redirects; it can be switched off) |
| gateway → DNS server | UDP/TCP 53 | names (NTP servers, GitHub, ZIGMon's address by name) |
| gateway → NTP server | UDP 123 | optional: ZIGMon's signed timestamp sets the clock where there is no NTP |
| gateway → raw.githubusercontent.com | TCP 443 | only with *Updates from GitHub* on |
| gateway → ZIGMon | TCP 443 (or the port of ZIGMon's address) | only with *Tell ZIGMon when my address changes* on (15.3) |
| mDNS, both ways | UDP 5353 multicast | the local segment: `<hostname>.local` and `_zigmon-gw._tcp`; ZIGMon's re-finding (15.2) |

## 16. GPIO, I2C sensors, 1-Wire, local rules; Wi-Fi networks, recovery (firmware 1.3.0, ZIGMon 5.62, additive)

Nothing in 1-13 changes. A ZIGMon before 5.62 shows the new modules' entities by their types (switch,
binary_sensor, light, number, sensor) and skips the new event kinds.

### 16.1 The modules

Four modules, each **off by default** and switched at once (no `reboot`), `enabled` first in its section;
each keeps its switch in its settings as `ir` does (11.6.1), and describes itself with a `description`.

| Module | Section fields (GET/POST /config) | Entities |
|---|---|---|
| `gpio` | `enabled`, `items` (objects, at most 16 / 12 on a small-PSRAM board) | `gpio.<id>` |
| `i2c` | `enabled`, `sda`, `scl` (-1..48), `khz` (select `100` / `400`), `devices` (objects, at most 12 / 8) | `i2c.<id>` |
| `onewire` | `enabled`, `pin` (-1..48), `interval_s` (5-3600), `sensors` (objects, at most 12 / 8) | `onewire.<id>` |
| `localrules` | `enabled`, `allow_locks` (bool, default false), `offline_s` (30-3600, default 180), `rules` (objects, at most 24 / 16) | `localrules.<id>` |

Every item has a read-only `id` (a new item has none: it is made from the name). Item fields:

- **gpio** `items`: `name`, `kind` (`output` | `input` | `button` | `pwm` | `adc` | `counter`), `gpio` (0-48; named
  so, not `pin`, because ZIGMon keeps item fields named like a secret out of its pages), `active_low`,
  `power_on` (`off` | `on` | `last`), `pulse_ms` (0 or 50-3600000), `pull` (`up` | `down` | `none`), `invert`,
  `debounce_ms` (0-1000), `device_class` (`""` | `door` | `window` | `motion` | `moisture` | `smoke`), `long_ms`
  (300-10000), `double_ms` (0-1500), `pwm_as` (`light` | `fan`), `freq_hz` (100-40000), `min_pct`, `scale`,
  `offset`, `unit`, `decimals` (0-4), `interval_s`, `per_unit`, `rate_unit`, `rate_scale`, `edge` (`falling` |
  `rising`).
- **i2c** `devices`: `name`, `kind` (`bme280` `bmp280` `bme680` `sht3x` `sht4x` `aht20` `bh1750` `veml7700` `scd4x`
  `sgp40` `ina219` `ina226`), `address` (text, `0x76`), `interval_s`, `t_offset`, `h_offset`, `p_offset`, `factor`,
  `shunt_mohm`, `max_a`.
- **onewire** `sensors`: `name`, `rom` (`28-0000a1b2c3d4`, or 16 hex digits with a valid CRC), `resolution`
  (select `9`-`12`), `offset`.
- **localrules** `rules`: `name`, `enabled`, `trigger` (`press` | `state` | `above` | `below` | `time` | `offline`),
  `source` (an entity), `match` (`any` | `single` | `double` | `long` | `on` | `off`), `attr` (a STATE attr, "" =
  the value), `threshold`, `hysteresis`, `at` (`HH:MM` local), `days` (`daily` | `weekdays` | `weekend` |
  `mon,tue,...`), `offline_min` (1-1440), `action` (`on` `off` `toggle` `press` `night` `full` `lock` `unlock` `open`
  `led`), `target` (an entity), `arg` (the LED: `identify` | `off` | `status` | a colour), `when` (`always` |
  `offline`), `cooldown_s` (0-65535), and read-only `count`, `fired_at`. A lock action does nothing while
  `allow_locks` is false.

### 16.2 `when`: an item field for some kinds only (additive to 11.5.3)

An item field may carry `"when": {"kind": ["output", "pwm"]}`: it applies to an item whose `kind` (the item
field of that key) is one of those; an editor shows it only then. A reader that does not know `when` shows the
field always - the gateway ignores what does not apply. An objects field may have up to 32 item fields
(ZIGMon 5.62 keeps 32; 5.61 kept 16).

### 16.3 Entities and events

| Entity | Type | Actions | STATE |
|---|---|---|---|
| gpio `output` | `switch` | on, off, toggle | `value` "on"/"off"; attrs `pin`, `pulse_ms` |
| gpio `input` | `binary_sensor` (ENTITY `device_class`) | - | `value` bool; attrs `last_change` |
| gpio `button` | `binary_sensor` (`device_class` "button") | - | `value` pressed; attrs `press` (the last: single/double/long), `presses`, `last_press` |
| gpio `pwm` light | `light` (features onoff, brightness, brightness_step; `assumed` false) | on, off, toggle, set, step | as 11.9.4: `value` "on"/"off", attrs `brightness` |
| gpio `pwm` fan | `number` (0-100 %, step 1) | set | `value` the level |
| gpio `adc` | `sensor` (`unit`) | - | `value`; attrs `mv` |
| gpio `counter` | `sensor` (`unit`, `value_attr` "total") | - | `value` = attrs `total`; attrs `rate`, `pulses` |
| i2c | `sensor` (`unit`, `value_attr` = the main quantity, `kind`, `chip`, `address`) | - | `value` = that attr; attrs `temperature`, `humidity`, `pressure` (hPa), `illuminance`, `co2`, `voc_raw`, `voltage`, `current`, `power`, `gas` (kΩ) as measured, `last_seen`; `available` false after three failed reads |
| onewire | `sensor` (`unit` °C, `value_attr` "temperature", `rom`) | - | `value` = attrs `temperature`; `last_seen` |
| localrules | `switch` (on = the rule enabled) | on, off, toggle, run | attrs `count`, `fired_at`, `last_ok`, `trigger` |

Events (beside the entities' own `state`):

```json
{"seq":51,"what":"gpio_received","module":"gpio","at":1795900000,
 "code":{"protocol":"button","value":"double","name":"Doorbell double"},"sensor":"gpio.doorbell","press":"double"}
{"seq":52,"what":"localrule_fired","module":"localrules","at":1795900001,
 "rule":"bell_pump","name":"Bell toggles the pump","ok":true,"msg":"toggle gpio.relay","count":3}
```

`gpio_received` is a received code as 11.5.4: ZIGMon makes it a press of the module's receiver
(`esp:<gw>:gpio.received`, named "<gateway> GPIO buttons"), the word `code.name`. ZIGMon 5.62 writes
`localrule_fired` into its events.

### 16.4 `value_attr` (additive)

A `sensor` ENTITY may carry `"value_attr": "<attr>"`: its STATE `value` is that attr's. ZIGMon records it once,
as that attr (its history: `total`, `co2`, `temperature`), not a second time as a nameless "state". ZIGMon 5.62
also calls a sensor's plain value "Value". (Before, only a value equal to `temperature` was recognised.)

### 16.5 Local events (the firmware's, `core_localevents.h`)

The GPIO module publishes into the firmware's local events (1.3.0, `localevents::publish`) like the board button
and the BLE buttons do: a button's press as `K_PRESS` with the words `press`, `double_press`, `long_press`, an
input's change as `K_BINARY` `on` / `off`, the entity id with them (`gpio.doorbell`). The local rules subscribe;
their subscriber only copies each event into a ring of their own (16) and acts on it from their loop, never
inside another module's publish. In the rules a press is `single` (`press`), `double`, `triple`, `long`
(`long_press`, `hold_press`). Nothing of it is on the wire.

### 16.6 The fallback Wi-Fi networks: section `wifinets`

`main_priority` (1-5), `net2_ssid` … `net5_ssid` (text, 32), `net2_password` … `net5_password` (secret, 8-63; write
only: GET says `secret_set` and the last two characters), `net2_priority` … `net5_priority` (1-5), `switch_back`
(bool), `switch_back_min` (1-1440). Network 1 is section `wifi`'s. A fallback takes DHCP. The web UI:
`GET/POST /api/wifi/nets` (the same keys under `settings`, and `networks`: `[{n, ssid, priority, password (masked),
main, current, joining, fails, retry_in}]`). hello: `"wifinets": true`.

### 16.7 Restarts and recovery: section `recovery`, safe mode

(Not the module `health` of 11.10, the chip's temperature: the section has its own id.)

`weekly_reboot` (bool, default false), `reboot_days` (`daily` | `weekdays` | `weekend` | `sun,mon,...`), `reboot_at`
(`HH:MM`), `watchdog` (`off` | `network` | `zigmon`, default off), `watchdog_min` (5-1440). The watchdog's wait doubles
after each watchdog restart in a row (up to 24 h) and starts again once the network / ZIGMon is back. **Safe mode**:
three starts in a row that each ended by a crash (panic, interrupt or task watchdog, brown-out) within 60 s →
the next start runs no module (`describe` lists every module off, a module's settings answer 409 "safe mode").
hello carries `"safe_mode": true` then; the web UI: `GET/POST /api/recovery` (`{settings, safe_mode, safe_reason,
last_reset, early_crashes, watchdog_streak, watchdog_missing_s, watchdog_wait_s}`), `POST /api/recovery/leave-safe`
(the count cleared, a restart). hello: `"recovery": true`.

## 17. The configuration backup (firmware 1.3, ZIGMon 5.62, additive)

### 17.1 The file

```json
{"zgw_backup":1,
 "gateway":{"id":"a1b2c3d4e5f6","name":"Hall gateway","fw":"1.3.0","board":"generic","chip":"esp32s3"},
 "created":1795900000,"config_hash":"<64 hex>","secrets":true,"secret_entries":6,
 "sections":[{"id":"zgw","title":"Network, names, time and the admin password",
              "entries":[{"k":"w_ssid","t":"str","v":"HomeNet"},{"k":"w_ip","t":"blob","v":"wKgBMg=="}]},
             {"id":"m_gpio","title":"GPIO","module":"gpio","pins":[{"pin":15,"role":"Garden pump"}],
              "entries":[{"k":"on","t":"u8","v":1},{"k":"i0","t":"blob","v":"AXQ..."}]}],
 "sealed":{"cipher":"aes-256-gcm","kdf":"pbkdf2-sha256","rounds":100000,
           "salt":"<b64 16>","iv":"<b64 12>","tag":"<b64 16>","data":"<b64>"}}
```

- A **section** is an NVS namespace: `zgw` (network, names, time, the board settings, the admin password),
  `zgw_wifi` (the fallback networks), `zgw_health`, `zgw_gh` (updates from GitHub), and each module's `m_<id>`.
  Never in it: `zgw_ota` (the update state), the TLS certificate and key (`tls_cert`, `tls_key`), the boot
  record of health.
- An **entry**: `k` the key, `t` its type (`u8` `i8` `u16` `i16` `u32` `i32` `u64` `i64` - 64-bit ones as decimal
  text - `str`, `blob` - Base64), `v` its value: exactly what the gateway reads at a start.
- **Secrets** (`w_pass`, `pw_salt`, `pw_dk`, `pw_rounds`, `z_key`, `z_name` of `zgw`; `p2`-`p5` of `zgw_wifi`;
  `l0`-`l7` of `m_yeelock`, the locks with their sign keys; `l0`-`l9` of `m_tuyalock`, the Tuya locks with their
  local_key and device id) are never in `sections`: with `secrets` true they are
  in `sealed.data`, a JSON array `[{"ns","k","t","v"}]` sealed with AES-256-GCM, the key PBKDF2-HMAC-SHA256
  (`rounds`, `salt`) of the passphrase, the additional data `zgw-backup-1|<gateway.id>|<created>`.
- `pins` of a module's section: the GPIOs its settings use (number fields of -1/0..48 and each item's GPIO), for
  the preview's check against another board.
- `config_hash`: SHA-256 over every entry but the run-time state (a meter's total, a switch's assumed state, a
  rule's count, a lock's last state and address), secrets included - the change detection; it never shows a value.

### 17.2 The API (signed, as 5; the web UI's under `/api/backup/...` with session and CSRF)

| Method, path | Body / answer |
|---|---|
| `GET /zigmon/v1/backup/info` | `{"config_hash","entries","module_entries","upload_cap","format":1}`; `module_entries` 0 = it came back empty |
| `POST /zigmon/v1/backup/export` | `{"secrets":bool,"key":"<64 hex>"}` (or `"passphrase"`, 8-64) → the file |
| `POST /zigmon/v1/backup/chunk?offset=N` | raw bytes (≤ 16 KB, in order; offset 0 starts again) → `{"ok","received"}`, 409 `{"expect"}` |
| `POST /zigmon/v1/backup/preview` | `{"key"?\|"passphrase"?}` → `{"source":{id,name,fw,board,created},"same_gateway","board","same_board","secrets":"none"\|"locked"\|"open"\|"wrong","sections":[{id,title,module,here,entries,secrets,diff:{same,changed,new,gone},changes,pins:[{pin,role,problem?}],flagged}]}`; the pairing as a section `{"id":"zigmon","pairing":true}` |
| `POST /zigmon/v1/backup/apply` | `{"sections":[ids],"key"?,"confirm":"restore"}` → `{"ok","written","removed","failed","reboot":true}`; it restarts about 2 s later |
| `POST /zigmon/v1/backup/clear` | `{}`: the upload forgotten |

hello: `"backup": 1`. A restore writes the chosen sections' entries; a module's own keys the backup has not are
removed (its secrets only when the backup's are open); `zgw` is only written to. A section whose pins this board
does not have is flagged; applied all the same, its module refuses those pins when it starts and stays off with
the reason, so nothing is driven. The export and the KDF run outside the gateway lock (seconds).

### 17.3 ZIGMon (5.62)

- **Device backups** lists each paired gateway of firmware 1.3 beside the Shelly boxes (`kind` "esp32", the device
  key `esp:<gateway id>`), backed up with `secrets: true` and the gateway's **backup key**:
  HMAC-SHA256(the installation's key, `"zgw-backup|<gateway id>"`), the installation's key 32 random bytes in
  ZIGMon's database (`meta espbk:key`) - so ZIGMon's own full backup carries both the files and the key.
- Status: `never`, `same`, `differs` (its `config_hash` against the newest backup's), `empty` (came back with no
  module settings and a backup is kept: a notice offers it; with *Restore by itself* on, it is restored at once).
- Restore: the file in chunks, the preview with the key, then every section the gateway knows except the pairing.
- **Replace gateway** (`POST /api/shellybackup {"action":"esp_replace","id":<backup>,"to":<new gateway id>,
  "confirm":"replace"}`): the backup restored onto the new gateway, which then takes the old one's place - its row
  gets `devices_of: <old id>`, so its devices keep the ids `esp:<old>:<entity>` (history, rules, scenes, deck keys);
  the old row is removed (its devices are not), the backups move to the new key.
- Download: without a passphrase the file without `sealed`; with one, the secrets opened with the gateway's key and
  sealed again with the passphrase (the gateway's own page restores it). Every action is an administrator's
  (`/api/shellybackup`, as the Shelly backups); a secret is never in the log, an event or an answer.

## 18. The Wi-Fi mode and the Wi-Fi sniffer (firmware 1.3.0, ZIGMon 5.62, additive)

Nothing in sections 1-17 changes; everything here is additive.

### 18.1 The Wi-Fi mode

`off` | `client` | `sniffer` (`core_wifimode.h`). One setting with the network priority (13), not a second one:
**off** is the priority `eth_only` (the radio stopped and its driver de-initialised); **client** is the station
(`wifi` / `eth_first`; choosing it from `off` sets `eth_first`); **sniffer** is a flag stored beside the priority.

- **Safety rules.** `off` is refused (409, with why) unless Ethernet has an address now; like every priority change
  it goes through the safe apply (10.4: back after 60 s unless the gateway has an address). `sniffer` needs Ethernet
  carrying the network (the radio then hops the channels) or the station connected (it then listens on the
  station's channel only, "same channel"); with `eth_first` and the cable pulled, Wi-Fi joins as the fallback and
  the sniffer pauses. The serial CLI's `wifi mode client` always switches Wi-Fi back on.
- **Where.** Remote configuration (10.3): section `wifi` gains `mode` (select `client|off|sniffer`); a refused mode
  answers 400 with `errors.mode`. The web UI: `GET /api/wifi` adds `mode` and `wifi_mode` {`mode`, `radio`
  (`off|client|sniffer|sniffer_same|sniffer_wait`), `off_ok`, `off_why`, `sniffer_ok`, `sniffer_why`,
  `sniffer_kind` (`hop|same`), `eth_up`, `eth_available`}; `POST /api/wifi {"mode": ...}` alone changes it.
  `GET /api/net`'s `status` adds `wifi_mode` and `radio`. CLI: `wifi mode [off|client|sniffer]`.
- **BLE.** With Wi-Fi off the BLE scanner may use the whole radio ("Full radio time on Ethernet", 11.10); while the
  sniffer listens it keeps the coexistence share (40 %).

### 18.2 The module `wifisniff`

Its switch is the Wi-Fi mode `sniffer` (switching the module on is `wifi mode sniffer`, by the rules above). The
radio in promiscuous mode with management, control and data frames; channel hopping (all channels of the region -
1-11, 1-13 or 1-14 from the driver's country, or set - a list, or one fixed channel; 250 ms each by default).
**Never kept:** a payload. The callback copies a management frame up to 512 bytes, a control frame, and of a data
frame its 802.11 header plus the 8-byte LLC/SNAP (to recognise EAPOL); the pcap keeps data frames' headers only (an
EAPOL frame too). Tables in PSRAM, per board: 64 access points and 128 stations on the SLZB-06Mg26U (192 / 384 with
8 MB PSRAM, 32 / 48 without PSRAM); the entry heard longest ago makes room.

- **Settings** (web UI, CLI `wifisniff`, Configure): `enabled`, `hop` (`all|list|fixed`), `channels`,
  `fixed_channel`, `dwell_ms` (100-2000), `region` (`auto|11|13|14`), `data_headers`, `watch_ssids` (up to 16 (1.3.0; 4 before),
  comma-separated; empty: the gateway's own SSID), `trusted_bssids` (up to 16; empty: those heard in the first 10
  minutes are learned), `watch_channels`, `deauth_threshold` (frames per 10 s from one transmitter, default 30),
  `beacon_threshold` (new BSSIDs per 10 s, 30), `probe_threshold` (probe requests per 10 s from one address, 60),
  `alert_hold` (s, 300), `alerts_zigmon` (default on), `eapol_alerts`, `share_macs` (default **off**),
  `show_probes`, `pcap`, `presence`, `tracked` (type `objects`: `name`, `mac`, `away` in minutes 1-120, `id`).
- **Web calls** `/api/m/wifisniff/x/`: `status`, `aps`, `clients`, `channels`, `alerts`, `trust {bssid, trusted}`,
  `clear`. A `clients` row carries `ch` (the channel it was last heard on; additive) for the tracked-devices picker.
  A settings save NVS refuses answers 400 (`the settings could not be stored ...`) and changes nothing. **The pcap**: `POST /api/dl {"what":"wifipcap","password":...}` (10.6: the admin password again, a
  one-time link) - libpcap 2.4, link type 127 (radiotap: flags, channel, dBm signal and noise).

### 18.3 Entities

While the sniffer is on (each ENTITY `"category": "diagnostic"`): `wifisniff.aps` (access points heard; attrs
`hidden`, `open`, `wpa3`), `wifisniff.stations` (stations heard; attr `randomised` - and `macs`, `probes`
(comma-separated) **only with `share_macs`**), `wifisniff.busiest` and `wifisniff.quietest` (a channel; attr `util`
%; quietest = the least overlapped load among 1 / 6 / 11 / 13, the channel for a new network),
`wifisniff.own_util` (%, attr `channel`: the channel of the gateway's own access point), `wifisniff.alerts`
(warn/crit alerts since boot; attrs `last_kind`, `last_text`, `last_at`). With `presence`: one `binary_sensor` per
tracked device, `wifisniff.<id>`, `device_class: "presence"`, `tag: "wifi:AA:BB:CC:DD:EE:FF"`, attrs `rssi`,
`last_seen` - here while heard within its minutes (a fixed device: phones randomise their address).

### 18.4 Security events

A gateway event (10.4.11, 11.5): `{"seq", "what": "wifi_alert", "at", "kind", "level", "channel", "mac"?, "target"?,
"count", "ssid"?, "text"}`, at most 370 bytes (the text is cut). `kind`: `deauth_flood`, `disassoc_flood` (crit),
`beacon_flood`, `evil_twin` (one of your SSIDs on a BSSID that is not trusted), `probe_flood` (warn), `weak_twin`
(your SSID, not trusted, with weaker security or without the PMF your network requires: crit); `new_ap` and `eapol`
are `info` and stay on the gateway's page. Each kind and address once per `alert_hold`; at most 6 a minute go out
(the rest waits). **ZIGMon** (5.62) turns a `crit`/`warn` one into a security event of the house, "ESP32 gateway
<name>, Wi-Fi: <text>", once per kind and address per 5 minutes and at most 30 an hour per gateway; it never asks
for station lists. **ZIGMon 5.66** matches `mac` and `target` against the house's own Wi-Fi from its UniFi controller
(the access points by their MAC, exact BSSIDs and AP MAC family as in 18.5; every device on the network by its MAC),
in ZIGMon only - the gateways are never given the devices' addresses. An attack aimed at one of your devices (the
`target`) or access points (the address of a deauthentication / disassociation storm, `own_deauth`, `spoofed_deauth`,
a twin) says whose ("- against your device <name> (<SSID>)"), is high whatever its level and a standing alert (the
desktop app's "attacks on your devices"); frames sent in the name of your device ("- sent as your device") are said, not
raised. The WiFi tab's Security part lists the sniffers and their alerts with whose they were, and marks the access
points and devices hit. Nothing changes on the gateway.

### 18.5 Your network from ZIGMon (UniFi) (firmware 1.3.2, additive; opt-in in ZIGMon)

The security monitor flags the user's own access points as evil twins on a multi-AP network: every radio and every SSID
has a BSSID of its own (often more than the 16 `trusted_bssids` hold) and the learn period misses an access point that
was off or out of range. ZIGMon already reads the UniFi controller, so - when an administrator switches on **"Tell the
gateways' Wi-Fi sniffers my UniFi network"** (off by default; Settings → Devices → ESP32 gateways) - it tells each
paired gateway with the `wifisniff` module what the user's network is. A ZIGMon that does not send it and a firmware
that does not know it change nothing.

1. **`hello`** adds `"wifi_own": 1` (the format below). ZIGMon sends only to a gateway that says so AND has the
   `wifisniff` module (enabled or not); never to another address, never to an unpaired gateway.
2. **`POST /zigmon/v1/wifi-own`** (signed; the body up to 16 KB, read raw into PSRAM and parsed outside the gateway
   lock):
   `{"v":1, "source":"unifi", "at":<Unix s ZIGMon read the controller>,
     "ssids":[{"ssid", "sec"?, "pmf"?:"required", "bands"?, "hidden"?}],
     "aps":[{"name", "mac", "bssids"?:["AA:BB:..", ...], "channels"?:[6, 36, ...]}]}`
   - `ssids`: the WLANs that are on - `sec` as the controller says it (`WPA2/WPA3`, `WPA3`, `WPA2`, `WPA2 Enterprise`,
     `Open`, ...; also `wpapsk`, `WPA2_WPA3_PERSONAL`), `bands` `2.4/5/6`. Unknown or missing `sec`: no security floor.
   - `aps`: every own access point: its `name` (≤ 32 bytes), its `mac`, the exact per-radio/per-SSID `bssids` when the
     controller lists them (the signed-in API's `vap_table`, or the access point's own dump over SSH), the channels its
     radios use (shown only).
   - The description **replaces** the one before; bounds 32 SSIDs, 64 access points, 256 BSSIDs and AP families
     together (each access point is one family entry; exact BSSIDs after); what does not fit is counted (`dropped`).
     Kept in RAM (PSRAM, ~6 KB) only: a restart or an unpair forgets it - ZIGMon sends it again after hello.
   - `"ssids":[]` and `"aps":[]` (both empty): forget it (ZIGMon switched the setting off).
   - Unknown keys are ignored; an entry without `sec`, `bands`, `bssids` or `channels` is taken as far as it goes (an
     older or partial payload).
   - Answer: `{"ok":true,"ssids":n,"aps":n,"bssids":n,"dropped":n,"cleared":n,"max_ssids":32,"max_aps":64,
     "max_bssids":256}` (`cleared`: alerts cleared by it); 400 for a body without `ssids` or `aps` lists, 503 without
     memory.
3. **`GET /zigmon/v1/wifi-own`**: `{"v":1,"have":bool,"source","at","ago","ssids","aps","bssids","dropped","heard",
   "cleared","watch":"zigmon"|"manual","channels":[2.4 GHz channels],"channels_other":n}` - counts only, never the
   addresses.
4. **The AP MAC family** (`core_wifiown.h`, unit-tested): UniFi derives an access point's BSSIDs from its MAC. A BSSID
   `b` is in the family of the access point's MAC `m` when both are unicast, octets 2-5 are equal, octet 1 is equal or
   has the locally administered bit (0x02) set and the same high nibble, and octet 6 has the same high nibble (the low
   nibble numbers the radios on some models). Exact BSSIDs need no rule and are tried first.
5. **What the security monitor decides** (`Db::onBeacon`): an access point beaconing one of your SSIDs is **yours** when
   its BSSID is in the description (exactly or by family) AND its security is not below the WLAN's configured one (a
   WPA2/WPA3 WLAN may beacon WPA2 from your own access point - one that falls back; PMF required in the WLAN must be
   required in the beacon). Then it is trusted and never alerts (no evil twin, no new access point). Your SSID on any
   other BSSID is still an **evil twin**; your SSID with security weaker than the WLAN's configuration is a **twin
   with weaker security** whatever its BSSID (for an unknown BSSID the full configured security is the floor: a
   WPA2-only twin of a WPA2/WPA3 network is weaker). An SSID that is not yours on your access point is not watched.
   A hidden SSID on your access point is yours. Nothing of a described SSID is learned in the learn period.
6. **Watched SSIDs**: with `watch_ssids` empty the gateway watches its own Wi-Fi AND the described SSIDs (a union);
   a list set by hand wins (only those are watched; the description still marks their access points as yours).
   `trusted_bssids` and the *Trust* action keep working beside it.
7. **Alerts cleared**: when a description arrives, an `evil_twin` or `new_ap` alert already raised for an access point
   now known as yours (BSSID and security as above) is marked `cleared` - the `alerts` web call adds `"cleared": true`
   and `"note": "Your access point <name> (from ZIGMon, UniFi): cleared automatically"`, the page strikes it through,
   and it never goes to ZIGMon. A `weak_twin` alert is never cleared.
8. **The web UI**: `status` adds `own` (as in 3.); the Security tab and Settings show "Your network from ZIGMon (UniFi):
   N SSIDs, M access points, updated ..."; the Access points tab marks yours "yours · UniFi <AP name>" (`aps` rows add
   `"own": true, "own_ap"`). The CLI's `wifisniff aps` marks them `[yours, UniFi]`.
9. **ZIGMon** (`esp_wifi_own_payload`, `_esp_wifiown_push`): built from the controller's detail it already reads (the
   same session and lockout rules: no sign-in of its own), the detail refreshed at least every 10 minutes while on;
   sent after hello when it changed, after the gateway restarts and every 10 minutes, at most every 30 s; a 404/405 is
   remembered until the gateway restarts. Switched off, each gateway that had it gets the empty one once. The log
   holds counts only, never an address or an SSID. Settings shows the switch and a line: counts, when the controller
   was read, gateways reached of those that take it, when it was last sent.

### 18.6 Attacks on your network and possible jamming (additive; both off by default)

Two switches of the `wifisniff` module, an administrator's like every setting; with both off nothing of it runs and
nothing changes. Their own NVS record (`atk`), so the module's settings record keeps its size: an older firmware reads
its settings as before, this one reads a missing record as "all off".

- **Settings** (additive): `attack_alerts` (bool, off), `own_deauth_threshold` (3-500 frames per 10 s, default 10),
  `jam_detect` (bool, off), `jam_min_s` (10-600 s, 30), `jam_clear_s` (30-3600 s, 60), `jam_noise_rise` (5-40 dB, 10),
  `jam_beacon_drop` (50-100 %, 80), `jam_efr_rise` (5-40 dB, 10).
- **Attacks on your network** (`attack_alerts`; needs ZIGMon's description of your network, 18.5): a deauthentication
  or disassociation storm against one of YOUR access points (its BSSID or AP MAC family as address 3 or as the
  transmitter), `own_deauth_threshold` frames in 10 s, raises `own_deauth` (crit) - `target` FF:FF:FF:FF:FF:FF when
  broadcast to every station, else the one station targeted. Frames claiming to come from your access point that cannot
  be its own raise `spoofed_deauth` (crit) after 3 of them in 10 s: heard on a channel 4 or more away from the one it
  beacons on (closer is adjacent-channel reception, not evidence), or a sequence number more than 512 ahead of (or
  more than 16 behind) the one its last probe response carried within 5 s. The generic `deauth_flood` stays as it was.
- **Possible jamming on 2.4 GHz** (`jam_detect`, `core_wifijam.h`): per channel, per second of listening gathered
  across hops, the evidence a promiscuous ESP32 has - beacons per second of listening far below that channel's learned
  baseline (`jam_beacon_drop`; only where 4+ were expected), your access points' beacons missing (an own access point
  heard there in the last 30 min, 3+ beacons expected, none), the noise floor of the frames still heard
  `jam_noise_rise` above its baseline - and, on a gateway with an EFR32 whose spectrum runs (14.5), the band's quiet
  floor (the 2nd quietest of the 16 Zigbee channels) `jam_efr_rise` above its baseline. A second is suspect when the
  affected channels are at least 60 % of those judged and span 5+ channels (a fixed channel: its own verdict), or the
  EFR32 alone says so. Said after `jam_min_s` suspect seconds in a row (gaps up to 2 s forgiven: a microwave oven's
  bursts, or a few channels only, are not said); over after `jam_clear_s` clean seconds. Baselines are learned from
  clean slices only (the first minutes after switching on). Raises `jamming` (crit) and, when over, `jamming_over`
  (warn); both carry `"channels": [...]` (additive) in the `wifi_alert` event and in the `alerts` web call.
- **`wifi_alert` kinds** (18.4, additive): `own_deauth`, `spoofed_deauth`, `jamming` (crit), `jamming_over` (warn).
  ZIGMon 5.62+ takes any `[a-z_]` kind with its text, so an older ZIGMon shows them as they are.
- **Web calls**: `status` adds `"attacks": {"own", "own_ready", "jam", "jamming"?, "since"?, "suspect_s", "min_s",
  "bad": [channels], "learned", "learned_ch": [channels], "listened", "efr", "why"?: ["beacons"|"own"|"noise"|"efr"],
  "rise"?}`; the Security tab's card "Attacks and jamming" draws it (the two switches, the detector's state, a strip of
  the 2.4 GHz channels: affected / normal / learning).
- **Cost**: nothing in the promiscuous callback (the evidence comes from counters the parse task already keeps, read
  once a second); about 2.3 KB more in the sniffer's tables (PSRAM where there is one); the EFR32's quiet floor is one
  number copied under its lock once a second, only with `jam_detect` on.

## 19. The Bluetooth remote: the gateway as a BLE HID device (module `blehid`, ZIGMon 5.63, additive)

Nothing in sections 1-18 changes; everything here is additive. GW_FW_VERSION is unchanged; the module says `1.0.0`.

### 19.1 What it is

The gateway advertises and pairs as a Bluetooth LE **HID-over-GATT** device (HOGP: the HID service 0x1812, device
information 0x180A, battery 0x180F at 100 %) - a keyboard with consumer control - to a TV, a streamer or a computer
(the "host"): Samsung Tizen, Android TV / Google TV, Fire TV, Apple TV (as a keyboard), Windows, macOS, Linux.
NimBLE-Arduino 1.4 and 2.x (`NimBLEHIDDevice`). **Off by default** (the switch of 11.1); switching it off stops the
advertising and drops the link (the GATT services stay registered until a restart - nobody reaches them without
advertising).

- **The report map** (`hid_report.cpp`, 90 bytes): report 1 a boot-compatible keyboard (8 modifier bits, a reserved
  byte, 6 key slots 0-101; 5 LED bits as output, read and ignored), report 2 consumer control (one 16-bit usage,
  0-0x3FF). In the boot protocol (protocol mode 0) the keyboard goes to the boot input report.
- **Keys** (`"key"` names, any case; aliases `enter`/`select` = `ok`, `return` = `back`, `escape` = `esc`, `vol_up`, ...):
  keyboard page - `up` `down` `left` `right` `ok` (Enter) `esc` `context` (the Application key) `pageup` `pagedown`
  `backspace` `delete` `tab` `space` `0`-`9` `f1`-`f12`; consumer page - `back` (AC Back 0x224) `home` (AC Home 0x223)
  `menu` (0x40) `search` (0x221) `info` (0x60) `guide` (0x8D) `volup` (0xE9) `voldown` (0xEA) `mute` (0xE2) `playpause`
  (0xCD) `play` `pause` `stop` `next` (0xB5) `prev` (0xB6) `ff` `rewind` `record` `chup` (0x9C) `chdown` (0x9D) `power`
  (0x30) `sleep` (0x32). `media` keys are the consumer ones of sound, playback, channels and power. What a host does
  with each is the host's: Power and Sleep only where it maps them.
- **Text** is typed on a **US keyboard layout**: ASCII letters, digits, space and punctuation, 1-200 characters
  (anything else refused, 400). A host set to another layout types other characters for some keys.
- **Security and bonds**: "Just Works" (no display, no keys on the gateway: `BLE_HS_IO_NO_INPUT_OUTPUT`), LE Secure
  Connections, the identity keys distributed both ways (a host behind a resolvable private address is known again);
  NimBLE keeps the bonds in NVS. **Bonding is allowed only while the pairing window is open**; outside it a host that is
  not paired can connect but not bond, and is dropped once its link is encrypted. Up to **3 hosts**, **one link at a
  time**. The module keeps, per host: an id (`a1b2c3`, the identity address's last three bytes; a digit added on a
  clash), a name (`Host DD:EE:FF` until renamed, at most 31 bytes), paired and last connected (NVS namespace
  `m_blehid`, key `hosts`). At start its hosts are reconciled with NimBLE's bonds (one without a bond is forgotten).
- **Advertising** (`hid_sched.h`): only while it can lead somewhere - the **pairing window** (default 120 s, 30-300;
  discoverable, flags 0x06, every 20-30 ms), or **paired hosts and none connected** (connectable but *not
  discoverable*, flags 0x04: a paired host reconnects, nobody new sees it; every 30-50 ms for 30 s after a link ends or
  a switch, then every 250-312 ms). Never while a host holds the link, never during a BLE job. The AD: flags,
  appearance 0x03C1 (keyboard), the 16-bit service UUID 0x1812, the name (the setting, default "ZIGMon Remote";
  shortened to fit 31 bytes - the full name is the GAP device name).
- **Who is let in**: a paired host; a new one only within the window (then the window closes - one pairing per window;
  with 3 hosts paired, pairing is refused until one is forgotten); while a **switch** to another host goes on (30 s
  after *connect* on a host) only that one. A link not encrypted within 15 s is dropped.

### 19.2 Entities

- `blehid.pair` - type `switch`, "Bluetooth remote: pairing": actions `on` (`args.seconds` 30-300, else the setting)
  and `off`; value `on|off`; attrs `left` (s), `hosts`, `advertising` (`off|pairing|reconnecting|connected`). `on` is
  refused (409) with 3 hosts paired.
- `blehid.<host>` - **type `remote`** (new; additive to section 5's types), one per paired host, named as the host:
  actions `key`, `media`, `text`, `connect`, `disconnect`; `"keys"`: the key names `key` takes; value `connected`
  (it holds the link) | `advertising` (nobody does: the gateway advertises for the paired hosts) | `idle` (another host
  holds the link); attrs `connected` (bool), `address` (the identity address), `last_key`, `last_seen` (unix s),
  `preferred` (bool).
  - `key`: `args` `{"key": name, "mode": "press"|"hold"|"down"|"up", "ms": 50-10000 (hold)}` - a press is the key down
    for the setting *Key press* (default 40 ms), then up; `down` leaves it down (let go within 10 s, else released);
  - `media`: the same, the consumer media keys only;
  - `text`: `{"text": "..."}`;
  - `connect`: make it the preferred host and drop another's link (the switch, above); `disconnect`.
  A key or text to a host that does not hold the link answers **409** ("not connected: the gateway advertises for it"
  or "another host is connected (one link at a time)"); a full send queue 409 busy. 202 otherwise, and the result event
  once the reports are out.
- A host paired or forgotten: `"added"` / `"removed"` events (ZIGMon describes again); renamed: `"added"`.

### 19.3 Settings, web calls, CLI

- **Settings**: `enabled`, `name` (1-29 characters), `pair_seconds` (30-300), `profile` (`balanced|fast|saver`, the
  connection parameters asked for, 19.4), `press_ms` (20-300), `type_ms` (5-100, the pause after each typed
  character's down and up).
- **Web calls** `/api/m/blehid/x/`: `status` (GET: `on`, `server`, `name`, `advertising`, `pairing_left`, `most`,
  `typing`, `switching`, `connected`, `hosts` [{`id`, `entity`, `name`, `address`, `random`, `connected`, `preferred`,
  `paired_at`, `last_seen`, `last_key`}], `link` {`profile`, `min_ms`, `max_ms`, `latency`, `timeout_ms`}, `scan`
  {`window_ms`, `interval_ms`, `pct`, `why`, `listening`}, `ble_jobs`), `keys` (GET: every key's name, label, group,
  page, usage), and POST `pair` {`seconds`?}, `pair_stop`, `disconnect`, `select` {`host`}, `forget` {`host`}, `rename`
  {`host`, `name`}, `key` and `text` (as the actions, to the connected host).
- **CLI**: `blehid`, `blehid pair [s]`, `blehid stop`, `blehid select|forget <host>`, `blehid disconnect`,
  `blehid key <name> [hold ms]`, `blehid text <words>`, `blehid keys`.

### 19.4 Sharing the radio (`hid_sched.h`, `core_ble.h`'s `Peripheral`, `core_blescan.h`'s `setLinkUp`)

The ESP32 has one radio and one BLE controller. The HID link is a long-lived connection in the **peripheral** role
beside the **central** role of the Yeelock jobs, the passive scan (11.3, 11.4), a light remote's advertising bursts
(11.9), and Wi-Fi. NimBLE runs both roles at once; the controller schedules the link's connection events first.

- **Connection parameters** the gateway asks for 4 s after the link is up (the host decides): *balanced* 30-50 ms,
  slave latency 4, supervision timeout 5 s (the default); *fast* 15-30 ms, latency 0, 4 s; *saver* 50-100 ms, latency
  9, 6 s. Keys go out at the next connection event whatever the latency.
- **The scan while a host is connected**: its window shrinks to 30 ms of every 100 beside Wi-Fi (was 40) and to 60 of
  100 with the whole radio on Ethernet (was 100); `why` is `"hid link"`. A sensor that advertises rarely may be heard a
  little less often.
- **Jobs**: before each BLE job the advertising stops; after it, it starts again (with the HID data: a light remote's
  burst changes the advertising). A Yeelock job runs while a host holds the link: the link goes on (the central
  connection is a second one; NimBLE allows 3).
- **Limits, honestly**: one HID link at a time; a host that is off cannot be woken over BLE (whether a TV in standby
  listens for its paired keyboard is the TV's - many do not); `power` acts only where the host maps it; a host sees
  the gateway as a keyboard and may ask for a keyboard layout; text only on a US layout; no microphone, no IR; switching
  the module off needs no restart, but the GATT services stay registered until one. Built in by default
  (`GW_WITH_BLEHID`, `gw_config.h`): about 140 KB of flash.

### 19.5 ZIGMon (5.63)

- A host is a device of the house (`esp:<gw>:blehid.<host>`) and a **target** of its own, `remote:<gw>:<host>`, in
  rules, scenes, scripts and the editors (`switch_targets` kind `remote`): `key:KEY_X[@s]` (the TV key codes, mapped:
  KEY_ENTER `ok`, KEY_RETURN `back`, KEY_EXIT `esc`, KEY_HOME `home`, KEY_MENU `menu`, KEY_TOOLS `context`, ...; or the
  gateway's own names, `key:up`), `volume:up|down|mute`, `channel:up|down`, `power:on|off|toggle` (the power key),
  `text:...`; an app, an input or a message refused in words. It is no longer offered as an `esp:` target.
- **A TV linked to a host** (Settings → Devices → TVs → *Bluetooth remote*; `POST /api/tv {"action": "ble", "id", "gw",
  "host", "via"}`, an administrator's; `gw` empty unlinks; one TV per host): `via` `network` (the link kept, not
  used), `ble` (keys, the volume, the channel, the power key and text over the gateway; an app, an input, a message
  over the network; `power:on` / `off` send the power key only when ZIGMon does not know the TV to be so already) or
  `fallback` (the network first; what it did not take - a TV in standby, not reachable - over Bluetooth, said as such).
  Its `tv:` targets, the dashboard's remote and the Stream Deck go the way chosen.
- **The Stream Deck** (the plugin unchanged, 1.3.3): a host not linked to a TV is an item under cap `tv`, id
  `remote:<gw>:<host>`, kind `tv`, brand `remote` (drawn as a Samsung), `keys` the KEY_ codes of the HID key set; a
  linked TV's item adds those keys and is usable while its host is connected. TV Key, TV Remote (keys and dial) and TV
  Power work; held, the volume, the channels and the arrows repeat as for a network TV.

## 20. Fallback rules from ZIGMon (additive; opt-in per gateway in ZIGMon)

When ZIGMon is down, the gateway runs the basics itself - its own buttons and sensors switching its own outputs and the
Shelly plugs on the LAN - from rules ZIGMon translated and sent. Nothing is set up on the gateway: ZIGMon's per-gateway
setting **"Fallback rules from ZIGMon"** (off by default; the gateway's sheet → Fallback) does it all. A ZIGMon that does
not send them and a firmware that does not know them change nothing; the user's own local rules (16) are not touched.

1. **`hello`** adds `"fallback": 1` (the format), `"fallback_hash"` (the hash of the set it holds, `""` = none) and
   `"fallback_seq"` (how many times they acted since boot). ZIGMon sends only to a gateway that says `fallback`.
2. **`POST /zigmon/v1/fallback-rules`** (signed; up to 16 KB, read raw into PSRAM, parsed and stored outside the lock):
   `{"v":1, "hash":"<up to 16 hex>", "grace_s":60, "rules":[...]}` - it **replaces** the set; `"rules":[]` takes it back.
   At most **32** rules; one bad item refuses the whole body (400, `rules: item N: ...`). A rule:
   - `id` (lowercase, digits, `_`, ≤ 16), `name` (≤ 32 bytes, shown only);
   - `on`: `"press"` - `src` (an entity of this gateway) sends the press word `press` (`press`, `double_press`,
     `long_press`, `hold_press`, ... exactly, 11.10; `""` = any press) - or `"cond"` - a reading of `src` (`attr` a STATE
     attr, `""` = the value; a bool is 1 / 0, the words on/open/true/occupied/yes = 1, off/close/closed/false/clear/no = 0)
     **becomes** true by `op` (`>=` `<=` `>` `<` `==` `!=`; `==`/`!=` within 1e-9) against `value`: on the edge; the
     first reading after the rules start only primes;
   - `do`: `on` | `off` | `toggle`;
   - `target`: `{"entity": "<id>"}` (an entity of this gateway with on/off; never a lock) or `{"shelly": "<host[:port]>",
     "ch": 0-7, "gen": 1|2}` - a Shelly plug on the LAN over plain HTTP: Gen2+ `GET /rpc/Switch.Set?id=<ch>&on=true|false`,
     `GET /rpc/Switch.Toggle?id=<ch>`; Gen1 `GET /relay/<ch>?turn=on|off|toggle`. No password or HTTPS is ever carried:
     ZIGMon leaves out a plug that has a password or speaks HTTPS (so no plug secret is ever on the gateway);
   - `wait_s` (cond only, 0-86400): act this long after the edge, and only if still true then; a fresh edge counts again;
     the reading turning false calls it off (ZIGMon's "then wait");
   - `cooldown_s` (0-86400): at most one action in this time (a waiting action is held back when it acts).
   Answer: `{"ok":true,"rules":n,"hash","stored":bool,"max":32}` - `stored` false: NVS was full, kept in RAM only.
3. **Stored** in NVS namespace `zgw_fb` (one compact blob, under 9 KB for 32 full rules) - never in a configuration
   backup (17), forgotten on unpair.
4. **When they run** (`fallback_logic.h`, unit-tested): only while the gateway is paired and no signed request has come
   from ZIGMon for `grace_s` (30-600, 60 by default; since boot when none came yet). The **first signed request stops
   them at once** (the hand-over): every waiting action is dropped, the readings forgotten. While ZIGMon is online the
   firmware only compares a counter twice a second; with no set it does nothing at all. A press is acted on at once,
   readings once a second; a Shelly request runs on the network worker (3 s to connect, 3 s for the answer), never in
   the loop. RAM: the set (≈ 0.3 KB a rule) and its state in PSRAM, only while there is a set.
5. **`GET /zigmon/v1/fallback-rules?after=<seq>`**: `{"v":1,"hash","rules":n,"grace_s","active","stored","outages","seq",
   "fired":[{"seq","at","rule","name","do","target","kind":"entity"|"shelly","ok","msg"}]}` - what they did (the last 16
   since boot). ZIGMon reads it after hello when `fallback_seq` moved on, writes each as an event ("ESP32 gateway X stood
   in for ZIGMon at 21:04: ... - toggle Kitchen plug (done)"), reads the plugs they switched again at once, and keeps
   how far it read (`fb_seen`, per boot).
6. **The web UI** (read-only): the Local rules page shows "Fallback rules from ZIGMon" below the user's own rules - each
   "When -> then" in the gateway's names, its wait and cooldown, Standing by / Running: ZIGMon is offline, what they did.
   `GET /api/m/localrules`'s settings add `from_zigmon` (`rules_n`, `max`, `hash`, `active`, `grace_s`, `received_at`,
   `stored`, `outages`, `paired`, `pending`, `rules`, `fired`).
7. **ZIGMon** (`esp_fallback_compile`, `_esp_fallback_push`): translates only a rule or button binding whose source AND
   every target the gateway reaches by itself - a press of its own button (BLE, the board's, a GPIO button heard as
   `<name> single|double|long`), a reading of its own entity (a BLE binary sensor under the key ZIGMon reads, inverted
   where ZIGMon inverts it; a sensor's value or attr) -> on / off / toggle of its own switch or lamp, or a plug as above;
   an action group whose every member it reaches (one rule per member). Left out, each with its reason on the gateway's
   sheet, never approximated: Zigbee sources and targets (only ZIGMon's coordinator reaches them), another gateway's, a
   BLE tag across gateways, an IR / 433 MHz code, scenes, every plug at once, locks, a plug with a password, over HTTPS
   or monitor-only, a pulse or `set:`, a second / third condition, a clock window, presence, the day's average, "must
   hold for", a way-back threshold, an hourly limit, a switched-off rule. Made again only when its inputs change (looked
   at no more than every 30 s while on); sent when its hash differs from the gateway's (hello) - no traffic of its own;
   switched off: the empty set once. ZIGMon's "a person took this light over" hold is not known on the gateway.

## 21. The names of the house's Zigbee devices (ZIGMon 5.68, firmware 1.3.6, additive)

The router's page (14.8) lists its children and neighbours by EUI64; ZIGMon knows them by name. A gateway whose hello
says `"zigbee_names": 1` (and `radio_modes`) gets them:

| Endpoint | Body / answer |
|---|---|
| `POST /zigmon/v1/zigbee-names` (signed) | `{"v":1,"devices":[{"ieee":"0x00158d0001a2b3c4","name":"Kitchen plug","type":"router"\|"coordinator"\|"end","nwk":4660}]}` → `{"ok":true,"kept","skipped","dropped","max":256}`; 400 bad JSON or no list, 503 no memory. (ZIGMon 5.77, firmware 1.5.4) `nwk` (optional): the device's short address from Zigbee2MQTT, so the Zigbee monitor names a device it has not heard the IEEE address of yet; the coordinator is in the list too (`nwk` 0). Older firmware ignores it. |

- The list replaces the one before (at most 256, each name at most 39 bytes; an entry without a valid EUI64 or a name
  is skipped). Kept in PSRAM only - never in NVS or a configuration backup - and forgotten on unpair.
- ZIGMon sends the Zigbee devices it knows by their name (its alias first), sorted by name; again when the list
  changed (looked at every 30 s at most), after the gateway restarted, and hourly anyway. A 404/405 (older firmware)
  stops it for that gateway until ZIGMon restarts. Only names and EUI64s travel - no addresses, keys or readings.
- The router's `GET router` (14.8) adds `"name"` to a child or neighbour ZIGMon named; the page's "Around it"
  map (the router, its parent above, its neighbours by link quality, its children below) shows them by name and says
  how many ZIGMon named.
- (ZIGMon 5.85, firmware 1.10.0) each device may carry its place in ZIGMon's network map (Zigbee2MQTT's): `"parent"`
  (the IEEE of its parent, the coordinator's own for the coordinator), `"lqi"` (0-255) and `"rel"` (`"child"`: that
  parent's child; `"neighbour"`: a router's strongest router neighbour). The page's `GET around` draws from them what is
  attached to the coordinator - which Zigbee2MQTT owns through the bridge, so the gateway does not ask the chip: its
  children (end devices) and router neighbours, named; the "Around it" map of the coordinator's mode. Older firmware
  ignores the keys.

## 22. Tuya locks (module `tuyalock`, firmware 1.4.0, imports 1.4.1, additive)

A module of its own, off by default. Each lock is one ENTITY `tuyalock.<id>`, `"type": "lock"`, the same shape as a
Yeelock's: `actions` `open`, `unlock`, `refresh` and - only when the lock can be locked by command (the preset
`automatic_lock`, or a custom lock datapoint) - `lock`; `confirm` `["open", "unlock"]`; `attrs` `battery` (%) and
`rssi` (dBm). STATE `value` is `locked`, `unlocked` or `unknown`; `problem` `not_found`, `connect`, `wrong_key`,
`protocol` or `refused`. A `lock` command to a lock without it is refused with 409. ZIGMon needs nothing new: a
lock is a lock, whichever module it comes from (the lock card, the deck's Control key and its unlock rules, never a
fallback rule's target).

On the air (tuyalock_proto.h): the Tuya BLE protocol as ha_tuya_ble speaks it - service `0x1910`, write
`0x2B11`, notify `0x2B10`; DEVICE_INFO with md5(local_key[0:6]), then PAIR, DEVICE_STATUS and the datapoints with
md5(local_key[0:6] + srand); AES-128-CBC, CRC-16/MODBUS, 20-byte fragments. The firmware builds no unbind, reset or
OTA frame. The module's settings and items use the module schema of section 10 (`uuid`, `local_key` and
`device_id` secret, `preset` `auto|unlock_check|automatic_lock|custom` and the custom datapoints).

**Imports (firmware 1.4.1).** The collection lists `imports` (section 10; older modules' single `import` still
works): `{"call": "cloud", "tab": "Tuya cloud", "fields": [region, access_id, access_secret]}` and
`{"call": "keys", "tab": "Key file", "kind": "file"}`. The module's calls (`/m/tuyalock/x/<call>`):

- `cloud` POST `{region, access_id, access_secret}` starts a fetch (202; 429 after 5 in 10 minutes), GET polls it:
  `{running, error?, from, age, keep, results}`. The gateway signs Tuya's OpenAPI requests (HMAC-SHA256 of
  client_id + [access_token] + t + METHOD\n sha256(body)\n \n path) and reads `GET /v1.0/token?grant_type=1`,
  `GET /v1.0/iot-01/associated-users/devices` (20 a page, up to 4 pages) and, for locks the list gives no uuid,
  `GET /v1.0/devices/factory-infos`. The secret and the token are never stored or logged.
- `keys` POST `{devices: [{name, id, local_key, uuid, category}]}` (at most 30; the page reads the file and sends
  only these) takes a key file's devices.
- each result: `{sn: "<gen>.<i>", name, key (masked), uuid, category, lock, has_key, why?, sub, known, known_as?,
  in_range, rssi?}`, locks first. `sn` names the row of that fetch, never the device id.
- `cloud_import` POST `{sns: [...]}` adds or updates the chosen locks (`{added, warning?}`; 409 when the list
  expired or changed); `cloud_clear` POST wipes the fetched keys. Fetched keys live in RAM for 600 s at most.

**Yeelock imports (Yeelock 1.2.0).** The Yeelock collection lists `imports` too, the same tabs:
`{"call": "cloud", "tab": "Yeelock account", "fields": [zone, username, password]}` (unchanged: `POST
https://api.yeeloc.com/oauth/access_token`, an OAuth2 password grant, form-encoded, then `GET
https://api.yeeloc.com/lock` with the Bearer token) and `{"call": "keys", "tab": "Key file", "kind": "file",
"format": "yeelock"}`. `/m/yeelock/x/keys` POST `{devices: [{name?, sn, sign_key}]}` (at most 20; the page reads
`zigmon-yeelock-keys.json` - `tools/yeelock_key_dump.py`, or the cloud's own `[{lock_name, lock_sn, ble_sign_key}]` -
and sends only these) takes a key file's locks: strict - one record with a bad serial number or key, or a serial
number twice, refuses the file (`400`, "lock N in the file: ...", never the key). The results are the cloud fetch's
(`{sn, name, key (masked), has_key, known, known_as?, in_range}`), picked with `cloud_import` `{sns}` by serial
number: a new one is added, one already there gets the key. They live in RAM for 600 s at most.

## 23. The Bluetooth sniffer (module `blesniff`, firmware 1.11.0, ZIGMon 5.87.0, additive)

Nothing in sections 1-22 changes; everything here is additive. The Bluetooth counterpart of the Wi-Fi sniffer (18).
A module of its own, **off by default** (the core's switch, 11.1: `enabled`), title "Bluetooth sniffer".

### 23.1 Where its advertisements come from

A listener of the shared passive scanner (`core_blescan.h`) like `blesense` / `blepresence` / `bleproxy`
(`blescan::MAX_LISTENERS` is 6, was 4). With an EFR32 feeding the scanner (14, `blescan::inject`, the Bluetooth long
range submodule's extended advertisements included) its adverts arrive the same way. `active` (off by default) asks
every device for its scan response (`blescan::setActiveBy(A_SNIFFER, ...)`: the scan is active while the Bluetooth
proxy or the sniffer wants it - one switching off never turns the other's off) - the names, at a small cost to the
devices' batteries. **Never kept:** a connection's content (there is none: advertising only); the pcap keeps the
advertisements as heard. The portable part is `core_blesniffdb.h` (namespace `gw::bsniff`, native tests
`esp32/tests/test_blesniff.cpp`).

The device table is in PSRAM, per board: **384** devices with 8 MB PSRAM, **192** with 2 MB (the SLZB-06 boards),
**48** without PSRAM; the device heard longest ago makes room. Allocated when the module is switched on, freed when it
is switched off.

**What a device is** (`kind`, from its advertisement; the most specific seen is kept, a tracker stays one):
`airtag` "Apple AirTag" / `findmy` "Apple Find My accessory" (company 0x004C, Continuity type 0x12 offline finding;
its length 0x19 = **separated from its owner**; the status byte's bits 4-5 = 01 an AirTag, else Find My),
`apple` "Apple device" (other Continuity: nearby info 0x10, nearby action 0x0F, handoff 0x0C, AirPlay 0x09), `airpods`
"AirPods" (proximity pairing 0x07), `ibeacon` (0x004C 0x02 0x15), `eddystone` (service 0xFEAA), `altbeacon`
(manufacturer data 0xBEAC), `smarttag` "Samsung SmartTag" (0xFD5A), `samsung` (company 0x0075), `tile` (0xFEED /
0xFEEC), `chipolo` (0xFE33 / 0xFE65), `fastpair` "Google Fast Pair" (0xFE2C), `google` (0x00E0), `swiftpair`
"Microsoft Swift Pair" (company 0x0006, data 03 00 80), `microsoft`, `mibeacon` (0xFE95), `bthome` (0xFCD2), `shelly`
"Shelly BLU" (company 0x0BA9, before BTHome), `tuya` (0xFD50 / 0xA201), `yeelock` (a name starting `EL_`), `govee`
(0xEC88), `hid` "Keyboard / mouse" (0x1812), `heart` "Heart-rate sensor" (0x180D), `generic` "Bluetooth device".
**Trackers** = `airtag`, `findmy`, `smarttag`, `tile`, `chipolo`. Address kinds (`addr`): `public`, `static` (random,
top bits 11), `rpa` (resolvable private, 01: "randomised"), `nrpa` (non-resolvable, 00: "randomised"). Vendors from the
company id ("Apple", ..., unknown: "Company 0x1234").

### 23.2 Settings

(web UI, CLI `blesniff`, Configure 10.3): `enabled`, `active` (bool, off), `scan_window` / `scan_period` (s, 5-600 /
5-3600, 10 / 10 = all the time; shared with the other listeners: the longest window and the shortest period win),
`tracker_minutes` (5-240, 20), `tracker_gap` (min, 1-60, 10), `spam_threshold` (5-200, 20), `flood_threshold`
(10-500, 60), `alert_hold` (s, 60-3600, 600), `new_alerts` (bool, off), `learn` (min, 0-120, 10), `alerts_zigmon`
(bool, **on**), `share_macs` (bool, **off**), `pcap` (bool, off), `trusted` (text: up to 32 addresses, comma-separated;
never a tracker or impersonation alert, marked trusted). Stored in NVS `m_blesniff` key `cfg` (the backup: config,
nothing secret). A save NVS refuses answers 400 and changes nothing.

### 23.3 Web calls `/api/m/blesniff/x/`

- `status` -> `{running, why? (not running), devices (in the table), now (heard in the last 60 s), trackers,
  randomised (both of `now`), adverts_s (smoothed), adverts_total, dropped (the scanner's queue), capacity,
  scan: {active, window, period, duty_pct, efr (an EFR32 feeds the scanner)}, since (s since it started),
  learn_left (s), history: [{t (minutes ago: 0 = the minute just over), devices (heard in that minute), rate
  (adverts/s over it)}] (the last 60 minutes, newest first), kinds: [{kind, words, n}] (of `now`, n > 0), alerts_n
  (warn/crit), share_macs, pcap: {on, setting, psram, capacity, bytes, records}, zigmon (23.8)}`.
- `devices` -> `{running, items: [{mac, addr, name?, vendor?, company?, kind, kind_words, tracker, separated?
  (airtag / findmy), rssi (smoothed), rssi_min, rssi_max, rate (adverts/s), adverts, services: ["0xFE2C", ...] (16-bit
  UUIDs, at most 4), tx? (dBm), discoverable, first (s ago), last (s ago), trusted, zigmon? ({name, via, model?,
  match, gw?, text}, 11.11), reading? (23.7), configured? (23.8)}]}`, the strongest first, at most 400.
- `device {mac}` (POST, 23.7) -> `{running, device: {<the row above>, rssi_last, decoded}}`; 404 when not in the table.
- `known_refresh` (POST, 23.8) -> `{asked: true}`.
- `alerts` -> `{running, seq, items: [{seq, at (Unix s, 0 clock not set), ago (s), kind, level, mac?, name?, count,
  text}], total_by_kind: {tracker_following: n, ...}, sent, held_back}` (the newest first, at most 32).
- `clear` (POST: the table, the history and the detectors; the learn period starts again), `clear_alerts` (POST:
  `{cleared}`), `trust {mac, trusted}` (POST: `{trusted}`; 409 past 32).
- **The pcap**: `POST /api/dl {"what":"blepcap","password":...}` (10.6: the admin password again, a one-time link) -
  libpcap 2.4, link type **251** (`LINKTYPE_BLUETOOTH_LE_LL`): the access address 0x8E89BED6, the advertising PDU
  header (ADV_IND when the flags say discoverable, else ADV_NONCONN_IND; TxAdd from the address type; the length),
  AdvA, AdvData, the CRC as three zero bytes; an advertisement with its scan response (active scan) as ADV_IND +
  SCAN_RSP, split at an AD boundary. A 64 KB ring in PSRAM (none without PSRAM: the download answers 409 with why).
  The page's Export offers a CSV of `devices` too (built in the browser).
- CLI: `blesniff status`, `blesniff devices | trackers | alerts`,
  `blesniff on|off` (the core's switch).

### 23.4 Alerts

| `kind` | level | when |
|---|---|---|
| `tracker_following` | crit | a tracker, not trusted and not known to ZIGMon (11.11), heard **continuously** (every silence shorter than `tracker_gap`; a longer one starts its time again) for `tracker_minutes`. The time counts from when it was first heard (a separated AirTag at once). `count`: minutes. "Unknown AirTag (separated from its owner) near the gateway for 23 min, signal -61 dBm" |
| `ble_spam` | crit | within 10 s at least `spam_threshold` **distinct addresses** advertising popups: Apple proximity pairing (0x07) / nearby action (0x0F), Fast Pair (0xFE2C), Swift Pair, Samsung (company 0x0075, data 01 00 02 00). No `mac`. "Bluetooth popup spam: 37 addresses in 10 s (Apple pairing popups)" |
| `adv_flood` | warn | within 10 s at least `flood_threshold` addresses not in the table before; not in the sniffer's first minute (everything is new then). No `mac`. "Bluetooth advertising flood: 74 new addresses in 10 s" |
| `impersonation` | crit | an advertised name equal (ASCII case ignored, at least 4 characters) to the name of a device ZIGMon knows (11.11) from a **stable** address (public / random static; random private ones never count) that is none of the addresses of the devices with that name; not for a trusted address. `name`: yours. "Something is using the name of your device \"Kitchen sensor\" from another address" |
| `new_tracker` | info | a tracker first heard (not trusted, not known). "New tracker heard: AirTag, AA:BB:CC:DD:EE:FF, signal -70 dBm" |
| `new_device` | info | (`new_alerts` on) a stable-address device first heard after the first `learn` minutes. "New Bluetooth device: ..." |

Each kind and address once per `alert_hold`; info lines at most 6 a minute; at most 6 alerts a minute go out (the rest
waits; info never goes out). The gateway's log has the line of each that goes out (no address in it).

### 23.5 Entities

While it is on (each ENTITY `"category": "diagnostic"`; the sensors re-emitted at most every 30 s):
`blesniff.devices` (devices heard in the last 5 minutes; attrs `randomised`, `public` and - **only with
`share_macs`** - `macs`, `names`, comma-separated), `blesniff.trackers` (trackers heard in the last 5 minutes; attrs
`airtags`, `separated`, `names`), `blesniff.busiest` ("Bluetooth adverts per second", unit `adv/s`; attrs `top_rate`
(the busiest device's adverts/s), `top_kind`), `blesniff.alerts` (warn/crit alerts since boot or the last Clear; attrs
`last_kind`, `last_text`, `last_at`). The overview card: "Bluetooth sniffer: 57 devices, 2 trackers" (the last 5
minutes), level `crit` / `warn` while an alert of that level is less than 10 minutes old.

### 23.6 The security event

A gateway event (10.4.11) when `alerts_zigmon` is on, for `warn` / `crit` only: `{"seq", "what": "ble_alert", "at",
"kind", "level", "mac"?, "name"?, "count", "text"}`, at most 370 bytes (the text is cut) - as `wifi_alert` (18.4).
ZIGMon 5.87 turns it into a security event of the house, "ESP32 gateway <name>, Bluetooth: <text>", per kind and
address once per 10 minutes and at most 30 an hour per gateway (source `ble`).

### 23.7 The device sheet: everything its advertisements say (firmware 1.11.0)

Each device row keeps two advertisements as heard (62 bytes each, in the PSRAM table): the **last** one, and the
last that carried **data** (a sensor frame that says something, an encrypted one included, Ruuvi, Inkbird, Eddystone,
iBeacon) - so a sensor alternating frames keeps its reading. Nothing is decoded while listening: the sheet decodes them
when it is asked for (`ble_decode.h`, portable, native tests in `test_blesniff.cpp`).

- In `devices`, `reading` (string): the data advertisement in one line - "22.5 °C · 45 % · 89 %", "encrypted",
  "encrypted (the key does not fit)", "iBeacon 1 / 2", "3.00 V · 21.5 °C"; absent when it says nothing.
- `device {mac}` adds `rssi_last` and `decoded` (null when it could not be written): `{ident: {what?, category,
  appearance?, maker?} (ble_ident.h), readings?, beacon?, apple?: ["Nearby info", ...] (Continuity types), adv: {...},
  data_adv?: {...} (only when it differs from adv)}`.
  - `readings`: `{source ("bthome", "atc1441", "pvvx", "mibeacon", "switchbot", "govee", "ruuvi", "inkbird"),
    source_words, model?, state ("plain" | "decrypted" | "encrypted" | "key_failed" | "unreadable"), encryption?
    ("BTHome" | "MiBeacon" | "custom firmware": the frame was encrypted), key_on_gateway? (bool: a key is set for this
    address - never the key), values: [{k, label, v, unit?, d (decimals)}], binary?: [{k, label, on}], events?:
    [{k: "button", n, v ("press", ...)} | {k: "dimmer", v, steps} | {k: "command", v}], packet_id?, device_type?
    ("0x0002"), fw? ("1.2.3"), text?, counter? (an encrypted frame's)}`. `values` and the rest only when it was read
    (plain or decrypted). Ruuvi RAWv2: temperature, humidity, pressure (hPa), voltage, accel_x/y/z (g), tx_power,
    movement, `packet_id` = its sequence; RAWv1 likewise. Inkbird IBS-TH ("sps") / IBS-TH2 ("tps"): temperature,
    humidity, battery.
  - `beacon`: `{type: "ibeacon", words, uuid, major, minor, power}` | `{type: "eddystone_uid", namespace, instance,
    tx0}` | `{type: "eddystone_url", url, tx0}` | `{type: "eddystone_tlm", values: [voltage, temperature, adverts,
    uptime (s)]}` | `{type: "eddystone_eid", eid, tx0}` | `{type: "eddystone_etlm", state: "unreadable"}`.
  - `adv` / `data_adv`: `{ago (s), len, hex (the AD structures as heard), name?, name_complete?, flags?: {v, words},
    tx?, appearance?: {v, words?}, services?: [{uuid, name?}], services128?: ["..."], service_data?: [{uuid, name?,
    hex}], manufacturer?: [{company, vendor?, hex}], other?: [{type, hex}]}`.

**Encryption.** A BTHome encrypted frame or a MiBeacon v4/v5 encrypted one is decrypted **only** with the 16-byte key
the user set in BLE sensors (11.3) for that exact address on this gateway; the sheet answers `state: "encrypted",
key_on_gateway: false` and nothing of it otherwise. No default, guessed or tried key, ever; the key is never in any
answer or log.

### 23.8 Yours (firmware 1.11.0, ZIGMon 5.87)

- A row is **yours** when ZIGMon has it (`zigmon`, 11.11) or it is a sensor configured in BLE sensors here
  (`configured: {module: "blesense", name, key_set}`); `trusted` is the user's own list. The page tags them "Yours" /
  "Trusted" and filters All / Yours (yours or trusted) / Others.
- `status.zigmon` -> `{have (a list came since the gateway started), count, gateways, zigbee, shelly, ble, ago? (s),
  heard_now (its devices heard over Bluetooth in the last minute), yours_now (devices of the table heard in the last
  minute that are yours)}`.
- `known_refresh` emits the gateway event `{"what": "known_wanted"}`; ZIGMon 5.87 sends its list (11.11) again at once,
  even when nothing changed, at most every 20 s.
- The Wi-Fi sniffer (18): `aps` items carry `zigmon` when the BSSID is a Shelly's or a gateway's address + 1 (its soft
  AP: `match: "likely"`), `clients` items when the station is that address (as ZIGMon gave it). Zigbee and Bluetooth
  entries never match a Wi-Fi address.


## 24. Audio (module `audio`, firmware 1.12.0, ZIGMon 5.90, additive)

The gateway as a sound output for ZIGMon (doorbells, sirens, notifications, music, several gateways at once) and as a
sound input (what a TV sends to it, an I2S microphone: recordings and live listening, stored on ZIGMon only). The module
is off by default (11.1) and has the same id and API on every board; `caps` says what the board has.

### 24.1 Hardware

| Board profile | Audio |
|---|---|
| (1.12 only) the classic ESP32-WROOM-32 DevKit, `esp32-wroom32` | **Removed in 1.13.0** (no PSRAM: too little RAM for HTTPS). Its **Bluetooth Classic** audio (Bluedroid: role `speaker` an A2DP source, role `headphones` an A2DP sink, `caps.bt_classic: true`) stays in the sources behind `GW_WITH_BT_CLASSIC` (0, set by no board) for a classic ESP32 with PSRAM. |
| every ESP32-S3 / ESP32-C5 profile | **I2S**: an amplifier (MAX98357A: `i2s_bclk`, `i2s_lrclk`, `i2s_dout`, optional `amp_sd`) and a MEMS microphone (INMP441: `mic_sck`, `mic_ws`, `mic_sd`), the pins settings, none by default (nothing runs until they are set). Role `speaker` = the amplifier, `headphones` (shown as "Microphone") = the microphone, `both`. On the ESP32-C5 (one I2S controller) the microphone pauses while a sound plays. |

### 24.2 Settings (`/zigmon/v1/config` section `module.audio` and the gateway's page, as every module)

| Key | Type | Default | |
|---|---|---|---|
| `role` | `speaker` \| `headphones` \| `both` \| `off` | `speaker` | `both` only on I2S (`microphone` is accepted for `headphones`) |
| `bt_target` | `aa:bb:cc:dd:ee:ff` or `""` | `""` | Bluetooth: the speaker (set by `bt/pair`) |
| `bt_name` | text ≤ 32 | `""` = `<gateway name> Audio` | Bluetooth: the name a TV sees |
| `bt_pin` | 4-16 digits | `0000` | Bluetooth: the legacy PIN (Secure Simple Pairing "just works" when offered) |
| `volume`, `max_volume` | 0-100 | 60, 100 | nothing plays above `max_volume` |
| `ducking` | bool | true | music (priority 0-1) pauses while priority ≥ 2 plays, then resumes where it was |
| `i2s_bclk` … `mic_sd` | -1 or a GPIO | -1 | I2S boards only; all three of a device or none |
| `record_max_s`, `live_max_s` | 1-3600, 1-7200 | 120, 600 | a capture's `seconds` is capped by these |
| `output`, `record_from` | `builtin` \| `bluetooth` | `builtin`, `builtin` | (1.14.0) the M5Stack Core2 only: sounds to its built-in speaker or the Bluetooth one; recordings from its built-in PDM microphone (any role but `off`; the built-in speaker is quiet meanwhile: a play to it answers 409) or the Bluetooth link (`headphones`) |

### 24.3 The formats

- ZIGMon → gateway (play): raw PCM **s16le, mono, 22 050 Hz** (`audio/L16;rate=22050;channels=1`) over HTTP(S) GET. The
  gateway upsamples it to 44 100 Hz stereo for A2DP (linear interpolation, the channel duplicated) or plays it as it is
  on I2S (both channels). A play resumed after ducking asks `Range: bytes=<offset>-`; an answer 200 instead of 206 is
  taken too (the gateway skips the bytes itself).
- Gateway → ZIGMon (capture): raw PCM **s16le, mono, 16 000 Hz**, POSTed in chunks of at most 8 192 bytes (256 ms). The
  A2DP sink's 44.1/48 kHz stereo is averaged to mono, low-passed ([1 2 1]/4) and decimated (linear interpolation);
  the microphone is read at 16 kHz (24 bits of 32, shifted to 16 with 12 dB of gain).

### 24.4 The calls (signed as every ZIGMon call; `POST|GET /zigmon/v1/m/audio/<call>`)

(1.12.0) `/zigmon/v1/m/<module>/<call>` is new and generic: a module's own signed calls (`hello` says `"module_calls":1`).
404 for a module without them, 409 while the module is switched off. The gateway's web UI has the same calls under
`/api/m/audio/x/<call>` (`/` written `_`: `bt_scan`), plus `test` and `monitor` below.

- `GET status` → `{caps:{bt_classic,a2dp_source,a2dp_sink,i2s_out,i2s_in,psram,tls_stream}, role, state, peer:{mac,name,rssi,connected}|null,
  volume, max_volume, abs_volume, ducking, playing:{id,title,priority,pos_ms,len_ms,loop,played}|null,
  queue:[{id,title,priority}], ducked?:{id,title,priority}, capturing:{id,since,live,upload,seconds,elapsed_ms,sent,chunks,dropped}|null,
  level_db (dBFS)|null, last_error, last_error_at, record_max_s, live_max_s, heap_internal}`; Bluetooth also `bt_name,
  bt_target, bt_target_name, scanning`; I2S `pins:{i2s_bclk,…}`. `state`: `idle|connecting|connected|playing|capturing|error`.
- (1.14.0) `POST siren {on:true|false}` → `{ok, state}` / `{ok, stopped}`: the gateway's own generated siren (id `siren`,
  priority 3, the highest volume allowed, until `on:false` and 10 min at most); the M5Stack Core2's screen holds it.
- `POST play {id, url, title?, priority?:0-3, volume?:0-100, loop?, len_ms?, until_ms?, tls_sha256?}` → `{ok, queued_at, state:"playing"|"queued"}`.
  - `id` 1-31 characters (the same id again replaces the waiting or playing one); `url` `http(s)://host[:port]/path?query`
    (≤ 319); `priority` default 0 (3 = a siren). Higher priority preempts what plays; equal or lower waits in the queue
    (8 at most: 409), highest priority first. With `ducking`, a sound of priority ≥ 2 over music (< 2) pauses the music,
    which resumes where it was once nothing of a higher priority than the music waits; without it (or over priority ≥ 2)
    the preempted sound is dropped.
  - `loop`: the plays in all, 1 (default) to 1000, or **-1 = until stopped**; `until_ms` stops a looping sound after that
    long (a `-1` loop without `until_ms` stops after 10 minutes at most). `volume`: this sound's level (else the module's;
    a priority 3 sound without one plays at `max_volume`). `len_ms`: its length, for the progress.
  - **`tls_sha256`** (additive to the draft spec): the SHA-256 of ZIGMon's TLS certificate (DER, 64 hex, `:` allowed).
    When given, the gateway's GET checks it (the TLS pin); without it the certificate is not checked (as 15.3's notice):
    the request is signed (24.5) and the URL's one-use token is ZIGMon's.
  - The gateway GETs `url` with the headers of 24.5 (`seq` empty, `end` 0) and `Accept: audio/L16;rate=22050;channels=1`,
    HTTP/1.0, the body read to its end. 409 when the role does not play, no speaker is paired, or no amplifier is wired.
  - **RAM on a board without PSRAM** (`caps.psram: false`; 1.12's WROOM-32): a TLS session costs ~37 KB of internal RAM
    (mbedTLS's 16 KB buffers each way), and with Bluetooth Classic up and ZIGMon's own HTTPS session open little is left.
    An `https://` play or capture is refused (409, the free RAM in the error) while `caps.tls_stream` is false; an
    `http://` URL always works (the request is signed, the token is one-use; a capture's sound then crosses the LAN
    unencrypted - ZIGMon's choice). ZIGMon should give such a gateway `http://` URLs, or try `https://` and fall back.
- `POST stop {id?}` → `{ok, stopped:bool}`: that sound (playing, waiting or paused), or everything and the queue.
- `POST volume {volume}` (also `{value}`) → `{ok, volume, abs_volume}`: saved; AVRCP absolute volume to the speaker when it
  offers it (the speaker's own buttons then change `volume` too), else the software gain.
- `POST capture {id, seconds, live:bool, url, tls_sha256?}` → `{ok, seconds (as capped), rate:16000}`: the gateway POSTs
  chunks to `url` until `seconds` passed or `capture/stop`. Each POST (HTTP/1.1, keep-alive): `Content-Type:
  audio/L16;rate=16000;channels=1`, `X-Zigmon-Audio-Id`, `X-Zigmon-Seq` (0, 1, …), `X-Zigmon-Live: 0|1`, the last one
  `X-Zigmon-End: 1` (it may be empty), and the headers of 24.5. ZIGMon answers 2xx (`{"stop":true}` ends the capture),
  ≥ 300 ends it with an error. One capture at a time (409). Bluetooth: the TV's sound (role `headphones`); I2S: the
  microphone (role `headphones` or `both`).
- `POST capture/stop {id?}` → `{ok}`.
- Bluetooth: `POST bt/scan` → starts a 10 s inquiry; `GET bt/scan` → `{running, at, found:[{mac,name,rssi,cod,audio,paired}]}`
  (12 at most, 24 from 1.4.0; `audio`: an audio/video Class of Device or the rendering/audio service bits - 24.4.2); `POST bt/pair {mac}` → 202:
  the speaker becomes `bt_target` (the role `speaker`) and the gateway connects (pairing happens then);
  `POST bt/forget {mac}` → its bond deleted (and `bt_target` cleared when it was it); `GET bt/paired` →
  `{paired:[{mac,name,target,connected}]}`. On an I2S board they answer 404.
- The web UI only: `POST test` (a short generated beep, three tones, no file: priority 1), `POST monitor {seconds?}` (the
  input's level for ≤ 30 s, nothing sent anywhere).

### 24.4.1 The M5Stack Core2's microSD card (audio 1.3.0, additive)

The card (CS GPIO 4 on the display's SPI bus, sharing it under the Arduino SPI bus lock M5GFX takes per frame) is
mounted while the audio, deck or screen module runs. **FAT32 only**: the core's FatFs has no exFAT (`FF_FS_EXFAT 0`);
an exFAT card reports `why` and can be formatted (FAT32) from the gateway's own page only.

- `GET status` gains `caps.sd: true` and `sd {slot, mounted, present, type, fs, size, total, free, why, busy, rev,
  record_to}` - `rev` changes whenever the card's files change (ask `sd_files` again then, not on every status).
- `GET sd_files` -> `{card, record_to, formats: ["wav","mp3"], files: [{path, name, dir: "sounds"|"rec", size, ms,
  mtime, kind: "wav"|"mp3"}]}`; paths are `/sounds/<name>` or `/rec/<name>`, a name 1-63 of `[A-Za-z0-9 ._()+-]`, no
  `..`, ending `.wav`/`.wave`/`.mp3`.
- `POST play` takes `"url": "sd:/sounds/x.wav"`: the gateway plays its own file (WAV PCM 8/16 bit, mono/stereo,
  8-48 kHz; MP3 Layer III through the core's Helix decoder), resampled to 22 050 Hz, through the same player
  (priorities, ducking, volume), `loop` / `until_ms` as for any play. 404 when the file is not on its card.
- `POST sd_play {path}`, `sd_delete {path}`, `sd_rename {path, name}`, `sd_upload {name, offset, total, data
  (base64, at most 4 KB), replace?}` / `sd_upload_abort` (also ZIGMon's). The page only: `sd_record {seconds}`,
  `sd_pick {path}` + `POST /api/dl {"what":"sdfile"}`, `sd_format {confirm: "FORMAT"}`.
- Setting `record_to`: `zigmon` (default) | `sd` | `both`. `POST capture` answers `to` (`zigmon`|`sd`|`both`) and
  `file`; with `to: "sd"` no chunk comes to ZIGMon (live listening always goes to ZIGMon). A card with less than 1 MB
  free stops the recording on it and says so (`last_error`).

### 24.4.2 The M5Stack Core2's one choice, Bluetooth's state, the microphone test, the scan (audio 1.4.0, additive)

- Setting `mode` (the Core2 only; read back by settings and `status`): `builtin` (role `speaker`, `output` and
  `record_from` `builtin`) | `bluetooth` (`speaker`, `output: bluetooth`, `record_from: builtin`) | `tv` (`headphones`,
  `record_from: bluetooth`) | `off`. Writing it writes the three; the three can still be written as before.
- `GET status` gains `bt_wanted` (the settings need Bluetooth), `bt_running`, `bt_restart` (wanted, but Bluedroid's
  memory went to the heap at this start because nothing wanted Bluetooth then: only a restart brings it),
  `bt_blocked` (the safety net of 1.3.0 keeps it off); on the Core2 `mode`, `caps.mic_test` and, while it runs,
  `mic_test: "recording"|"playback"`. A `last_error` about Bluetooth not starting is cleared once Bluetooth is no
  longer wanted; `last_error` holds up to 239 characters (it was cut at 95).
- The web UI only (Core2): `POST mic_test {seconds?: 1-10, default 5}` records the built-in microphone (its level in
  `level_db` as for `monitor`) into PSRAM, then plays it back through the player (`playing.id: "mictest"`) to the
  output. 409 when recordings come from the Bluetooth link or nothing plays.
- `GET bt/scan` gains `phase` (`inquiry` 10.24 s, then `names`: the names not heard in the inquiry read one by one,
  6 s at most each, then `done`), `inquiry_ms`, `elapsed_ms`, `names_left`, each device's `major` (`audio`, `phone`,
  `computer`, ... `other`); `running` stays true until the names are read. `audio` is now the Audio/Video major class
  (or a wearable / uncategorised device with the Audio service bit) - no longer the Rendering bit; 24 devices at most.
  `status.scanning` covers both phases. No reconnect to the paired speaker is tried while a scan runs.

### 24.5 The gateway's calls to ZIGMon: their signature

`X-Gw-Id: <gateway id>`, `X-Gw-Ts: <Unix s, 0 while the clock is not set>`, `X-Gw-Nonce: <32 hex>`, `X-Gw-Sig` =

    hex(HMAC-SHA256(device key, "zigmon-gw-audio-v1\n" + gateway id + "\n" + ts + "\n" + nonce + "\n" + method + "\n" +
                    path (with its query) + "\n" + audio id + "\n" + seq + "\n" + end ("1" or "0") + "\n" + hex(SHA256(body))))

Vectors (key = bytes 0x00..0x1f, id `gw-test-01`, ts `1767225600`, nonce `00112233445566778899aabbccddeeff`):
- `POST`, path `/index.php?api=esp-audio-up&t=abc`, audio id `rec-1`, seq `3`, end `1`, body `01 00 02 00` →
  `c44558cdfe7d1a8788985c4073d375b3ea89878e7b8b510325916e37e1f4aea6`
- `GET`, path `/index.php?api=esp-audio&t=xyz`, audio id `snd-7`, seq empty, end `0`, empty body →
  `69e0d373c1ba6ecace6f793d801dd3c60a3a438df30d221a2063adf3237e0133`

(esp32/tests/test_audio.cpp checks both.) ZIGMon should check the signature, the ts (its skew rule) and the nonce, and
spend the URL's token once.

### 24.6 Entities (only while the module is on)

| Entity | Type | `value` | |
|---|---|---|---|
| `audio.state` | `sensor` (ENTITY `options`: the six states) | the state | attrs `role`, `peer`, `error` |
| `audio.volume` | `number` (0-100, `%`, action `set {value}`) | the volume | |
| `audio.playing` | `binary_sensor` | something plays | attrs `id`, `title`, `priority`, `queue` |
| `audio.capturing` | `binary_sensor` | a capture for ZIGMon runs | attrs `id`, `live`, `since` |
| `audio.level` | `sensor` (`dBFS`) | the input's level, or null | emitted at most every 5 s (every 1 s while capturing) and when it moved by 1 dB; the I2S microphone measures all the time its role allows (a noise sensor) |
| `audio.stop` | `button` (`press`) | null | stops everything |

### 24.7 One app slot: the updater (removed in 1.13.0)

1.12's ESP32-WROOM-32 (4 MB flash) had a factory **updater** beside one app slot: an update restarted into it
(`firmware/begin` answered `"updater":true`). 1.13.0 removed the board and the updater with it: no released build has
that layout, `GET /firmware` never says `updater`, firmware.json has no `layout`/`updater` entries. The number is kept.

## 25. The deck: touch tiles on an M5Stack Core2 (module `deck`, firmware 1.14.0, ZIGMon 5.92, additive)

The M5Stack Core2 (board `m5stack-core2`) has a 320 x 240 touch screen. Its `screen` module (on by default on that board
only) shows the gateway's own pages; its `deck` module (off by default) shows pages of tiles that ZIGMon lays out from the
Stream Deck's catalogue and runs with its own grants. The gateway keeps no layout across a restart: ZIGMon sends it after
each hello. Only a gateway whose hello says `board: m5stack-core2` is sent one.

### 25.1 The calls (signed as every ZIGMon call; `POST|GET /zigmon/v1/m/deck/<call>`)

| Call | Body / answer |
|---|---|
| `POST layout` | `{"rev":N,"pages":[{"name","cols":1-4,"rows":1-3,"tiles":[TILE...]}]}` (8 pages at most, a page at most cols x rows tiles) -> `{"ok":true,"rev":N}`; 400 with `error` on anything wrong (nothing changes then) |
| `POST state` | `{"rev":N,"tiles":[{"id","state"?,"value"?,"label"?}]}` -> `{"ok":true,"updated":n}`: every tile with that id on any page |
| `GET status` | `{"on","have","rev","pages","presses"}` |

TILE: `{"id"` (ZIGMon's item id, `[A-Za-z0-9:._-]`, 1-47), `"label"` (23 bytes of UTF-8 at most, cut at a character),
`"icon"` (plug, light, power, thermo, lock, bell, siren, speaker, scene, shield, door, fan, grid; anything else a dot),
`"state"` (`on`, `off`, `alert`, `busy`, `unknown`), `"value"` (a reading's text, 15 bytes), `"hold"` (true: a press must
be held 0.7 s), `"ro"` (1.15.3, true: it shows only - a reading or a status, nothing to run; the Pirate Audio HAT's
cursor passes it by, a press on it is not sent; older gateways ignore it)`}`. `m/deck/state` may carry `"ro"` too.

(1.15.4, additive) **An empty slot and each tile's look.** A tile whose `"id"` is `"-"` is an empty slot: it keeps the
grid's positions (a tile laid in the fifth place of a 3 x 2 page stays there). Firmware 1.15.4 draws nothing there, the
Pirate Audio HAT's X cursor and the Core2's touch pass it by, a press on it is never sent and `m/deck/state` never
updates it; `x/layout` gives it back with `"gap": true` (and `"ro": true`). An older gateway takes `"-"` as an ordinary
id and draws an empty "shows only" tile - the fallback. Two optional fields give a tile its look: `"style"` - one of
`classic` (the default, the tile as before), `minimal`, `fill`, `neon`, `split`, `glass`, `label`, `dot`, `light`,
`contrast`, the Stream Deck plugin's looks by the names the Pi display's widgets take (section 26; one not known is
`classic`) - and `"accent"` (`"#rrggbb"`, the look's colour; anything else is ignored and the state's colours stay).
The state still reads in every look (an alert stays red), the HAT's cursor ring shows on every look and "shows only"
tiles stay quieter. `"label"` may be the user's own name for the tile. `x/layout` gives `"style"` (when not classic)
and `"accent"` (when set) back.

(1.15.3) The gateway's own web page reads the layout back: `GET /api/m/deck/x/layout` (`on`, `have`, `rev`, `presses`,
`pages` with their tiles as above); its admin may also `POST /api/m/deck/x/layout` / `x/state` (a layout tried by hand,
ZIGMon's next push replaces it).

### 25.2 A press: the gateway event `deck_press`

`{"what":"deck_press","tile":"<id>","rev":N}` (an event of the gateway, no entity). ZIGMon runs the item as a Stream Deck
key with this gateway's grants (Settings -> Devices -> the gateway -> Deck: the same capabilities, each off until allowed;
a capability's hold is the tile's `hold`), then sends the tile's new state with `POST state`. Until then the tile shows
`busy`. ZIGMon sends the states that changed every 3 s while the gateway is online.

### 25.3 Entities

`deck.presses` (sensor, the presses since boot).

### 25.4 Each tile's picture: the Stream Deck key ZIGMon drew for it (firmware 1.15.5, the ZIGMon after 5.93.6, additive)

ZIGMon draws each tile as the Stream Deck plugin draws a key - the same code (the plugin's own renderer, in a Node
helper beside ZIGMon), the same looks (all 60), the same options (colours, label, what it shows, text and element
sizes...) - at the tile's exact size in pixels, and sends the pixels:

| Call | Body / answer |
|---|---|
| `POST image` | `{"rev":N,"page":P,"tile":T,"id":"<the tile's id>","img":K,"w":W,"h":H,"y":Y,"rows":R,"fmt":"rgb565le"\|"rgb565le-rle","data":"<base64>"}` -> `{"ok":true,"done":bool}` |
| `POST image` (clear) | `{"rev":N,"page":P,"tile":T,"clear":true}` -> `{"ok":true}`: the tile drawn the gateway's own way again |

`page`/`tile` are the tile's place in the layout (from 0; an empty slot counts). A picture comes in pieces of whole rows
(a body is at most 8 KB on an ESP32): the piece with `y` 0 starts picture `img` (a number ZIGMon counts up), the next
ones carry the rows from where the last ended, all with the same `img`, `w`, `h` and `id`; the one that ends at row `h`
makes it the tile's picture, whole and at once (the old one stays shown until then). `fmt` `rgb565le`: 2 bytes a pixel,
low byte first, row by row; `rgb565le-rle`: the same pixels PackBits-packed, each piece on its own - a byte c, then c <
128: c + 1 pixels as they are, c >= 128: c - 126 times the next pixel (2..129). 409: `rev` is not the layout shown, the
place holds another tile, or a piece came out of order (start again at `y` 0); 400: a piece that is wrong; 507: no room
(an ESP32 keeps 1.5 MB of pictures in PSRAM, a Pi 8 MB). A new layout drops every picture: ZIGMon sends them again.

The picture is centred in the tile's place and cut to it; the Core2 draws a finger's press and a hold's ring over it, the
Pirate Audio HAT its cursor's ring and a press's flash. A tile with no picture is drawn as in 25.1. `GET status` and
`x/layout` add `"img":{"fmt":[...],"tiles":n,"kb":n,"max_kb":n,"in":n}` (`in`: pictures completed since the start).

The tiles' sizes ZIGMon draws at: the Core2 - `w = (320 - 6 (cols + 1)) / cols`, `h = (208 - 6 (rows - 1)) / rows`
(the grid under the status bar, 6 px apart); the Pirate Audio HAT's tiles page - at most 3 x 3, `w = (224 - 6 (cols -
1)) / cols`, `h = (176 - 6 (rows - 1)) / rows`. The key is square: ZIGMon draws it in the largest square the tile holds,
centred, the rest in the screen's background (#0d1117). A gateway before 1.15.5 answers 404 to `image` and is never sent one.


### 25.5 The microSD card's cache (deck 1.4.0, screen 1.5.0, additive)

With a card the gateway writes ZIGMon's layout (`/zigmon/deck.bin`), each finished tile picture
(`/zigmon/deck/p<page>-<tile>.pic`) and ZIGMon's screens (`/zigmon/screens.bin`) once each (to a `.tmp`, renamed;
CRC-checked when read; tile states and widget values are never written). After a restart it shows them from the card at
once and its hello says `cache: {deck: <rev>, screens: <rev>}` (only those that came from the card since the start).
An image piece may carry `sha` (ZIGMon's SHA of the key, on the piece at y = 0); `GET status` lists
`img.held: [[page, tile, sha, w, h], ...]`. ZIGMon, finding `cache.deck` equal to its revision after the gateway's
restart, does not send the layout again: it seeds what the gateway has from `img.held`, sends every tile's state and
only the pictures that changed; `cache.screens` equal: only the values. Pictures beyond the PSRAM budget may leave
PSRAM for the card (the page furthest from the one shown) and are read back when their page is shown.

## 26. Screens laid out in ZIGMon for the Raspberry Pi's Pirate Audio display (module `pirateaudio`, firmware 1.14.0 on the Pi, ZIGMon 5.93, additive)

The Pirate Audio HAT's 240 x 240 display shows the gateway's own screens (home, now playing, the deck's pages, clock,
network, system, gateway, chosen and ordered in the module's settings) and, where its list says `zigmon`, the screens
that ZIGMon lays out: each a name over a 6 x 6 grid of widgets, with X and Y able to run a ZIGMon item each. The gateway
keeps no layout across a restart: ZIGMon sends it after each hello, then each screen's values every `refresh_s`. Only a
gateway whose hello says `board: rpi-zero2w` is sent one (26.3: and an M5Stack Core2 whose hello has `pscreens`). The gateway's own admin may push the same JSON
(`POST /api/m/pirateaudio/x/screens`, `.../x/values`, `GET .../x/screens_status`), to try a layout by hand.

### 26.1 The calls (signed as every ZIGMon call; `POST|GET /zigmon/v1/m/pirateaudio/<call>`)

| Call | Body / answer |
|---|---|
| `POST screens` | `{"rev":N,"screens":[SCREEN...]}` (24 screens at most) -> `{"ok":true,"rev":N}`; 400 with `error` on anything wrong (nothing changes then) |
| `POST values` | `{"widgets":[{"id", DATA...}]}`: every widget with that id on any screen (a bad value leaves that widget as it was) -> `{"ok":true,"updated":n}`; 409 before any screens |
| `GET status` | `{"have","rev","screens","showing","presses","list":[{"id","name","widgets"}]}` |

SCREEN: `{"id"` (`[A-Za-z0-9:._-]`, 1-23, unique), `"name"` (23 bytes), `"refresh_s"` (2-3600, default 30: how often ZIGMon
sends its values), `"when"` (optional: `{"from":"HH:MM","to":"HH:MM"}` - shown only between, across midnight too, equal
= always - and/or `{"widget":"<id>", "above"|"below"|"equals": n}` or `{"widget":"<id>","alert":true}` - shown only while
that widget's number is above / below / equal, or it or one of its items is `warn` / `crit`), `"x"`, `"y"` (optional:
`{"run":"<ZIGMon item id>","label":"<hint, 15 bytes>","hold":bool}`), `"widgets":[WIDGET...]` (8 at most)`}`.

WIDGET: `{"id"` (1-23), `"kind"`, `"at":[x,y,w,h]` (cells of the 6 x 6 grid, inside it), DATA`}`; DATA (all optional):
`"label"` (31 bytes), `"value"` (text, 23 bytes, or a number), `"num"` (the number for gauge / bar / a condition), `"unit"`,
`"color"` (`text`, `dim`, `ok`, `warn`, `crit`, `info`), `"min"`, `"max"` (default 0 and 100), `"values"` (48 numbers at most,
oldest first), `"items":[{"label","value","color"}]` (8 at most), `"text"` (119 bytes), `"until"` (Unix time), `"tz_min"`
(-720..840; absent: the gateway's own time zone), `"modules"` + `"bits"` (a QR code: 21-57 modules a side, the modules
row by row, 1 = dark, as hex).

| kind | draws |
|---|---|
| `big` | the label above, the value (and unit) as large as the cell allows, in its colour |
| `gauge` | a 270 degree ring of `num` between min and max, the value inside, the label below |
| `spark` | a line of `values`, the label and the value above it |
| `bar` | the label and value, a bar of `num` between min and max |
| `list` | `items` as rows: a dot in the item's colour, its label, its value |
| `grid` | `items` as tiles: the value large, the label below, a stripe in the item's colour |
| `text` | `text`, wrapped, under the label |
| `qr` | the QR code given (ZIGMon encodes it) |
| `clock` | HH:MM in `tz_min` or the gateway's zone, the label above |
| `countdown` | the time left to `until` (days, hours, minutes; the seconds in the last day) |
| `ring` | (1.15.2) a whole ring that fills with `num` between min and max (all of it when no number and `ok`), the value and `sub` inside, the label under it |
| `state` | (1.15.2) a lamp lit in the colour (the accent if given) unless `dim`, the label (else the value) and the value; tall: the lamp above |
| `trend` | (1.15.2) the value large with an arrow (last of `values` against the first, 1 % of them counts), `sub` under it, the line of `values` below |

(1.15.2) Also in DATA: `"style"` - the widget's look, the Stream Deck plugin's names: `classic` (the default), `minimal`,
`fill`, `neon`, `split` (two-tone), `glass`, `label` (bold label), `dot` (status dot), `light`, `contrast` (high contrast);
a look not known draws as `classic`; `"accent"` (`"#rrggbb"`: the ring, line, bar, lamp or outline in it, else the state's
colour); `"sub"` (a small second line, 23 bytes: the kWh used today, the room). A gateway before 1.15.2 refuses the kinds
`ring`, `state` and `trend` (an unknown kind refuses the layout) and ignores the other three: ZIGMon sends such a gateway
`gauge`, `big` and `spark` instead and leaves the looks out. A screen of X / Y items only is sent by ZIGMon with a `state`
widget of each item (ids `_x`, `_y`).

### 26.2 A press: the gateway event `pirate_press`

`{"what":"pirate_press","screen":"<id>","button":"x"|"y","run":"<item id>","rev":N}` (an event of the gateway, no entity).
(1.15.0) `"held_ms"`: 700 when the button was held (the screen's X or Y with `"hold": true` acts only on a 0.7 s hold),
else 0. ZIGMon runs an item that asks a hold (its capability's "hold to confirm", a lock's unlock) only when it is 700;
it also sends `"hold": true` for such a button in the layout, whatever the editor said.
ZIGMon runs the item as the deck runs a tile (PROTOCOL.md 25.2): with the deck's grants for this gateway; the item's
new state comes with the screen's next values.

### 26.3 The M5Stack Core2's touch display (module `screen`, additive)

The same screens on an M5Stack Core2's 320 x 240 display, where its Screen module's list of pages (the setting
`screens`: `home`, `deck`, `zigmon`, `audio`, `gateway`, chosen and ordered; default `home,deck,zigmon,audio,gateway`)
says `zigmon`. A gateway that draws them says so in its hello:
`"pscreens":{"w":320,"h":240,"module":"screen","touch":true}` (the Pi: `{"w":240,"h":240,"module":"pirateaudio",
"touch":false}`). ZIGMon sends a Core2 its screens only when its hello has `pscreens` (an older Core2 is sent nothing,
and the sheet says why), at `POST|GET /zigmon/v1/m/<module>/<call>`: the calls, SCREEN, WIDGET and DATA of 26.1
unchanged, the module `screen` on a Core2. On the Core2 `POST screens` and `POST values` take a body of up to 64 KB
(GW_KNOWN_BODY, read into PSRAM and parsed outside the gateway's lock, nested 10 deep); every other call keeps its
8 KB. The layout (about 250 KB with 24 screens) lives in PSRAM. The gateway's own admin:
`GET /api/m/screen/x/screens_status` (26.1's status, and `"shown"`: whether `zigmon` is in its pages, `"w"`, `"h"`).

Where things are, by the display's size (pirate_screens.cpp `geoFor`; ZIGMon's editor draws the same):

| display | grid (6 x 6 cells) | top row |
|---|---|---|
| 240 x 240 (Pi) | columns of 38 px from x 6, rows of 32 px from y 30 | the name at (120, 22) |
| 320 x 240 (Core2) | columns of 52 px from x 4, rows of 33 px from y 28 (8 px left at the bottom for the page dots) | an arrow at each edge (26 px), X's chip at (30, 3) 74 x 20, Y's at (216, 3), the name between |

A widget's card is its cells less 2 px all round. The drawing is the same on both (pscr_canvas.h: the shapes pixel by
pixel as the Pi's canvas draws them); the Core2 writes its text with M5GFX's fonts (efont up to 18 px, FreeSans above).

### 26.4 Touch: a tap runs a widget's item

On a touch display (`"touch": true`) a widget may carry in WIDGET (not in DATA: `values` do not change it)
`"run":"<ZIGMon item id>"` (47 bytes, `[A-Za-z0-9:._-]`) and `"hold":bool`. ZIGMon sends them for a widget that shows one
item (`value`, `gauge`, `spark`, `bar`, `ring`, `state`, `trend`, `energy`, and the `_x` / `_y` lamps) whose item has
actions and that the deck's grants for this gateway let it run; `hold` when ZIGMon asks a hold for it (as 26.2). A
display without touch is never sent them.

On the Core2: a tap on such a widget (down and up on it, not a swipe) runs it; one with `"hold": true` runs once held
0.7 s (a ring fills meanwhile; let go earlier, nothing). X and Y are chips in the top row, tapped (or held) the same way.
The arrows at the edges, a swipe and the three buttons under the display change the page. A tap is the gateway event
`screen_press`: `{"what":"screen_press","screen":"<id>","widget":"<id>","run":"<item id>","rev":N,"held_ms":0|700}`, or
for X / Y `"button":"x"|"y"` instead of `"widget"`. ZIGMon runs it as 26.2 (`pirate_press`): the widget must be on that
screen and show that item (else 404, nothing runs), with the deck's grants, an item that asks a hold only when
`held_ms` is 700; the screen's values go back at once.

### 26.4a The Core2's display settings, power button and Battery page (module `screen` 1.4.0, additive)

The Screen module's settings now carry the Pi's (`pirateaudio`) display keys with the same meaning: `brightness` 1-100,
`dim_level` 0-50, `night_level` 0-50, `night_from` / `night_to` 0-23, `dark_after_s` 0-3600 (1.3's `dim_after_s` still
taken), `off_in_silent`, `rotate_s` 0 or 5-60, plus `rotation` "0" | "180", `power_key` bool (default true), `buzz`,
`screens` (now also `battery`; the default `home,deck,zigmon,audio,gateway,battery`), `pin_lock` (26.5). The page's
`POST /api/m/screen/x/preview` is the Pi's (`{"brightness"|"level": 0-100}`, `{"rotation": 0|180}`, `{"end": true}`; 10 s).
The rules (backlight_logic.h, shared): in use; at night the night level after 15 s untouched; after `dark_after_s`
the dimmed level (if lower); off in silent mode after 15 s; full while identifying; dark after a click of the power
button until a touch or another click. "The display sleeps" (a PIN lock engages) = `dark_after_s` passed, or dark.
`GET /api/m/screen/x/power`: `{"pmic","battery","mv","pct","pct_from":"gauge"|"voltage","charging","usb","source",
"usb_mv"?,"usb_ma"?,"sys_mv"?,"batt_ma"?,"batt_mw"?,"usb_mw"?,"chip_c"?,"eta_min"?,"eta_is":"to_full"|"left",
"eta_from":"current"|"trend","capacity_mah","every_s","h_mv":[..],"h_ma":[..|null],"h_pct":[..]}` - a key with `?` only
when the chip reads it. Entities (with a power chip): `screen.battery` (sensor, %, attrs `voltage`, `current_ma`,
`power_mw`, `usb_v`) and `screen.charging` (binary_sensor), their state sent on a change (1 %, 50 mV, charging).

### 26.5 The Core2's screen lock with a PIN (module `screen` 1.4.0, additive; off by default)

The Screen module's setting `pin_lock` (bool, default false) and a PIN set on the display itself (4-8 digits, typed
twice) lock the touch screen once the display dims or goes dark; both are needed. Locked, the display shows only the
clock and "Tap to unlock": a touch while dark only wakes it, the next tap opens the keypad; no tile, widget, X / Y, swipe,
page change or button under the display runs anything (so no `screen_press` and no deck press leave it). The right PIN
unlocks until the next sleep. Five wrong tries are free, then the keypad waits 30 s, doubling with each further wrong try
up to 600 s; the count is kept in NVS, so a restart starts the wait again. On the display (the Gateway page's "Screen
lock", or a 1.5 s press on the Home clock): the switch, set / change, remove, lock now; switching off, changing,
removing and switching on with a PIN kept ask the current PIN. Only HMAC-SHA256(salt, `"zgw-screen-pin\n"` + digits)
with a random 16-byte salt of the device is kept (core2_pinlock.h), compared in constant time, the digits wiped once
checked; the PIN never leaves the device.

The gateway's own admin: `GET /api/m/screen/x/pin_status` `{"pin_set":bool,"pin_lock":bool,"engaged":bool,
"locked":bool,"wrong_tries":N,"wait_s":N}`; `POST /api/m/screen/x/pin_remove` `{}` removes the PIN (a forgotten one):
the lock off, the tries reset, the display unlocked (logged `screen PIN lock removed by web UI`); `pin_lock` false in the
module's settings switches it off without the PIN (kept for later), `true` is refused (400) with no PIN set. ZIGMon sees
only on / off: `"pin_lock":bool` in `GET .../m/screen/status` and ", PIN lock on" in the module's overview text.

## 27. Single sign-on from ZIGMon to the web page (firmware 1.15.5, ZIGMon 5.94.0, additive)

ZIGMon's "Web page" button opens the gateway's own web page already signed in; the gateway's address typed into a
browser still asks for the admin password.

1. **The token.** `POST /zigmon/v1/sso` (signed like every call, body `{}`) answers
   `{"ok":true,"token":"<43 characters>","ttl":30}`. The token is 32 random bytes as base64url without padding
   (RFC 4648 section 5), valid 30 s, used once, kept in RAM only (never in NVS, a file or a log). At most 4 are
   outstanding: a new one evicts the oldest. With no admin password set the call answers 409. `hello` carries
   `"sso": 1` from 1.15.5 on; an older gateway answers 404 (an unknown route).
2. **The URL.** ZIGMon opens `https://<address>/#sso=<token>`, optionally `&to=<route>` (a page of the web UI such as
   `/system`). The token is in the **fragment**: a browser never sends it to a server, so it is in no server log and no
   `Referer`.
3. **The page.** On load (and on a `hashchange` to such a fragment) the web UI takes the fragment out of the address
   bar at once (`history.replaceState`, no history entry), sends `POST /api/sso {"token":"..."}` (unauthenticated,
   with the `X-Gw-Csrf` header as `/api/login`), and shows the page asked for. On any refusal it shows the password
   login with "The sign-in from ZIGMon expired; log in with the password".
4. **`POST /api/sso`.** A live token (constant-time compare over every slot, then spent) makes exactly the session a
   password login makes (the same `gws` cookie and flags, the same 4-session limit, its CSRF token in the answer:
   `{"ok":true,"csrf":"..."}`), clears the login throttle as a login does, and is logged `auth: web login via ZIGMon`.
   A wrong, used or expired token is `401 {"ok":false,"error":...,"wait":s}` and counts as a wrong password (5 free,
   then 60 s doubling up to 1 h, `429` while locked, the password login locked alike). Not paired: `409`, and the
   tokens are dropped. Unpairing and a new admin password drop every outstanding token.
5. **ZIGMon.** `POST /api/esp {"action":"sso","id":"<gateway>"}` (an administrator's, as every `/api/esp` call) answers
   `{"ok":true,"url":"https://<address>/#sso=<token>","signed_in":true,"ttl":30}` and logs at info
   `ESP32 gateway <name>: web page opened signed in by <user>` (never the token). When it cannot - not paired, switched
   off in ZIGMon, offline, a firmware before 1.15.5 (hello without `sso`, or a 404), the call failed - it answers the
   plain `https://<address>/` with `"signed_in":false` and `"why"`. The dashboard opens the tab in the click (popup
   blockers), without an opener, then sends it to the URL, and says why in a toast when it is the plain one.

## 28. Modules a board cannot run (firmware 1.15.5 on the Raspberry Pi Pico 2 W, additive)

A board whose image leaves modules out because its hardware has no part for them (or they are not ported) says so instead
of omitting them silently: GET `/api/v1/system` and GET `/api/v1/modules` carry `"unavailable": [{"id", "name", "why"}]`, and
the hello (`/zigmon/v1/hello`) carries the same list when it is not empty. Ids are module ids (`wifisniff`, `ir`, `rf433`,
`blehid`, `lightremote`, `efr32radio`, `screen`, `deck` on the Pico 2 W); `why` is a sentence for people. Readers that do not
know the key skip it; the list never names a module the gateway does register.

## 29. The microSD card's file manager (an M5Stack Core2, sdcard 1.1.0, additive)

The card in a Core2's slot (24.4.1) as a whole: every folder, not only `/sounds` and `/rec`. The same calls on the
gateway's own page (`/api/sdcard...`, session + CSRF; its System page) and for ZIGMon (`/zigmon/v1/sdcard...`, signed as
every call, its answers signed). They run outside the gateway lock; the card is mounted for 2 minutes after the last call,
also with the audio module off (then let go: no current drawn by a card nobody uses). A board without a slot answers 404
`this board has no microSD slot`; a firmware before it answers 404 `not found` (ZIGMon says: update it).

**Paths.** `"/folder/name"`, canonical: one `/` between names, each 1-99 bytes (UTF-8 kept), none of `\ : * ? " < > |` or
a control character, not `.` or `..`, not ending with a space or a dot (FAT would merge two names); 199 bytes at most.
Anything else is 400 before the card is touched. `"/"` is the root (listed, never renamed, deleted or written).

- `GET  /sdcard` -> `{card: (24.4.1's status), layout: {table: "mbr"|"superfloppy"|"gpt"|"none", sectors, parts: [{type,
  name, boot, start, sectors}], label, serial ("XXXX-XXXX"), cluster (bytes), format?: {phase, words, pct, elapsed_ms,
  written, fat, error?}}, upload_max: 16384, read_max: 12288}`. `parts` is read from the card's first sector (also when
  it does not mount: an exFAT card shows its partition). `format.phase`: `unmount`, `start`, `fat` (the file allocation
  table: `pct` 6-90 by the sectors f_mkfs wrote, counted by a write hook, against the table's size from the card's
  size), `root`, `remount`, then `done` or `failed` (`error`).
- `POST /sdcard/list {path}` -> `{path, entries: [{name, dir, size (files), mtime, odd? (a name made elsewhere that
  this manager would refuse: shown, not renamed)}], files, dirs, bytes, more}` - 1000 entries at most (`more`).
- `POST /sdcard/mkdir {path}` (its folder must exist; 409 when the name is taken).
- `POST /sdcard/rename {path, to}`: a new name or another folder (409 when `to` exists, 400 into itself, 404 when `to`'s
  folder is missing); a file the audio module plays or records is not renamed (409).
- `POST /sdcard/delete {path, recursive?}`: a file, an empty folder, or with `recursive: true` a folder with everything in
  it - in turns of 20 s at most (`partial: true`: call again); `{files, dirs, partial}`.
- `POST /sdcard/format {confirm: "FORMAT"}` -> `{busy: "formatting"}`: the whole card as FAT32 (409 while a file is open);
  poll `GET /sdcard` for its progress.
- `POST /sdcard/upload?path=<url-encoded>&offset=N&total=T[&replace=1]` with the raw bytes of one piece (16 KB at most;
  ZIGMon's signature covers the path with its query and the bytes). The pieces go to `<path>.part`, renamed to `path` when
  `offset + bytes == total` (`{got, done: true, path}`), so a broken upload never leaves half a file under its name. A
  piece whose offset is not where the `.part` file ends is 409 `{have}`: go on from there. 409 when the file exists and
  `replace` is not set, 507 when the card has no room for `total`.
- `POST /sdcard/read {path, offset, length (<= 12288)}` -> `{size, offset, length, mtime, data (base64), eof}` (ZIGMon's
  download, piece by piece).
- The page only: `POST /api/sdcard/pick {path}` then `POST /api/dl {"what":"sdcard"}` streams the file (core_download, the
  one-time link of 60 s).

**ZIGMon.** `POST /api/esp` (an administrator's): `sd_info`, `sd_list {path}`, `sd_mkdir {path}`, `sd_rename {path, to}`,
`sd_delete {path, recursive}`, `sd_format {confirm}`, `sd_upload {path, offset, total, replace, data (base64, 16 KB)}` -
the gateway's answers (no whole view). `GET /api/esp/sdfile?id=<gateway>&path=<path>[&dl=1]` streams a file to the browser
as the gateway gives it (12 KB reads; the web page's `?api=esp-sdfile`). The Audio tab lists the recordings in `/rec` with
its own (`On the card`): played and downloaded through `esp-sdfile`, deleted (`POST /api/audio {"action":"sd_delete",
gw, path}`), or copied into ZIGMon (`{"action":"sd_copy", gw, path}`: a 16 kHz mono WAV read into ZIGMon's recordings,
trigger `card`, its time from its name `rec-YYYYMMDD-HHMMSS.wav`, UTC).

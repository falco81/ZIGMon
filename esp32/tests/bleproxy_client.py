"""(Not a test of its own.) Driven by test/esp32_bleproxy.py inside a venv with aioesphomeapi: Home Assistant's ESPHome client against the
gateway's Bluetooth proxy protocol (esp32/tests/bleproxy_host.cpp, a made-up radio). Prints one line per check."""
import asyncio
import sys

from aioesphomeapi import APIClient
from aioesphomeapi.model import BluetoothProxyFeature

PORT = int(sys.argv[1])
PW = sys.argv[2] if len(sys.argv) > 2 else ''
DEV = 0xDC0000ABCDEF
bad = []


def check(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what, flush=True)
    if not ok:
        bad.append(what)


async def main():
    if PW:
        c = APIClient('127.0.0.1', PORT, 'wrong')
        refused = None
        try:
            # the client may not wait for the login's answer: the refusal comes with the next request
            await asyncio.wait_for(c.connect(login=True), 10)
            await asyncio.wait_for(c.device_info(), 5)
        except Exception as e:      # noqa: BLE001
            refused = e
        check(refused is not None and ('password' in str(refused).lower() or 'connect' in str(refused).lower()
                                       or 'auth' in type(refused).__name__.lower()), 'a wrong password is refused: %r' % refused)
        try:
            await c.disconnect(force=True)
        except Exception:           # noqa: BLE001
            pass
    c = APIClient('127.0.0.1', PORT, PW or None)
    await asyncio.wait_for(c.connect(login=True), 10)
    info = await c.device_info()
    flags = info.bluetooth_proxy_feature_flags
    check(info.name == 'zigmon-gw-test' and info.manufacturer == 'ZIGMon', 'device info: %r %r' % (info.name, info.manufacturer))
    need = (BluetoothProxyFeature.PASSIVE_SCAN | BluetoothProxyFeature.ACTIVE_CONNECTIONS | BluetoothProxyFeature.REMOTE_CACHING
            | BluetoothProxyFeature.RAW_ADVERTISEMENTS)
    check(flags & need == need, 'a Bluetooth proxy with connections, remote caching and raw advertisements: %r' % flags)
    check(info.bluetooth_mac_address == 'AA:BB:CC:00:11:23', 'its Bluetooth address: %r' % info.bluetooth_mac_address)
    ents, svcs = await c.list_entities_services()
    check(ents == [] and svcs == [], 'no entities of its own')

    free = []
    c.subscribe_bluetooth_connections_free(lambda f, lim, alloc: free.append((f, lim, list(alloc))))
    advs = []
    c.subscribe_bluetooth_le_raw_advertisements(lambda r: advs.extend(r.advertisements))
    for _ in range(50):
        if advs and free:
            break
        await asyncio.sleep(0.05)
    lock = [a for a in advs if a.address == DEV]
    check(len(advs) == 2 and lock and lock[0].rssi == -61 and lock[0].address_type == 1 and b'LOCK' in bytes(lock[0].data),
          'the advertisements, raw: %r' % [(hex(a.address), a.rssi) for a in advs])
    check(free and free[0][:2] == (1, 1), 'one connection free of one: %r' % free)

    states = []
    await c.bluetooth_device_connect(DEV, lambda conn, mtu, err: states.append((conn, mtu, err)), timeout=10,
                                     feature_flags=flags, has_cache=False, address_type=1)
    check(states and states[-1] == (True, 247, 0), 'connected through the proxy: %r' % states)
    await asyncio.sleep(0.1)
    check(free[-1][:2] == (0, 1) and free[-1][2] == [DEV], 'the connection is taken: %r' % free[-1:])
    gatt = await c.bluetooth_gatt_get_services(DEV)
    sv = {s.uuid: s for s in gatt.services}
    check(set(sv) == {'00001910-0000-1000-8000-00805f9b34fb', '0000fd50-0000-1000-8000-00805f9b34fb'}, 'services: %r' % list(sv))
    chars = {ch.uuid: ch for ch in sv['00001910-0000-1000-8000-00805f9b34fb'].characteristics}
    n = chars.get('00002b10-0000-1000-8000-00805f9b34fb')
    check(n and n.handle == 2 and n.properties == 0x10 and [d.uuid for d in n.descriptors] == ['00002902-0000-1000-8000-00805f9b34fb']
          and n.descriptors[0].handle == 4, 'the notify characteristic with its CCCD: %r' % n)
    w = chars.get('00002b11-0000-1000-8000-00805f9b34fb')
    check(w and w.handle == 5 and w.properties == 0x0C and not w.descriptors, 'the write characteristic: %r' % w)
    v4 = sv['0000fd50-0000-1000-8000-00805f9b34fb'].characteristics
    check(len(v4) == 1 and v4[0].uuid == '00000001-0000-1001-8001-00805f9b07d0', 'a 128-bit uuid: %r' % [x.uuid for x in v4])
    check(bytes(await c.bluetooth_gatt_read(DEV, 2)) == b'hi', 'read')
    try:
        await c.bluetooth_gatt_read(DEV, 99)
        check(False, 'a read the device refuses is an error')
    except Exception as e:          # noqa: BLE001
        check('10' in str(e) or 'error' in str(e).lower(), 'a read the device refuses is an error: %r' % e)
    got = []
    await c.bluetooth_gatt_start_notify(DEV, 2, lambda h, d: got.append((h, bytes(d))))
    await c.bluetooth_gatt_write_descriptor(DEV, 4, b'\x01\x00')
    await c.bluetooth_gatt_write(DEV, 5, b'\x00\x01\x02', True)
    for _ in range(40):
        if got:
            break
        await asyncio.sleep(0.05)
    check(got == [(2, b'\xa5\x00\x01\x02')], 'a write answered by a notification: %r' % got)
    await c.bluetooth_gatt_write(DEV, 5, b'\x07' * 300, False)       # a long write without response
    await c.bluetooth_device_disconnect(DEV)
    check(states[-1][0] is False, 'disconnected: %r' % states[-1:])
    await asyncio.sleep(0.1)
    check(free[-1][:2] == (1, 1), 'the connection free again: %r' % free[-1:])
    # a device that does not answer: an error, the slot back
    st2 = []
    try:
        await c.bluetooth_device_connect(0x112233445566, lambda conn, mtu, err: st2.append((conn, mtu, err)), timeout=5,
                                         feature_flags=flags, has_cache=False, address_type=0)
    except Exception:               # noqa: BLE001
        pass
    await asyncio.sleep(0.1)
    check(st2 and st2[-1][0] is False and free[-1][:2] == (1, 1), 'a failed connection: %r, %r' % (st2, free[-1:]))
    await c.disconnect()
    print('ALL GOOD' if not bad else '%d FAILED' % len(bad), flush=True)


asyncio.run(main())

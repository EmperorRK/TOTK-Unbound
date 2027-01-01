"""Unit tests for installer/companion/api_servers.py (invite parsing, local server start/stop, My servers)."""
import base64
import os
import shutil
import socket
import sys
import tempfile
import time
import zipfile
import zlib
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from installer.companion import api_servers, coop_sync, modlist, mods, server


def test_parse_invite():
    assert api_servers.parse_invite('totk-coop://100.64.0.5:5578') == ('100.64.0.5', 5578)
    assert api_servers.parse_invite('192.168.1.10:6000') == ('192.168.1.10', 6000)
    assert api_servers.parse_invite('my-nas.local') == ('my-nas.local', 5578)
    for bad in ('', 'host:99999', 'host:0', 'bad host:5578'):
        try:
            api_servers.parse_invite(bad)
            raise AssertionError(f'should fail: {bad!r}')
        except ValueError:
            pass


def test_my_address():
    """Linux often knows its own name only as 127.0.1.1: then the system's routes have to say it."""
    from unittest import mock
    from ipaddress import ip_address
    for own_name, ways, wanted in (
            ('127.0.1.1', {'192.0.2.1': '192.168.1.20'}, '192.168.1.20'),
            ('127.0.1.1', {'192.0.2.1': '192.168.1.20', '100.100.100.100': '100.64.0.5'}, '100.64.0.5'),
            ('192.168.1.20', {}, '192.168.1.20'), ('127.0.1.1', {}, '127.0.0.1')):
        with mock.patch.object(api_servers.socket, 'getaddrinfo', lambda *_: [(0, 0, 0, '', (own_name, 0))]), \
                mock.patch.object(api_servers, '_way_out', lambda to: ip_address(ways[to]) if to in ways else None):
            assert api_servers.my_address() == wanted, (own_name, ways)


def test_status_list():
    def probe(line):
        with mock.patch.object(socket, 'create_connection') as connect:
            sock = connect.return_value.__enter__.return_value
            sock.recv.side_effect = [b'S\t13\t4\t1\t2\nM\t00000000\t', line.encode() + b'\n', b'']
            return api_servers.probe_server('localhost', 5578, read_list=True)

    vanilla = dict(format=modlist.FORMAT, version=1, name='Co-op', mods=[], coop_mods_hash='00000000')
    encoded = api_servers._encode_list(vanilla)
    assert probe(encoded)['manifest']['mods'] == []
    for bad in (
        'not base64', encoded[:-4], encoded + encoded, 'a' * 30001,
        base64.b64encode(zlib.compress(b' ' * (256 * 1024 + 1))).decode(),
        api_servers._encode_list(dict(vanilla, coop_mods_hash='12345678')),
        api_servers._encode_list(dict(vanilla, mods=[{'name': '../escape', 'fingerprint': 'a'}])),
        api_servers._encode_list(dict(vanilla, mods=[{'name': 'Different', 'fingerprint': 'a'}])),
    ):
        status = probe(bad)
        assert status['online'] and status['manifest'] is None


def check_shared_server(app, root):
    """A real dedicated server, separate installs and a local stand-in for the GameBanana archive."""
    from coop_wire import Wire
    host, guest = app.install, root / 'guest'
    rel = 'romfs/Actor/item.bin'
    for install, name in ((host, 'Shared'), (guest, 'Solo')):
        item = install / 'mods' / name / rel
        item.parent.mkdir(parents=True)
        item.write_bytes(b'item')
        (install / 'totk-install.json').write_text('{"version":"1.4.3"}')
    modlist.remember_source(host, 'Shared', {'mod': 12, 'file': 34})
    (guest / 'totk-coop-server.exe').touch()
    client = server.App(root / 'guest-state', install=guest)
    address = '127.0.0.1:5592'
    api_servers._add(client, {}, {'address': address})
    try:
        code, result = api_servers._start(app, {}, {'name': 'Test', 'port': 5592, 'share_mods': True})
        assert code == 200 and result['local']['share_mods']
        for _ in range(30):
            probe = api_servers.probe_server('127.0.0.1', 5592)
            if probe['online']:
                break
            time.sleep(.05)
        assert probe['shares_mods'] and 'manifest' not in probe
        code, data = api_servers._room_mods(client, {}, {'id': address})
        assert code == 200 and not data['invalid']
        manifest = data['manifest']
        assert manifest['name'] == 'Test' and manifest['mods'][0]['source'] == {'mod': 12, 'file': 34}
        assert 'manifest' not in api_servers._load_book(client)[0]
        plan = coop_sync.compare(guest, manifest)['approval_plan']
        assert [d['name'] for d in plan['downloads']] == ['Shared']
        assert not (guest / 'mods/Shared').exists()

        def download(info, file_id, folder, progress):
            assert file_id == 34
            path = Path(folder) / 'shared.zip'
            with zipfile.ZipFile(path, 'w') as archive:
                archive.write(host / 'mods/Shared' / rel, 'Shared/' + rel)
            return path

        result = coop_sync.apply_sync(guest, manifest, room_id=address, approved=True, download_approved=True,
                                      gb_mod=lambda mid: {'name': 'Shared'}, gb_download=download)
        assert result['ok'], result
        assert mods.order_and_disabled(guest) == (['Shared', 'Solo'], {'Solo'})
        active = result['coop_session']['coop_mods_hash']
        assert active == manifest['coop_mods_hash']
        assert api_servers._use(client, {}, {'address': address})[0] == 200
        assert 'coop_mode = join' in (guest / 'totk.ini').read_text(encoding='utf-8')
        for check, expected in [('00000000', b'X mods'), (active, b'~ready')]:
            with socket.create_connection(('127.0.0.1', 5592), timeout=3) as sock:
                wire = Wire(sock, f'~proto 13 m={check}'.encode())
                assert wire.recv(8192).startswith(expected)
        coop_sync.restore_profile(guest)
        assert 'coop_mode = join' not in (guest / 'totk.ini').read_text(encoding='utf-8')
        assert mods.order_and_disabled(guest) == (['Solo', 'Shared'], {'Shared'})
    finally:
        api_servers._stop(app, {}, {})


def test_lifecycle():
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        state, install = root / 'state', root / 'install'
        state.mkdir(); install.mkdir()
        app = server.App(state, install=install)

        code, data = api_servers._add(app, {}, {'name': 'NAS', 'address': 'totk-coop://127.0.0.1:5590'})
        assert code == 200 and data['id'] == '127.0.0.1:5590'

        # An install without the server program has no online co-op: nothing turns it on there.
        code, data = api_servers._use(app, {}, {'address': '127.0.0.1:5590'})
        assert code == 400 and not (install / 'totk.ini').exists()
        assert not api_servers._view(app, {'probe': ['0']}, {})[1]['available']
        program = install / 'totk-coop-server.exe'
        program.write_bytes(b'')
        (install / 'totk.ini').write_text('[online]\ncoop_room_code = HYRULE-4829\n'
                                          'TOTK_COOP_ROOM_CODE = OTHER-1234\ncoop_broker = example.test\n',
                                          encoding='utf-8-sig')
        code, data = api_servers._use(app, {}, {'address': '127.0.0.1:5590'})
        assert code == 200
        ini_text = (install / 'totk.ini').read_text(encoding='utf-8')
        assert 'coop_room_code' not in ini_text.lower() and 'coop_broker = example.test' in ini_text
        assert 'coop_mode = join' in ini_text and 'coop_host = 127.0.0.1' in ini_text and 'coop_port = 5590' in ini_text

        code, data = api_servers._view(app, {'probe': ['0']}, {})
        assert code == 200 and len(data['servers']) == 1 and data['servers'][0]['name'] == 'NAS'

        code, _ = api_servers._remove(app, {}, {'id': '127.0.0.1:5590'})
        assert code == 200
        assert api_servers._load_book(app) == []
        assert api_servers._room_mods(app, {}, {'id': '127.0.0.1:5590'})[0] == 404

        # If a compiled server binary is passed as argv[1], verify real start -> status probe -> stop.
        if len(sys.argv) > 1 and Path(sys.argv[1]).is_file():
            shutil.copy2(sys.argv[1], install / 'totk-coop-server.exe')
            with mock.patch.dict(os.environ, {'TOTK_COOP_MOD_LIST': 'unused'}):
                code, res = api_servers._start(app, {}, {'name': 'Test', 'port': 5592, 'players': 6, 'password': 'pw'})
            assert code == 200 and res['local']['running']
            for _ in range(30):
                p = api_servers.probe_server('127.0.0.1', 5592, timeout=0.5)
                if p['online']:
                    break
                time.sleep(0.05)
            assert p['online'] and p['limit'] == 6, p
            assert not p.get('shares_mods')
            app.ever_connected, app.last_client = True, time.monotonic() - 999
            assert not app.should_exit()   # the server ends with this process
            code, res = api_servers._stop(app, {}, {})
            assert code == 200 and not res['local']['running']
            assert app.should_exit()
            check_shared_server(app, root)


if __name__ == '__main__':
    test_parse_invite()
    test_my_address()
    test_status_list()
    test_lifecycle()
    print('coop_servers_api_test: ok')

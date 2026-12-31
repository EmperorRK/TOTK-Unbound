"""Unit tests for installer/companion/api_servers.py (invite parsing, local server start/stop, My servers)."""
import shutil
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from installer.companion import api_servers, server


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
        code, data = api_servers._use(app, {}, {'address': '127.0.0.1:5590'})
        assert code == 200
        ini_text = (install / 'totk.ini').read_text(encoding='utf-8')
        assert 'coop_mode = join' in ini_text and 'coop_host = 127.0.0.1' in ini_text and 'coop_port = 5590' in ini_text

        code, data = api_servers._view(app, {'probe': ['0']}, {})
        assert code == 200 and len(data['servers']) == 1 and data['servers'][0]['name'] == 'NAS'

        code, _ = api_servers._remove(app, {}, {'id': '127.0.0.1:5590'})
        assert code == 200
        assert api_servers._load_book(app) == []

        # If a compiled server binary is passed as argv[1], verify real start -> status probe -> stop.
        if len(sys.argv) > 1 and Path(sys.argv[1]).is_file():
            shutil.copy2(sys.argv[1], install / 'totk-coop-server.exe')
            code, res = api_servers._start(app, {}, {'name': 'Test', 'port': 5592, 'players': 6, 'password': 'pw'})
            assert code == 200 and res['local']['running']
            for _ in range(30):
                p = api_servers.probe_server('127.0.0.1', 5592, timeout=0.5)
                if p['online']:
                    break
                time.sleep(0.05)
            assert p['online'] and p['limit'] == 6, p
            app.ever_connected, app.last_client = True, time.monotonic() - 999
            assert not app.should_exit()   # the server ends with this process
            code, res = api_servers._stop(app, {}, {})
            assert code == 200 and not res['local']['running']
            assert app.should_exit()


if __name__ == '__main__':
    test_parse_invite()
    test_lifecycle()
    print('coop_servers_api_test: ok')

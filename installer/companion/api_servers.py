"""Run a local totk-coop-server and track bookmarked servers ('My servers') from the Companion launcher."""
import base64
import concurrent.futures
import ipaddress
import json
import os
import re
import socket
import subprocess
import time
import zlib
from pathlib import Path

from . import coop_sync, modlist, play
from .api_mods import _guard, _install
from .server import route

_HOST_RE = re.compile(r'^[A-Za-z0-9._:\-\[\]]{1,128}$')
_MAX_LIST = 256 * 1024
_MAX_ENCODED = 30000  # one Windows environment variable and one line in the 64 KiB status reply


def _server_exe(install):
    if not install:
        return None
    for name in ('totk-coop-server.exe', 'totk-coop-server'):
        p = Path(install) / name
        if p.is_file():
            return p
    return None


def _book_path(app):
    return Path(app.state) / 'coop-servers.json'


def _load_book(app):
    p = _book_path(app)
    if not p.is_file():
        return []
    try:
        data = json.loads(p.read_text(encoding='utf-8'))
        return data if isinstance(data, list) else []
    except (OSError, ValueError):
        return []


def _save_book(app, items):
    p = _book_path(app)
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text(json.dumps(items, indent=2) + '\n', encoding='utf-8')


def parse_invite(text):
    """Parse 'totk-coop://host:port', 'host:port', or bare 'host' (defaults to port 5578)."""
    s = (text or '').strip()
    if s.lower().startswith('totk-coop://'):
        s = s[len('totk-coop://'):].strip().rstrip('/')
    if not s:
        raise ValueError('Enter a server address or invite link (for example 100.64.0.5:5578).')
    if ':' in s and not (s.startswith('[') and s.endswith(']')):
        host, port_s = s.rsplit(':', 1)
        try:
            port = int(port_s)
        except ValueError as e:
            raise ValueError('Port must be a number from 1 to 65535.') from e
    else:
        host, port = s, 5578
    host = host.strip()
    if not _HOST_RE.match(host):
        raise ValueError('Invalid host address.')
    if port < 1 or port > 65535:
        raise ValueError('Port must be a number from 1 to 65535.')
    return host, port


def _encode_list(manifest):
    raw = json.dumps(manifest, ensure_ascii=False, separators=(',', ':')).encode('utf-8')
    encoded = base64.b64encode(zlib.compress(raw)).decode('ascii')
    if len(raw) > _MAX_LIST or len(encoded) > _MAX_ENCODED:
        raise coop_sync.Refused('This list is too big to share over the status port. Export a .totkmods file instead.')
    return encoded


def _decode_list(room_hash, encoded):
    """Only pass checked fields to the review panel. The unauthenticated status port can send arbitrary data."""
    if len(encoded) > _MAX_ENCODED:
        raise ValueError('Oversized mod list')
    stream = zlib.decompressobj()
    raw = stream.decompress(base64.b64decode(encoded, validate=True), _MAX_LIST + 1)
    if len(raw) > _MAX_LIST or not stream.eof or stream.unused_data:
        raise ValueError('Invalid compressed mod list')
    checked = coop_sync.parse_manifest(json.loads(raw.decode('utf-8')))
    required = [m['name'] for m in checked['mods'] if not m['textures_only']]
    if (room_hash != checked['coop_mods_hash'] or room_hash != coop_sync.coop_mods_hash(required)
            or any(not m['fingerprint'] for m in checked['mods'])):
        raise ValueError('Incomplete or inconsistent mod list')
    json.dumps(checked, ensure_ascii=False).encode('utf-8')  # reject unpaired surrogates before replying
    return dict(checked, format=modlist.FORMAT, version=modlist.VERSION)


def probe_server(host, port, timeout=1.0, *, read_list=False):
    """Query status port (port + 1) and measure connect latency. Never raises."""
    out = {'online': False, 'ping_ms': None, 'players': [], 'limit': None, 'proto': None}
    t0 = time.monotonic()
    try:
        with socket.create_connection((host, port + 1), timeout=timeout) as sock:
            out['ping_ms'] = int((time.monotonic() - t0) * 1000)
            data = bytearray()
            while True:
                sock.settimeout(max(0, t0 + timeout - time.monotonic()))
                b = sock.recv(8192)
                if not b:
                    break
                data.extend(b)
                if len(data) > 65536:
                    return out
        for line in data.decode('utf-8', errors='replace').split('\n'):
            parts = line.split('\t')
            if parts[0] == 'S' and len(parts) >= 3:
                out['online'] = True
                out['proto'] = int(parts[1])
                out['limit'] = int(parts[2])
            elif parts[0] == 'p' and len(parts) >= 6:
                out['players'].append({'id': int(parts[1]), 'name': parts[5] or f'Player {parts[1]}', 'map': parts[4]})
            elif parts[0] == 'M' and out['online']:
                out['shares_mods'] = True
                if read_list:
                    try:
                        _, room_hash, encoded = parts
                        out['manifest'] = _decode_list(room_hash, encoded)
                    except (ValueError, RecursionError, zlib.error, coop_sync.Refused):
                        out['manifest'] = None
                    break
    except (OSError, ValueError, OverflowError):
        pass
    return out


def _way_out(target):
    """The address this PC would send from to reach target, or None. Asks the system's routes; nothing is sent."""
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.connect((target, 9))
            return ipaddress.ip_address(s.getsockname()[0])
    except (OSError, ValueError):
        return None


def my_address():
    """The address friends use for this PC: Tailscale's (100.64.0.0/10) when it has one, else the home network's."""
    try:
        found = [ipaddress.ip_address(a[4][0]) for a in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET)]
    except (OSError, ValueError):
        found = []
    # Many Linux systems know their own name only as 127.0.1.1. The first is Tailscale's own service, the second any address outside
    found += [a for a in map(_way_out, ('100.100.100.100', '192.0.2.1')) if a]
    found = [a for a in found if not a.is_loopback and not a.is_link_local and not a.is_unspecified]
    tailscale = [a for a in found if a in ipaddress.ip_network('100.64.0.0/10')]
    return str((tailscale or found or [ipaddress.ip_address('127.0.0.1')])[0])


def _local_state(app):
    proc = app.data.get('coop_server')
    cfg = app.data.get('coop_server_cfg') or {}
    running = bool(proc and proc.poll() is None)
    if not running and proc is not None:
        app.data['coop_server'] = None
    info = {
        'running': running,
        'name': cfg.get('name', 'My Co-op Server'),
        'port': cfg.get('port', 5578),
        'players': cfg.get('players', 4),
        'has_password': bool(cfg.get('has_password')),
        'share_mods': bool(cfg.get('share_mods')),
        'invite': f"totk-coop://{cfg.get('host', '127.0.0.1')}:{cfg.get('port', 5578)}" if running else '',
        'status': probe_server('127.0.0.1', cfg.get('port', 5578), timeout=0.5) if running else None,
    }
    return info


@route('GET', '/api/servers')
@_guard
def _view(app, query, body):
    install = _install(app)
    exe = _server_exe(install)
    book = _load_book(app)
    probe_flag = (query.get('probe') or ['1'])[0] != '0'
    enriched = []
    if book and probe_flag:
        with concurrent.futures.ThreadPoolExecutor(max_workers=min(8, len(book))) as ex:
            futs = [ex.submit(probe_server, e['host'], int(e['port']), 1.0) for e in book]
            for e, f in zip(book, futs):
                enriched.append(dict(e, probe=f.result()))
    else:
        enriched = [dict(e, probe=None) for e in book]
    return 200, {
        'available': exe is not None,
        'local': _local_state(app),
        'servers': enriched,
    }


@route('POST', '/api/servers/mods')
@_guard
def _room_mods(app, query, body):
    # Recheck at join time. A saved address can now be running a different room.
    entry = next((e for e in _load_book(app) if e['id'] == body.get('id')), None)
    if not entry:
        return 404, {'error': 'This server is no longer saved.'}
    status = probe_server(entry['host'], entry['port'], timeout=3.0, read_list=True)
    return 200, {'manifest': status.get('manifest'), 'invalid': 'manifest' in status and not status['manifest']}


@route('POST', '/api/servers/start')
@_guard
def _start(app, query, body):
    install = _install(app)
    exe = _server_exe(install)
    if not exe:
        return 400, {'error': 'totk-coop-server is not in this install folder.'}
    proc = app.data.get('coop_server')
    if proc and proc.poll() is None:
        return 400, {'error': 'Your server is already running.'}
    name = str(body.get('name', 'My Co-op Server')).strip()[:48] or 'My Co-op Server'
    try:
        port, players = int(body.get('port', 5578)), int(body.get('players', 4))
    except (TypeError, ValueError):
        return 400, {'error': 'Port and player limit must be numbers.'}
    try:
        stronger = [int(body.get(key) or 0) for key in ('enemy_health', 'enemy_damage')]
    except (TypeError, ValueError):
        return 400, {'error': 'Enemy health and damage must be numbers.'}
    password = str(body.get('password', ''))
    mods_hash = str(body.get('mods_hash', '')).strip()[:16]
    if port < 1 or port > 65533:   # the status and control ports are the next two
        return 400, {'error': 'Port must be between 1 and 65533.'}
    if players < 2 or players > 8:
        return 400, {'error': 'Player limit must be between 2 and 8.'}
    if not all(0 <= percent <= 200 for percent in stronger):
        return 400, {'error': 'Enemy health and damage must be between 0 and 200 %.'}
    state_dir = Path(install) / 'coop-server-world'
    state_dir.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ)
    env.pop('TOTK_COOP_MOD_LIST', None)
    share_mods = body.get('share_mods') is True
    if share_mods:
        manifest = coop_sync.export_manifest(install, room_name=name)
        coop_sync.parse_manifest(manifest)
        mods_hash = manifest['coop_mods_hash']
        env['TOTK_COOP_MOD_LIST'] = _encode_list(manifest)
    if password:
        env['TOTK_COOP_PASSWORD'] = password
    else:
        env.pop('TOTK_COOP_PASSWORD', None)
    if mods_hash:
        env['TOTK_COOP_MODS_HASH'] = mods_hash
    cmd = [
        str(exe),
        '--port', str(port),
        '--players', str(players),
        '--enemy-health', str(stronger[0]),
        '--enemy-damage', str(stronger[1]),
        '--state-dir', str(state_dir),
        '--stdin-control',
    ]
    creationflags = getattr(subprocess, 'CREATE_NO_WINDOW', 0)
    proc = subprocess.Popen(
        cmd,
        cwd=str(install),
        env=env,
        stdin=subprocess.PIPE,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        creationflags=creationflags,
    )
    app.data['coop_server'] = proc
    app.data['coop_server_cfg'] = {
        'name': name,
        'port': port,
        'players': players,
        'has_password': bool(password),
        'share_mods': share_mods,
        'host': my_address(),
    }
    return 200, {'ok': True, 'local': _local_state(app)}


@route('POST', '/api/servers/stop')
@_guard
def _stop(app, query, body):
    proc = app.data.get('coop_server')
    if proc and proc.poll() is None:
        try:
            if proc.stdin:
                proc.stdin.write(b'stop\n')
                proc.stdin.flush()
                proc.stdin.close()
            proc.wait(timeout=5)
        except (OSError, subprocess.TimeoutExpired):
            proc.terminate()
    app.data['coop_server'] = None
    return 200, {'ok': True, 'local': _local_state(app)}


@route('POST', '/api/servers/add')
@_guard
def _add(app, query, body):
    try:
        host, port = parse_invite(str(body.get('address', '')))
    except ValueError as e:
        return 400, {'error': str(e)}
    name = str(body.get('name', '')).strip()[:48] or f'{host}:{port}'
    book = _load_book(app)
    sid = f'{host}:{port}'
    book = [e for e in book if e.get('id') != sid]
    book.insert(0, {'id': sid, 'name': name, 'host': host, 'port': port})
    _save_book(app, book[:32])
    return 200, {'ok': True, 'id': sid}


@route('POST', '/api/servers/remove')
@_guard
def _remove(app, query, body):
    sid = str(body.get('id', ''))
    book = [e for e in _load_book(app) if e.get('id') != sid]
    _save_book(app, book)
    return 200, {'ok': True}


@route('POST', '/api/servers/use')
@_guard
def _use(app, query, body):
    install = _install(app)
    if not _server_exe(install):   # the page is hidden there too: its game has no online co-op
        return 400, {'error': 'This install has no online co-op.'}
    try:
        host, port = parse_invite(str(body.get('address', '')))
    except ValueError as e:
        return 400, {'error': str(e)}
    # runtime/coop_session.c join gives a room code precedence over the address we just checked.
    text, bom = play._read_ini(install)
    for key, value in (('online_tab', '1'), ('coop_mode', 'join'), ('coop_room_code', ''),
                       ('coop_host', host), ('coop_port', str(port))):
        text = play._put(text, key, value, 'online')
    play._write_ini(install, text, bom)
    return 200, {'ok': True, 'host': host, 'port': port}

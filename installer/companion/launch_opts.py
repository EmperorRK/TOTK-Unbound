"""In-app Launch Options Editor, Wrapper Command, Update Channel, and Custom Discord App ID.

Stores user-configured launch environment variables, CLI flags, and an optional wrapper command
(e.g. `gamemoderun mangohud %command%`) in `<install>/launch-options.json`, while syncing
`discord_app_id` and `update_channel` to `totk.ini` so both the game and self-updater use them.

Passing `--no-launch-flags` (or safe_start) bypasses all stored env vars, flags, and wrapper
commands for safe recovery.
"""
from __future__ import annotations

import os
import re
import shlex
from pathlib import Path

from .. import ini
from . import paths
from .manager import Refused

FILE_NAME = 'launch-options.json'
CHANNELS = ('stable', 'nightly')
DEFAULT_DISCORD_APP_ID = '1582617832770904104'

_ENV_KEY_RE = re.compile(r'^[A-Za-z_][A-Za-z0-9_]*$')
_DISCORD_ID_RE = re.compile(r'^\d{1,20}$')

# Curated autocomplete catalog with descriptions (merged with totk.ini.example keys at runtime).
BUILTIN_CATALOG: tuple[dict[str, str], ...] = (
    {'key': 'TOTK_DEV_CONSOLE', 'default': '0', 'values': '0|1',
     'desc': 'Enable the Quake-style in-game developer console (toggled with `).'},
    {'key': 'TOTK_BENCH_HIDE', 'default': '0', 'values': '0|1',
     'desc': 'Show a spoiler-free dark progress cover during benchmarks.'},
    {'key': 'TOTK_BENCH_MUTE', 'default': '0', 'values': '0|1',
     'desc': 'Mute game audio while a benchmark is running.'},
    {'key': 'TOTK_UPDATE_CHANNEL', 'default': 'stable', 'values': 'stable|nightly',
     'desc': 'Update channel for in-game and companion updates (stable or nightly).'},
    {'key': 'TOTK_DISCORD_APP_ID', 'default': DEFAULT_DISCORD_APP_ID, 'values': '',
     'desc': 'Custom Discord Application ID for Rich Presence (numeric snowflake).'},
    {'key': 'TOTK_VK_VALIDATION', 'default': '0', 'values': '0|1',
     'desc': 'Enable Vulkan validation layers for debugging graphics issues.'},
    {'key': 'TOTK_TRACE', 'default': '', 'values': 'perf,sched,fs',
     'desc': 'Comma-separated runtime trace categories (perf, sched, fs).'},
    {'key': 'TOTK_FPS_LIMIT', 'default': '60', 'values': '30|40|60|90|120|144|360|display',
     'desc': 'Override the frame rate limit.'},
    {'key': 'TOTK_SHADOW', 'default': '0', 'values': '0|1',
     'desc': 'Force shadow storage for CPU-visible Vulkan pools.'},
    {'key': 'TOTK_PERF_OVERLAY', 'default': 'off', 'values': 'off|fps|full|pipeline',
     'desc': 'Performance HUD overlay mode.'},
    {'key': 'MANGOHUD', 'default': '1', 'values': '0|1',
     'desc': 'Enable MangoHud overlay on Linux.'},
    {'key': 'VK_INSTANCE_LAYERS', 'default': '', 'values': '',
     'desc': 'Explicit Vulkan instance layers to load.'},
    {'key': 'SDL_VIDEODRIVER', 'default': '', 'values': 'wayland|x11',
     'desc': 'Override the SDL3 video backend on Linux.'},
    {'key': 'DXVK_HUD', 'default': '', 'values': 'fps|full',
     'desc': 'External HUD hint if wrapped with a Vulkan layer.'},
)

KNOWN_FLAGS: tuple[dict[str, str], ...] = (
    {'flag': '-dev', 'desc': 'Enable the in-game developer console (toggled with `).'},
    {'flag': '--no-launch-flags', 'desc': 'Ignore saved launch options and wrapper command (safe recovery).'},
    {'flag': '--seconds', 'desc': 'Run for N game seconds and exit (takes a number).'},
)


def _path(install: Path) -> Path:
    return Path(install) / FILE_NAME


def _read_ini_key(install: Path, key: str) -> str:
    ini_path = Path(install) / 'totk.ini'
    if not ini_path.is_file():
        return ''
    pat = re.compile(rf'^\s*(?:totk_)?{re.escape(key)}\s*=\s*(.*?)\s*$', re.I)
    found = ''
    for line in ini_path.read_text(encoding='utf-8-sig', errors='replace').splitlines():
        m = pat.match(line)
        if m:
            found = m.group(1).strip().strip('"')
    return found


def _write_ini_keys(install: Path, updates: dict[str, tuple[str, str]]) -> None:
    ini_path = Path(install) / 'totk.ini'
    raw = ini_path.read_bytes() if ini_path.is_file() else b''
    bom = raw.startswith(b'\xef\xbb\xbf')
    text = raw.decode('utf-8-sig', errors='replace') if raw else ''
    for key, (val, section) in updates.items():
        active = re.compile(rf'^\s*(?:totk_)?{re.escape(key)}\s*=', re.I)
        lines = text.splitlines()
        at = [i for i, line in enumerate(lines) if active.match(line)]
        drop = set(at if not val else at[:-1])
        text = ''.join(line + '\n' for i, line in enumerate(lines) if i not in drop)
        if val:
            text = ini.set_key(text, key, val, section=section)
    tmp = ini_path.with_name(ini_path.name + '.launch-tmp')
    tmp.write_bytes((b'\xef\xbb\xbf' if bom else b'') + text.encode('utf-8'))
    os.replace(tmp, ini_path)


def load(install: Path) -> dict:
    """Load launch options, wrapper command, update channel, and custom Discord App ID."""
    install = Path(install)
    data = paths.read_json(_path(install)) or {}
    env_rows = []
    for item in data.get('env') or []:
        if isinstance(item, dict) and isinstance(item.get('key'), str) and _ENV_KEY_RE.match(item['key']):
            env_rows.append({
                'key': item['key'],
                'value': str(item.get('value', '')),
                'enabled': bool(item.get('enabled', True)),
            })
    flags = [str(f) for f in (data.get('flags') or []) if isinstance(f, str) and f.strip()]
    wrapper = str(data.get('wrapper') or '').strip()

    ini_channel = _read_ini_key(install, 'update_channel').lower()
    channel = ini_channel if ini_channel in CHANNELS else str(data.get('update_channel') or 'stable').lower()
    if channel not in CHANNELS:
        channel = 'stable'

    ini_discord = _read_ini_key(install, 'discord_app_id')
    discord_app_id = ini_discord if _DISCORD_ID_RE.match(ini_discord) else str(data.get('discord_app_id') or '')
    if discord_app_id and not _DISCORD_ID_RE.match(discord_app_id):
        discord_app_id = ''

    return {
        'format': 1,
        'env': env_rows,
        'flags': flags,
        'wrapper': wrapper,
        'update_channel': channel,
        'discord_app_id': discord_app_id,
    }


def save(install: Path, payload: dict) -> dict:
    """Validate and save launch options, syncing update_channel and discord_app_id to totk.ini."""
    install = Path(install)
    if not isinstance(payload, dict):
        raise Refused('Launch options must be a JSON object.')

    env_rows = []
    seen_keys: set[str] = set()
    for item in payload.get('env') or []:
        if not isinstance(item, dict):
            raise Refused('Each environment entry must be an object with key and value.')
        key = str(item.get('key') or '').strip()
        if not key:
            continue
        if not _ENV_KEY_RE.match(key):
            raise Refused(f'Invalid environment variable name: {key!r}')
        if key in seen_keys:
            raise Refused(f'Duplicate environment variable: {key}')
        seen_keys.add(key)
        env_rows.append({
            'key': key,
            'value': str(item.get('value', '')),
            'enabled': bool(item.get('enabled', True)),
        })

    flags = []
    for raw_flag in payload.get('flags') or []:
        s = str(raw_flag or '').strip()
        if s:
            flags.append(s)

    wrapper = str(payload.get('wrapper') or '').strip()
    if wrapper:
        try:
            shlex.split(wrapper, posix=(os.name != 'nt'))
        except ValueError as e:
            raise Refused(f'Wrapper command has invalid quoting: {e}') from None

    channel = str(payload.get('update_channel') or 'stable').strip().lower()
    if channel not in CHANNELS:
        raise Refused(f'Update channel must be one of: {", ".join(CHANNELS)}')

    discord_app_id = str(payload.get('discord_app_id') or '').strip()
    if discord_app_id and not _DISCORD_ID_RE.match(discord_app_id):
        raise Refused('Discord Application ID must be 1 to 20 digits (or empty for default).')

    out = {
        'format': 1,
        'env': env_rows,
        'flags': flags,
        'wrapper': wrapper,
        'update_channel': channel,
        'discord_app_id': discord_app_id,
    }
    paths.write_json(_path(install), out)
    _write_ini_keys(install, {
        'update_channel': (channel if channel != 'stable' else '', 'updates'),
        'discord_app_id': (discord_app_id, 'discord'),
    })
    return out


def catalog(install: Path | None = None) -> dict:
    """Autocomplete catalog of known env vars and CLI flags with descriptions."""
    items = {entry['key']: dict(entry) for entry in BUILTIN_CATALOG}
    example_paths = [Path(__file__).resolve().parents[2] / 'totk.ini.example']
    if install:
        example_paths.insert(0, Path(install) / 'build-kit' / 'totk.ini.example')
        example_paths.insert(0, Path(install) / 'totk.ini.example')

    for p in example_paths:
        if not p.is_file():
            continue
        pending_comment = ''
        for line in p.read_text(encoding='utf-8', errors='replace').splitlines():
            stripped = line.strip()
            m = re.match(r'^#?\s*([a-z][a-z0-9_]*)\s*=\s*(.*)$', stripped)
            if m:
                env_key = 'TOTK_' + m.group(1).upper()
                if env_key not in items:
                    items[env_key] = {
                        'key': env_key,
                        'default': m.group(2).strip(),
                        'values': '',
                        'desc': pending_comment or f'Override totk.ini key {m.group(1)}.',
                    }
                pending_comment = ''
            elif stripped.startswith('#') and not stripped.startswith('##'):
                note = stripped.lstrip('#').strip()
                if note and not note.startswith('['):
                    pending_comment = note
            else:
                pending_comment = ''
        break

    return {
        'env': [items[k] for k in sorted(items)],
        'flags': list(KNOWN_FLAGS),
        'channels': list(CHANNELS),
        'default_discord_app_id': DEFAULT_DISCORD_APP_ID,
    }


def build_launch(
    install: Path,
    exe: Path,
    *,
    base_env: dict[str, str] | None = None,
    extra_args: list[str] | None = None,
    no_launch_flags: bool = False,
) -> tuple[list[str], dict[str, str]]:
    """Build (argv, env) for launching the game, applying wrapper command and launch options unless bypassed."""
    env = dict(os.environ if base_env is None else base_env)
    args = [str(exe)]
    if extra_args:
        args.extend(extra_args)

    if no_launch_flags:
        return args, env

    opts = load(install)
    for row in opts['env']:
        if row['enabled']:
            env[row['key']] = row['value']
    if opts['discord_app_id']:
        env.setdefault('TOTK_DISCORD_APP_ID', opts['discord_app_id'])
    if opts['flags']:
        args.extend(opts['flags'])

    wrapper = opts['wrapper']
    if wrapper:
        parts = shlex.split(wrapper, posix=(os.name != 'nt'))
        if '%command%' in parts:
            idx = parts.index('%command%')
            args = parts[:idx] + args + parts[idx + 1:]
        else:
            args = parts + args

    return args, env

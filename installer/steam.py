"""One-click Add to Steam: read and write Steam's binary shortcuts.vdf without third-party dependencies.

Discovers Steam userdata/<account_id>/config/shortcuts.vdf on Windows and Linux, computes Steam's
deterministic non-Steam AppID (CRC-32 of exe + appname with high bit set), backs up the existing
shortcuts.vdf, and inserts or updates the TOTK: Unbound entry without disturbing other shortcuts.
"""
from __future__ import annotations

import os
import shutil
import struct
import sys
import zlib
from pathlib import Path

VDF_MAP = 0x00
VDF_STR = 0x01
VDF_INT = 0x02
VDF_END = 0x08


class VdfError(Exception):
    """Malformed binary VDF data."""


# ---- Binary VDF reader / writer

def _read_cstr(data: bytes, pos: int) -> tuple[str, int]:
    end = data.find(b'\x00', pos)
    if end < 0:
        raise VdfError('unterminated string in binary VDF')
    return data[pos:end].decode('utf-8', errors='replace'), end + 1


def _parse_map(data: bytes, pos: int) -> tuple[dict, int]:
    out: dict = {}
    n = len(data)
    while pos < n:
        kind = data[pos]
        pos += 1
        if kind == VDF_END:
            return out, pos
        key, pos = _read_cstr(data, pos)
        if kind == VDF_MAP:
            val, pos = _parse_map(data, pos)
        elif kind == VDF_STR:
            val, pos = _read_cstr(data, pos)
        elif kind == VDF_INT:
            if pos + 4 > n:
                raise VdfError('truncated int32 in binary VDF')
            val = struct.unpack_from('<I', data, pos)[0]
            pos += 4
        else:
            raise VdfError(f'unsupported binary VDF type byte: 0x{kind:02x}')
        out[key] = val
    return out, pos


def loads_vdf(data: bytes) -> dict:
    """Parse Steam binary shortcuts.vdf bytes into a nested dict."""
    if not data:
        return {'shortcuts': {}}
    parsed, _ = _parse_map(data, 0)
    if 'shortcuts' not in parsed or not isinstance(parsed['shortcuts'], dict):
        parsed = {'shortcuts': {}}
    return parsed


def _encode_map(obj: dict, buf: bytearray) -> None:
    for key, val in obj.items():
        kbytes = str(key).encode('utf-8') + b'\x00'
        if isinstance(val, dict):
            buf.append(VDF_MAP)
            buf.extend(kbytes)
            _encode_map(val, buf)
        elif isinstance(val, int) and not isinstance(val, bool):
            buf.append(VDF_INT)
            buf.extend(kbytes)
            buf.extend(struct.pack('<I', val & 0xFFFFFFFF))
        else:
            buf.append(VDF_STR)
            buf.extend(kbytes)
            buf.extend(str(val).encode('utf-8') + b'\x00')
    buf.append(VDF_END)


def dumps_vdf(obj: dict) -> bytes:
    """Serialize a nested dict into Steam binary shortcuts.vdf bytes."""
    buf = bytearray()
    _encode_map(obj, buf)
    return bytes(buf)


def steam_appid(exe: str, app_name: str) -> int:
    """Steam's signed/unsigned 32-bit non-Steam shortcut AppID."""
    key = (exe + app_name).encode('utf-8')
    return (zlib.crc32(key) | 0x80000000) & 0xFFFFFFFF


# ---- Steam discovery

def find_steam_roots() -> list[Path]:
    """Return candidate Steam installation directories on this machine."""
    roots: list[Path] = []
    if sys.platform == 'win32':
        try:
            import winreg
            for hive, sub in (
                (winreg.HKEY_CURRENT_USER, r'Software\Valve\Steam'),
                (winreg.HKEY_LOCAL_MACHINE, r'SOFTWARE\WOW6432Node\Valve\Steam'),
                (winreg.HKEY_LOCAL_MACHINE, r'SOFTWARE\Valve\Steam'),
            ):
                try:
                    with winreg.OpenKey(hive, sub) as k:
                        val, _ = winreg.QueryValueEx(k, 'SteamPath')
                        if val:
                            roots.append(Path(val))
                except OSError:
                    continue
        except ImportError:
            pass
        for default in (
            Path(os.environ.get('PROGRAMFILES(X86)', r'C:\Program Files (x86)')) / 'Steam',
            Path(os.environ.get('PROGRAMFILES', r'C:\Program Files')) / 'Steam',
        ):
            roots.append(default)
    else:
        home = Path.home()
        for candidate in (
            home / '.local' / 'share' / 'Steam',
            home / '.steam' / 'steam',
            home / '.steam' / 'root',
            home / '.var' / 'app' / 'com.valvesoftware.Steam' / '.local' / 'share' / 'Steam',
        ):
            roots.append(candidate)

    seen: set[Path] = set()
    out: list[Path] = []
    for r in roots:
        try:
            rp = r.resolve()
        except OSError:
            continue
        if rp not in seen and (rp / 'userdata').is_dir():
            seen.add(rp)
            out.append(rp)
    return out


def discover_shortcut_files(steam_root: Path | None = None, user_id: str | None = None) -> list[Path]:
    """Find Steam userdata/<uid>/config/shortcuts.vdf paths (existing or creatable for each user)."""
    roots = [Path(steam_root).resolve()] if steam_root else find_steam_roots()
    out: list[Path] = []
    for root in roots:
        ud = root / 'userdata'
        if not ud.is_dir():
            continue
        for entry in sorted(ud.iterdir()):
            if not entry.is_dir() or not entry.name.isdigit() or entry.name == '0':
                continue
            if user_id and entry.name != str(user_id):
                continue
            out.append(entry / 'config' / 'shortcuts.vdf')
    return out


def add_shortcut(
    install: Path,
    *,
    app_name: str = 'TOTK: Unbound',
    launch_options: str = '',
    shortcuts_file: Path | None = None,
    steam_root: Path | None = None,
    user_id: str | None = None,
    tags: tuple[str, ...] = ('TOTK: Unbound',),
    dry_run: bool = False,
) -> dict:
    """Add or update a non-Steam shortcut for the game in Steam's shortcuts.vdf."""
    install = Path(install).resolve()
    exe = install / ('totk.exe' if os.name == 'nt' else 'totk')
    if not exe.is_file():
        raise FileNotFoundError(f'Game executable not found: {exe}')

    targets = [Path(shortcuts_file).resolve()] if shortcuts_file else discover_shortcut_files(steam_root, user_id)
    if not targets:
        raise FileNotFoundError('No Steam userdata folder found. Start Steam once or pass --shortcuts-file.')

    exe_quoted = f'"{exe}"'
    start_dir_quoted = f'"{install}"'
    icon_path = install / ('totk.ico' if os.name == 'nt' else 'runtime/totk.png')
    icon_str = str(icon_path) if icon_path.is_file() else str(exe)
    aid = steam_appid(exe_quoted, app_name)

    entry = {
        'appid': aid,
        'AppName': app_name,
        'Exe': exe_quoted,
        'StartDir': start_dir_quoted,
        'icon': icon_str,
        'ShortcutPath': '',
        'LaunchOptions': launch_options,
        'IsHidden': 0,
        'AllowDesktopConfig': 1,
        'AllowOverlay': 1,
        'OpenVR': 0,
        'Devkit': 0,
        'DevkitGameID': '',
        'DevkitOverrideAppID': 0,
        'LastPlayTime': 0,
        'FlatpakAppID': '',
        'tags': {str(i): tag for i, tag in enumerate(tags)},
    }

    updated_files: list[str] = []
    actions: list[str] = []
    for vdf_path in targets:
        data = loads_vdf(vdf_path.read_bytes()) if vdf_path.is_file() else {'shortcuts': {}}
        shortcuts = data.setdefault('shortcuts', {})
        match_key = None
        for idx, existing in shortcuts.items():
            if not isinstance(existing, dict):
                continue
            if existing.get('AppName') == app_name or existing.get('Exe') == exe_quoted:
                match_key = idx
                break
        if match_key is not None:
            shortcuts[match_key].update(entry)
            actions.append('updated')
        else:
            next_idx = str(max((int(k) for k in shortcuts if str(k).isdigit()), default=-1) + 1)
            shortcuts[next_idx] = entry
            actions.append('added')

        if not dry_run:
            vdf_path.parent.mkdir(parents=True, exist_ok=True)
            if vdf_path.is_file():
                shutil.copy2(vdf_path, vdf_path.with_suffix('.vdf.bak'))
            tmp = vdf_path.with_suffix('.vdf.tmp')
            tmp.write_bytes(dumps_vdf(data))
            os.replace(tmp, vdf_path)
        updated_files.append(str(vdf_path))

    return {
        'ok': True,
        'app_name': app_name,
        'appid': aid,
        'exe': str(exe),
        'launch_options': launch_options,
        'dry_run': dry_run,
        'files': updated_files,
        'actions': actions,
    }

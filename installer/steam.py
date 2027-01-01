"""Put the game into Steam's library as a non-Steam game.

Steam keeps those in userdata/<account>/config/shortcuts.vdf, a binary list with the player's other shortcuts in it. It is
only written when it could be read to its last byte and comes out the same when nothing changes, so what this program does
not know cannot be lost; the file as it was before the first change stays beside it as shortcuts.vdf.before-totk. Steam
reads the list when it starts.
"""
import os
import struct
import sys
import zlib
from pathlib import Path

NAME = 'TOTK: Unbound'
MAP, TEXT, NUMBER, END = 0, 1, 2, 8     # the kinds of values in these files


class VdfError(Exception):
    """shortcuts.vdf is not what this program knows."""


def loads(data):
    """The nested dicts of a shortcuts.vdf. Text keeps bytes that are not UTF-8 as surrogates."""
    at = 0

    def text():
        nonlocal at
        end = data.index(b'\0', at)
        value, at = data[at:end].decode('utf-8', 'surrogateescape'), end + 1
        return value

    def values():
        nonlocal at
        out = {}
        while (kind := data[at]) != END:
            at += 1
            key = text()
            if key in out:
                raise VdfError(f'{key} is there twice')
            if kind == MAP:
                out[key] = values()
            elif kind == TEXT:
                out[key] = text()
            elif kind == NUMBER:
                out[key] = struct.unpack_from('<I', data, at)[0]
                at += 4
            else:
                raise VdfError(f'a value of kind {kind}')
        at += 1
        return out
    try:
        out = values()
    except (IndexError, ValueError, struct.error) as error:
        raise VdfError('it ends too early') from error
    if at != len(data):
        raise VdfError('there is something behind its end')
    return out


def dumps(values):
    out = b''
    for key, value in values.items():
        name = key.encode('utf-8', 'surrogateescape') + b'\0'
        if isinstance(value, dict):
            out += bytes([MAP]) + name + dumps(value)
        elif isinstance(value, int):
            out += bytes([NUMBER]) + name + struct.pack('<I', value)
        else:
            out += bytes([TEXT]) + name + value.encode('utf-8', 'surrogateescape') + b'\0'
    return out + bytes([END])


def steam_folders():
    if sys.platform == 'win32':
        import winreg
        try:
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r'Software\Valve\Steam') as key:
                return [Path(winreg.QueryValueEx(key, 'SteamPath')[0])]
        except OSError:
            return []
    home = Path.home()
    return [home / '.local/share/Steam', home / '.steam/steam', home / '.var/app/com.valvesoftware.Steam/.local/share/Steam']


def find_shortcuts():
    """That of the account Steam used last, or None. The file itself may not be there yet."""
    used = [path for folder in steam_folders() for path in folder.glob('userdata/[1-9]*/config/localconfig.vdf')]
    return max(used, key=lambda path: path.stat().st_mtime).with_name('shortcuts.vdf') if used else None


def with_game(shortcuts, folder, exe, launch_options):
    """shortcuts with the game in them. One that starts this exe keeps its name, its artwork (that hangs on appid) and
    what the player set in Steam. Returns whether it was there before."""
    icon = folder / 'totk.ico'
    place = {'Exe': f'"{exe}"', 'StartDir': f'"{folder}"', 'icon': str(icon if icon.is_file() else exe)}
    if launch_options is not None:
        place['LaunchOptions'] = launch_options
    for entry in shortcuts.values():
        if not isinstance(entry, dict):
            raise VdfError('a shortcut without values')
        names = {key.lower(): key for key in entry}     # Steam has written them in either case over the years
        there = entry.get(names.get('exe'))
        if isinstance(there, str) and os.path.normcase(there.strip('"')) == os.path.normcase(str(exe)):
            entry.update({names.get(key.lower(), key): value for key, value in place.items()})
            return True
    number = max((int(key) for key in shortcuts if key.isdigit()), default=-1) + 1
    shortcuts[str(number)] = {
        'appid': zlib.crc32((place['Exe'] + NAME).encode()) | 1 << 31, 'AppName': NAME, 'Exe': place['Exe'],
        'StartDir': place['StartDir'], 'icon': place['icon'], 'ShortcutPath': '', 'LaunchOptions': launch_options or '',
        'IsHidden': 0, 'AllowDesktopConfig': 1, 'AllowOverlay': 1, 'OpenVR': 0, 'Devkit': 0, 'DevkitGameID': '',
        'DevkitOverrideAppID': 0, 'LastPlayTime': 0, 'FlatpakAppID': '', 'tags': {}}
    return False


def add_shortcut(install, launch_options=None, shortcuts_file=None, dry_run=False):
    """Add the game in install, or bring its shortcut to this folder. launch_options None leaves those that are there."""
    folder = Path(install).resolve()
    exe = folder / ('totk.exe' if os.name == 'nt' else 'totk')
    path = Path(shortcuts_file) if shortcuts_file else find_shortcuts()
    if not path:
        raise VdfError('Steam was not found, or nobody has signed in to it on this PC yet.')
    old = path.read_bytes() if path.is_file() else None
    try:
        values = loads(old) if old else {'shortcuts': {}}
        root = next((key for key in values if key.lower() == 'shortcuts'), None)
        if root is None or not isinstance(values[root], dict) or (old and dumps(values) != old):
            raise VdfError('it holds something unknown')
        was_there = with_game(values[root], folder, exe, launch_options)
    except VdfError as error:
        raise VdfError(f"Steam's list of shortcuts was left alone because it could not be read: {error} ({path})") from None
    if not dry_run:
        path.parent.mkdir(parents=True, exist_ok=True)
        before = path.with_name(path.name + '.before-totk')
        if old and not before.exists():
            before.write_bytes(old)
        new = path.with_name(path.name + '.new')
        new.write_bytes(dumps(values))
        os.replace(new, path)
    return {'file': str(path), 'was_there': was_there}

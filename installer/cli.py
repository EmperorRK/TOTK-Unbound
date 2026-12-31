"""The game folder from a terminal or a script, without a window.

    python -m installer.cli [--dir FOLDER] [--json] COMMAND ...

    setup              install the game or bring it to this release (the options of installer/core/command.py)
    shaders            status, clear or prepare: make the shaders that setup --skip-shaders left out
    run                start the game with the profile in use, as the Companion does
    status             what is installed
    verify             read the game's code and data and compare their checksums
    settings           list, get, set or unset the lines of totk.ini
    saves              list the profiles, choose one, or back up its save
    log                the end of totk.log
    update             whether there is a newer release
    add-to-steam       put the game into Steam's library

The folder is --dir, else the game folder this release's build kit lies in, else the current one.
With --json every line on the output is one object with "event": progress and problem while something runs, and at the
end result (with what was asked for) or error (with "message"). The exit code is 0 when it worked, 1 when it did not, and
2 for a wrong command line; setup also has 3 for a stop, and run --wait passes on the game's own.
"""
import argparse
import hashlib
import json
import re
import shutil
import sys
from pathlib import Path

from . import steam, updatecheck
from .companion import manager, mods, play, profiles, startset
from .core import buildparts, command, find, window
from .core.engine import read_json

ROOT = Path(__file__).resolve().parents[1]
KEY = re.compile(r'[a-z][a-z0-9_]*')


class Trouble(Exception):
    """What went wrong, in words for the player."""


def game_folder(given):
    if given:
        return Path(given).resolve()
    return ROOT.parent if ROOT.name == 'build-kit' else Path.cwd()


def installed(folder):
    if not play.exe_of(folder).is_file():
        raise Trouble(f'There is no game in {folder}. Name its folder with --dir.')
    return folder


def release_of(folder):
    for path in (folder / 'build-kit/VERSION', ROOT / 'VERSION'):
        if path.is_file():
            return updatecheck.display_version(path.read_text(encoding='utf-8').strip())
    return ''


def profile_named(folder, name):
    entries = play.load(folder)
    for entry in (*(e for e in entries if e['id'] == name), *(e for e in entries if e['name'].casefold() == name.casefold())):
        return entry
    raise Trouble(f'There is no profile called {name}.')


# ---- the commands: each returns (fields of the result, text) or an exit code when it has said everything itself

def setup(args, say):
    return command.run(args, args.dir, lambda line: print(line, flush=True))


def shaders(args, say):
    folder, made = installed(args.dir), [args.dir / name for name in buildparts.Shaders.outputs]
    if args.action == 'prepare':
        nothing = dict.fromkeys(('base', 'update', 'keys', 'firmware', 'lang', 'jobs'))
        return command.run(argparse.Namespace(**nothing, dlss=False, fsr=False, json=args.json), folder,
                           lambda line: print(line, flush=True))
    if args.action == 'clear':
        with play.locked(folder):       # neither the game nor Setup is using them
            for path in made:
                path.unlink(missing_ok=True)
            shutil.rmtree(folder / 'shader-cache', ignore_errors=True)
        return {}, 'The prepared shaders are gone. "shaders prepare" makes them again; the game also makes them as it plays.'
    ready = all(path.is_file() for path in made)
    cache = folder / 'shader-cache'
    size = sum(p.stat().st_size for p in cache.rglob('*') if p.is_file()) if cache.is_dir() else 0
    return {'prepared': ready, 'bytes': size}, \
        f'{"Prepared" if ready else "Not prepared"}, {size / (1 << 20):.0f} MB'


def run(args, say):
    folder = installed(args.dir)
    if args.profile:
        play.select(folder, profile_named(folder, args.profile)['id'])
    more = [*(['-dev'] if args.dev else []), *args.more]
    if args.safe and more:
        raise Trouble('A safe start takes no other options.')
    game = play.safe_start(folder) if args.safe else \
        play.start(folder, no_launch_flags=args.no_launch_flags, extra_args=more)
    if not args.wait:
        return {'pid': game.pid}, f'Started (process {game.pid})'
    say({'event': 'started', 'pid': game.pid}, f'Started (process {game.pid})')
    code = game.wait()
    say({'event': 'result', 'ok': code == 0, 'exit_code': code}, f'The game ended with exit code {code}')
    return code


def status(args, say):
    folder = args.dir
    ready, record = play.exe_of(folder).is_file(), read_json(folder / 'totk-install.json')
    here = play.current(folder, play.load(folder)) if ready else None
    data = folder / 'romfs'
    out = {'folder': str(folder), 'ready': ready, 'release': release_of(folder) if ready else '',
           'game_version': record.get('version') or '', 'data_folder': str(data.resolve()) if data.exists() else '',
           'profile': here['name'] if here else '', 'running': ready and play.running(folder),
           'building': ready and play.building(folder),
           'shaders_prepared': all((folder / name).is_file() for name in buildparts.Shaders.outputs)}
    if not ready:
        return out, f'There is no game in {folder}'
    return out, '\n'.join((
        f'Folder:    {folder}', f'Release:   {out["release"]}', f'Game:      {out["game_version"]}',
        f'Data:      {out["data_folder"] or "missing"}', f'Profile:   {out["profile"] or "a folder of its own (profile_dir)"}',
        f'Shaders:   {"prepared" if out["shaders_prepared"] else "not prepared"}',
        f'Now:       {"running" if out["running"] else "being built" if out["building"] else "not running"}'))


def verify(args, say):
    folder = installed(args.dir)
    found = window.installed(folder)
    if not found:
        raise Trouble('Setup has not recorded which game version this is.')
    want = find.expected(found['version'])
    # main.npdm holds the maker's signature and differs between equally good dumps
    files = [(f'exefs/{name}', digest) for name, digest in want['exefs_sha256'].items() if name != 'main.npdm']
    files.append(('romfs/romfs.bin', want['romfs']['sha256']))
    bad, done, told = [], 0, -1
    total = sum((folder / name).stat().st_size for name, _ in files if (folder / name).is_file()) or 1
    for name, digest in files:
        sha = hashlib.sha256()
        try:
            with open(folder / name, 'rb', buffering=0) as f:
                while block := f.read(8 << 20):
                    sha.update(block)
                    done += len(block)
                    if args.json and done * 100 // total > told:
                        told = done * 100 // total
                        say({'event': 'progress', 'part': 'verify', 'progress': round(done / total, 3), 'message': name}, '')
        except OSError as error:
            bad.append({'file': name, 'reason': error.strerror or str(error)})
            continue
        if sha.hexdigest() != digest:
            bad.append({'file': name, 'reason': 'its content is not the one of the game'})
    if bad:
        say({'event': 'result', 'ok': False, 'game_version': found['version'], 'bad': bad},
            '\n'.join(f'{b["file"]}: {b["reason"]}' for b in bad) + '\nRun Setup again with your game files to repair it.')
        return 1
    return {'game_version': found['version'], 'bad': []}, f'The code and data of {found["version"]} are complete.'


def settings(args, say):
    folder, key = installed(args.dir), (args.key or '').lower().removeprefix('totk_')
    if args.action != 'list' and not KEY.fullmatch(key):
        raise Trouble('Name the setting, for example fps_limit.')
    if args.action == 'list':
        path = folder / 'totk.ini'
        text = path.read_text(encoding='utf-8-sig') if path.is_file() else ''
        names = [m.group(1).lower() for line in text.splitlines() if (m := re.match(r'\s*(?:totk_)?(\w+)\s*=', line, re.I))]
        now = {k: v for k, v in startset.values(text, dict.fromkeys(names)).items() if v}
        return {'settings': now}, '\n'.join(f'{k} = {v}' for k, v in sorted(now.items())) or 'Everything is at its default.'
    if args.action == 'get':
        value = play.setting(folder, key)
        return {'key': key, 'value': value or None}, value or f'{key} is at its default.'
    value = args.value if args.action == 'set' else ''
    if args.action == 'set' and (not value or '\n' in value or '\r' in value):
        raise Trouble('Give the value on one line, for example: settings set fps_limit 60')
    play.put_setting(folder, key, value, startset.section(key))
    return {'key': key, 'value': value or None}, f'{key} = {value}' if value else f'{key} is at its default.'


def saves(args, say):
    folder = installed(args.dir)
    if args.action == 'select':
        if not args.name:
            raise Trouble('Name the profile.')
        entry = profile_named(folder, args.name)
        play.select(folder, entry['id'])
        return {'id': entry['id'], 'name': entry['name']}, f'The game now starts with {entry["name"]}.'
    if args.action == 'backup':
        entry = profile_named(folder, args.name) if args.name else None
        place = play.folder_of(folder, entry) if entry else profiles.profile_of(folder)
        users = profiles.users_in(place)
        if not users:
            raise Trouble(f'There is no save in {place}.')
        active = profiles.active_user(place)
        name = manager.snapshot(place, active if active in users else users[0])
        return {'backup': name, 'profile_folder': str(place)}, f'Backed up as {name} in {place / "save-backup"}'
    rows = play.view(folder)['profiles']
    return {'profiles': rows}, '\n'.join(f'{"*" if r["current"] else " "} {r["id"]:10} {r["name"]}  {r["path"]}' for r in rows)


def log(args, say):
    path = args.dir / 'logs/totk.log'
    if not path.is_file():
        raise Trouble(f'There is no log yet: {path}')
    lines = path.read_text(encoding='utf-8', errors='replace').splitlines()
    lines = lines[-args.lines:] if args.lines else lines
    return {'path': str(path), 'lines': lines}, '\n'.join(lines)


def update(args, say):
    here, new = release_of(installed(args.dir)), updatecheck.latest_release()
    is_new = updatecheck.newer(here, new['version'])
    return {'installed': here, 'latest': new['version'], 'available': is_new, 'url': new['url']}, \
        f'{new["version"]} is out, you have {here}: {new["url"]}' if is_new else f'{here} is the latest release.'


def add_to_steam(args, say):
    done = steam.add_shortcut(installed(args.dir), args.launch_options, args.shortcuts_file, args.dry_run)
    return done, f'{"Would change" if args.dry_run else "Changed"} {done["file"]}. Close Steam and start it again to see the game.'


# ---- the command line

def parser():
    both = argparse.ArgumentParser(add_help=False)      # these two may stand before or after the command
    both.add_argument('--dir', default=argparse.SUPPRESS, help='the game folder')
    both.add_argument('--json', action='store_true', default=argparse.SUPPRESS, help='one JSON object a line in place of text')
    ap = argparse.ArgumentParser(prog='python -m installer.cli', description=__doc__.splitlines()[0], parents=[both],
                                 epilog='docs/installer.md has examples.')
    sub = ap.add_subparsers(dest='command', required=True, metavar='COMMAND')

    def add(name, work, words):
        one = sub.add_parser(name, parents=[both], help=words, description=words, conflict_handler='resolve')
        one.set_defaults(work=work)
        return one
    one = add('setup', setup, 'install the game or bring it to this release')
    command.add_options(one)
    one = add('shaders', shaders, 'the shaders made ready before the game starts')
    one.add_argument('action', choices=('status', 'prepare', 'clear'))
    one = add('run', run, 'start the game')
    one.add_argument('--profile', help='choose this profile first, by name or id')
    one.add_argument('--safe', action='store_true', help='no mods, plain picture settings, a copy of the save')
    one.add_argument('--no-launch-flags', action='store_true', help="leave out the Companion's launch options")
    one.add_argument('--dev', action='store_true', help='with the developer console (the key left of 1)')
    one.add_argument('--wait', action='store_true', help="wait for the game to end and pass on its exit code")
    one.add_argument('more', nargs='*', help='after --: options for the game itself')
    add('status', status, 'what is installed')
    add('verify', verify, "compare the game's code and data with their checksums")
    one = add('settings', settings, 'the lines of totk.ini')
    one.add_argument('action', choices=('list', 'get', 'set', 'unset'))
    one.add_argument('key', nargs='?')
    one.add_argument('value', nargs='?')
    one = add('saves', saves, 'profiles and save backups')
    one.add_argument('action', choices=('list', 'select', 'backup'))
    one.add_argument('name', nargs='?', help='a profile; backup without it takes the one in use')
    one = add('log', log, 'the end of totk.log')
    one.add_argument('--lines', type=int, default=80, help='how many, 0 for all')
    add('update', update, 'whether there is a newer release')
    one = add('add-to-steam', add_to_steam, "put the game into Steam's library")
    one.add_argument('--launch-options', help="Steam's launch options for it, for example -dev")
    one.add_argument('--shortcuts-file', type=Path, help='this shortcuts.vdf instead of those Steam has here')
    one.add_argument('--dry-run', action='store_true', help='only say what would change')
    return ap


def main(argv=None):
    ap = parser()
    args = ap.parse_args(argv)
    args.json = getattr(args, 'json', False)
    args.dir = game_folder(getattr(args, 'dir', None))
    if args.work is setup:
        command.check_options(ap, args)
    if hasattr(sys.stdout, 'reconfigure'):
        sys.stdout.reconfigure(encoding='utf-8', errors='replace')

    def say(fields, text):
        if args.json:
            print(json.dumps(fields), flush=True)
        elif text:
            print(text, flush=True)
    try:
        done = args.work(args, say)
    except (Trouble, manager.Refused, mods.Refused, steam.VdfError, OSError, ValueError) as error:
        if args.json:
            say({'event': 'error', 'ok': False, 'message': str(error)}, '')
        else:
            print(error, file=sys.stderr)
        return 1
    if isinstance(done, int):
        return done
    fields, text = done
    say({'event': 'result', 'ok': True, **fields}, text)
    return 0


if __name__ == '__main__':
    sys.exit(main())

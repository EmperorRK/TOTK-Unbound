"""Launch options: what the Companion and installer/cli.py start the game with besides the game itself.

<install>/launch-options.json holds {"env": [{"key", "value", "enabled"}], "flags": text, "wrapper": text}. All of it is
empty until the player fills it in. The game does not read the file, so a start from Steam, a shortcut or totk.exe itself
goes without; a safe start and --no-launch-flags go without on purpose, for a game that no longer starts with them.
"""
import os
import re
from pathlib import Path

from . import paths
from .manager import Refused

FILE_NAME = 'launch-options.json'
COMMAND = '%command%'
NAME = re.compile(r'[A-Za-z_][A-Za-z0-9_]*')
WORD = re.compile(r'''(?:[^\s"']+|"[^"]*"|'[^']*')+''')


def split(text):
    """The words of a command line. Quotes keep spaces together; a backslash is an ordinary character, as in a Windows
    path."""
    if WORD.sub('', text).strip():
        raise Refused(f'A quote is not closed in: {text}')
    return [re.sub(r'''"([^"]*)"|'([^']*)\'''', lambda m: m[1] if m[1] is not None else m[2], word) for word in WORD.findall(text)]


def load(install):
    """What is stored; anything a hand-edited file has wrong is left out."""
    stored = paths.read_json(Path(install) / FILE_NAME)
    stored = stored if isinstance(stored, dict) else {}
    rows = [row for row in stored.get('env') or () if isinstance(row, dict) and NAME.fullmatch(str(row.get('key') or ''))]
    return {'env': [{'key': row['key'], 'value': str(row.get('value', '')), 'enabled': row.get('enabled') is not False}
                    for row in rows],
            **{key: stored[key] if isinstance(stored.get(key), str) else '' for key in ('flags', 'wrapper')}}


def save(install, wanted):
    rows, names = [], set()
    for row in wanted.get('env') or ():
        key, value = str(row.get('key') or '').strip(), str(row.get('value') or '')
        if not key and not value:
            continue
        if not NAME.fullmatch(key):
            raise Refused(f'This is not a name for a variable: {key or "(empty)"}')
        if '\0' in value:
            raise Refused(f'{key} has a character that cannot be used.')
        if key.upper() in names:
            raise Refused(f'{key} is there twice.')
        names.add(key.upper())
        rows.append({'key': key, 'value': value, 'enabled': row.get('enabled') is not False})
    out = {'env': rows, **{key: str(wanted.get(key) or '').strip() for key in ('flags', 'wrapper')}}
    for key in ('flags', 'wrapper'):
        split(out[key])
    paths.write_json(Path(install) / FILE_NAME, out)
    return out


def apply(install, command, env):
    """(command, env) with the launch options in them. The wrapper is a program to start the game through; the game's own
    command line goes where it says %command%, or behind it."""
    options = load(install)
    env = {**env, **{row['key']: row['value'] for row in options['env'] if row['enabled']}}
    command, wrapper = [*command, *split(options['flags'])], split(options['wrapper'])
    if COMMAND in wrapper:
        at = wrapper.index(COMMAND)
        return [*wrapper[:at], *command, *wrapper[at + 1:]], env
    return [*wrapper, *command], env

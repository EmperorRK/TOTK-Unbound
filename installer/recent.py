"""What the last setup on this account used: the install folder, the game files, the keys and the firmware folder. The next
setup fills them in, and the Companion finds the game and the keys by them.

It is a convenience: with the file gone, unreadable or read-only, everything works as on a first start."""
from __future__ import annotations

import json
import os
import sys
from pathlib import Path

from . import state

ENV = 'TOTK_SETUP_RECENT'   # another place for the file; the tests set it
FILES = ('base', 'update', 'keys')

# What has to be at a recorded place for it to be offered again
THERE = {'dest': lambda place: os.path.isfile(os.path.join(place, state.NAME)),
         **dict.fromkeys(FILES, os.path.isfile), 'firmware': os.path.isdir}


def path() -> Path:
    if named := os.environ.get(ENV):
        return Path(named)
    if sys.platform == 'win32':
        folder, parts = os.environ.get('LOCALAPPDATA'), ('AppData', 'Local', 'TotK Recomp')
    else:
        folder, parts = os.environ.get('XDG_STATE_HOME'), ('.local', 'state', 'totk-recomp')
    return (Path(folder) if folder else Path.home().joinpath(*parts[:2])) / parts[2] / 'setup.json'


def read() -> dict[str, str]:
    """Everything recorded, also what is gone by now."""
    try:
        found = json.loads(path().read_bytes())
    except (OSError, ValueError):
        found = None
    return {name: found[name] for name in THERE if isinstance(found.get(name), str)} if isinstance(found, dict) else {}


def load() -> dict[str, str]:
    """What is recorded and still there."""
    return {name: place for name, place in read().items() if os.path.isabs(place) and THERE[name](place)}


def save(dest: Path | str, sources: dict | None = None) -> None:
    """Records dest, and each of sources (a name of THERE: its path) that is there. A source not given keeps its last place."""
    record = {**read(), 'dest': os.path.abspath(dest)}
    for name in THERE.keys() - {'dest'}:
        given = (sources or {}).get(name)
        place = os.path.abspath(given.strip()) if isinstance(given, str) and given.strip() else ''
        if place and THERE[name](place):
            record[name] = place
    file = path()
    new = file.with_name(file.name + '.tmp')   # beside it, then in its place: a reader never sees half a file
    try:
        file.parent.mkdir(parents=True, exist_ok=True)
        new.write_text(json.dumps({'format': 1, **record}), encoding='utf-8')
        new.replace(file)
    except OSError:
        pass

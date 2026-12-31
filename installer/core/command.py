"""Setup without a window.

    python -m installer.core.command --dest FOLDER [--base FILE --update FILE --keys FILE] [--firmware FOLDER]
                                     [--lang CODE] [--dlss] [--fsr] [--data-dir FOLDER] [--skip-shaders] [--json]
    python -m installer.core.command --launcher-prepare [the same without --dest]

A first install needs the three game files; a folder with a game in it is brought to this release without them. The second
form is what RecompLauncher runs: the game goes into game/ beside the release's files, and the lines on the output are the
ones it reads (docs/installer.md):

    progress <0..1> <text>          what is done of the whole and what is worked on
    progress 1 Already built        nothing had to be made
    wrong-input <id> <text>         a file Setup cannot use, by its id in recomplauncher.json
    anything else                   warnings and errors for the player

With --json every line is one object instead: {"event": "progress", "part", "progress", "message"}, {"event": "problem",
"reason", "message", "input"} or, last and only when the game is there, {"event": "result", "ok", "message", "folder"}.

The exit code is 0 when the game is there, 1 when something went wrong, 2 for a wrong command line, 3 after a stop.
"""
import argparse
import json
import signal
import sys
import threading
import time
from pathlib import Path

from ..companion import paths
from . import buildparts, checks, window
from .engine import read_json

SAY_EVERY = 1.0     # seconds between two lines about the same part
# How long the parts of a first install take beside each other, roughly; a part that is not named counts as 1
SHARES = {'data': 20, 'translate': 14, 'compile': 26, 'patches': 4, 'prompts': 10, 'shaders': 16, 'verify': 2, 'mods': 6, 'zgw': 8}


class Quiet(window.Rebuild):
    """Setup's work with lines instead of a page. It touches no shortcuts and leaves the window's choices alone."""

    def __init__(self, state, folder, language=None, extras=()):
        super().__init__(state, folder, start=False)
        self.known = self.found
        if language:
            self.language = language
        for name in extras:
            self.extras[name] = True

    def choose_files(self, files):
        """The files the player gave. Without them, or when they are not all there, a game in the folder needs none."""
        given = {kind: path for kind, path in files.items() if path}
        if self.known and len(given) < 3:
            return None
        self.page, language = 'start', self.language
        self.look(list(given.values()))
        self.language = language
        if not self.problem:
            return None
        reason, file = self.problem['reason'], self.problem['file']
        kind = next((k for k, path in given.items() if file and Path(path) == Path(file)), None) or \
            ('keys' if reason.startswith('keys') else 'update' if reason.startswith('update') else
             'base' if reason.startswith('base') else None)
        return kind, reason, self.problem['detail']

    def ended(self, page, problem):
        return page, problem


class Lines:
    """The engine's events as lines. write gets one line at a time."""

    def __init__(self, text, write, clock=time.monotonic, as_json=False):
        self.text, self.write, self.clock, self.as_json = text, write, clock, as_json
        self.states, self.shares, self.last, self.made = {}, {}, ('', -SAY_EVERY), False

    def event(self, row):
        name, state = row['name'], row['state']
        before, self.states[name] = self.states.get(name), state
        if state == 'working':
            self.made = True
            self.shares[name] = row['now'] / row['all'] if row.get('all') else self.shares.get(name, 0)
            self.progress(name, before != 'working')

    def progress(self, name, new=False):
        now = self.clock()
        if not new and self.last[0] == name and now - self.last[1] < SAY_EVERY:
            return
        self.last = (name, now)
        weight = lambda part: SHARES.get(part, 1)
        done = sum(weight(p) * (1 if s in ('done', 'failed') else self.shares.get(p, 0) if s == 'working' else 0)
                   for p, s in self.states.items())
        share = min(done / (sum(map(weight, self.states)) or 1), 0.999)
        label = self.text.get('part_' + name, name)
        if self.as_json:
            self.write(json.dumps({'event': 'progress', 'part': name, 'progress': round(share, 3), 'message': label}))
        else:
            self.write(f'progress {share:.3f} {label}')

    def problem(self, reason, detail='', kind=None):
        title, words = self.text.get('bad_' + reason) or self.text['bad_unexpected']
        said = f'{title}. {words}' + (f' ({detail.strip().splitlines()[-1]})' if detail and detail.strip() else '')
        self.trouble(reason, said, kind)

    def trouble(self, reason, said, kind=None):
        if self.as_json:
            self.write(json.dumps({'event': 'problem', 'reason': reason, 'message': said, 'input': kind}))
            return
        self.write(said)
        if kind:
            self.write(f'wrong-input {kind} {said}')


INPUTS = {'base': 'game', 'update': 'update', 'keys': 'keys'}


def keep_data_in(folder, place):
    """Have the game data, the largest part, lie in place/romfs: romfs in the game folder becomes a link to it. Setup,
    the game and the Companion go on using folder/romfs. Nothing is moved or deleted; data already at place is used,
    after Setup has checked it. Raises OSError when folder/romfs is something else."""
    romfs, target = Path(folder) / 'romfs', Path(place).resolve() / 'romfs'
    if target == romfs.absolute():
        return
    if checks.linked(romfs):
        if romfs.resolve() == target:
            target.mkdir(parents=True, exist_ok=True)
            return
        raise OSError(f'{romfs} is already a link to {romfs.resolve()}')
    if romfs.exists():
        if not romfs.is_dir() or any(romfs.iterdir()):
            raise OSError(f'{romfs} already holds game data. Move its files to {target} yourself, then try again')
        romfs.rmdir()
    target.mkdir(parents=True, exist_ok=True)
    romfs.parent.mkdir(parents=True, exist_ok=True)
    if sys.platform == 'win32':     # a junction needs no administrator, a symbolic link does
        import _winapi
        _winapi.CreateJunction(str(target), str(romfs))
    else:
        romfs.symlink_to(target, target_is_directory=True)


def run(options, folder, write, state=None):
    text = read_json(window.TEXT / 'en.json')
    lines = Lines(text, write, as_json=getattr(options, 'json', False))
    language = options.lang or (None if (folder / 'totk-install.json').is_file()
                                else buildparts.setting(folder / 'totk.ini', 'lang') or window.default_language())
    setup = Quiet(state or paths.state_dir().parent / 'setup-command', folder, language,
                  [name for name in ('dlss', 'fsr') if getattr(options, name) and sys.platform == 'win32'])
    if getattr(options, 'jobs', None):
        setup.jobs = options.jobs
    if getattr(options, 'skip_shaders', False):
        setup.leave_out = ('shaders',)
    setup.firmware = options.firmware
    wrong = setup.choose_files({kind: getattr(options, kind) for kind in INPUTS})
    if wrong:
        kind, reason, detail = wrong
        lines.problem(reason, detail, INPUTS.get(kind))
        return 1
    if not setup.found:
        lines.problem('no_install')
        return 1
    if getattr(options, 'data_dir', None):
        try:
            keep_data_in(folder, options.data_dir)
        except OSError as error:
            lines.trouble('data_dir', f'The game data cannot be kept there. {error}')
            return 1
    for name in ('SIGINT', 'SIGTERM', 'SIGBREAK'):
        if hasattr(signal, name) and threading.current_thread() is threading.main_thread():
            signal.signal(getattr(signal, name), lambda *_: setup.stop())
    setup.watch = lines.event
    setup.install()
    while setup.page == 'work':         # not one long wait: a signal is only seen between two short ones
        time.sleep(0.1)
    if setup.page == 'files':
        return 3
    if setup.page == 'bad':
        lines.problem(setup.problem['reason'], setup.problem['detail'])
        return 1
    for left_out in setup.warnings:
        lines.problem(left_out['reason'], left_out['detail'])
    done = text['done_head'] if lines.made else 'Already built'
    write(json.dumps({'event': 'result', 'ok': True, 'message': done, 'folder': str(folder)}) if lines.as_json
          else f'progress 1 {done}')
    return 0


def add_options(ap):
    """What Setup can be told besides the game folder; installer/cli.py takes the same."""
    ap.add_argument('--base', help='the base game, .xci or .nsp, also compressed')
    ap.add_argument('--update', help='the update 1.1.0, 1.2.1 or 1.4.3')
    ap.add_argument('--keys', help='prod.keys')
    ap.add_argument('--firmware', help="the console's firmware folder, for Chinese and Korean text")
    ap.add_argument('--lang', help='the game language, for example en-US or ja')
    ap.add_argument('--dlss', action='store_true', help='download NVIDIA DLSS')
    ap.add_argument('--fsr', action='store_true', help='download AMD FSR 4')
    ap.add_argument('--jobs', type=int, help='CPU threads to use when building (default: leaves 1-2 free on >4 threads)')
    ap.add_argument('--data-dir', type=Path, metavar='FOLDER',
                    help='keep the game data (romfs) in this folder, for example on another drive')
    ap.add_argument('--skip-shaders', action='store_true',
                    help='leave the shaders for the next run without this option; until then the game makes them as it plays')


def check_options(ap, options):
    if options.jobs is not None and options.jobs < 1:
        ap.error('--jobs: must be at least 1')
    if options.lang and options.lang not in (*window.LANGUAGES, 'pt', 'pt-BR'):
        ap.error('--lang: one of ' + ', '.join(window.LANGUAGES))


def main(argv=None):
    ap = argparse.ArgumentParser(prog='python -m installer.core.command', description=__doc__.splitlines()[0])
    where = ap.add_mutually_exclusive_group(required=True)
    where.add_argument('--dest', type=Path, help='the game folder')
    where.add_argument('--launcher-prepare', action='store_true', help='for RecompLauncher: game/ beside the release')
    ap.add_argument('--json', action='store_true', help='one JSON object a line in place of text')
    add_options(ap)
    options = ap.parse_args(argv)
    check_options(ap, options)
    folder = options.dest or Path(__file__).resolve().parents[2] / 'game'
    sys.stdout.reconfigure(encoding='utf-8')
    return run(options, folder.resolve(), lambda line: print(line, flush=True))


if __name__ == '__main__':
    sys.exit(main())

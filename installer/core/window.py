"""The Setup window: a page in an app window of the PC's browser, served by the Companion's local server.

    python -m installer.core.window [--state DIR] [--new]
    python -m installer.core.window --rebuild FOLDER [--no-start] [--self-update]

Closing the window while Setup works does not stop the work: starting Setup again shows it.
"""
import argparse
import functools
import os
import shutil
import sys
import threading
import time
from pathlib import Path

from .. import recent
from ..companion import browser, instance, paths, placement, saves, server
from ..companion.server import Raw, route
from . import buildparts, checks, find, finishparts, fontparts, gameparts, modparts, pickers, shapes
from .engine import LOG, RECORD, Engine, Failed, Stopped, read_json, write_json

NAME, FOLDER = 'TOTK: Unbound', 'TOTK Unbound'       # a folder's name takes no colon on Windows
OLD_FOLDER = 'TotK Recomp'     # the folder Setup proposed up to 1.9.3: a game there is updated, not installed a second time
TEXT = Path(__file__).resolve().parent / 'text'
LANGUAGES = {      # the codes the game takes (runtime/sys_text.c); any other stops it. The second value names the cover's file
    'en-GB': ('English (UK)', 'BritishEnglish'), 'en-US': ('English (US)', 'AmericanEnglish'),
    'fr': ('Français', 'French'), 'fr-CA': ('Français (Canada)', 'CanadianFrench'), 'de': ('Deutsch', 'German'),
    'it': ('Italiano', 'Italian'), 'es': ('Español (España)', 'Spanish'),
    'es-419': ('Español (Latinoamérica)', 'LatinAmericanSpanish'), 'nl': ('Nederlands', 'Dutch'),
    'ru': ('Русский', 'Russian'), 'ja': ('日本語', 'Japanese'), 'ko': ('한국어', 'Korean'),
    'zh-Hans': ('简体中文', 'SimplifiedChinese'), 'zh-Hant': ('繁體中文', 'TraditionalChinese')}


def parts_for(setup):
    """Every part of a game folder, in the order the window lists them. On Windows the tools go into the game folder and
    work from there; on Linux they stay in the AppImage."""
    windows, version, dest = sys.platform == 'win32', setup.found['version'], Path(setup.dest)
    kit = buildparts.Kit(dest / finishparts.KIT if windows else setup.kit, setup.kit)
    parts = [finishparts.KitCopy(setup.kit)] if windows else []
    parts += [gameparts.Code(setup.found), gameparts.Data(setup.found)]
    for part in (*buildparts.ALL, shapes.Shapes, *modparts.ALL):
        if part is modparts.Ground and not (setup.kit / 'tools/ground_bands.py').is_file():
            continue            # a release from before it
        if part is modparts.ZgwArm and not (setup.kit / 'tools/zgw_arm.py').is_file():
            continue
        if part is modparts.Coop and not part.wanted(setup.kit, version):
            continue
        place = (dest,) if issubclass(part, (buildparts._Code, modparts._ModPatch, modparts.Coop, shapes.Shapes)) else ()
        extra = (getattr(setup, 'jobs', None),) if issubclass(part, buildparts._Code) else ()
        parts.append(part(kit, version, setup.language, *place, *extra))
    if setup.language in fontparts.NEED or setup.firmware:
        parts.append(fontparts.Fonts(setup.firmware, setup.found.get('keys')))
    parts += [part() for name, part in (('dlss', finishparts.Dlss), ('fsr', finishparts.Fsr)) if setup.extras.get(name)]
    parts += [finishparts.Verify(find.expected(version)['romfs']),
              finishparts.Finish(kit, version, setup.language, setup.found)]
    return [part for part in parts if part.name not in setup.leave_out]


def _valid_jobs(value):
    cpus = max(1, os.cpu_count() or 1)
    try:
        n = int(value)
    except (TypeError, ValueError):
        return None
    if not 1 <= n <= cpus or n == buildparts.default_jobs(cpus):
        return None
    return n


class Setup:
    """What the window shows and does. page: start, files, work, bad or done."""

    def __init__(self, state):
        self.state, self.guard = Path(state), threading.RLock()
        saved = read_json(self.state / 'setup.json') or earlier()
        self.page, self.found, self.problem, self.busy = 'start', None, None, False
        self.places = [p for p in saved.get('places', []) if os.path.exists(p)]
        self.dest = saved.get('dest') or str(default_folder())
        self.language = saved.get('language') if saved.get('language') in LANGUAGES else default_language()
        self.extras = {**default_extras(), **{k: bool(v) for k, v in (saved.get('extras') or {}).items() if k in EXTRAS}}
        self.jobs = _valid_jobs(saved.get('jobs'))
        self.reading = saved.get('reading') if saved.get('reading') in readable() else None     # the window's own language
        self.rows, self.engine, self.image, self.warnings = {}, None, None, []
        self.changed = self.watch = lambda *_: None
        self.firmware = saved.get('firmware')
        self.leave_out = ()     # names of optional parts this run does not make; the next one does
        self.kit = Path(__file__).resolve().parents[2]
        self.home, self.needs = None, find.KINDS
        self.settle()

    def settle(self):
        """Look whether the chosen folder holds a game. One that lacks nothing is updated without the player's files."""
        found, ours = self.found, self.found is not None and self.found is self.home
        self.home = installed(self.dest)
        self.needs = gameparts.needed(self.dest, self.home['version']) if self.home else find.KINDS
        if self.home:
            self.home['keys'] = recent.load().get('keys')               # only for the fonts of another language
        if self.home and not self.needs and (ours or not found or found['problems']):
            self.found, self.page, self.problem = self.home, 'files', None
            if self.home['language'] in LANGUAGES and (Path(self.dest) / 'totk-install.json').is_file():
                self.language = self.home['language']       # an install that was stopped has only the window's choice
        elif ours or found and not found['problems'] and not found['base'] and 'base' in gameparts.needed(self.dest, found['version']):
            self.found, self.page = None, 'start'           # they only sufficed for the folder before this one

    def enough(self, found):
        """What find() found, together with what the game folder has: only what that lacks has to be among the files."""
        lacks = {problem['reason'] for problem in found['problems']}
        if not self.home or not lacks or not found['keys']:
            return found
        if not self.needs and lacks <= {'base_missing', 'update_missing'} and not found['base'] and not found['update']:
            self.home['keys'] = found['keys']
            return self.home
        if lacks == {'base_missing'} and found['version'] == self.home['version'] and 'base' not in self.needs:
            return {**found, 'problems': [], 'inputs': self.home['inputs']}
        return found

    def view(self):
        with self.guard:
            found = self.found or {}
            cpus = max(1, os.cpu_count() or 1)
            return {'page': self.page, 'busy': self.busy, 'places': self.places, 'dest': self.dest,
                    'language': self.language, 'languages': {k: v[0] for k, v in LANGUAGES.items()},
                    'extras': self.extras, 'threads': self.jobs or buildparts.default_jobs(cpus),
                    'thread_choices': buildparts.thread_choices(cpus),
                    'version': found.get('version'), 'versions': list(found.get('updates') or {}),
                    'files': {k: found.get(k) for k in find.KINDS}, 'needs': self.needs or find.KINDS,
                    'home': self.home and self.home['version'], 'updating': bool(found) and self.found is self.home, 'problem': self.problem,
                    'fonts': self.fonts(), 'firmware': self.firmware, 'cover': bool(self.image), 'parts': list(self.rows.values()), 'warnings': self.warnings}

    def fonts(self):
        """Where the fonts of a Chinese or Korean game come from: there, firmware, wrong (that folder is none) or missing.
        None when the language does without."""
        if self.page != 'files' or self.language not in fontparts.NEED:
            return None
        if self.found is self.home and fontparts.there(self.dest):
            return 'there'
        if self.firmware:
            if not fontparts.archives(self.firmware):
                return 'wrong'
            return 'firmware' if self.found.get('keys') else 'keys'
        return 'there' if fontparts.there(self.dest) else 'missing'

    def remember(self):
        write_json(self.state / 'setup.json', {'places': self.places, 'dest': self.dest, 'language': self.language,
                                               'extras': self.extras, 'firmware': self.firmware, 'jobs': self.jobs,
                                               'reading': self.reading})

    def read_in(self, code):
        """Show the window in this language from now on. It is not the game's language, and may change while Setup works."""
        with self.guard:
            if code in readable():
                self.reading = code
                self.remember()

    # ---- what the player does

    def look(self, places):
        """Look at the chosen folder or files. Files chosen one by one add to the earlier ones."""
        with self.guard:
            if self.busy or self.page == 'work':
                return
            self.busy, self.rows = True, {}
        self.changed()
        try:
            found = self.enough(find.find(places))
            image = None
            if found['base'] and found['keys']:
                image = find.cover(found['base'], found['keys'], LANGUAGES[self.language if self.language in LANGUAGES else default_language()][1])
            firmware = self.firmware or fontparts.beside(places)
            with self.guard:
                self.places, self.found, self.image = [str(p) for p in places], found, image
                self.firmware = firmware
                self.problem = found['problems'][0] if found['problems'] else None
                self.page = 'bad' if self.problem else 'files'
                self.remember()
        except Exception as error:
            with self.guard:
                self.page, self.problem = 'bad', {'file': None, 'reason': 'unexpected', 'detail': f'{type(error).__name__}: {error}'}
        finally:
            with self.guard:
                self.busy = False
            self.changed()

    def choose(self, dest=None, language=None, version=None, extras=None, firmware=None, jobs=None):
        with self.guard:
            if self.page == 'work':
                return
            if dest:
                self.dest = str(own_folder(dest))
                self.settle()
            if firmware:
                self.firmware = str(firmware)
            if language in LANGUAGES:
                self.language = language
            for name, on in (extras or {}).items():
                if name in self.extras:
                    self.extras[name] = bool(on)
            if jobs is not None:
                cpus = max(1, os.cpu_count() or 1)
                try:
                    n = int(jobs)
                except (TypeError, ValueError):
                    n = 0
                if 1 <= n <= cpus:
                    self.jobs = None if n == buildparts.default_jobs(cpus) else n
            if version and self.found and version in self.found['updates']:
                self.found.update(version=version, update=self.found['updates'][version])
            self.remember()
        self.changed()

    def go_to(self, page):
        with self.guard:
            if self.page != 'work' and (page == 'start' or (page == 'files' and self.found and not self.found['problems'])):
                self.page, self.problem = page, None
        self.changed()

    def install(self):
        with self.guard:
            if self.page == 'work' or not self.found or self.found['problems']:
                return
            self.page, self.rows, self.problem, self.warnings = 'work', {}, None, []
            self.engine = Engine(self.dest, parts_for(self), self._event)
        self.changed()
        threading.Thread(target=self._work, args=(self.engine,), name='setup').start()

    def stop(self):
        if self.engine:
            self.engine.stop()

    def _event(self, event):
        with self.guard:
            self.rows[event['name']] = {k: v for k, v in event.items() if k != 'event'}
            self.watch(event)
        self.changed()

    def _work(self, engine):
        problem, page = None, 'done'
        try:
            cache = Path(self.dest) / 'build-cache'
            try:
                cache.mkdir(parents=True, exist_ok=True)
                lock = saves.lock(cache)            # the Companion and the game look at this lock
            except saves.Busy:
                raise Failed('folder_busy', self.dest) from None
            except OSError as error:
                raise Failed('folder_refused', error.strerror or str(error)) from error
            with lock:
                self.before()
                there = 'data' not in engine.missing() or gameparts.data_there(self.dest, self.found['version']) or \
                    checks.linked(Path(self.dest) / 'romfs')    # it lies on another drive, where Data looks for room
                wrong = checks.problem(self.dest, there)
                if wrong:
                    raise Failed(wrong['reason'], wrong['detail'])
                self.warnings = [{'name': n, 'reason': e.reason, 'detail': e.detail} for n, e in engine.run().items()]
            self.after()
        except Stopped:
            page = 'files'
        except Failed as error:
            page, problem = 'bad', {'file': None, 'reason': error.reason, 'detail': error.detail, 'at_work': True}
        except Exception as error:
            page, problem = 'bad', {'file': None, 'reason': 'unexpected', 'detail': f'{type(error).__name__}: {error}', 'at_work': True}
        page, problem = self.ended(page, problem)
        with self.guard:
            self.page, self.problem, self.engine = page, problem, None
            if problem and problem['reason'] == 'files_needed':     # what is in the folder is damaged: ask for just that
                self.needs = ('update', 'keys') if problem['detail'] == gameparts.Code.name else find.KINDS
        self.changed()

    def before(self):
        """Before anything is written; the folder is locked."""

    def after(self):
        recent.save(self.dest, {**{kind: self.found.get(kind) for kind in recent.FILES}, 'firmware': self.firmware})
        try:
            finishparts.shortcuts(self.dest, self.extras['shortcut'])
        except OSError as error:            # the game is there all the same
            self.warnings.append({'name': 'shortcut', 'reason': 'shortcut', 'detail': str(error)})

    def ended(self, page, problem):
        """The page after the work, and what it says is wrong."""
        return page, problem


class Rebuild(Setup):
    """The same for a game that is there: new mods, or a new release (update). It starts by itself, asks nothing, and
    starts the game when all went well (start)."""

    def __init__(self, state, folder, start=True, update=False):
        super().__init__(state)
        chosen = read_json(self.state.with_name('setup-window') / 'setup.json')     # in Setup itself
        if self.jobs is None:
            self.jobs = _valid_jobs(chosen.get('jobs'))
        if chosen.get('reading') in readable():
            self.reading = chosen['reading']
        self.dest, self.start, self.update, self.left = str(folder), start, update, None
        self.started = time.monotonic()
        self.progress, self.stalled = {}, set()
        self.watch = self._progress
        self.found = installed(folder)
        if self.found:
            self.language = self.found['language']
        self.extras = {name: all((Path(folder) / file).is_file() for file in part.outputs)
                       for name, part in (('dlss', finishparts.Dlss()), ('fsr', finishparts.Fsr()))}

    def settle(self):
        pass            # it is told which game, and starts by itself

    def view(self):
        with self.guard:
            return {**super().view(), 'rebuild': 'update' if self.update else 'mods', 'starts': self.start,
                    'elapsed': int(time.monotonic() - self.started), 'stalled': sorted(self.stalled),
                    'playable': (Path(self.dest) / buildparts.GAME).is_file()}

    def install(self):
        with self.guard:
            if self.page == 'work':
                return
            self.started = time.monotonic()
            self.progress.clear()
            self.stalled.clear()
            super().install()

    def _progress(self, event):
        # Setup._event holds the lock. Other parts and duplicate helper messages cannot reset this part's clock.
        name = event['name']
        if event['state'] == 'working':
            count = event.get('now'), event.get('all'), event.get('unit')
            if name in self.progress and self.progress[name][0] == count:
                return
            self.progress[name] = count, time.monotonic()
        else:
            self.progress.pop(name, None)
        self.stalled.discard(name)

    def tick(self):
        """The server calls this once a second even when a helper has stopped sending progress."""
        with self.guard:
            if self.page != 'work':
                return
            now, engine = time.monotonic(), self.engine
            late = [(name, count, int(now - at)) for name, (count, at) in self.progress.items()
                    if now - at >= 30 and name not in self.stalled]
            self.stalled.update(name for name, _, _ in late)
        # Engine.say takes the engine lock before the window lock. Never acquire them in reverse order here.
        for name, (done, total, unit), seconds in late:
            detail = f' ({done}/{total} {unit})' if total else ''
            try:
                engine.log(f'startup stall in {name}{detail}, no progress for {seconds} s')
            except OSError:
                pass  # the window and downloadable report still work with a full disk
        self.changed()

    def remember(self):
        pass            # the next Setup keeps the player's own choices

    def begin(self):
        if self.found:
            self.install()
        else:
            self.page, self.problem = 'bad', {'file': self.dest, 'reason': 'no_install', 'detail': '', 'at_work': True}

    def before(self):
        """The game started this and is about to end: until then its program cannot be replaced."""
        end = time.monotonic() + 30
        while held(Path(self.dest) / buildparts.GAME):
            if self.engine.stopping.is_set():
                raise Stopped
            if time.monotonic() > end:
                raise Failed('game_running', buildparts.GAME)
            time.sleep(0.2)

    def after(self):
        pass            # shortcuts the player deleted stay away

    def ended(self, page, problem):
        if page == 'files':
            page, problem = 'bad', {'file': None, 'reason': 'rebuild_stopped', 'detail': '', 'at_work': True}
        if page == 'done' and not self.warnings and (not self.start or play(self.dest)):
            page, self.left = 'left', time.monotonic()
        if page == 'bad' and self.update:
            from ..selfupdate import log_failure, read_status
            why = f'{problem["reason"]}: {problem["detail"]}\nfull log: {Path(self.dest) / LOG}'
            log_failure(self.dest, 'install', why.replace('\n', '\n   '), str(read_status(self.dest).get('local') or ''),
                        buildparts.release_of(self.kit))
        return page, problem


def installed(folder):
    """What a rebuild has to know about a game that is there, or None. Installs of the earlier Setup count too."""
    folder = Path(folder)
    record, parts = read_json(folder / 'totk-install.json'), read_json(folder / RECORD)
    version = record.get('version')
    if version not in find.UPDATES:
        have = read_json(folder / 'romfs/index.json').get('romfs_sha256')
        version = next((v for v in find.UPDATES if have and find.expected(v)['romfs']['sha256'] == have), None)
    if not version:
        return None
    # The player may have changed the language in the game's menu: what totk.ini says stays
    language = record.get('lang') if 'settings' in parts else buildparts.setting(folder / 'totk.ini', 'lang') or record.get('lang')
    return {'version': version, 'language': language or 'en-US', 'inputs': record.get('inputs') or {}, 'problems': [],
            'updates': {}, 'base': None, 'update': None, 'keys': None}


def earlier():
    """What the Setup before this one remembered: a player who updates sees their own game folder and files again."""
    last = recent.load()
    if not last:
        return {}
    game = installed(last['dest']) if 'dest' in last else None
    return {'dest': last.get('dest'), 'places': [last[kind] for kind in recent.FILES if kind in last],
            'firmware': last.get('firmware'), 'language': game and game['language']}


def held(program):
    """Whether a program is running, on Windows, where that keeps it from being replaced."""
    if sys.platform != 'win32':
        return False
    try:
        with open(program, 'r+b'):
            return False
    except FileNotFoundError:
        return False
    except PermissionError:
        return True


EXTRAS = ('dlss', 'fsr', 'shortcut')


def default_extras():
    """What suits this PC. Without an entry the window does not offer it."""
    out = {'shortcut': True}
    if sys.platform == 'win32':
        try:
            names = ' '.join(name for name, _, _ in checks.graphics()).upper()
        except OSError:
            names = ''
        if 'RTX' in names:
            out['dlss'] = True
        if 'AMD' in names or 'RADEON' in names:
            out['fsr'] = True
    return out


def default_folder():
    """Where a game goes unless the player says otherwise: the fixed place with the most free space on Windows."""
    if sys.platform != 'win32':
        old = Path.home() / 'Games' / OLD_FOLDER
        return old if paths.is_install(old) else Path.home() / 'Games' / FOLDER
    import ctypes
    best, most = Path(os.environ.get('SystemDrive', 'C:') + '\\'), -1
    for letter in 'CDEFGHIJKLMNOPQRSTUVWXYZ':
        root = f'{letter}:\\'
        if ctypes.windll.kernel32.GetDriveTypeW(root) == 3:     # a fixed disk
            if paths.is_install(Path(root) / 'Games' / OLD_FOLDER):
                return Path(root) / 'Games' / OLD_FOLDER
            try:
                free = shutil.disk_usage(root).free
            except OSError:
                continue
            if free > most:
                best, most = Path(root), free
    return best / 'Games' / FOLDER


def own_folder(chosen):
    """A folder of its own for the game: the chosen one when it is empty or holds the game, else one inside it."""
    chosen = Path(chosen)
    try:
        ours = paths.is_install(chosen) or (chosen / 'build-cache' / 'parts.json').is_file()
        return chosen if ours or not chosen.is_dir() or not any(chosen.iterdir()) else chosen / FOLDER
    except OSError:
        return chosen


@functools.cache
def readable():
    """{code: its own name} of the languages Setup's texts are in."""
    return {file.stem: read_json(file).get('name', file.stem) for file in sorted(TEXT.glob('*.json'))}


def words(*codes):
    """Setup's texts in the first of these languages there is a file for. English lies under it, so a text that is not
    translated yet still shows."""
    text = read_json(TEXT / 'en.json')
    for code in codes:
        start = code.split('-')[0]
        for name in (code, {'pt': 'pt-BR', 'zh': 'zh-Hans'}.get(start, start)):
            if name.replace('-', '').isalnum() and (TEXT / f'{name}.json').is_file():
                return {**text, **read_json(TEXT / f'{name}.json'), 'lang': name}
    return {**text, 'lang': 'en'}


def system_locale():
    """The language the system shows its own texts in, '' when it does not say."""
    if sys.platform == 'win32':
        shown, region = _windows_languages()
        # The region format says how dates and numbers look and can be of another country than the language. It only tells
        # which English or Spanish it is.
        same = shown.split('-')[0] == region.split('-')[0] != 'zh'
        return region if same or not shown else shown
    code = (os.environ.get('LC_ALL') or os.environ.get('LC_MESSAGES') or os.environ.get('LANG') or '').split('.')[0]
    return '' if code in ('C', 'POSIX') else code.replace('_', '-')


def _windows_languages():
    """(display language, region format) of this Windows account, like en-US."""
    import ctypes
    kernel, count, size = ctypes.windll.kernel32, ctypes.c_ulong(), ctypes.c_ulong(0)
    shown, names = '', 8        # MUI_LANGUAGE_NAME: names instead of numbers
    if kernel.GetUserPreferredUILanguages(names, ctypes.byref(count), None, ctypes.byref(size)) and size.value:
        found = ctypes.create_unicode_buffer(size.value)
        if kernel.GetUserPreferredUILanguages(names, ctypes.byref(count), found, ctypes.byref(size)):
            shown = found.value         # the first of the list
    region = ctypes.create_unicode_buffer(85)
    kernel.GetUserDefaultLocaleName(region, 85)
    return shown, region.value


def default_language():
    code = system_locale()
    if code in LANGUAGES:
        return code
    start = code.split('-')[0]
    if start == 'zh':
        return 'zh-Hant' if any(p in code for p in ('Hant', 'TW', 'HK', 'MO')) else 'zh-Hans'
    if start == 'es':
        return 'es' if code in ('es', 'es-ES') else 'es-419'
    if start == 'en':
        return 'en-GB' if code[3:] in ('GB', 'IE', 'AU', 'NZ') else 'en-US'
    return start if start in LANGUAGES else 'en-US'


class App(server.App):
    """The Companion's server with Setup's page. It stays while Setup works, window or not."""

    def __init__(self, state, setup=None, **more):
        super().__init__(state, **more)
        self.setup, self.picking, self.telling = setup or Setup(state), threading.Lock(), False
        self.setup.changed = lambda: self.publish('setup', self.setup.view())

    def url(self, page='setup'):
        return f'http://127.0.0.1:{self.port}/setup.html?t={self.token}'

    def without_window(self, tell, wait=25):
        """When no page shows up (no browser, or one that hangs), tell(address) says where it is and waits for the player."""
        end = time.monotonic() + wait
        while time.monotonic() < end:
            if self.ever_connected:
                return
            time.sleep(0.2)
        self.telling = True         # the server stays for as long as the message is up
        try:
            tell(self.url())
        finally:
            self.started, self.telling = time.monotonic(), False

    def show(self, page):
        if self.window_count():
            browser.raise_window(NAME + ' Setup')
            return 'shown'
        self.opener(page)
        return 'opened'

    def should_exit(self):
        if isinstance(self.setup, Rebuild):
            self.setup.tick()
        left = getattr(self.setup, 'left', None)
        if left is not None and time.monotonic() - left > 5:
            return True         # the rebuild is done and its window had time to close
        return self.setup.page != 'work' and not self.telling and super().should_exit()


# ---- the page's calls

@route('GET', '/api/setup')
def _view(app, query, body):
    return 200, app.setup.view()


@route('GET', '/api/setup/text')
def _text(app, query, body):
    """lang: the browser's language. It can differ from the system's, so it only counts when that is unknown."""
    return 200, {**words(*filter(None, (app.setup.reading, system_locale(), *(query.get('lang') or [])))), 'readable': readable()}


@route('GET', '/api/setup/cover')
def _cover(app, query, body):
    return Raw(data=app.setup.image, ctype='image/jpeg') if app.setup.image else (404, {'error': 'none'})


@route('GET', '/api/setup/log')
def _log(app, query, body):
    try:
        text = (Path(app.setup.dest) / LOG).read_text(encoding='utf-8', errors='replace')
    except OSError:
        text = ''
    return 200, {'text': text[-200000:]}


@route('POST', '/api/setup/pick')
def _pick(app, query, body):
    """Open the system's picker. The page's title for it comes along, in the player's language."""
    what, title = body.get('what'), str(body.get('title') or '')[:200]
    setup = app.setup
    if not app.picking.acquire(blocking=False):
        return 409, {'error': 'open'}
    try:
        if what in ('dest', 'game'):
            chosen = pickers.folder(title, Path(setup.dest).parent)
        else:
            start = setup.places[0] if setup.places else None
            start = start if start and os.path.isdir(start) else os.path.dirname(start or '')
            chosen = (pickers.folder if what in ('folder', 'firmware') else pickers.files)(title, start)
    except pickers.NoPicker as error:
        return 200, {'none': True, 'why': str(error)}
    finally:
        app.picking.release()
    return 200, use(setup, what, chosen)


@route('POST', '/api/setup/path')
def _path(app, query, body):
    """The same with typed paths."""
    chosen = [p.strip().strip('"') for p in str(body.get('path') or '').splitlines() if p.strip()]
    if body.get('what') != 'dest' and not all(os.path.exists(p) for p in chosen):
        return 200, {'missing': True}
    if body.get('what') == 'dest' and not all(os.path.isabs(p) for p in chosen):
        return 200, {'missing': True}
    return 200, use(app.setup, body.get('what'), chosen)


def use(setup, what, chosen):
    if chosen:
        if what == 'game':
            if installed(chosen[0]) is None:
                return {'chosen': True, 'no_game': True}
            setup.choose(dest=chosen[0])
        elif what in ('dest', 'firmware'):
            setup.choose(**{what: chosen[0]})
        else:
            if what == 'files':     # one at a time is fine: the new ones join what was chosen before
                chosen = list(dict.fromkeys([*chosen, *(p for p in setup.places if os.path.isfile(p))]))
            threading.Thread(target=setup.look, args=(chosen,), daemon=True).start()
    return {'chosen': bool(chosen)}


@route('POST', '/api/setup/do')
def _do(app, query, body):
    setup, what = app.setup, body.get('what')
    if what == 'install':
        setup.install()
    elif what == 'stop':
        setup.stop()
    elif what == 'again':
        threading.Thread(target=setup.look, args=(list(setup.places),), daemon=True).start()
    elif what == 'choose':
        jobs = body.get('threads') if body.get('threads') is not None else body.get('jobs')
        setup.choose(language=body.get('language'), version=body.get('version'), extras=body.get('extras'), jobs=jobs)
    elif what == 'read':
        setup.read_in(body.get('language'))
    elif what in ('start', 'files'):
        setup.go_to(what)
    elif what == 'play' and (setup.page == 'done' or isinstance(setup, Rebuild) and setup.page == 'bad'):
        if not play(setup.dest):
            return 200, {'failed': True}
    elif what == 'open' and Path(setup.dest).is_dir():
        open_folder(setup.dest)
    else:
        return 400, {'error': 'what'}
    return 200, setup.view()


def play(folder):
    import subprocess
    game = Path(folder) / buildparts.GAME
    options = {'creationflags': subprocess.DETACHED_PROCESS} if sys.platform == 'win32' else {'start_new_session': True}
    try:
        subprocess.Popen([str(game)], cwd=str(folder), stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                         stderr=subprocess.DEVNULL, **options)
        return True
    except OSError:
        return False


def open_folder(folder):
    if sys.platform == 'win32':
        os.startfile(folder)
    else:
        import subprocess
        clean = {k: v for k, v in os.environ.items() if k not in ('LD_LIBRARY_PATH', 'PYTHONHOME', 'PYTHONPATH')}
        subprocess.Popen(['xdg-open', str(folder)], env=clean, start_new_session=True, stdin=subprocess.DEVNULL,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def selftest():
    """Verify every language catalog and serve Setup's page and API over loopback without opening a browser."""
    import http.client
    import json
    import tempfile

    english = read_json(TEXT / 'en.json')
    if not english:
        raise RuntimeError('missing en.json')
    langs = sorted(p.stem for p in TEXT.glob('*.json'))
    with tempfile.TemporaryDirectory(prefix='totk-setup-selftest-') as tmp:
        app = App(Path(tmp))
        app.serve()
        worker = threading.Thread(target=app.httpd.serve_forever, kwargs={'poll_interval': 0.1}, daemon=True)
        worker.start()
        try:
            def fetch(path):
                conn = http.client.HTTPConnection('127.0.0.1', app.port, timeout=10)
                try:
                    conn.request('GET', path, headers={'Host': f'127.0.0.1:{app.port}'})
                    resp = conn.getresponse()
                    return resp.status, resp.read()
                finally:
                    conn.close()

            status, data = fetch(f'/setup.html?t={app.token}')
            if status != 200 or b'setup.js' not in data:
                raise RuntimeError(f'setup.html check failed: status={status}')
            status, data = fetch(f'/api/setup?t={app.token}')
            view = json.loads(data.decode('utf-8'))
            if status != 200 or view.get('page') not in ('start', 'files'):     # files: this PC has a game
                raise RuntimeError(f'unexpected initial view: {status} {view.get("page")!r}')
            for lang in langs:
                app.setup.reading = lang
                status, data = fetch(f'/api/setup/text?t={app.token}')
                catalog = json.loads(data.decode('utf-8'))
                missing = set(english) - set(catalog)
                if status != 200 or missing or catalog['lang'] != lang:
                    raise RuntimeError(f'{lang}.json failed: status={status} missing={sorted(missing)[:5]}')
        finally:
            app.httpd.shutdown()
            app.httpd.server_close()
    print(f'setup selftest ok: {len(langs)} languages')
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(prog='python -m installer.core.window')
    ap.add_argument('--state', type=Path, default=paths.state_dir().parent / 'setup-window')
    ap.add_argument('--new', action='store_true', help='start another one even when one runs (tests)')
    ap.add_argument('--rebuild', type=Path, metavar='FOLDER', help='build this game again, as the game itself asks for')
    ap.add_argument('--no-start', action='store_true', help='with --rebuild: do not start the game afterwards')
    ap.add_argument('--self-update', action='store_true', help='with --rebuild: a new release goes into the folder')
    ap.add_argument('--root', type=Path, help='taken for the sake of older releases')
    ap.add_argument('--selftest', action='store_true', help='check all languages and the local server, then exit')
    a = ap.parse_args(argv)
    if a.selftest:
        return selftest()
    rebuild = None
    if a.rebuild:
        a.new, a.state = True, a.state.with_name('rebuild-window')
        rebuild = Rebuild(a.state, a.rebuild.resolve(), not a.no_start, a.self_update)
    a.state.mkdir(parents=True, exist_ok=True)
    if not a.new and instance.hand_over(a.state, 'setup') is not None:
        return 0
    app = App(a.state, rebuild)
    app.serve()
    instance.write(a.state, app.port, app.token, os.getpid())

    def opener(page):
        x, y, *_ = placement.resolve(placement.load(a.state), placement.monitors())
        return browser.open_window(app.url(page), a.state / 'browser', (x, y, 780, 680))

    app.opener = opener

    def tell(url):
        text = words(*filter(None, (app.setup.reading, system_locale())))
        if not pickers.address(text['title'], text['no_window'], url):
            print(text['no_window'], url, file=sys.stderr, flush=True)
    if rebuild:
        rebuild.begin()
    else:
        threading.Thread(target=app.without_window, args=(tell,), daemon=True).start()
    try:
        opener('setup')
        app.run_until_idle()
    finally:
        instance.clear(a.state, app.token)
    return 0


if __name__ == '__main__':
    sys.exit(main())

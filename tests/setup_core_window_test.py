"""The Setup window's server with pretend parts and files: every page's state, stop, failure, the token. No game data, no browser.

    python tests/setup_core_window_test.py
"""
import json
import os
import re
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from installer.companion import instance  # noqa: E402
from installer.core import pickers, window  # noqa: E402
from installer.core import fontparts, gameparts  # noqa: E402
from installer.core.engine import Failed, Part  # noqa: E402


class Pretend(Part):
    outputs = ('one',)
    name, problem, gate = 'data', None, None

    def make(self, job):
        while self.gate and not self.gate.is_set():
            job.progress(3, 10, 'bytes')
            time.sleep(0.01)
        if self.problem:
            raise Failed(self.problem, 'more')
        (job.folder / 'one').write_text('1')


class WindowTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        self.addCleanup(tmp.cleanup)
        self.tmp = Path(tmp.name)
        self.enterContext(mock.patch.dict(os.environ, {window.recent.ENV: str(self.tmp / 'recent.json')}))
        self.app = window.App(self.tmp / 'state')
        self.app.serve()
        threading.Thread(target=self.app.httpd.serve_forever, kwargs={'poll_interval': 0.05}, daemon=True).start()
        self.addCleanup(self.app.httpd.server_close)
        self.addCleanup(self.app.httpd.shutdown)
        self.app.setup.dest = str(self.tmp / 'game')
        self.part, self.pc, self.made = Pretend(), None, []
        self.answer = {'base': 'b', 'update': 'u', 'keys': 'k', 'version': '1.4.3', 'updates': {'1.2.1': 'o', '1.4.3': 'u'},
                       'problems': []}
        for patch in (mock.patch.object(window.find, 'find', lambda places: dict(self.answer)),
                      mock.patch.object(window.find, 'cover', lambda *a: b'\xff\xd8\xff'),
                      mock.patch.object(window.checks, 'problem', lambda *a: self.pc),
                      mock.patch.object(window.finishparts, 'shortcuts', lambda *a: self.made.append(a)),
                      mock.patch.object(window, 'parts_for', lambda setup: [self.part])):
            patch.start()
            self.addCleanup(patch.stop)

    def call(self, path='', body=None):
        status, answer = instance.call(self.app.port, self.app.token, 'POST' if body else 'GET', '/api/setup' + path, body, 10)
        self.assertEqual(status, 200, answer)
        return answer

    def until(self, page):
        for _ in range(500):
            view = self.call()
            if view['page'] == page and not view['busy']:
                return view
            time.sleep(0.01)
        self.fail(f'{view["page"]} instead of {page}: {view["problem"]}')

    def look(self):
        self.call('/path', {'what': 'folder', 'path': str(self.tmp)})

    def test_install(self):
        self.look()
        self.assertTrue(self.until('files')['cover'])
        self.assertEqual(self.call('/do', {'what': 'choose', 'version': '1.2.1', 'language': 'ja'})['version'], '1.2.1')
        self.assertEqual(self.app.setup.found['update'], 'o')
        self.call('/do', {'what': 'install'})
        self.assertEqual([p['state'] for p in self.until('done')['parts']], ['done'])
        self.assertEqual(self.made, [(str(self.tmp / 'game'), True)])
        self.assertIn('game', json.loads((self.tmp / 'state/setup.json').read_text())['dest'])
        self.assertEqual(window.Setup(self.tmp / 'state').language, 'ja')
        self.assertTrue(self.app.should_exit() in (True, False))

    def test_an_update_starts_with_what_the_earlier_setup_knew(self):
        game, base = self.tmp / 'old game', self.tmp / 'base.nsp'
        game.mkdir()
        base.write_text('')
        (game / 'totk-install.json').write_text(json.dumps({'version': '1.2.1', 'lang': 'nl'}))
        window.recent.save(game, {'base': str(base), 'keys': str(self.tmp / 'gone.keys')})
        setup = window.Setup(self.tmp / 'other')
        self.assertEqual((setup.dest, setup.places, setup.language), (str(game), [str(base)], 'nl'))

    def game(self, name='game', data=True, code=True):
        """A folder with a game in it. Whether its data is there is told by a small file, not by gigabytes."""
        game = self.tmp / name
        (game / 'exefs').mkdir(parents=True)
        (game / 'totk-install.json').write_text(json.dumps({'version': '1.2.1', 'lang': 'nl', 'inputs': {'base': {'name': 'b'}}}))
        for file in gameparts.Code.outputs if code else ():
            (game / file).write_text('')
        if data:
            (game / 'data-is-there').write_text('')
        there = mock.patch.object(gameparts, 'data_there',
                                  lambda folder, version: version == '1.2.1' and (Path(folder) / 'data-is-there').is_file())
        there.start()
        self.addCleanup(there.stop)
        return game

    def only(self, **files):
        """Only these files are among the chosen ones."""
        self.answer.update({'base': None, 'update': None, 'keys': 'k', 'version': '1.2.1', 'updates': {}, **files})
        self.answer['problems'] = [{'file': None, 'reason': k + '_missing', 'detail': ''}
                                   for k in ('base', 'update') if not self.answer[k]]

    def test_a_game_that_is_there_is_updated_without_files(self):
        self.app.setup = window.Setup(self.tmp / 'new')
        self.app.setup.dest = str(self.tmp / 'none')
        self.app.setup.settle()
        self.assertEqual((self.call()['page'], self.call()['home']), ('start', None))
        self.assertTrue(self.call('/path', {'what': 'game', 'path': str(self.tmp)})['no_game'])
        self.assertEqual(self.call()['page'], 'start')
        self.call('/path', {'what': 'game', 'path': str(self.game())})
        view = self.until('files')
        self.assertEqual((view['updating'], view['version'], view['language']), (True, '1.2.1', 'nl'))
        # The next start finds it by itself, and a folder without a game needs the files again
        again = window.Setup(self.tmp / 'new')
        self.assertEqual((again.page, again.found['version']), ('files', '1.2.1'))
        again.choose(dest=self.tmp / 'nothing')
        self.assertEqual((again.page, again.found, again.view()['needs']), ('start', None, ('base', 'update', 'keys')))
        self.call('/do', {'what': 'start'})
        self.assertEqual(self.call('/do', {'what': 'files'})['page'], 'files')
        self.call('/do', {'what': 'install'})
        self.until('done')

    def test_only_what_the_game_folder_lacks_is_asked_for(self):
        self.app.setup.choose(dest=self.game(code=False))
        self.assertEqual((self.call()['page'], self.call()['needs']), ('start', ['update', 'keys']))
        self.only(update='u')
        self.look()
        self.assertEqual(self.until('files')['updating'], False)
        self.assertEqual(self.app.setup.found['inputs'], {'base': {'name': 'b'}})
        self.app.setup.choose(dest=self.tmp / 'elsewhere')          # there the base game is missing after all
        self.assertEqual(self.call()['page'], 'start')
        self.look()
        self.assertEqual(self.until('bad')['problem']['reason'], 'base_missing')
        self.app.setup.choose(dest=self.game('second', data=False))
        self.assertEqual(self.call()['needs'], ['base', 'update', 'keys'])
        self.look()
        self.assertEqual(self.until('bad')['problem']['reason'], 'base_missing')
        self.app.setup.choose(dest=self.game('third'))              # after a failed look a whole game is still enough
        self.assertEqual((self.call()['page'], self.call()['updating']), ('files', True))

    def test_damage_shows_at_work_and_asks_for_that(self):
        for part, needs, page in (('code-files', ['update', 'keys'], 'files'), ('data', ['base', 'update', 'keys'], 'bad')):
            self.app.setup.found = None
            self.app.setup.choose(dest=self.game(part))
            with mock.patch.object(Pretend, 'make', side_effect=Failed('files_needed', part)):
                self.call('/do', {'what': 'install'})
                self.assertEqual(self.until('bad')['needs'], needs)
            self.only(update='u')
            self.app.setup.look([str(self.tmp)])
            self.assertEqual(self.call()['page'], page)

    def test_fonts_of_a_game_that_is_there_need_the_keys(self):
        self.app.setup.choose(dest=self.game())
        firmware = self.tmp / 'Firmware'
        firmware.mkdir()
        (firmware / '0b.nca').write_bytes(b'x')
        self.call('/do', {'what': 'choose', 'language': 'ko'})
        self.call('/path', {'what': 'firmware', 'path': str(firmware)})
        self.assertEqual(self.call()['fonts'], 'keys')
        self.only()
        self.app.setup.look([str(self.tmp)])
        self.assertEqual((self.call()['fonts'], self.call()['updating']), ('firmware', True))
        self.assertEqual(self.app.setup.found['keys'], 'k')

    def test_the_companion_finds_the_last_game(self):
        self.answer['keys'] = str(self.tmp / 'prod.keys')
        (self.tmp / 'prod.keys').write_text('')
        self.look()
        self.until('files')
        self.call('/do', {'what': 'install'})
        self.until('done')
        self.assertEqual({k: window.recent.read().get(k) for k in ('dest', 'keys', 'base')},
                         {'dest': str(self.tmp / 'game'), 'keys': self.answer['keys'], 'base': None})

    def test_fonts_for_chinese_and_korean(self):
        self.look()
        self.assertIsNone(self.until('files')['fonts'])
        self.assertEqual(self.call('/do', {'what': 'choose', 'language': 'ko'})['fonts'], 'missing')
        empty, firmware = self.tmp / 'empty', self.tmp / 'Firmware' / '18'
        empty.mkdir()
        self.call('/path', {'what': 'firmware', 'path': str(empty)})
        self.assertEqual(self.call()['fonts'], 'wrong')
        (firmware / '0a.nca').mkdir(parents=True)
        (firmware / '0a.nca' / '00').write_bytes(b'x')
        (firmware / '0b.nca').write_bytes(b'x')
        self.assertEqual(len(fontparts.archives(firmware)), 2)
        self.call('/path', {'what': 'firmware', 'path': str(firmware)})
        self.assertEqual(self.call()['fonts'], 'firmware')
        # Beside the game files it is found without being asked for
        self.app.setup.firmware = None
        self.look()
        self.assertEqual(self.until('files')['firmware'], str(firmware))

    def test_stop_and_a_second_setup(self):
        self.part.gate = threading.Event()
        self.look()
        self.until('files')
        self.call('/do', {'what': 'install'})
        self.until('work')
        self.app.first_window = 0
        self.assertFalse(self.app.should_exit())        # no window, but at work
        other = window.Setup(self.tmp / 'state2')
        other.dest, other.found = self.app.setup.dest, dict(self.answer)
        for _ in range(200):
            if (self.tmp / 'game/build-cache/parts.json').parent.is_dir() and self.call()['parts']:
                break
            time.sleep(0.01)
        other.install()
        while other.page == 'work':
            time.sleep(0.01)
        self.assertEqual(other.problem['reason'], 'folder_busy')
        self.call('/do', {'what': 'stop'})
        self.until('files')

    def test_problems(self):
        self.answer['problems'] = [{'file': 'x', 'reason': 'damaged', 'detail': ''}]
        self.look()
        self.assertEqual(self.until('bad')['problem']['reason'], 'damaged')
        self.answer['problems'] = []
        self.call('/do', {'what': 'again'})
        self.until('files')
        self.pc = {'reason': 'old_vulkan', 'detail': 'x'}
        self.call('/do', {'what': 'install'})
        self.assertEqual(self.until('bad')['problem']['reason'], 'old_vulkan')
        self.assertFalse((self.tmp / 'game/one').exists())
        self.pc = None
        self.call('/do', {'what': 'files'})
        self.part.problem = 'disk_full'
        self.call('/do', {'what': 'install'})
        self.assertEqual(self.until('bad')['problem']['reason'], 'disk_full')
        self.assertIn('disk_full', self.call('/log')['text'])
        self.assertEqual(self.call('/path', {'what': 'folder', 'path': str(self.tmp / 'no')}), {'missing': True})
        with mock.patch.object(pickers, 'folder', side_effect=pickers.NoPicker('x')):
            self.assertTrue(self.call('/pick', {'what': 'folder', 'title': 't'})['none'])

    def rebuild(self, **options):
        game = self.tmp / 'game'
        game.mkdir(exist_ok=True)
        (game / 'totk-install.json').write_text(json.dumps({'version': '1.2.1', 'lang': 'de', 'inputs': {'base': {'name': 'b'}}}))
        (game / 'totk.ini').write_text('[language]\nlang = pt-BR\n')
        self.played = []
        play = mock.patch.object(window, 'play', lambda folder: self.played.append(folder) or True)
        play.start()
        self.addCleanup(play.stop)
        self.app.setup = window.Rebuild(self.tmp / 'state', game, **options)
        self.app.setup.begin()

    def test_rebuild(self):
        self.rebuild()
        self.assertEqual(self.until('left')['language'], 'pt-BR')       # what the player chose in the game
        self.assertEqual((self.played, self.made), ([str(self.tmp / 'game')], []))
        self.app.setup.left -= 10
        self.assertTrue(self.app.should_exit())
        self.rebuild(start=False)
        self.until('left')
        self.assertEqual(self.played, [])

    def test_rebuild_stall(self):
        setup = window.Rebuild(self.tmp / 'state', self.tmp)
        setup.page, setup.engine = 'work', mock.Mock()
        event = dict(name='mods', state='working', now=3, all=10, unit='files')
        with mock.patch.object(window.time, 'monotonic', return_value=100) as clock:
            setup.started = 100
            setup._event(event)
            clock.return_value = 129
            setup.tick()
            self.assertFalse(setup.view()['stalled'])
            setup._event(event)
            setup._event(dict(event, name='shaders'))
            clock.return_value = 130
            setup.tick()
            setup.tick()
            self.assertEqual(setup.view()['elapsed'], 30)
            self.assertEqual(setup.view()['stalled'], ['mods'])
            setup.engine.log.assert_called_once_with('startup stall in mods (3/10 files), no progress for 30 s')
            setup._event(dict(event, now=4))
            self.assertFalse(setup.view()['stalled'])
            setup._event(dict(event, state='done'))
            clock.return_value = 165
            setup.tick()
            self.assertEqual(setup.view()['stalled'], ['shaders'])

    def test_rebuild_with_trouble(self):
        self.part.problem = 'compile'
        self.rebuild(update=True)
        view = self.until('bad')
        self.assertEqual((view['problem']['reason'], view['rebuild'], view['playable']), ('compile', 'update', False))
        self.assertIn('compile: more', (self.tmp / 'game/logs/update-fail.log').read_text())
        self.call('/do', {'what': 'play'})
        self.assertEqual(len(self.played), 1)
        self.part.problem, self.part.optional = 'looks', True
        self.call('/do', {'what': 'install'})
        self.assertEqual(self.until('done')['warnings'][0]['reason'], 'looks')      # it has to be read first
        self.assertEqual(len(self.played), 1)

    def test_rebuild_waits_for_the_game_and_stops(self):
        with mock.patch.object(window, 'held', lambda program: True):
            self.rebuild()
            self.until('work')
            self.call('/do', {'what': 'stop'})
            self.assertEqual(self.until('bad')['problem']['reason'], 'rebuild_stopped')
        self.assertFalse((self.tmp / 'game/one').exists())

    def test_rebuild_of_an_empty_folder(self):
        self.app.setup = window.Rebuild(self.tmp / 'state', self.tmp)
        self.app.setup.begin()
        self.assertEqual(self.until('bad')['problem']['reason'], 'no_install')

    def test_without_a_browser(self):
        app, told = self.app, []

        def tell(url):
            app.started -= 1000         # long past the time a server without a window ends
            told.append((url, app.should_exit()))
        app.without_window(tell, wait=0.3)
        self.assertEqual(told, [(app.url(), False)])
        self.assertFalse(app.should_exit())
        app.ever_connected = True
        app.without_window(tell, wait=0.3)
        self.assertEqual(len(told), 1)

    def test_only_with_the_token(self):
        self.assertEqual(instance.call(self.app.port, 'wrong', 'GET', '/api/setup')[0], 403)
        self.assertEqual(instance.call(self.app.port, 'wrong', 'POST', '/api/setup/do', {'what': 'install'})[0], 403)

    def test_own_folder(self):
        full, empty = self.tmp / 'full', self.tmp / 'empty'
        empty.mkdir()
        full.mkdir()
        (full / 'a').write_text('')
        self.assertEqual(window.own_folder(full), full / window.FOLDER)
        self.assertEqual(window.own_folder(empty), empty)

    def test_every_text_the_page_uses(self):
        text = json.loads((window.TEXT / 'en.json').read_text(encoding='utf-8'))
        code = (ROOT / 'installer/companion/web/setup.js').read_text(encoding='utf-8')
        used = set(re.findall(r"(?:say|row)\('(\w+)'", code)) | set(re.findall(r"button\('\w*', '(\w+)'", code))
        self.assertEqual({name for name in used if name not in text and not name.endswith('_')}, set())

    def test_every_language_says_the_same(self):
        english = json.loads((window.TEXT / 'en.json').read_text(encoding='utf-8'))
        marks = lambda text: sorted(re.findall(r'\{\w+\}', text if isinstance(text, str) else ' '.join(text)))
        files = sorted(f.stem for f in window.TEXT.glob('*.json') if f.stem != 'en')
        self.assertEqual(files, ['de', 'es', 'fr', 'it', 'ja', 'ko', 'nl', 'pt-BR', 'ru', 'vi', 'zh-Hans'])
        for name in files:
            pairs = json.loads((window.TEXT / f'{name}.json').read_text(encoding='utf-8'), object_pairs_hook=list)
            text = dict(pairs)
            self.assertEqual((len(pairs), list(text)), (len(english), list(english)), name)
            for key, words in english.items():
                self.assertEqual((type(text[key]), marks(text[key])), (type(words), marks(words)), f'{name} {key}')
                self.assertTrue(all(text[key]) and (isinstance(words, str) or len(text[key]) == 2), f'{name} {key}')

    def test_threads_choice_and_rebuild_inheritance(self):
        with mock.patch('os.cpu_count', return_value=16):
            self.look()
            view = self.until('files')
            self.assertEqual(view['threads'], 14)
            self.assertEqual([c['jobs'] for c in view['thread_choices']], [16, 14, 12, 8, 6, 4, 2, 1])
            self.assertEqual([c['jobs'] for c in view['thread_choices'] if c['recommended']], [14])
            # Choosing a non-default thread count persists and is inherited by Rebuild
            chosen = self.call('/do', {'what': 'choose', 'threads': '8'})
            self.assertEqual(chosen['threads'], 8)
            self.assertEqual(window.Setup(self.tmp / 'state').jobs, 8)
            # Selecting the recommended count clears the override back to automatic
            reset = self.call('/do', {'what': 'choose', 'threads': '14'})
            self.assertEqual(reset['threads'], 14)
            self.assertIsNone(window.Setup(self.tmp / 'state').jobs)
            # Save a custom count in setup-window and verify Rebuild picks it up
            setup_state = self.tmp / 'setup-window'
            window.Setup(setup_state).choose(jobs=6)
            game = self.tmp / 'game'
            game.mkdir(exist_ok=True)
            (game / 'totk-install.json').write_text(json.dumps({'version': '1.2.1', 'lang': 'en-US'}))
            rb = window.Rebuild(self.tmp / 'rebuild-window', game, start=False)
            self.assertEqual(rb.jobs, 6)

    def test_the_language_of_the_texts(self):
        for asked, got in {'de-AT': 'de', 'pt-PT': 'pt-BR', 'zh-TW': 'zh-Hans', 'zh-Hans': 'zh-Hans', 'xx': 'en', '../en': 'en', '': 'en'}.items():
            self.assertEqual(window.words(asked)['lang'], got, asked)
        self.assertEqual(window.words('xx', 'nl-NL')['lang'], 'nl')

    def test_the_window_speaks_the_systems_language_or_the_chosen_one(self):
        lang = lambda: self.call('/text?lang=zh-CN')['lang']        # a Chinese browser
        with mock.patch.object(window, 'system_locale', lambda: 'en-US'):
            self.assertEqual(lang(), 'en')
            game = self.app.setup.language
            self.part.gate = threading.Event()
            self.look()
            self.until('files')
            self.call('/do', {'what': 'install'})
            self.until('work')
            self.call('/do', {'what': 'read', 'language': 'nl'})        # also while it works
            self.assertEqual(lang(), 'nl')
            self.call('/do', {'what': 'read', 'language': '../en'})
            self.assertEqual((lang(), self.app.setup.language), ('nl', game))
            self.part.gate.set()
            self.until('done')
            self.assertEqual(window.Setup(self.tmp / 'state').reading, 'nl')
            window.Setup(self.tmp / 'setup-window').read_in('fr')
            self.assertEqual(window.Rebuild(self.tmp / 'rebuild-window', self.tmp / 'game').reading, 'fr')
        with mock.patch.object(window, 'system_locale', lambda: ''):
            self.app.setup.reading = None
            self.assertEqual(lang(), 'zh-Hans')
        self.assertEqual(self.call('/text')['readable']['de'], 'Deutsch')

    def test_the_display_language_counts_and_not_the_region(self):
        for (shown, region), locale, game in ((('en-US', 'zh-CN'), 'en-US', 'en-US'), (('en-US', 'en-GB'), 'en-GB', 'en-GB'),
                                              (('zh-CN', 'zh-TW'), 'zh-CN', 'zh-Hans'), (('nl-NL', 'en-US'), 'nl-NL', 'nl'),
                                              (('', 'de-DE'), 'de-DE', 'de')):
            with mock.patch.object(window, '_windows_languages', lambda: (shown, region)), mock.patch.object(sys, 'platform', 'win32'):
                self.assertEqual((window.system_locale(), window.default_language()), (locale, game))
        with mock.patch.object(sys, 'platform', 'linux'), mock.patch.dict(os.environ, {'LC_ALL': 'C.UTF-8'}):
            self.assertEqual(window.system_locale(), '')
        if sys.platform == 'win32':
            self.assertRegex(window.system_locale(), r'^[a-z]{2,3}(-\w+)*$')


if __name__ == '__main__':
    unittest.main()

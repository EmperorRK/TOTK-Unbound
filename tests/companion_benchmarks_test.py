"""Run with python tests/companion_benchmarks_test.py. Uses only synthetic local benchmark files."""
import unittest
from unittest.mock import patch
from urllib.parse import parse_qs, urlsplit

from bench_table_test import SAMPLE_STD, SAMPLE_WARMUP, bt
from companion_test import Served, request
from installer.companion import benchmarks, report


PLAZA = SAMPLE_STD + 'scene: Lookout Landing\n'


class BenchmarkTest(Served):
    def setUp(self):
        super().setUp()
        self.app.install = self.state
        redactor = patch.object(report, 'default_redactor', return_value=report.Redactor(user='ExampleUser'))
        redactor.start()
        self.addCleanup(redactor.stop)

    def save(self, suffix, text=PLAZA):
        path = self.state / f'totk-bench-{suffix}.txt'
        path.write_text(text, encoding='utf-8')
        return path.name

    def listing(self):
        status, listing = request(self.app, 'GET', '/api/benchmarks', self.app.token)
        self.assertEqual(status, 200)
        return listing

    def preview(self, name, status=200, **options):
        code, result = request(self.app, 'POST', '/api/benchmarks/preview', self.app.token, {'id': name, **options})
        self.assertEqual(code, status, result)
        return result

    def test_discovery_and_invalid_files(self):
        self.assertEqual(request(self.app, 'GET', '/api/benchmarks')[0], 403)
        self.assertEqual(request(self.app, 'GET', '/page-benchmarks.js')[0], 200)
        self.assertEqual(self.listing()['runs'], [])
        (self.state / 'unrelated.txt').write_text(PLAZA)
        self.save('incomplete', 'report_format: 1')
        self.save('large', 'x' * 17000)
        self.save('duplicate', PLAZA + 'avg_fps: 92')
        for field in ('avg_fps: 60.0', 'duration_s: 60.0', 'peak_vram_mb: 8420', 'spikes: 0'):
            self.save(field.split(':')[0], PLAZA.replace(field, field.split(':')[0] + ': NaN'))
        self.save('duration', PLAZA.replace('duration_s: 60.0', 'duration_s: unavailable'))
        good = self.save('valid', PLAZA.replace('8420', 'unavailable').replace('55.6', 'unavailable'))
        listing = self.listing()
        self.assertEqual(len(listing['invalid']), 8)
        run, = listing['runs']
        self.assertEqual(run['id'], good)
        self.assertIsNone(run['metrics']['peak_vram_mb'])
        self.assertIsNone(run['metrics']['low_01_fps'])
        self.assertEqual(run['build_label'], '1.4.4')
        self.app.install = None
        self.assertFalse(self.listing()['install'])

    def test_comparison_and_matching(self):
        original = self.save('original')
        update = self.save('update', PLAZA.replace('18:00', '18:01').replace('1.4.4', '2.0.1'))
        gpu = self.save('gpu', PLAZA.replace('18:00', '18:02').replace('4090', '4080'))
        self.save('flight', PLAZA.replace('18:00', '18:03') + 'route: lookout-landing\nroute_version: 1\n')
        newest = self.save('newest', SAMPLE_WARMUP.replace('frame_gen: off', 'frame_gen: fsr3')
                           .replace('spikes: 0', 'spikes: 5').replace('100%', '80%') + 'scene: Lookout Landing\n')
        self.assertEqual(self.listing()['runs'][0]['id'], newest)
        result = self.preview(newest)
        flags = result['run']['flags']
        self.assertTrue(flags['frame_gen_on'] and flags['shader_warmup'])
        self.assertFalse(flags['standard'])
        comp = result['comparison']
        self.assertEqual(comp['baseline_id'], original)
        self.assertEqual(comp['deltas']['avg_fps']['delta'], -5.8)
        self.assertEqual(comp['deltas']['spikes']['direction'], 'worse')
        self.assertIsNone(comp['deltas']['spikes']['pct'])
        self.assertIn('render_scale', [c['key'] for c in comp['changes']])
        self.assertEqual(self.preview(update)['comparison']['baseline_id'], original)
        self.assertIsNone(self.preview(gpu)['comparison'])
        self.assertIsNone(self.preview(original)['comparison'])
        self.assertIsNone(self.preview(newest, baseline='none')['comparison'])
        self.assertEqual(self.preview(original, baseline=newest)['comparison']['deltas']['spikes']['direction'], 'better')
        self.assertTrue(self.preview(newest, baseline=gpu)['comparison']['caveats'])

    def test_frame_time_histogram(self):
        with_it = PLAZA + 'p50_frame_ms: 16.50\nframetime_hist_ms: <8:0,8-12:30,12-16.7:60,>=50:10\n'
        old, new = self.save('old'), self.save('new', with_it.replace('avg_fps: 60.0', 'avg_fps: 61.0'))
        detail = self.preview(new, baseline=old)
        self.assertEqual(detail['run']['histogram'][1:3], [{'bucket': '8-12', 'count': 30, 'pct': 30.0},
                                                          {'bucket': '12-16.7', 'count': 60, 'pct': 60.0}])
        self.assertEqual(detail['run']['metrics']['p50_frame_ms'], 16.5)
        self.assertEqual(detail['comparison']['baseline_histogram'], [])        # a report from before it
        for damaged in ('', 'unavailable', '<8:1,8-12', '<8:-1', '<8:0'):
            self.assertEqual(benchmarks.histogram(damaged), [])

    def test_form_and_discord_preview_round_trip(self):
        for suffix, text, standard in (
            ('plaza', PLAZA, True), ('warm', SAMPLE_WARMUP + 'scene: Lookout Landing\n', False),
            ('fg', PLAZA.replace('frame_gen: off', 'frame_gen: fsr3'), False),
            ('other', SAMPLE_STD + 'scene: Other scene\n', False),
            ('flight', SAMPLE_STD + 'route: lookout-landing\nroute_version: 1\n', False),
        ):
            with self.subTest(suffix):
                name = self.save(suffix, text + 'serial_number: PRIVATE\nusername: PRIVATE\n# PRIVATE\n')
                share = self.preview(name)['share']
                self.assertNotIn('PRIVATE', str(share))
                self.assertEqual(share['title'], 'NVIDIA GeForce RTX 4090 3840x2160')
                url = urlsplit(share['github_url'])
                self.assertEqual(url.netloc, 'github.com')
                self.assertEqual(url.path, '/EmperorRK/TOTK-Unbound/issues/new')
                self.assertEqual(parse_qs(url.query), {'template': ['6-performance-report.yml'],
                                 'title': [share['title']], 'scene': [share['scene']], 'report': [share['text']]})
                parsed, errors = bt.parse_report_text(share['text'])
                self.assertEqual(errors, [])
                self.assertEqual(parsed.standard, standard)
                self.assertEqual(parsed.fields['scene'], share['tag'])
                self.assertIn('4090', bt.render_markdown([parsed]))
                if suffix == 'flight':
                    self.assertEqual(self.preview(name, scene='lookout_landing')['share']['tag'], 'Other scene')
                    self.assertFalse(bt.parse_report_text(text)[0].standard)

    def test_location_confirmation_preserves_file(self):
        name = self.save('old', SAMPLE_STD)
        self.assertEqual(self.preview(name)['share'], {'needs_scene_confirmation': True})
        for choice, tag in [('lookout_landing', 'Lookout Landing'), ('other', 'Other scene')]:
            share = self.preview(name, scene=choice)['share']
            self.assertIn('scene: ' + tag, share['text'])
            self.assertEqual(share['tag'], tag)
        self.assertEqual((self.state / name).read_text(), SAMPLE_STD)
        self.save('old', SAMPLE_STD + 'scene: location unconfirmed\n')
        self.assertEqual(self.preview(name)['share'], {'needs_scene_confirmation': True})

    def test_cpu_brand_clock_is_safe(self):
        cpu = 'Intel(R) Core(TM) i7-8700K CPU @ 3.70GHz (12 threads)'
        name = self.save('intel', PLAZA.replace('AMD Ryzen 9 9950X3D (32 threads)', cpu))
        self.assertIn(cpu, self.preview(name)['share']['text'])
        self.save('intel', PLAZA.replace('AMD Ryzen', 'one@example.org'))
        self.assertIn('error', self.preview(name)['share'])

    def test_fail_closed(self):
        name = self.save('private')
        for value in ('ExampleUser', 'GPU serial: AC12345', 'one@example.org', r'D:\Games\Player',
                      '/tmp/profile', 'A' * 32):
            self.save('private', PLAZA.replace('NVIDIA GeForce RTX 4090', value))
            self.assertEqual(set(self.preview(name)['share']), {'error'})
        self.preview('../' + name, 400)
        self.preview(name, 400, baseline='../bad')
        self.preview(name, 400, scene='unexpected')
        self.preview('totk-bench-missing.txt', 404)
        self.preview(name, 404, baseline='totk-bench-missing.txt')
        self.assertFalse(benchmarks.valid_filename('totk-bench-..\\x.txt'))


if __name__ == '__main__':
    unittest.main()

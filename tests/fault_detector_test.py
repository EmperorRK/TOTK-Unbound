"""tools/fault_detector.py: the log lines it knows, the ones it must leave alone, and slow frames. python tests/fault_detector_test.py"""
import contextlib
import io
import json
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import fault_detector as fd  # noqa: E402

BOOT = ('boot: frames 900 presented (nvn calls 5, distinct 3, unimplemented 0, validation errors {}, shader failures {}, '
        'draws skipped 0)')
HEALTHY = [
    '[host] vk: pass marks off (not an AMD GPU; TOTK_PASS_CRUMBS=1 turns them on)',
    "[host] diag: aborts go to the port's crash report",
    '[host] vk_pipeline: stage library prebuild done: 9 of 9 variants in 12 ms',
    '[host] perf: slow frame 812: 61.0 ms; blocked pipeline 0.0 xlate 0.0 texture 0.0 astc 0.0 fence 1.0 pacing 0.0',
    '  child: FATAL: sm: service "lm" is not implemented',
    'fatal stub codec.Decode child exit 70: FATAL: unknown hardware Opus decoder',
    BOOT.format(0, 0),
]
BROKEN = {
    'graphics card lost': '[host] vk: device lost; no fault report (VK_EXT_device_fault not enabled)',
    'crash': 'ZGW [Boot] I: loadedFATAL: access violation (0xc0000005) at host 00007FF6 (totk+0x12), reading address 0x10',
    'Vulkan error': '[host] vk validation error: Validation Error: [ VUID-vkCmdDraw-None-02699 ]',
    'Vulkan errors counted': BOOT.format(12, 0),
    'shader failures': BOOT.format(0, 3),
}


def table(times, head='frame\tt_ms\tinterval_ms', sep='\t'):
    return '\n'.join([head] + [f'{i}{sep}0{sep}{ms}' for i, ms in enumerate(times)]) + '\n'


def run(*args):
    out = io.StringIO()
    out.reconfigure = lambda **_: None
    with contextlib.redirect_stdout(out):
        code = fd.main([str(a) for a in args])
    return code, out.getvalue()


class Logs(unittest.TestCase):
    def test_a_healthy_log_has_nothing(self):
        self.assertEqual(fd.read_log(HEALTHY), [])

    def test_each_fault(self):
        for kind, line in BROKEN.items():
            found = fd.read_log([*HEALTHY, line, line])
            self.assertEqual([(f['kind'], f['fault'], f['count'], f['line']) for f in found],
                             [(kind, True, 2, len(HEALTHY) + 1)])


class Frames(unittest.TestCase):
    def slow(self, times, **options):
        return [f['frame'] for f in fd.slow_frames(fd.read_frames(table(times)), **options)]

    def test_a_long_frame_is_slow(self):
        times = [16.6, 16.8, 16.7] * 100
        times[40] = times[250] = 68.0
        self.assertEqual(self.slow(times), [40, 250])

    def test_a_change_of_the_frame_rate_is_not(self):
        self.assertEqual(self.slow([16.7] * 300 + [33.3] * 300), [])

    def test_uneven_frames_are_not(self):
        self.assertEqual(self.slow([12.0, 28.0, 18.0, 35.0, 22.0] * 60), [])

    def test_a_short_run_and_the_first_frame_without_an_interval(self):
        self.assertEqual(self.slow([0.0, 16.0, 90.0, 16.0]), [2])

    def test_tables(self):
        self.assertEqual(fd.read_frames('# a note\nframe_ms\n16.5\n17\n1'), [(1, 16.5), (2, 17.0), (3, 1.0)])
        self.assertIsNone(fd.read_frames('group,scope,active,gpu_avg_ms\n"a","b",1,2.5\n'))   # vk_prof.c's export


class Command(unittest.TestCase):
    def test_an_install_folder(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / 'logs').mkdir(), (root / 'reports').mkdir()
            (root / 'logs/totk.log').write_text('\n'.join(HEALTHY), encoding='utf-8')
            (root / 'logs/pipeline_profile_1.csv').write_text('group,gpu_avg_ms\na,900\n', encoding='utf-8')
            self.assertEqual(run(root)[0], 0)
            with zipfile.ZipFile(root / 'reports/totk-report-1.zip', 'w') as z:
                z.writestr('log.txt', BROKEN['crash'])
                z.writestr('frametimes.tsv', table([16.7] * 99 + [80.0]))
            code, out = run(root, '--json')
            report = json.loads(out)
            self.assertEqual((code, report['ok'], len(report['logs']), report['unread']), (1, False, 2, []))
            self.assertEqual(report['frame_times'][0]['slow'], 1)

    def test_slow_frames_fail_only_when_asked(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'frames.tsv'
            path.write_text(table([16.7] * 99 + [80.0]), encoding='utf-8')
            self.assertEqual([run(path)[0], run(path, '--max-slow', 2)[0], run(path, '--max-slow', 0.5)[0]], [0, 0, 1])

    def test_nothing_to_read(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.assertEqual(run(tmp)[0], 2)
            self.assertEqual(run(Path(tmp) / 'missing.log')[0], 2)


if __name__ == '__main__':
    unittest.main()

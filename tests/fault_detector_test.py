"""Tests for tools/fault_detector.py."""
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import fault_detector  # noqa: E402


class FaultDetectorTests(unittest.TestCase):
    def test_clean_csv_reports_ok(self):
        with tempfile.TemporaryDirectory() as tmp:
            csv_path = Path(tmp) / 'perf.csv'
            rows = ['frame,frame_ms,time_s'] + [
                f'{i},{16.6 + (i % 3) * 0.1:.2f},{i * 0.0166:.3f}' for i in range(1, 201)
            ]
            csv_path.write_text('\n'.join(rows) + '\n', encoding='utf-8')
            report = fault_detector.run_detection([csv_path])
            self.assertEqual(report['status'], 'ok')
            self.assertEqual(len(report['csvs']), 1)
            self.assertEqual(report['csvs'][0]['hitch_count'], 0)
            self.assertAlmostEqual(report['csvs'][0]['median_ms'], 16.7, delta=0.2)

    def test_mad_hitch_detection_catches_planted_spikes(self):
        with tempfile.TemporaryDirectory() as tmp:
            csv_path = Path(tmp) / 'perf.csv'
            rows = ['frame,frametime_ms']
            for i in range(1, 201):
                ms = 68.5 if i in (40, 120) else 16.67
                rows.append(f'{i},{ms}')
            csv_path.write_text('\n'.join(rows) + '\n', encoding='utf-8')
            report = fault_detector.run_detection([csv_path])
            self.assertEqual(report['status'], 'warn')
            c = report['csvs'][0]
            self.assertEqual(c['hitch_count'], 2)
            self.assertEqual(c['severe_count'], 2)
            self.assertEqual({h['frame'] for h in c['top_hitches']}, {40, 120})

            strict_report = fault_detector.run_detection([csv_path], strict=True)
            self.assertEqual(strict_report['status'], 'fail')

    def test_log_detects_vulkan_and_crash_faults(self):
        with tempfile.TemporaryDirectory() as tmp:
            log_path = Path(tmp) / 'totk.log'
            log_path.write_text(
                'info: boot ok\n'
                'perf: slow frame 54.2 ms\n'
                'vk: VUID-VkGraphicsPipelineCreateInfo-renderPass-06046 validation error\n'
                'vk: device lost (VK_ERROR_DEVICE_LOST)\n',
                encoding='utf-8',
            )
            report = fault_detector.run_detection([log_path])
            self.assertEqual(report['status'], 'fail')
            self.assertGreaterEqual(report['log_summary']['critical'], 2)
            self.assertIn('vk_validation', report['log_summary']['by_category'])
            self.assertIn('device_lost', report['log_summary']['by_category'])
            self.assertIn('slow_frame', report['log_summary']['by_category'])

    def test_cli_json_and_dir_discovery(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / 'logs').mkdir()
            (root / 'logs' / 'totk.log').write_text('info: all good\n', encoding='utf-8')
            res = subprocess.run(
                [sys.executable, str(ROOT / 'tools' / 'fault_detector.py'), '--dir', str(root), '--json'],
                capture_output=True, text=True, check=False,
            )
            self.assertEqual(res.returncode, 0, res.stderr)
            data = json.loads(res.stdout)
            self.assertEqual(data['status'], 'ok')
            self.assertEqual(len(data['logs_scanned']), 1)


if __name__ == '__main__':
    unittest.main()

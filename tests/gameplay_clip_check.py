"""Check the gameplay recorder and its independent problem-report setting without a game.

python tests/gameplay_clip_check.py [--cc clang]
When FFmpeg is installed, also decode every video frame and audio sample.
"""
import argparse
import array
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
VULKAN = 'typedef void *VkInstance, *VkPhysicalDevice, *VkDevice, *VkQueue, *VkCommandBuffer; typedef int VkFormat;'


def check_avi(path, seconds, expected_frames, width=64, height=48, fps=15, has_audio=True, silent_middle=False):
    data = path.read_bytes()
    assert data[:4] == b'RIFF' and data[8:12] == b'AVI '
    assert b'MJPG' in data and (b'auds' in data) == has_audio
    header = data.index(b'avih') + 8
    usec, _, _, _, count, _, _, _, w, h = struct.unpack_from('<10I', data, header)
    assert (w, h) == (width, height), (path, w, h, width, height)
    assert count == seconds * fps and abs(count * usec - seconds * 1000000) < 2000, (path, count, usec, fps)
    if isinstance(expected_frames, int):
        expected_frames = [expected_frames + i for i in range(count)]
    assert len(expected_frames) == count
    print(f'{path.name}: {count} frames, {seconds} s @ {fps} fps, {w}x{h}' + ('' if has_audio else ' (video only)'))
    if not shutil.which('ffmpeg'):
        return
    cmd = ['ffmpeg', '-v', 'error', '-xerror', '-i', str(path)]
    gray = subprocess.check_output(cmd + ['-map', '0:v', '-pix_fmt', 'gray', '-f', 'rawvideo', '-'])
    stride = width * height
    assert len(gray) == count * stride
    for i, pixel in enumerate(gray[::stride]):
        assert abs(pixel - expected_frames[i] % 256) <= 2, (path, i, pixel, expected_frames[i] % 256)
    if not has_audio:
        return
    pcm = array.array('h', subprocess.check_output(cmd + ['-map', '0:a', '-f', 's16le', '-']))
    assert len(pcm) == seconds * 24000, (path, len(pcm))
    if silent_middle:
        head, gap, tail = pcm[:24000], pcm[24000:48000], pcm[48000:]
        assert min(head) < -8000 and max(head) > 8000 and all(head)
        assert not any(gap)
        assert min(tail) < -8000 and max(tail) > 8000 and all(tail)
    else:
        assert min(pcm) < -8000 and max(pcm) > 8000 and all(pcm)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--cc', default=os.environ.get('CC', 'clang'))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        (folder / 'vulkan').mkdir()
        (folder / 'vulkan/vulkan.h').write_text(VULKAN)
        for sub in ('clips', 'reports'):
            (folder / 'game' / sub).mkdir(parents=True)
        runtime = ROOT / 'runtime'
        exe = folder / 'check.exe'
        sources = [ROOT / 'tests/gameplay_clip_check.c']
        sources += [runtime / name for name in ('jpeg_enc.c', 'report_pack.c', 'deflate_fixed.c', 'redact.c')]
        subprocess.run([args.cc, '-O2', '-std=gnu11', '-Wall', '-I', folder, '-I', runtime, *sources, '-o', exe,
                        *([] if os.name == 'nt' else ['-lm'])], check=True)
        subprocess.run([exe], cwd=folder, check=True)
        clips = folder / 'game/clips'
        assert len(list(clips.iterdir())) == 11
        check_avi(clips / 'clip-20261228-000000.avi', 1, 1, has_audio=False)
        for suffix, seconds, first in [('-2', 2, 16), ('-3', 20, 106), ('-4', 20, 121), ('-5', 1, 436)]:
            check_avi(clips / f'clip-20261228-000000{suffix}.avi', seconds, first)
        gap_frames = list(range(451, 466)) + [465] * 15 + list(range(466, 481))
        check_avi(clips / 'clip-20261228-000000-6.avi', 3, gap_frames, silent_middle=True)
        check_avi(clips / 'clip-20261228-000000-7.avi', 1, 481, width=80, height=48)
        check_avi(clips / 'clip-20261228-000000-8.avi', 2, 496, fps=30, has_audio=False)
        check_avi(clips / 'clip-20261228-000000-9.avi', 35, 556, fps=15)
        check_avi(clips / 'clip-20261228-000000-10.avi', 1, 1081, fps=60)
        check_avi(clips / 'clip-20261228-000000-11.avi', 3, 1141, width=1280, height=720, fps=30)
        reports = folder / 'game/reports'
        with zipfile.ZipFile(reports / 'totk-report-20261228-000000.zip') as archive:
            assert b'texture_heap: 537 of 559 MiB used, peak 550 MiB' in archive.read('report.txt')
            assert 'video.avi' not in archive.namelist() and 'video_frames.tsv' not in archive.namelist()
        with zipfile.ZipFile(reports / 'totk-report-20261228-000000-2.zip') as archive:
            assert archive.testzip() is None
            report = archive.read('report.txt')
            assert b'COOP_PASSWORD = <private>' in report and b'COOP_PASSWORD = x' not in report
            assert b'example.lan' not in report and b'COOP_MODE = join' in report
            check_avi(Path(archive.extract('video.avi', folder)), 1, 406)
        with zipfile.ZipFile(reports / 'totk-report-20261228-000000-3.zip') as archive:
            check_avi(Path(archive.extract('video.avi', folder)), 3, list(range(1141, 1231, 2)), width=852, height=480)
        print('gameplay clips and reports passed', 'including FFmpeg decode' if shutil.which('ffmpeg') else '(decode skipped)')


if __name__ == '__main__':
    main()

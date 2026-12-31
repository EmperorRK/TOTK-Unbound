#!/usr/bin/env python3
"""Find what went wrong in a run: crashes, a lost graphics card, Vulkan errors and frames that took far too long.

    python tools/fault_detector.py logs/totk.log
    python tools/fault_detector.py reports/totk-report-20261219-041714.zip
    python tools/fault_detector.py <install folder>                 its logs, flight recordings and problem reports
    python tools/fault_detector.py frames.tsv --max-slow 2 --json

It reads logs, frame time tables (frames.tsv of the flight recorder, frametimes.tsv of a problem report, or a .csv with
an interval_ms, frame_ms or frametime_ms column) and problem report zips. Only the standard library is needed.

A frame counts as slow when it took much longer than the frames around it (the median absolute deviation of those
frames), so a scene that runs at a steady 30 fps has none. The log of a --probe-* run holds faults made on purpose.

Exit code: 0 nothing broke (warnings and slow frames are only listed), 1 a fault, or more slow frames than --max-slow,
2 nothing to read or a wrong command line.
"""
import argparse
import bisect
import csv
import json
import math
import re
import statistics
import sys
import zipfile
from pathlib import Path

FRAME_TIME = ('interval_ms', 'frame_ms', 'frametime_ms')
AROUND = 60           # frames on each side a frame is compared with
SIGMA = 1.4826        # a median absolute deviation times this is a standard deviation, for normally spread values
STEADY = 0.05         # a frame time spreads by at least this share of the median, so a locked frame rate finds no noise
SHOWN = 5

# (kind, a fault rather than a warning, pattern), with the words runtime/ prints. A plugin's text without a line end can
# stand before ours on the same line, so none is tied to the line's start.
RULES = [(kind, fault, re.compile(pattern)) for kind, fault, pattern in (
    ('graphics card lost', True, r'vk: device lost|device lost\?\)'),                    # vk_fault.c, vk_sync.c, gfx_present.c
    ('crash', True, r'(?<!child: )(?<!\d: )FATAL: '),                                    # crash.c, dispatch.c; not a probe's child
    ('Vulkan error', True, r'vk validation error: '),                                    # vk_device.c
    ('Vulkan errors counted', True, r'boot: frames .*validation errors [1-9]'),          # boot.c
    ('shader failures', True, r'boot: frames .*shader failures [1-9]'),
    ('Vulkan warning', False, r'vk validation warning: '),
    ('driver crashed on shaders', False, r'vk_crashlist: the driver crashed while'),     # vk_crashlist.c
    ('start stalled', False, r'loadwin: startup stall detected'),                        # loadwin.c
    ('texture heap too small', False, r'resolution: the texture heap gets .* short'),    # heap_growth.c
)]


def read_log(lines):
    """[{kind, fault, count, line, text}] in the order each kind first appears; line and text are the first one's."""
    found = {}
    for number, line in enumerate(lines, 1):
        for kind, fault, pattern in RULES:
            hit = pattern.search(line)
            if not hit:
                continue
            if kind in found:
                found[kind]['count'] += 1
            else:
                found[kind] = {'kind': kind, 'fault': fault, 'count': 1, 'line': number,
                               'text': line[hit.start():].strip()[:200]}
    return list(found.values())


def read_frames(text):
    """[(frame, ms)] of a table with a frame time column, None for any other table."""
    lines = [line for line in text.splitlines() if line.strip() and not line.startswith('#')]
    if not lines:
        return None
    rows = csv.reader(lines, delimiter='\t' if '\t' in lines[0] else ',')
    head = [name.strip().lower() for name in next(rows)]
    at = next((head.index(name) for name in FRAME_TIME if name in head), None)
    if at is None:
        return None
    frame_at, frames = head.index('frame') if 'frame' in head else None, []
    for number, row in enumerate(rows, 1):
        try:
            ms = float(row[at])
            frame = number if frame_at is None else int(row[frame_at])
        except (ValueError, IndexError):   # the last line of a run that was killed
            continue
        if math.isfinite(ms) and ms > 0:   # the first frame has no interval
            frames.append((frame, ms))
    return frames


def slow_frames(frames, limit=6.0, min_ms=25.0):
    """The frames more than limit deviations over the median of the frames around them, and at least min_ms long."""
    times, slow = [ms for _, ms in frames], []
    window = sorted(times[:AROUND])
    for i, (frame, ms) in enumerate(frames):
        if i + AROUND < len(times):
            bisect.insort(window, times[i + AROUND])
        if i > AROUND:
            del window[bisect.bisect_left(window, times[i - AROUND - 1])]
        if ms < min_ms:
            continue
        usual = statistics.median(window)
        spread = max(statistics.median(abs(t - usual) for t in window) * SIGMA, usual * STEADY)
        if ms > usual + limit * spread:
            slow.append({'frame': frame, 'ms': round(ms, 2), 'usual_ms': round(usual, 2)})
    return slow


def frame_report(frames, limit, min_ms):
    times = sorted(ms for _, ms in frames)
    slow = slow_frames(frames, limit, min_ms)
    return {'frames': len(times), 'median_ms': round(statistics.median(times), 2),
            'p99_ms': round(times[math.ceil(len(times) * 0.99) - 1], 2), 'max_ms': round(times[-1], 2),
            'slow': len(slow), 'slow_percent': round(100 * len(slow) / len(times), 2),
            'slowest': sorted(slow, key=lambda f: -f['ms'])[:SHOWN]}


def texts(path):
    """(name, text) of each file to read: path itself, or a problem report's log and frame times."""
    if path.suffix.lower() != '.zip':
        yield str(path), path.read_text(encoding='utf-8-sig', errors='replace')
        return
    with zipfile.ZipFile(path) as z:
        for name in ('log.txt', 'frametimes.tsv'):
            if name in z.namelist():
                yield f'{path}/{name}', z.read(name).decode('utf-8', 'replace')


def inputs(folder):
    """A folder's logs, flight recordings and problem reports. Its .csv files are GPU profiles, not frame times."""
    for pattern in ('*.log', 'logs/*.log', 'frames.tsv', '*/frames.tsv', '*/*/frames.tsv', 'totk-report-*.zip',
                    'reports/totk-report-*.zip'):
        yield from sorted(folder.glob(pattern))


def detect(paths, limit=6.0, min_ms=25.0, max_slow=None):
    logs, tables, unread = [], [], []
    for path in paths:
        try:
            files = list(texts(path))
        except (OSError, zipfile.BadZipFile) as e:
            unread.append({'file': str(path), 'why': str(e)})
            continue
        if not files:
            unread.append({'file': str(path), 'why': 'no problem report of the game'})
        for name, text in files:
            if not name.lower().endswith(('.tsv', '.csv')):
                logs.append({'file': name, 'found': read_log(text.splitlines())})
                continue
            frames = read_frames(text)
            if frames:
                tables.append({'file': name, **frame_report(frames, limit, min_ms)})
            else:
                unread.append({'file': name, 'why': 'no frame times in it'})
    broke = (any(hit['fault'] for log in logs for hit in log['found'])
             or max_slow is not None and any(t['slow_percent'] > max_slow for t in tables))
    return {'ok': not broke, 'logs': logs, 'frame_times': tables, 'unread': unread}


def lines_of(report):
    for log in report['logs']:
        yield f"{log['file']}: {'nothing found' if not log['found'] else ''}".rstrip()
        for hit in log['found']:
            yield (f"  {'FAULT' if hit['fault'] else 'warning'}  {hit['kind']}"
                   f"{' x' + str(hit['count']) if hit['count'] > 1 else ''}, line {hit['line']}: {hit['text']}")
    for t in report['frame_times']:
        yield (f"{t['file']}: {t['frames']} frames, median {t['median_ms']} ms, 99 % within {t['p99_ms']} ms, longest "
               f"{t['max_ms']} ms; {t['slow']} slow ({t['slow_percent']} %)")
        for f in t['slowest']:
            yield f"  slow     frame {f['frame']}: {f['ms']} ms, {f['usual_ms']} ms is usual there"
    for u in report['unread']:
        yield f"{u['file']}: not read, {u['why']}"


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('paths', nargs='+', type=Path, help='logs, frame time tables, problem report zips or folders')
    ap.add_argument('--limit', type=float, default=6.0, help='deviations over the usual frame time (default 6)')
    ap.add_argument('--min-ms', type=float, default=25.0, help='a shorter frame is never slow (default 25)')
    ap.add_argument('--max-slow', type=float, metavar='PERCENT', help='exit 1 when more frames than this are slow')
    ap.add_argument('--json', action='store_true', help='the whole result as JSON')
    a = ap.parse_args(argv)
    paths = [p for path in a.paths for p in (inputs(path) if path.is_dir() else [path])]
    report = detect(paths, a.limit, a.min_ms, a.max_slow)
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')
    print(json.dumps(report, indent=2, ensure_ascii=False) if a.json else '\n'.join(lines_of(report)) or 'nothing to read')
    if not report['logs'] and not report['frame_times']:
        return 2
    return 0 if report['ok'] else 1


if __name__ == '__main__':
    sys.exit(main())

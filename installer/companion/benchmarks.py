"""Discover community benchmarks beside the game and prepare local comparisons and share previews."""
from __future__ import annotations

import re
from datetime import datetime
from pathlib import Path
from urllib.parse import urlencode

from .. import updatecheck
from . import bench_report

BENCH_FILE_RE = re.compile(r'^totk-bench-[A-Za-z0-9._-]+\.txt$')
DISCORD_FORUM = 'https://discord.com/channels/1581004066295779392/1581719459146506261'
GITHUB_TEMPLATE = '6-performance-report.yml'
GITHUB_ISSUE_BASE = f'https://github.com/{updatecheck.REPO}/issues/new'

DIFF_FIELDS = (
    ('gpu', 'GPU'),
    ('cpu', 'CPU'),
    ('build', 'Build'),
    ('game_version', 'Game version'),
    ('driver', 'Driver'),
    ('output_resolution', 'Output resolution'),
    ('render_scale', 'Render scale'),
    ('preset', 'Preset'),
    ('upscaler', 'Upscaler'),
    ('frame_gen', 'Frame generation'),
    ('fps_cap', 'FPS cap'),
    ('vsync', 'VSync'),
    ('zgw', 'ZGW'),
    ('mods', 'Mods'),
    ('scene', 'Scene'),
    ('route', 'Benchmark flight'),
    ('route_version', 'Flight version'),
    ('shader_warmup', 'Shader warm-up'),
)


def valid_filename(name: str) -> bool:
    return isinstance(name, str) and bool(BENCH_FILE_RE.fullmatch(name)) and '..' not in name


def _scene_status(fields):
    scene = fields.get('scene', '').lower()
    if fields.get('route') or scene.startswith('flight'):
        return 'flight'
    if scene in ('lookout landing', bench_report.LOOKOUT.lower()):
        return 'lookout_landing'
    if scene in ('', 'unconfirmed', 'location unconfirmed'):
        return 'unconfirmed'
    return 'other'


def parse_histogram(raw: str | None) -> list[dict]:
    """Parse frametime_hist_ms ('<8:10,8-12:50,...') into [{bucket, count, pct}]."""
    if not raw or raw == 'unavailable':
        return []
    pairs: list[tuple[str, int]] = []
    for part in raw.split(','):
        if ':' not in part:
            continue
        label, count_s = part.split(':', 1)
        label = label.strip()
        try:
            count = int(count_s.strip())
        except ValueError:
            continue
        if label and count >= 0:
            pairs.append((label, count))
    total = sum(c for _, c in pairs) or 1
    return [{'bucket': label, 'count': count, 'pct': round(count * 100.0 / total, 2)} for label, count in pairs]


def _run(report):
    f = report.fields
    metrics = {}
    for key in bench_report.FLOAT_KEYS + bench_report.INT_KEYS:
        value = f.get(key, 'unavailable')
        convert = float if key in bench_report.FLOAT_KEYS else int
        metrics[key] = None if value == 'unavailable' else convert(value)
    metrics['vram_source'] = f.get('vram_source', 'unavailable')
    histogram = parse_histogram(f.get('frametime_hist_ms'))
    scene = _scene_status(f)
    return {
        'id': report.source,
        'timestamp_utc': f.get('timestamp_utc', ''),
        'build_label': updatecheck.display_version(f['build']),
        'game_version': f['game_version'],
        'fields': f,
        'metrics': metrics,
        'histogram': histogram,
        'flags': {
            'standard': report.standard and scene == 'lookout_landing',
            'frame_gen_on': f['frame_gen'].lower() != 'off',
            'frame_gen': f['frame_gen'],
            'shader_warmup': f['shader_warmup'].lower() == 'yes',
            'duration_standard': 55 <= metrics['duration_s'] <= 65,
            'scene_status': scene,
            'scene': f.get('scene', ''),
            'route': f.get('route', ''),
        },
    }


def discover(install):
    """Newest first. Never follow links or include file contents outside the recorder's schema."""
    valid, invalid = [], []
    if not install:
        return [], []
    try:
        paths = sorted(Path(install).glob('totk-bench-*.txt'))
    except OSError:
        return [], []
    for path in paths:
        if not valid_filename(path.name):
            continue
        try:
            if path.is_symlink() or not path.is_file():
                continue
            with path.open('rb') as stream:
                raw = stream.read(16385)
            if len(raw) > 16384:
                invalid.append({'id': path.name, 'errors': ['Report exceeds 16 KiB']})
                continue
            report, errors = bench_report.parse_report_text(raw.decode('utf-8-sig'), path.name)
            if errors:
                invalid.append({'id': path.name, 'errors': errors})
                continue
            run = _run(report)
            try:
                stamp = datetime.fromisoformat(run['timestamp_utc']).timestamp()
            except (ValueError, OverflowError, OSError):
                stamp = path.stat().st_mtime
            valid.append((stamp, path.name, run))
        except (OSError, UnicodeError):
            invalid.append({'id': path.name, 'errors': ['Cannot read benchmark file']})
    return [run for _, _, run in sorted(valid, reverse=True)], invalid


def choose_baseline(run, runs):
    """Prefer the same build. A previous build on this PC can show the effect of an update."""
    fields = run['fields']
    fallback = None
    if any(fields[k].lower() == 'unavailable' for k in ('gpu', 'cpu')):
        return None, ''
    for earlier in runs[runs.index(run) + 1:]:
        other = earlier['fields']
        if any(fields[k].casefold() != other[k].casefold() for k in ('gpu', 'cpu')):
            continue
        if any(fields.get(k) != other.get(k) for k in ('route', 'route_version')):
            continue
        if run['flags']['scene_status'] != earlier['flags']['scene_status']:
            continue
        if fields['build'] == other['build']:
            return earlier, 'Previous run on the same GPU, CPU and build'
        if fallback is None:
            fallback = earlier
    return fallback, 'Same GPU and CPU on a different build'


def _metric_delta(cur: float | int | None, base: float | int | None, higher_better: bool) -> dict | None:
    if cur is None or base is None:
        return None
    diff = cur - base
    pct = (diff / base * 100.0) if base > 0 else None
    if diff == 0:
        direction = 'same'
    elif (diff > 0) == higher_better:
        direction = 'better'
    else:
        direction = 'worse'
    return {
        'current': cur,
        'baseline': base,
        'delta': round(diff, 2) if isinstance(diff, float) else diff,
        'pct': round(pct, 1) if pct is not None else None,
        'direction': direction,
    }


def compare_runs(run: dict, baseline: dict | None, match_reason: str = '') -> dict | None:
    """Compare `run` against `baseline`, returning metric deltas, setting diffs, and caveats."""
    if baseline is None:
        return None
    cm, bm = run['metrics'], baseline['metrics']
    cf, bf = run['fields'], baseline['fields']

    deltas = {
        'avg_fps': _metric_delta(cm['avg_fps'], bm['avg_fps'], higher_better=True),
        'shown_fps': _metric_delta(cm['shown_fps'], bm['shown_fps'], higher_better=True),
        'low_1_fps': _metric_delta(cm['low_1_fps'], bm['low_1_fps'], higher_better=True),
        'low_01_fps': _metric_delta(cm['low_01_fps'], bm['low_01_fps'], higher_better=True),
        'avg_frame_ms': _metric_delta(cm['avg_frame_ms'], bm['avg_frame_ms'], higher_better=False),
        'max_frame_ms': _metric_delta(cm['max_frame_ms'], bm['max_frame_ms'], higher_better=False),
        'spikes': _metric_delta(cm['spikes'], bm['spikes'], higher_better=False),
        'peak_vram_mb': _metric_delta(cm['peak_vram_mb'], bm['peak_vram_mb'], higher_better=False),
    }

    changes: list[dict] = []
    for key, label in DIFF_FIELDS:
        bv = bf.get(key, '')
        cv = cf.get(key, '')
        if bv != cv:
            if key == 'build':
                bv, cv = baseline['build_label'], run['build_label']
                if bv == cv:
                    cv += ' (different revision)'
            changes.append({
                'key': key,
                'label': label,
                'before': bv or '(not set)',
                'after': cv or '(not set)',
            })

    caveats: list[str] = []
    if run['flags']['frame_gen_on'] != baseline['flags']['frame_gen_on']:
        caveats.append('Frame generation differs. Compare game FPS to exclude generated frames.')
    if run['flags']['shader_warmup'] != baseline['flags']['shader_warmup']:
        caveats.append('Shader warm-up can lower the 1% and 0.1% lows and add spikes.')
    if abs(cm['duration_s'] - bm['duration_s']) > 1:
        caveats.append('Run lengths differ. Longer runs have more time to accumulate spikes.')
    if cf['output_resolution'].lower() != bf['output_resolution'].lower():
        caveats.append('Output resolution differs between these runs.')
    if (cf.get('scene') or '').lower() != (bf.get('scene') or '').lower() or any(
            cf.get(key) != bf.get(key) for key in ('route', 'route_version')):
        caveats.append('Runs were recorded in different scenes or benchmark flights.')
    elif run['flags']['scene_status'] in ('other', 'unconfirmed'):
        caveats.append('Check that both runs used the same spot and camera angle.')
    if cf['gpu'].lower() != bf['gpu'].lower() or cf['cpu'].lower() != bf['cpu'].lower():
        caveats.append('Hardware (GPU or CPU) differs between these runs.')

    return {
        'baseline_id': baseline['id'],
        'baseline_timestamp_utc': baseline['timestamp_utc'],
        'baseline_build_label': baseline['build_label'],
        'baseline_game_version': baseline['game_version'],
        'baseline_histogram': baseline.get('histogram') or [],
        'match_reason': match_reason or 'Selected baseline run',
        'deltas': deltas,
        'changes': changes,
        'caveats': caveats,
    }


# Free-form fields like the driver name can contain unexpected text in a hand-edited file.
# Block the entire preview if a value looks private, including the values used to construct the title.
_PRIVATE = re.compile(
    r"\\|/(?!\s)|@|\x60|\b(?:user(?:name)?|serial(?:[\s_-]*(?:number|no))?|s/n|uuid|hostname|key)\b"
    r"|\b[A-F0-9]{20,}\b|\b[A-Z0-9]{16,}\b", re.I)


def build_share_payload(run, redactor, scene_choice=None):
    """Both destinations use the exact same plain text. An unknown scene requires a choice first."""
    status = run['flags']['scene_status']
    if status == 'flight':
        status = 'other'
    elif scene_choice:
        status = scene_choice
    if status == 'unconfirmed':
        return {'needs_scene_confirmation': True}
    lookout = status == 'lookout_landing'
    tag = 'Lookout Landing' if lookout else 'Other scene'
    fields = dict(run['fields'], scene=tag)
    for key, value in fields.items():
        # Intel brand strings can include a clock speed such as "CPU @ 3.70GHz".
        checked = re.sub(r' @ \d+(?:\.\d+)?\s*[GM]Hz\b', '', value, flags=re.I) if key == 'cpu' else value
        if _PRIVATE.search(checked) or not value.isprintable() or redactor(value) != value:
            return {'error': f'Sharing blocked. Check the {key} field in the original file for private information.'}

    title = f"{fields['gpu']} {fields['output_resolution']}"
    lines = ['# TotK Recomp Community Performance Report', 'report_format: 1']
    lines.extend(f'{k}: {v}' for k, v in fields.items() if k != 'report_format')
    text = '\n'.join(lines)
    scene = bench_report.LOOKOUT if lookout else bench_report.OTHER
    query = urlencode({'template': GITHUB_TEMPLATE, 'title': title, 'scene': scene, 'report': text})
    if len(title) > 100 or len(text) > 2000 or len(query) > 7000:
        return {'error': 'This report is too long to share in one post. Check the original file.'}
    return {
        'title': title, 'scene': scene, 'tag': tag, 'text': text,
        'github_url': f'{GITHUB_ISSUE_BASE}?{query}', 'discord_url': DISCORD_FORUM,
    }

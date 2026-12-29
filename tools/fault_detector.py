"""Automated fault detector for TOTK: Unbound perf CSVs and runtime logs.

Standard library only. Scans frame-time CSVs for MAD-based frame hitches and scans runtime logs
(totk.log, logs/*.log, totk-bench-*.txt) for Vulkan validation errors, device-lost events,
crashes, shader compiler crashes, stalls, memory exhaustion, and slow-frame bursts.

    python tools/fault_detector.py logs/totk.log [perf.csv ...]
    python tools/fault_detector.py --dir <install_or_logs_dir> --json
    python tools/fault_detector.py perf.csv --mad-threshold 6.0 --min-ms 33.3

Exit codes:
    0   no critical faults detected (warnings may still be reported)
    1   one or more critical faults (crashes, device lost, Vulkan errors, severe hitch storm)
    2   invalid command line or no readable inputs
"""
from __future__ import annotations

import argparse
import csv
import json
import math
import re
import statistics
import sys
from dataclasses import asdict, dataclass
from pathlib import Path

MAD_SCALE = 0.6744897501960817   # Phi^-1(0.75), converts MAD to a consistent sigma estimator

FRAMETIME_COLUMNS = (
    'frame_ms', 'frametime_ms', 'frame_time_ms', 'interval_ms', 'dt_ms',
    'frametime', 'frame_time', 'ms', 'duration_ms',
)
FRAME_INDEX_COLUMNS = ('frame', 'frame_index', 'frame_num', 'index', 'id')
TIMESTAMP_COLUMNS = ('timestamp', 'time_s', 'time', 'elapsed_s', 't_s')

# (category, severity, compiled regex, human label)
# severity: 'critical' fails the run (exit 1); 'warning' is reported without failing unless --strict.
LOG_RULES: tuple[tuple[str, str, re.Pattern[str], str], ...] = (
    ('device_lost', 'critical', re.compile(
        r'VK_ERROR_DEVICE_LOST|vk:\s*device\s+lost|device\s+lost\b|vk:\s*pass\s+marks', re.I),
     'Vulkan device lost / GPU hang'),
    ('vk_validation', 'critical', re.compile(
        r'VUID-[A-Za-z0-9_-]+|validation\s+error|vk_validation.*error', re.I),
     'Vulkan validation error'),
    ('crash', 'critical', re.compile(
        r'\brt_fatal\b|unhandled\s+exception|EXCEPTION_ACCESS_VIOLATION|SIGSEGV|SIGABRT|SIGBUS|crash\s+report\b|^fatal:', re.I),
     'Runtime crash / fatal error'),
    ('oom', 'critical', re.compile(
        r'VK_ERROR_OUT_OF_(?:DEVICE|HOST)_MEMORY|out\s+of\s+(?:video\s+)?memory|heap\s+(?:full|exhausted)', re.I),
     'Out of memory / heap exhaustion'),
    ('shader_crash', 'warning', re.compile(
        r'driver\s+crashed\s+while\s+building\s+shaders|shader-prepare-journal|shader-prepare-skip', re.I),
     'Graphics driver shader-compiler crash'),
    ('stall', 'warning', re.compile(
        r'\bstall:|watchdog\s+timeout|deadlock|frame\s+stalled', re.I),
     'Main/render thread stall'),
    ('slow_frame', 'warning', re.compile(
        r'perf:\s*slow\s+frame', re.I),
     'Slow frame logged'),
    ('audio_underrun', 'warning', re.compile(
        r'audio:\s*underrun|audio\s+buffer\s+underrun', re.I),
     'Audio underrun'),
)


@dataclass
class LogHit:
    file: str
    line: int
    category: str
    severity: str
    label: str
    text: str


@dataclass
class Hitch:
    frame: int
    frame_ms: float
    modified_z: float
    timestamp: str | None = None


@dataclass
class CsvSummary:
    file: str
    samples: int
    column: str
    mean_ms: float
    median_ms: float
    mad_ms: float
    p95_ms: float
    p99_ms: float
    p999_ms: float
    max_ms: float
    hitch_count: int
    severe_count: int
    hitch_rate_pct: float
    top_hitches: list[Hitch]


def _percentile(sorted_vals: list[float], pct: float) -> float:
    if not sorted_vals:
        return 0.0
    if len(sorted_vals) == 1:
        return sorted_vals[0]
    rank = (pct / 100.0) * (len(sorted_vals) - 1)
    lo = int(math.floor(rank))
    hi = min(lo + 1, len(sorted_vals) - 1)
    frac = rank - lo
    return sorted_vals[lo] * (1.0 - frac) + sorted_vals[hi] * frac


def _try_float(value: str) -> float | None:
    try:
        v = float(value.strip())
    except (ValueError, AttributeError):
        return None
    return v if math.isfinite(v) and v >= 0.0 else None


def analyze_csv(
    path: Path,
    mad_threshold: float = 6.0,
    min_ms: float = 33.3,
    severe_ms: float = 50.0,
    top_n: int = 10,
) -> CsvSummary | None:
    """Parse a performance CSV and detect MAD-based frame-time hitches."""
    text = path.read_text(encoding='utf-8-sig', errors='replace')
    lines = [ln for ln in text.splitlines() if ln.strip() and not ln.lstrip().startswith('#')]
    if not lines:
        return None

    reader = csv.reader(lines)
    rows = list(reader)
    if not rows:
        return None

    first = [c.strip() for c in rows[0]]
    lower = [c.lower() for c in first]
    has_header = any(_try_float(c) is None for c in first)

    col_idx = 0
    col_name = 'column_0'
    frame_idx: int | None = None
    time_idx: int | None = None
    data_rows = rows[1:] if has_header else rows

    if has_header:
        for name in FRAMETIME_COLUMNS:
            if name in lower:
                col_idx = lower.index(name)
                col_name = first[col_idx]
                break
        else:
            # Fall back to the first column containing 'ms' or 'frame' with numeric data.
            for idx, name in enumerate(lower):
                if 'ms' in name or 'frametime' in name:
                    col_idx = idx
                    col_name = first[idx]
                    break
            else:
                col_name = first[0]
        for name in FRAME_INDEX_COLUMNS:
            if name in lower:
                frame_idx = lower.index(name)
                break
        for name in TIMESTAMP_COLUMNS:
            if name in lower:
                time_idx = lower.index(name)
                break

    samples: list[tuple[int, float, str | None]] = []
    for row_num, row in enumerate(data_rows, start=1):
        if col_idx >= len(row):
            continue
        val = _try_float(row[col_idx])
        if val is None:
            continue
        frame = row_num
        if frame_idx is not None and frame_idx < len(row):
            try:
                frame = int(float(row[frame_idx]))
            except ValueError:
                pass
        ts = row[time_idx].strip() if (time_idx is not None and time_idx < len(row) and row[time_idx].strip()) else None
        samples.append((frame, val, ts))

    if not samples:
        return None

    values = [v for _, v, _ in samples]
    sorted_vals = sorted(values)
    median_ms = statistics.median(sorted_vals)
    abs_devs = [abs(v - median_ms) for v in values]
    mad_ms = statistics.median(abs_devs)

    hitches: list[Hitch] = []
    severe_count = 0
    for frame, val, ts in samples:
        if val >= severe_ms:
            severe_count += 1
        if mad_ms > 1e-9:
            mod_z = MAD_SCALE * (val - median_ms) / mad_ms
            is_hitch = mod_z >= mad_threshold and val >= min_ms
        else:
            # Constant-pacing baseline (MAD == 0): flag clear outliers above min_ms and 1.75x median.
            mod_z = (val - median_ms) / max(median_ms * 0.05, 0.25) if val > median_ms else 0.0
            is_hitch = val >= min_ms and val >= median_ms * 1.75
        if is_hitch:
            hitches.append(Hitch(frame=frame, frame_ms=round(val, 3), modified_z=round(mod_z, 2), timestamp=ts))

    hitches.sort(key=lambda h: h.frame_ms, reverse=True)
    return CsvSummary(
        file=str(path),
        samples=len(values),
        column=col_name,
        mean_ms=round(statistics.fmean(values), 3),
        median_ms=round(median_ms, 3),
        mad_ms=round(mad_ms, 3),
        p95_ms=round(_percentile(sorted_vals, 95.0), 3),
        p99_ms=round(_percentile(sorted_vals, 99.0), 3),
        p999_ms=round(_percentile(sorted_vals, 99.9), 3),
        max_ms=round(sorted_vals[-1], 3),
        hitch_count=len(hitches),
        severe_count=severe_count,
        hitch_rate_pct=round(len(hitches) * 100.0 / len(values), 3),
        top_hitches=hitches[:top_n],
    )


def analyze_log(path: Path, max_hits: int = 200) -> list[LogHit]:
    """Scan a log file for Vulkan errors, crashes, stalls, OOMs, and slow frames."""
    hits: list[LogHit] = []
    with path.open('r', encoding='utf-8', errors='replace') as stream:
        for lineno, raw in enumerate(stream, start=1):
            line = raw.strip()
            if not line:
                continue
            for category, severity, pattern, label in LOG_RULES:
                if pattern.search(line):
                    hits.append(LogHit(
                        file=str(path),
                        line=lineno,
                        category=category,
                        severity=severity,
                        label=label,
                        text=line[:240],
                    ))
                    if len(hits) >= max_hits:
                        return hits
                    break
    return hits


def discover_inputs(directory: Path) -> tuple[list[Path], list[Path]]:
    """Find log and perf CSV files under an install or logs directory."""
    csvs: list[Path] = []
    logs: list[Path] = []
    candidates = [directory]
    if (directory / 'logs').is_dir():
        candidates.append(directory / 'logs')
    seen: set[Path] = set()
    for folder in candidates:
        if not folder.is_dir():
            continue
        for item in sorted(folder.iterdir()):
            if not item.is_file() or item in seen:
                continue
            seen.add(item)
            suffix = item.suffix.lower()
            if suffix == '.csv':
                csvs.append(item)
            elif suffix == '.log':
                logs.append(item)
    return csvs, logs


def run_detection(
    paths: list[Path],
    mad_threshold: float = 6.0,
    min_ms: float = 33.3,
    severe_ms: float = 50.0,
    max_hitch_rate: float = 5.0,
    strict: bool = False,
) -> dict:
    """Analyze the given CSV and log files and return a structured report dict."""
    csv_results: list[CsvSummary] = []
    log_hits: list[LogHit] = []
    scanned_logs: list[str] = []
    skipped: list[str] = []

    for path in paths:
        if not path.is_file():
            skipped.append(str(path))
            continue
        if path.suffix.lower() == '.csv':
            summary = analyze_csv(path, mad_threshold=mad_threshold, min_ms=min_ms, severe_ms=severe_ms)
            if summary is not None:
                csv_results.append(summary)
            else:
                skipped.append(str(path))
        else:
            scanned_logs.append(str(path))
            log_hits.extend(analyze_log(path))

    category_counts: dict[str, int] = {}
    critical_hits = 0
    warning_hits = 0
    for hit in log_hits:
        category_counts[hit.category] = category_counts.get(hit.category, 0) + 1
        if hit.severity == 'critical':
            critical_hits += 1
        else:
            warning_hits += 1

    hitch_storm = any(c.hitch_rate_pct > max_hitch_rate for c in csv_results)
    any_hitches = any(c.hitch_count > 0 for c in csv_results)

    if critical_hits > 0 or hitch_storm:
        status = 'fail'
    elif warning_hits > 0 or any_hitches:
        status = 'fail' if strict else 'warn'
    else:
        status = 'ok'

    return {
        'status': status,
        'thresholds': {
            'mad_threshold': mad_threshold,
            'min_ms': min_ms,
            'severe_ms': severe_ms,
            'max_hitch_rate_pct': max_hitch_rate,
            'strict': strict,
        },
        'csvs': [asdict(c) for c in csv_results],
        'logs_scanned': scanned_logs,
        'log_summary': {
            'total_hits': len(log_hits),
            'critical': critical_hits,
            'warnings': warning_hits,
            'by_category': category_counts,
        },
        'log_hits': [asdict(h) for h in log_hits],
        'skipped': skipped,
    }


def format_report(report: dict) -> str:
    """Format a detection report as concise human-readable text."""
    lines = [f"Fault detector status: {report['status'].upper()}"]
    for c in report['csvs']:
        lines.append(
            f"CSV {c['file']} ({c['samples']} frames, col={c['column']}): "
            f"median {c['median_ms']:.2f} ms, MAD {c['mad_ms']:.2f} ms, "
            f"p95 {c['p95_ms']:.2f} ms, p99 {c['p99_ms']:.2f} ms, max {c['max_ms']:.2f} ms; "
            f"hitches {c['hitch_count']} ({c['hitch_rate_pct']:.2f}%), severe {c['severe_count']}"
        )
        for h in c['top_hitches'][:5]:
            ts = f" @ {h['timestamp']}" if h.get('timestamp') else ''
            lines.append(f"  hitch frame {h['frame']}{ts}: {h['frame_ms']:.2f} ms (mod-Z {h['modified_z']:.1f})")
    ls = report['log_summary']
    if report['logs_scanned']:
        lines.append(
            f"Logs ({len(report['logs_scanned'])} scanned): "
            f"{ls['critical']} critical, {ls['warnings']} warning(s)"
        )
        for cat, count in sorted(ls['by_category'].items()):
            lines.append(f"  {cat}: {count}")
        for hit in report['log_hits'][:10]:
            lines.append(f"  [{hit['severity'].upper()}] {hit['file']}:{hit['line']} ({hit['label']}): {hit['text']}")
    if report['skipped']:
        lines.append(f"Skipped/unreadable: {', '.join(report['skipped'])}")
    return '\n'.join(lines)


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('inputs', nargs='*', type=Path, help='perf CSV and/or log files to scan')
    ap.add_argument('--dir', type=Path, dest='directory', help='install or logs folder to scan for .csv and .log files')
    ap.add_argument('--mad-threshold', type=float, default=6.0, help='modified Z-score threshold for hitches (default 6.0)')
    ap.add_argument('--min-ms', type=float, default=33.3, help='minimum frame time in ms to count as a hitch (default 33.3)')
    ap.add_argument('--severe-ms', type=float, default=50.0, help='severe frame spike threshold in ms (default 50.0)')
    ap.add_argument('--max-hitch-rate', type=float, default=5.0, help='hitch rate %% above which status becomes fail (default 5.0)')
    ap.add_argument('--strict', action='store_true', help='treat warnings and any hitches as failure (exit 1)')
    ap.add_argument('--json', action='store_true', help='emit machine-readable JSON')
    args = ap.parse_args(argv)

    targets = list(args.inputs)
    if args.directory:
        csvs, logs = discover_inputs(args.directory)
        targets.extend(csvs)
        targets.extend(logs)
    if not targets:
        ap.error('give at least one CSV/log file or --dir')

    report = run_detection(
        targets,
        mad_threshold=args.mad_threshold,
        min_ms=args.min_ms,
        severe_ms=args.severe_ms,
        max_hitch_rate=args.max_hitch_rate,
        strict=args.strict,
    )
    if args.json:
        print(json.dumps(report, indent=2))
    else:
        print(format_report(report))
    return 1 if report['status'] == 'fail' else 0


if __name__ == '__main__':
    sys.exit(main())

"""Format 1 community reports shared by the Companion and tools/bench_table.py."""
from __future__ import annotations

import re
from dataclasses import dataclass

REQUIRED_KEYS = (
    "report_format",
    "build",
    "game_version",
    "gpu",
    "cpu",
    "output_resolution",
    "render_scale",
    "preset",
    "frame_gen",
    "zgw",
    "mods",
    "duration_s",
    "avg_fps",
    "low_1_fps",
    "low_01_fps",
    "spikes",
    "shader_warmup",
)

FLOAT_KEYS = ("duration_s", "avg_fps", "shown_fps", "low_1_fps", "low_01_fps", "avg_frame_ms", "p50_frame_ms",
              "p95_frame_ms", "p99_frame_ms", "max_frame_ms", "spike_threshold_ms", "shader_wait_ms", "ram_gb")
INT_KEYS = ("report_format", "game_frames", "generated_frames", "spikes", "peak_vram_mb", "vram_total_mb",
            "shaders_translated", "route_version")
# Ignore anything outside the recorder's schema, including notes in a pasted issue.
KNOWN_KEYS = frozenset(REQUIRED_KEYS + FLOAT_KEYS + INT_KEYS + (
    "timestamp_utc", "os", "driver", "upscaler", "fps_cap", "vsync", "vram_source", "scene", "route",
    "frametime_hist_ms",
))
LOOKOUT = "Lookout Landing (standard 60 s standing spot)"
OTHER = "Other scene (nonstandard)"

_PRIVATE_RE = re.compile(
    r"(?:[A-Za-z]:\\Users\\|/home/[^/\s]+|/Users/[^/\s]+|C:\\Documents and Settings\\)",
    re.IGNORECASE,
)


@dataclass(frozen=True)
class BenchReport:
    source: str
    fields: dict[str, str]
    standard: bool
    nonstandard_reasons: tuple[str, ...]

    @property
    def dedup_key(self) -> tuple[str, ...]:
        f = self.fields
        return (
            f.get("timestamp_utc", ""),
            f.get("build", ""),
            f.get("game_version", ""),
            f.get("gpu", ""),
            f.get("cpu", ""),
            f.get("output_resolution", ""),
            f.get("render_scale", ""),
            f.get("frame_gen", ""),
            f.get("avg_fps", ""),
            f.get("low_1_fps", ""),
            f.get("low_01_fps", ""),
        )


def parse_report_text(text: str, source: str = "<input>") -> tuple[BenchReport | None, list[str]]:
    """Parse one benchmark report (raw file or pasted inside a GitHub issue body)."""
    errors: list[str] = []
    fields: dict[str, str] = {}

    for raw_line in text.splitlines():
        line = raw_line.strip()
        if not line or line.startswith("```") or line.startswith("#"):
            continue
        if ":" not in line:
            continue
        key, val = line.split(":", 1)
        key = key.strip().lower()
        val = val.strip()
        if key in KNOWN_KEYS:
            if key in fields:
                errors.append(f"{source}: duplicate field '{key}'")
            if _PRIVATE_RE.search(val):
                errors.append(f"{source}: field '{key}' contains a local user path")
            fields[key] = val

    if not fields:
        return None, [f"{source}: no benchmark report fields found"]

    missing = [k for k in REQUIRED_KEYS if not fields.get(k)]
    if missing:
        errors.append(f"{source}: missing required fields: {', '.join(missing)}")
        return None, errors
    if fields["report_format"] != "1":
        errors.append(f"{source}: unsupported report_format")

    for key in FLOAT_KEYS + INT_KEYS:
        value = fields.get(key, "unavailable")
        if value == "unavailable" and key not in ("duration_s", "avg_fps", "spikes"):
            continue
        # The recorder writes fixed-point decimals. Bound the digits and reject NaN and infinity before JSON.
        pattern = r"[0-9]{1,16}" if key in INT_KEYS else r"[0-9]{1,16}(?:\.[0-9]{1,8})?"
        if not re.fullmatch(pattern, value):
            errors.append(f"{source}: invalid number for '{key}'")
    if fields.get("shader_warmup", "").lower() not in ("yes", "no"):
        errors.append(f"{source}: invalid shader warm-up flag")

    if errors:
        return None, errors

    reasons: list[str] = []
    dur = float(fields["duration_s"])
    if dur < 55.0 or dur > 65.0:
        reasons.append(f"duration {dur:.1f}s != 60s")
    if fields.get("shader_warmup", "").lower() == "yes":
        reasons.append("shader warm-up")
    if fields.get("frame_gen", "off").lower() != "off":
        reasons.append(f"frame gen ({fields['frame_gen']})")
    if fields.get("scene", "").lower() not in ("", "lookout landing", LOOKOUT.lower()):
        reasons.append(f"scene: {fields['scene']}")
    elif fields.get("route"):
        reasons.append(f"route: {fields['route']}")

    return BenchReport(
        source=source,
        fields=fields,
        standard=(len(reasons) == 0),
        nonstandard_reasons=tuple(reasons),
    ), []

"""Lookout Landing benchmark scene detection without the game: python tests/bench_scene_check.py [--cc clang]

Checks that stationary plaza runs classify as "Lookout Landing", while the underground shelter, caves,
other regions, flights, and unreadable positions classify appropriately.
"""
import argparse
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--cc', default='clang')
    cc = ap.parse_args().cc
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / 'bench_scene_check.exe'
        subprocess.run([cc, '-Wall', '-Wextra', '-O1', '-I', str(ROOT / 'runtime'),
                        '-o', str(exe), str(ROOT / 'tests' / 'bench_scene_check.c'), '-lm'], check=True)
        subprocess.run([str(exe)], cwd=tmp, check=True)


if __name__ == '__main__':
    main()

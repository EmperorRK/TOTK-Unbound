"""Full per-file RomFS verification by size and CRC-32 against a manifest, plus install verification.

Supports both single-file romfs.bin archives and extracted RomFS directory trees.
"""
from __future__ import annotations

import hashlib
import os
import zlib
from pathlib import Path

from .engine import read_json, write_json
from .find import expected
from .gamefiles import Trouble, files_of

MANIFEST_NAME = 'romfs-manifest.json'
MANIFEST_FORMAT = 1
CHUNK = 4 << 20


def _crc32_span(fh, offset: int, size: int, progress_cb=None) -> int:
    fh.seek(offset)
    crc = 0
    left = size
    while left > 0:
        chunk = fh.read(min(CHUNK, left))
        if not chunk:
            raise Trouble('damaged', 'unexpected EOF while checksumming archive')
        crc = zlib.crc32(chunk, crc)
        left -= len(chunk)
        if progress_cb:
            progress_cb(len(chunk))
    return crc & 0xFFFFFFFF


def _crc32_file(path: Path, progress_cb=None) -> int:
    crc = 0
    with open(path, 'rb') as fh:
        while chunk := fh.read(CHUNK):
            crc = zlib.crc32(chunk, crc)
            if progress_cb:
                progress_cb(len(chunk))
    return crc & 0xFFFFFFFF


def build_manifest(romfs_target: Path, *, out_path: Path | None = None, progress=None) -> dict:
    """Compute a clean per-file {path, size, crc32} manifest for a romfs.bin image or extracted directory."""
    target = Path(romfs_target).resolve()
    files_list: list[dict] = []
    romfs_size = 0
    romfs_sha256 = ''

    if target.is_file():
        romfs_size = target.stat().st_size
        sha = hashlib.sha256()
        with open(target, 'rb') as fh:
            def _read(at, n):
                fh.seek(at)
                return fh.read(n)
            entries = files_of(_read, romfs_size)
            total_bytes = sum(s for _, s in entries.values()) + romfs_size
            done = 0

            def _bump(n):
                nonlocal done
                done += n
                if progress:
                    progress(done, total_bytes or 1, 'bytes')

            fh.seek(0)
            while chunk := fh.read(CHUNK):
                sha.update(chunk)
                _bump(len(chunk))
            romfs_sha256 = sha.hexdigest()

            for rel_path, (offset, size) in sorted(entries.items()):
                crc = _crc32_span(fh, offset, size, _bump)
                files_list.append({'path': rel_path, 'size': size, 'crc32': f'{crc:08x}'})
    elif target.is_dir():
        disk_files: list[tuple[str, Path, int]] = []
        for root, dirnames, filenames in os.walk(target):
            dirnames.sort()
            filenames.sort()
            rel_dir = Path(root).relative_to(target).as_posix()
            rel_dir = '' if rel_dir == '.' else rel_dir
            for fn in filenames:
                p = Path(root) / fn
                if p.is_file() and not p.is_symlink():
                    rel = f'{rel_dir}/{fn}' if rel_dir else fn
                    disk_files.append((rel, p, p.stat().st_size))
        total_bytes = sum(s for _, _, s in disk_files)
        done = 0

        def _bump(n):
            nonlocal done
            done += n
            if progress:
                progress(done, total_bytes or 1, 'bytes')

        for rel, p, size in sorted(disk_files):
            crc = _crc32_file(p, _bump)
            files_list.append({'path': rel, 'size': size, 'crc32': f'{crc:08x}'})
        romfs_size = total_bytes
    else:
        raise FileNotFoundError(f'RomFS target not found: {target}')

    manifest = {
        'format': MANIFEST_FORMAT,
        'romfs_size': romfs_size,
        'romfs_sha256': romfs_sha256,
        'file_count': len(files_list),
        'files': files_list,
    }
    if out_path is not None:
        write_json(Path(out_path), manifest)
    return manifest


def verify_manifest(romfs_target: Path, manifest: Path | dict, *, progress=None) -> dict:
    """Verify every RomFS file in romfs.bin or an extracted folder against a size/CRC-32 manifest."""
    target = Path(romfs_target).resolve()
    data = read_json(manifest) if isinstance(manifest, (str, Path)) else manifest
    expected_entries = data.get('files') if isinstance(data, dict) else None
    if not isinstance(expected_entries, list):
        return {'ok': False, 'errors': ['Manifest is missing or unreadable'], 'checked': 0, 'total': 0}

    expected_map = {
        str(item['path']): (int(item['size']), str(item['crc32']).lower())
        for item in expected_entries
        if isinstance(item, dict) and 'path' in item and 'size' in item and 'crc32' in item
    }
    missing: list[str] = []
    extra: list[str] = []
    size_mismatch: list[dict] = []
    crc_mismatch: list[dict] = []
    errors: list[str] = []
    checked = 0

    if target.is_file():
        image_size = target.stat().st_size
        try:
            with open(target, 'rb') as fh:
                def _read(at, n):
                    fh.seek(at)
                    return fh.read(n)
                actual = files_of(_read, image_size)
                total_bytes = sum(sz for sz, _ in expected_map.values())
                done = 0

                def _bump(n):
                    nonlocal done
                    done += n
                    if progress:
                        progress(done, total_bytes or 1, 'bytes')

                for path, (exp_size, exp_crc) in sorted(expected_map.items()):
                    if path not in actual:
                        missing.append(path)
                        continue
                    offset, act_size = actual[path]
                    if act_size != exp_size:
                        size_mismatch.append({'path': path, 'expected': exp_size, 'actual': act_size})
                        continue
                    act_crc = f'{_crc32_span(fh, offset, act_size, _bump):08x}'
                    if act_crc != exp_crc:
                        crc_mismatch.append({'path': path, 'expected': exp_crc, 'actual': act_crc})
                    else:
                        checked += 1

                extra = sorted(set(actual.keys()) - set(expected_map.keys()))
        except (OSError, Trouble) as e:
            errors.append(str(e))
    elif target.is_dir():
        actual_paths: set[str] = set()
        for root, dirnames, filenames in os.walk(target):
            dirnames.sort()
            filenames.sort()
            rel_dir = Path(root).relative_to(target).as_posix()
            rel_dir = '' if rel_dir == '.' else rel_dir
            for fn in filenames:
                p = Path(root) / fn
                if p.is_file() and not p.is_symlink():
                    actual_paths.add(f'{rel_dir}/{fn}' if rel_dir else fn)

        total_bytes = sum(sz for sz, _ in expected_map.values())
        done = 0

        def _bump(n):
            nonlocal done
            done += n
            if progress:
                progress(done, total_bytes or 1, 'bytes')

        for path, (exp_size, exp_crc) in sorted(expected_map.items()):
            if path not in actual_paths:
                missing.append(path)
                continue
            full = target / Path(*path.split('/'))
            act_size = full.stat().st_size
            if act_size != exp_size:
                size_mismatch.append({'path': path, 'expected': exp_size, 'actual': act_size})
                continue
            act_crc = f'{_crc32_file(full, _bump):08x}'
            if act_crc != exp_crc:
                crc_mismatch.append({'path': path, 'expected': exp_crc, 'actual': act_crc})
            else:
                checked += 1

        extra = sorted(actual_paths - set(expected_map.keys()))
    else:
        errors.append(f'RomFS target not found: {target}')

    ok = not (errors or missing or extra or size_mismatch or crc_mismatch)
    return {
        'ok': ok,
        'target': str(target),
        'checked': checked,
        'total': len(expected_map),
        'missing': missing,
        'extra': extra,
        'size_mismatch': size_mismatch,
        'crc_mismatch': crc_mismatch,
        'errors': errors,
    }


def resolve_romfs_dir(install_dir: Path) -> Path:
    """Resolve the RomFS folder for an install, honoring totk.ini `romfs = ...` (external game-files path)."""
    install_dir = Path(install_dir).resolve()
    ini_path = install_dir / 'totk.ini'
    if ini_path.is_file():
        for line in ini_path.read_text(encoding='utf-8-sig', errors='replace').splitlines():
            s = line.strip()
            if s.lower().startswith(('romfs', 'totk_romfs')) and '=' in s:
                key, val = s.split('=', 1)
                if key.strip().lower() in ('romfs', 'totk_romfs'):
                    val = val.strip().strip('"')
                    if val:
                        p = Path(val)
                        return p if p.is_absolute() else (install_dir / p).resolve()
    return install_dir / 'romfs'


def verify_install(install_dir: Path, *, manifest: Path | None = None, progress=None) -> dict:
    """Verify an install's ExeFS (SHA-256) and RomFS (image SHA-256 + per-file size/CRC-32 manifest if present)."""
    install_dir = Path(install_dir).resolve()
    romfs_dir = resolve_romfs_dir(install_dir)
    exefs_dir = install_dir / 'exefs'
    state = read_json(install_dir / 'totk-install.json')
    version = state.get('version') or ''

    exefs_errors: list[str] = []
    exefs_checked = 0
    if version:
        try:
            exp = expected(version)
            for name, want_sha in exp['exefs_sha256'].items():
                fp = exefs_dir / name
                if not fp.is_file():
                    exefs_errors.append(f'missing exefs/{name}')
                elif name != 'main.npdm':
                    got = hashlib.sha256(fp.read_bytes()).hexdigest()
                    if got != want_sha:
                        exefs_errors.append(f'exefs/{name} SHA-256 mismatch')
                    else:
                        exefs_checked += 1
                else:
                    exefs_checked += 1
        except (KeyError, OSError) as e:
            exefs_errors.append(str(e))
    elif not (exefs_dir / 'main.npdm').is_file():
        exefs_errors.append('missing exefs/main.npdm')

    romfs_bin = romfs_dir / 'romfs.bin'
    manifest_path = manifest or (romfs_dir / MANIFEST_NAME)
    if romfs_bin.is_file() and manifest_path.is_file():
        romfs_result = verify_manifest(romfs_bin, manifest_path, progress=progress)
    elif romfs_bin.is_file():
        # Verify structural RomFS integrity and (if version known) whole-image size + SHA-256.
        errs: list[str] = []
        size = romfs_bin.stat().st_size
        file_count = 0
        try:
            with open(romfs_bin, 'rb') as fh:
                def _read(at, n):
                    fh.seek(at)
                    return fh.read(n)
                entries = files_of(_read, size)
                file_count = len(entries)
                if version:
                    want = expected(version)['romfs']
                    if size != want['size']:
                        errs.append(f'romfs.bin size {size} != expected {want["size"]}')
                    else:
                        sha = hashlib.sha256()
                        done = 0
                        fh.seek(0)
                        while chunk := fh.read(CHUNK):
                            sha.update(chunk)
                            done += len(chunk)
                            if progress:
                                progress(done, size or 1, 'bytes')
                        if sha.hexdigest() != want['sha256']:
                            errs.append('romfs.bin SHA-256 mismatch')
        except (OSError, Trouble, KeyError) as e:
            errs.append(str(e))
        romfs_result = {
            'ok': not errs,
            'target': str(romfs_bin),
            'checked': file_count if not errs else 0,
            'total': file_count,
            'missing': [],
            'extra': [],
            'size_mismatch': [],
            'crc_mismatch': [],
            'errors': errs,
        }
    else:
        romfs_result = {
            'ok': False,
            'target': str(romfs_bin),
            'checked': 0,
            'total': 0,
            'missing': [],
            'extra': [],
            'size_mismatch': [],
            'crc_mismatch': [],
            'errors': [f'romfs.bin not found at {romfs_bin}'],
        }

    return {
        'ok': (not exefs_errors) and bool(romfs_result.get('ok')),
        'install': str(install_dir),
        'version': version,
        'romfs_dir': str(romfs_dir),
        'exefs': {'ok': not exefs_errors, 'checked': exefs_checked, 'errors': exefs_errors},
        'romfs': romfs_result,
    }

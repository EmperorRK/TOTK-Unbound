"""Single-file RomFS archive conversion: pack an extracted directory to romfs.bin and unpack romfs.bin to a folder.

The output binary matches the standard Nintendo Switch RomFS layout read by installer/core/gamefiles.py (files_of)
and runtime/romfs.c, so the game plays straight from the packed archive without keeping a second extracted copy.
"""
from __future__ import annotations

import hashlib
import os
import shutil
import struct
import zlib
from pathlib import Path

from .engine import replace, write_json
from .gamefiles import Trouble, files_of

NONE = 0xFFFFFFFF
HEADER_SIZE = 0x50
CHUNK = 4 << 20   # 4 MiB streaming copy chunks


def _align(value: int, step: int) -> int:
    return (value + step - 1) & ~(step - 1)


def _hash_bucket_count(entries: int) -> int:
    if entries < 3:
        return 3
    if entries < 19:
        return entries | 1
    count = entries
    while count % 2 == 0 or count % 3 == 0 or count % 5 == 0 or count % 7 == 0 or count % 11 == 0 or count % 13 == 0 or count % 17 == 0:
        count += 1
    return count


def _romfs_hash(parent_offset: int, name_bytes: bytes) -> int:
    h = parent_offset ^ 123456789
    for b in name_bytes:
        h = ((h >> 5) | ((h << 27) & 0xFFFFFFFF)) ^ b
    return h & 0xFFFFFFFF


def _safe_rel(path: str) -> Path:
    parts = [p for p in path.replace('\\', '/').split('/') if p]
    if not parts or any(p in ('.', '..') for p in parts):
        raise ValueError(f'unsafe archive member path: {path!r}')
    return Path(*parts)


def pack_directory(
    src_dir: Path,
    dst_image: Path,
    *,
    write_index: bool = True,
    write_manifest: bool = False,
    delete_source: bool = False,
    progress=None,
) -> dict:
    """Pack an extracted RomFS directory tree into a single romfs.bin file.

    Streams file bodies so multi-gigabyte trees stay low-memory. If delete_source is True,
    removes src_dir only after the image has been atomically written and structurally verified.
    """
    src_dir = Path(src_dir).resolve()
    dst_image = Path(dst_image).resolve()
    if not src_dir.is_dir():
        raise FileNotFoundError(f'source directory does not exist: {src_dir}')

    # Collect directory tree and files in deterministic sorted order.
    dirs: dict[str, dict] = {'': {'name': b'', 'parent': '', 'children': [], 'files': [], 'offset': 0}}
    file_entries: list[dict] = []

    for root, dirnames, filenames in os.walk(src_dir):
        dirnames.sort()
        filenames.sort()
        rel_dir = Path(root).relative_to(src_dir).as_posix()
        rel_dir = '' if rel_dir == '.' else rel_dir
        for d in dirnames:
            child_rel = f'{rel_dir}/{d}' if rel_dir else d
            dirs[child_rel] = {'name': d.encode('utf-8'), 'parent': rel_dir, 'children': [], 'files': [], 'offset': 0}
            dirs[rel_dir]['children'].append(child_rel)
        for fn in filenames:
            full = Path(root) / fn
            if not full.is_file() or full.is_symlink():
                continue
            rel_file = f'{rel_dir}/{fn}' if rel_dir else fn
            size = full.stat().st_size
            entry = {
                'rel': rel_file,
                'name': fn.encode('utf-8'),
                'parent': rel_dir,
                'src': full,
                'size': size,
                'data_offset': 0,
                'meta_offset': 0,
                'crc32': 0,
            }
            dirs[rel_dir]['files'].append(entry)
            file_entries.append(entry)

    # Assign directory metadata offsets (each entry: 6*uint32 + name padded to 4 bytes).
    dir_order = sorted(dirs.keys())
    cur = 0
    for key in dir_order:
        dirs[key]['offset'] = cur
        cur += 24 + _align(len(dirs[key]['name']), 4)
    dir_meta_size = cur

    # Assign file metadata offsets (each entry: IIQQII = 32 bytes + name padded to 4 bytes) and data offsets.
    cur_meta = 0
    cur_data = 0
    for entry in file_entries:
        entry['meta_offset'] = cur_meta
        cur_meta += 32 + _align(len(entry['name']), 4)
        cur_data = _align(cur_data, 0x10)
        entry['data_offset'] = cur_data
        cur_data += entry['size']
    file_meta_size = cur_meta

    # Build directory hash table and metadata table.
    dir_buckets = _hash_bucket_count(len(dir_order))
    dir_hash = [NONE] * dir_buckets
    dir_meta = bytearray()
    for key in dir_order:
        d = dirs[key]
        parent_off = 0 if key == '' else dirs[d['parent']]['offset']
        sibs = [] if key == '' else dirs[d['parent']]['children']
        idx = sibs.index(key) if key != '' else -1
        sibling_off = dirs[sibs[idx + 1]]['offset'] if (key != '' and idx + 1 < len(sibs)) else NONE
        child_off = dirs[d['children'][0]]['offset'] if d['children'] else NONE
        first_file_off = d['files'][0]['meta_offset'] if d['files'] else NONE
        bucket = _romfs_hash(parent_off, d['name']) % dir_buckets
        next_hash = dir_hash[bucket]
        dir_hash[bucket] = d['offset']
        dir_meta += struct.pack('<6I', parent_off, sibling_off, child_off, first_file_off, next_hash, len(d['name']))
        dir_meta += d['name'] + bytes(_align(len(d['name']), 4) - len(d['name']))

    # Build file hash table and metadata table.
    file_buckets = _hash_bucket_count(len(file_entries))
    file_hash = [NONE] * file_buckets
    file_meta = bytearray()
    for key in dir_order:
        d = dirs[key]
        parent_off = d['offset']
        dfiles = d['files']
        for i, entry in enumerate(dfiles):
            sibling_off = dfiles[i + 1]['meta_offset'] if i + 1 < len(dfiles) else NONE
            bucket = _romfs_hash(parent_off, entry['name']) % file_buckets
            next_hash = file_hash[bucket]
            file_hash[bucket] = entry['meta_offset']
            file_meta += struct.pack(
                '<IIQQII',
                parent_off,
                sibling_off,
                entry['data_offset'],
                entry['size'],
                next_hash,
                len(entry['name']),
            )
            file_meta += entry['name'] + bytes(_align(len(entry['name']), 4) - len(entry['name']))

    # Compute section offsets in the image (data starts right after header, tables at the end, matching Switch RomFS).
    data_offset = _align(HEADER_SIZE, 0x200)
    dir_hash_bytes = struct.pack(f'<{dir_buckets}I', *dir_hash)
    file_hash_bytes = struct.pack(f'<{file_buckets}I', *file_hash)

    dir_hash_off = _align(data_offset + cur_data, 4)
    dir_meta_off = _align(dir_hash_off + len(dir_hash_bytes), 4)
    file_hash_off = _align(dir_meta_off + dir_meta_size, 4)
    file_meta_off = _align(file_hash_off + len(file_hash_bytes), 4)

    header = struct.pack(
        '<10Q',
        HEADER_SIZE,
        dir_hash_off, len(dir_hash_bytes),
        dir_meta_off, dir_meta_size,
        file_hash_off, len(file_hash_bytes),
        file_meta_off, file_meta_size,
        data_offset,
    )

    dst_image.parent.mkdir(parents=True, exist_ok=True)
    tmp = dst_image.with_name(dst_image.name + '.new')
    total_bytes = sum(e['size'] for e in file_entries)
    done_bytes = 0
    sha = hashlib.sha256()

    def _write(fh, data: bytes):
        fh.write(data)
        sha.update(data)

    try:
        with open(tmp, 'wb') as out:
            _write(out, header)
            _write(out, bytes(data_offset - len(header)))
            written_data = 0
            for entry in file_entries:
                pad = entry['data_offset'] - written_data
                if pad:
                    _write(out, bytes(pad))
                    written_data += pad
                crc = 0
                with open(entry['src'], 'rb') as src_fh:
                    while chunk := src_fh.read(CHUNK):
                        _write(out, chunk)
                        crc = zlib.crc32(chunk, crc)
                        written_data += len(chunk)
                        done_bytes += len(chunk)
                        if progress:
                            progress(done_bytes, total_bytes or 1, 'bytes')
                entry['crc32'] = crc & 0xFFFFFFFF
            pos = data_offset + written_data
            for section_off, section_bytes in (
                (dir_hash_off, dir_hash_bytes),
                (dir_meta_off, bytes(dir_meta)),
                (file_hash_off, file_hash_bytes),
                (file_meta_off, bytes(file_meta)),
            ):
                if section_off > pos:
                    _write(out, bytes(section_off - pos))
                    pos = section_off
                _write(out, section_bytes)
                pos += len(section_bytes)
            out.flush()
            os.fsync(out.fileno())

        image_size = tmp.stat().st_size
        # Structurally verify the written archive via gamefiles.files_of before publishing.
        with open(tmp, 'rb') as check_fh:
            def _read(at, size):
                check_fh.seek(at)
                return check_fh.read(size)
            parsed = files_of(_read, image_size)
        if len(parsed) != len(file_entries):
            raise RuntimeError(f'packed archive file count mismatch: {len(parsed)} != {len(file_entries)}')

        replace(tmp, dst_image)
    finally:
        tmp.unlink(missing_ok=True)

    romfs_sha256 = sha.hexdigest()
    if write_index:
        index = {
            'status': 'pass',
            'romfs_size': image_size,
            'romfs_sha256': romfs_sha256,
            'files': [
                {'path': e['rel'], 'offset': data_offset + e['data_offset'], 'size': e['size']}
                for e in sorted(file_entries, key=lambda x: x['rel'])
            ],
        }
        write_json(dst_image.with_name('index.json'), index)

    if write_manifest:
        manifest = {
            'format': 1,
            'romfs_size': image_size,
            'romfs_sha256': romfs_sha256,
            'file_count': len(file_entries),
            'files': [
                {'path': e['rel'], 'size': e['size'], 'crc32': f"{e['crc32']:08x}"}
                for e in sorted(file_entries, key=lambda x: x['rel'])
            ],
        }
        write_json(dst_image.with_name('romfs-manifest.json'), manifest)

    if delete_source:
        shutil.rmtree(src_dir)

    return {
        'image': str(dst_image),
        'size': image_size,
        'sha256': romfs_sha256,
        'file_count': len(file_entries),
        'total_file_bytes': total_bytes,
        'deleted_source': bool(delete_source),
    }


def unpack_archive(
    image_path: Path,
    dst_dir: Path,
    *,
    delete_source: bool = False,
    progress=None,
) -> dict:
    """Extract all files from a single-file romfs.bin archive into dst_dir."""
    image_path = Path(image_path).resolve()
    dst_dir = Path(dst_dir).resolve()
    if not image_path.is_file():
        raise FileNotFoundError(f'archive does not exist: {image_path}')

    image_size = image_path.stat().st_size
    with open(image_path, 'rb') as fh:
        def _read(at, size):
            fh.seek(at)
            return fh.read(size)
        entries = files_of(_read, image_size)

        total_bytes = sum(size for _, size in entries.values())
        done_bytes = 0
        dst_dir.mkdir(parents=True, exist_ok=True)

        for rel_path, (offset, size) in sorted(entries.items()):
            target = dst_dir / _safe_rel(rel_path)
            target.parent.mkdir(parents=True, exist_ok=True)
            fh.seek(offset)
            left = size
            with open(target, 'wb') as out:
                while left > 0:
                    chunk = fh.read(min(CHUNK, left))
                    if not chunk:
                        raise Trouble('damaged', f'unexpected EOF reading {rel_path}')
                    out.write(chunk)
                    left -= len(chunk)
                    done_bytes += len(chunk)
                    if progress:
                        progress(done_bytes, total_bytes or 1, 'bytes')

    if delete_source:
        image_path.unlink()

    return {
        'image': str(image_path),
        'dest': str(dst_dir),
        'file_count': len(entries),
        'total_file_bytes': total_bytes,
        'deleted_source': bool(delete_source),
    }


def archive_info(image_path: Path) -> dict:
    """Inspect a romfs.bin archive and return its summary metadata."""
    image_path = Path(image_path).resolve()
    if not image_path.is_file():
        raise FileNotFoundError(f'archive does not exist: {image_path}')
    size = image_path.stat().st_size
    with open(image_path, 'rb') as fh:
        def _read(at, n):
            fh.seek(at)
            return fh.read(n)
        entries = files_of(_read, size)
    return {
        'image': str(image_path),
        'size': size,
        'file_count': len(entries),
        'total_file_bytes': sum(s for _, s in entries.values()),
        'has_index_json': image_path.with_name('index.json').is_file(),
        'has_manifest_json': image_path.with_name('romfs-manifest.json').is_file(),
    }

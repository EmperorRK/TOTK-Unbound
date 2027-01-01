"""Isolated save profiles for TOTK: Unbound.

Default keeps <install>/profile untouched. Named profiles live under <install>/save-profiles/<name>/,
each with its own save slots, album, compendium, Hero's Path, options, backups, and account.uid.
<install>/save_profile.txt stores the active profile name (empty, missing, or "Default" = Default).
"""
import os
import re
import shutil
import subprocess
import sys
import uuid
from pathlib import Path

from . import manager, profiles, saves

DEFAULT_NAME = 'Default'
PROFILES_DIR = 'save-profiles'
ACTIVE_FILE = 'save_profile.txt'
MAX_NAME_LEN = 32
_ALLOWED_RE = re.compile(r'^[A-Za-z0-9 _().-]+$')
_WIN_RESERVED = frozenset({
    'CON', 'PRN', 'AUX', 'NUL',
    *(f'COM{i}' for i in range(1, 10)),
    *(f'LPT{i}' for i in range(1, 10)),
})
_TRANSIENT_TOP = frozenset({saves.LOCK_NAME, 'save-tx', 'temp', 'cache'})


class ProfileError(Exception):
    """Raised when a save profile operation is refused or invalid."""


def is_default_name(name):
    return not name or name.strip().lower() == DEFAULT_NAME.lower()


def validate_name(name):
    """Validate a new/target named profile. Returns the validated name or raises ProfileError."""
    if not isinstance(name, str):
        raise ProfileError('Profile name must be text.')
    if not name:
        raise ProfileError('Enter a profile name.')
    if len(name) > MAX_NAME_LEN:
        raise ProfileError(f'Profile name must be at most {MAX_NAME_LEN} characters.')
    if name[0] in ' .' or name[-1] in ' .':
        raise ProfileError('Profile name cannot start or end with a space or a dot.')
    if not _ALLOWED_RE.fullmatch(name):
        raise ProfileError('Profile name may only contain letters, digits, spaces, and - _ . ( ).')
    if is_default_name(name):
        raise ProfileError('"Default" is reserved for your original save folder.')
    stem = name.split('.', 1)[0].upper()
    if stem in _WIN_RESERVED:
        raise ProfileError(f'"{name}" is a reserved Windows device name.')
    return name


def override_status(install, environ=None):
    """(is_overridden, reason) when TOTK_PROFILE_DIR or totk.ini profile_dir overrides save profiles."""
    env = os.environ if environ is None else environ
    if env.get('TOTK_PROFILE_DIR'):
        return True, 'TOTK_PROFILE_DIR is set; save profiles are overridden.'
    if install and profiles.ini_profile_dir(install):
        return True, 'profile_dir is set in totk.ini; save profiles are overridden.'
    return False, None


def active_name(install):
    """Read <install>/save_profile.txt; returns 'Default' if missing, empty, or invalid."""
    install = Path(install)
    f = install / ACTIVE_FILE
    try:
        raw = f.read_text(encoding='utf-8-sig', errors='replace')
    except OSError:
        return DEFAULT_NAME
    first = raw.splitlines()[0].strip() if raw.splitlines() else ''
    if is_default_name(first):
        return DEFAULT_NAME
    try:
        validate_name(first)
    except ProfileError:
        return DEFAULT_NAME
    return first


def profile_path(install, name):
    install = Path(install)
    if is_default_name(name):
        return install / 'profile'
    return install / PROFILES_DIR / name


def active_profile_path(install):
    return profile_path(install, active_name(install))


def _existing_named(install):
    root = Path(install) / PROFILES_DIR
    if not root.is_dir():
        return []
    out = []
    for d in sorted(root.iterdir(), key=lambda p: p.name.lower()):
        if not d.is_dir() or d.is_symlink() or os.path.isjunction(d) or d.name.startswith('.'):
            continue
        try:
            validate_name(d.name)
        except ProfileError:
            continue
        out.append(d.name)
    return out


def _find_case_insensitive(install, name):
    if is_default_name(name):
        return DEFAULT_NAME
    low = name.lower()
    for existing in _existing_named(install):
        if existing.lower() == low:
            return existing
    return None


def _dir_size(root):
    total = 0
    for dirpath, dirnames, filenames in os.walk(root):
        if Path(dirpath) == Path(root):
            dirnames[:] = [d for d in dirnames if d not in _TRANSIENT_TOP]
        for fn in filenames:
            if Path(dirpath) == Path(root) and fn in _TRANSIENT_TOP:
                continue
            try:
                total += (Path(dirpath) / fn).stat().st_size
            except OSError:
                pass
    return total


def _slot_count(profile_dir):
    count = 0
    for u in profiles.users_in(profile_dir):
        count += len(list((Path(profile_dir) / 'save' / u).glob('slot_*/progress.sav')))
    return count


def _check_not_in_use(profile_dir, label):
    if not Path(profile_dir).is_dir():
        return
    busy = saves.in_use(profile_dir)
    if busy is None:
        raise ProfileError(f'Cannot verify the lock for profile "{label}".')
    if busy:
        raise ProfileError(f'Profile "{label}" is currently in use by a running game. Close the game first.')


def _write_active(install, name):
    install = Path(install)
    target = install / ACTIVE_FILE
    if is_default_name(name):
        try:
            target.unlink()
        except FileNotFoundError:
            pass
        return
    tmp = install / f'.{ACTIVE_FILE}.{uuid.uuid4().hex}.tmp'
    tmp.write_text(name + '\n', encoding='utf-8')
    os.replace(tmp, target)


def list_profiles(install, environ=None):
    """Return profile metadata dict including active name, override flag, and profile entries."""
    install = Path(install)
    active = active_name(install)
    overridden, reason = override_status(install, environ=environ)
    entries = []
    for name in [DEFAULT_NAME, *_existing_named(install)]:
        p = profile_path(install, name)
        entries.append({
            'name': name,
            'path': str(p),
            'is_default': name == DEFAULT_NAME,
            'active': name.lower() == active.lower(),
            'exists': p.is_dir(),
            'in_use': bool(saves.in_use(p)) if p.is_dir() else False,
            'users': profiles.users_in(p) if p.is_dir() else [],
            'slots': _slot_count(p) if p.is_dir() else 0,
        })
    return {
        'active': active,
        'overridden': overridden,
        'override_reason': reason,
        'profiles': entries,
    }


def create_profile(install, name):
    install = Path(install)
    name = validate_name(name)
    if _find_case_insensitive(install, name):
        raise ProfileError(f'A profile named "{name}" already exists.')
    dest = profile_path(install, name)
    (dest / 'save').mkdir(parents=True, exist_ok=True)
    return {'name': name, 'path': str(dest)}


def copy_profile(install, source_name, new_name):
    install = Path(install)
    new_name = validate_name(new_name)
    src_real = _find_case_insensitive(install, source_name)
    if not src_real:
        raise ProfileError(f'Source profile "{source_name}" does not exist.')
    if _find_case_insensitive(install, new_name):
        raise ProfileError(f'A profile named "{new_name}" already exists.')
    src = profile_path(install, src_real)
    if not src.is_dir():
        raise ProfileError(f'Source profile "{src_real}" has no folder on disk yet.')
    try:
        held = manager._locked(src)   # until the copy is whole, so the game cannot start and save in between
    except manager.Refused as e:
        raise ProfileError(str(e)) from None
    with held:
        manager.recover(src)
        if saves.unfinished(src):
            raise ProfileError('A game save is waiting to be committed. Start and close the game first.')
        return _copy_locked(install, src, src_real, new_name)


def _copy_locked(install, src, src_real, new_name):
    root = install / PROFILES_DIR
    root.mkdir(parents=True, exist_ok=True)
    needed = _dir_size(src)
    free = shutil.disk_usage(root).free
    if needed > 0 and free < needed + (16 << 20):
        raise ProfileError('Not enough free disk space to copy this profile.')

    tmp = root / f'.copy-tmp-{uuid.uuid4().hex}'
    dest = root / new_name
    try:
        tmp.mkdir(parents=True, exist_ok=False)
        for item in src.iterdir():
            if item.name in _TRANSIENT_TOP:
                continue
            target = tmp / item.name
            if item.is_dir():
                shutil.copytree(item, target)
            else:
                shutil.copy2(item, target)
        (tmp / 'save').mkdir(exist_ok=True)
        os.replace(tmp, dest)
    except OSError as e:
        shutil.rmtree(tmp, ignore_errors=True)
        raise ProfileError(f'Could not copy profile: {e}') from e
    return {'name': new_name, 'path': str(dest), 'source': src_real}


def rename_profile(install, old_name, new_name):
    install = Path(install)
    if is_default_name(old_name):
        raise ProfileError('The Default profile cannot be renamed.')
    old_real = _find_case_insensitive(install, old_name)
    if not old_real:
        raise ProfileError(f'Profile "{old_name}" does not exist.')
    if active_name(install).lower() == old_real.lower():
        raise ProfileError('Cannot rename the active profile. Switch to another profile first.')
    new_name = validate_name(new_name)
    existing = _find_case_insensitive(install, new_name)
    if existing and existing.lower() != old_real.lower():
        raise ProfileError(f'A profile named "{new_name}" already exists.')
    src = profile_path(install, old_real)
    _check_not_in_use(src, old_real)
    dst = profile_path(install, new_name)
    if src == dst:
        return {'name': new_name, 'path': str(dst)}
    try:
        if old_real.lower() == new_name.lower():
            # Case-only rename on case-insensitive filesystems (Windows)
            mid = src.parent / f'.rename-tmp-{uuid.uuid4().hex}'
            os.replace(src, mid)
            try:
                os.replace(mid, dst)
            except OSError:
                os.replace(mid, src)
                raise
        else:
            os.replace(src, dst)
    except OSError as e:
        raise ProfileError(f'Could not rename profile: {e}') from e
    return {'name': new_name, 'path': str(dst)}


def delete_profile(install, name):
    install = Path(install)
    if is_default_name(name):
        raise ProfileError('The Default profile cannot be deleted.')
    real = _find_case_insensitive(install, name)
    if not real:
        raise ProfileError(f'Profile "{name}" does not exist.')
    if active_name(install).lower() == real.lower():
        raise ProfileError('Cannot delete the active profile. Switch to another profile first.')
    target = profile_path(install, real)
    _check_not_in_use(target, real)
    try:
        shutil.rmtree(target)
    except OSError as e:
        raise ProfileError(f'Could not delete profile: {e}') from e
    return {'deleted': real}


def switch_profile(install, name):
    install = Path(install)
    overridden, reason = override_status(install)
    if overridden:
        raise ProfileError(reason)
    real = _find_case_insensitive(install, name)
    if not real:
        raise ProfileError(f'Profile "{name}" does not exist.')
    cur = active_name(install)
    _check_not_in_use(profile_path(install, cur), cur)
    target = profile_path(install, real)
    _check_not_in_use(target, real)
    if real != DEFAULT_NAME and not target.is_dir():
        raise ProfileError(f'Profile folder for "{real}" is missing.')
    _write_active(install, real)
    return {'active': real, 'path': str(target)}


def open_profile_folder(install, name):
    install = Path(install)
    real = _find_case_insensitive(install, name)
    if not real:
        raise ProfileError(f'Profile "{name}" does not exist.')
    folder = profile_path(install, real)
    folder.mkdir(parents=True, exist_ok=True)
    if sys.platform == 'win32':
        os.startfile(str(folder))
    elif sys.platform == 'darwin':
        subprocess.Popen(['open', str(folder)])
    else:
        subprocess.Popen(['xdg-open', str(folder)])
    return {'path': str(folder)}

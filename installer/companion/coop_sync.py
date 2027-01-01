"""Automatic co-op mod synchronization and isolated co-op mod profiles for TOTK: Unbound.

Compares a host's .totkmods / co-op invite manifest against this install's game version, TOTK: Unbound version,
ZGW version, installed mods, and load order (allowing texture-only mods to differ, matching runtime/coop_session.c
coop_mods_hash_str and runtime/texpacks.c texpacks_only).

When the player explicitly approves, downloads missing mods that have authorized GameBanana sources (installed
switched off in single-player), arranges the exact matching load order in a dedicated isolated co-op profile, and
remembers the player's single-player profile so leaving co-op restores it untouched.
"""
import os
import re
import tempfile
from pathlib import Path

from . import gamebanana, manager, modlist, mods, paths, play
from .manager import install_game_version
from .mods import Refused
from ..updatecheck import display_version

# installer/core/modparts.py zgw_of identifies ZGW by this file.
ZGW_MARKER = Path('TexToGo') / 'ZeldaV3_RaulSkin_Alb.0.txtg'
ZGW_TOKEN_RE = re.compile(r'(?<![a-z0-9])zgw(?![a-z0-9])', re.IGNORECASE)
VERSION_RE = re.compile(r'(?:^|[\s._\-vV])(\d+\.\d+(?:\.\d+)?(?:-[A-Za-z0-9.]+)?)(?=$|[\s_)\]-])')
SEMVER_RE = re.compile(r'\d+(?:\.\d+){1,3}')

# FNV-1a 32-bit constants matching runtime/coop_session.c coop_mods_hash_str().
_FNV_OFFSET = 2166136261
_FNV_PRIME = 16777619

GAMES = ('1.2.1', '1.4.3')     # the game's versions that have co-op (runtime/cfg.c cfg_get)


# ---- version, texture-only, ZGW, and co-op hash helpers

def unbound_version():
    """Bare display version of this TOTK: Unbound build (e.g. '2.0.1'), or '' if unavailable."""
    from . import server
    raw = server.version()
    if not raw:
        return ''
    return display_version(raw)


def _base_version(ver):
    """Strip any test-branch suffix such as '2.0.1 (coop-mod-sync)' -> '2.0.1' for compatibility comparison."""
    if not isinstance(ver, str):
        return ''
    m = SEMVER_RE.search(ver.strip())
    return m.group(0) if m else ver.strip()


def is_textures_only(path):
    """True when path is a folder mod that only changes textures (matching runtime/texpacks.c texpacks_only).

    A mod qualifies only when it has a RomFS part and no ExeFS patches, code modules, cheats, or .tkcl archive,
    and its romfs root holds only TexToGo/ plus an optional System/ directory containing only HeapSize/ or Resource/.
    """
    path = Path(path)
    if not path.is_dir() or path.name.lower().endswith('.tkcl') or mods.is_project(path):
        return False
    info = mods.describe(path)
    if info['parts'] != ['romfs'] or not info['romfs'] or not info['romfs'].is_dir():
        return False
    romfs = info['romfs']
    try:
        top = {e.name.lower(): e for e in os.scandir(romfs)}
        if 'textogo' not in top or top.keys() - {'textogo', 'system'}:
            return False
        if not all(e.is_dir(follow_symlinks=False) for e in top.values()):
            return False
        if 'system' not in top:
            return True
        with os.scandir(top['system'].path) as system:
            return all(e.is_dir(follow_symlinks=False) and e.name.lower() in ('heapsize', 'resource')
                       for e in system)
    except OSError:
        return False


def extract_mod_version(path, name=''):
    """Best-effort version string from a mod's metadata file (info.json / version.txt) or folder/archive name."""
    path = Path(path)
    if path.is_dir():
        info = paths.read_json(path / 'info.json')
        if isinstance(info, dict):
            v = info.get('version') or info.get('Version')
            if isinstance(v, str) and v.strip() and len(v.strip()) <= 40:
                return v.strip()
        for fname in ('version.txt', 'VERSION'):
            vp = path / fname
            if vp.is_file():
                try:
                    line = vp.read_text(encoding='utf-8', errors='replace').strip().splitlines()[0].strip()
                    if line and len(line) <= 40:
                        return line
                except (OSError, IndexError):
                    pass
    return _label_version(name or path.name)


def _label_version(label):
    if label.lower().endswith('.tkcl'):
        label = label[:-5]
    m = VERSION_RE.search(label)
    return m.group(1) if m else ''


def is_zgw_mod(path=None, name=''):
    """True when a mod folder/archive is ZGW (by its RomFS marker or ZGW token in its name)."""
    if name and ZGW_TOKEN_RE.search(name):
        return True
    if path is not None:
        p = Path(path)
        if ZGW_TOKEN_RE.search(p.name):
            return True
        if p.is_dir():
            info = mods.describe(p)
            romfs = info.get('romfs')
            if romfs and (romfs / ZGW_MARKER).is_file():
                return True
    return False


def coop_mods_hash(names):
    """FNV-1a 32-bit hex digest of non-texture-only enabled mod names in order (runtime/coop_session.c).

    Returns '00000000' when no non-texture-only mods are active.
    """
    names = [n for n in names if n]
    if not names:
        return '00000000'
    h = _FNV_OFFSET
    for i, name in enumerate(names):
        if i:
            h = ((h ^ ord('|')) * _FNV_PRIME) & 0xFFFFFFFF
        for b in name.encode('utf-8'):
            h = ((h ^ b) * _FNV_PRIME) & 0xFFFFFFFF
    return f'{h:08x}'


def _scan_installed(install):
    """Scan all installed mods in mods/ once: {name: {fingerprint, textures_only, zgw, version}}."""
    folder = mods.mods_dir(install)
    out = {}
    for name in mods._entries(folder):
        if '|' in name or len(name.splitlines()) != 1:
            raise Refused('Rename mods with line breaks or order separators before syncing.')
        p = folder / name
        out[name] = {
            'name': name,
            'fingerprint': modlist.fingerprint(p),
            'textures_only': is_textures_only(p),
            'zgw': is_zgw_mod(p, name),
            'version': extract_mod_version(p, name),
        }
    return out


def _detect_local_zgw(installed, enabled_order):
    """Return ZGW status dict for this install (preferring an enabled ZGW mod, falling back to any installed one)."""
    for name in [*enabled_order, *sorted(installed)]:
        meta = installed.get(name)
        if meta and meta['zgw']:
            return dict(meta, present=True, enabled=name in enabled_order)
    return {'present': False, 'enabled': False, 'name': '', 'version': '', 'fingerprint': ''}


# ---- manifest export & untrusted manifest parsing

def _clean_opt_text(v, limit=modlist.MAX_TEXT):
    if not isinstance(v, str):
        return ''
    s = v.strip()
    if not s or len(s) > limit or re.search(r'[\x00-\x1f\x7f]', s):
        return ''
    return s


def export_manifest(install, pid=None, room_name=None):
    """Build a co-op invite manifest (.totkmods v1 superset) for a profile (defaults to the current profile).

    Unlike modlist.share(), this allows an empty mods list so vanilla co-op rooms can still sync and isolate
    joiners' single-player mods.
    """
    install = Path(install)
    entries = play.load(install)
    here = play.current(install, entries)
    if not pid and not here:
        raise Refused('Select a Play profile before sharing a co-op list.')
    data = modlist.share(install, pid or here['id'], allow_empty=True)
    data['name'] = _clean_opt_text(room_name)[:play.MAX_NAME] or data['name']
    data['unbound'] = unbound_version()
    folder = mods.mods_dir(install)
    for row in data['mods']:
        path = folder / row['name']
        version = extract_mod_version(path)
        if version:
            row['version'] = version
        if is_zgw_mod(path):
            row.update(zgw=True, manual_only=True)
            row.pop('source', None)
            data.setdefault('zgw', dict(present=True, name=row['name'], version=version,
                                        fingerprint=row['fingerprint']))
        if is_textures_only(path):
            row['textures_only'] = True
    data['coop_mods_hash'] = coop_mods_hash(m['name'] for m in data['mods'] if not m.get('textures_only'))
    return data


def parse_manifest(data):
    """Keep the .totkmods validation for names, options and GameBanana ids. Never open a host-supplied path."""
    if not isinstance(data, dict) or data.get('version') != modlist.VERSION:
        raise Refused('Expected a supported TOTK: Unbound mod list.')
    parsed = modlist.read(dict(data, name=data.get('name') or 'Co-op'), coop=True)
    raw = data.get('zgw')
    if isinstance(raw, str):
        raw = {'version': raw}
    zgw = raw if isinstance(raw, dict) and raw.get('present', True) else {}
    names = set()
    for row, original in zip(parsed['mods'], data['mods']):
        name = row['name']
        if (name.casefold() in names or name in ('.', '..') or re.search(r'[\\/:]', name)
                or name != name.strip() or len(name.splitlines()) != 1):
            raise Refused('This mod list has an invalid or repeated mod name.')
        names.add(name.casefold())
        if 'options' in row and (any(ch in name for ch in '=,') or any(
                len(i.splitlines()) != 1 or i.strip() != i for i in row['options'])):
            raise Refused('This mod list has invalid options.')
        row.update(textures_only=original.get('textures_only') is True,
                   zgw=original.get('zgw') is True or is_zgw_mod(name=name) or name == zgw.get('name'),
                   version=_clean_opt_text(original.get('version'), 40))
        if row['zgw'] or original.get('manual_only') is True or not row['fingerprint']:
            row.pop('source', None)
    item = next((m for m in parsed['mods'] if m['zgw']), {})
    parsed['zgw'] = dict(present=bool(zgw or item), name=item.get('name') or _clean_opt_text(zgw.get('name')) or 'ZGW',
                         version=_clean_opt_text(zgw.get('version'), 40) or item.get('version')
                         or _label_version(item.get('name', '')),
                         fingerprint=_clean_opt_text(zgw.get('fingerprint'), 64) or item.get('fingerprint', ''))
    raw_hash = data.get('coop_mods_hash', '')
    if not isinstance(raw_hash, str) or (raw_hash and not re.fullmatch('[a-fA-F0-9]{8}', raw_hash)):
        raise Refused('This invite has an invalid co-op mod hash.')
    parsed.update(unbound=display_version(_clean_opt_text(data.get('unbound'), 48)),
                  coop_mods_hash=raw_hash.lower())
    return parsed


def _compare_versions(host_game, local_game, host_unbound, local_unbound, host_zgw, local_zgw):
    # Game version (e.g. 1.4.3)
    if any(v and v not in GAMES for v in (host_game, local_game)):
        game_v = {'host': host_game, 'local': local_game, 'status': 'mismatch', 'blocking': True,
                  'message': 'Co-op requires game version 1.2.1 or 1.4.3, the same on both installs.'}
    elif host_game and local_game and host_game != local_game:
        game_v = {'host': host_game, 'local': local_game, 'status': 'mismatch', 'blocking': True,
                  'message': f'Host plays game {host_game}, but you have {local_game}. Co-op needs the same version on both.'}
    elif host_game and local_game:
        game_v = {'host': host_game, 'local': local_game, 'status': 'match', 'blocking': False,
                  'message': f'Game version matches ({local_game}).'}
    else:
        game_v = {'host': host_game, 'local': local_game, 'status': 'unknown', 'blocking': False,
                  'message': f'Game version: {local_game or "unknown"} (host did not specify).' if not host_game
                  else f'Host plays game {host_game} (local version unknown).'}

    # TOTK: Unbound version (e.g. 2.0.1)
    hb, lb = _base_version(host_unbound), _base_version(local_unbound)
    if hb and lb:
        if hb == lb:
            unbound_v = {'host': host_unbound, 'local': local_unbound, 'status': 'match', 'blocking': False,
                         'message': f'TOTK: Unbound version matches ({local_unbound}).'}
        else:
            unbound_v = {'host': host_unbound, 'local': local_unbound, 'status': 'mismatch', 'blocking': True,
                         'message': f'Host runs TOTK: Unbound {host_unbound}, but you have {local_unbound}.'}
    else:
        unbound_v = {'host': host_unbound, 'local': local_unbound, 'status': 'unknown', 'blocking': False,
                     'message': f'TOTK: Unbound {local_unbound or "unknown"} (host did not specify).' if not hb
                     else f'Host runs TOTK: Unbound {host_unbound} (local version unknown).'}

    # ZGW version
    hp = bool(host_zgw and host_zgw.get('present'))
    lp = bool(local_zgw and local_zgw.get('present'))
    h_label = (host_zgw.get('version') or host_zgw.get('name') or 'installed') if hp else 'None'
    l_label = (local_zgw.get('version') or local_zgw.get('name') or 'installed') if lp else 'None'
    if not hp and not lp:
        zgw_v = {'host': None, 'local': None, 'status': 'not_used', 'blocking': False,
                 'message': 'Neither host nor this install uses ZGW.'}
    elif not hp and lp:
        if local_zgw.get('enabled'):
            zgw_v = {'host': None, 'local': l_label, 'status': 'disabled_for_coop', 'blocking': False,
                     'message': f'Host does not use ZGW. Your ZGW ({l_label}) will be turned off in the co-op profile only.'}
        else:
            zgw_v = {'host': None, 'local': l_label, 'status': 'not_used', 'blocking': False,
                     'message': 'Host does not use ZGW (already off here).'}
    elif hp and not lp:
        zgw_v = {'host': h_label, 'local': None, 'status': 'missing', 'blocking': True,
                 'message': f'Host requires ZGW ({h_label}). Install ZGW manually before joining.'}
    else:
        h_fp, l_fp = host_zgw.get('fingerprint') or '', local_zgw.get('fingerprint') or ''
        h_ver, l_ver = host_zgw.get('version') or '', local_zgw.get('version') or ''
        same = not ((h_fp and l_fp and h_fp != l_fp) or (h_ver and l_ver and h_ver != l_ver))
        if not (h_fp and l_fp or h_ver and l_ver):
            return {'game': game_v, 'unbound': unbound_v, 'zgw': {
                'host': h_label, 'local': l_label, 'status': 'unknown', 'blocking': True,
                'message': 'Cannot verify ZGW. Ask the host for a new co-op mod list with fingerprints.'}}
        if same:
            note = '' if local_zgw.get('enabled') else ' (will be enabled in the co-op profile)'
            zgw_v = {'host': h_label, 'local': l_label, 'status': 'match', 'blocking': False,
                     'message': f'ZGW matches ({l_label}){note}.'}
        else:
            zgw_v = {'host': h_label, 'local': l_label, 'status': 'mismatch', 'blocking': True,
                     'message': f'ZGW differs: host uses {h_label}, you have {l_label}. Update ZGW manually to match.'}

    return {'game': game_v, 'unbound': unbound_v, 'zgw': zgw_v}


def _manual_guidance(name, state, zgw):
    if state == 'version_mismatch':
        return (f'The installed copy of {name} is shared with single-player. Keep it intact. '
                'Use a separate install with the host version or ask the host to match yours.')
    if zgw:
        return 'Install ZGW manually from your own release in Mods, then choose Check again.'
    return (f'Ask the host for the source of the local-only mod "{name}". '
            'Install it from a file in Mods, then choose Check again.')


def _profile(entries, room_id, room_name):
    """Room ids own separate save folders even when their display names coincide."""
    for entry in entries:
        if entry.get('coop') and entry.get('coop_room') == room_id and (
                room_id or entry.get('room_name') == room_name):
            return entry, entry['name']
    base = ('Co-op - ' + room_name)[:play.MAX_NAME].strip()
    taken = {e['name'].casefold() for e in entries}
    name = base
    n = 1
    while name.casefold() in taken:
        n += 1
        suffix = f' {n}'
        name = base[:play.MAX_NAME - len(suffix)] + suffix
    return None, name


def _session(install, entries, here):
    active = bool(here and here.get('coop'))
    coop = here if active else {}
    previous = next((e for e in entries if e['id'] == coop.get('return_to') and not e.get('coop')), entries[0])
    return dict(active=active, in_coop_profile=active, previous_profile_id=previous['id'],
                previous_profile_name=previous['name'], coop_profile_id=coop.get('id', ''),
                coop_profile_name=coop.get('name', ''), room_id=coop.get('coop_room', ''),
                room_name=coop.get('room_name', ''), current_profile_id=here and here['id'],
                current_profile_name=here and here['name'], running=play.running(install),
                building=play.building(install), override=bool(os.environ.get('TOTK_PROFILE_DIR')))


def status(install):
    """The Play banner never needs to fingerprint the mods directory."""
    entries = play.load(install)
    return dict(_session(install, entries, play.current(install, entries)),
                game=install_game_version(install) or '', unbound=unbound_version())


def compare(install, manifest_data, room_id='', room_name='', keep_textures=True, *, installed=None):
    """Build the review screen and the exact list used by the profile switch."""
    host = parse_manifest(manifest_data)
    if installed is None:
        installed = _scan_installed(install)
    entries = play.load(install)
    here = play.current(install, entries)
    session = _session(install, entries, here)
    room_name = _clean_opt_text(room_name) or host['name']
    if room_id and not _clean_opt_text(room_id):
        raise Refused('Invalid room id.')
    room_id = _clean_opt_text(room_id)
    reuse, target = _profile(entries, room_id, room_name)
    stored = play.mod_list(install)
    off = set(mods._split(stored['mods_disabled']))
    enabled = [n for n in mods._split(stored['mods_order']) if n in installed and n not in off]
    current = [n for n in enabled if not installed[n]['textures_only']]
    textures = [n for n in enabled if installed[n]['textures_only']]
    options = mods.parse_options(stored['mods_options'])
    no_code = set(mods._split(stored['mods_no_code']))
    local_zgw = _detect_local_zgw(installed, enabled)
    wanted_zgw = host['zgw']['name']
    if host['zgw']['present'] and installed.get(wanted_zgw, {}).get('zgw'):
        local_zgw = dict(installed[wanted_zgw], present=True, enabled=wanted_zgw in enabled)
    versions = _compare_versions(host['game'], install_game_version(install) or '', host['unbound'],
                                 unbound_version(), host['zgw'], local_zgw)

    rows, required, downloads, manual = [], [], [], []
    for m in host['mods']:
        name = m['name']
        local = installed.get(name)
        zgw = m['zgw'] or bool(local and local['zgw'])
        # A host hint must never enable a local gameplay mod under the texture exception.
        optional = not zgw and (m['textures_only'] or bool(local and local['textures_only']))
        state = 'missing'
        if local:
            mismatch = ((m['fingerprint'] and m['fingerprint'] != local['fingerprint'])
                        or (m['version'] and local['version'] and m['version'] != local['version']))
            state = 'version_mismatch' if mismatch else 'match'
        source = None if zgw else m.get('source')
        url = f'https://gamebanana.com/mods/{source["mod"]}' if source else None
        row = dict(m, state=state, have=name if local else None, zgw=zgw, source=source, url=url,
                   local_version=local['version'] if local else '', currently_enabled=name in enabled,
                   textures_only=optional, optional=optional, guidance='', resolution='ok',
                   options_changed=bool(local and not optional and options.get(name) != m.get('options')),
                   no_code_changed=bool(local and not optional and (name in no_code) != m['no_code']))
        rows.append(row)
        if optional:
            row['resolution'] = 'optional_texture'
            continue
        required.append(name)
        if state == 'match':
            continue
        if state == 'missing' and source and mods._clean_name(name) == name:
            row['resolution'] = 'download'
            downloads.append(dict(name=name, source=source, url=url))
        else:
            row['resolution'] = 'manual'
            row['guidance'] = _manual_guidance(name, state, zgw)
            manual.append(row)

    if versions['zgw']['blocking'] and not any(m['zgw'] for m in manual):
        manual.append(dict(name=wanted_zgw, zgw=True, guidance=versions['zgw']['message']))
    blocking = [versions[k]['message'] for k in ('game', 'unbound') if versions[k]['blocking']]
    if host['zgw']['present'] and not any(m['zgw'] for m in rows):
        blocking.append('Ask the host to export a list that includes ZGW in its load order.')
    if not here:
        blocking.append('Choose a Play profile before joining.')
    if reuse and not play.folder_of(install, reuse).is_dir():
        blocking.append('The co-op save folder is missing. Restore it before switching.')

    # Older .totkmods files have no hash or texture annotation. Use the local folder layout where known.
    projected = coop_mods_hash(required)
    host_hash = host['coop_mods_hash'] or projected
    if projected != host_hash:
        blocking.append('The room hash differs from its mod list. Ask the host for a fresh export.')
    current_hash = coop_mods_hash(current)
    session['coop_mods_hash'] = current_hash
    common = [n for n in current if n in required]
    reordered = [b for a, b in zip(common, (n for n in required if n in current)) if a != b]
    for row in rows:
        row['order_changed'] = row['name'] in reordered
    extras = [n for n in current if n not in required]
    matches = current == required and not any(m['options_changed'] or m['no_code_changed'] for m in rows)
    keep = [n for n in textures if keep_textures and n not in required]
    action = 'already_active' if reuse and reuse is here else 'update_and_switch' if reuse else 'create_and_switch'
    plan = dict(profile_action=action, target_profile_name=target,
                previous_profile_name=session['previous_profile_name'] if session['active'] else session['current_profile_name'],
                downloads=downloads, manual_required=manual, enable=[n for n in required if n not in enabled],
                disable=extras + [n for n in textures if n not in keep], keep_textures=keep, reorder=not matches)
    return dict(room_id=room_id, room_name=room_name, versions=versions, mods=rows,
                order=dict(matches=matches, current_order=current, target_order=required, extra_enabled=extras,
                           currently_disabled=[n for n in required if n in off], reordered=reordered,
                           local_texture_mods=textures),
                coop_hash=dict(host=host_hash, current=current_hash, projected=projected,
                               matches_now=current_hash == host_hash, matches_after_sync=projected == host_hash),
                approval_plan=plan, compatible=not blocking, can_auto_sync=not blocking and not manual,
                ready_now=bool(matches and not downloads and not manual and not blocking and host_hash == current_hash),
                blocking_reasons=blocking, coop_session=session, running=session['running'],
                building=session['building'], override=session['override'])


def _activate(install, report, copy_saves):
    """Called under the profile lock after validating all required files."""
    entries = play.load(install)
    here = play.current(install, entries)
    room_id, room_name = report['room_id'], report['room_name']
    entry, name = _profile(entries, room_id, room_name)
    # Before the first game launch Main can exist only in memory. Give restore a folder to return to.
    if here['id'] == play.MAIN and not here['dir']:
        play.folder_of(install, here).mkdir(exist_ok=True)
    elif not play.folder_of(install, here).is_dir():
        raise Refused('The active profile folder is missing. Restore it before switching to co-op.')
    required = [m for m in report['mods'] if not m['optional']]
    on = report['order']['target_order'] + report['approval_plan']['keep_textures']
    rest = [n for n in mods._split(play.mod_list(install)['mods_order']) if n not in on]
    stored = dict(mods_order='|'.join(on + rest), mods_disabled='|'.join(rest),
                  mods_options=mods.join_options({m['name']: m['options'] for m in required if 'options' in m}),
                  mods_no_code='|'.join(m['name'] for m in required if m['no_code']))
    if not entry:
        entry = play._new_entry(install, here, play._name(entries, name), copy_saves, False, stored)
        entries.append(entry)
    entry.update(coop=True, coop_room=room_id, room_name=room_name, mods=stored)
    if here is entry:
        text, bom = play._read_ini(install)
        for key in play.MOD_KEYS:
            text = play._put(text, key, stored[key], 'mods')
        play._store(install, entries)
        play._write_ini(install, text, bom)
    else:
        play._select_locked(install, entries, here, entry)


def restore_profile(install, remove_coop_profile=False):
    """A repeat leave or a late disconnect after a manual switch must leave single-player alone."""
    play._no_override()
    with play.locked(install):
        entries = play.load(install)
        here = play.current(install, entries)
        if not here:
            raise Refused('Choose a Play profile first.')
        switched = bool(here.get('coop'))
        target = here
        if switched:
            target = next((e for e in entries if e['id'] == here.get('return_to') and not e.get('coop')), entries[0])
            play._select_locked(install, entries, here, target)
    moved = play.remove(install, here['id']) if switched and remove_coop_profile else None
    return dict(ok=True, switched=switched, restored_profile_id=target['id'], restored_profile_name=target['name'],
                removed_coop_profile=moved, coop_session=status(install))


def _download(install, row, lock_factory, progress, gb_mod, gb_download):
    """Use GameBanana's checked file and install only an unambiguous fingerprint match."""
    source = row['source']
    info = gb_mod(source['mod'])
    parent = mods._staging_dir(mods.mods_dir(install))
    parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=parent, prefix='coop-download-') as tmp:
        archive = gb_download(info, source['file'], tmp, progress)
        staged = mods.stage(install, archive, install_game_version(install), title=info['name'], source=source)
    sid = staged['stage']
    try:
        candidates = staged['candidates']
        matches = []
        for i, candidate in enumerate(candidates):
            root = parent / sid / candidate['root']
            if candidate['verdict'] != 'ok' or is_zgw_mod(root) or mods.is_project(root):
                continue
            if root.is_file() and not row['name'].lower().endswith('.tkcl'):
                continue
            if not is_textures_only(root) and modlist.fingerprint(root) == row['fingerprint']:
                matches.append(i)
        if len(matches) != 1:
            raise Refused(f'Could not verify one matching mod among {len(candidates)} variants. '
                          'Check the file and install the matching variant manually in Mods.')
        with lock_factory():
            mods.install_staged(install, sid, matches[0], name=row['name'], on=False, append_off=True)
    finally:
        mods.discard(install, sid)


def apply_sync(install, manifest_data, approved=False, download_approved=False, download_names=None,
               room_id='', room_name='', copy_saves=False, keep_textures=True, lock_factory=None,
               progress=lambda done, total: None, gb_mod=None, gb_download=None):
    """Download only reviewed files. Recheck under the profile lock before switching."""
    if approved is not True:
        raise Refused('Explicit player approval is required before switching profiles.')
    install = Path(install)
    play._no_override()
    lock_factory = lock_factory or (lambda: play.locked(install))
    before = compare(install, manifest_data, room_id, room_name, keep_textures)
    if not before['compatible']:
        raise Refused(' '.join(before['blocking_reasons']))
    if before['running'] or before['building']:
        raise Refused('Close the game and wait for setup to finish before syncing.')
    pending = [m for m in before['mods'] if m['resolution'] == 'download']
    if pending and download_approved is not True:
        raise Refused('Player approval is required to download missing mods from GameBanana.')
    if download_names is not None and [m['name'] for m in pending] != download_names:
        raise Refused('The list of downloads changed. Check again before approving.')
    downloaded, failed = [], []
    for i, row in enumerate(pending):
        def tick(done, total, index=i):
            progress(int(100 * (index + (done / total if total else 0)) / len(pending)), 100)
        try:
            _download(install, row, lock_factory, tick, gb_mod or gamebanana.mod, gb_download or gamebanana.download)
            downloaded.append(dict(name=row['name'], source=row['source']))
        except (mods.Refused, manager.Refused, gamebanana.Unavailable, OSError) as exc:
            failed.append(dict(name=row['name'], error=str(exc), url=row['url']))
        tick(1, 1)

    with lock_factory():
        installed = _scan_installed(install)
        checked = compare(install, manifest_data, room_id, room_name, keep_textures, installed=installed)
        if before['coop_session']['current_profile_id'] != checked['coop_session']['current_profile_id']:
            raise Refused('The active profile changed. Check again before switching.')
        switched = (before['can_auto_sync'] and not failed and checked['can_auto_sync']
                    and not checked['approval_plan']['downloads'])
        if switched:
            _activate(install, checked, copy_saves)
    final = compare(install, manifest_data, room_id, room_name, keep_textures, installed=installed)
    ready = switched and final['ready_now'] and final['coop_session']['in_coop_profile']
    return dict(ok=ready, switched=switched, needs_manual=not ready, downloaded=downloaded,
                failed_downloads=failed, diff=final, coop_session=final['coop_session'])

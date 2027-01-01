"""The Saves page's calls: which profile, whether the game holds it, the users and slots of its committed save (read
from a consistent copy, saves.snapshot) and the backup store. Read-only."""
import re
import shutil
from pathlib import Path

from . import profiles, save_profiles, saves
from .server import Raw, route


def current_profile(app):
    """(profile Path or None, the candidates, whether the player must choose)."""
    cands = profiles.candidates(app.state, app.install, app.data.get('profile') or app.profile)
    chosen, ask = profiles.pick(cands)
    return (chosen.path if chosen else None), cands, ask


def profile_view(profile):
    active = profiles.active_user(profile)
    users = profiles.users_in(profile)
    return {'path': str(profile), 'in_use': saves.in_use(profile), 'active_user': active, 'users': users,
            'backups': saves.backups(profile)}


def read_slots(app, profile, user):
    tmp = saves.temp_dir(app.state)
    try:
        copy = saves.snapshot(profile, user, tmp / 'save', only=saves.progress_only)
        return {'slots': saves.save_summary(copy), 'consistent': True}
    except saves.Unavailable as e:
        return {'slots': [], 'consistent': False, 'error': str(e)}
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


@route('GET', '/api/saves/profiles')
def _profiles(app, query, body):
    profile, cands, ask = current_profile(app)
    return 200, {'current': str(profile) if profile else None, 'must_choose': ask,
                 'candidates': [c.as_json() for c in cands]}


@route('POST', '/api/saves/choose')
def _choose(app, query, body):
    p = Path(str((body or {}).get('profile', '')))
    if not p.is_absolute() or not p.is_dir() or not (p / 'save').is_dir():
        return 400, {'error': 'not a profile folder (it has no save folder)'}
    profiles.choose(app.state, p)
    app.data['profile'] = p
    app.profile = p
    return 200, {'current': str(p)}


@route('GET', '/api/saves')
def _saves(app, query, body):
    profile, cands, ask = current_profile(app)
    if not profile:
        return 200, {'profile': None, 'must_choose': ask, 'candidates': [c.as_json() for c in cands]}
    view = profile_view(profile)
    user = (query.get('user') or [None])[0] or view['active_user']
    if user not in view['users']:
        user = view['users'][0] if view['users'] else None
    view['user'] = user
    if user:
        view.update(read_slots(app, profile, user))
        view['history'] = saves.history_entries(profile, user)
    else:
        view['history'] = []
    return 200, {'profile': view, 'must_choose': False}


@route('GET', '/api/saves/history')
def _history(app, query, body):
    profile = current_profile(app)[0]
    if not profile:
        return 200, {'entries': []}
    users = profiles.users_in(profile)
    user = (query.get('user') or [None])[0] or profiles.active_user(profile) or (users[0] if users else None)
    if user not in users:
        return 200, {'entries': []}
    return 200, {'user': user, 'entries': saves.history_entries(profile, user)}


@route('GET', '/api/saves/history/picture')
def _history_picture(app, query, body):
    profile = current_profile(app)[0]
    user, entry_id = ((query.get(k) or [''])[0] for k in ('user', 'id'))
    if not profile or user not in profiles.users_in(profile) or not entry_id:
        return 404, {'error': 'no such checkpoint'}
    jpeg = saves.history_picture(profile, user, entry_id)
    return Raw(jpeg, ctype='image/jpeg') if jpeg else (404, {'error': 'this checkpoint has no picture'})


@route('GET', '/api/saves/picture')
def _picture(app, query, body):
    """The picture of one slot of the profile's committed save."""
    profile = current_profile(app)[0]
    user, slot = ((query.get(k) or [''])[0] for k in ('user', 'slot'))
    if not profile or user not in profiles.users_in(profile) or not re.fullmatch(r'slot_\d\d', slot):
        return 404, {'error': 'no such slot'}
    jpeg = saves.picture(saves.save_dir(profile, user) / slot)
    return Raw(jpeg, ctype='image/jpeg') if jpeg else (404, {'error': 'this slot has no picture'})


def _install_root(app):
    if app.install:
        return Path(app.install)
    prof = current_profile(app)[0]
    if prof:
        if prof.name == 'profile':
            return prof.parent
        if prof.parent.name == save_profiles.PROFILES_DIR:
            return prof.parent.parent
    return None


@route('GET', '/api/saves/save-profiles')
def _save_profiles_list(app, query, body):
    inst = _install_root(app)
    if not inst:
        return 200, {'active': save_profiles.DEFAULT_NAME, 'overridden': False, 'override_reason': None, 'profiles': []}
    return 200, save_profiles.list_profiles(inst)


@route('POST', '/api/saves/save-profiles/create')
def _save_profiles_create(app, query, body):
    inst = _install_root(app)
    if not inst:
        return 409, {'error': 'No game install folder found.'}
    try:
        res = save_profiles.create_profile(inst, str((body or {}).get('name', '')))
        return 200, res
    except save_profiles.ProfileError as e:
        return 409, {'error': str(e)}


@route('POST', '/api/saves/save-profiles/copy')
def _save_profiles_copy(app, query, body):
    inst = _install_root(app)
    if not inst:
        return 409, {'error': 'No game install folder found.'}
    try:
        res = save_profiles.copy_profile(inst, str((body or {}).get('source', '')), str((body or {}).get('name', '')))
        from . import api_map   # it imports this module
        with app.lock:
            api_map.copy_marks(app.state, save_profiles.profile_path(inst, res['source']), res['path'])
        return 200, res
    except save_profiles.ProfileError as e:
        return 409, {'error': str(e)}


@route('POST', '/api/saves/save-profiles/rename')
def _save_profiles_rename(app, query, body):
    inst = _install_root(app)
    if not inst:
        return 409, {'error': 'No game install folder found.'}
    try:
        res = save_profiles.rename_profile(inst, str((body or {}).get('old_name', '')), str((body or {}).get('new_name', '')))
        return 200, res
    except save_profiles.ProfileError as e:
        return 409, {'error': str(e)}


@route('POST', '/api/saves/save-profiles/delete')
def _save_profiles_delete(app, query, body):
    inst = _install_root(app)
    if not inst:
        return 409, {'error': 'No game install folder found.'}
    try:
        res = save_profiles.delete_profile(inst, str((body or {}).get('name', '')))
        return 200, res
    except save_profiles.ProfileError as e:
        return 409, {'error': str(e)}


@route('POST', '/api/saves/save-profiles/switch')
def _save_profiles_switch(app, query, body):
    inst = _install_root(app)
    if not inst:
        return 409, {'error': 'No game install folder found.'}
    try:
        res = save_profiles.switch_profile(inst, str((body or {}).get('name', '')))
        app.data['profile'] = Path(res['path'])
        app.profile = Path(res['path'])
        return 200, res
    except save_profiles.ProfileError as e:
        return 409, {'error': str(e)}


@route('POST', '/api/saves/save-profiles/open')
def _save_profiles_open(app, query, body):
    inst = _install_root(app)
    if not inst:
        return 409, {'error': 'No game install folder found.'}
    try:
        res = save_profiles.open_profile_folder(inst, str((body or {}).get('name', '')))
        return 200, res
    except save_profiles.ProfileError as e:
        return 409, {'error': str(e)}

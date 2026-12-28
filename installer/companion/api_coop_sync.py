"""Co-op mod synchronization & isolated co-op profile HTTP API (coop_sync.py does the work).

Endpoints exposed for the Companion UI and the co-op Join / Host flows:
  GET  /api/coop/sync/status    Current isolated co-op profile state & local version summary
  GET  /api/coop/sync/manifest  Export the host's co-op manifest (.totkmods superset)
  POST /api/coop/sync/check     Compare a host's manifest against this install and build an approval plan
  POST /api/coop/sync/apply     Run approved downloads (background job when needed) & switch to isolated co-op profile
  POST /api/coop/sync/restore   Leave co-op and restore the player's single-player profile untouched
"""
from . import api_map, api_play, coop_sync, play, profiles
from .api_mods import _guard, _install, _job, _locked
from .server import route


def _manifest_from(body):
    manifest = body.get('manifest')
    if manifest is None:
        manifest = body.get('list')
    return manifest


@route('GET', '/api/coop/sync/status')
@_guard
def _status(app, query, body):
    return 200, coop_sync.status(_install(app))


@route('GET', '/api/coop/sync/manifest')
@_guard
def _manifest(app, query, body):
    install = _install(app)
    pid = (query.get('id') or [''])[0] or None
    room_name = (query.get('room') or [''])[0] or None
    return 200, coop_sync.export_manifest(install, pid=pid, room_name=room_name)


@route('POST', '/api/coop/sync/check')
@_guard
def _check(app, query, body):
    install = _install(app)
    manifest = _manifest_from(body)
    room_id = str(body.get('room_id') or '')
    room_name = str(body.get('room_name') or '')
    keep_textures = body.get('keep_textures', True) is not False
    return 200, coop_sync.compare(install, manifest, room_id=room_id, room_name=room_name,
                                  keep_textures=keep_textures)


@route('POST', '/api/coop/sync/apply')
@_guard
def _apply(app, query, body):
    install = _install(app)
    manifest = _manifest_from(body)
    approved = body.get('approved') is True
    download_approved = body.get('download_approved') is True
    if not approved:
        raise coop_sync.Refused('Explicit player approval is required before switching profiles.')
    names = body.get('download_names')
    if names is not None and (not isinstance(names, list) or not all(isinstance(n, str) for n in names)):
        return 400, {'error': 'download_names must be a list of mod names'}
    copy = body.get('copy_saves') is True

    def work(progress):
        source = profiles.profile_of(install)
        existing = {e['id'] for e in play.load(install)}
        result = coop_sync.apply_sync(
            install, manifest, approved=True, download_approved=download_approved, download_names=names,
            room_id=body.get('room_id'), room_name=body.get('room_name'), copy_saves=copy,
            keep_textures=body.get('keep_textures', True) is not False,
            lock_factory=lambda: _locked(app), progress=progress)
        if result['switched']:
            api_play._forget_choice(app)
            app.publish('status', {})
            pid = result['coop_session']['coop_profile_id']
            if copy and pid not in existing:
                with app.lock:
                    api_map.copy_marks(app.state, source, install / play.FOLDER / pid)
        return result

    if download_approved:
        return _job(work, 'Syncing approved co-op mods')
    return 200, work(lambda done, total: None)


@route('POST', '/api/coop/sync/restore')
@_guard
def _restore(app, query, body):
    install = _install(app)
    remove_coop = body.get('remove_coop_profile') is True
    res = coop_sync.restore_profile(install, remove_coop_profile=remove_coop)
    if res.get('switched'):
        api_play._forget_choice(app)
        app.publish('status', {})
    return 200, res

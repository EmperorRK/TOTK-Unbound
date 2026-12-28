"""Play Together discovery hook for compact co-op invitations (playtogether.py mod_sync_summary)."""
from . import coop_sync, modlist


def analyze(install, invite):
    """Offer the Join panel a complete ordered list or ask for an export when the invite was shortened."""
    result = dict(available=True, action_route='/api/coop/sync/apply', manifest=None)
    names = invite.get('mods')
    if not isinstance(names, list) or len(names) != invite.get('mods_count', len(names)):
        return result
    manifest = dict(format=modlist.FORMAT, version=modlist.VERSION, name=invite.get('name') or 'Co-op',
                    game=invite.get('game_version'), unbound=invite.get('unbound_version'),
                    mods=[{'name': n} if isinstance(n, str) else n for n in names])
    if invite.get('mods_hash'):
        manifest['coop_mods_hash'] = invite['mods_hash']
    if invite.get('zgw_present'):
        value = invite.get('zgw_version') or ''
        manifest['zgw'] = {'present': True, 'version': value if value not in names else ''}
    coop_sync.parse_manifest(manifest)
    result['manifest'] = manifest
    return result

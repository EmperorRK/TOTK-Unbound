// Servers: run a local totk-coop-server from the launcher and track saved rooms ("My servers").
// Listed only for an install that has the server program, which is one made for online co-op.
'use strict';
Companion.page('servers', {
  title: 'Servers', order: 3.8, hidden: true,
  async render(c) {
    const { h, get, post } = c;
    const msg = h('p', null);
    const say = (cls, text) => msg.replaceChildren(h('span', { class: cls }, text));
    const localBox = h('div', { class: 'card' });
    const listBox = h('div', { class: 'mcards' });
    const syncSlot = h('div', null);
    const coopBanner = CoopSync.banner(c, { onRestored: () => {
      syncSlot.replaceChildren();
      say('ok', 'Restored your single-player profile.');
      refresh();
    } });

    function openSync() {
      syncSlot.replaceChildren(CoopSync.panel(c, {
        onReady: res => {
          say('ok', 'Ready for co-op on ' + res.coop_session.coop_profile_name + '.');
          syncSlot.replaceChildren();
          coopBanner.refresh();
        },
        onCancel: () => syncSlot.replaceChildren(),
      }));
    }

    const sName = h('input', { value: 'My Co-op Server', placeholder: 'Server name', 'aria-label': 'Server name' });
    const sPort = h('input', { type: 'number', value: '5578', min: 1, max: 65533, style: 'width:90px', 'aria-label': 'Port' });
    const sLimit = h('input', { type: 'number', value: '4', min: 2, max: 8, style: 'width:70px', 'aria-label': 'Player limit' });
    const percent = label => h('input', { type: 'number', value: '0', min: 0, max: 200, step: 10, style: 'width:70px', 'aria-label': label });
    const sHealth = percent('Enemy health, percent more for each extra player');
    const sDamage = percent('Enemy damage, percent more for each extra player');
    const sPass = h('input', { type: 'password', placeholder: 'Optional password', 'aria-label': 'Password' });
    const shareMods = h('input', { type: 'checkbox' });

    const addName = h('input', { placeholder: 'Nickname (optional)', 'aria-label': 'Server nickname' });
    const addAddr = h('input', { placeholder: 'Invite link or host:port (e.g. 100.64.0.5:5578)', style: 'min-width:280px', 'aria-label': 'Server address' });

    async function refresh() {
      try {
        const data = await get('/api/servers');
        drawLocal(data);
        drawList(data.servers || []);
      } catch (e) { say('bad', e.message); }
    }

    function drawLocal(data) {
      const l = data.local || {};
      if (!data.available) {
        localBox.replaceChildren(
          h('h2', null, 'Run my own server'),
          h('p', { class: 'dim' }, 'totk-coop-server is not in this install folder. Install an online co-op build to run a dedicated server here.'));
        return;
      }
      if (l.running) {
        const players = (l.status && l.status.players) || [];
        const who = players.length ? players.map(p => p.name).join(', ') : 'Nobody connected yet';
        const copyBtn = h('button', { onclick: async () => {
          try { await navigator.clipboard.writeText(l.invite); say('ok', 'Invite link copied: ' + l.invite); }
          catch (e) { say('bad', 'Copy failed: ' + e.message); }
        } }, 'Copy invite');
        const stopBtn = h('button', { onclick: async () => {
          await post('/api/servers/stop');
          say('dim', 'Server stopped and world saved.');
          refresh();
        } }, 'Stop server');
        localBox.replaceChildren(
          h('h2', null, 'Run my own server — Running'),
          h('p', null, `${l.name} on port ${l.port} (up to ${l.players} players${l.has_password ? ', password set' : ''}).`),
          h('p', { class: 'dim' }, `Online (${players.length}/${l.players}): ${who}`),
          l.share_mods && (l.status?.shares_mods
            ? h('p', null, 'Sharing the mod list from server start. Restart the server to share a different list.')
            : h('p', { class: 'warn' }, 'Mod list unavailable. Refresh to check again or export a .totkmods file.')),
          h('div', { class: 'row' }, h('code', null, l.invite), copyBtn, stopBtn));
      } else {
        const startBtn = h('button', { class: 'primary', onclick: async () => {
          startBtn.disabled = true;
          try {
            await post('/api/servers/start', {
              name: sName.value,
              port: Number(sPort.value) || 5578,
              players: Number(sLimit.value) || 4,
              enemy_health: Number(sHealth.value) || 0,
              enemy_damage: Number(sDamage.value) || 0,
              password: sPass.value,
              share_mods: shareMods.checked,
            });
            shareMods.checked = false;
            say('ok', 'Server started.');
            refresh();
          } catch (e) { say('bad', e.message); }
          finally { startBtn.disabled = false; }
        } }, 'Start server');
        localBox.replaceChildren(
          h('h2', null, 'Run my own server'),
          h('p', { class: 'dim' }, 'The server runs in the background and saves the world in coop-server-world. Come back here to stop it. Game traffic is encrypted. Set a room password before sharing outside your home network or Tailscale.'),
          h('label', { class: 'row' }, shareMods, 'Share my active profile’s mod list and require its load order'),
          h('p', { class: 'dim' }, 'Anyone who can reach the status port can read the list, even with a room password. It includes mod names, options and download references. Mod files and saves stay on your PC.'),
          h('div', { class: 'row' }, sName, h('label', null, 'Port ', sPort), h('label', null, 'Players ', sLimit), sPass, startBtn),
          h('div', { class: 'row' }, h('span', { class: 'dim' }, 'For each player after the first:'),
            h('label', null, 'Enemy health + ', sHealth, ' %'), h('label', null, 'Enemy damage + ', sDamage, ' %')));
      }
    }

    function drawList(servers) {
      if (!servers.length) {
        listBox.replaceChildren(h('p', { class: 'dim' }, 'No saved servers yet. Paste an invite link or host:port above to keep a server here.'));
        return;
      }
      listBox.replaceChildren(...servers.map(s => {
        const p = s.probe || {};
        const statusText = p.online
          ? `Online · ${p.players.length}/${p.limit || '?'} players · ${p.ping_ms} ms`
          : 'Offline or status port closed';
        const names = p.online && p.players.length ? 'Playing: ' + p.players.map(x => x.name).join(', ') : '';
        const useBtn = h('button', { class: 'primary', onclick: async () => {
          useBtn.disabled = true;
          useBtn.textContent = 'Checking mods…';
          try {
            const { manifest, invalid } = await post('/api/servers/mods', { id: s.id });
            if (c.stale()) return;
            const outcome = await CoopSync.openJoinSync(c, {
              roomId: s.id, roomName: s.name, manifest, allowSkip: true,
              notice: invalid ? 'The server sent an invalid mod list. Ask the host for a .totkmods file.'
                : manifest ? 'This list came from the public status port. Review the mods and download sources before accepting.' : '',
            });
            if (!outcome.synced && !outcome.skipped) return;
            if (outcome.synced) {
              syncSlot.replaceChildren();
              coopBanner.refresh();
            }
            await post('/api/servers/use', { address: `${s.host}:${s.port}` });
            say('ok', `Ready to join ${s.host}:${s.port}. `);
            const playBtn = h('button', { class: 'primary', onclick: async () => {
              playBtn.disabled = true;
              try {
                await post('/api/play/start');
                say('ok', 'Starting the game…');
              } catch (e) { say('bad', e.message); }
            } }, 'Start game');
            msg.append(playBtn);
            msg.scrollIntoView({ block: 'nearest' });
          } catch (e) { say('bad', e.message); }
          finally { useBtn.disabled = false; useBtn.textContent = 'Join in game'; }
        } }, 'Join in game');
        const rmBtn = h('button', { onclick: async () => {
          await post('/api/servers/remove', { id: s.id });
          refresh();
        } }, 'Remove');
        return h('div', { class: 'mcard' },
          h('b', null, s.name),
          h('span', { class: 'dim' }, `${s.host}:${s.port}`),
          h('span', { class: p.online ? 'ok' : 'dim' }, statusText),
          p.shares_mods && h('span', null, 'Mod list available on join'),
          names ? h('span', { class: 'dim' }, names) : null,
          h('div', { class: 'row' }, useBtn, rmBtn));
      }));
    }

    const addBtn = h('button', { class: 'primary', onclick: async () => {
      try {
        await post('/api/servers/add', { name: addName.value, address: addAddr.value });
        addAddr.value = '';
        addName.value = '';
        say('ok', 'Server saved.');
        refresh();
      } catch (e) { say('bad', e.message); }
    } }, 'Add server');

    const exportBtn = h('button', { onclick: async () => {
      try {
        const m = await CoopSync.exportManifest(c, { room: sName.value });
        CoopSync.downloadManifestFile(c, m, m.name);
        say('ok', `Saved co-op mod list (${m.mods.length} mod${m.mods.length === 1 ? '' : 's'}) to your downloads.`);
      } catch (e) { say('bad', e.message); }
    } }, 'Export co-op mod list');
    const syncStandaloneBtn = h('button', { onclick: openSync }, 'Sync mods from .totkmods');

    refresh();
    return h('div', { class: 'wide' },
      h('h1', null, 'Co-op Servers'),
      msg,
      coopBanner,
      localBox,
      h('div', { class: 'row', style: 'margin: 12px 0' }, syncStandaloneBtn, exportBtn),
      syncSlot,
      h('h2', null, 'My servers'),
      h('div', { class: 'row' }, addAddr, addName, addBtn, h('button', { onclick: refresh }, 'Refresh')),
      listBox);
  },
});
Companion.get('/api/servers?probe=0').then(d => Companion.setHidden('servers', !d.available), () => {});

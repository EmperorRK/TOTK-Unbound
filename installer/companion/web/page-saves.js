// Saves: the profile in use, whether the game holds it, the slots of the committed save and the backup store.
// Later the save manager adds its actions to this page (Companion.savesActions).
'use strict';
(() => {
  const fmtTime = s => s ? new Date(s * 1000).toLocaleString([], { dateStyle: 'medium', timeStyle: 'short' }) : '';
  const fmtSize = n => n == null ? '' : n > 1048576 ? (n / 1048576).toFixed(1) + ' MB' : Math.round(n / 1024) + ' KB';
  const reasonText = { commit: 'Saved in game', boot: 'Game start', manual: 'Your snapshot', 'pre-edit': 'Before an edit',
                       'pre-import': 'Before an import', 'pre-restore': 'Before a restore', 'pre-update': 'Before an update',
                       'pre-slots': 'Before the extra weapon places' };

  function chooser({ h, post }, cands, note) {
    const box = h('div', { class: 'card' }, h('h2', null, 'Which saves?'), h('p', { class: 'dim' }, note));
    for (const c of cands) {
      box.append(h('div', { class: 'row' },
        h('button', { onclick: async () => { await post('/api/saves/choose', { profile: c.path }); Companion.refreshStatus(); location.reload(); } }, 'Use this'),
        h('span', { class: 'mono' }, c.path),
        h('span', { class: 'dim' }, c.users.length ? `${c.users.length} user(s) with saves` : 'no saves')));
    }
    return box;
  }

  // The slot editor: status values in the units the game shows (hearts, stamina wheels, battery cells), item counts,
  // durability and horse names. Only changed values are sent; the companion backs up the whole save first.
  const UNITS = { hearts: [4, 'Hearts', 1], stamina: [1000, 'Stamina wheels', 0.2], battery: [1000, 'Battery cells', 0.2],
                  rupees: [1, 'Rupees', 1] };
  async function slotEditor(ctx, profile, slot, box) {
    const { get, post, h } = ctx;
    box.replaceChildren(h('p', { class: 'dim' }, 'Reading ' + slot.slot + '…'));
    let v;
    try {
      v = await get(`/api/saves/slot?user=${encodeURIComponent(profile.user)}&slot=${encodeURIComponent(slot.slot)}`);
    } catch (err) {
      box.replaceChildren(h('p', { class: 'bad' }, err.message));
      return;
    }
    const inputs = [];
    const readOnly = !v.editable;
    function number(change, value, min, max, step, scale, label) {
      const shown = +(value / scale).toFixed(2);
      const field = h('input', { type: 'number', min: min / scale, max: max / scale, step, value: shown,
        disabled: readOnly, 'aria-label': label, class: 'num' });
      inputs.push({ field, read: () => {
        const n = field.valueAsNumber;
        if (!Number.isFinite(n) || n === shown) return null;
        return { ...change, value: Math.round(n * scale) };
      } });
      return field;
    }
    const out = [h('h3', null, slot.slot + ' · Edit')];
    if (readOnly) out.push(h('p', { class: 'warn' }, 'The game is running: close it to edit this slot.'));

    const status = h('div', { class: 'grid2' });
    for (const [fid, f] of Object.entries(v.status)) {
      const [scale, label, step] = UNITS[fid] || [1, f.label, 1];
      status.append(h('span', { class: 'dim' }, label),
        f.error ? h('span', { class: 'warn' }, f.error) : number({ status: fid }, f.value, f.low, f.high, step, scale, label));
    }
    out.push(h('h4', null, 'Status'), status);

    for (const [pouch, g] of Object.entries(v.pouches)) {
      const body = h('details', null, h('summary', null, `${g.label || pouch} (${g.items ? g.items.length : 0})`));
      if (g.error) body.append(h('p', { class: 'warn' }, g.error));
      else if (!g.items.length) body.append(h('p', { class: 'dim' }, 'None in this save.'));
      else {
        const filter = h('input', { type: 'search', placeholder: 'Filter', 'aria-label': 'Filter ' + (g.label || pouch) });
        const rows = g.items.map(it => h('tr', { 'data-name': (it.name + ' ' + it.actor).toLowerCase() },
          h('td', { title: it.actor }, it.name),
          h('td', null, number({ pouch, index: it.index, actor: it.actor }, it.value, g.low, g.high, 1, 1, it.name))));
        filter.oninput = () => { const q = filter.value.toLowerCase(); rows.forEach(r => { r.hidden = !r.dataset.name.includes(q); }); };
        if (g.items.length > 12) body.append(filter);
        body.append(h('table', { class: 'items' }, rows));
      }
      out.push(body);
    }

    const horses = h('details', null, h('summary', null, 'Horses'));
    if (v.horses.error) horses.append(h('p', { class: 'warn' }, v.horses.error));
    else if (!v.horses.items.length) horses.append(h('p', { class: 'dim' }, 'No registered horses.'));
    else for (const horse of v.horses.items) {
      const field = h('input', { type: 'text', maxlength: 15, value: horse.name, disabled: readOnly, 'aria-label': 'Name of horse ' + (horse.index + 1) });
      inputs.push({ field, read: () => field.value !== horse.name ? { horse: horse.index, value: field.value } : null });
      horses.append(h('div', { class: 'row' }, field, h('span', { class: 'dim' }, horse.actor)));
    }
    out.push(horses);

    const note = h('p', { class: 'dim', role: 'status' }, 'A complete backup of every slot is verified before saving.');
    const submit = h('button', { class: 'primary', disabled: readOnly, onclick: async () => {
      const changes = inputs.map(i => i.read()).filter(Boolean);
      if (!changes.length) { note.textContent = 'Nothing changed.'; return; }
      submit.disabled = true;
      try {
        const r = await post('/api/saves/edit', { profile: profile.path, user: profile.user, slot: slot.slot,
                                                   digest: v.digest, changes });
        note.className = 'ok';
        note.textContent = `Saved ${r.changed} value(s). Backup: ${r.backup}.`;
        setTimeout(() => location.reload(), 1200);
      } catch (err) {
        note.className = 'bad';
        note.textContent = err.message;
        submit.disabled = false;
      }
    } }, 'Back up and save');
    const close = h('button', { onclick: () => box.replaceChildren() }, 'Close');
    out.push(note, h('div', { class: 'row' }, submit, close));
    box.replaceChildren(h('div', { class: 'card' }, ...out));
  }

  function profilesSection(ctx, info) {
    const { post, h } = ctx;
    const card = h('div', { class: 'card' }, h('h2', null, 'Save Profiles'));
    if (info.overridden) {
      card.append(h('p', { class: 'warn' }, info.override_reason || 'Save profiles are overridden by TOTK_PROFILE_DIR or profile_dir.'));
      return card;
    }
    const status = h('p', { class: 'dim', role: 'status' }, 'Switch between completely isolated save sets. Your existing saves stay untouched as Default.');
    const nameInput = h('input', { type: 'text', maxlength: 32, placeholder: 'Name for new / copied / renamed profile' });
    let selected = info.active || 'Default';
    const select = h('select', { 'aria-label': 'Save profile', onchange: e => { selected = e.target.value; } },
      info.profiles.map(pr => h('option', { value: pr.name, selected: pr.active },
        pr.name + (pr.active ? ' (active)' : '') + (pr.in_use ? ' [in use]' : '') + ` — ${pr.slots} slot(s)`)));

    async function run(endpoint, payload, msg) {
      status.className = 'dim';
      status.textContent = 'Working…';
      try {
        await post(endpoint, payload);
        status.className = 'ok';
        status.textContent = msg;
        Companion.refreshStatus();
        setTimeout(() => location.reload(), 400);
      } catch (err) {
        status.className = 'bad';
        status.textContent = err.message;
      }
    }

    const useBtn = h('button', { class: 'primary', onclick: () => run('/api/saves/save-profiles/switch', { name: selected }, `Switched to "${selected}".`) }, 'Use this profile');
    const createBtn = h('button', { onclick: () => run('/api/saves/save-profiles/create', { name: nameInput.value.trim() }, 'Created empty profile.') }, 'Create empty');
    const copyBtn = h('button', { onclick: () => run('/api/saves/save-profiles/copy', { source: selected, name: nameInput.value.trim() }, 'Copied profile.') }, 'Copy selected');
    const renameBtn = h('button', { onclick: () => run('/api/saves/save-profiles/rename', { old_name: selected, new_name: nameInput.value.trim() }, 'Renamed profile.') }, 'Rename selected');
    const delBtn = h('button', { onclick: () => {
      if (!confirm(`Delete profile "${selected}" and all of its saves permanently?`)) return;
      run('/api/saves/save-profiles/delete', { name: selected }, `Deleted "${selected}".`);
    } }, 'Delete selected');
    const openBtn = h('button', { onclick: () => post('/api/saves/save-profiles/open', { name: selected }).catch(e => { status.className = 'bad'; status.textContent = e.message; }) }, 'Open folder');

    card.append(
      h('div', { class: 'row' }, select, useBtn, openBtn),
      h('div', { class: 'row' }, nameInput, createBtn, copyBtn, renameBtn, delBtn),
      status
    );
    return card;
  }

  function historySection(ctx, p) {
    const { post, h } = ctx;
    const entries = p.history || [];
    const box = h('div', null,
      h('h2', null, `Manual Save History (${entries.length})`),
      h('p', { class: 'dim' }, 'Unique manual saves archived beside your save folder when Retain manual saves is enabled in F1 › Game › Saves. Restoring backs up your current saves first.'));
    if (!entries.length) {
      box.append(h('p', { class: 'dim' }, 'No archived manual checkpoints yet.'));
      return box;
    }
    const note = h('p', { class: 'dim', role: 'status' }, '');
    const list = h('div', { class: 'list' }, entries.map(e => {
      const restoreBtn = h('button', { disabled: p.in_use !== false, onclick: async () => {
        if (!confirm('Restore this manual checkpoint into the manual slot? Your current saves will be backed up first.')) return;
        try {
          const res = await post('/api/saves/history/restore', { profile: p.path, user: p.user, id: e.id });
          note.className = 'ok';
          note.textContent = `Restored checkpoint ${e.id}. Backup: ${res.backup || 'created'}.`;
          setTimeout(() => location.reload(), 800);
        } catch (err) {
          note.className = 'bad';
          note.textContent = err.message;
        }
      } }, 'Restore');
      const delBtn = h('button', { disabled: p.in_use !== false, onclick: async () => {
        if (!confirm(`Delete archived checkpoint ${e.id}?`)) return;
        try {
          await post('/api/saves/history/delete', { profile: p.path, user: p.user, id: e.id });
          location.reload();
        } catch (err) {
          note.className = 'bad';
          note.textContent = err.message;
        }
      } }, 'Delete');
      return h('div', { class: 'item' },
        e.picture ? h('img', { class: 'thumb', alt: '', width: 256, height: 144, src: ctx.withToken('/api/saves/history/picture?user=' + encodeURIComponent(p.user) + '&id=' + encodeURIComponent(e.id)) }) : h('div', { class: 'thumb' }),
        h('div', { class: 'what' },
          h('div', null, e.created ? fmtTime(new Date(e.created) / 1000) : e.id),
          h('div', { class: 'dim' }, [e.hearts != null && e.hearts / 4 + ' hearts', e.rupees != null && e.rupees + ' rupees', e.game_version || e.layout, e.id].filter(Boolean).join(' · '))),
        h('div', { class: 'row' }, restoreBtn, delBtn));
    }));
    box.append(note, list);
    return box;
  }

  Companion.page('saves', {
    title: 'Saves', order: 2.5,
    async render(ctx) {
      const { get, h } = ctx;
      const user = new URLSearchParams(location.hash.split('?')[1] || '').get('user');
      const [r, profInfo] = await Promise.all([
        get('/api/saves' + (user ? '?user=' + encodeURIComponent(user) : '')),
        get('/api/saves/save-profiles').catch(() => null),
      ]);
      const out = h('div', null, h('h1', null, 'Saves'));
      if (profInfo && (profInfo.profiles.length || profInfo.overridden)) {
        out.append(profilesSection(ctx, profInfo));
      }
      if (!r.profile) {
        out.append(r.candidates.length
          ? chooser(ctx, r.candidates, 'More than one install on this PC has saves, and the companion was not started from one of them. Pick the one you play.')
          : h('p', { class: 'warn' }, 'No save profile found. Start the companion from the game (F1) or from the Start menu entry the setup made.'));
        return out;
      }
      const p = r.profile;
      out.append(h('p', { class: 'mono dim' }, p.path));
      if (p.in_use !== false) out.append(h('p', { class: p.in_use ? 'warn' : 'bad' }, p.in_use
        ? 'The game is running. Close it to change saves.' : 'The companion cannot tell whether the game uses these saves.'));
      if (p.users.length > 1) out.append(h('label', { class: 'row' }, 'User',
        h('select', { onchange: e => { location.hash = '#/saves?user=' + e.target.value; } },
          p.users.map(u => h('option', { value: u, selected: u === p.user }, u + (u === p.active_user ? ' (plays now)' : ''))))));
      if (!p.user) out.append(h('p', null, 'This profile has no saves yet. Save once in the game and they show here.'));
      if (p.user) {
        if (!p.consistent) out.append(h('p', { class: 'warn' }, 'The save could not be read in one piece right now (' + p.error + '). Try again in a moment.'));
        const panel = h('div', null);
        const editButton = s => s.known && !s.error && p.consistent
          ? h('button', { onclick: async () => { await slotEditor(ctx, p, s, panel); panel.scrollIntoView({ block: 'nearest' }); } }, 'Edit…') : null;
        const newest = [...p.slots].sort((a, b) => (b.modified || 0) - (a.modified || 0));
        out.append(h('div', { class: 'list' }, newest.map(s => h('div', { class: 'item' },
          s.picture ? h('img', { class: 'thumb', alt: '', width: 256, height: 144, src: ctx.withToken('/api/saves/picture?user=' + encodeURIComponent(p.user)
            + '&slot=' + encodeURIComponent(s.slot) + '&saved=' + s.modified) }) : h('div', { class: 'thumb' }),
          h('div', { class: 'what' }, h('div', null, fmtTime(s.modified) || s.slot),
            s.error ? h('div', { class: 'bad' }, s.error)
              : h('div', { class: 'dim' }, [s.hearts != null && s.hearts / 4 + ' hearts', s.rupees != null && s.rupees + ' rupees',
                s.known && s.layout, s.slot].filter(Boolean).join(' · ')),
            !s.error && !s.known && h('div', { class: 'warn' }, 'Unknown save layout ' + s.version + ': read-only')),
          editButton(s)))));
        out.append(panel);
        if (Companion.savesActions) out.append(h('h2', null, 'Snapshot, export and import'), Companion.savesActions.slots(ctx, p));
        out.append(historySection(ctx, p));
      }
      out.append(h('h2', null, `Backups (${p.backups.length})`));
      out.append(h('p', { class: 'dim' }, 'The game backs up before every in-game save and at each start. Your own snapshots stay until you delete them.'));
      out.append(h('div', { class: 'scroll' }, h('table', null, h('tr', null, ['When', 'Kind', 'Name', 'Game', 'Size', ''].map(t => h('th', null, t))),
        p.backups.map(b => h('tr', null,
          h('td', null, b.created ? fmtTime(new Date(b.created) / 1000) : b.name),
          h('td', null, reasonText[b.reason] || b.reason), h('td', null, b.label || ''),
          h('td', null, b.game_version || ''), h('td', null, fmtSize(b.size)),
          h('td', null, Companion.savesActions ? Companion.savesActions.backup(ctx, p, b) : ''))))));
      return out;
    },
  });
})();

// Start settings: the settings of the profile in use that count from the next start, and the safe start.
'use strict';
Companion.page('start', {
  title: 'Start settings', order: 2,
  async render(c) {
    const { get, post, h } = c;
    const v = await get('/api/start');
    const busy = v.running || v.building;
    const wanted = {};   // {setting: value} that differ from totk.ini
    const note = h('p', { role: 'status' });
    const say = (cls, text) => { note.className = cls; note.textContent = text; };
    const save = h('button', { class: 'primary', onclick: async () => {
      save.disabled = undo.disabled = true;
      try {
        await post('/api/start', { settings: wanted });
        for (const s of v.settings) if (s.key in wanted) s.value = wanted[s.key];
        for (const k of Object.keys(wanted)) delete wanted[k];
        draw();
        say('ok', 'Saved. The game uses them at its next start.');
      } catch (e) { draw(); say('bad', e.message); }
    } }, 'Save');
    const undo = h('button', { onclick: () => { for (const k of Object.keys(wanted)) delete wanted[k]; draw(); } }, 'Undo');
    const rows = new Map();

    function set(s, value) {
      if (value === s.value) delete wanted[s.key]; else wanted[s.key] = value;
    }
    function draw() {
      const n = Object.keys(wanted).length;
      for (const s of v.settings) {
        const { box, name, was } = rows.get(s.key), changed = s.key in wanted;
        box.value = changed ? wanted[s.key] : s.value;
        name.classList.toggle('warn', changed);
        was.textContent = changed ? 'Was: ' + s.choices.find(x => x[0] === s.value)[1] : '';
        was.hidden = !changed;
      }
      save.disabled = busy || !n;
      undo.disabled = !n;
      say(n ? 'warn' : 'dim', busy ? (v.building ? 'The setup is building the game. Wait until it has finished.' : 'Close the game to change these.')
        : n ? `${n} ${n === 1 ? 'change' : 'changes'} not saved yet` : 'No changes');
    }
    const groups = [];
    for (const s of v.settings) {
      const id = 'start-' + s.key;
      const box = h('select', { id, disabled: busy, onchange: () => { set(s, box.value); draw(); } },
        s.choices.map(([value, label]) => h('option', { value }, label)));
      const name = h('label', { for: id }, s.name), was = h('div', { class: 'dim', hidden: true });
      rows.set(s.key, { box, name, was });
      if (!groups.length || groups[groups.length - 1].name !== s.group) groups.push({ name: s.group, rows: [] });
      groups[groups.length - 1].rows.push(h('div', { class: 'item set' },
        h('div', { class: 'what' }, name, s.hint && h('div', { class: 'dim' }, s.hint), was), box));
    }
    const advise = h('button', { disabled: busy, onclick: async () => {
      try {
        const r = await get('/api/start/recommended');
        for (const s of v.settings) if (r.settings[s.key] && s.choices.some(x => x[0] === r.settings[s.key])) set(s, r.settings[s.key]);
        draw();
        if (!Object.keys(wanted).length) say('ok', `These already fit this PC (${r.name}).`);
      } catch (e) { say('bad', e.message); }
    } }, 'Fill in for this PC');
    const safeNote = h('p', { class: 'bad', role: 'alert', hidden: true });
    const safe = h('button', { disabled: busy || !v.ready, onclick: async () => {
      safe.disabled = true;
      try { await post('/api/play/start', { safe: true }); location.hash = '#/home'; }
      catch (e) { safeNote.textContent = e.message; safeNote.hidden = false; safe.disabled = false; }
    } }, 'Safe start');
    const noFlagsBtn = h('button', { disabled: busy || !v.ready, onclick: async () => {
      noFlagsBtn.disabled = true;
      try { await post('/api/play/start', { no_launch_flags: true }); location.hash = '#/home'; }
      catch (e) { safeNote.textContent = e.message; safeNote.hidden = false; noFlagsBtn.disabled = false; }
    } }, 'Start without launch flags');
    const steamBtn = h('button', { disabled: !v.ready, onclick: async () => {
      steamBtn.disabled = true;
      try {
        const res = await post('/api/play/steam', {});
        say('ok', `Added to Steam (${res.files.length} account(s), AppID ${res.appid}). Restart Steam to see it.`);
      } catch (e) { say('bad', e.message); }
      steamBtn.disabled = !v.ready;
    } }, 'Add to Steam');

    // Launch options, wrapper command, update channel, and custom Discord App ID
    let loData = { options: { env: [], flags: [], wrapper: '', update_channel: 'stable', discord_app_id: '' }, catalog: { env: [], flags: [] } };
    try { loData = await get('/api/launch-options'); } catch (_) {}
    const lo = JSON.parse(JSON.stringify(loData.options));
    const cat = loData.catalog || { env: [], flags: [] };
    const catByKey = new Map((cat.env || []).map(x => [x.key, x]));

    const envListId = 'launch-env-catalog';
    const envDatalist = h('datalist', { id: envListId },
      (cat.env || []).map(x => h('option', { value: x.key }, x.desc)));
    const envBox = h('div', { class: 'list' });
    const loStatus = h('p', { role: 'status', class: 'dim' });
    const wrapperInput = h('input', {
      type: 'text', value: lo.wrapper || '', disabled: busy,
      placeholder: 'e.g. gamemoderun mangohud %command%',
      oninput: e => { lo.wrapper = e.target.value; },
    });
    const flagsInput = h('input', {
      type: 'text', value: (lo.flags || []).join(' '), disabled: busy,
      placeholder: 'e.g. -dev',
      oninput: e => { lo.flags = e.target.value.trim() ? e.target.value.trim().split(/\s+/) : []; },
    });
    const channelSelect = h('select', { disabled: busy, onchange: e => { lo.update_channel = e.target.value; } },
      h('option', { value: 'stable', selected: lo.update_channel !== 'nightly' }, 'Stable (tagged releases)'),
      h('option', { value: 'nightly', selected: lo.update_channel === 'nightly' }, 'Nightly (includes pre-releases)'));
    const discordInput = h('input', {
      type: 'text', value: lo.discord_app_id || '', disabled: busy,
      placeholder: `Default (${cat.default_discord_app_id || '1582617832770904104'})`,
      oninput: e => { lo.discord_app_id = e.target.value.trim(); },
    });

    function drawEnvRows() {
      const rowsUi = (lo.env || []).map((row, idx) => {
        const desc = h('div', { class: 'dim' }, (catByKey.get(row.key) || {}).desc || 'Custom environment variable');
        const keyIn = h('input', {
          type: 'text', list: envListId, value: row.key, disabled: busy, placeholder: 'TOTK_...',
          oninput: e => {
            row.key = e.target.value.trim();
            desc.textContent = (catByKey.get(row.key) || {}).desc || 'Custom environment variable';
          },
        });
        const valIn = h('input', {
          type: 'text', value: row.value, disabled: busy, placeholder: 'value',
          oninput: e => { row.value = e.target.value; },
        });
        const toggle = h('input', {
          type: 'checkbox', checked: row.enabled !== false, disabled: busy,
          onchange: e => { row.enabled = e.target.checked; },
        });
        const del = h('button', { disabled: busy, onclick: () => { lo.env.splice(idx, 1); drawEnvRows(); } }, 'Remove');
        return h('div', { class: 'item' },
          h('div', { class: 'what' }, h('div', { class: 'row' }, toggle, keyIn, valIn), desc), del);
      });
      if (!rowsUi.length) rowsUi.push(h('div', { class: 'item' }, h('div', { class: 'dim' }, 'No custom launch environment variables configured.')));
      envBox.replaceChildren(...rowsUi);
    }
    const addEnvBtn = h('button', { disabled: busy, onclick: () => {
      lo.env.push({ key: '', value: '1', enabled: true });
      drawEnvRows();
    } }, 'Add variable');
    const saveLoBtn = h('button', { class: 'primary', disabled: busy, onclick: async () => {
      saveLoBtn.disabled = true;
      try {
        const res = await post('/api/launch-options', lo);
        Object.assign(lo, res.options);
        drawEnvRows();
        loStatus.className = 'ok';
        loStatus.textContent = 'Launch options saved.';
      } catch (e) {
        loStatus.className = 'bad';
        loStatus.textContent = e.message;
      }
      saveLoBtn.disabled = busy;
    } }, 'Save launch options');
    drawEnvRows();

    draw();
    return h('div', null,
      h('h1', null, 'Start settings'),
      h('p', { class: 'dim' }, (v.profile ? `Used by the profile ${v.profile} only. ` : '') + "All other settings are in the game's menu (F1)."),
      h('div', { class: 'row set-bar' }, note, advise, undo, save),
      groups.flatMap(g => [h('h2', null, g.name), h('div', { class: 'list' }, g.rows)]),
      h('h2', null, 'Launch options, wrapper & channels'),
      envDatalist,
      h('div', { class: 'list' },
        h('div', { class: 'item set' }, h('div', { class: 'what' }, h('label', null, 'Wrapper command'),
          h('div', { class: 'dim' }, 'Optional command template (e.g. gamemoderun mangohud %command% or sandbox wrapper).')), wrapperInput),
        h('div', { class: 'item set' }, h('div', { class: 'what' }, h('label', null, 'Launch flags'),
          h('div', { class: 'dim' }, 'Extra command-line flags passed to totk (e.g. -dev). Bypassed by --no-launch-flags.')), flagsInput),
        h('div', { class: 'item set' }, h('div', { class: 'what' }, h('label', null, 'Update channel'),
          h('div', { class: 'dim' }, 'Stable tracks tagged releases; Nightly includes pre-releases.')), channelSelect),
        h('div', { class: 'item set' }, h('div', { class: 'what' }, h('label', null, 'Custom Discord Application ID'),
          h('div', { class: 'dim' }, 'Numeric Discord app ID for Rich Presence. Leave empty for the default.')), discordInput)),
      h('h3', null, 'Environment variables'),
      envBox,
      h('div', { class: 'row set-bar' }, loStatus, addEnvBtn, steamBtn, saveLoBtn),
      h('h2', null, 'If the game does not start'),
      h('div', { class: 'list' },
        h('div', { class: 'item' }, h('div', { class: 'what' }, h('div', null, 'Safe start'),
          h('div', { class: 'dim' }, 'Starts once without mods and with plain picture settings, on a copy of your save. Your save, mods and settings stay as they are; what you play in it is not kept.')), safe),
        h('div', { class: 'item' }, h('div', { class: 'what' }, h('div', null, 'Start without launch flags (--no-launch-flags)'),
          h('div', { class: 'dim' }, 'Starts your current profile while ignoring custom launch env vars, flags, and wrapper commands.')), noFlagsBtn)),
      safeNote);
  },
});

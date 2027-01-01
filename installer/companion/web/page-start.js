// Start settings: the settings of the profile in use that count from the next start, and the safe start.
'use strict';
Companion.page('start', {
  title: 'Start settings', order: 2,
  async render(c) {
    const { get, post, h } = c;
    const [v, launch] = await Promise.all([get('/api/start'), get('/api/launch-options')]);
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

    // Launch options: what the Companion starts the game with (launch_opts.py). One form with a Save of its own, as they
    // belong to the install and not to the profile.
    const launchNote = h('p', { role: 'status', class: 'dim' });
    const field = (id, name, hint, value, example) => {
      const box = h('input', { id: 'launch-' + id, type: 'text', value, disabled: busy, placeholder: example, spellcheck: 'false' });
      return { box, row: h('div', { class: 'item set' }, h('div', { class: 'what' }, h('label', { for: 'launch-' + id }, name),
        h('div', { class: 'dim' }, hint)), box) };
    };
    const flags = field('flags', 'Options for the game', 'Put behind totk on its command line', launch.flags, '-dev');
    const wrapper = field('wrapper', 'Start through another program', "The game's command goes where %command% stands, or at the end",
      launch.wrapper, 'gamemoderun %command%');
    const discord = field('discord', 'Discord application ID', "Shows your own application in Discord. Empty: the game's",
      launch.discord_app_id, '');
    const variables = h('div', { class: 'list' });
    const rowsOfVariables = [];
    function addVariable(row) {
      const on = h('input', { type: 'checkbox', checked: row.enabled, disabled: busy, 'aria-label': 'Use this variable' });
      const key = h('input', { type: 'text', value: row.key, disabled: busy, placeholder: 'NAME', spellcheck: 'false', 'aria-label': 'Name' });
      const value = h('input', { type: 'text', value: row.value, disabled: busy, placeholder: 'value', spellcheck: 'false', 'aria-label': 'Value' });
      const line = { read: () => ({ key: key.value, value: value.value, enabled: on.checked }) };
      const node = h('div', { class: 'item' }, h('div', { class: 'what row' }, on, key, value),
        h('button', { disabled: busy, onclick: () => { rowsOfVariables.splice(rowsOfVariables.indexOf(line), 1); node.remove(); } }, 'Remove'));
      rowsOfVariables.push(line);
      variables.append(node);
      return key;
    }
    launch.env.forEach(addVariable);
    const saveLaunch = h('button', { disabled: busy, onclick: async () => {
      saveLaunch.disabled = true;
      try {
        await post('/api/launch-options', { env: rowsOfVariables.map(r => r.read()), flags: flags.box.value,
          wrapper: wrapper.box.value, discord_app_id: discord.box.value });
        launchNote.className = 'ok'; launchNote.textContent = 'Saved. The next start from here uses them.';
      } catch (e) { launchNote.className = 'bad'; launchNote.textContent = e.message; }
      saveLaunch.disabled = busy;
    } }, 'Save launch options');
    const plain = h('button', { disabled: busy || !v.ready, onclick: async () => {
      plain.disabled = true;
      safeNote.hidden = true;
      try { await post('/api/play/start', { no_launch_flags: true }); location.hash = '#/home'; }
      catch (e) { safeNote.textContent = e.message; safeNote.hidden = false; plain.disabled = false; }
    } }, 'Start without them');
    const steamNote = h('div', { class: 'dim', role: 'status' }, 'Adds it for the account that used Steam last on this PC');
    const toSteam = h('button', { disabled: !v.ready, onclick: async () => {
      toSteam.disabled = true;
      try {
        const r = await post('/api/play/steam', {});
        steamNote.className = 'ok';
        steamNote.textContent = (r.was_there ? 'It is in Steam already, now with this folder.' : 'Added.') + ' Close Steam and start it again to see it.';
      } catch (e) { steamNote.className = 'bad'; steamNote.textContent = e.message; }
      toSteam.disabled = false;
    } }, 'Add to Steam');
    draw();
    return h('div', null,
      h('h1', null, 'Start settings'),
      h('p', { class: 'dim' }, (v.profile ? `Used by the profile ${v.profile} only. ` : '') + "All other settings are in the game's menu (F1)."),
      h('div', { class: 'row set-bar' }, note, advise, undo, save),
      groups.flatMap(g => [h('h2', null, g.name), h('div', { class: 'list' }, g.rows)]),
      h('h2', null, 'Steam'),
      h('div', { class: 'list' }, h('div', { class: 'item' }, h('div', { class: 'what' },
        h('div', null, "Show the game in Steam's library"), steamNote), toSteam)),
      h('details', { open: !!(launch.flags || launch.wrapper || launch.discord_app_id || launch.env.length) },
        h('summary', null, 'Launch options'),
        h('p', { class: 'dim' }, 'Used when the game is started from the Companion, for every profile. A start from Steam or a shortcut goes without them.'),
        h('div', { class: 'list' }, flags.row, wrapper.row, discord.row),
        h('h3', null, 'Environment variables'), variables,
        h('div', { class: 'row' }, h('button', { disabled: busy, onclick: () => addVariable({ key: '', value: '', enabled: true }).focus() }, 'Add a variable'),
          saveLaunch), launchNote),
      h('h2', null, 'If the game does not start'),
      h('div', { class: 'list' }, h('div', { class: 'item' }, h('div', { class: 'what' }, h('div', null, 'Safe start'),
        h('div', { class: 'dim' }, 'Starts once without mods and with plain picture settings, on a copy of your save. Your save, mods and settings stay as they are; what you play in it is not kept.')), safe),
        h('div', { class: 'item' }, h('div', { class: 'what' }, h('div', null, 'Start without launch options'),
          h('div', { class: 'dim' }, 'Starts your profile once without the launch options above.')), plain)),
      safeNote);
  },
});

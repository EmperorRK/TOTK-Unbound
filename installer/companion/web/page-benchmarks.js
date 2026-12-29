// Benchmarks: discover totk-bench-*.txt runs, compare against earlier runs, preview privacy-checked text,
// and submit to GitHub Performance Reports or copy for Discord #performance-reports.
'use strict';
(() => {
  const fmtWhen = iso => {
    if (!iso) return 'Unknown date';
    const d = new Date(iso);
    if (Number.isNaN(d.getTime())) return iso;
    return d.toLocaleString([], { dateStyle: 'medium', timeStyle: 'short' });
  };
  const fmtNum = (v, digits = 1) => (v === null || v === undefined ? '—' : Number(v).toFixed(digits));
  const fmtInt = v => (v === null || v === undefined ? '—' : Math.round(Number(v)).toLocaleString());
  const fmtDelta = (d, unit, digits = 1) => {
    if (!d) return '—';
    const sign = d.delta > 0 ? '+' : '';
    const num = digits > 0 ? Number(d.delta).toFixed(digits) : String(d.delta);
    const pct = d.pct !== null && d.pct !== undefined ? ` (${d.pct > 0 ? '+' : ''}${d.pct.toFixed(1)}%)` : '';
    return `${sign}${num}${unit ? ' ' + unit : ''}${pct}`;
  };
  const deltaClass = d => (!d || d.direction === 'same' ? 'dim' : d.direction === 'better' ? 'ok' : 'bad');

  function runBadges(h, flags) {
    const out = [];
    if (flags.scene_status === 'lookout_landing') {
      out.push(h('span', { class: 'badge ok' }, 'Lookout Landing'));
    } else if (flags.scene_status === 'flight') {
      out.push(h('span', { class: 'badge dim' }, flags.route ? `Flight: ${flags.route}` : 'Benchmark flight'));
    } else if (flags.scene_status === 'other') {
      out.push(h('span', { class: 'badge warn' }, flags.scene || 'Other scene'));
    } else {
      out.push(h('span', { class: 'badge warn' }, 'Location unconfirmed'));
    }
    if (flags.frame_gen_on) out.push(h('span', { class: 'badge warn' }, `Frame Gen: ${flags.frame_gen}`));
    if (flags.shader_warmup) out.push(h('span', { class: 'badge warn' }, 'Shader warm-up'));
    if (!flags.duration_standard) out.push(h('span', { class: 'badge warn' }, 'Nonstandard length'));
    if (flags.standard && flags.scene_status === 'lookout_landing') {
      out.unshift(h('span', { class: 'badge ok' }, 'Standard'));
    }
    return out;
  }

  async function copyText(text, say, label) {
    try {
      await navigator.clipboard.writeText(text);
      say('ok', `${label} copied to clipboard.`);
    } catch (e) {
      say('bad', `Could not copy to clipboard: ${e.message}`);
    }
  }

  Companion.page('benchmarks', {
    title: 'Benchmarks', order: 5,
    async render(c) {
      const { get, post, h } = c;
      const root = h('div', { class: 'wide benchmarks' });
      const msg = h('p', { role: 'status' });
      const say = (cls, text) => msg.replaceChildren(text ? h('span', { class: cls }, text) : '');

      let listing = null;
      let selectedId = null;
      let baselineMode = 'auto';
      let sceneChoice = '';
      let detail = null;
      let detailSeq = 0;

      const listBox = h('div', null);
      const detailBox = h('div', null);

      async function loadList() {
        say('', '');
        const seq = ++detailSeq;
        detailBox.replaceChildren();
        const result = await get('/api/benchmarks');
        if (seq !== detailSeq || c.stale()) return;
        listing = result;
        const runs = listing.runs || [];
        if (!runs.length) {
          selectedId = null;
          detail = null;
          drawList();
          drawDetail();
          return;
        }
        selectedId = runs[0].id;
        baselineMode = 'auto';
        sceneChoice = '';
        drawList();
        await loadDetail();
      }

      async function loadDetail() {
        const seq = ++detailSeq;
        say('', '');
        // Preserve the scroll position while preventing a stale submission during the request.
        detailBox.inert = true;
        try {
          const res = await post('/api/benchmarks/preview', {
            id: selectedId,
            baseline: baselineMode,
            scene: sceneChoice || null,
          });
          if (seq !== detailSeq || c.stale()) return;
          detailBox.inert = false;
          detail = res;
          drawDetail();
        } catch (e) {
          if (seq !== detailSeq || c.stale()) return;
          detailBox.replaceChildren();
          say('bad', 'Could not load benchmark details: ' + e.message);
        }
      }

      function drawList() {
        const runs = (listing && listing.runs) || [];
        const invalid = (listing && listing.invalid) || [];
        if (!listing || !listing.install) {
          listBox.replaceChildren(h('div', { class: 'card' },
            h('p', { class: 'warn' }, 'No game install folder found. Start the companion from the game (F1) or your install shortcut to view totk-bench-*.txt runs.')));
          return;
        }
        if (!runs.length) {
          listBox.replaceChildren(
            h('div', { class: 'card' },
              h('h2', null, 'No benchmark runs found yet'),

              h('ol', { class: 'bench-steps' },
                h('li', null, 'Fast-travel to Lookout Landing and stand on the central stone plaza facing north toward Hyrule Castle.'),
                h('li', null, 'Wait 30 seconds after loading so shaders finish warming up.'),
                h('li', null, 'Press Ctrl+F11 and stay still for 60 seconds.'),
                h('li', null, 'Choose Refresh to see the new report saved beside totk.exe.'))),
            invalid.length ? drawInvalid(invalid) : '');
          return;
        }

        const rows = runs.map(r => {
          const m = r.metrics;
          const f = r.fields;
          const active = r.id === selectedId;
          const shown = r.flags.frame_gen_on && m.shown_fps !== null
            ? h('div', { class: 'dim' }, fmtNum(m.shown_fps) + ' shown') : null;
          const vramText = m.peak_vram_mb !== null ? `${fmtInt(m.peak_vram_mb)} MB` : '—';
          return h('tr', {
            class: active ? 'bench-row active' : 'bench-row',
            tabindex: 0, 'aria-selected': active,
            onclick: event => {
              if (selectedId === r.id) return;
              selectedId = r.id;
              baselineMode = 'auto';
              sceneChoice = '';
              for (const row of listBox.querySelectorAll('.bench-row')) {
                const selected = row === event.currentTarget;
                row.classList.toggle('active', selected);
                row.setAttribute('aria-selected', selected);
              }
              loadDetail();
            },
            onkeydown: e => {
              if (e.key === 'Enter' || e.key === ' ') {
                e.preventDefault();
                e.currentTarget.click();
              }
            },
          },
          h('td', { title: r.id }, r.timestamp_utc ? fmtWhen(r.timestamp_utc) : r.id),
          h('td', null, `${r.build_label} / ${r.game_version}`),
          h('td', null, h('div', null, f.output_resolution), h('div', { class: 'dim' }, `${f.preset} (${f.render_scale})`)),
          h('td', { class: 'num-cell' }, h('b', null, fmtNum(m.avg_fps)), shown),
          h('td', { class: 'num-cell' }, `${fmtNum(m.low_1_fps)} / ${fmtNum(m.low_01_fps)}`),
          h('td', { class: 'num-cell' }, fmtInt(m.spikes)),
          h('td', { class: 'num-cell' }, vramText),
          h('td', null, h('div', { class: 'badges' }, runBadges(h, r.flags))));
        });

        listBox.replaceChildren(
          h('div', { class: 'scroll card bench-table-wrap' },
            h('table', { class: 'bench-table' },
              h('thead', null, h('tr', null,
                h('th', null, 'Recorded'),
                h('th', null, 'Build / Game'),
                h('th', null, 'Resolution & Preset'),
                h('th', { class: 'num-cell' }, 'Avg FPS'),
                h('th', { class: 'num-cell' }, '1% / 0.1% low'),
                h('th', { class: 'num-cell' }, 'Spikes'),
                h('th', { class: 'num-cell' }, 'Peak VRAM'),
                h('th', null, 'Status'))),
              h('tbody', null, rows))),
          invalid.length ? drawInvalid(invalid) : '');
      }

      function drawInvalid(invalid) {
        return h('details', { class: 'card' },
          h('summary', { class: 'warn' }, `${invalid.length} unreadable or incomplete totk-bench-*.txt file(s) skipped`),
          h('ul', { class: 'bench-steps' }, invalid.map(x => h('li', null, h('span', { class: 'mono' }, x.id), ': ', (x.errors || []).join('; ')))));
      }

      function drawHistogram(run, comp) {
        const hist = run.histogram || [];
        if (!hist.length) return null;
        const baseHist = (comp && comp.baseline_histogram) || [];
        const baseMap = Object.fromEntries(baseHist.map(b => [b.bucket, b]));
        const maxPct = Math.max(1, ...hist.map(b => b.pct), ...baseHist.map(b => b.pct));
        return h('div', { class: 'bench-hist' },
          h('h4', null, 'Frame-time distribution (ms)'),
          h('div', { class: 'bench-hist-rows' }, hist.map(b => {
            const base = baseMap[b.bucket];
            const barW = Math.min(100, (b.pct / maxPct) * 100).toFixed(1);
            const baseW = base ? Math.min(100, (base.pct / maxPct) * 100).toFixed(1) : null;
            return h('div', { class: 'bench-hist-row', style: 'display:grid;grid-template-columns:5.5em 1fr 7em;gap:0.6em;align-items:center;margin:0.25em 0;' },
              h('span', { class: 'mono dim' }, b.bucket),
              h('div', { style: 'background:rgba(128,128,128,0.18);border-radius:3px;height:12px;position:relative;overflow:hidden;' },
                baseW !== null ? h('div', { style: `position:absolute;top:0;left:0;height:50%;width:${baseW}%;background:rgba(160,160,180,0.65);`, title: `Baseline: ${base.pct}%` }) : null,
                h('div', { style: `position:absolute;bottom:0;left:0;height:${baseW !== null ? '50%' : '100%'};width:${barW}%;background:var(--accent,#4ea1ff);`, title: `Selected: ${b.pct}%` })),
              h('span', { class: 'num-cell dim' }, `${b.pct.toFixed(1)}% (${fmtInt(b.count)})`));
          })));
      }

      function drawRunOverview(run, comp) {
        const m = run.metrics;
        const f = run.fields;
        const fl = run.flags;

        const vramSub = m.vram_total_mb !== null
          ? `of ${fmtInt(m.vram_total_mb)} MB (${m.vram_source})`
          : (m.vram_source || 'unavailable');
        const fpsSub = fl.frame_gen_on && m.shown_fps !== null
          ? `${fmtNum(m.shown_fps)} shown (FG ${fl.frame_gen})`
          : (m.game_frames !== null ? `${fmtInt(m.game_frames)} game frames` : '');

        const tiles = [
          ['Avg FPS', fmtNum(m.avg_fps), fpsSub],
          ['1% Low', fmtNum(m.low_1_fps), 'FPS'],
          ['0.1% Low', fmtNum(m.low_01_fps), 'FPS'],
          ['Spikes', fmtInt(m.spikes), `≥ ${fmtNum(m.spike_threshold_ms)} ms`],
          ['Peak VRAM', m.peak_vram_mb !== null ? `${fmtInt(m.peak_vram_mb)} MB` : '—', vramSub],
          ['Frame Time', m.avg_frame_ms !== null ? `${fmtNum(m.avg_frame_ms, 2)} ms` : '—',
            `max ${fmtNum(m.max_frame_ms, 2)} ms · ${fmtNum(m.duration_s)} s`],
        ].map(([label, val, sub]) => h('div', { class: 'stat-tile' },
          h('div', { class: 'dim stat-label' }, label),
          h('div', { class: 'stat-val' }, val),
          h('div', { class: 'dim stat-sub' }, sub)));

        const fgLine = fl.frame_gen_on
          ? h('div', { class: 'bench-flag warn' }, h('b', null, `Frame generation: ON (${fl.frame_gen})`),
            ` — Avg FPS counts game frames. Shown FPS includes generated frames.`)
          : h('div', { class: 'bench-flag ok' }, h('b', null, 'Frame generation: OFF'), ' — native game frames only.');

        const wuLine = fl.shader_warmup
          ? h('div', { class: 'bench-flag warn' }, h('b', null, 'Shader warm-up: ACTIVE'),
            ` — ${fmtInt(m.shaders_translated)} shader(s) translated (${fmtNum(m.shader_wait_ms)} ms stall). Wait 30 s and re-run for a clean standard result.`)
          : h('div', { class: 'bench-flag ok' }, h('b', null, 'Shader warm-up: Clean'), ' — the recorder did not flag shader warm-up.');

        let locLine;
        if (fl.scene_status === 'lookout_landing') {
          locLine = h('div', { class: 'bench-flag ok' }, h('b', null, 'Location: Lookout Landing'), ' — check that you faced north toward Hyrule Castle.');
        } else if (fl.scene_status === 'flight') {
          locLine = h('div', { class: 'bench-flag dim' }, h('b', null, `Location: Benchmark flight (${fl.route || fl.scene})`), ' — fixed camera flight (separate from the standing plaza spot).');
        } else if (fl.scene_status === 'other') {
          locLine = h('div', { class: 'bench-flag warn' }, h('b', null, `Location: ${fl.scene || 'Other scene'}`), ' — outside the standard standing spot.');
        } else {
          locLine = h('div', { class: 'bench-flag warn' }, h('b', null, 'Location: Unconfirmed'), ' — choose the location in the preview before sharing.');
        }

        const settingsRows = [
          ['GPU', f.gpu],
          ['Driver', f.driver],
          ['CPU', f.cpu],
          ['RAM / OS', [f.ram_gb && f.ram_gb !== 'unavailable' ? `${f.ram_gb} GB` : null, f.os].filter(Boolean).join(' · ')],
          ['Build / Game', `${run.build_label} · Game ${run.game_version}`],
          ['Resolution / Scale', `${f.output_resolution} · Render scale ${f.render_scale}`],
          ['Preset / Upscaler', `${f.preset} · Upscaler: ${f.upscaler || 'off'}`],
          ['FPS cap / VSync', `${f.fps_cap || 'unavailable'} · VSync: ${f.vsync || 'unavailable'}`],
          ['Mods / ZGW', `${f.mods || 'none'} (ZGW: ${f.zgw || 'no'})`],
        ].filter(([, v]) => v);

        return h('div', { class: 'card' },
          h('div', { class: 'head bench-head' },
            h('div', null,
              h('h2', null, `${f.gpu} · ${f.output_resolution}`),
              h('div', { class: 'dim' }, `${fmtWhen(run.timestamp_utc)} · ${run.id}`)),
            h('button', { onclick: () => detailBox.querySelector('.bench-share').focus() }, 'Review and share')),
          comp && comp.deltas.avg_fps ? h('p', null,
            h('b', { class: deltaClass(comp.deltas.avg_fps) }, fmtDelta(comp.deltas.avg_fps, 'FPS')),
            ' vs. ', fmtWhen(comp.baseline_timestamp_utc), ' · ', comp.match_reason) : null,
          h('div', { class: 'stat-grid' }, tiles),
          drawHistogram(run, comp),
          h('div', { class: 'bench-flags' }, fgLine, wuLine, locLine),
          h('details', { class: 'bench-specs' },
            h('summary', null, 'Hardware & settings'),
            h('div', { class: 'grid2 bench-spec-grid' },
              settingsRows.flatMap(([k, v]) => [h('span', { class: 'dim' }, k), h('span', null, v)]))));
      }

      function drawComparison(run, comp) {
        const others = ((listing && listing.runs) || []).filter(r => r.id !== run.id);
        const sel = h('select', {
          'aria-label': 'Baseline run to compare against',
          onchange: e => {
            baselineMode = e.target.value;
            loadDetail();
          },
        },
        h('option', { value: 'auto', selected: baselineMode === 'auto' }, 'Automatic (same hardware, prefer same build)'),
        h('option', { value: 'none', selected: baselineMode === 'none' }, 'No comparison'),
        ...others.map(r => h('option', {
          value: r.id,
          selected: baselineMode === r.id,
        }, `${fmtWhen(r.timestamp_utc)} · ${r.build_label} · ${r.fields.output_resolution} · ${fmtNum(r.metrics.avg_fps)} FPS`)));

        if (!others.length) {
          return h('div', { class: 'card' },
            h('h2', null, 'Compare with previous runs'),
            h('p', { class: 'dim' }, 'Record a second benchmark after changing a setting or updating the build to see whether it improved FPS, 1% / 0.1% lows, spikes, or VRAM.'));
        }
        if (!comp) {
          return h('div', { class: 'card' },
            h('div', { class: 'head bench-head' }, h('h2', null, 'Compare with previous runs'), sel),
            h('p', { class: 'dim' }, baselineMode === 'none'
              ? 'Comparison hidden. Pick a baseline run above to compare.'
              : 'No earlier run matches this hardware and scene. Choose a run above to compare manually.'));
        }

        const d = comp.deltas;
        const rows = [
          ['Avg FPS (game)', d.avg_fps, 'FPS', 1],
          (run.flags.frame_gen_on || (d.shown_fps && d.shown_fps.baseline !== d.avg_fps?.baseline))
            ? ['Shown FPS (incl. FG)', d.shown_fps, 'FPS', 1] : null,
          ['1% low', d.low_1_fps, 'FPS', 1],
          ['0.1% low', d.low_01_fps, 'FPS', 1],
          ['Avg frame time', d.avg_frame_ms, 'ms', 2],
          ['Max frame time', d.max_frame_ms, 'ms', 2],
          ['Spikes', d.spikes, '', 0],
          ['Peak VRAM', d.peak_vram_mb, 'MB', 0],
        ].filter(x => x && x[1]);

        return h('div', { class: 'card' },
          h('div', { class: 'head bench-head' },
            h('div', null,
              h('h2', null, 'Compare runs'),
              h('div', { class: 'dim' }, `${comp.match_reason}: ${fmtWhen(comp.baseline_timestamp_utc)} (${comp.baseline_build_label} / ${comp.baseline_game_version})`)),
            sel),
          comp.caveats && comp.caveats.length
            ? h('div', { class: 'bench-caveats' }, comp.caveats.map(t => h('div', { class: 'warn' }, 'Note: ' + t)))
            : null,
          h('div', { class: 'scroll' },
            h('table', null,
              h('thead', null, h('tr', null,
                h('th', null, 'Metric'),
                h('th', { class: 'num-cell' }, 'Baseline'),
                h('th', { class: 'num-cell' }, 'Selected'),
                h('th', { class: 'num-cell' }, 'Difference'))),
              h('tbody', null, rows.map(([label, item, unit, digits]) => h('tr', null,
                h('td', null, label),
                h('td', { class: 'num-cell dim' }, `${digits > 0 ? fmtNum(item.baseline, digits) : fmtInt(item.baseline)}${unit ? ' ' + unit : ''}`),
                h('td', { class: 'num-cell' }, h('b', null, `${digits > 0 ? fmtNum(item.current, digits) : fmtInt(item.current)}${unit ? ' ' + unit : ''}`)),
                h('td', { class: `num-cell ${deltaClass(item)}` }, fmtDelta(item, unit, digits))))))),
          h('h4', null, 'What changed between these runs'),
          comp.changes && comp.changes.length
            ? h('ul', { class: 'bench-diff-list' }, comp.changes.map(ch =>
                h('li', null, h('b', null, ch.label + ': '), h('span', { class: 'dim' }, ch.before), ' → ', h('span', null, ch.after))))
            : h('p', { class: 'dim' }, 'No differences in the recorded settings.'));
      }

      function drawShare(run, share) {
        const card = h('div', { class: 'card bench-share', tabindex: -1 },
          h('h2', null, 'Review and share'),
          h('p', null, 'Only the title, location and report below go to GitHub when you open the form. You publish it there. Copying for Discord stays on this device.'));
        if (run.flags.scene_status !== 'flight') {
          const choice = sceneChoice || run.flags.scene_status;
          card.append(h('label', { class: 'row' }, 'Benchmark location',
            h('select', { onchange: e => {
              sceneChoice = e.target.value;
              loadDetail();
            } },
            share.needs_scene_confirmation ? h('option', { value: '', disabled: true, selected: true }, 'Choose a location…') : null,
            h('option', { value: 'lookout_landing', selected: choice === 'lookout_landing' }, 'Lookout Landing (standard 60 s standing spot)'),
            h('option', { value: 'other', selected: choice === 'other' }, 'Other scene (nonstandard)'))));
        }
        if (share.error || share.needs_scene_confirmation) {
          card.append(h('p', { class: 'warn' }, share.error ||
            'Location unconfirmed. Choose Lookout Landing only if you stood on the central plaza facing the castle.'));
          return card;
        }
        const feedback = h('span', { role: 'status' });
        const copied = (cls, text) => feedback.replaceChildren(h('span', { class: cls }, text));
        card.append(
          h('p', { class: 'dim' }, 'Privacy check passed for recognized fields. Before sharing, confirm that the text contains no usernames, paths or hardware serials.'),
          h('div', { class: 'row' }, 'Title', h('code', null, share.title),
            h('button', { class: 'small', onclick: () => copyText(share.title, copied, 'Title') }, 'Copy title')),
          h('p', null, 'GitHub location · ', share.scene),
          h('h4', null, 'Exact report for GitHub and Discord'),
          h('pre', { class: 'bench-preview' }, share.text),
          h('div', { class: 'row bench-actions' },
            h('a', { class: 'btn primary', href: share.github_url, target: '_blank', rel: 'noopener noreferrer' }, 'Open pre-filled GitHub form'),
            h('button', { onclick: () => copyText(share.text, copied, 'Report') }, 'Copy for Discord'),
            feedback),
          h('p', null, 'In ', h('a', { href: share.discord_url, target: '_blank', rel: 'noopener noreferrer' }, '#performance-reports'),
            ', use the title above and add the ',
            h('b', null, share.tag), ' tag. Paste the report in one message. For the same hardware and spot, reply to your existing post.'));
        return card;
      }

      function drawDetail() {
        if (!detail || !detail.run) {
          detailBox.replaceChildren();
          return;
        }
        detailBox.replaceChildren(
          drawRunOverview(detail.run, detail.comparison),
          drawComparison(detail.run, detail.comparison),
          drawShare(detail.run, detail.share));
      }

      const refreshBtn = h('button', { onclick: () => loadList().catch(e => say('bad', e.message)) }, 'Refresh');
      root.replaceChildren(
        h('div', { class: 'head bench-top' },
          h('div', null,
            h('h1', null, 'Benchmarks'),
            h('p', { class: 'dim' }, 'Select a run to compare settings or share your results. Press Ctrl+F11 in game to record a new run.')),
          refreshBtn),
        msg,
        listBox,
        detailBox);

      await loadList();
      return root;
    },
  });
})();

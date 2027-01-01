// Co-op Mod Synchronization & Isolated Co-op Mod Profiles.
// Exposes window.CoopSync so both the Companion's own pages (Play, Servers) and the co-op Join / Host
// flows can run compatibility checks, request explicit download/profile approval, switch to an isolated
// co-op profile with exact matching load order, and restore the single-player profile when leaving co-op.
'use strict';
window.CoopSync = (() => {
  const status = c => c.get('/api/coop/sync/status');

  const exportManifest = (c, opts) => {
    const o = opts || {};
    const q = new URLSearchParams();
    if (o.id) q.set('id', o.id);
    if (o.room) q.set('room', o.room);
    const qs = q.toString();
    return c.get('/api/coop/sync/manifest' + (qs ? '?' + qs : ''));
  };

  const check = (c, manifest, opts) => {
    const o = opts || {};
    return c.post('/api/coop/sync/check', {
      manifest,
      room_id: o.roomId || o.room_id || '',
      room_name: o.roomName || o.room_name || '',
      keep_textures: o.keepTextures !== false,
    });
  };

  const apply = (c, payload) => c.post('/api/coop/sync/apply', payload || {});

  async function restore(c, opts) {
    const o = opts || {};
    const res = await c.post('/api/coop/sync/restore', {
      remove_coop_profile: Boolean(o.removeCoopProfile || o.remove_coop_profile),
    });
    if (typeof Companion !== 'undefined' && Companion.refreshStatus) Companion.refreshStatus();
    return res;
  }

  function downloadManifestFile(c, manifest, filename) {
    const safe = (filename || manifest.name || 'coop-mods').replace(/[<>:"/\\|?*]/g, ' ').trim() || 'coop-mods';
    const url = URL.createObjectURL(new Blob([JSON.stringify(manifest, null, 2)], { type: 'application/json' }));
    c.h('a', { href: url, download: safe + '.totkmods' }).click();
    setTimeout(() => URL.revokeObjectURL(url), 10000);
  }

  const VER_CLS = {
    match: 'ok',
    not_used: 'ok',
    disabled_for_coop: 'ok',
    unknown: 'dim',
    mismatch: 'bad',
    missing: 'bad',
  };

  const VER_LABEL = {
    match: 'Match',
    not_used: 'Not used',
    disabled_for_coop: 'Off in co-op',
    unknown: 'Unspecified',
    mismatch: 'Mismatch',
    missing: 'Missing',
  };

  // Compact banner shown when an isolated co-op profile is active, offering one-click restore to single-player.
  function banner(c, opts) {
    const { h } = c;
    const o = opts || {};
    const wrap = h('div', { class: 'coop-banner-wrap', hidden: true });
    let working = false;

    function draw(st) {
      if (!st || !st.in_coop_profile) {
        wrap.hidden = true;
        wrap.replaceChildren();
        return;
      }
      wrap.hidden = false;
      const busy = working || st.running || st.building || st.override;
      const note = h('span', { class: 'bad', hidden: true });
      const btn = h('button', {
        class: 'primary small',
        disabled: busy,
        onclick: async () => {
          working = true;
          btn.disabled = true;
          note.hidden = true;
          try {
            const res = await restore(c);
            working = false;
            wrap.hidden = true;
            wrap.replaceChildren();
            if (o.onRestored) o.onRestored(res);
          } catch (e) {
            note.textContent = e.message;
            note.hidden = false;
            working = false;
            btn.disabled = false;
          }
        },
      }, `Leave co-op & restore ${st.previous_profile_name}`);

      wrap.replaceChildren(
        h('div', { class: 'card coop-banner' },
          h('div', { class: 'what' },
            h('div', null, h('b', null, `Isolated co-op profile active: ${st.coop_profile_name}`)),
            h('div', { class: 'dim' },
              (st.room_name ? `Room: ${st.room_name} · ` : '') +
              `Your single-player profile (${st.previous_profile_name}) and load order are preserved.` +
              (st.running ? ' Close the game to switch back.' : ''))),
          h('div', { class: 'row' }, btn),
          note));
    }

    if (o.status) {
      draw(o.status);
    } else if (!o.defer) {
      status(c).then(draw, () => {});
    }
    wrap.refresh = () => status(c).then(draw, () => {});
    return wrap;
  }

  // Interactive Compatibility & Mod-Sync panel.
  // opts: { manifest?, roomId?, roomName?, onReady?(result), onCancel?(), onRestored?(res), busy?() }
  function panel(c, opts) {
    const { h, post } = c;
    const o = opts || {};
    const box = h('div', { class: 'card sync-panel' });
    const alertBox = h('p', { class: 'bad', role: 'alert', hidden: true });
    const okBox = h('p', { class: 'ok', role: 'status', hidden: true });
    const progressLine = h('span', { class: 'dim', role: 'status' });

    let manifest = o.manifest ? structuredClone(o.manifest) : null;
    const roomId = o.roomId || o.room_id || '';
    const roomName = o.roomName || o.room_name || '';
    let report = null;
    let working = false;
    let keepTextures = o.keepTextures !== false;
    let copySaves = false;
    let approveDownloads = false;
    let lastFailed = [];
    let lastDownloaded = [];

    const isBusy = () => working || Boolean(o.busy && o.busy()) || Boolean(report && (report.running || report.building));

    async function run(work) {
      if (working) return;
      working = true;
      alertBox.hidden = true;
      okBox.hidden = true;
      draw();
      try {
        await work();
      } catch (e) {
        alertBox.textContent = e.message;
        alertBox.hidden = false;
      }
      working = false;
      draw();
    }

    async function refreshCheck() {
      if (!manifest) throw new Error('Choose a valid mod list.');
      approveDownloads = false;
      report = null;
      report = await check(c, manifest, { roomId, roomName, keepTextures });
    }

    const fileInput = h('input', {
      type: 'file',
      accept: '.totkmods,.json',
      'aria-label': 'Host mod list (.totkmods)',
      onchange: () => run(async () => {
        const file = fileInput.files[0];
        if (!file) return;
        report = null;
        manifest = null;
        copySaves = false;
        if (file.size > 900000) throw new Error('This file is too big to be a mod list.');
        try {
          manifest = JSON.parse(await file.text());
          if (o.expectedHash) manifest.coop_mods_hash = o.expectedHash;
        } catch (e) {
          throw new Error('This file is not a valid .totkmods manifest.');
        }
        lastFailed = [];
        lastDownloaded = [];
        approveDownloads = false;
        await refreshCheck();
      }),
    });

    function versionCard(title, v) {
      const cls = VER_CLS[v.status] || 'dim';
      const detail = v.host && v.local && v.host !== v.local
        ? `Host: ${v.host} · You: ${v.local}`
        : (v.local || v.host || 'None');
      return h('div', { class: 'sync-tile' },
        h('div', { class: 'sync-tile-head' },
          h('span', { class: 'dim' }, title),
          h('span', { class: 'sync-badge ' + cls }, VER_LABEL[v.status] || v.status)),
        h('div', { class: 'sync-tile-val' }, detail),
        h('div', { class: 'dim sync-tile-msg' }, v.message));
    }

    function modRow(m) {
      let statusCls = 'ok';
      let statusText = 'Matches host';
      if (m.optional) {
        statusCls = 'dim';
        statusText = 'Optional texture pack';
      } else if (m.state === 'match') {
        if (!m.currently_enabled) {
          statusText = 'Installed (will be turned on in co-op profile)';
        } else if (m.order_changed) {
          statusCls = 'warn';
          statusText = 'Installed · Load order will be adjusted';
        }
      } else if (m.resolution === 'download') {
        statusCls = 'warn';
        statusText = 'Missing · Available on GameBanana (auto-download after approval)';
      } else {
        statusCls = 'bad';
        statusText = m.state === 'version_mismatch'
          ? 'Version mismatch · Manual update required'
          : 'Missing · Manual installation required';
      }

      const tags = [];
      if (m.zgw) tags.push(h('span', { class: 'sync-tag' }, 'ZGW'));
      if (m.textures_only) tags.push(h('span', { class: 'sync-tag' }, 'Texture-only'));
      if (m.options_changed) tags.push(h('span', { class: 'sync-tag warn' }, 'Options differ'));
      if (m.no_code_changed) tags.push(h('span', { class: 'sync-tag warn' }, 'No-code differs'));

      return h('div', { class: 'item' },
        h('div', { class: 'what' },
          h('div', { class: 'row' }, h('b', null, m.name), ...tags),
          h('div', { class: statusCls }, statusText),
          (m.version || m.local_version) && h('div', { class: 'dim' },
            'Host ' + (m.version || 'unknown') + ' / You ' + (m.local_version || (m.have ? 'unknown' : 'missing')))),
        m.url && m.state !== 'match'
          ? h('button', { class: 'small', onclick: () => post('/api/open-url', { url: m.url }) }, 'GameBanana page')
          : null);
    }

    async function doSync() {
      const plan = report.approval_plan;
      const hasDl = plan.downloads.length > 0;
      if (hasDl && !approveDownloads) return;
      progressLine.textContent = hasDl ? 'Downloading approved mods…' : 'Preparing isolated co-op profile…';
      draw();
      const resp = await apply(c, {
        manifest,
        approved: true,
        download_approved: Boolean(hasDl && approveDownloads),
        download_names: plan.downloads.map(d => d.name),
        room_id: roomId,
        room_name: roomName,
        copy_saves: copySaves,
        keep_textures: keepTextures,
      });
      let res = resp;
      if (resp.job) {
        res = await Companion.job(resp.job, progressLine);
      }
      lastDownloaded = res.downloaded || [];
      lastFailed = res.failed_downloads || [];
      if (res.diff) report = res.diff;
      else await refreshCheck();

      approveDownloads = false;
      if (res.ok && res.diff.ready_now && res.coop_session.in_coop_profile) {
        if (typeof Companion !== 'undefined' && Companion.refreshStatus) Companion.refreshStatus();
        okBox.textContent = `Switched to isolated co-op profile "${res.coop_session.coop_profile_name}". ` +
          `Your single-player profile (${res.coop_session.previous_profile_name}) is preserved.`;
        okBox.hidden = false;
        if (o.onReady) o.onReady(res);
      } else if (res.needs_manual) {
        alertBox.textContent = 'Some required mods still need manual installation before switching to the co-op profile.';
        alertBox.hidden = false;
      }
    }

    function approvalSection() {
      const plan = report.approval_plan;
      const dls = plan.downloads || [];
      const busy = isBusy() || report.override;

      const items = [];
      if (dls.length) {
        items.push(h('div', { class: 'sync-sub' },
          h('h4', null, `Review GameBanana downloads (${dls.length})`),
          h('div', { class: 'list' }, dls.map(d =>
            h('div', { class: 'item' },
              h('div', { class: 'what' },
                h('b', null, d.name),
                h('div', { class: 'dim' }, 'GameBanana mod ' + d.source.mod + ', file ' + d.source.file)),
              d.url ? h('button', { class: 'small', onclick: () => post('/api/open-url', { url: d.url }) }, 'View') : null))),
          h('label', { class: 'row' },
            h('input', {
              type: 'checkbox',
              checked: approveDownloads,
              disabled: working,
              onchange: e => { approveDownloads = e.target.checked; draw(); },
            }),
            h('span', null, `I approve downloading ${dls.length} mod${dls.length === 1 ? '' : 's'} from GameBanana (kept off in my single-player profile)`))));
      }

      const profileSummary = [];
      if (plan.enable.length) profileSummary.push(`Enable ${plan.enable.length} co-op mod${plan.enable.length === 1 ? '' : 's'}`);
      if (plan.disable.length) profileSummary.push(`Disable ${plan.disable.length} single-player mod${plan.disable.length === 1 ? '' : 's'} in co-op only`);
      if (plan.reorder) profileSummary.push('Arrange exact matching load order');
      if (plan.keep_textures.length) profileSummary.push(`Keep ${plan.keep_textures.length} local texture pack${plan.keep_textures.length === 1 ? '' : 's'}`);
      if (!profileSummary.length) profileSummary.push('Mod list and load order already match');

      const actionLabel = dls.length
        ? (plan.manual_required.length ? 'Download available mods' : 'Download and switch to co-op')
        : (plan.profile_action === 'already_active'
          ? 'Update co-op profile load order'
          : `Switch to isolated co-op profile (${plan.target_profile_name})`);

      const canSubmit = !busy && report.compatible && (dls.length ? approveDownloads : report.can_auto_sync);

      return h('div', { class: 'sync-approval' },
        h('h3', null, 'Isolated co-op profile & approval'),
        h('p', { class: 'dim' },
          `Use ${plan.target_profile_name} for this room. Leave co-op to return to ${plan.previous_profile_name} with your original mods and load order.`),
        h('p', null, profileSummary.join(' · ') + '.'),
        items,
        h('div', { class: 'row', style: 'margin-top:10px' },
          h('label', { class: 'row' },
            h('input', {
              type: 'checkbox',
              checked: keepTextures,
              disabled: working,
              onchange: e => { keepTextures = e.target.checked; run(refreshCheck); },
            }),
            h('span', null, 'Keep my local texture-only mods enabled')),
          plan.profile_action === 'create_and_switch' ? h('label', { class: 'row' },
            h('input', {
              type: 'checkbox',
              checked: copySaves,
              disabled: working,
              onchange: e => { copySaves = e.target.checked; },
            }),
            h('span', null, 'Copy saves from current profile')) : null),
        working ? h('p', null, progressLine) : null,
        h('div', { class: 'row', style: 'margin-top:12px' },
          h('button', { class: 'primary', disabled: !canSubmit, onclick: () => run(doSync) }, actionLabel),
          h('button', { disabled: working, onclick: () => run(refreshCheck) }, 'Check again'),
          o.onCancel ? h('button', { class: 'plain', disabled: working, onclick: () => o.onCancel() }, 'Cancel') : null));
    }

    function draw() {
      fileInput.disabled = working;
      const kids = [
        h('div', { class: 'row', style: 'justify-content:space-between' },
          h('h2', { style: 'margin:0' }, roomName ? `Co-op compatibility · ${roomName}` : 'Co-op compatibility & mod sync'),
          o.onCancel ? h('button', { class: 'plain small', disabled: working, onclick: () => o.onCancel() }, 'Close') : null),
      ];

      if (o.notice) kids.push(h('p', { class: 'warn' }, o.notice));
      if (!o.manifest) {
        kids.push(
          h('p', { class: 'dim' }, 'Load a host\'s .totkmods or co-op manifest to check version compatibility, download approved mods, and switch to an isolated co-op profile.'),
          h('div', { class: 'row' }, fileInput));
      }

      if (o.onSkip && (!manifest || o.manifest)) {
        kids.push(h('button', { disabled: working, onclick: o.onSkip }, manifest ? 'Join with my current mods' : 'Join without a mod list'));
      }
      kids.push(alertBox, okBox);

      if (working && !report) {
        kids.push(h('p', { class: 'dim' }, 'Checking host mod list against your install…'));
      }

      if (report) {
        if (report.mods.some(m => !m.fingerprint && !m.optional)) {
          kids.push(h('p', { class: 'warn' },
            'This invite lists names only for some mods. Load the full co-op list to verify files and download missing mods.'));
        }
        if (report.running) {
          kids.push(h('p', { class: 'warn' }, 'The game is running. Close the game before installing mods or switching profiles.'));
        }
        if (report.building) kids.push(h('p', { class: 'warn' }, 'Wait for setup to finish before syncing.'));
        if (report.override) {
          kids.push(h('p', { class: 'warn' }, 'TOTK_PROFILE_DIR is set in the environment, so profiles cannot be switched automatically.'));
        }
        if (report.blocking_reasons && report.blocking_reasons.length) {
          kids.push(h('p', { class: 'bad' }, report.blocking_reasons.join(' ')));
        }

        // 1. Version compatibility tiles
        kids.push(
          h('h3', { style: 'margin-top:16px' }, 'Version compatibility'),
          h('div', { class: 'sync-grid' },
            versionCard('Game version', report.versions.game),
            versionCard('TOTK: Unbound', report.versions.unbound),
            versionCard('ZGW', report.versions.zgw)));

        // Co-op hash status
        const ch = report.coop_hash;
        kids.push(h('p', { class: 'dim' },
          `Co-op mod hash: host `, h('code', null, ch.host),
          ` · yours `, h('code', null, ch.current),
          ch.matches_now
            ? h('span', { class: 'ok' }, ' (matches now)')
            : ch.matches_after_sync
              ? h('span', { class: 'ok' }, ' (will match after sync)')
              : h('span', { class: 'warn' }, ` (projected: ${ch.projected})`)));

        // 2. Manual-only required mods guidance
        const manuals = report.approval_plan.manual_required || [];
        if (manuals.length) {
          kids.push(
            h('div', { class: 'sync-manual' },
              h('h3', { class: 'warn' }, `Manual installation required (${manuals.length})`),
              h('p', { class: 'dim' }, 'These mods cannot be downloaded automatically. Install or update them yourself, then click Check again.'),
              h('div', { class: 'list' }, manuals.map(m =>
                h('div', { class: 'item' },
                  h('div', { class: 'what' },
                    h('div', null, h('b', null, m.name), m.zgw ? h('span', { class: 'sync-tag', style: 'margin-left:6px' }, 'ZGW') : null),
                    h('div', { class: 'dim' }, m.guidance))))),
              h('div', { class: 'row' },
                h('button', { class: 'small', onclick: () => post('/api/mods/open-folder') }, 'Open mods folder'),
                h('a', { class: 'btn small', href: '#/mods', onclick: () => {
                  if (o.onCancel && !working) o.onCancel();
                } }, 'Go to Mods page'))));
        }

        // Download feedback if any failed
        if (lastFailed.length) {
          kids.push(h('div', { class: 'sync-manual' },
            h('h4', { class: 'bad' }, 'Some downloads could not be installed automatically'),
            h('div', { class: 'list' }, lastFailed.map(f =>
              h('div', { class: 'item' },
                h('div', { class: 'what' }, h('b', null, f.name), h('div', { class: 'dim' }, f.error)),
                f.url ? h('button', { class: 'small', onclick: () => post('/api/open-url', { url: f.url }) }, 'Open page') : null)))));
        }
        if (lastDownloaded.length) {
          kids.push(h('p', { class: 'ok' },
            `Downloaded: ${lastDownloaded.map(d => d.name).join(', ')} (kept off in your single-player profile).`));
        }

        // 3. Mod-diff list
        kids.push(h('h3', { style: 'margin-top:16px' },
          report.mods.length ? `Host mods (${report.mods.length})` : 'Host mods (Vanilla — 0 mods)'));
        if (report.mods.length) {
          kids.push(h('div', { class: 'list' }, report.mods.map(modRow)));
        } else {
          kids.push(h('p', { class: 'dim' }, 'The host has no gameplay mods enabled. The isolated co-op profile will turn off your non-texture single-player mods while leaving single-player untouched.'));
        }

        // 4. Load-order & extra mods diff
        const ord = report.order;
        const notes = [];
        if (ord.extra_enabled.length) {
          notes.push(`Turned off in co-op only: ${ord.extra_enabled.join(', ')}.`);
        }
        if (!ord.matches && ord.target_order.length) {
          notes.push(`Load order will be arranged to match the host (${ord.target_order.join(' → ')}).`);
        }
        if (ord.local_texture_mods.length) {
          notes.push(`Your texture-only mods (allowed to differ in co-op): ${ord.local_texture_mods.join(', ')}.`);
        }
        if (notes.length) {
          kids.push(h('p', { class: 'dim' }, notes.join(' ')));
        }

        // 5. Explicit approval section
        kids.push(approvalSection());
      }

      box.replaceChildren(...kids.filter(Boolean));
    }

    box.cancel = () => { if (!working && o.onCancel) o.onCancel(); };
    draw();
    if (manifest) {
      run(refreshCheck);
    }
    return box;
  }

  // Promise-based hook for the Join flow.
  // Opens the compatibility & mod-sync panel in a modal overlay (or inside opts.container if provided)
  // and resolves to { synced: true, result } when ready, or { synced: false } if cancelled.
  function openJoinSync(c, opts) {
    const o = opts || {};
    return new Promise(resolve => {
      let settled = false;
      const finish = payload => {
        if (settled) return;
        settled = true;
        if (overlay) { overlay.close(); overlay.remove(); }
        if (o.container && mounted && mounted.parentNode === o.container) o.container.removeChild(mounted);
        resolve(payload);
      };

      const mounted = panel(c, {
        ...o,
        onSkip: o.allowSkip ? () => finish({ synced: false, skipped: true }) : null,
        onReady: result => {
          finish({ synced: true, result });
          if (o.onReady) o.onReady(result);
        },
        onCancel: () => {
          finish({ synced: false });
          if (o.onCancel) o.onCancel();
        },
      });

      let overlay = null;
      if (o.container) {
        o.container.replaceChildren(mounted);
      } else {
        overlay = c.h('dialog', { class: 'sync-modal', 'aria-label': 'Co-op compatibility' },
          c.h('div', { class: 'sync-modal-body' }, mounted));
        overlay.addEventListener('cancel', e => { e.preventDefault(); mounted.cancel(); });
        document.body.appendChild(overlay);
        overlay.showModal();
      }
    });
  }

  return { status, exportManifest, check, apply, restore, downloadManifestFile, banner, panel, openJoinSync };
})();

// Play Together registers its extension point in page-servers.js, after the shared components load.
window.addEventListener('DOMContentLoaded', () => {
  window.PlayTogetherHooks?.registerModSync({
    render(slot, data, c) {
      const invite = data.invite;
      const sync = data.mod_sync;
      const open = async manifest => {
        const outcome = await CoopSync.openJoinSync(c, {
          manifest, roomName: invite.name, roomId: invite.host + ':' + invite.port, expectedHash: sync.remote_hash,
        });
        if (outcome.synced) c.refresh();
      };
      slot.append(CoopSync.banner(c, { onRestored: c.refresh }),
        c.h('div', { class: 'row' },
          sync.manifest
            ? c.h('button', { onclick: () => open(sync.manifest) }, 'Review co-op profile')
            : c.h('span', { class: 'dim' }, 'Ask the host for their full co-op mod list.'),
          c.h('button', { onclick: () => open(null) }, 'Load .totkmods')));
    },
  });
});

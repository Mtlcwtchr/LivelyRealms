// LR-362: the ASCII client of LivelyRealms: the sim in text, in the spirit of the first Dwarf Fortress.
// Everything is a poll of lr_game_2d's routes: the map /api/ascii (src/client2d/ascii2d: glyphs from
// content/sprites_2d/map2d.json), the people and the clock /api/state, the "why" /api/ascii/mind,
// the sheet, the journal, the chronicle, the talk and the acts as the tile client reads them. The page
// acts only through /api/cmd, like the tile client. Strings: ui2d.ascii.* (content/loc/*/ui2d_ascii.json).
(() => {
  'use strict';
  const $ = id => document.getElementById(id);
  const getJson = u => fetch(u, { cache: 'no-store' }).then(r => { if (!r.ok) throw new Error(u + ' ' + r.status); return r.json(); });
  const post = (u, body) => fetch(u, { method: 'POST', body: JSON.stringify(body || {}) }).then(r => r.json());
  const cmd = body => post('/api/cmd', body);
  const esc = s => String(s == null ? '' : s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));
  let UI = {}, PAL = {};
  const L = (k, args) => {
    let s = UI[k] || k;
    if (args) for (const [a, v] of Object.entries(args)) s = s.split('{' + a + '}').join(v);
    return s;
  };

  // --- state -----------------------------------------------------------------------------------
  const view = { cx: 0, cy: 0, s: 1, follow: true };
  let frame = null, state = null, me = null, sel = null, tab = 'person', look = null, menu = null, route = null;
  let size = 0, chron = [], chronN = 0, talkTone = null;
  const logLines = [], seenOutcomes = new Set();
  let outcomesPrimed = false, panelAt = 0;
  const SCALES = [1, 2, 4, 8];
  const TABS = [['person', '1'], ['mind', '2'], ['rel', '3'], ['duties', '4'], ['chron', '5'], ['people', '6'],
    ['knows', '7'], ['settle', '8'], ['dynasty', '9'], ['legend', '0']];

  const byId = id => state && (state.people || []).find(p => p.id === id);
  const bar = (v, n = 10) => { const k = Math.max(0, Math.min(n, Math.round((v || 0) * n))); return '[' + '#'.repeat(k) + '-'.repeat(n - k) + ']'; };
  const pct = v => Math.round((v || 0) * 100) + '%';
  function log(text, cls) {
    if (!text) return;
    const t = state ? (state.time || '') : '';
    logLines.push(`<span class="dim">${esc(t)}</span> ` + (cls ? `<span class="${cls}">${esc(text)}</span>` : esc(text)));
    while (logLines.length > 200) logLines.shift();
    const el = $('log');
    el.innerHTML = logLines.join('\n');
    el.scrollTop = el.scrollHeight;
  }
  function did(r, okText) {
    if (r && r.result) log(r.text || r.result, 'bad');
    else if (okText) log(okText, 'good');
  }

  // --- the map ---------------------------------------------------------------------------------
  function charBox() {
    const p = $('probe').getBoundingClientRect(), m = $('map').getBoundingClientRect();
    return { w: Math.max(10, Math.floor((m.width - 8) / p.width)), h: Math.max(5, Math.floor((m.height - 4) / p.height)) };
  }
  function centre() {
    const who = view.follow ? (byId(sel != null && tab !== 'people' && look == null ? sel : me) || byId(me) || byId(sel)) : null;
    if (who) { view.cx = who.x; view.cy = who.y; }
  }
  function loadMap() {
    const b = charBox();
    centre();
    const x = Math.round(view.cx - b.w * view.s / 2), y = Math.round(view.cy - b.h * view.s / 2);
    return getJson(`/api/ascii?x=${x}&y=${y}&w=${b.w}&h=${b.h}&s=${view.s}`).then(f => { frame = f; size = f.size; drawMap(); });
  }
  const charOf = (x, y) => frame && [Math.floor((x - frame.x0) / frame.s), Math.floor((y - frame.y0) / frame.s)];
  function drawMap() {
    if (!frame) return;
    const meP = byId(me), selP = byId(sel);
    const mc = meP && charOf(meP.x, meP.y), sc = selP && charOf(selP.x, selP.y);
    const out = [];
    for (let r = 0; r < frame.h; r++) {
      const row = Array.from(frame.rows[r]), col = frame.cols[r];
      let h = '', run = '', runCol = null;
      const flush = () => { if (run) h += `<span style="color:${PAL[runCol] || '#d8d0c0'}">${esc(run)}</span>`; run = ''; };
      for (let c = 0; c < row.length; c++) {
        const isCur = look && look.c === c && look.r === r, isSel = sc && sc[0] === c && sc[1] === r && !isCur;
        if (isCur || isSel) {
          flush();
          h += `<span class="${isCur ? 'cur' : 'sel'}" style="color:${PAL[col[c]] || '#d8d0c0'}">${esc(row[c])}</span>`;
          runCol = null;
          continue;
        }
        if (col[c] !== runCol) { flush(); runCol = col[c]; }
        run += row[c];
      }
      flush();
      out.push(h);
    }
    $('map').innerHTML = out.join('\n');
    describeLook(mc);
  }
  // what stands at a character's square: the marks of the frame
  const marksAt = (c, r) => frame ? frame.marks.filter(m => m.c === c && m.r === r) : [];
  function describeLook() {
    if (!frame) return;
    let c, r;
    if (look) { c = look.c; r = look.r; }
    else { const p = byId(sel) || byId(me); if (!p) { $('look').textContent = ''; return; } [c, r] = charOf(p.x, p.y); }
    const mx = frame.x0 + c * frame.s, my = frame.y0 + r * frame.s;
    const list = marksAt(c, r).map(m => {
      const p = m.k !== 'thing' ? byId(m.id) : null;
      return m.n + (p && (p.act || p.goal) ? ' (' + (p.act || p.goal) + ')' : '');
    });
    $('look').textContent = `[${mx},${my}] ` + (list.length ? list.join('; ') : L('ui2d.ascii.nothing'));
  }

  // --- the top bar -----------------------------------------------------------------------------
  function drawTop() {
    if (!state) return;
    const p = byId(me);
    const who = p ? L('ui2d.ascii.you', { name: p.name }) : L('ui2d.ascii.watching');
    const W = state.weather;
    const wx = (state.season ? ' ' + L('ui2d.season.' + state.season) : '') +
      (W ? ' ' + L('ui2d.ascii.weather', { t: W.t, rain: W.rain }) : '');
    const run = state.paused ? L('ui2d.ascii.paused') : L('ui2d.ascii.speed', { tps: state.tps });
    $('top').textContent = `${L('ui2d.ascii.day', { d: state.day != null ? state.day : '?' })} ${state.time || ''}${wx}  |  ${run}  |  ` +
      `${who}  |  ${L('ui2d.ascii.scale', { s: view.s })}${view.follow ? '' : '  ' + L('ui2d.ascii.free_view')}  |  ${L('ui2d.ascii.help_key')}`;
  }

  // --- the side panels -------------------------------------------------------------------------
  function drawTabs() {
    $('tabs').innerHTML = TABS.map(([id, k]) => `<span data-tab="${id}" class="${tab === id ? 'on' : ''}">${k}:${esc(L('ui2d.ascii.tab.' + id))}</span>`).join('') +
      (tab === 'talk' ? `<span class="on">T:${esc(L('ui2d.ascii.tab.talk'))}</span>` : '');
    for (const s of $('tabs').querySelectorAll('[data-tab]')) s.onclick = () => setTab(s.dataset.tab);
  }
  function setTab(t) { tab = t; menu = null; drawTabs(); loadPanel(); }
  const subject = () => (sel != null ? sel : me);
  // a JSON tree as indented text: the panels of routes without a renderer of their own
  function tree(v, ind = '', depth = 0) {
    if (v == null || v === '') return '';
    if (typeof v !== 'object') return String(v);
    if (depth > 4) return '…';
    const out = [];
    if (Array.isArray(v)) {
      for (const x of v.slice(0, 40)) {
        if (x && typeof x === 'object') {
          const head = x.text || x.name || x.title || '';
          const rest = Object.fromEntries(Object.entries(x).filter(([k]) => !['text', 'name', 'title', 'id'].includes(k)));
          out.push(ind + '- ' + head + (Object.keys(rest).length && depth < 3 ? '\n' + tree(rest, ind + '    ', depth + 1) : ''));
        } else out.push(ind + '- ' + x);
      }
      if (v.length > 40) out.push(ind + '  … +' + (v.length - 40));
    } else {
      for (const [k, x] of Object.entries(v)) {
        if (x == null || x === '' || (Array.isArray(x) && !x.length)) continue;
        if (typeof x === 'object') out.push(ind + k + ':\n' + tree(x, ind + '  ', depth + 1));
        else out.push(ind + k + ': ' + x);
      }
    }
    return out.filter(Boolean).join('\n');
  }
  function personText(d) {
    if (!d) return L('ui2d.ascii.no_one');
    const o = [];
    o.push(`<span class="hi">${esc(d.name)}</span>  ${esc(d.sex)} ${esc(d.age)}  ${esc(d.famName || d.famn || '')} ${esc(d.occn || '')} ${esc(d.roleName || '')}`);
    if (!d.alive) o.push(`<span class="bad">${esc(L('ui2d.ascii.dead', { cause: d.cause || '' }))}</span>`);
    o.push(`${L('ui2d.ascii.hp')}   ${bar(d.hp)} ${pct(d.hp)}   ${L('ui2d.ascii.mood')} ${bar((d.mood + 1) / 2)} ${d.mood}`);
    o.push(`${L('ui2d.ascii.fatigue')} ${bar(d.fatigue)} ${pct(d.fatigue)}   ${L('ui2d.ascii.stamina')} ${bar(d.stamina_max ? d.stamina / d.stamina_max : 0)}`);
    o.push('');
    o.push(`${L('ui2d.ascii.doing')}: ${esc(d.act || '-')}   ${L('ui2d.ascii.goal')}: ${esc(d.goal || '-')}`);
    if (d.plan && d.plan.length) o.push(`${L('ui2d.ascii.plan')}: ${esc(d.plan.join(' → '))}`);
    o.push('');
    o.push(`<span class="hi">${L('ui2d.ascii.needs')}</span>`);
    const needs = new Map((d.needs || []).map(n => [n.id, n]));
    for (const t of d.tiers || []) {
      o.push(`  ${esc(t.name)} ${bar(t.sat, 6)}`);
      for (const id of t.needs) {
        const n = needs.get(id);
        if (n) o.push(`    ${esc(n.name).padEnd(18)} ${bar(n.v, 8)} ${n.crit ? '<span class="bad">!</span>' : ''}`);
      }
    }
    if (d.moodlets && d.moodlets.length) {
      o.push(`<span class="hi">${L('ui2d.ascii.moodlets')}</span>`);
      for (const m of d.moodlets.slice(0, 10)) o.push(`  <span class="${m.v >= 0 ? 'good' : 'bad'}">${m.v >= 0 ? '+' : ''}${m.v}</span> ${esc(m.name)}${m.h > 0 ? ' (' + m.h + L('ui2d.ascii.h') + ')' : ''}`);
    }
    if (d.wounds && d.wounds.length) o.push(`<span class="bad">${L('ui2d.ascii.wounds')}: ${esc(d.wounds.map(w => w.zone + ' ' + w.sev + (w.bleeding ? '!' : '')).join(', '))}</span>`);
    if (d.traits && d.traits.length) o.push(`${L('ui2d.ascii.traits')}: ${esc(d.traits.join(', '))}`);
    if (d.skills && d.skills.length) o.push(`${L('ui2d.ascii.skills')}: ${esc(d.skills.map(s => s.name + ' ' + s.v).join(', '))}`);
    if (d.worn && d.worn.length) o.push(`${L('ui2d.ascii.worn')}: ${esc(d.worn.map(w => w.name).join(', '))}`);
    if (d.inv && d.inv.length) o.push(`${L('ui2d.ascii.inv')}: ${esc(d.inv.map(i => i.name + (i.n > 1 ? '×' + i.n : '')).join(', '))}`);
    return o.join('\n');
  }
  function mindText(m) {
    if (!m) return L('ui2d.ascii.no_one');
    const o = [`<span class="hi">${esc(m.name)}</span>`];
    if (m.goal) o.push(`${L('ui2d.ascii.goal')}: ${esc(m.goal.name)}  [${esc(m.goal.source)}, ${L('ui2d.ascii.score')} ${m.goal.score}, ${L('ui2d.ascii.since')} ${esc(m.goal.started)}]` +
      (m.goal.target ? ` → ${esc(m.goal.target)}` : ''));
    else o.push(`${L('ui2d.ascii.goal')}: -`);
    if (m.methods && m.methods.length) o.push(`${L('ui2d.ascii.methods')}: ${esc(m.methods.join(' / '))}`);
    o.push(`${L('ui2d.ascii.fsm')}: ${esc(m.fsm.state)} ${esc(m.fsm.act || '')}${m.fsm.target ? ' → ' + esc(m.fsm.target) : ''}${m.suspended ? ' ' + L('ui2d.ascii.suspended') : ''}`);
    if (m.plan.length) {
      o.push(`<span class="hi">${L('ui2d.ascii.plan')}</span>`);
      for (const a of m.plan) o.push(`  ${a.now ? '<span class="hi">▶</span>' : ' '} ${esc(a.name)}${a.target ? ' → ' + esc(a.target) : ''}`);
    }
    if (m.queue.length) {
      o.push(`<span class="hi">${L('ui2d.ascii.queue')}</span>`);
      for (const q of m.queue) o.push(`  ${esc(q.name)} (${q.priority}) ${esc(q.reason || '')} ${esc(q.source || '')}${q.target ? ' → ' + esc(q.target) : ''}`);
    }
    if (m.fail) o.push(`<span class="bad">${L('ui2d.ascii.fail')}: ${esc(m.fail)}</span>`);
    o.push(`<span class="hi">${L('ui2d.ascii.trace')}</span>`);
    for (const t of m.trace) o.push(`  <span class="dim">${esc(t.t)} ${esc(t.layer)}</span> ${esc(t.text)}`);
    return o.join('\n');
  }
  function relText(d) {
    if (!d) return L('ui2d.ascii.no_one');
    const rel = (d.relations || []).slice().sort((a, b) => ((b.axes || {}).familiarity || 0) - ((a.axes || {}).familiarity || 0));
    const o = [`<span class="hi">${esc(d.name)}</span>: ${L('ui2d.ascii.rel_n', { n: rel.length })}`];
    for (const r of rel.slice(0, 30)) {
      const ax = Object.entries(r.axes || {}).filter(([, v]) => Math.abs(v) >= 0.05).map(([k, v]) => k.slice(0, 4) + ' ' + (Math.round(v * 100) / 100)).join(' ');
      o.push(`<span class="a" data-sel="${r.id}">${esc(r.name)}</span>${r.alive === false ? ' †' : ''} ${esc((r.kin || []).join(', '))} ${esc(r.act || r.goal || '')}`);
      if (ax) o.push(`    <span class="dim">${esc(ax)}</span>`);
      for (const m of (r.mem || []).slice(0, 2)) o.push(`    « ${esc(m.text)} »`);
    }
    return o.join('\n');
  }
  function peopleText() {
    const list = (state && state.people || []).filter(p => !p.sp && p.alive);
    const mp = byId(me);
    const dist = p => mp ? Math.hypot(p.x - mp.x, p.y - mp.y) : 0;
    list.sort((a, b) => dist(a) - dist(b));
    const o = [L('ui2d.ascii.people_n', { n: list.length })];
    for (const p of list) o.push(`<span class="a${p.id === sel ? ' hi' : ''}" data-sel="${p.id}">${esc(p.name)}</span> ${esc(p.age)} ${esc(p.sex)} ` +
      `${mp ? Math.round(dist(p)) + L('ui2d.ascii.m') : ''} <span class="dim">${esc(p.act || p.goal || p.st || '')}</span>`);
    return o.join('\n');
  }
  function chronText() {
    return chron.slice(-60).reverse().map(e => `<span class="dim">${L('ui2d.ascii.day', { d: e.day })} ${esc(e.t)}</span> ${esc(e.text)}`).join('\n') || '-';
  }
  function legendText() {
    const o = [`<span class="hi">${L('ui2d.ascii.legend')}</span>`];
    if (frame) for (const g of frame.legend) o.push(`  <span style="color:${PAL[g.c] || '#fff'}">${esc(g.g)}</span> ${esc(g.n)}`);
    o.push('', L('ui2d.ascii.legend_fixed'));
    return o.join('\n');
  }
  function talkText(d) {
    if (!d || !d.ok) return esc(d && d.reason ? d.reason : L('ui2d.ascii.no_talk'));
    const o = [`<span class="hi">${esc(d.them.name)}</span>  ${L('ui2d.ascii.tone')}: ${esc((d.tones.find(t => t.id === d.tone) || {}).name || d.tone)}  ${L('ui2d.ascii.tone_keys')}`];
    o.push(esc(Object.entries(d.rel || {}).map(([k, v]) => k + ' ' + v).join('  ')));
    for (const l of (d.lines || []).slice(-8)) o.push(`  <span class="dim">${esc(l.t || '')}</span> ${esc(l.who === me ? L('ui2d.ascii.you_said') : d.them.name)}: ${esc(l.text)}`);
    if (d.aside) o.push(`  <span class="dim">(${esc(d.aside)})</span>`);
    menu = [];
    for (const t of (d.topics || [])) menu.push({ label: (t.verb ? t.verb + ': ' : '') + t.label, run: () => cmd({ op: 'say_topic', target: d.them.id, index: t.i }).then(r => did(r)) });
    for (const s of (d.spheres || []))
      for (const a of s.acts) menu.push({ label: s.name + ' · ' + a.name + (a.chance != null ? ' ' + Math.round(a.chance * 100) + '%' : ''), off: !a.can, why: a.why,
        run: () => cmd({ op: 'cmd', type: 'perform', args: { id: me, interaction: a.id, target: d.them.id, tone: d.tone } }).then(r => did(r, a.name)) });
    o.push('', menuText());
    talk.tones = d.tones.map(t => t.id);
    talk.tone = d.tone;
    return o.join('\n');
  }
  const talk = { id: null, tones: [], tone: null };
  let menuPage = 0;
  function menuText() {
    if (!menu) return '';
    const page = menu.slice(menuPage * 9, menuPage * 9 + 9);
    const o = page.map((m, i) => `${m.off ? '<span class="dim">' : ''}${i + 1}) ${esc(m.label)}${m.off && m.why ? ' — ' + esc(m.why) : ''}${m.off ? '</span>' : ''}`);
    if (menu.length > 9) o.push(L('ui2d.ascii.menu_pages', { p: menuPage + 1, n: Math.ceil(menu.length / 9) }));
    return o.join('\n');
  }
  function bindPanel() {
    for (const a of $('panel').querySelectorAll('[data-sel]')) a.onclick = () => { sel = Number(a.dataset.sel); view.follow = true; refresh(); };
  }
  function loadPanel() {
    const id = subject(), P = $('panel');
    const show = html => { P.innerHTML = html; bindPanel(); };
    if (tab === 'person') show(personText(state && (sel != null ? state.sel : (state.me_card || state.sel))) || '');
    else if (tab === 'mind') { if (id != null) getJson('/api/ascii/mind?id=' + id).then(m => show(mindText(m))); else show(L('ui2d.ascii.no_one')); }
    else if (tab === 'rel') { if (id != null) getJson('/api/sheet?id=' + id).then(d => show(relText(d))); else show(L('ui2d.ascii.no_one')); }
    else if (tab === 'duties') getJson('/api/duties' + (id != null ? '?id=' + id : '')).then(d => show(esc(tree({ duties: d.duties, log: (d.log || []).slice(0, 20) }))));
    else if (tab === 'chron') show(chronText());
    else if (tab === 'people') show(peopleText());
    else if (tab === 'knows') { if (sel != null && sel !== me) getJson('/api/inspect?id=' + sel).then(d => show(esc(tree(d)))); else show(L('ui2d.ascii.knows_hint')); }
    else if (tab === 'settle') getJson('/api/settle').then(d => show(esc(tree(d))));
    else if (tab === 'dynasty') getJson('/api/dynasty').then(d => show(esc(tree(d))));
    else if (tab === 'legend') show(legendText());
    else if (tab === 'acts') show(menuText());
    else if (tab === 'talk' && talk.id != null)
      getJson('/api/talk?target=' + talk.id + (talkTone ? '&tone=' + encodeURIComponent(talkTone) : '')).then(d => show(talkText(d)));
  }

  // --- the act menu ----------------------------------------------------------------------------
  function openActs(target) {
    if (me == null) { log(L('ui2d.ascii.lead_first'), 'bad'); return; }
    getJson('/api/acts' + (target != null && target !== me ? '?target=' + target : '')).then(acts => {
      acts.sort((a, b) => b.can - a.can);
      menuPage = 0;
      menu = acts.map(a => ({
        label: a.name + ' (' + (a.minutes >= 60 ? Math.round(a.minutes / 60) + L('ui2d.ascii.h') : a.minutes + L('ui2d.ascii.min')) + ')' +
          (a.gains && a.gains.length ? ' +' + a.gains.join(', ') : '') + (a.legal && a.legal.length ? ' ⚖' + a.legal.join(', ') : ''),
        off: !a.can, why: a.why,
        run: () => {
          if (a.choices) {   // LR-123: what to give / lend / trade first
            menuPage = 0;
            menu = a.choices.map(c => ({ label: c.name, off: !c.can, why: c.why, run: () => perform(c.id, target) }));
            tab = 'acts'; drawTabs(); loadPanel();
            return;
          }
          if (a.cmd) { cmd({ op: 'cmd', type: a.cmd, args: { id: me, item: a.item } }).then(r => did(r, a.name)); return; }
          perform(a.id, target);
        },
      }));
      if (!menu.length) log(L('ui2d.ascii.no_acts'));
      tab = 'acts'; drawTabs(); loadPanel();
    });
  }
  function perform(id, target) {
    route = null;
    const args = { id: me, interaction: id };
    if (target != null && target !== me) args.target = target;
    cmd({ op: 'cmd', type: 'perform', args }).then(r => did(r, L('ui2d.ascii.ordered')));
  }
  function pickMenu(i) {
    if (!menu) return false;
    const m = menu[menuPage * 9 + i];
    if (!m) return true;
    if (m.off) { log(m.why || L('ui2d.ascii.cannot'), 'bad'); return true; }
    m.run();
    if (tab === 'acts') { menu = null; setTab('person'); }
    return true;
  }

  // --- walking ---------------------------------------------------------------------------------
  const passable = (c, r) => frame && r >= 0 && c >= 0 && r < frame.h && c < frame.w && frame.pass[r][c] === '1';
  function steerTo(x, y, run) {
    const p = byId(me);
    if (!p) return;
    p.x = x; p.y = y;   // drawn at once; the next poll has the sim's word
    cmd({ op: 'cmd', type: 'steer', args: { id: me, x, y, run: !!run } }).then(r => { if (r.result) { route = null; did(r); } });
  }
  function step(dx, dy, run) {
    const p = byId(me);
    if (!p || !frame) return;
    route = null;
    const d = run ? 2 : 1, nx = p.x + dx * d, ny = p.y + dy * d;
    const [c, r] = charOf(nx, ny);
    if (frame.s === 1 && !passable(c, r)) { log(L('ui2d.ascii.blocked'), 'dim'); return; }
    steerTo(nx, ny, run);
    loadMap();
  }
  // a way over the frame's free squares (walls block, the rest the sim judges), breadth first
  function findWay(from, to) {
    const W = frame.w, H = frame.h, key = (c, r) => r * W + c, prev = new Map([[key(...from), -1]]);
    const q = [from];
    while (q.length) {
      const [c, r] = q.shift();
      if (c === to[0] && r === to[1]) break;
      for (const [dc, dr] of [[1, 0], [-1, 0], [0, 1], [0, -1], [1, 1], [1, -1], [-1, 1], [-1, -1]]) {
        const nc = c + dc, nr = r + dr, k = key(nc, nr);
        if (!passable(nc, nr) || prev.has(k)) continue;
        prev.set(k, key(c, r));
        q.push([nc, nr]);
      }
    }
    if (!prev.has(key(...to))) return null;
    const way = [];
    for (let k = key(...to); k !== -1 && k !== key(...from); k = prev.get(k)) way.unshift([frame.x0 + (k % W + 0.5) * frame.s, frame.y0 + (Math.floor(k / W) + 0.5) * frame.s]);
    return way;
  }
  function goTo(c, r) {
    const p = byId(me);
    if (!p || !frame) { log(L('ui2d.ascii.lead_first'), 'bad'); return; }
    const way = findWay(charOf(p.x, p.y), [c, r]);
    if (!way) { log(L('ui2d.ascii.no_way'), 'bad'); return; }
    route = way;
    log(L('ui2d.ascii.going', { n: way.length * frame.s }));
  }
  setInterval(() => {
    if (!route || !route.length || me == null) return;
    const [x, y] = route.shift();
    steerTo(x, y, false);
    if (!route.length) route = null;
  }, 140);

  // --- the start: whom to lead ----------------------------------------------------------------
  function startScreen() {
    getJson('/api/dynasties').then(d => {
      const pick = [];
      const o = [`<span class="hi">${L('ui2d.ascii.start')}</span>`, ''];
      for (const f of d.families) {
        o.push(`${esc(f.dynasty)} (${esc(f.settlement)})${f.full ? '' : ' ' + L('ui2d.ascii.far')}`);
        for (const p of f.people) {
          if (!p.adult) continue;
          pick.push(p.id);
          o.push(`  ${String(pick.length).padStart(3)}) ${esc(p.name)} ${p.sex} ${p.age} ${esc(p.occ || '')}${p.head ? ' ' + L('ui2d.ascii.head') : ''}`);
        }
      }
      o.push('', L('ui2d.ascii.start_keys'));
      const ov = $('overlay');
      ov.innerHTML = o.join('\n');
      ov.hidden = false;
      let typed = '';
      overlayKey = e => {
        if (/^[0-9]$/.test(e.key)) { typed += e.key; log(L('ui2d.ascii.typed', { n: typed })); return; }
        if (e.key === 'Backspace') { typed = typed.slice(0, -1); return; }
        if (e.key === 'Enter' && typed) {
          const id = pick[Number(typed) - 1];
          typed = '';
          if (id != null) post('/api/begin', { id }).then(r => { if (r.result && r.result !== 'ok') did(r); else closeOverlay(); });
          return;
        }
        if (e.key === 'w') post('/api/begin', { watch: true }).then(() => closeOverlay());
        if (e.key === 'n') post('/api/newgame', { seed: Math.floor(Math.random() * 1e6) }).then(() => startScreen());
        if (e.key === 'Escape') closeOverlay();
      };
    });
  }
  let overlayKey = null;
  function closeOverlay() { $('overlay').hidden = true; overlayKey = null; refresh(); }
  function help() {
    $('overlay').innerHTML = L('ui2d.ascii.help');
    $('overlay').hidden = false;
    overlayKey = () => closeOverlay();
  }

  // --- keys ------------------------------------------------------------------------------------
  const DIRS = { ArrowUp: [0, -1], ArrowDown: [0, 1], ArrowLeft: [-1, 0], ArrowRight: [1, 0], w: [0, -1], s: [0, 1], a: [-1, 0], d: [1, 0],
    Home: [-1, -1], PageUp: [1, -1], End: [-1, 1], PageDown: [1, 1] };
  window.addEventListener('keydown', e => {
    if (e.ctrlKey || e.metaKey || e.altKey) return;
    if (overlayKey) { overlayKey(e); e.preventDefault(); return; }
    const k = e.key.length === 1 ? e.key.toLowerCase() : e.key;
    const dir = DIRS[k] || DIRS[e.key];
    if (dir && !(menu && (k === 'PageDown' || k === 'PageUp'))) {
      e.preventDefault();
      if (look) {
        const n = e.shiftKey ? 5 : 1;
        look.c = Math.max(0, Math.min(frame.w - 1, look.c + dir[0] * n));
        look.r = Math.max(0, Math.min(frame.h - 1, look.r + dir[1] * n));
        drawMap();
      } else if (me != null && view.follow) step(dir[0], dir[1], e.shiftKey);
      else { view.follow = false; view.cx += dir[0] * view.s * (e.shiftKey ? 10 : 3); view.cy += dir[1] * view.s * (e.shiftKey ? 10 : 3); loadMap(); }
      return;
    }
    if (menu && /^[1-9]$/.test(e.key) && (tab === 'acts' || tab === 'talk')) { pickMenu(Number(e.key) - 1); e.preventDefault(); loadPanel(); return; }
    if (menu && (k === 'PageDown' || k === ']' && tab !== 'talk')) { menuPage = Math.min(Math.ceil(menu.length / 9) - 1, menuPage + 1); loadPanelMenu(); return; }
    if (menu && (k === 'PageUp' || k === '[' && tab !== 'talk')) { menuPage = Math.max(0, menuPage - 1); loadPanelMenu(); return; }
    if (tab === 'talk' && (k === '[' || k === ']') && talk.tones.length) {
      const i = Math.max(0, talk.tones.indexOf(talk.tone)) + (k === ']' ? 1 : -1);
      talkTone = talk.tones[(i + talk.tones.length) % talk.tones.length];
      loadPanel();
      return;
    }
    const t = TABS.find(x => x[1] === e.key);
    if (t) { setTab(t[0]); return; }
    switch (k) {
      case ' ': e.preventDefault(); cmd({ op: 'pause' }).then(refresh); break;
      case '+': case '=': cmd({ op: 'speed', tps: Math.min(600, (state ? state.tps : 1) * 2) }).then(refresh); break;
      case '-': cmd({ op: 'speed', tps: Math.max(0.01, (state ? state.tps : 1) / 2) }).then(refresh); break;
      case '.': cmd({ op: 'step', ticks: e.shiftKey ? 6 : 1 }).then(refresh); break;
      case 'z': view.s = SCALES[(SCALES.indexOf(view.s) + 1) % SCALES.length]; loadMap(); break;
      case 'f': view.follow = !view.follow; refresh(); break;
      case 'l': case ';':
        if (look) { look = null; } else if (frame) { const p = byId(sel) || byId(me); const c = p ? charOf(p.x, p.y) : [frame.w >> 1, frame.h >> 1]; look = { c: c[0], r: c[1] }; view.follow = false; }
        drawMap(); break;
      case 'Enter':
        if (look) { const m = marksAt(look.c, look.r).find(x => x.k !== 'thing'); if (m) { sel = m.id; loadPanel(); } else { const th = marksAt(look.c, look.r)[0]; if (th) openActs(th.id); } }
        break;
      case 'g': if (look) goTo(look.c, look.r); else { const p = byId(sel); if (p && frame) goTo(...charOf(p.x, p.y)); } break;
      case 'e': openActs(look ? (marksAt(look.c, look.r)[0] || {}).id : sel); break;
      case 't': if (sel != null && sel !== me) { talk.id = sel; talkTone = null; menuPage = 0; tab = 'talk'; drawTabs(); loadPanel(); } else log(L('ui2d.ascii.talk_hint')); break;
      case 'x': route = null; if (me != null) cmd({ op: 'cmd', type: 'cancel_goal', args: { id: me } }).then(r => did(r, L('ui2d.ascii.cancelled'))); break;
      case 'Tab': {
        e.preventDefault();
        const mp = byId(me) || byId(sel) || { x: view.cx, y: view.cy };
        const near = (state.people || []).filter(p => p.alive && !p.sp && p.id !== me).sort((a, b) => Math.hypot(a.x - mp.x, a.y - mp.y) - Math.hypot(b.x - mp.x, b.y - mp.y));
        if (near.length) { const i = near.findIndex(p => p.id === sel); sel = near[(i + (e.shiftKey ? near.length - 1 : 1)) % near.length].id; refresh(); }
        break;
      }
      case 'Escape': if (look) look = null; else if (menu) { menu = null; setTab('person'); } else sel = null; refresh(); break;
      case 'c': sel = null; view.follow = true; refresh(); break;
      case '?': case 'h': help(); break;
      case 'n': startScreen(); break;
      default: return;
    }
  });
  function loadPanelMenu() { if (tab === 'talk') loadPanel(); else $('panel').innerHTML = menuText(); }
  $('map').addEventListener('click', e => {
    if (!frame) return;
    const p = $('probe').getBoundingClientRect(), m = $('map').getBoundingClientRect();
    const c = Math.floor((e.clientX - m.left - 4) / p.width), r = Math.floor((e.clientY - m.top - 2) / p.height);
    const hit = marksAt(c, r);
    const who = hit.find(x => x.k !== 'thing');
    if (e.shiftKey) { goTo(c, r); return; }
    if (who) { sel = who.id; look = null; refresh(); }
    else { look = { c, r }; drawMap(); }
  });
  $('map').addEventListener('contextmenu', e => {
    e.preventDefault();
    const p = $('probe').getBoundingClientRect(), m = $('map').getBoundingClientRect();
    const c = Math.floor((e.clientX - m.left - 4) / p.width), r = Math.floor((e.clientY - m.top - 2) / p.height);
    const hit = marksAt(c, r)[0];
    openActs(hit ? hit.id : me);
  });

  // --- the poll --------------------------------------------------------------------------------
  function hear(s) {
    const names = new Map((s.people || []).map(p => [p.id, p.name]));
    for (const l of s.speech || []) if (!l.bark || l.who === me || l.to === me) log(`${names.get(l.who) || '?'}: ${l.full || l.line}`);
    for (const o of s.outcomes || []) {
      if (!outcomesPrimed) { seenOutcomes.add(o.key); continue; }
      if (!seenOutcomes.has(o.key)) { seenOutcomes.add(o.key); log(o.text, 'hi'); }
    }
    outcomesPrimed = true;
    if (s.player_ask && !seenOutcomes.has('ask' + s.player_ask.tick)) {
      seenOutcomes.add('ask' + s.player_ask.tick);
      log(L('ui2d.ascii.asks', { who: names.get(s.player_ask.who) || '?' }), 'hi');
    }
    if (s.invite && !seenOutcomes.has('inv' + s.invite.since)) {
      seenOutcomes.add('inv' + s.invite.since);
      log(L('ui2d.ascii.invites', { who: names.get(s.invite.who) || '?' }), 'hi');
    }
  }
  function refresh() {
    const b = charBox();
    const q = `/api/state?vx=${Math.round(view.cx)}&vy=${Math.round(view.cy)}&vr=${Math.round(Math.max(b.w, b.h) * view.s)}` + (sel != null ? '&sel=' + sel : '');
    return getJson(q).then(s => {
      state = s;
      me = s.me || null;
      if (me === 0) me = null;
      hear(s);
      drawTop();
      return loadMap();
    }).then(() => {
      // the person's own card comes with the state; the other panels ask their routes less often
      const now = Date.now();
      if (tab === 'person' || (tab !== 'acts' && now - panelAt > 1500)) { panelAt = now; loadPanel(); }
    }).catch(err => log(String(err), 'bad'));
  }
  function pollChronicle() {
    getJson('/api/chronicle?since=' + chronN).then(c => {
      for (const e of c.list || []) chron.push(e);
      if (chron.length > 400) chron = chron.slice(-400);
      chronN = c.n || chronN;
    }).catch(() => {});
  }

  Promise.all([getJson('/api/static'), getJson('/sprites/sprites.json'), getJson('/api/menu')]).then(([st, sprites, m]) => {
    UI = st.ui || {};
    PAL = sprites.pal || {};
    size = st.size || 0;
    document.title = L('ui2d.ascii.title');
    drawTabs();
    refresh().then(() => { if (!m.me) startScreen(); });
    setInterval(refresh, 400);
    setInterval(pollChronicle, 2000);
    pollChronicle();
    log(L('ui2d.ascii.hello'));
  });
  window.addEventListener('resize', () => loadMap());
})();

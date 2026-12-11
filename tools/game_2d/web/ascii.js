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
  function log(text, cls, who) {
    if (!text) return;
    const t = state ? (state.time || '') : '';
    logLines.push(`<span class="dim">${esc(t)}</span> ` + (who ? `<span class="name">${esc(who)}:</span> ` : '') +
      (cls ? `<span class="${cls}">${esc(text)}</span>` : esc(text)));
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
  // LR-370: what stands in a square, in colours: people by name, what they do dim, things plain
  function lookHtml(c, r) {
    const list = marksAt(c, r).map(m => {
      const p = m.k !== 'thing' ? byId(m.id) : null;
      const doing = p && (p.act || p.goal);
      return `<span class="${m.k === 'thing' ? '' : m.id === me ? 'hi' : 'name'}">${esc(m.n)}</span>` + (doing ? ` <span class="dim">(${esc(doing)})</span>` : '');
    });
    return list.length ? list.join('; ') : `<span class="dim">${esc(L('ui2d.ascii.nothing'))}</span>`;
  }
  function describeLook() {
    if (!frame) return;
    let c, r;
    if (look) { c = look.c; r = look.r; }
    else { const p = byId(sel) || byId(me); if (!p) { $('look').textContent = ''; return; } [c, r] = charOf(p.x, p.y); }
    const mx = frame.x0 + c * frame.s, my = frame.y0 + r * frame.s;
    $('look').innerHTML = `<span class="dim">[${mx},${my}]</span> ` + lookHtml(c, r);
  }

  // --- the top bar -----------------------------------------------------------------------------
  function drawTop() {
    if (!state) return;
    const p = byId(me);
    const who = p ? L('ui2d.ascii.you', { name: p.name }) : L('ui2d.ascii.watching');
    const W = state.weather;
    const run = state.paused ? L('ui2d.ascii.paused') : L('ui2d.ascii.speed', { tps: state.tps });
    // LR-370: the bar in colours: the clock, the season, the run state, who you lead, the view
    const sp = (c, t) => `<span class="${c}">${esc(t)}</span>`, bar = sp('rule', '  │  ');
    $('top').innerHTML = sp('hi', `${L('ui2d.ascii.day', { d: state.day != null ? state.day : '?' })} ${state.time || ''}`) +
      (state.season ? ' ' + sp('season', L('ui2d.season.' + state.season)) : '') + (W ? ' ' + sp('dim', L('ui2d.ascii.weather', { t: W.t, rain: W.rain })) : '') +
      bar + sp(state.paused ? 'bad' : 'good', run) + bar + sp(p ? 'name' : 'dim', who) + bar + sp('dim', L('ui2d.ascii.scale', { s: view.s })) +
      (view.follow ? '' : '  ' + sp('warn', L('ui2d.ascii.free_view'))) + bar + sp('dim', L('ui2d.ascii.help_key'));
  }

  // --- the side panels -------------------------------------------------------------------------
  function drawTabs() {
    $('tabs').innerHTML = TABS.map(([id, k]) => `<span data-tab="${id}" class="${tab === id ? 'on' : ''}"><b class="key">${k}</b> ${esc(L('ui2d.ascii.tab.' + id))}</span>`).join('') +
      (tab === 'talk' ? `<span class="on"><b class="key">T</b> ${esc(L('ui2d.ascii.tab.talk'))}</span>` : '');
    for (const s of $('tabs').querySelectorAll('[data-tab]')) s.onclick = () => setTab(s.dataset.tab);
  }
  function setTab(t) { tab = t; menu = null; drawTabs(); loadPanel(); }
  const subject = () => (sel != null ? sel : me);
  // LR-369: the panels are laid out by ascii_panels.js (AsciiPanels) in fixed columns to the panel's
  // width in characters; this file only fetches the data and shows the HTML.
  const AP = window.AsciiPanels;
  const PANEL_W = 'lr.ascii.panelW';
  let panelW = Number(localStorage.getItem(PANEL_W)) || 52;
  // the side panel `n` characters wide (padding and a scrollbar around it)
  function sizeSide() {
    panelW = Math.max(36, Math.min(120, panelW));
    const pw = $('probe').getBoundingClientRect().width || 9;
    $('side').style.width = $('side').style.minWidth = Math.ceil(panelW * pw + 8 + 16) + 'px';
  }
  // how many characters a panel line may hold: the measured width, never more than the setting
  function panelChars() {
    const pw = $('probe').getBoundingClientRect().width || 9;
    return Math.max(24, Math.min(panelW, Math.floor(($('panel').clientWidth - 8) / pw)));
  }
  const html = doc => AP.toHTML(doc);
  function legendFixed() {
    return L('ui2d.ascii.legend_fixed').split(' · ').map(x => ({ g: x.slice(0, 1), n: x.slice(2) }));
  }
  function talkHtml(d, W) {
    menu = [];
    if (d && d.ok) {
      for (const t of (d.topics || [])) menu.push({ label: (t.verb ? t.verb + ': ' : '') + t.label, run: () => cmd({ op: 'say_topic', target: d.them.id, index: t.i }).then(r => did(r)) });
      for (const s of (d.spheres || []))
        for (const a of s.acts) menu.push({ label: s.name + ' · ' + a.name, note: a.chance != null ? Math.round(a.chance * 100) + '%' : '', off: !a.can, why: a.why,
          run: () => cmd({ op: 'cmd', type: 'perform', args: { id: me, interaction: a.id, target: d.them.id, tone: d.tone } }).then(r => did(r, a.name)) });
      talk.tones = d.tones.map(t => t.id);
      talk.tone = d.tone;
    }
    return html(AP.talk(d, menu, menuPage, 9, me, L, W));
  }
  const talk = { id: null, tones: [], tone: null };
  let menuPage = 0;
  const menuHtml = W => html(AP.menuPanel(L('ui2d.ascii.tab.acts'), menu || [], menuPage, 9, L, W));
  function bindPanel() {
    for (const a of $('panel').querySelectorAll('[data-sel]')) {
      a.onclick = () => { sel = Number(a.dataset.sel); view.follow = true; refresh(); };
      a.oncontextmenu = e => { e.preventDefault(); openActs(Number(a.dataset.sel)); };   // LR-370: RMB on a name: acts on them
    }
    // LR-370: a click on a menu row picks it, as its digit does
    for (const a of $('panel').querySelectorAll('[data-pick]'))
      a.onclick = () => { if (menu && (tab === 'acts' || tab === 'talk')) { pickMenu(Number(a.dataset.pick)); loadPanel(); } };
  }
  function loadPanel() {
    const id = subject(), P = $('panel'), W = panelChars();
    const show = h => { P.innerHTML = h; bindPanel(); };
    const none = () => show(html(new AP.Doc(W).text(L('ui2d.ascii.no_one'), 'dim')));
    if (tab === 'person') show(html(AP.person(state && (sel != null ? state.sel : (state.me_card || state.sel)), L, W)));
    else if (tab === 'mind') { if (id != null) getJson('/api/ascii/mind?id=' + id).then(m => show(html(AP.mind(m, L, W)))); else none(); }
    else if (tab === 'rel') { if (id != null) getJson('/api/sheet?id=' + id).then(d => show(html(AP.relations(d, L, W)))); else none(); }
    else if (tab === 'duties') getJson('/api/duties' + (id != null ? '?id=' + id : '')).then(d => show(html(AP.duties(d, L, W))));
    else if (tab === 'chron') show(html(AP.chronicle(chron, L, W)));
    else if (tab === 'people') show(html(AP.people(state, me, sel, L, W)));
    else if (tab === 'knows') {
      if (sel != null && sel !== me) getJson('/api/inspect?id=' + sel).then(d => show(html(AP.knows(d, L, W))));
      else show(html(new AP.Doc(W).text(L('ui2d.ascii.knows_hint'), 'dim')));
    }
    else if (tab === 'settle') getJson('/api/settle').then(d => show(html(AP.settle(d, L, W))));
    else if (tab === 'dynasty') getJson('/api/dynasty').then(d => show(html(AP.dynasty(d, L, W))));
    else if (tab === 'legend') show(html(AP.legend(frame, legendFixed(), L, W, PAL)));
    else if (tab === 'acts') show(menuHtml(W));
    else if (tab === 'talk' && talk.id != null)
      getJson('/api/talk?target=' + talk.id + (talkTone ? '&tone=' + encodeURIComponent(talkTone) : '')).then(d => show(talkHtml(d, W)));
  }

  // --- the act menu ----------------------------------------------------------------------------
  function openActs(target) {
    if (me == null) { log(L('ui2d.ascii.lead_first'), 'bad'); return; }
    getJson('/api/acts' + (target != null && target !== me ? '?target=' + target : '')).then(acts => {
      acts.sort((a, b) => b.can - a.can);
      menuPage = 0;
      menu = acts.map(a => ({
        label: a.name + (a.legal && a.legal.length ? ' ⚖' : ''),
        sub: [(a.gains || []).join(', '), (a.legal || []).length ? '⚖ ' + a.legal.join(', ') : ''].filter(Boolean).join(' · '),
        note: a.minutes >= 60 ? Math.round(a.minutes / 60) + L('ui2d.ascii.h') : a.minutes + L('ui2d.ascii.min'),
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
      case '<': case '>': panelW += (e.key === '>' ? 4 : -4); localStorage.setItem(PANEL_W, panelW); sizeSide(); drawMap(); loadMap(); loadPanel(); break;
      default: return;
    }
  });
  function loadPanelMenu() { if (tab === 'talk') loadPanel(); else $('panel').innerHTML = menuHtml(panelChars()); }
  // LR-370: the mouse on the map: drag pans (the camera stops following), the wheel zooms about the
  // cursor, hovering names what stands there, a double click on someone starts a talk
  const cellAt = e => {
    const p = $('probe').getBoundingClientRect(), m = $('map').getBoundingClientRect();
    return [Math.floor((e.clientX - m.left - 4) / p.width), Math.floor((e.clientY - m.top - 2) / p.height)];
  };
  let drag = null, dragged = false, dragLoad = false;
  $('map').addEventListener('mousedown', e => {
    if (e.button !== 0 || e.shiftKey) return;
    drag = { x: e.clientX, y: e.clientY, cx: view.cx, cy: view.cy };
    dragged = false;
  });
  window.addEventListener('mousemove', e => {
    if (drag) {
      const dx = e.clientX - drag.x, dy = e.clientY - drag.y;
      if (!dragged && Math.hypot(dx, dy) < 5) return;
      if (!dragged) { dragged = true; $('map').classList.add('drag'); hideTip(); }
      const p = $('probe').getBoundingClientRect();
      view.follow = false;
      view.cx = drag.cx - dx / p.width * view.s;
      view.cy = drag.cy - dy / p.height * view.s;
      if (!dragLoad) { dragLoad = true; loadMap().finally(() => { dragLoad = false; }); }
      return;
    }
    if (e.target.closest && e.target.closest('#map')) showTip(e); else hideTip();
  });
  window.addEventListener('mouseup', () => {
    if (drag && dragged) { $('map').classList.remove('drag'); drawTop(); loadMap(); }
    drag = null;
  });
  $('map').addEventListener('mouseleave', hideTip);
  function showTip(e) {
    if (!frame) return;
    const [c, r] = cellAt(e), tip = $('tip');
    if (c < 0 || r < 0 || c >= frame.w || r >= frame.h || !marksAt(c, r).length) { hideTip(); return; }
    tip.innerHTML = lookHtml(c, r);
    tip.hidden = false;
    const w = tip.offsetWidth;
    tip.style.left = Math.min(window.innerWidth - w - 4, e.clientX + 14) + 'px';
    tip.style.top = (e.clientY + 18) + 'px';
  }
  function hideTip() { $('tip').hidden = true; }
  $('map').addEventListener('wheel', e => {
    e.preventDefault();
    if (!frame) return;
    const i = SCALES.indexOf(view.s), ni = Math.max(0, Math.min(SCALES.length - 1, i + (e.deltaY > 0 ? 1 : -1)));
    if (ni === i) return;
    if (!view.follow) {   // keep the square under the cursor where it is
      const [c, r] = cellAt(e), b = charBox(), s1 = SCALES[ni];
      const wx = frame.x0 + (c + 0.5) * view.s, wy = frame.y0 + (r + 0.5) * view.s;
      view.cx = wx - (c + 0.5) * s1 + b.w * s1 / 2;
      view.cy = wy - (r + 0.5) * s1 + b.h * s1 / 2;
    }
    view.s = SCALES[ni];
    drawTop();
    loadMap();
  }, { passive: false });
  $('map').addEventListener('dblclick', e => {
    const who = marksAt(...cellAt(e)).find(x => x.k === 'person' && x.id !== me);
    if (who && me != null) { sel = who.id; talk.id = sel; talkTone = null; menuPage = 0; tab = 'talk'; drawTabs(); loadPanel(); }
  });
  $('map').addEventListener('click', e => {
    if (dragged) { dragged = false; return; }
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
    for (const l of s.speech || []) if (!l.bark || l.who === me || l.to === me) log(l.full || l.line, 'speech', names.get(l.who) || '?');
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
    sizeSide();
    drawTabs();
    refresh().then(() => { if (!m.me) startScreen(); });
    setInterval(refresh, 400);
    setInterval(pollChronicle, 2000);
    pollChronicle();
    log(L('ui2d.ascii.hello'));
  });
  window.addEventListener('resize', () => { loadMap(); loadPanel(); });
})();

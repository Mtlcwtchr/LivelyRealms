// LR-369: the ASCII client's side panels as fixed-width text, in the spirit of Dwarf Fortress's screens:
// sections with ruled headers, tables whose columns line up to the character, bars of block glyphs,
// colour by meaning (good / warn / bad / dim / hi). Pure functions of the routes' JSON, the strings
// function L and the panel's width in characters: the page (ascii.js) draws them, and
// tests/ascii_panels_test.js renders every panel from tests/data/ascii at several widths and checks
// that every line fits and every table's columns line up.
(function (root) {
  'use strict';

  // --- text measure ----------------------------------------------------------------------------
  // one column per code point: the page's monospace fonts draw Cyrillic, Latin, box and block glyphs
  // one column wide; the panels use nothing wider
  const chars = s => Array.from(String(s == null ? '' : s));
  const width = s => chars(s).length;
  const fit = (s, w) => { const a = chars(s); return a.length <= w ? a.join('') : w <= 1 ? a.slice(0, w).join('') : a.slice(0, w - 1).join('') + '…'; };
  const cap = s => { const a = chars(s); return a.length ? a[0].toUpperCase() + a.slice(1).join('') : ''; };
  const pad = (s, w, right) => { const t = fit(s, w), n = w - width(t); return right ? ' '.repeat(n) + t : t + ' '.repeat(n); };
  // words into lines of at most w columns (a word longer than a line is cut)
  function wrap(text, w) {
    const out = [];
    for (const para of String(text == null ? '' : text).split('\n')) {
      let line = '';
      for (let word of para.split(/\s+/).filter(Boolean)) {
        while (width(word) > w) {
          if (line) { out.push(line); line = ''; }
          out.push(chars(word).slice(0, w).join(''));
          word = chars(word).slice(w).join('');
        }
        if (!word) continue;
        if (!line) line = word;
        else if (width(line) + 1 + width(word) <= w) line += ' ' + word;
        else { out.push(line); line = word; }
      }
      out.push(line);
    }
    return out;
  }

  // --- bars --------------------------------------------------------------------------------------
  const FULL = '█', EMPTY = '░', MID = '│';
  const clamp01 = v => Math.max(0, Math.min(1, Number(v) || 0));
  // a 0..1 value as n cells
  const bar = (v, n) => { const k = Math.round(clamp01(v) * n); return FULL.repeat(k) + EMPTY.repeat(n - k); };
  // a -1..1 value round a middle mark: n cells (odd counts keep the mark centred)
  function signedBar(v, n) {
    const half = Math.floor((n - 1) / 2), k = Math.round(Math.min(1, Math.abs(Number(v) || 0)) * half);
    const left = v < 0 ? EMPTY.repeat(half - k) + FULL.repeat(k) : EMPTY.repeat(half);
    const right = v > 0 ? FULL.repeat(k) + EMPTY.repeat(n - 1 - half - k) : EMPTY.repeat(n - 1 - half);
    return left + MID + right;
  }
  // the colour of a level: high is good for needs and health (low: bad)
  const tone = (v, invert) => { const x = invert ? 1 - clamp01(v) : clamp01(v); return x < 0.25 ? 'bad' : x < 0.5 ? 'warn' : 'good'; };
  const toneSigned = v => (v <= -0.25 ? 'bad' : v < 0.1 ? 'dim' : 'good');
  const pct = v => Math.round(clamp01(v) * 100) + '%';
  const num = (v, d = 2) => { const x = Number(v) || 0; const s = (Math.round(x * 10 ** d) / 10 ** d).toFixed(d); return (x > 0 ? '+' : '') + s; };

  // --- the document --------------------------------------------------------------------------
  // A panel is lines of segments {t, c (class), sel (a person's id to select on click)}. Every line
  // is at most W columns; header and table lines are exactly W. Table rows keep their columns'
  // starts in `cols` so the test can check that they line up.
  class Doc {
    constructor(W) { this.W = Math.max(24, W | 0); this.lines = []; }
    seg(t, c, sel, col) { return { t: String(t == null ? '' : t), c: c || '', sel, col }; }
    push(segs, meta) {
      const line = { segs: segs.filter(s => s.t !== ''), meta: meta || null };
      // a safety net: cut what is too long (a renderer should not need it)
      let left = this.W;
      for (const s of line.segs) { if (width(s.t) > left) s.t = fit(s.t, Math.max(0, left)); left -= width(s.t); }
      this.lines.push(line);
      return this;
    }
    blank() { return this.push([], { kind: 'blank' }); }
    // ── Title ───────────: a section's ruled header
    h(title, note) {
      const head = '── ' + fit(cap(title), this.W - 6) + ' ';
      const tail = note ? ' ' + fit(note, Math.max(0, this.W - width(head) - 3)) + ' ' : '';
      const rule = '─'.repeat(Math.max(0, this.W - width(head) - width(tail)));
      return this.push([this.seg(head, 'head'), this.seg(rule, 'rule'), this.seg(tail, 'dim')].filter(s => s.t), { kind: 'h' });
    }
    // a title line: the name left, a note right
    title(name, right, sel) {
      const r = right ? ' ' + fit(right, Math.floor(this.W / 2)) : '';
      const n = fit(name, this.W - width(r));
      return this.push([this.seg(n, 'name', sel), this.seg(' '.repeat(this.W - width(n) - width(r))), this.seg(r, 'dim')], { kind: 'title' });
    }
    // text wrapped to the width, `indent` columns in (the first line too), `hang` more for the rest
    text(t, c, indent = 0, hang = 0) {
      const lines = wrap(t, this.W - indent - hang);
      lines.forEach((l, i) => {
        if (!l && lines.length > 1) return;
        const ind = indent + (i ? hang : 0);
        this.push([this.seg(' '.repeat(ind)), this.seg(l, c)]);
      });
      return this;
    }
    // label: value, the value wrapped under itself
    kv(label, value, labelW, c) {
      if (value == null || value === '' || (Array.isArray(value) && !value.length)) return this;
      const v = Array.isArray(value) ? value.join(', ') : String(value);
      const lw = Math.min(labelW || 12, Math.floor(this.W / 2));
      const lines = wrap(v, this.W - lw - 1);
      lines.forEach((l, i) => this.push([this.seg(i ? ' '.repeat(lw) : pad(cap(label), lw), 'label'), this.seg(' '), this.seg(l, c)]));
      return this;
    }
    // A table: cols [{w (fixed) | flex (share of the rest), align: 'r', min}], rows of cells (a cell:
    // string or {t, c, sel}). A cell is cut to its column; under each row an optional `sub` line (a
    // string, wrapped under the first flexible column) and `subC` its class.
    table(cols, rows, opts) {
      const o = opts || {};
      const gap = o.gap == null ? 1 : o.gap;
      const fixed = cols.reduce((a, c) => a + (c.flex ? 0 : c.w), 0) + gap * (cols.length - 1);
      const flexSum = cols.reduce((a, c) => a + (c.flex || 0), 0);
      let rest = Math.max(0, this.W - fixed);
      const ws = cols.map(c => (c.flex ? Math.max(c.min || 4, Math.floor((this.W - fixed) * c.flex / flexSum)) : c.w));
      // the flexible columns take what is left exactly (rounding goes to the last of them)
      const flexIdx = cols.map((c, i) => (c.flex ? i : -1)).filter(i => i >= 0);
      if (flexIdx.length) {
        const used = flexIdx.reduce((a, i) => a + ws[i], 0);
        ws[flexIdx[flexIdx.length - 1]] += rest - used;
      }
      // too narrow: shrink the widest fixed columns until the row fits
      let over = ws.reduce((a, b) => a + b, 0) + gap * (cols.length - 1) - this.W;
      while (over > 0) {
        let i = ws.indexOf(Math.max(...ws));
        if (ws[i] <= 1) break;
        ws[i]--; over--;
      }
      const starts = [];
      ws.reduce((x, w, i) => { starts.push(x); return x + w + gap; }, 0);
      const cell = c => (c && typeof c === 'object' ? c : { t: c == null ? '' : String(c) });
      const emitOne = (cells, kind) => {
        const segs = [];
        cells.forEach((raw, i) => {
          const c = cell(raw);
          const s = this.seg(pad(c.t, ws[i], cols[i].align === 'r'), c.c || (kind === 'th' ? 'th' : ''), c.sel, c.col);
          s.ci = i;
          if (c.pick != null) s.pick = c.pick;   // LR-370: a menu row a click picks
          if (c.tip) s.tip = c.tip;               // LR-370: a hover hint (the title)
          segs.push(s);
          if (i < cols.length - 1) segs.push(this.seg(' '.repeat(gap)));
        });
        const total = ws.reduce((a, b) => a + b, 0) + gap * (cols.length - 1);
        if (total < this.W) segs.push(this.seg(' '.repeat(this.W - total)));
        this.push(segs, { kind, cols: starts.slice(), ws: ws.slice() });
      };
      // a cell {wrap: true} runs on over more rows of its column (the other cells empty there)
      const emit = (cells, kind) => {
        const parts = cells.map((raw, i) => { const c = cell(raw); return c.wrap ? wrap(c.t, ws[i]).filter((l, k, a) => l || a.length === 1) : null; });
        const n = Math.max(1, ...parts.map(p => (p ? p.length : 1)));
        for (let k = 0; k < n; k++)
          emitOne(cells.map((raw, i) => { const c = cell(raw); return parts[i] ? { ...c, t: parts[i][k] || '' } : k ? '' : c; }), kind);
      };
      if (o.head) emit(o.head.map(h => typeof h === 'string' ? cap(h) : h), 'th');
      for (const r of rows) {
        const cells = r.cells || r;
        emit(cols.map((_, i) => cells[i]), 'row');
        if (r.sub) {
          const at = starts[flexIdx.length ? flexIdx[0] : 0];
          this.text(r.sub, r.subC || 'dim', at, 2);
        }
      }
      return this;
    }
    // [n) label ... note] menu lines
    menu(items, page, perPage) {
      const from = page * perPage, list = items.slice(from, from + perPage);
      this.table([{ w: 2, align: 'r' }, { flex: 1 }, { w: 7, align: 'r' }],
        list.map((m, i) => ({
          cells: [{ t: (i + 1) + ')', c: m.off ? 'dim' : 'key', pick: i, tip: m.off ? m.why : m.sub },
            { t: m.label, c: m.off ? 'dim pick' : 'pick', pick: i, tip: m.off ? m.why : m.sub }, { t: m.note || '', c: 'dim', pick: i }],
          sub: m.off && m.why ? m.why : m.sub, subC: m.off ? 'bad' : 'dim',
        })));
      return this;
    }
    text_() { return this.lines.map(l => l.segs.map(s => s.t).join('')).join('\n'); }
  }

  const esc = s => String(s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));
  function toHTML(doc) {
    return doc.lines.map(l => l.segs.map(s => {
      const cls = (s.c ? s.c : '') + (s.sel != null ? ' a' : '');
      const st = s.col ? ` style="color:${esc(s.col)}"` : '';
      const data = (s.sel != null ? ` data-sel="${s.sel}"` : '') + (s.pick != null ? ` data-pick="${s.pick}"` : '') + (s.tip ? ` title="${esc(s.tip)}"` : '');
      return cls.trim() || st || data ? `<span${cls.trim() ? ` class="${cls.trim()}"` : ''}${st}${data}>${esc(s.t)}</span>` : esc(s.t);
    }).join('')).join('\n');
  }

  // --- small helpers over the data -----------------------------------------------------------------
  const nz = v => v != null && v !== '';
  // a string by key, `fallback` (the raw id) when the key is missing
  const Lor = (L, k, fallback) => { const t = L(k); return t === k ? fallback : t; };
  const join = (a, sep) => (a || []).filter(nz).join(sep || ', ');
  const sexAge = (sex, age) => `${sex === 'f' ? '♀' : sex === 'm' ? '♂' : ''}${age != null ? Math.floor(age) : ''}`;
  // LR-370: ♀/♂ coloured apart (.sex-f / .sex-m in ascii.css)
  const sexC = sex => (sex === 'f' ? 'sex-f' : sex === 'm' ? 'sex-m' : 'dim');
  const AXES = ['affinity', 'trust', 'familiarity', 'respect', 'fear', 'enmity', 'attraction', 'debt'];

  // --- panels ------------------------------------------------------------------------------------
  // 1: the person's card (/api/state sel or me_card)
  function person(d, L, W) {
    const doc = new Doc(W);
    if (!d) return doc.text(L('ui2d.ascii.no_one'), 'dim');
    doc.title(d.name, sexAge(d.sex, d.age), d.id);
    doc.text(join([d.spn, d.famName || d.famn, d.occn, d.roleName], ' · '), 'dim');
    if (!d.alive) doc.text(L('ui2d.ascii.dead', { cause: d.cause || '' }), 'bad');
    // one bar column for the body and the needs: the bars stand under each other
    const bw = Math.max(6, Math.min(30, W - 16 - 5 - 1 - 3));
    const barCols = [{ flex: 1, min: 12 }, { w: bw }, { w: 5, align: 'r' }, { w: 1 }];
    doc.h(L('ui2d.ascii.sec.body'), d.winded ? L('ui2d.ascii.winded') : '');
    const stamina = d.stamina_max ? d.stamina / d.stamina_max : 0;
    doc.table(barCols, [
      [cap(L('ui2d.ascii.hp')), { t: bar(d.hp, bw), c: tone(d.hp) }, pct(d.hp), ''],
      [cap(L('ui2d.ascii.blood')), { t: bar(d.blood, bw), c: tone(d.blood) }, pct(d.blood), ''],
      [cap(L('ui2d.ascii.stamina')), { t: bar(stamina, bw), c: tone(stamina) }, pct(stamina), ''],
      [cap(L('ui2d.ascii.fatigue')), { t: bar(d.fatigue, bw), c: tone(d.fatigue, true) }, pct(d.fatigue), ''],
      [cap(L('ui2d.ascii.mood')), { t: signedBar(d.mood, bw), c: toneSigned(d.mood) }, num(d.mood), ''],
    ]);
    doc.h(L('ui2d.ascii.sec.doing'));
    doc.kv(L('ui2d.ascii.doing'), d.act || '—', 9);
    doc.kv(L('ui2d.ascii.goal'), d.goal || '—', 9);
    if (d.plan && d.plan.length) doc.kv(L('ui2d.ascii.plan'), d.plan.join(' → '), 9);
    if (d.tiers && d.tiers.length) {
      doc.h(L('ui2d.ascii.needs'));
      const needs = new Map((d.needs || []).map(n => [n.id, n]));
      const rows = [];
      for (const t of d.tiers) {
        rows.push([{ t: t.name, c: 'th' }, { t: bar(t.sat, bw), c: tone(t.sat) }, pct(t.sat), '']);
        for (const id of t.needs) {
          const n = needs.get(id);
          if (n) rows.push(['  ' + n.name, { t: bar(n.v, bw), c: tone(n.v) }, pct(n.v), n.crit != null && n.v < n.crit ? { t: '!', c: 'bad' } : '']);
        }
      }
      doc.table(barCols, rows);
    }
    if (d.moodlets && d.moodlets.length) {
      doc.h(L('ui2d.ascii.moodlets'));
      doc.table([{ w: 5, align: 'r' }, { flex: 1 }, { w: 6, align: 'r' }],
        d.moodlets.slice(0, 12).map(m => [{ t: num(m.v, 1), c: m.v >= 0 ? 'good' : 'bad' }, m.name, { t: m.h > 0 ? m.h + L('ui2d.ascii.h') : '', c: 'dim' }]));
    }
    if (d.wounds && d.wounds.length) {
      doc.h(L('ui2d.ascii.wounds'));
      doc.table([{ flex: 1 }, { flex: 1 }, { w: 1 }], d.wounds.map(w => [w.zone, { t: w.sev, c: 'warn' }, w.bleeding ? { t: '♦', c: 'bad' } : '']));
    }
    doc.h(L('ui2d.ascii.sec.self'));
    doc.kv(L('ui2d.ascii.traits'), d.traits, 9);
    doc.kv(L('ui2d.ascii.skills'), (d.skills || []).map(s => `${s.name} ${Math.round(s.v * 100)}`), 9);
    doc.kv(L('ui2d.ascii.worn'), (d.worn || []).map(w => w.name), 9, 'dim');
    doc.kv(L('ui2d.ascii.inv'), (d.inv || []).map(i => i.name + (i.n > 1 ? ' ×' + i.n : '')), 9, 'dim');
    return doc;
  }

  // 2: the mind (/api/ascii/mind): the goal, the HTN choice, the plan, the queue, the trace
  function mind(m, L, W) {
    const doc = new Doc(W);
    if (!m) return doc.text(L('ui2d.ascii.no_one'), 'dim');
    doc.title(m.name, m.fsm && m.fsm.state ? L('ui2d.ascii.fsm') + ': ' + m.fsm.state : '', m.id);
    doc.h(L('ui2d.ascii.goal'));
    if (m.goal) {
      doc.text(m.goal.name + (m.goal.target ? ' → ' + m.goal.target : ''), 'hi');
      doc.table([{ w: 10 }, { flex: 1 }], [
        [{ t: L('ui2d.ascii.source'), c: 'label' }, Lor(L, 'ui2d.ascii.src.' + m.goal.source, m.goal.source)],
        [{ t: cap(L('ui2d.ascii.score')), c: 'label' }, (Number(m.goal.score) || 0).toFixed(3)],
        [{ t: L('ui2d.ascii.started'), c: 'label' }, m.goal.started],
      ]);
    } else doc.text('—', 'dim');
    if (m.suspended) doc.text(L('ui2d.ascii.suspended'), 'warn');
    if (m.methods && m.methods.length) { doc.h(L('ui2d.ascii.methods')); doc.text(m.methods.join(' › '), 'dim', 1, 2); }
    doc.h(L('ui2d.ascii.plan'), m.plan.length ? String(m.plan.length) : '');
    if (!m.plan.length) doc.text('—', 'dim');
    else doc.table([{ w: 1 }, { w: 2, align: 'r' }, { flex: 2 }, { flex: 1 }],
      m.plan.map((a, i) => [{ t: a.now ? '▶' : '', c: 'hi' }, { t: String(i + 1), c: 'dim' }, { t: a.name, c: a.now ? 'hi' : '' }, { t: a.target || '', c: 'dim' }]));
    if (m.fsm && (m.fsm.act || m.fsm.target)) doc.kv(L('ui2d.ascii.doing'), (m.fsm.act || '') + (m.fsm.target ? ' → ' + m.fsm.target : ''), 9);
    if (m.queue && m.queue.length) {
      doc.h(L('ui2d.ascii.queue'), String(m.queue.length));
      doc.table([{ flex: 2 }, { w: 4, align: 'r' }, { flex: 1 }], m.queue.map(q => ({
        cells: [q.name, { t: (Number(q.priority) || 0).toFixed(2), c: 'dim' }, { t: q.target || '', c: 'dim' }],
        sub: join([q.reason, q.source], ' · '),
      })), { head: [L('ui2d.ascii.col.task'), L('ui2d.ascii.col.prio'), L('ui2d.ascii.col.whom')] });
    }
    if (m.fail) { doc.h(L('ui2d.ascii.fail')); doc.text(m.fail, 'bad', 1, 2); }
    doc.h(L('ui2d.ascii.trace'));
    if (!m.trace.length) doc.text('—', 'dim');
    else doc.table([{ w: 5 }, { w: 7 }, { flex: 1 }], m.trace.map(t =>
      [{ t: t.t, c: 'dim' }, { t: Lor(L, 'ui2d.ascii.layer.' + t.layer, t.layer), c: 'layer-' + t.layer }, { t: t.text, wrap: true }]));
    return doc;
  }

  // 3: relations (/api/sheet relations): grouped, the main axes as bars, memories under
  function relations(d, L, W) {
    const doc = new Doc(W);
    if (!d) return doc.text(L('ui2d.ascii.no_one'), 'dim');
    const rel = (d.relations || []).slice();
    doc.title(d.name, L('ui2d.ascii.rel_n', { n: rel.length }), d.id);
    const fam = r => (r.axes || {}).familiarity || 0;
    rel.sort((a, b) => fam(b) - fam(a));
    const groups = [];
    for (const r of rel) {
      const g = r.group || 'other';
      let e = groups.find(x => x.g === g);
      if (!e) groups.push(e = { g, list: [] });
      e.list.push(r);
    }
    const bw = W >= 70 ? 7 : 5;
    const cols = [{ flex: 2, min: 10 }, { flex: 1, min: 6 }, { w: bw }, { w: bw }, { w: bw }];
    const head = [L('ui2d.ascii.col.who'), L('ui2d.ascii.col.kin'), fit(L((bw < 7 ? 'ui2d.ascii.axs.' : 'ui2d.ascii.ax.') + 'affinity'), bw), fit(L((bw < 7 ? 'ui2d.ascii.axs.' : 'ui2d.ascii.ax.') + 'trust'), bw), fit(L((bw < 7 ? 'ui2d.ascii.axs.' : 'ui2d.ascii.ax.') + 'familiarity'), bw)];
    for (const g of groups) {
      doc.h(Lor(L, 'ui2d.ascii.group.' + g.g, g.g), String(g.list.length));
      doc.table(cols, g.list.slice(0, 24).map(r => {
        const ax = r.axes || {};
        const extra = AXES.slice(3).filter(k => Math.abs(ax[k] || 0) >= 0.05).map(k => `${L('ui2d.ascii.ax.' + k)} ${num(ax[k])}`);
        const mem = (r.mem || []).slice(0, 2).map(x => '«' + x.text + '»');
        const doing = r.act || r.goal;
        return {
          cells: [{ t: (r.alive === false ? '† ' : '') + r.name, c: r.alive === false ? 'dim' : 'name grp-' + g.g, sel: r.id }, { t: join(r.kin), c: 'dim' },
            { t: signedBar(ax.affinity, bw), c: toneSigned(ax.affinity), tip: `${L('ui2d.ascii.ax.affinity')} ${num(ax.affinity)}` },
            { t: bar(ax.trust, bw), c: tone(ax.trust), tip: `${L('ui2d.ascii.ax.trust')} ${num(ax.trust)}` },
            { t: bar(ax.familiarity, bw), c: 'dim', tip: `${L('ui2d.ascii.ax.familiarity')} ${num(ax.familiarity)}` }],
          sub: join([doing ? '· ' + doing : '', join(extra), join(mem, ' ')], '  '),
        };
      }), { head });
    }
    return doc;
  }

  // 4: the journal (/api/duties)
  function duties(d, L, W) {
    const doc = new Doc(W);
    doc.h(d && d.title ? d.title : L('ui2d.ascii.tab.duties'));
    const list = (d && d.duties) || [];
    if (!list.length) doc.text(d && d.empty ? d.empty : '—', 'dim');
    for (const e of list) {
      doc.table([{ w: 1 }, { flex: 1 }, { w: Math.min(16, Math.floor(W / 3)), align: 'r' }],
        [[{ t: '•', c: 'hi' }, { t: e.whose_name || '', c: 'dim' }, { t: e.term || '', c: /overdue|просроч/i.test(e.term || '') ? 'bad' : 'dim' }]]);
      doc.text(e.text, '', 2);
    }
    if (d && d.log && d.log.length) {
      doc.h(L('ui2d.ascii.log'));
      doc.table([{ w: 5 }, { w: 5 }, { flex: 1 }], d.log.slice(0, 30).map(e => [{ t: L('ui2d.ascii.d', { d: e.day }), c: 'dim' }, { t: e.t, c: 'dim' }, { t: e.text, wrap: true }]));
    }
    return doc;
  }

  // 5: the chronicle (/api/chronicle list, newest first)
  function chronicle(list, L, W) {
    const doc = new Doc(W);
    doc.h(L('ui2d.ascii.tab.chron'), String((list || []).length));
    const rows = (list || []).slice(-80).reverse();
    if (!rows.length) doc.text('—', 'dim');
    doc.table([{ w: 5 }, { w: 5 }, { flex: 1 }], rows.map(e => [{ t: L('ui2d.ascii.d', { d: e.day }), c: 'dim' }, { t: e.t, c: 'dim' }, { t: e.text, wrap: true }]));
    return doc;
  }

  // 6: the people of the map, nearest first
  function people(state, me, sel, L, W) {
    const doc = new Doc(W);
    const list = ((state && state.people) || []).filter(p => !p.sp && p.alive);
    const mp = list.find(p => p.id === me);
    const dist = p => (mp ? Math.hypot(p.x - mp.x, p.y - mp.y) : 0);
    list.sort((a, b) => dist(a) - dist(b));
    doc.h(L('ui2d.ascii.tab.people'), String(list.length));
    doc.table([{ flex: 3, min: 10 }, { w: 3, align: 'r' }, { w: 5, align: 'r' }, { flex: 2, min: 6 }],
      list.map(p => [{ t: (p.id === me ? '@ ' : '') + p.name, c: p.id === sel ? 'hi' : 'name', sel: p.id }, { t: sexAge(p.sex, p.age), c: sexC(p.sex) },
        { t: mp ? Math.round(dist(p)) + L('ui2d.ascii.m') : '', c: 'dim' }, { t: p.act || p.goal || L('ui2d.ascii.idle'), c: p.act || p.goal ? '' : 'dim' }]),
      { head: [L('ui2d.ascii.col.who'), '', L('ui2d.ascii.col.dist'), L('ui2d.ascii.doing')] });
    return doc;
  }

  // 7: what the led person and kin know of another (/api/inspect)
  function knows(d, L, W) {
    const doc = new Doc(W);
    if (!d || !d.id) return doc.text(L('ui2d.ascii.knows_hint'), 'dim');
    doc.title(d.name, sexAge(d.sex, (d.fields || {}).age), d.id);
    doc.text(join([d.speciesName, d.stage, d.act], ' · '), 'dim');
    const bw = Math.max(6, Math.min(12, Math.floor((W - 28) / 2)));
    doc.h(L('ui2d.ascii.sec.acquaint'));
    doc.table([{ w: 11 }, { w: bw }, { flex: 1 }], [[L('ui2d.ascii.know'), { t: bar(d.know, bw), c: tone(d.know) }, pct(d.know)]]);
    doc.kv(L('ui2d.ascii.common'), d.common, 11, 'good');
    const mine = d.mine || {};
    const rows = AXES.filter(k => k in mine).map(k => [L('ui2d.ascii.ax.' + k),
      k === 'affinity' ? { t: signedBar(mine[k], bw), c: toneSigned(mine[k]) } : { t: bar(mine[k], bw), c: k === 'fear' || k === 'enmity' ? tone(mine[k], true) : 'dim' }, num(mine[k])]);
    if (rows.length) { doc.h(L('ui2d.ascii.sec.mine')); doc.table([{ w: 11 }, { w: bw }, { flex: 1 }], rows); }
    const f = d.fields || {};
    doc.h(L('ui2d.ascii.sec.known'));
    doc.kv(L('ui2d.ascii.culture'), f.culture && f.culture.name, 11);
    doc.kv(L('ui2d.ascii.faith'), f.faith && (f.faith.name + (f.faith.piety != null ? ' · ' + L('ui2d.ascii.piety') + ' ' + pct(f.faith.piety) : '')), 11);
    doc.kv(L('ui2d.ascii.home'), typeof f.home === 'object' && f.home ? f.home.name : f.home, 11);
    doc.kv(L('ui2d.ascii.house'), typeof f.house === 'object' && f.house ? f.house.name : f.house, 11);
    doc.kv(L('ui2d.ascii.mood'), typeof f.mood === 'object' && f.mood ? f.mood.name || f.mood.word : f.mood, 11);
    doc.kv(L('ui2d.ascii.traits'), (f.traits || []).map(t => t.name + (t.sure ? '' : '?')), 11);
    const lvlRows = list => list.map(a => [a.name, { t: a.known === false ? '?'.repeat(bw) : bar(a.v, bw), c: a.known === false ? 'dim' : tone(a.v) }, { t: a.sure ? '' : '?', c: 'warn' }]);
    if ((f.attrs || []).length) { doc.h(L('ui2d.ascii.attrs')); doc.table([{ flex: 1, min: 10 }, { w: bw }, { w: 1 }], lvlRows(f.attrs)); }
    if ((f.skills || []).length) { doc.h(L('ui2d.ascii.skills')); doc.table([{ flex: 1, min: 10 }, { w: bw }, { w: 1 }], lvlRows(f.skills)); }
    if ((f.relations || []).length) {
      doc.h(L('ui2d.ascii.sec.their'));
      doc.table([{ flex: 1 }, { w: bw }], f.relations.map(r => [{ t: r.name, c: 'name', sel: r.id }, { t: signedBar(r.v, bw), c: toneSigned(r.v) }]));
    }
    if ((d.memories || []).length) {
      doc.h(L('ui2d.ascii.sec.memories'));
      doc.table([{ w: 5 }, { flex: 1 }, { flex: 2 }], d.memories.map(m => [{ t: L('ui2d.ascii.d', { d: m.day }), c: 'dim' }, { t: m.by || L('ui2d.ascii.you_said'), c: 'dim', wrap: true },
        { t: m.text, c: m.v > 0.05 ? 'good' : m.v < -0.05 ? 'bad' : '', wrap: true }]));
    }
    return doc;
  }

  // 8: the settlement (/api/settle)
  function settle(s, L, W) {
    const doc = new Doc(W);
    if (!s || !s.name) return doc.text('—', 'dim');
    doc.title(s.name, s.gov_type);
    if (s.about) doc.text(s.about, 'dim');
    const bw = Math.max(6, Math.min(12, Math.floor((W - 28) / 2)));
    if (s.mood) {
      doc.h(L('ui2d.ascii.mood'), s.mood.word);
      doc.table([{ flex: 1 }, { w: bw }, { w: 5, align: 'r' }], [[L('ui2d.ascii.mood'), { t: signedBar(s.mood.v, bw), c: toneSigned(s.mood.v) }, num(s.mood.v)]]);
      doc.table([{ w: 5, align: 'r' }, { flex: 1 }], (s.mood.items || []).map(i => [{ t: num(i.v, 0), c: i.v >= 0 ? 'good' : 'bad' }, i.n]));
    }
    if (s.people) {
      doc.h(L('ui2d.ascii.sec.people'), String(s.people.n));
      const p = s.people;
      doc.table([{ flex: 1 }, { w: 6, align: 'r' }], [[L('ui2d.ascii.families'), p.families], [L('ui2d.ascii.free'), p.free], [L('ui2d.ascii.deps'), p.deps], [L('ui2d.ascii.strangers'), p.strangers]]
        .filter(r => r[1] != null).map(r => [r[0], String(r[1])]));
    }
    if ((s.powers || []).length) {
      doc.h(L('ui2d.ascii.sec.power'));
      for (const p of s.powers) { doc.text(p.n, 'hi', 1, 2); if (p.d) doc.text(p.d, 'dim', 3, 0); }
    }
    if (s.office_name) {
      doc.h(L('ui2d.ascii.sec.office'));
      doc.text(s.office_name + (s.influence != null ? ' · ' + L('ui2d.ascii.influence') + ' ' + s.influence : ''), 'hi', 1, 2);
      if (s.office_note) doc.text(s.office_note, 'dim', 1, 2);
    }
    if ((s.stores || []).length) {
      doc.h(L('ui2d.ascii.sec.stores'));
      doc.table([{ flex: 1 }, { w: bw }, { w: 9, align: 'r' }], s.stores.map(x => [x.n, { t: bar(x.pct, bw), c: tone(x.pct) }, { t: x.v, c: 'dim' }]));
    }
    if ((s.props || []).length) {
      doc.h(L('ui2d.ascii.sec.props'), String(s.props.length));
      for (const p of s.props) {
        doc.table([{ flex: 1 }, { w: bw }, { w: 4, align: 'r' }], [[{ t: p.n, c: 'hi' }, { t: bar((p.ch || 0) / 100, bw), c: tone((p.ch || 0) / 100) }, Math.round(p.ch || 0) + '%']]);
        doc.text(join([p.by, p.to, p.due], ' · '), 'dim', 2);
        for (const f of p.factors || []) doc.table([{ w: 2 }, { w: 4, align: 'r' }, { flex: 1 }], [['', { t: f.v, c: f.good ? 'good' : 'bad' }, f.n]]);
      }
    }
    if ((s.events || []).length) {
      doc.h(L('ui2d.ascii.sec.events'));
      for (const e of s.events) { doc.text(e.n, e.col === 'warn' ? 'warn' : 'hi', 1, 2); if (e.d) doc.text(e.d, 'dim', 3, 0); }
    }
    if ((s.ladder || []).length) {
      doc.h(L('ui2d.ascii.sec.ladder'));
      for (const st of s.ladder) {
        doc.text(st.n, 'hi', 1, 2);
        if (st.d) doc.text(st.d, 'dim', 3, 0);
        doc.table([{ w: 3 }, { flex: 1 }, { flex: 1 }], (st.items || []).map(i => ['', i.n, { t: i.m || '', c: 'dim' }]));
      }
    }
    if ((s.zones || []).length) {
      doc.h(L('ui2d.ascii.sec.zones'), String(s.zones.length));
      const by = new Map();
      for (const z of s.zones) by.set(z.tname || z.type, (by.get(z.tname || z.type) || 0) + 1);
      doc.table([{ flex: 1 }, { w: 4, align: 'r' }], [...by].map(([n, k]) => [n, String(k)]));
    }
    return doc;
  }

  // 9: the dynasty (/api/dynasty)
  function dynasty(d, L, W) {
    const doc = new Doc(W);
    if (!d || !d.name) return doc.text('—', 'dim');
    doc.title(d.name, join([d.cultureName, d.faithName], ' · '));
    doc.kv(L('ui2d.ascii.founder'), d.founder, 11, 'dim');
    doc.table([{ flex: 1 }, { w: 6, align: 'r' }], [[L('ui2d.ascii.alive_n'), d.alive], [L('ui2d.ascii.dead_n'), d.dead], [L('ui2d.ascii.grown_n'), d.grown],
      [L('ui2d.ascii.kids_n'), d.kids], [L('ui2d.ascii.purse'), Math.round(d.purse || 0)], [L('ui2d.ascii.renown'), Math.round(d.renown || 0)]].map(r => [r[0], String(r[1] == null ? '—' : r[1])]));
    doc.h(L('ui2d.ascii.sec.members'), String((d.members || []).length));
    const bw = 6;
    doc.table([{ flex: 3, min: 12 }, { w: 3, align: 'r' }, { flex: 1, min: 6 }, { w: bw }, { flex: 2, min: 6 }],
      (d.members || []).map(m => [{ t: (m.id === d.me ? '@ ' : m.id === d.heir ? '♛ ' : '') + (m.alive ? '' : '† ') + m.name, c: m.alive ? 'name' : 'dim', sel: m.id },
        { t: sexAge(m.sex, m.age), c: sexC(m.sex) }, { t: join(m.kin), c: 'dim' }, { t: bar(m.hp, bw), c: tone(m.hp) }, { t: m.act || m.goal || '', c: '', wrap: true }]),
      { head: [L('ui2d.ascii.col.who'), '', L('ui2d.ascii.col.kin'), L('ui2d.ascii.hp_s'), L('ui2d.ascii.doing')] });
    if (d.law) { doc.h(L('ui2d.ascii.sec.law')); doc.text(d.law.text, '', 1, 0); if (d.law.funeral) doc.kv(L('ui2d.ascii.funeral'), d.law.funeral, 11, 'dim'); }
    if ((d.candidates || []).length) {
      doc.h(L('ui2d.ascii.sec.heirs'));
      for (const c of d.candidates) {
        doc.table([{ flex: 2 }, { w: 3, align: 'r' }, { w: bw }, { w: 4, align: 'r' }],
          [[{ t: c.name, c: c.standing === 'law' ? 'hi' : 'name', sel: c.id }, { t: sexAge(c.sex, c.age), c: sexC(c.sex) }, { t: bar(c.support, bw), c: tone(c.support) }, pct(c.support)]]);
        doc.text(join([c.kin, c.standingName], ' · '), 'dim', 2);
        for (const p of c.points || []) doc.table([{ w: 2 }, { w: 1 }, { flex: 1 }], [['', { t: p.m, c: p.tone === 'good' ? 'good' : p.tone === 'bad' ? 'bad' : 'magic' }, p.text]]);
      }
    }
    if (d.legacy) {
      doc.h(L('ui2d.ascii.sec.legacy'));
      for (const k of ['blood', 'seat', 'allies', 'feud', 'funeral']) doc.kv(L('ui2d.ascii.legacy.' + k), d.legacy[k], 11);
    }
    if ((d.log || []).length) {
      doc.h(L('ui2d.ascii.log'));
      doc.table([{ w: 5 }, { w: 5 }, { flex: 1 }], d.log.slice(-20).reverse().map(e => [{ t: L('ui2d.ascii.d', { d: e.day }), c: 'dim' }, { t: e.t, c: 'dim' }, { t: e.text, wrap: true }]));
    }
    return doc;
  }

  // 0: the legend of the map (frame.legend) and the fixed glyphs, two columns
  function legend(frame, fixed, L, W, PAL) {
    const doc = new Doc(W);
    const items = ((frame && frame.legend) || []).map(g => ({ g: g.g, n: g.n, col: (PAL || {})[g.c] })).concat(fixed || []);
    doc.h(L('ui2d.ascii.legend'), String(items.length));
    const per = W >= 60 ? 2 : 1;
    const cols = [];
    for (let i = 0; i < per; i++) cols.push({ w: 1 }, { flex: 1 });
    const rows = [];
    for (let i = 0; i < items.length; i += per) {
      const r = [];
      for (let k = 0; k < per; k++) { const it = items[i + k]; r.push(it ? { t: it.g, c: 'glyph', col: it.col } : '', it ? it.n : ''); }
      rows.push(r);
    }
    doc.table(cols, rows, { gap: 1 });
    // the glyph's own colour (the map's palette) goes as an inline style the page reads from `col`
    return doc;
  }

  // the act menu (/api/acts → items) and the talk (/api/talk)
  function menuPanel(title, items, page, perPage, L, W) {
    const doc = new Doc(W);
    const pages = Math.max(1, Math.ceil(items.length / perPage));
    doc.h(title, pages > 1 ? L('ui2d.ascii.menu_pages', { p: page + 1, n: pages }) : String(items.length));
    if (!items.length) doc.text(L('ui2d.ascii.no_acts'), 'dim');
    doc.menu(items, page, perPage);
    return doc;
  }
  function talk(d, items, page, perPage, me, L, W) {
    const doc = new Doc(W);
    if (!d || !d.ok) return doc.text(d && d.reason ? d.reason : L('ui2d.ascii.no_talk'), 'dim');
    const tn = (d.tones || []).find(t => t.id === d.tone);
    doc.title(d.them.name, L('ui2d.ascii.tone') + ': ' + (tn ? tn.name : d.tone || ''), d.them.id);
    doc.text(L('ui2d.ascii.tone_keys'), 'dim');
    const rel = d.rel || {}, bw = 7;
    const rows = AXES.filter(k => k in rel).map(k => [(d.rel_names && d.rel_names[k]) || L('ui2d.ascii.ax.' + k),
      k === 'affinity' ? { t: signedBar(rel[k], bw), c: toneSigned(rel[k]) } : { t: bar(rel[k], bw), c: k === 'fear' || k === 'enmity' ? tone(rel[k], true) : 'dim' }, num(rel[k])]);
    if (rows.length) { doc.h(L('ui2d.ascii.sec.their_view')); doc.table([{ flex: 1 }, { w: bw }, { w: 5, align: 'r' }], rows); }
    doc.h(L('ui2d.ascii.sec.said'));
    const lines = (d.lines || []).slice(-8);
    if (!lines.length) doc.text('—', 'dim');
    for (const l of lines) {
      const who = l.who === me ? L('ui2d.ascii.you_said') : d.them.name;
      doc.table([{ flex: 1 }, { w: 5, align: 'r' }], [[{ t: who, c: l.who === me ? 'hi' : 'name' }, { t: l.t || '', c: 'dim' }]]);
      doc.text(l.text, '', 2);
    }
    if (d.aside) doc.text('(' + d.aside + ')', 'dim', 2);
    const pages = Math.max(1, Math.ceil(items.length / perPage));
    doc.h(L('ui2d.ascii.sec.say'), pages > 1 ? L('ui2d.ascii.menu_pages', { p: page + 1, n: pages }) : '');
    doc.menu(items, page, perPage);
    return doc;
  }

  const api = { width, fit, pad, wrap, bar, signedBar, Doc, toHTML, person, mind, relations, duties, chronicle, people, knows, settle, dynasty, legend, menuPanel, talk };
  if (typeof module !== 'undefined' && module.exports) module.exports = api;
  else root.AsciiPanels = api;
})(typeof window !== 'undefined' ? window : this);

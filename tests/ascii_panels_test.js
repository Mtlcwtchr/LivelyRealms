// LR-369: the ASCII client's panels (tools/game_2d/web/ascii_panels.js) rendered from real answers of the
// routes (tests/data/ascii, taken from a running lr_game_2d) at several panel widths: every line fits the
// width, ruled headers and table rows fill it exactly, every table cell starts at its column and is its
// column's width (the columns line up), no raw loc key, "undefined" or "NaN" shows, and what the data
// holds is on screen. Also the client's strings: every ui2d.ascii key the pages name is in ru and en.
//   node tests/ascii_panels_test.js [repo root]
'use strict';
const fs = require('fs');
const path = require('path');

const root = path.resolve(process.argv[2] || path.join(__dirname, '..'));
const P = require(path.join(root, 'tools/game_2d/web/ascii_panels.js'));
const data = n => JSON.parse(fs.readFileSync(path.join(root, 'tests/data/ascii', n + '.json'), 'utf8'));
const locOf = lang => Object.assign({},
  ...['ui2d.json', 'ui2d_ascii.json'].map(f => JSON.parse(fs.readFileSync(path.join(root, 'content/loc', lang, f), 'utf8'))));

let failures = 0, checks = 0;
const fail = msg => { failures++; if (failures <= 40) console.log('  FAIL ' + msg); };
const check = (cond, msg) => { checks++; if (!cond) fail(msg); };

function makeL(loc) {
  return (k, args) => {
    let s = loc[k] != null ? loc[k] : k;
    if (args) for (const [a, v] of Object.entries(args)) s = s.split('{' + a + '}').join(v);
    return s;
  };
}

const RAW_KEY = /\b(ui2d|hud|obs|memory|ambient|trace|interaction|goal)\.[a-z0-9_]+(\.[a-z0-9_]+)*\b/;
function checkDoc(name, doc, W) {
  const where = `${name} @${W}`;
  doc.lines.forEach((l, i) => {
    const text = l.segs.map(s => s.t).join('');
    const w = P.width(text);
    check(w <= W, `${where} line ${i} is ${w} wide: "${text}"`);
    if (l.meta && ['h', 'title', 'th', 'row'].includes(l.meta.kind)) check(w === W, `${where} line ${i} (${l.meta.kind}) is ${w}, not ${W}: "${text}"`);
    check(!/undefined|NaN|\[object|\bnull\b/.test(text), `${where} line ${i} shows a hole: "${text}"`);
    check(!RAW_KEY.test(text), `${where} line ${i} shows a raw key: "${text}"`);
    if (l.meta && (l.meta.kind === 'row' || l.meta.kind === 'th')) {
      let x = 0;
      for (const s of l.segs) {
        if (s.ci != null) {
          check(x === l.meta.cols[s.ci], `${where} line ${i} cell ${s.ci} starts at ${x}, its column at ${l.meta.cols[s.ci]}`);
          check(P.width(s.t) === l.meta.ws[s.ci], `${where} line ${i} cell ${s.ci} is ${P.width(s.t)} wide, its column ${l.meta.ws[s.ci]}`);
        }
        x += P.width(s.t);
      }
    }
  });
  const html = P.toHTML(doc);
  check(!/<script|undefined/.test(html), `${where} html`);
  return doc.lines.map(l => l.segs.map(s => s.t).join('')).join('\n');
}

// --- the bars ---------------------------------------------------------------------------------------
for (const n of [4, 5, 7, 10]) for (const v of [-2, -1, -0.3, 0, 0.33, 0.5, 1, 2, NaN, undefined]) {
  check(P.width(P.bar(v, n)) === n, `bar(${v}, ${n})`);
  const sb = P.signedBar(v, n);
  check(P.width(sb) === n && sb.split('│').length === 2, `signedBar(${v}, ${n}) = ${sb}`);
}
check(P.bar(0.5, 10) === '█████░░░░░', 'bar half');
check(P.signedBar(1, 7) === '░░░│███' && P.signedBar(-1, 7) === '███│░░░' && P.signedBar(0, 7) === '░░░│░░░', 'signed bar ends');
// wrap never makes a line wider than asked, and loses no word
for (const w of [5, 12, 30]) {
  const t = 'Очаг наследует старший сын; названный главой наследник важнее. Дочь не наследует, вдова лишь опекает. Сверхдлинноесловобезпробелов';
  const lines = P.wrap(t, w);
  check(lines.every(l => P.width(l) <= w), `wrap ${w}`);
  check(lines.join('').replace(/\s/g, '') === t.replace(/\s/g, ''), `wrap ${w} keeps the words`);
}

// --- the panels from real answers ------------------------------------------------------------------
const state = data('state'), mind = data('mind'), sheet = data('sheet'), duties = data('duties'), inspect = data('inspect');
const settle = data('settle'), dynasty = data('dynasty'), talk = data('talk'), acts = data('acts'), chron = data('chronicle');
const me = state.me, sel = state.sel && state.sel.id;
const actItems = acts.map(a => ({ label: a.name, note: a.minutes + 'м', off: !a.can, why: a.why, sub: (a.gains || []).join(', ') }));
const talkItems = (talk.topics || []).map(t => ({ label: t.label })).concat(...(talk.spheres || []).map(s => s.acts.map(a => ({ label: s.name + ' · ' + a.name, note: a.chance != null ? Math.round(a.chance * 100) + '%' : '' }))));
const frame = { legend: [{ g: '♣', c: 'G', n: 'дерево' }, { g: 'h', c: 'y', n: 'куры' }] };

for (const lang of ['ru', 'en']) {
  const L = makeL(locOf(lang));
  const fixed = L('ui2d.ascii.legend_fixed').split(' · ').map(x => ({ g: Array.from(x)[0], n: Array.from(x).slice(2).join('') }));
  for (const W of [36, 46, 58, 72, 100]) {
    const out = {
      person: checkDoc('person', P.person(state.sel, L, W), W),
      me: checkDoc('me', P.person(state.me_card, L, W), W),
      mind: checkDoc('mind', P.mind(mind, L, W), W),
      rel: checkDoc('relations', P.relations(sheet, L, W), W),
      duties: checkDoc('duties', P.duties(duties, L, W), W),
      chron: checkDoc('chronicle', P.chronicle(chron.list, L, W), W),
      people: checkDoc('people', P.people(state, me, sel, L, W), W),
      knows: checkDoc('knows', P.knows(inspect, L, W), W),
      settle: checkDoc('settle', P.settle(settle, L, W), W),
      dynasty: checkDoc('dynasty', P.dynasty(dynasty, L, W), W),
      legend: checkDoc('legend', P.legend(frame, fixed, L, W, { G: '#4c8a34', y: '#e8c040' }), W),
      acts: checkDoc('acts', P.menuPanel(L('ui2d.ascii.tab.acts'), actItems, 0, 9, L, W), W),
      talk: checkDoc('talk', P.talk(talk, talkItems, 0, 9, me, L, W), W),
      empty: checkDoc('empty', P.person(null, L, W), W) + checkDoc('empty mind', P.mind(null, L, W), W),
    };
    // LR-370: every menu row on the page carries its index for a click, the first page 0..8
    {
      const html = P.toHTML(P.menuPanel(L('ui2d.ascii.tab.acts'), actItems, 0, 9, L, W));
      const picks = new Set([...html.matchAll(/data-pick="(\d+)"/g)].map(m => Number(m[1])));
      const want = Math.min(9, actItems.length);
      check(picks.size === want && [...picks].every(i => i >= 0 && i < want), `acts: ${picks.size} clickable rows of ${want} at W=${W}`);
      const off = actItems.slice(0, 9).find(m => m.off && m.why);
      if (off) check(html.includes(`title="${off.why.replace(/&/g, '&amp;').replace(/"/g, '&quot;').replace(/</g, '&lt;').replace(/>/g, '&gt;')}"`), `acts: a closed act tells why on hover`);
    }
    if (W === 100 && lang === 'ru') {
      // what the data holds is on screen (wide enough that nothing is cut)
      const flat = s => s.replace(/\s+/g, ' ');
      for (const n of state.sel.needs) check(out.person.includes(n.name), `person shows the need ${n.name}`);
      for (const t of mind.trace) check(flat(out.mind).includes(flat(t.text).slice(0, 30)), `mind shows the trace "${t.text}"`);
      for (const a of mind.plan) check(out.mind.includes(a.name), `mind shows the plan step ${a.name}`);
      for (const r of sheet.relations.slice(0, 10)) check(out.rel.includes(r.name), `relations show ${r.name}`);
      for (const p of state.people.filter(p => !p.sp && p.alive)) check(out.people.includes(p.name), `people show ${p.name}`);
      for (const m of dynasty.members) check(out.dynasty.includes(m.name), `dynasty shows ${m.name}`);
      for (const x of settle.stores) check(out.settle.includes(x.n), `settlement shows the store ${x.n}`);
      for (const m of inspect.memories) check(flat(out.knows).includes(flat(m.text).slice(0, 20)), `knows shows the memory "${m.text}"`);
      for (const e of chron.list.slice(-5)) check(flat(out.chron).includes(flat(e.text).slice(0, 30)), `chronicle shows "${e.text}"`);
      check(out.acts.includes(acts[0].name), 'the act menu shows the first act');
      // the person's bars line up: the bar column starts at one offset on every row of the body table
    }
  }
}

// --- the strings the pages name ------------------------------------------------------------------
const ru = locOf('ru'), en = locOf('en');
for (const k of Object.keys(ru)) if (k.startsWith('ui2d.ascii.')) check(k in en, `en lacks ${k}`);
for (const k of Object.keys(en)) if (k.startsWith('ui2d.ascii.')) check(k in ru, `ru lacks ${k}`);
for (const f of ['tools/game_2d/web/ascii.js', 'tools/game_2d/web/ascii_panels.js']) {
  const src = fs.readFileSync(path.join(root, f), 'utf8');
  for (const m of src.matchAll(/L\('(ui2d\.[a-z0-9_.]*[a-z0-9_])'/g)) check(m[1] in ru, `${f} names a missing key ${m[1]}`);
}

console.log(`${checks - failures}/${checks} checks passed`);
process.exit(failures ? 1 : 0);

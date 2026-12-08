// Граф контента LivelyRealms (LR-264): 3D «планетарная система».
// Скопления = верхние папки content/, звёзды = папки, планеты = коллекции (файл › ключ), спутники = записи с id.
import * as THREE from 'three';
import { OrbitControls } from './vendor/OrbitControls.js';

const $ = (s) => document.querySelector(s);
const el = (tag, attrs = {}, ...kids) => {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs)) {
    if (k === 'class') e.className = v;
    else if (k.startsWith('on')) e.addEventListener(k.slice(2), v);
    else if (v !== undefined && v !== null && v !== false) e.setAttribute(k, v === true ? '' : v);
  }
  for (const k of kids.flat()) if (k !== null && k !== undefined) e.append(k.nodeType ? k : document.createTextNode(String(k)));
  return e;
};
const esc = (s) => String(s);

// ------------------------------------------------------------------ данные
let G = null;           // ответ /api/graph
let N = [];             // записи: {i, id, c, path}
let C = [];             // коллекции + recs
let clusters = [];      // [{name, systems:[{dir, colls:[]}]}]
let outE = [], inE = [];
let byId = new Map();
const hidden = new Set();     // скрытые скопления (верхние папки)
const expand = new Map();     // коллекция -> множитель разлёта спутников
let sel = null;               // {t:'rec', n} | {t:'coll', c}
let nb = null;                // Set записей окрестности
let cur = null;               // данные выбранной записи с сервера
let tab = 'fields';

async function api(path, body) {
  const r = await fetch(path, body === undefined ? {} : {
    method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) });
  const j = await r.json();
  if (!r.ok || j.ok === false) throw new Error(j.error || r.statusText);
  return j;
}

function topOf(file) { const p = file.split('/'); return p.length > 1 ? p[0] : '(корень)'; }

function ingest(g) {
  G = g;
  C = g.colls.map((c) => ({ ...c, recs: [] }));
  N = g.nodes.map(([id, c, path], i) => { C[c].recs.push(i); return { i, id, c, path }; });
  outE = N.map(() => []); inE = N.map(() => []);
  g.edges.forEach((e, k) => { outE[e[0]].push(k); inE[e[1]].push(k); });
  byId = new Map();
  for (const n of N) { if (!byId.has(n.id)) byId.set(n.id, []); byId.get(n.id).push(n.i); }
  const cl = new Map();
  for (const c of C) {
    const top = topOf(c.file);
    if (!cl.has(top)) cl.set(top, new Map());
    const sys = cl.get(top);
    if (!sys.has(c.dir)) sys.set(c.dir, []);
    sys.get(c.dir).push(c);
  }
  clusters = [...cl.entries()].sort((a, b) => a[0].localeCompare(b[0])).map(([name, sys], k) => ({
    name, k, hue: (k * 0.61803398875) % 1,
    systems: [...sys.entries()].sort((a, b) => a[0].localeCompare(b[0])).map(([dir, colls]) => ({
      dir, colls: colls.sort((a, b) => a.count - b.count || a.label.localeCompare(b.label)) })),
  }));
  for (const cu of clusters) for (const s of cu.systems) { s.cluster = cu; for (const c of s.colls) { c.cluster = cu; c.sys = s; } }
  const dl = $('#ids'); dl.innerHTML = '';
  const seen = new Set();
  for (const n of N) { if (seen.has(n.id)) continue; seen.add(n.id); dl.append(el('option', { value: n.id })); }
  for (const c of C) if (c.kind !== 'file') dl.append(el('option', { value: '@' + c.label }));
  $('#stats').textContent = `записей ${N.length} · коллекций ${C.length} · связей ${g.edges.length}` +
    (g.errors.length ? ` · битых файлов ${g.errors.length}` : '');
}

// ------------------------------------------------------------------ раскладка
const GOLD = 2.399963;
function hash(s) { let h = 2166136261; for (let i = 0; i < s.length; i++) h = Math.imul(h ^ s.charCodeAt(i), 16777619); return (h >>> 0) / 4294967296; }

let P = null;             // позиции записей Float32Array
let bodies = [];          // {t:'coll'|'sys'|'clu', ref, pos:Vector3, r (радиус спутников/системы), size}

function layout() {
  const spread = +$('#spread').value;
  P = new Float32Array(N.length * 3);
  bodies = [];
  const moonR = (c) => c.kind === 'file' && c.count === 1 ? 0 : (2 + 1.3 * Math.sqrt(c.count)) * spread * (expand.get(c.i) || 1);
  // системы: планеты по орбитам
  for (const cu of clusters) {
    for (const s of cu.systems) {
      const total = s.colls.reduce((a, c) => a + c.count, 0);
      s.sun = 3 + Math.sqrt(total) * 0.25;
      let o = s.sun * 2, prev = 0;
      s.orbits = [];
      s.colls.forEach((c, k) => {
        const r = moonR(c);
        o += prev + r + 3 * spread;
        prev = r;
        const a = k * GOLD + hash(c.label) * 6.28;
        const tilt = (hash(c.file + k) - 0.5) * 0.5;
        c.local = new THREE.Vector3(Math.cos(a) * o, Math.sin(a) * o * Math.sin(tilt), Math.sin(a) * o * Math.cos(tilt));
        c.orbit = o; c.tilt = tilt; c.moonR = r;
        s.orbits.push(c);
      });
      s.ext = o + prev + 4;
    }
    // скопление: системы по кольцу
    const S = cu.systems;
    if (S.length === 1) { S[0].local = new THREE.Vector3(); cu.ext = S[0].ext; }
    else {
      const circ = S.reduce((a, s) => a + 2 * s.ext + 10, 0);
      const R = Math.max(circ / (2 * Math.PI), Math.max(...S.map((s) => s.ext)) * 1.1);
      let ang = 0;
      S.forEach((s, k) => {
        ang += (s.ext + 5) / R;
        s.local = new THREE.Vector3(Math.cos(ang) * R, (hash(s.dir) - 0.5) * R * 0.3, Math.sin(ang) * R);
        ang += (s.ext + 5) / R;
      });
      cu.ext = R + Math.max(...S.map((s) => s.ext));
    }
  }
  // галактика: скопления по спирали
  const CL = clusters;
  const circ = CL.reduce((a, cu) => a + 2 * cu.ext + 40, 0);
  const R = Math.max(circ / (2 * Math.PI), 50);
  let ang = 0;
  CL.forEach((cu) => {
    ang += (cu.ext + 20) / R;
    cu.pos = new THREE.Vector3(Math.cos(ang) * R, (hash(cu.name) - 0.5) * R * 0.25, Math.sin(ang) * R);
    ang += (cu.ext + 20) / R;
    bodies.push({ t: 'clu', ref: cu, pos: cu.pos, r: cu.ext, size: 0 });
    for (const s of cu.systems) {
      s.pos = cu.pos.clone().add(s.local);
      bodies.push({ t: 'sys', ref: s, pos: s.pos, r: s.ext, size: s.sun * 1.6 });
      for (const c of s.colls) {
        c.pos = s.pos.clone().add(c.local);
        bodies.push({ t: 'coll', ref: c, pos: c.pos, r: c.moonR, size: 1.2 + Math.cbrt(c.count) * 0.9 });
        const n = c.recs.length;
        c.recs.forEach((ri, k) => {
          let x = 0, y = 0, z = 0;
          if (c.moonR > 0) {
            const yy = n === 1 ? 0 : 1 - (k / (n - 1)) * 2;
            const rr = Math.sqrt(1 - yy * yy);
            const t = k * GOLD;
            x = Math.cos(t) * rr * c.moonR; y = yy * c.moonR; z = Math.sin(t) * rr * c.moonR;
          }
          P[ri * 3] = c.pos.x + x; P[ri * 3 + 1] = c.pos.y + y; P[ri * 3 + 2] = c.pos.z + z;
        });
      }
    }
  });
  galaxyR = R;
}
let galaxyR = 100;

// ------------------------------------------------------------------ сцена
const view = $('#view');
const renderer = new THREE.WebGLRenderer({ antialias: true });
renderer.setPixelRatio(Math.min(devicePixelRatio, 2));
view.prepend(renderer.domElement);
const scene = new THREE.Scene();
scene.background = new THREE.Color(0x05060b);
const camera = new THREE.PerspectiveCamera(55, 1, 0.1, 1e6);
const controls = new OrbitControls(camera, renderer.domElement);
controls.enableDamping = true; controls.dampingFactor = 0.12; controls.zoomSpeed = 1.4; controls.screenSpacePanning = true;

const pointVS = `
  attribute float size; attribute float alpha; attribute vec3 color;
  uniform float uScale; varying vec3 vColor; varying float vAlpha;
  void main() {
    vec4 mv = modelViewMatrix * vec4(position, 1.0);
    gl_PointSize = clamp(size * uScale / -mv.z, 2.0, 90.0);
    vColor = color; vAlpha = alpha;
    gl_Position = projectionMatrix * mv;
  }`;
const pointFS = `
  uniform float uGlow; varying vec3 vColor; varying float vAlpha;
  void main() {
    vec2 d = gl_PointCoord - 0.5; float r = length(d) * 2.0;
    if (r > 1.0) discard;
    float core = smoothstep(1.0, 0.75, r);
    float glow = uGlow * (1.0 - r) * (1.0 - r);
    float a = max(core, glow) * vAlpha;
    if (a < 0.01) discard;
    gl_FragColor = vec4(vColor * (0.75 + 0.5 * (1.0 - r)), a);
  }`;
function pointsMat(glow) {
  return new THREE.ShaderMaterial({ uniforms: { uScale: { value: 400 }, uGlow: { value: glow } },
    vertexShader: pointVS, fragmentShader: pointFS, transparent: true, depthWrite: false });
}
const lineMat = new THREE.ShaderMaterial({
  vertexShader: `attribute float alpha; attribute vec3 color; varying vec3 vC; varying float vA;
    void main(){ vC = color; vA = alpha; gl_Position = projectionMatrix * modelViewMatrix * vec4(position,1.0); }`,
  fragmentShader: `varying vec3 vC; varying float vA; void main(){ if (vA < 0.005) discard; gl_FragColor = vec4(vC, vA); }`,
  transparent: true, depthWrite: false, blending: THREE.AdditiveBlending });

let recObj = null, bodyObj = null, edgeObj = null, orbitObj = null;

function attr(geo, name, arr, n) { geo.setAttribute(name, new THREE.BufferAttribute(arr, n)); return geo.getAttribute(name); }

function clusterColor(cu, l = 0.62, s = 0.65) { return new THREE.Color().setHSL(cu.hue, s, l); }

function buildScene() {
  for (const o of [recObj, bodyObj, edgeObj, orbitObj]) if (o) { scene.remove(o); o.geometry.dispose(); }
  // записи
  let geo = new THREE.BufferGeometry();
  attr(geo, 'position', P, 3);
  const col = new Float32Array(N.length * 3), size = new Float32Array(N.length), al = new Float32Array(N.length);
  N.forEach((n, i) => {
    const c = C[n.c], k = clusterColor(c.cluster, 0.68 + 0.12 * hash(c.label), 0.55);
    col.set([k.r, k.g, k.b], i * 3); size[i] = c.kind === 'file' && c.count === 1 ? 2.2 : 0.9;
  });
  attr(geo, 'color', col, 3); attr(geo, 'size', size, 1); attr(geo, 'alpha', al, 1);
  recObj = new THREE.Points(geo, pointsMat(0.0)); recObj.frustumCulled = false; scene.add(recObj);
  // тела: звёзды-папки и планеты-коллекции
  const B = bodies.filter((b) => b.t !== 'clu');
  geo = new THREE.BufferGeometry();
  const bp = new Float32Array(B.length * 3), bc = new Float32Array(B.length * 3), bs = new Float32Array(B.length), ba = new Float32Array(B.length);
  B.forEach((b, i) => {
    bp.set([b.pos.x, b.pos.y, b.pos.z], i * 3);
    const cu = b.t === 'sys' ? b.ref.cluster : b.ref.cluster;
    const k = b.t === 'sys' ? new THREE.Color().setHSL(cu.hue, 0.9, 0.75) : clusterColor(cu, 0.55, 0.8);
    bc.set([k.r, k.g, k.b], i * 3); bs[i] = b.size * (b.t === 'sys' ? 2.2 : 1.6); ba[i] = 1;
  });
  attr(geo, 'position', bp, 3); attr(geo, 'color', bc, 3); attr(geo, 'size', bs, 1); attr(geo, 'alpha', ba, 1);
  bodyObj = new THREE.Points(geo, pointsMat(0.9)); bodyObj.frustumCulled = false; bodyObj.userData.B = B; scene.add(bodyObj);
  // орбиты
  const orb = [];
  for (const cu of clusters) for (const s of cu.systems) for (const c of s.colls) {
    const seg = 48;
    for (let k = 0; k < seg; k++) {
      for (const kk of [k, k + 1]) {
        const a = (kk / seg) * Math.PI * 2;
        orb.push(s.pos.x + Math.cos(a) * c.orbit, s.pos.y + Math.sin(a) * c.orbit * Math.sin(c.tilt), s.pos.z + Math.sin(a) * c.orbit * Math.cos(c.tilt));
      }
    }
  }
  geo = new THREE.BufferGeometry();
  const op = new Float32Array(orb);
  attr(geo, 'position', op, 3);
  const oc = new Float32Array(op.length).fill(0.35), oa = new Float32Array(op.length / 3).fill(0.12);
  attr(geo, 'color', oc, 3); attr(geo, 'alpha', oa, 1);
  orbitObj = new THREE.LineSegments(geo, lineMat); orbitObj.frustumCulled = false; scene.add(orbitObj);
  // рёбра
  const E = G.edges;
  geo = new THREE.BufferGeometry();
  const ep = new Float32Array(E.length * 6), ec = new Float32Array(E.length * 6), ea = new Float32Array(E.length * 2);
  E.forEach((e, k) => {
    ep.set([P[e[0] * 3], P[e[0] * 3 + 1], P[e[0] * 3 + 2], P[e[1] * 3], P[e[1] * 3 + 1], P[e[1] * 3 + 2]], k * 6);
  });
  attr(geo, 'position', ep, 3); attr(geo, 'color', ec, 3); attr(geo, 'alpha', ea, 1);
  edgeObj = new THREE.LineSegments(geo, lineMat); edgeObj.frustumCulled = false; scene.add(edgeObj);
  restyle();
}

// окрестность выбранного
function neighborhood() {
  if (!sel) return null;
  const amb = $('#amb').checked, depth = +$('#depth').value;
  const seen = new Set(sel.t === 'rec' ? [sel.n] : C[sel.c].recs);
  let front = [...seen];
  const D = sel.t === 'rec' ? depth : 1;
  for (let d = 0; d < D; d++) {
    const next = [];
    for (const i of front) for (const k of [...outE[i], ...inE[i]]) {
      const e = G.edges[k]; if (e[3] && !amb) continue;
      const j = e[0] === i ? e[1] : e[0];
      if (!seen.has(j) && !hidden.has(topOf(C[N[j].c].file))) { seen.add(j); next.push(j); }
    }
    front = next;
  }
  return seen;
}

function restyle() {
  if (!recObj) return;
  nb = neighborhood();
  const iso = $('#isolate').checked && nb, amb = $('#amb').checked, all = $('#alledges').checked;
  const hid = (i) => hidden.has(C[N[i].c].cluster.name);
  const al = recObj.geometry.getAttribute('alpha'), sz = recObj.geometry.getAttribute('size');
  for (let i = 0; i < N.length; i++) {
    const c = C[N[i].c];
    sz.array[i] = c.kind === 'file' && c.count === 1 ? 2.2 : 0.9;
    if (hid(i)) al.array[i] = 0;
    else if (!nb) al.array[i] = 0.95;
    else al.array[i] = nb.has(i) ? 1 : (iso ? 0 : 0.22);
  }
  if (sel && sel.t === 'rec') sz.array[sel.n] = 3;
  al.needsUpdate = true; sz.needsUpdate = true;
  const B = bodyObj.userData.B, ba = bodyObj.geometry.getAttribute('alpha');
  const nbColls = nb ? new Set([...nb].map((i) => N[i].c)) : null;
  B.forEach((b, i) => {
    const cu = b.t === 'sys' ? b.ref.cluster : b.ref.cluster;
    let a = hidden.has(cu.name) ? 0 : 1;
    if (a && iso) a = b.t === 'coll' ? (nbColls.has(b.ref.i) ? 0.8 : 0.05) : 0.15;
    if (b.t === 'coll' && sel && sel.t === 'coll' && sel.c === b.ref.i) a = 1;
    ba.array[i] = a;
  });
  ba.needsUpdate = true;
  const ea = edgeObj.geometry.getAttribute('alpha'), ec = edgeObj.geometry.getAttribute('color');
  const hiOut = new THREE.Color(0xffb347), hiIn = new THREE.Color(0x5fd7ff);
  const focus = sel ? (sel.t === 'rec' ? new Set([sel.n]) : new Set(C[sel.c].recs)) : null;
  G.edges.forEach((e, k) => {
    let a, colr;
    const [s, d, , am] = e;
    if ((am && !amb) || hid(s) || hid(d)) a = 0;
    else if (nb && nb.has(s) && nb.has(d)) {
      a = am ? 0.35 : 0.85;
      colr = focus.has(s) ? hiOut : focus.has(d) ? hiIn : new THREE.Color(0x9aa7d6);
    } else a = (!all || iso) ? 0 : (am ? 0.025 : 0.06) * (nb ? 0.5 : 1);
    if (!colr) colr = clusterColor(C[N[s].c].cluster, 0.6, 0.7);
    ea.array[k * 2] = ea.array[k * 2 + 1] = a;
    ec.array.set([colr.r, colr.g, colr.b, colr.r, colr.g, colr.b], k * 6);
  });
  ea.needsUpdate = true; ec.needsUpdate = true;
  labelsDirty = true;
}

// ------------------------------------------------------------------ подписи, наведение, выбор
const labelsEl = $('#labels');
let labelsDirty = true, lastLabels = 0;
const tmpV = new THREE.Vector3();

function toScreen(x, y, z) {
  tmpV.set(x, y, z).project(camera);
  if (tmpV.z > 1 || tmpV.z < -1) return null;
  const w = view.clientWidth, h = view.clientHeight;
  return [(tmpV.x + 1) / 2 * w, (1 - tmpV.y) / 2 * h];
}

function updateLabels() {
  const cam = camera.position, out = [];
  const iso = $('#isolate').checked && nb;
  for (const b of bodies) {
    const cu = b.t === 'clu' ? b.ref : b.t === 'sys' ? b.ref.cluster : b.ref.cluster;
    if (hidden.has(cu.name)) continue;
    const d = cam.distanceTo(b.pos);
    let pri;
    if (b.t === 'clu') pri = 0;
    else if (b.t === 'sys') { if (cu.systems.length === 1 || d > b.r * 7) continue; pri = 1; }
    else {
      if (iso && !(sel && sel.t === 'coll' && sel.c === b.ref.i) && ![...b.ref.recs].some((i) => nb.has(i))) continue;
      if (d > (b.r + 8) * 9) continue; pri = 2;
    }
    const s = toScreen(b.pos.x, b.pos.y, b.pos.z); if (!s) continue;
    const name = b.t === 'clu' ? b.ref.name : b.t === 'sys' ? b.ref.dir : (b.ref.kind === 'file' ? b.ref.file.split('/').pop() : b.ref.kind);
    out.push({ s, d, pri, name, cls: 'c' + pri });
  }
  const recLimit = 220;
  const cand = [];
  for (let i = 0; i < N.length; i++) {
    const c = C[N[i].c];
    if (hidden.has(c.cluster.name)) continue;
    const inNb = nb && nb.has(i);
    if (iso && !inNb) continue;
    const x = P[i * 3], y = P[i * 3 + 1], z = P[i * 3 + 2];
    const dx = x - cam.x, dy = y - cam.y, dz = z - cam.z, d = Math.sqrt(dx * dx + dy * dy + dz * dz);
    if (!inNb && d > Math.max(25, c.moonR * 4)) continue;
    if (inNb && d > 2500) continue;
    cand.push([inNb ? d * 0.2 : d, i]);
  }
  cand.sort((a, b) => a[0] - b[0]);
  for (const [d, i] of cand.slice(0, recLimit)) {
    const s = toScreen(P[i * 3], P[i * 3 + 1], P[i * 3 + 2]); if (!s) continue;
    out.push({ s, d, pri: 3, name: N[i].id, cls: sel && sel.t === 'rec' && sel.n === i ? 'sel' : '' });
  }
  out.sort((a, b) => a.pri - b.pri || a.d - b.d);
  const placed = [];
  const w = view.clientWidth, h = view.clientHeight;
  labelsEl.textContent = '';
  for (const o of out) {
    const [x, y] = o.s;
    if (x < 0 || y < 0 || x > w || y > h) continue;
    const bw = o.name.length * (o.pri === 0 ? 9 : 6.5) / 2, bh = o.pri === 0 ? 11 : 8;
    if (o.cls !== 'sel' && placed.some((p) => Math.abs(p[0] - x) < p[2] + bw && Math.abs(p[1] - y) < p[3] + bh)) continue;
    placed.push([x, y, bw, bh]);
    const e = el('div', { class: 'lbl ' + o.cls }, o.name);
    e.style.left = x + 'px'; e.style.top = y + 'px';
    labelsEl.append(e);
    if (placed.length > 320) break;
  }
}

function pick(mx, my) {
  const w = view.clientWidth, h = view.clientHeight;
  const scale = h / (2 * Math.tan(THREE.MathUtils.degToRad(camera.fov) / 2));
  let best = null, bd = 1e9;
  const al = recObj.geometry.getAttribute('alpha').array;
  const camv = new THREE.Vector3();
  const test = (x, y, z, sizeW, a, hit) => {
    if (a < 0.05) return;
    const s = toScreen(x, y, z); if (!s) return;
    camv.set(x, y, z).applyMatrix4(camera.matrixWorldInverse);
    const px = Math.min(90, Math.max(2, sizeW * scale / -camv.z));
    const d = Math.hypot(s[0] - mx, s[1] - my);
    if (d < px / 2 + 4 && d < bd) { bd = d; best = hit; }
  };
  for (let i = 0; i < N.length; i++) test(P[i * 3], P[i * 3 + 1], P[i * 3 + 2], recObj.geometry.getAttribute('size').array[i], al[i], { t: 'rec', n: i });
  const B = bodyObj.userData.B, ba = bodyObj.geometry.getAttribute('alpha').array, bs = bodyObj.geometry.getAttribute('size').array;
  B.forEach((b, i) => { if (b.t === 'coll') test(b.pos.x, b.pos.y, b.pos.z, bs[i] * 0.6, ba[i], { t: 'coll', c: b.ref.i }); });
  return best;
}

let down = null;
renderer.domElement.addEventListener('pointerdown', (e) => { down = [e.clientX, e.clientY]; });
renderer.domElement.addEventListener('pointerup', (e) => {
  if (!down || Math.hypot(e.clientX - down[0], e.clientY - down[1]) > 4 || e.button !== 0) return;
  const r = renderer.domElement.getBoundingClientRect();
  const hit = pick(e.clientX - r.left, e.clientY - r.top);
  if (hit) select(hit, false); else { sel = null; cur = null; restyle(); renderPanel(); }
});
renderer.domElement.addEventListener('dblclick', (e) => {
  const r = renderer.domElement.getBoundingClientRect();
  const hit = pick(e.clientX - r.left, e.clientY - r.top);
  if (hit) select(hit, true);
});
const hoverEl = $('#hover');
let hoverT = 0;
renderer.domElement.addEventListener('pointermove', (e) => {
  const now = performance.now(); if (now - hoverT < 50 || !recObj) return; hoverT = now;
  const r = renderer.domElement.getBoundingClientRect();
  const hit = pick(e.clientX - r.left, e.clientY - r.top);
  if (!hit) { hoverEl.style.display = 'none'; return; }
  hoverEl.textContent = hit.t === 'rec' ? `${N[hit.n].id}  ·  ${C[N[hit.n].c].label}` : `${C[hit.c].label}  (${C[hit.c].count})`;
  hoverEl.style.display = 'block';
  hoverEl.style.left = (e.clientX - r.left + 14) + 'px'; hoverEl.style.top = (e.clientY - r.top + 10) + 'px';
});

// полёт камеры
let fly = null;
function flyTo(pos, dist) {
  const dir = camera.position.clone().sub(controls.target).normalize();
  fly = { t0: performance.now(), dur: 700, fromT: controls.target.clone(), fromP: camera.position.clone(),
    toT: pos.clone(), toP: pos.clone().add(dir.multiplyScalar(Math.max(dist, 6))) };
}
function recPos(i) { return new THREE.Vector3(P[i * 3], P[i * 3 + 1], P[i * 3 + 2]); }

function select(hit, go) {
  sel = hit;
  if (hit.t === 'rec') {
    const c = C[N[hit.n].c];
    if (go) flyTo(recPos(hit.n), Math.max(18, c.moonR * 1.6));
    loadRecord(hit.n);
  } else {
    cur = null;
    if (go) flyTo(C[hit.c].pos, C[hit.c].moonR * 3 + 20);
    renderPanel();
  }
  restyle();
}

// ------------------------------------------------------------------ дерево слева
function renderTree() {
  const t = $('#tree'); t.textContent = '';
  for (const cu of clusters) {
    const k = clusterColor(cu, 0.62, 0.7);
    const total = cu.systems.reduce((a, s) => a + s.colls.reduce((b, c) => b + c.count, 0), 0);
    const kids = el('div', { class: 'tree-kids', style: 'display:none' });
    const cb = el('input', { type: 'checkbox', title: 'показать/скрыть', onclick: (e) => e.stopPropagation(),
      onchange: (e) => { e.target.checked ? hidden.delete(cu.name) : hidden.add(cu.name); restyle(); } });
    cb.checked = !hidden.has(cu.name);
    t.append(el('div', { class: 'tree-row', ondblclick: () => flyTo(cu.pos, cu.ext * 2.2),
      onclick: () => { kids.style.display = kids.style.display === 'none' ? '' : 'none'; } },
    cb, el('span', { class: 'dot', style: `background:#${k.getHexString()}` }), el('b', {}, cu.name), el('span', { class: 'cnt' }, total)), kids);
    for (const s of cu.systems) {
      const sk = el('div', { class: 'tree-kids', style: cu.systems.length > 1 ? 'display:none' : '' });
      if (cu.systems.length > 1) {
        kids.append(el('div', { class: 'tree-row', ondblclick: () => flyTo(s.pos, s.ext * 2.2),
          onclick: () => { sk.style.display = sk.style.display === 'none' ? '' : 'none'; flyTo(s.pos, s.ext * 2.2); } },
        '▸ ', s.dir, el('span', { class: 'cnt' }, s.colls.reduce((b, c) => b + c.count, 0))));
      }
      kids.append(sk);
      for (const c of [...s.colls].sort((a, b) => a.label.localeCompare(b.label))) {
        sk.append(el('div', { class: 'tree-row', title: c.label, onclick: () => select({ t: 'coll', c: c.i }, true) },
          c.kind === 'file' ? c.file.split('/').pop() : c.label.split('/').pop(), el('span', { class: 'cnt' }, c.count)));
      }
    }
  }
}

// ------------------------------------------------------------------ панель справа
for (const b of document.querySelectorAll('#tabs button')) {
  b.onclick = () => { tab = b.dataset.tab; for (const x of document.querySelectorAll('#tabs button')) x.classList.toggle('on', x === b); renderPanel(); };
}

async function loadRecord(n) {
  try { cur = await api('/api/record?n=' + n); } catch (e) { cur = { error: e.message }; }
  renderPanel();
}

function chipFor(i, amb) {
  const n = N[i];
  return el('span', { class: 'chip' + (amb ? ' amb' : ''), title: C[n.c].label + (amb ? ' (неоднозначно)' : ''),
    onclick: () => select({ t: 'rec', n: i }, true) }, n.id, el('span', { class: 'mut' }, ' · ' + C[n.c].kind));
}

function header() {
  if (!cur || cur.error) return el('div', { class: 'err' }, cur ? cur.error : '');
  const c = C[cur.coll];
  return el('div', {},
    el('h3', {}, cur.id, ' ', el('small', {}, c.kind)),
    el('div', { class: 'path' }, cur.file, ' › ', JSON.stringify(cur.path)),
    el('div', { class: 'row' },
      el('button', { onclick: () => flyTo(recPos(cur.n), Math.max(18, c.moonR * 1.6)) }, 'лететь'),
      c.kind !== 'file' && el('button', { onclick: () => newRecord(c, cur.value) }, 'дублировать'),
      c.kind !== 'file' && el('button', { class: 'danger', onclick: deleteRecord }, 'удалить запись')));
}

function renderPanel() {
  const p = $('#panel'); p.textContent = '';
  if (sel && sel.t === 'coll' && !cur) return p.append(collPanel(C[sel.c]));
  if (!cur) return p.append(el('div', { class: 'hint' }, 'Выбери запись или коллекцию.'));
  if (tab === 'file') return p.append(filePanel(cur.file));
  p.append(header());
  if (cur.error) return;
  if (tab === 'fields') p.append(fieldsPanel());
  else if (tab === 'json') p.append(jsonPanel());
  else if (tab === 'links') p.append(linksPanel());
  else if (tab === 'loc') p.append(locPanel());
}

function collPanel(c) {
  const box = el('div', {},
    el('h3', {}, c.kind === 'file' ? c.file.split('/').pop() : c.kind, ' ', el('small', {}, `${c.count} записей`)),
    el('div', { class: 'path' }, c.file, c.path.length ? ' › ' + JSON.stringify(c.path) : '', c.map ? '  (карта id → объект)' : ''),
    el('div', { class: 'row' },
      c.kind !== 'file' && el('button', { class: 'primary', onclick: () => newRecord(c, null) }, '+ новая запись'),
      el('button', { onclick: () => { expand.set(c.i, (expand.get(c.i) || 1) >= 3 ? 1 : 3); relayout(); } },
        (expand.get(c.i) || 1) >= 3 ? 'собрать спутники' : 'разобрать (разлёт ×3)'),
      el('button', { onclick: () => { cur = null; tab = 'file'; renderFileOnly(c.file); } }, 'файл целиком')));
  const list = el('div', {});
  for (const i of c.recs.slice(0, 1500)) list.append(chipFor(i));
  box.append(list);
  return box;
}

function renderFileOnly(file) { const p = $('#panel'); p.textContent = ''; p.append(filePanel(file)); }

// поля записи
function fieldsPanel() {
  const v = cur.value;
  const box = el('div', {});
  if (v === null || typeof v !== 'object' || Array.isArray(v)) {
    box.append(el('div', { class: 'hint' }, 'Запись не объект: правь во вкладке JSON.'));
    return box;
  }
  const rows = [];
  const add = (k, val) => {
    let inp;
    if (typeof val === 'string') inp = el('input', { value: val });
    else if (typeof val === 'number' || typeof val === 'boolean' || val === null) inp = el('input', { value: JSON.stringify(val), 'data-json': '1' });
    else {
      const txt = JSON.stringify(val, null, 1);
      inp = el('textarea', { rows: Math.min(14, txt.split('\n').length), 'data-json': '1' }); inp.value = txt;
    }
    const r = { k, inp, del: false };
    const kids = [el('div', { class: 'k' }, k), inp,
      el('button', { title: 'удалить поле', onclick: (e) => { r.del = !r.del; e.target.closest('.field').style.opacity = r.del ? 0.35 : 1; } }, '×')];
    const row = el('div', { class: 'field' }, ...kids);
    if (typeof val === 'string' && byId.has(val.split(':').pop()) && val !== cur.id) {
      const ids = byId.get(val.split(':').pop());
      row.append(el('div', {}), el('div', {}, ids.slice(0, 4).map((i) => chipFor(i))), el('div', {}));
    }
    rows.push(r); box.append(row);
  };
  for (const [k, val] of Object.entries(v)) add(k, val);
  const nk = el('input', { placeholder: 'новое поле' }), nv = el('input', { placeholder: 'значение (JSON или текст)' });
  box.append(el('div', { class: 'row' }, nk, nv));
  const err = el('div', { class: 'err' });
  box.append(el('div', { class: 'row' }, el('button', { class: 'primary', onclick: async () => {
    const out = {};
    try {
      for (const r of rows) {
        if (r.del) continue;
        out[r.k] = r.inp.dataset.json ? JSON.parse(r.inp.value) : r.inp.value;
      }
      if (nk.value.trim()) { let x; try { x = JSON.parse(nv.value); } catch { x = nv.value; } out[nk.value.trim()] = x; }
    } catch (e) { err.textContent = 'поле ' + e.message; return; }
    await saveValue(out);
  } }, 'Сохранить'), err));
  return box;
}

function jsonPanel() {
  const ta = el('textarea', { class: 'code', spellcheck: 'false' }); ta.value = cur.text;
  const err = el('div', { class: 'err' });
  return el('div', {}, el('div', { class: 'row' },
    el('button', { class: 'primary', onclick: async () => {
      let v; try { v = JSON.parse(ta.value); } catch (e) { err.textContent = e.message; return; }
      await saveValue(v);
    } }, 'Сохранить'), el('span', { class: 'mut' }, 'точечная запись: меняется только изменённое'), err), ta);
}

function linksPanel() {
  const box = el('div', {});
  const n = cur.n;
  const outs = outE[n].map((k) => G.edges[k]), ins = inE[n].map((k) => G.edges[k]);
  box.append(el('b', {}, `Ссылается (${outs.length})`));
  for (const e of outs) {
    box.append(el('div', { class: 'link' }, el('span', { class: 'f' }, e[2] || '·'), chipFor(e[1], e[3]),
      el('button', { class: 'x', title: 'убрать ссылку из записи', onclick: () => removeLink(N[e[1]].id) }, '×')));
  }
  const keys = el('datalist', { id: 'fkeys' }, Object.keys(cur.value || {}).map((k) => el('option', { value: k })));
  const f = el('input', { list: 'fkeys', placeholder: 'поле', style: 'width:110px' });
  const t = el('input', { list: 'ids', placeholder: 'id цели', style: 'width:180px' });
  box.append(keys, el('div', { class: 'row' }, f, t, el('button', { class: 'primary', onclick: () => addLink(f.value.trim(), t.value.trim()) }, '+ связь')));
  box.append(el('b', {}, `На неё ссылаются (${ins.length})`));
  for (const e of ins) box.append(el('div', { class: 'link' }, el('span', { class: 'f' }, e[2] || '·'), chipFor(e[0], e[3])));
  return box;
}

function locPanel() {
  const box = el('div', {});
  const tb = el('table', { class: 'loc' });
  for (const r of cur.loc) {
    const ta = el('textarea', { rows: 1 });
    const isStr = typeof r.value === 'string';
    ta.value = isStr ? r.value : JSON.stringify(r.value);
    tb.append(el('tr', {}, el('td', {}, r.key, el('br'), el('span', { class: 'mut' }, r.file)), el('td', {}, ta),
      el('td', {}, el('button', { onclick: async () => {
        let v = ta.value; if (!isStr) { try { v = JSON.parse(v); } catch (e) { return status(false, e.message); } }
        await write('/api/set', { file: r.file, path: r.path, value: v });
      } }, '✓'))));
  }
  if (!cur.loc.length) box.append(el('div', { class: 'hint' }, 'Строк локализации с этим id не найдено.'));
  box.append(tb);
  const kind = C[cur.coll].kind.replace(/ies$/, 'y').replace(/s$/, '');
  const files = G.files.filter((f) => f.startsWith('loc/') && /^loc\/[^/]+\//.test(f));
  const fk = el('input', { value: `${kind}.${cur.id}.name`, style: 'width:200px' });
  const ff = el('select', {}, files.map((f) => el('option', {}, f)));
  const fv = el('input', { placeholder: 'текст' });
  box.append(el('div', { class: 'row' }, fk, ff, fv,
    el('button', { class: 'primary', onclick: () => write('/api/set', { file: ff.value, path: [fk.value.trim()], value: fv.value }) }, '+ строка')));
  return box;
}

function filePanel(file) {
  const box = el('div', {}, el('h3', {}, file.split('/').pop(), ' ', el('small', {}, file)));
  const ta = el('textarea', { class: 'code', spellcheck: 'false' }); ta.value = 'загрузка…';
  const err = el('div', { class: 'err' });
  let mtime = null;
  api('/api/file?file=' + encodeURIComponent(file)).then((r) => { ta.value = r.text; mtime = r.mtime; }).catch((e) => { err.textContent = e.message; });
  box.append(el('div', { class: 'row' }, el('button', { class: 'primary', onclick: async () => {
    try { JSON.parse(ta.value); } catch (e) { err.textContent = e.message; return; }
    await write('/api/write', { file, text: ta.value, mtime });
  } }, 'Сохранить файл'), err), ta);
  return box;
}

// ------------------------------------------------------------------ правки
function status(ok, text, full) {
  const s = $('#vstate'); s.className = ok ? 'ok' : 'bad'; s.textContent = text;
  if (full !== undefined) $('#vout').textContent = full;
}
$('#status').onclick = () => $('#status').classList.toggle('open');

async function write(url, body) {
  let r;
  try { r = await api(url, body); } catch (e) { status(false, 'не записано: ' + e.message); return null; }
  $('#undoN').textContent = r.undo ? `(${r.undo})` : '';
  if (r.validate) {
    const last = r.validate.out.split('\n').filter((l) => l.includes('ИТОГ')).pop() || '';
    status(r.validate.code === 0, (r.changed === false ? 'без изменений · ' : 'записано ' + body.file + ' · ') + 'валидатор: ' + (last || ('код ' + r.validate.code)), r.validate.out);
  } else status(true, r.changed === false ? 'без изменений' : 'записано ' + (body.file || ''));
  await reload();
  return r;
}

async function saveValue(v) {
  await write('/api/set', { file: cur.file, path: cur.path, value: v, mtime: cur.mtime });
}

function newRecord(c, template) {
  const base = template ?? (c.recs.length ? cur && cur.coll === c.i ? cur.value : null : null);
  const id = prompt(c.map ? 'Ключ новой записи:' : 'id новой записи:', '');
  if (!id) return;
  let v;
  if (c.map) v = base ? JSON.parse(JSON.stringify(base)) : {};
  else { v = base ? JSON.parse(JSON.stringify(base)) : {}; v = { id, ...Object.fromEntries(Object.entries(v).filter(([k]) => k !== 'id')) }; }
  pendingSelect = { file: c.file, id };
  write('/api/set', { file: c.file, path: c.map ? [...c.path, id] : [...c.path, '-'], value: v });
}

async function deleteRecord() {
  if (!confirm(`Удалить запись ${cur.id} из ${cur.file}?`)) return;
  const r = await write('/api/delete', { file: cur.file, path: cur.path, mtime: cur.mtime });
  if (r) { sel = null; cur = null; restyle(); renderPanel(); }
}

function addLink(field, id) {
  if (!field || !id) return status(false, 'нужны поле и id цели');
  const v = JSON.parse(JSON.stringify(cur.value));
  const x = v[field];
  if (Array.isArray(x)) { if (!x.includes(id)) x.push(id); }
  else if (x && typeof x === 'object') {
    const first = Object.values(x)[0];
    x[id] = typeof first === 'number' ? 0 : typeof first === 'boolean' ? true : (first && typeof first === 'object') ? {} : '';
  } else if (typeof x === 'string' && x) {
    if (!confirm(`Поле ${field} = "${x}". Сделать списком [${x}, ${id}]? (Отмена — заменить)`)) v[field] = id;
    else v[field] = [x, id];
  } else v[field] = id;
  saveValue(v);
}

function removeLink(id) {
  const v = JSON.parse(JSON.stringify(cur.value));
  let cnt = 0;
  const hit = (s) => typeof s === 'string' && (s === id || s.split(':').slice(1).join(':').match(new RegExp('^' + id.replace(/[.*+?^${}()|[\]\\]/g, '\\$&') + '(\\W|$)')));
  const walk = (o) => {
    if (Array.isArray(o)) {
      for (let k = o.length - 1; k >= 0; k--) { if (hit(o[k])) { o.splice(k, 1); cnt++; } else walk(o[k]); }
    } else if (o && typeof o === 'object') {
      for (const k of Object.keys(o)) {
        if (k === id || (hit(o[k]) && k !== 'id')) { delete o[k]; cnt++; } else walk(o[k]);
      }
    }
  };
  walk(v);
  if (!cnt) return status(false, 'ссылка не найдена в записи (видна только в выводе графа)');
  if (!confirm(`Убрать ссылку на ${id}: мест ${cnt}. Поля, где id был значением, удаляются.`)) return;
  saveValue(v);
}

$('#undo').onclick = async () => { await write('/api/undo', {}); };

// ------------------------------------------------------------------ перезагрузка и поиск
let pendingSelect = null;
async function reload() {
  const keep = pendingSelect || (cur ? { file: cur.file, id: cur.id } : null);
  const keepColl = sel && sel.t === 'coll' ? C[sel.c].label : null;
  pendingSelect = null;
  ingest(await api('/api/graph'));
  layout(); buildScene(); renderTree();
  sel = null; cur = null;
  if (keep) {
    const i = (byId.get(keep.id) || []).find((j) => C[N[j].c].file === keep.file);
    if (i !== undefined) { sel = { t: 'rec', n: i }; await loadRecord(i); }
  } else if (keepColl) {
    const c = C.find((x) => x.label === keepColl); if (c) sel = { t: 'coll', c: c.i };
  }
  restyle(); renderPanel();
}

function relayout() { layout(); buildScene(); }

$('#search').addEventListener('keydown', (e) => {
  if (e.key !== 'Enter') return;
  const q = e.target.value.trim(); if (!q) return;
  if (q.startsWith('@')) { const c = C.find((x) => x.label === q.slice(1)); if (c) select({ t: 'coll', c: c.i }, true); return; }
  let hits = byId.get(q);
  if (!hits) hits = N.filter((n) => n.id.includes(q)).map((n) => n.i);
  // сначала записи из списков с id (а не из карт), затем самые упоминаемые
  if (hits) hits = [...hits].sort((a, b) => (C[N[a].c].map - C[N[b].c].map) || (inE[b].length - inE[a].length));
  if (hits && hits.length) select({ t: 'rec', n: hits[0] }, true);
  else { const c = C.find((x) => x.label.includes(q)); if (c) select({ t: 'coll', c: c.i }, true); else status(false, 'не найдено: ' + q); }
});
for (const id of ['#amb', '#alledges', '#isolate', '#depth']) $(id).addEventListener('change', restyle);
$('#spread').addEventListener('change', relayout);
$('#home').onclick = () => flyTo(new THREE.Vector3(), galaxyR * 2.6);
window.addEventListener('keydown', (e) => {
  if (e.key === 'Escape' && document.activeElement.tagName !== 'TEXTAREA') { sel = null; cur = null; restyle(); renderPanel(); }
});

// ------------------------------------------------------------------ цикл
function resize() {
  const w = view.clientWidth, h = view.clientHeight;
  renderer.setSize(w, h); camera.aspect = w / h; camera.updateProjectionMatrix();
  const scale = h / (2 * Math.tan(THREE.MathUtils.degToRad(camera.fov) / 2));
  for (const o of [recObj, bodyObj]) if (o) o.material.uniforms.uScale.value = scale;
  labelsDirty = true;
}
window.addEventListener('resize', resize);
controls.addEventListener('change', () => { labelsDirty = true; });

function frame(t) {
  requestAnimationFrame(frame);
  if (fly) {
    const k = Math.min(1, (t - fly.t0) / fly.dur), e = k * k * (3 - 2 * k);
    controls.target.lerpVectors(fly.fromT, fly.toT, e);
    camera.position.lerpVectors(fly.fromP, fly.toP, e);
    if (k >= 1) fly = null;
    labelsDirty = true;
  }
  controls.update();
  renderer.render(scene, camera);
  if (labelsDirty && t - lastLabels > 90) { lastLabels = t; labelsDirty = false; updateLabels(); }
}

(async () => {
  ingest(await api('/api/graph'));
  layout(); buildScene(); renderTree(); resize();
  camera.position.set(0, galaxyR * 1.4, galaxyR * 2.2); controls.target.set(0, 0, 0);
  if (G.errors.length) status(false, 'битые JSON: ' + G.errors.map((e) => e.file).join(', '), G.errors.map((e) => e.file + ': ' + e.error).join('\n'));
  else status(true, 'загружено ' + G.root);
  requestAnimationFrame(frame);
})();

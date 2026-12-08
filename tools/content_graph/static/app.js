// Граф контента LivelyRealms (LR-264, LR-267): 3D силовой граф систем в стиле graphify, космос.
// Ноды = записи с id, цвет = система (systems.json), размер = число связей; кластеры систем
// и коллекций держатся своими якорями, связи тянут записи друг к другу (d3-force-3d).
import * as THREE from 'three';
import { OrbitControls } from './vendor/OrbitControls.js';
import { EffectComposer, RenderPass, UnrealBloomPass, OutputPass } from './vendor/fx.js';
import { forceSimulation, forceLink, forceManyBody, forceX, forceY, forceZ } from './vendor/d3-force-3d.js';

const $ = (s) => document.querySelector(s);
const el = (tag, attrs = {}, ...kids) => {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs)) {
    if (k === 'class') e.className = v;
    else if (k.startsWith('on')) e.addEventListener(k.slice(2), v);
    else if (v !== undefined && v !== null && v !== false) e.setAttribute(k, v === true ? '' : v);
  }
  for (const k of kids.flat()) if (k !== null && k !== undefined && k !== false) e.append(k.nodeType ? k : document.createTextNode(String(k)));
  return e;
};

// ------------------------------------------------------------------ данные
let G = null;           // ответ /api/graph
let N = [];             // записи: {i, id, c, path, tags, deg}
let C = [];             // коллекции + recs
let S = [];             // системы
let outE = [], inE = [];
let byId = new Map();
const sysOn = new Set();      // включённые системы
const tagOn = new Set();      // фильтр тегов записей
let sel = null;               // {t:'rec', n} | {t:'coll', c} | {t:'sys', s}
let nb = null;                // Set записей окрестности
let cur = null;               // данные выбранной записи с сервера
let tab = 'fields';
let firstLoad = true;

async function api(path, body) {
  const r = await fetch(path, body === undefined ? {} : {
    method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) });
  const j = await r.json();
  if (!r.ok || j.ok === false) throw new Error(j.error || r.statusText);
  return j;
}

function ingest(g) {
  G = g;
  S = g.systems.map((s) => ({ ...s, colls: [], color3: new THREE.Color(s.color) }));
  if (firstLoad) { for (const s of S) if (!s.hidden) sysOn.add(s.id); firstLoad = false; }
  C = g.colls.map((c) => ({ ...c, recs: [] }));
  for (const c of C) S[c.sys].colls.push(c);
  N = g.nodes.map(([id, c, path, tags], i) => { C[c].recs.push(i); return { i, id, c, path, tags: tags || [], deg: 0 }; });
  outE = N.map(() => []); inE = N.map(() => []);
  g.edges.forEach((e, k) => { outE[e[0]].push(k); inE[e[1]].push(k); if (!e[3]) { N[e[0]].deg++; N[e[1]].deg++; } });
  byId = new Map();
  for (const n of N) { if (!byId.has(n.id)) byId.set(n.id, []); byId.get(n.id).push(n.i); }
  const dl = $('#ids'); dl.innerHTML = '';
  const seen = new Set();
  for (const n of N) { if (seen.has(n.id)) continue; seen.add(n.id); dl.append(el('option', { value: n.id })); }
  for (const c of C) if (c.kind !== 'file') dl.append(el('option', { value: '@' + c.label }));
  const tl = $('#tagids'); tl.innerHTML = '';
  const tags = new Map();
  for (const n of N) for (const t of n.tags) tags.set(t, (tags.get(t) || 0) + 1);
  for (const [t, k] of [...tags].sort((a, b) => b[1] - a[1])) tl.append(el('option', { value: t, label: `${t} (${k})` }));
}

const sysOf = (i) => S[C[N[i].c].sys];
function visibleRec(i) {
  if (!sysOn.has(sysOf(i).id)) return false;
  if ($('#linked').checked && !N[i].deg) return false;
  if (tagOn.size && !N[i].tags.some((t) => tagOn.has(t))) return false;
  return true;
}

// ------------------------------------------------------------------ силовая раскладка
let VIS = [];             // индексы видимых записей
let P = null;             // позиции всех записей (N*3), невидимые = NaN
let sim = null, simNodes = [];
const keep = new Map();   // "файл#id" -> [x,y,z] для тёплого старта после правок
const keyOf = (i) => C[N[i].c].file + '#' + N[i].id;

function fib(k, n, r) {
  const y = n === 1 ? 0 : 1 - (k / (n - 1)) * 2, rr = Math.sqrt(Math.max(0, 1 - y * y)), t = k * 2.399963;
  return [Math.cos(t) * rr * r, y * r, Math.sin(t) * rr * r];
}

function startSim(reheat = 1) {
  const spread = +$('#spread').value;
  VIS = N.map((n) => n.i).filter(visibleRec);
  const shown = new Set(VIS);
  // якоря: системы на сфере, коллекции вокруг своей системы
  const sysVis = S.filter((s) => s.colls.some((c) => c.recs.some((i) => shown.has(i))));
  const RS = (160 + 55 * Math.sqrt(sysVis.length)) * spread;
  sysVis.forEach((s, k) => {
    const [x, y, z] = fib(k, sysVis.length, sysVis.length === 1 ? 0 : RS);
    s.anchor = new THREE.Vector3(x, y, z);
    const cs = s.colls.filter((c) => c.recs.some((i) => shown.has(i))).sort((a, b) => b.count - a.count);
    const rc = (25 + 9 * Math.sqrt(cs.length)) * spread;
    cs.forEach((c, j) => { const [a, b, d] = fib(j, cs.length, cs.length === 1 ? 0 : rc); c.anchor = new THREE.Vector3(x + a, y + b, z + d); });
  });
  const prev = new Map(simNodes.map((n) => [n.key, n]));
  simNodes = VIS.map((i) => {
    const c = C[N[i].c], old = prev.get(keyOf(i)) || keep.get(keyOf(i));
    const j = (Math.random() - 0.5) * 20;
    const key = keyOf(i);
    return old ? { i, key, x: old.x ?? old[0], y: old.y ?? old[1], z: old.z ?? old[2], ax: c.anchor.x, ay: c.anchor.y, az: c.anchor.z }
      : { i, key, x: c.anchor.x + j, y: c.anchor.y + (Math.random() - 0.5) * 20, z: c.anchor.z + (Math.random() - 0.5) * 20, ax: c.anchor.x, ay: c.anchor.y, az: c.anchor.z };
  });
  const idx = new Map(simNodes.map((n, k) => [n.i, k]));
  const links = [];
  for (const e of G.edges) {
    if (e[3]) continue;
    const a = idx.get(e[0]), b = idx.get(e[1]);
    if (a === undefined || b === undefined) continue;
    links.push({ source: a, target: b, same: C[N[e[0]].c].sys === C[N[e[1]].c].sys });
  }
  if (sim) sim.stop();
  sim = forceSimulation(simNodes, 3)
    .force('link', forceLink(links).distance((l) => (l.same ? 14 : 40) * spread).strength((l) => (l.same ? 0.12 : 0.015)))
    .force('charge', forceManyBody().strength(-9 * spread).theta(0.95).distanceMax(120 * spread))
    .force('x', forceX((n) => n.ax).strength(0.06)).force('y', forceY((n) => n.ay).strength(0.06)).force('z', forceZ((n) => n.az).strength(0.06))
    .alpha(reheat).alphaDecay(0.04).velocityDecay(0.45)
    .stop();
  P = new Float32Array(N.length * 3).fill(NaN);
  syncPositions();
  buildScene();
}

function syncPositions() {
  for (const n of simNodes) { P[n.i * 3] = n.x; P[n.i * 3 + 1] = n.y; P[n.i * 3 + 2] = n.z; }
  for (const s of S) {
    let x = 0, y = 0, z = 0, k = 0;
    for (const c of s.colls) for (const i of c.recs) if (!Number.isNaN(P[i * 3])) { x += P[i * 3]; y += P[i * 3 + 1]; z += P[i * 3 + 2]; k++; }
    s.center = k ? new THREE.Vector3(x / k, y / k, z / k) : null;
    s.shown = k;
  }
  for (const c of C) {
    let x = 0, y = 0, z = 0, k = 0;
    for (const i of c.recs) if (!Number.isNaN(P[i * 3])) { x += P[i * 3]; y += P[i * 3 + 1]; z += P[i * 3 + 2]; k++; }
    c.center = k ? new THREE.Vector3(x / k, y / k, z / k) : null;
  }
}

function tickSim() {
  if (!sim || sim.alpha() < sim.alphaMin()) return false;
  const t0 = performance.now();
  do sim.tick(); while (performance.now() - t0 < 22 && sim.alpha() >= sim.alphaMin());
  syncPositions();
  for (const n of simNodes) keep.set(n.key, [n.x, n.y, n.z]);
  updateGeometry();
  return true;
}

// ------------------------------------------------------------------ сцена
const view = $('#view');
const renderer = new THREE.WebGLRenderer({ antialias: true, powerPreference: 'high-performance' });
renderer.setPixelRatio(Math.min(devicePixelRatio, 2));
view.prepend(renderer.domElement);
const scene = new THREE.Scene();
scene.background = new THREE.Color(0x03040a);
scene.fog = new THREE.FogExp2(0x03040a, 0.00022);
const camera = new THREE.PerspectiveCamera(55, 1, 0.5, 60000);
const controls = new OrbitControls(camera, renderer.domElement);
controls.enableDamping = true; controls.dampingFactor = 0.1; controls.zoomSpeed = 1.3; controls.screenSpacePanning = true;
controls.autoRotateSpeed = 0.35;
const composer = new EffectComposer(renderer);
composer.addPass(new RenderPass(scene, camera));
const bloom = new UnrealBloomPass(new THREE.Vector2(256, 256), 1.0, 0.55, 0.0);
composer.addPass(bloom);
composer.addPass(new OutputPass());

const pointVS = `
  attribute float size; attribute float alpha; attribute vec3 color;
  uniform float uScale; varying vec3 vColor; varying float vAlpha;
  void main() {
    vec4 mv = modelViewMatrix * vec4(position, 1.0);
    gl_PointSize = clamp(size * uScale / -mv.z, 1.5, 120.0);
    vColor = color; vAlpha = alpha;
    gl_Position = projectionMatrix * mv;
  }`;
const pointFS = `
  varying vec3 vColor; varying float vAlpha;
  void main() {
    vec2 d = gl_PointCoord - 0.5; float r = length(d) * 2.0;
    if (r > 1.0) discard;
    float core = smoothstep(0.55, 0.35, r);
    float halo = pow(1.0 - r, 2.2) * 0.55;
    float a = (core + halo) * vAlpha;
    if (a < 0.01) discard;
    vec3 c = mix(vColor, vec3(1.0), core * 0.45);
    gl_FragColor = vec4(c * a, a);
  }`;
const pointsMat = () => new THREE.ShaderMaterial({ uniforms: { uScale: { value: 400 } }, vertexShader: pointVS, fragmentShader: pointFS,
  transparent: true, depthWrite: false, blending: THREE.AdditiveBlending });
const lineMat = new THREE.ShaderMaterial({
  vertexShader: `attribute float alpha; attribute vec3 color; varying vec3 vC; varying float vA;
    void main(){ vC = color; vA = alpha; gl_Position = projectionMatrix * modelViewMatrix * vec4(position,1.0); }`,
  fragmentShader: `varying vec3 vC; varying float vA; void main(){ if (vA < 0.004) discard; gl_FragColor = vec4(vC * vA, vA); }`,
  transparent: true, depthWrite: false, blending: THREE.AdditiveBlending });

// звёздное небо
{
  const n = 5000, p = new Float32Array(n * 3), c = new Float32Array(n * 3), s = new Float32Array(n), a = new Float32Array(n);
  for (let k = 0; k < n; k++) {
    const [x, y, z] = fib(k, n, 14000 + Math.random() * 12000);
    p.set([x, y, z], k * 3);
    const t = Math.random(), col = new THREE.Color().setHSL(0.55 + t * 0.15, 0.4, 0.75);
    c.set([col.r, col.g, col.b], k * 3); s[k] = 18 + Math.random() * 40; a[k] = 0.25 + Math.random() * 0.6;
  }
  const geo = new THREE.BufferGeometry();
  geo.setAttribute('position', new THREE.BufferAttribute(p, 3)); geo.setAttribute('color', new THREE.BufferAttribute(c, 3));
  geo.setAttribute('size', new THREE.BufferAttribute(s, 1)); geo.setAttribute('alpha', new THREE.BufferAttribute(a, 1));
  const stars = new THREE.Points(geo, pointsMat()); stars.frustumCulled = false; stars.userData.stars = true;
  stars.material.fog = false;
  scene.add(stars);
  var starObj = stars;
}

let nodeObj = null, edgeObj = null, partObj = null;
let edgeList = [];        // индексы рёбер G.edges, показанных на сцене
let hiEdges = [];         // подсвеченные рёбра для частиц

function attr(geo, name, arr, n) { geo.setAttribute(name, new THREE.BufferAttribute(arr, n)); return geo.getAttribute(name); }
const nodeSize = (i) => 3 + 2.2 * Math.sqrt(N[i].deg);

function buildScene() {
  for (const o of [nodeObj, edgeObj, partObj]) if (o) { scene.remove(o); o.geometry.dispose(); }
  let geo = new THREE.BufferGeometry();
  const pos = new Float32Array(VIS.length * 3), col = new Float32Array(VIS.length * 3), sz = new Float32Array(VIS.length), al = new Float32Array(VIS.length);
  VIS.forEach((i, k) => { const c = sysOf(i).color3; col.set([c.r, c.g, c.b], k * 3); sz[k] = nodeSize(i); al[k] = 1; });
  attr(geo, 'position', pos, 3); attr(geo, 'color', col, 3); attr(geo, 'size', sz, 1); attr(geo, 'alpha', al, 1);
  nodeObj = new THREE.Points(geo, pointsMat()); nodeObj.frustumCulled = false; scene.add(nodeObj);
  const shown = new Set(VIS);
  edgeList = [];
  G.edges.forEach((e, k) => { if (shown.has(e[0]) && shown.has(e[1])) edgeList.push(k); });
  geo = new THREE.BufferGeometry();
  attr(geo, 'position', new Float32Array(edgeList.length * 6), 3);
  attr(geo, 'color', new Float32Array(edgeList.length * 6), 3);
  attr(geo, 'alpha', new Float32Array(edgeList.length * 2), 1);
  edgeObj = new THREE.LineSegments(geo, lineMat); edgeObj.frustumCulled = false; scene.add(edgeObj);
  // частицы по подсвеченным связям
  const PN = 900;
  geo = new THREE.BufferGeometry();
  attr(geo, 'position', new Float32Array(PN * 3), 3); attr(geo, 'color', new Float32Array(PN * 3), 3);
  attr(geo, 'size', new Float32Array(PN).fill(2.6), 1); attr(geo, 'alpha', new Float32Array(PN), 1);
  partObj = new THREE.Points(geo, pointsMat()); partObj.frustumCulled = false; scene.add(partObj);
  resizeScale();
  updateGeometry();
  restyle();
}

function updateGeometry() {
  if (!nodeObj) return;
  const pa = nodeObj.geometry.getAttribute('position');
  VIS.forEach((i, k) => { pa.array[k * 3] = P[i * 3]; pa.array[k * 3 + 1] = P[i * 3 + 1]; pa.array[k * 3 + 2] = P[i * 3 + 2]; });
  pa.needsUpdate = true;
  const ea = edgeObj.geometry.getAttribute('position');
  edgeList.forEach((k, j) => {
    const [s, d] = G.edges[k];
    ea.array.set([P[s * 3], P[s * 3 + 1], P[s * 3 + 2], P[d * 3], P[d * 3 + 1], P[d * 3 + 2]], j * 6);
  });
  ea.needsUpdate = true;
  labelsDirty = true;
}

function neighborhood() {
  if (!sel) return null;
  const amb = $('#amb').checked, depth = +$('#depth').value;
  let start;
  if (sel.t === 'rec') start = [sel.n];
  else if (sel.t === 'coll') start = C[sel.c].recs;
  else start = S[sel.s].colls.flatMap((c) => c.recs);
  const seen = new Set(start.filter(visibleRec));
  if (sel.t === 'rec') seen.add(sel.n);
  let front = [...seen];
  const D = sel.t === 'rec' ? depth : (sel.t === 'coll' ? 1 : 0);
  for (let d = 0; d < D; d++) {
    const next = [];
    for (const i of front) for (const k of [...outE[i], ...inE[i]]) {
      const e = G.edges[k]; if (e[3] && !amb) continue;
      const j = e[0] === i ? e[1] : e[0];
      if (!seen.has(j) && visibleRec(j)) { seen.add(j); next.push(j); }
    }
    front = next;
  }
  return seen;
}

const WHITE = new THREE.Color(1, 1, 1), OUTC = new THREE.Color(0xffb347), INC = new THREE.Color(0x5fd7ff);
function restyle() {
  if (!nodeObj) return;
  nb = neighborhood();
  const iso = $('#isolate').checked && nb, amb = $('#amb').checked, all = $('#alledges').checked;
  const al = nodeObj.geometry.getAttribute('alpha'), sz = nodeObj.geometry.getAttribute('size');
  VIS.forEach((i, k) => {
    al.array[k] = !nb ? 0.95 : nb.has(i) ? 1 : (iso ? 0 : 0.12);
    sz.array[k] = nodeSize(i) * (sel && sel.t === 'rec' && sel.n === i ? 2.2 : 1);
  });
  al.needsUpdate = true; sz.needsUpdate = true;
  const ea = edgeObj.geometry.getAttribute('alpha'), ec = edgeObj.geometry.getAttribute('color');
  const focus = sel ? (sel.t === 'rec' ? new Set([sel.n]) : null) : null;
  hiEdges = [];
  edgeList.forEach((k, j) => {
    const [s, d, , am] = G.edges[k];
    let a, c1 = sysOf(s).color3, c2 = sysOf(d).color3;
    if (am && !amb) a = 0;
    else if (nb && nb.has(s) && nb.has(d)) {
      a = am ? 0.3 : 0.75;
      if (focus && focus.has(s)) { c1 = c2 = OUTC; hiEdges.push(k); } else if (focus && focus.has(d)) { c1 = c2 = INC; hiEdges.push(k); }
      else if (!focus) hiEdges.push(k);
    } else a = (!all || iso) ? 0 : (am ? 0.03 : 0.11) * (nb ? 0.35 : 1);
    ea.array[j * 2] = ea.array[j * 2 + 1] = a;
    ec.array.set([c1.r, c1.g, c1.b, c2.r, c2.g, c2.b], j * 6);
  });
  if (hiEdges.length > 1500) hiEdges = hiEdges.slice(0, 1500);
  ea.needsUpdate = true; ec.needsUpdate = true;
  $('#stats').textContent = `показано ${VIS.length} из ${N.length} записей · связей ${edgeList.length}` +
    (G.errors.length ? ` · ошибок ${G.errors.length}` : '');
  labelsDirty = true;
}

function updateParticles(t) {
  if (!partObj) return;
  const pa = partObj.geometry.getAttribute('position'), pc = partObj.geometry.getAttribute('color'), pl = partObj.geometry.getAttribute('alpha');
  const n = pl.count, E = hiEdges.length;
  for (let k = 0; k < n; k++) {
    if (!E || k >= E * 2) { pl.array[k] = 0; continue; }
    const e = G.edges[hiEdges[k % E]], ph = ((t * 0.00045) + (k / E) * 0.5 + (k % E) * 0.137) % 1;
    const s = e[0], d = e[1];
    pa.array[k * 3] = P[s * 3] + (P[d * 3] - P[s * 3]) * ph;
    pa.array[k * 3 + 1] = P[s * 3 + 1] + (P[d * 3 + 1] - P[s * 3 + 1]) * ph;
    pa.array[k * 3 + 2] = P[s * 3 + 2] + (P[d * 3 + 2] - P[s * 3 + 2]) * ph;
    const c = sel && sel.t === 'rec' ? (s === sel.n ? OUTC : INC) : sysOf(s).color3;
    pc.array.set([c.r, c.g, c.b], k * 3); pl.array[k] = 0.9;
  }
  pa.needsUpdate = true; pc.needsUpdate = true; pl.needsUpdate = true;
}

// ------------------------------------------------------------------ подписи, наведение, выбор
const labelsEl = $('#labels');
let labelsDirty = true, lastLabels = 0;
const tmpV = new THREE.Vector3();

function toScreen(x, y, z) {
  tmpV.set(x, y, z).project(camera);
  if (tmpV.z > 1 || tmpV.z < -1) return null;
  return [(tmpV.x + 1) / 2 * view.clientWidth, (1 - tmpV.y) / 2 * view.clientHeight];
}

function updateLabels() {
  const cam = camera.position, out = [];
  const iso = $('#isolate').checked && nb;
  for (const s of S) {
    if (!s.center || !sysOn.has(s.id)) continue;
    if (iso && !(sel && sel.t === 'sys' && S[sel.s] === s)) continue;
    const p = toScreen(s.center.x, s.center.y, s.center.z); if (!p) continue;
    out.push({ s: p, d: 0, pri: 0, name: s.label, color: s.color });
  }
  const camD = cam.distanceTo(controls.target);
  for (const c of C) {
    if (!c.center || !sysOn.has(S[c.sys].id) || c.kind === 'file' || c.recs.length < 3) continue;
    const d = cam.distanceTo(c.center);
    if (d > 650 || (iso && !c.recs.some((i) => nb.has(i)))) continue;
    const p = toScreen(c.center.x, c.center.y, c.center.z); if (!p) continue;
    out.push({ s: p, d, pri: 1, name: c.kind, color: S[c.sys].color });
  }
  const cand = [];
  for (const i of VIS) {
    const inNb = nb && nb.has(i);
    if (iso && !inNb) continue;
    const x = P[i * 3], y = P[i * 3 + 1], z = P[i * 3 + 2];
    const d = Math.hypot(x - cam.x, y - cam.y, z - cam.z);
    const reach = 90 + 30 * Math.sqrt(N[i].deg);
    if (!inNb && d > reach) continue;
    cand.push([(inNb ? 0.3 : 1) * d / (1 + Math.sqrt(N[i].deg)), i, d]);
  }
  cand.sort((a, b) => a[0] - b[0]);
  for (const [, i, d] of cand.slice(0, 260)) {
    const p = toScreen(P[i * 3], P[i * 3 + 1], P[i * 3 + 2]); if (!p) continue;
    out.push({ s: p, d, pri: 2, name: N[i].id, cls: sel && sel.t === 'rec' && sel.n === i ? 'sel' : '' });
  }
  out.sort((a, b) => a.pri - b.pri || a.d - b.d);
  const placed = [], w = view.clientWidth, h = view.clientHeight;
  labelsEl.textContent = '';
  for (const o of out) {
    const [x, y] = o.s;
    if (x < 0 || y < 0 || x > w || y > h) continue;
    const bw = o.name.length * (o.pri === 0 ? 9.5 : 6.5) / 2 + 4, bh = o.pri === 0 ? 12 : 8;
    if (o.cls !== 'sel' && placed.some((p) => Math.abs(p[0] - x) < p[2] + bw && Math.abs(p[1] - y) < p[3] + bh)) continue;
    placed.push([x, y, bw, bh]);
    const e = el('div', { class: `lbl c${o.pri} ${o.cls || ''}` }, o.name);
    if (o.color && o.pri < 2) e.style.color = o.color;
    e.style.left = x + 'px'; e.style.top = y + 'px';
    labelsEl.append(e);
    if (placed.length > 300) break;
  }
  void camD;
}

let pxScale = 400;
function pick(mx, my) {
  if (!nodeObj) return null;
  let best = null, bd = 1e9;
  const al = nodeObj.geometry.getAttribute('alpha').array, sz = nodeObj.geometry.getAttribute('size').array;
  const camv = new THREE.Vector3();
  VIS.forEach((i, k) => {
    if (al[k] < 0.05) return;
    const s = toScreen(P[i * 3], P[i * 3 + 1], P[i * 3 + 2]); if (!s) return;
    camv.set(P[i * 3], P[i * 3 + 1], P[i * 3 + 2]).applyMatrix4(camera.matrixWorldInverse);
    const px = Math.min(120, Math.max(1.5, sz[k] * pxScale / -camv.z)) * 0.35;
    const d = Math.hypot(s[0] - mx, s[1] - my);
    if (d < px + 4 && d < bd) { bd = d; best = { t: 'rec', n: i }; }
  });
  return best;
}

let down = null;
renderer.domElement.addEventListener('pointerdown', (e) => { down = [e.clientX, e.clientY]; stopRotate(); });
renderer.domElement.addEventListener('wheel', stopRotate);
renderer.domElement.addEventListener('pointerup', (e) => {
  if (!down || Math.hypot(e.clientX - down[0], e.clientY - down[1]) > 4 || e.button !== 0) return;
  const r = renderer.domElement.getBoundingClientRect();
  const hit = pick(e.clientX - r.left, e.clientY - r.top);
  if (hit) select(hit, false); else { sel = null; cur = null; restyle(); renderPanel(); renderLegend(); }
});
renderer.domElement.addEventListener('dblclick', (e) => {
  const r = renderer.domElement.getBoundingClientRect();
  const hit = pick(e.clientX - r.left, e.clientY - r.top);
  if (hit) select(hit, true);
});
const hoverEl = $('#hover');
let hoverT = 0;
renderer.domElement.addEventListener('pointermove', (e) => {
  const now = performance.now(); if (now - hoverT < 60 || !nodeObj) return; hoverT = now;
  const r = renderer.domElement.getBoundingClientRect();
  const hit = pick(e.clientX - r.left, e.clientY - r.top);
  if (!hit) { hoverEl.style.display = 'none'; return; }
  const n = N[hit.n];
  hoverEl.textContent = `${n.id} · ${C[n.c].label} · связей ${outE[n.i].length + inE[n.i].length}`;
  hoverEl.style.borderColor = sysOf(n.i).color;
  hoverEl.style.display = 'block';
  hoverEl.style.left = (e.clientX - r.left + 14) + 'px'; hoverEl.style.top = (e.clientY - r.top + 10) + 'px';
});

let fly = null;
function flyTo(pos, dist) {
  if (!pos) return;
  stopRotate();
  const dir = camera.position.clone().sub(controls.target).normalize();
  fly = { t0: performance.now(), dur: 900, fromT: controls.target.clone(), fromP: camera.position.clone(),
    toT: pos.clone(), toP: pos.clone().add(dir.multiplyScalar(Math.max(dist, 20))) };
}
function recPos(i) { return Number.isNaN(P[i * 3]) ? null : new THREE.Vector3(P[i * 3], P[i * 3 + 1], P[i * 3 + 2]); }
function spanOf(recs) {
  let c = new THREE.Vector3(), k = 0;
  for (const i of recs) { const p = recPos(i); if (p) { c.add(p); k++; } }
  if (!k) return null;
  c.divideScalar(k);
  let r = 0; for (const i of recs) { const p = recPos(i); if (p) r = Math.max(r, p.distanceTo(c)); }
  return [c, r];
}

function select(hit, go) {
  sel = hit;
  if (hit.t === 'rec') {
    if (!visibleRec(hit.n)) { sysOn.add(sysOf(hit.n).id); tagOn.clear(); renderTags(); startSim(0.3); }
    if (go) flyTo(recPos(hit.n), 110);
    loadRecord(hit.n);
  } else {
    cur = null;
    const recs = hit.t === 'coll' ? C[hit.c].recs : S[hit.s].colls.flatMap((c) => c.recs);
    const sp = spanOf(recs);
    if (go && sp) flyTo(sp[0], sp[1] * 2.4 + 60);
    renderPanel();
  }
  restyle(); renderLegend();
}

// ------------------------------------------------------------------ легенда систем и теги
function renderLegend() {
  const box = $('#legend'); box.textContent = '';
  const all = el('input', { type: 'checkbox' });
  all.checked = S.every((s) => sysOn.has(s.id) || !s.count);
  all.onchange = () => { for (const s of S) all.checked ? sysOn.add(s.id) : sysOn.delete(s.id); afterFilter(); };
  box.append(el('div', { class: 'legend-head' }, el('label', {}, all, ' все системы'), el('span', { class: 'mut' }, 'клик — показать, ▸ — коллекции')));
  for (const s of S) {
    if (!s.count) continue;
    const cb = el('input', { type: 'checkbox', onclick: (e) => e.stopPropagation() });
    cb.checked = sysOn.has(s.id);
    cb.onchange = () => { cb.checked ? sysOn.add(s.id) : sysOn.delete(s.id); afterFilter(); };
    const kids = el('div', { class: 'tree-kids', style: s.open ? '' : 'display:none' });
    const isSel = sel && sel.t === 'sys' && S[sel.s] === s;
    box.append(el('div', { class: 'legend-item' + (sysOn.has(s.id) ? '' : ' dimmed') + (isSel ? ' on' : '') },
      cb, el('span', { class: 'legend-dot', style: `background:${s.color};box-shadow:0 0 8px ${s.color}` }),
      el('span', { class: 'legend-label', onclick: () => { if (!sysOn.has(s.id)) { sysOn.add(s.id); afterFilter(); } select({ t: 'sys', s: s.i }, true); } }, s.label),
      el('span', { class: 'legend-count' }, s.count),
      el('span', { class: 'legend-open', onclick: () => { s.open = !s.open; renderLegend(); } }, s.open ? '▾' : '▸')), kids);
    if (s.open) {
      for (const c of [...s.colls].sort((a, b) => b.count - a.count)) {
        kids.append(el('div', { class: 'tree-row' + (sel && sel.t === 'coll' && sel.c === c.i ? ' on' : ''), title: c.label,
          onclick: () => select({ t: 'coll', c: c.i }, true) },
        c.kind === 'file' ? c.file.split('/').pop() : c.kind, el('span', { class: 'mut' }, ' ' + c.file.replace(/\.json$/, '')), el('span', { class: 'cnt' }, c.count)));
      }
    }
  }
}

function renderTags() {
  const box = $('#tagchips'); box.textContent = '';
  for (const t of tagOn) box.append(el('span', { class: 'chip on', title: 'убрать', onclick: () => { tagOn.delete(t); renderTags(); afterFilter(); } }, '#' + t, ' ×'));
}
$('#tagin').addEventListener('change', (e) => {
  const t = e.target.value.trim(); e.target.value = '';
  if (t) { tagOn.add(t); renderTags(); afterFilter(); }
});

function afterFilter() { startSim(0.5); renderLegend(); }

function sysPanel(s) {
  const box = el('div', {},
    el('h3', {}, el('span', { class: 'legend-dot', style: `display:inline-block;background:${s.color}` }), ' ', s.label, ' ', el('small', {}, `${s.count} записей`)),
    el('div', { class: 'path' }, 'Каталог систем: tools/content_graph/systems.json (регэкспы по «файл#вид»)'));
  for (const c of [...s.colls].sort((a, b) => b.count - a.count)) {
    box.append(el('div', { class: 'link', style: 'cursor:pointer', onclick: () => select({ t: 'coll', c: c.i }, true) },
      el('span', { class: 'f' }, c.count), c.kind === 'file' ? c.file : c.label));
  }
  return box;
}

// ------------------------------------------------------------------ панель справа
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
    el('h3', {}, el('span', { class: 'dot', style: `background:${S[c.sys].color}` }), ' ', cur.id, ' ', el('small', {}, `${c.kind} · ${S[c.sys].label} · связей ${outE[cur.n].length + inE[cur.n].length}`)),
    el('div', { class: 'path' }, cur.file, ' › ', JSON.stringify(cur.path)),
    el('div', { class: 'row' },
      el('button', { onclick: () => flyTo(recPos(cur.n), 70) }, 'лететь'),
      c.kind !== 'file' && el('button', { onclick: () => newRecord(c, cur.value) }, 'дублировать'),
      c.kind !== 'file' && el('button', { class: 'danger', onclick: deleteRecord }, 'удалить запись')));
}

function renderPanel() {
  const p = $('#panel'); p.textContent = '';
  if (sel && sel.t === 'coll' && !cur) return p.append(collPanel(C[sel.c]));
  if (sel && sel.t === 'sys' && !cur) return p.append(sysPanel(S[sel.s]));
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
    el('h3', {}, c.kind === 'file' ? c.file.split('/').pop() : c.kind, ' ', el('small', {}, `${c.count} записей · ${S[c.sys].label}`)),
    el('div', { class: 'path' }, c.file, c.path.length ? ' › ' + JSON.stringify(c.path) : '', c.map ? '  (карта id → объект)' : ''),
    el('div', { class: 'row' },
      c.kind !== 'file' && el('button', { class: 'primary', onclick: () => newRecord(c, null) }, '+ новая запись'),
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
    status(r.validate.code === 0, (r.changed === false ? 'без изменений · ' : 'записано ' + (r.file || '') + ' · ') + 'валидатор: ' + (last || ('код ' + r.validate.code)), r.validate.out);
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
  else {
    const key = c.id_key || 'id';
    v = base ? JSON.parse(JSON.stringify(base)) : {};
    v = { [key]: id, ...Object.fromEntries(Object.entries(v).filter(([k]) => k !== key)) };
  }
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
  const keepSel = pendingSelect || (cur ? { file: cur.file, id: cur.id } : null);
  const keepColl = sel && sel.t === 'coll' ? C[sel.c].label : null;
  const keepSys = sel && sel.t === 'sys' ? S[sel.s].id : null;
  pendingSelect = null;
  ingest(await api('/api/graph'));
  sel = null; cur = null;
  startSim(0.25);
  if (keepSel) {
    const i = (byId.get(keepSel.id) || []).find((j) => C[N[j].c].file === keepSel.file);
    if (i !== undefined) { sel = { t: 'rec', n: i }; await loadRecord(i); }
  } else if (keepColl) {
    const c = C.find((x) => x.label === keepColl); if (c) sel = { t: 'coll', c: c.i };
  } else if (keepSys) {
    const s = S.find((x) => x.id === keepSys); if (s) sel = { t: 'sys', s: s.i };
  }
  restyle(); renderPanel(); renderLegend();
}

$('#search').addEventListener('keydown', (e) => {
  if (e.key !== 'Enter') return;
  const q = e.target.value.trim(); if (!q) return;
  if (q.startsWith('@')) { const c = C.find((x) => x.label === q.slice(1)); if (c) select({ t: 'coll', c: c.i }, true); return; }
  let hits = byId.get(q);
  if (!hits) hits = N.filter((n) => n.id.includes(q)).map((n) => n.i);
  if (hits) hits = [...hits].sort((a, b) => (visibleRec(b) - visibleRec(a)) || (C[N[a].c].map - C[N[b].c].map) || (N[b].deg - N[a].deg));
  if (hits && hits.length) select({ t: 'rec', n: hits[0] }, true);
  else { const c = C.find((x) => x.label.includes(q)); if (c) select({ t: 'coll', c: c.i }, true); else status(false, 'не найдено: ' + q); }
});
for (const id of ['#amb', '#alledges', '#isolate', '#depth']) $(id).addEventListener('change', restyle);
$('#linked').addEventListener('change', afterFilter);
$('#spread').addEventListener('change', () => startSim(0.6));
$('#home').onclick = () => { sel = null; cur = null; restyle(); renderPanel(); renderLegend(); fitAll(); };
$('#rotate').addEventListener('change', (e) => { controls.autoRotate = e.target.checked; });
function stopRotate() { controls.autoRotate = false; $('#rotate').checked = false; }
window.addEventListener('keydown', (e) => {
  if (e.key === 'Escape' && !['TEXTAREA', 'INPUT'].includes(document.activeElement.tagName)) { sel = null; cur = null; restyle(); renderPanel(); renderLegend(); }
});

function fitAll() {
  const sp = spanOf(VIS);
  if (sp) flyTo(sp[0], sp[1] * 2.1 + 100);
}

// ------------------------------------------------------------------ цикл
function resizeScale() {
  const h = view.clientHeight;
  pxScale = h / (2 * Math.tan(THREE.MathUtils.degToRad(camera.fov) / 2));
  for (const o of [nodeObj, partObj, starObj]) if (o) o.material.uniforms.uScale.value = pxScale;
}
function resize() {
  const w = view.clientWidth, h = view.clientHeight;
  renderer.setSize(w, h); composer.setSize(w, h); bloom.setSize(w, h);
  camera.aspect = w / h; camera.updateProjectionMatrix();
  resizeScale(); labelsDirty = true;
}
window.addEventListener('resize', resize);
controls.addEventListener('change', () => { labelsDirty = true; });

let settledFit = false;
function frame(t) {
  requestAnimationFrame(frame);
  const moving = tickSim();
  if (!moving && !settledFit) { settledFit = true; fitAll(); }
  if (fly) {
    const k = Math.min(1, (t - fly.t0) / fly.dur), e = k * k * (3 - 2 * k);
    controls.target.lerpVectors(fly.fromT, fly.toT, e);
    camera.position.lerpVectors(fly.fromP, fly.toP, e);
    if (k >= 1) fly = null;
    labelsDirty = true;
  }
  controls.update();
  if (controls.autoRotate) labelsDirty = true;
  updateParticles(t);
  composer.render();
  if (labelsDirty && t - lastLabels > 100) { lastLabels = t; labelsDirty = false; updateLabels(); }
}

(async () => {
  ingest(await api('/api/graph'));
  resize();
  startSim(1);
  camera.position.set(0, 600, 1700); controls.target.set(0, 0, 0);
  controls.autoRotate = true;
  renderLegend();
  if (G.errors.length) status(false, 'ошибки: ' + G.errors.map((e) => e.file).join(', '), G.errors.map((e) => e.file + ': ' + e.error).join('\n'));
  else status(true, 'загружено ' + G.root);
  window.__cg = { get N() { return N; }, get VIS() { return VIS; }, get sim() { return sim; }, S: () => S, select, sysOn, tagOn, afterFilter };
  requestAnimationFrame(frame);
})();

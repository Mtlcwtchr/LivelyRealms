#!/usr/bin/env python3
"""Altera: эталонный генератор истории тестового мира (задача E, v0.1).
LR-238: эталон для порта на C++ (src/sim/history/histgen.cpp); менять их вместе и пересобирать
tests/data/history/expected.json через make_expected.py.

карта → культуры и дома-основатели → N лет истории (L3, шаг год) → срез «сейчас» → ремонт → проверки.
Один seed даёт один и тот же мир. Все тексты — ключи локализации (loc/<lang>/*.json).

  python histgen.py                          # мир из data/test_world.json, вывод в out/seed_<seed>/
  python histgen.py --seed 7 --years 150 --preset border --lang ru,en
  python histgen.py --selftest               # 5 сидов: проверки, детерминизм, локали
"""
import argparse
import copy
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from hashing import shash, unit  # noqa: E402
from loc import Locale, Renderer, validate_locales  # noqa: E402

# LR-238: in the repo the reference reads the fixture tests/data/history (the same inputs
# the C++ port is checked against, traits/knowledge included); HISTGEN_DATA overrides it.
REPO = os.path.dirname(os.path.dirname(HERE))
DATA = os.environ.get("HISTGEN_DATA", os.path.join(REPO, "tests", "data", "history"))
LOC = os.path.join(HERE, "loc")
CONTENT_AI = DATA
SEASONS = ("spring", "summer", "autumn", "winter")
VERSION = "altera.hist/0.1"


def jload(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def set_path(d, path, value):
    keys = path.split(".")
    for k in keys[:-1]:
        d = d.setdefault(k, {})
    d[keys[-1]] = value


# ---------------------------------------------------------------- карта

class Map:
    """Карта-заглушка на клетках cell_m: высота, река, биом, плодородие, лес. Только арифметика."""

    def __init__(self, tw, seed):
        self.cell_m = tw["cell_m"]
        self.n = tw["size_m"] // self.cell_m
        self.biomes = {b["id"]: b for b in tw["biomes"]}
        n = self.n
        self.h = [[self._noise(seed, "h", x, y) for x in range(n)] for y in range(n)]
        self.f = [[self._noise(seed, "f", x, y) for x in range(n)] for y in range(n)]
        self.river = set()
        if tw.get("river"):
            x = n // 4 + int(unit(seed, "river0") * n / 2)
            for y in range(n):
                self.river.add((x, y))
                step = int(unit(seed, "river", y) * 3) - 1
                if step:
                    nx = max(1, min(n - 2, x + step))
                    self.river.add((nx, y))
                    x = nx
        self.wdist = self._dist(self.river)
        self.biome = [[self._biome(x, y) for x in range(n)] for y in range(n)]

    def _noise(self, seed, tag, x, y):
        v, amp, tot = 0.0, 1.0, 0.0
        for o, step in enumerate((16, 8, 4)):
            gx, gy = x // step, y // step
            tx, ty = (x % step) / step, (y % step) / step
            c = [[unit(seed, tag, o, gx + i, gy + j) for i in (0, 1)] for j in (0, 1)]
            top = c[0][0] * (1 - tx) + c[0][1] * tx
            bot = c[1][0] * (1 - tx) + c[1][1] * tx
            v += amp * (top * (1 - ty) + bot * ty)
            tot += amp
            amp *= 0.5
        return v / tot

    def _dist(self, src):
        INF = 10 ** 6
        d = [[INF] * self.n for _ in range(self.n)]
        q = sorted(src)
        for x, y in q:
            d[y][x] = 0
        i = 0
        while i < len(q):
            x, y = q[i]
            i += 1
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                nx, ny = x + dx, y + dy
                if 0 <= nx < self.n and 0 <= ny < self.n and d[ny][nx] > d[y][x] + 1:
                    d[ny][nx] = d[y][x] + 1
                    q.append((nx, ny))
        return d

    def _biome(self, x, y):
        if self.wdist[y][x] <= 2 and self.h[y][x] < 0.5:
            return "marsh"
        if self.f[y][x] > 0.55:
            return "forest"
        return "meadow"

    def cell(self, x, y):
        b = self.biomes[self.biome[y][x]]
        fert = b["fertility"] + (0.2 if self.wdist[y][x] <= 3 else 0.0)
        if (x, y) in self.river:
            fert = 0.0
        return {"biome": b["id"], "fert": fert, "wood": b["wood"], "stone": 1.0 if self.h[y][x] > 0.68 else 0.0}

    def around(self, cx, cy, r):
        for y in range(max(0, cy - r), min(self.n, cy + r + 1)):
            for x in range(max(0, cx - r), min(self.n, cx + r + 1)):
                if (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r:
                    yield x, y

    def rows(self):
        code = {"meadow": "m", "forest": "f", "marsh": "w"}
        return ["".join("~" if (x, y) in self.river else code[self.biome[y][x]] for x in range(self.n)) for y in range(self.n)]


# ---------------------------------------------------------------- история

class History:
    def __init__(self, tw, rules, cultures, traits, knowledge, seed=None, years=None):
        self.tw = tw
        self.H = tw["history"]
        self.R = rules
        self.seed = tw["seed"] if seed is None else seed
        self.years = self.H["years"] if years is None else years
        self.vol = self.H["volatility"]
        self.C = {c["id"]: c for c in cultures["cultures"]}
        self.T = {t["id"]: t for t in traits["traits"]}
        self.T_excl = [set(p) for p in traits.get("exclusive", [])]
        self.K = {k["id"]: k for k in knowledge["knowledge"]}
        self.K_house = knowledge["household_must"]
        self.K_settle = knowledge["settlement_must"]
        self.map = Map(tw, self.seed)
        self.people, self.hh, self.dyn, self.st, self.mand = {}, {}, {}, {}, {}
        self.bld, self.events, self.feuds, self.srel = {}, [], {}, {}
        self.repairs, self.stats = [], []
        self.ctr = {}
        self.y = 0
        self.year_stat = None
        self.famine = {}

    # --- служебное
    def r(self, *tags):
        return unit(self.seed, self.y, *tags)

    def nid(self, kind):
        self.ctr[kind] = self.ctr.get(kind, 0) + 1
        return "%s%04d" % (kind, self.ctr[kind])

    def age(self, p):
        return self.y - p["born"]

    def stage(self, p):
        a, A = self.age(p), self.R["ages"]
        return "elder" if a >= A["elder"] else "adult" if a >= A["adult"] else "youth" if a >= A["youth"] else "child"

    def alive(self, pid):
        p = self.people.get(pid)
        return p is not None and p["died"] is None and p["status"] != "gone"

    def residents(self, sid):
        out = []
        for h in self.st[sid]["households"]:
            out += self.hh[h]["members"]
        return sorted(out)

    def adults(self, sid):
        return [p for p in self.residents(sid) if self.stage(self.people[p]) in ("adult", "elder")]

    def known_in(self, sid):
        k = set()
        for p in self.adults(sid):
            k |= set(self.people[p]["knows"])
        return k

    def alive_st(self):
        return [s for s in sorted(self.st) if self.st[s]["status"] == "alive"]

    def dist_m(self, a, b):
        ax, ay = self.st[a]["cell"]
        bx, by = self.st[b]["cell"]
        return (((ax - bx) ** 2 + (ay - by) ** 2) ** 0.5) * self.map.cell_m

    def rel(self, a, b):
        return self.people[a]["rel"].setdefault(b, {})

    def radd(self, a, b, key, v):
        if a == b or not self.alive(a) or not self.alive(b):
            return
        r = self.rel(a, b)
        r[key] = max(-1.0, min(1.0, r.get(key, 0.0) + v))

    def rget(self, a, b, key):
        return self.people[a]["rel"].get(b, {}).get(key, 0.0)

    def has(self, pid, t):
        return t in self.people[pid]["traits"]

    def kin(self, a, b, degree):
        A, B = self.people[a], self.people[b]
        pa = {A["father"], A["mother"]} - {None}
        pb = {B["father"], B["mother"]} - {None}
        if a in pb or b in pa or (pa & pb):
            return True
        if degree >= 2:
            ga = set(pa)
            for x in pa:
                ga |= {self.people[x]["father"], self.people[x]["mother"]} - {None}
            gb = set(pb)
            for x in pb:
                gb |= {self.people[x]["father"], self.people[x]["mother"]} - {None}
            if a in gb or b in ga or (ga & gb):
                return True
        return False

    # --- имена (слоги языка культуры, рисуются письмом локали)
    def name_parts(self, cul, sex, tag):
        N = self.C[cul]["names"]
        s = ["o%d" % (shash(self.seed, tag, "o") % len(N["onset"]))]
        if unit(self.seed, tag, "mc") < N["mid_chance"]:
            s.append("i%d" % (shash(self.seed, tag, "i") % len(N["mid"])))
        end = "end_m" if sex == "m" else "end_f"
        s.append(("m%d" if sex == "m" else "f%d") % (shash(self.seed, tag, "e") % len(N[end])))
        return {"c": cul, "s": s}

    def name_of(self, ref, script):
        if "p" in ref:
            nm = self.people[ref["p"]]["name"]
        elif "s" in ref:
            nm = self.st[ref["s"]]["name"]
        elif "d" in ref:
            nm = self.dyn[ref["d"]]["name"]
        else:
            return "?"
        N = self.C[nm["c"]]["names"]
        tab = {"o": "onset", "i": "mid", "m": "end_m", "f": "end_f", "h": "house", "p": "place"}
        col = 1 if script == "cyr" else 0
        s = "".join(N[tab[x[0]]][int(x[1:])][col] for x in nm["s"])
        return s[:1].upper() + s[1:]

    def sex_of(self, ref):
        return self.people[ref["p"]]["sex"] if ref and "p" in ref else None

    # --- события и память
    def emit(self, etype, args, place=None, who=(), key=None, known=True, extra=None):
        spec = self.R["events"][etype]
        ev = {"id": "e%05d" % (len(self.events) + 1), "y": self.y,
              "season": SEASONS[shash(self.seed, self.y, len(self.events)) % 4],
              "type": etype, "key": key or "hist.ev." + etype, "args": args, "sig": spec["sig"],
              "place": place, "who": [[p, r] for p, r in who], "known": known}
        if extra:
            ev.update(extra)
        self.events.append(ev)
        self.year_stat[etype] = self.year_stat.get(etype, 0) + 1
        mem = spec.get("mem")
        if mem:
            self.remember(ev, mem)
        if spec.get("legend") and place and place in self.st:
            self.st[place]["legends"].append(ev["id"])
        return ev

    def remember(self, ev, mtype):
        M = self.R["memory"]
        got = {}
        for pid, role in ev["who"]:
            if self.alive(pid):
                got[pid] = {"ev": ev["id"], "type": mtype, "role": role, "sig": ev["sig"], "src": "saw", "cert": 1.0}
        if ev["known"]:
            for pid, role in ev["who"]:
                if pid not in self.people:
                    continue
                p = self.people[pid]
                near = set(self.hh[p["hh"]]["members"]) if p["hh"] in self.hh else set()
                near |= {p["father"], p["mother"], p["spouse"]} | set(p["children"])
                for q in sorted(near - {None}):
                    if q not in got and self.alive(q):
                        got[q] = {"ev": ev["id"], "type": "death_kin" if ev["type"] == "death" else mtype,
                                  "role": "kin", "sig": ev["sig"] * M["heard"], "src": "heard", "cert": M["heard"]}
            if ev["sig"] >= M["rumor_sig"] and ev["place"] in self.st:
                for q in self.residents(ev["place"]):
                    if q not in got:
                        got[q] = {"ev": ev["id"], "type": mtype, "role": "witness", "sig": ev["sig"] * 0.5,
                                  "src": "rumor", "cert": M["rumor"]}
        for q in sorted(got):
            self.people[q]["mem"].append(got[q])

    # --- люди
    def roll_traits(self, cul, tag, parents=()):
        w = self.C[cul]["trait_weights"]
        out = []
        for par in parents:
            for t in self.people[par]["traits"]:
                if t not in out and unit(self.seed, tag, "inh", par, t) < self.T[t].get("inherit", 0.2) \
                        and not any(t in e and (e - {t}) & set(out) for e in self.T_excl):
                    out.append(t)
        want = 2 + (1 if unit(self.seed, tag, "n3") < 0.4 else 0)
        ids = sorted(self.T)
        i = 0
        while len(out) < want and i < 12:
            tot = sum(self.T[t].get("weight_in_pool", 1.0) * w.get(t, 1.0) for t in ids)
            x = unit(self.seed, tag, "tr", i) * tot
            for t in ids:
                x -= self.T[t].get("weight_in_pool", 1.0) * w.get(t, 1.0)
                if x <= 0:
                    break
            if t not in out and not any(t in e and (e - {t}) & set(out) for e in self.T_excl):
                out.append(t)
            i += 1
        return sorted(out)

    def new_person(self, cul, sex, born, dyn, father=None, mother=None, tag=None):
        pid = self.nid("p")
        tag = tag or pid
        p = {"id": pid, "name": self.name_parts(cul, sex, pid), "cul": cul, "sex": sex, "born": born,
             "died": None, "cause": None, "father": father, "mother": mother, "spouse": None, "children": [],
             "dyn": dyn, "settle": None, "hh": None, "traits": self.roll_traits(cul, pid, [x for x in (father, mother) if x]),
             "knows": [], "status": None, "mem": [], "rel": {}}
        self.people[pid] = p
        self.dyn[dyn]["members"].append(pid)
        for par in (father, mother):
            if par:
                self.people[par]["children"].append(pid)
        return pid

    def start_knowledge(self, pid):
        p = self.people[pid]
        a = self.age(p)
        bias = self.C[p["cul"]]["knowledge_bias"]
        for k in sorted(self.K):
            K = self.K[k]
            st = K.get("start")
            ok = (st == "all_from_child" and a >= 6) or (st == "all_from_youth" and a >= 12) or (st == "all_adults" and a >= 16)
            if not st and a >= 16:
                ok = unit(self.seed, "sk", pid, k) < K.get("start_chance_adult", 0) * bias.get(k, 1.0)
            if ok and all(r in p["knows"] for r in K["requires"]):
                p["knows"].append(k)
        p["knows"].sort()

    def new_dynasty(self, cul, founder_name, branch_of=None):
        did = self.nid("d")
        N = self.C[cul]["names"]
        self.dyn[did] = {"id": did, "name": {"c": cul, "s": [founder_name["s"][0], "h%d" % (shash(self.seed, did) % len(N["house"]))]},
                         "cul": cul, "founder": None, "head": None, "branch_of": branch_of, "created": self.y,
                         "extinct": None, "members": [], "relics": [], "reputation": 0.0}
        return did

    def new_household(self, sid, head, dyn):
        hid = self.nid("h")
        self.hh[hid] = {"id": hid, "settle": sid, "head": head, "members": [], "house": None, "dyn": dyn, "since": self.y}
        self.st[sid]["households"].append(hid)
        return hid

    def move(self, pid, hid):
        p = self.people[pid]
        if p["hh"] in self.hh and pid in self.hh[p["hh"]]["members"]:
            self.hh[p["hh"]]["members"].remove(pid)
        self.hh[hid]["members"].append(pid)
        self.hh[hid]["members"].sort()
        p["hh"], p["settle"] = hid, self.hh[hid]["settle"]

    def founder_family(self, cul, sid, tag):
        """Дом-основатель: глава, супруг(а), дети, иногда старик-родитель. Каждый такой дом — своя династия."""
        lin = self.C[cul]["norms"]["lineage"]
        hsex = "m" if lin == "patrilineal" else "f"
        tmp = self.name_parts(cul, hsex, tag + "h")
        did = self.new_dynasty(cul, tmp)
        ha = 20 + int(unit(self.seed, tag, "ha") * 20)
        head = self.new_person(cul, hsex, self.y - ha, did, tag=tag + "h")
        self.people[head]["name"] = tmp
        self.dyn[did]["founder"] = self.dyn[did]["head"] = head
        hid = self.new_household(sid, head, did)
        self.move(head, hid)
        lo, hi = self.H["people_per_founder"]
        size = lo + int(unit(self.seed, tag, "sz") * (hi - lo + 1))
        if size >= 2:
            ssex = "f" if hsex == "m" else "m"
            sa = max(16, ha + int(unit(self.seed, tag, "sa") * 9) - 4)
            sp = self.new_person(cul, ssex, self.y - sa, did, tag=tag + "s")
            self.people[sp]["spouse"], self.people[head]["spouse"] = head, sp
            self.move(sp, hid)
            fa, mo = (head, sp) if hsex == "m" else (sp, head)
            young = min(self.age(self.people[mo]), self.age(self.people[fa]))
            for i in range(size - 2):
                ca = int(unit(self.seed, tag, "ca", i) * max(1, min(15, young - 16)))
                c = self.new_person(cul, "m" if unit(self.seed, tag, "cs", i) < 0.5 else "f", self.y - ca, did, fa, mo)
                self.move(c, hid)
        for q in self.hh[hid]["members"]:
            self.start_knowledge(q)
        return hid

    # --- поселения
    def site_score(self, cul, x, y):
        m = self.map
        if (x, y) in m.river:
            return None
        for s in self.st.values():
            sx, sy = s["cell"]
            if ((sx - x) ** 2 + (sy - y) ** 2) ** 0.5 * m.cell_m < self.R["politics"]["spacing_m"]:
                return None
        c = m.cell(x, y)
        fert = sum(m.cell(a, b)["fert"] for a, b in m.around(x, y, self.R["economy"]["radius_cells"]))
        wood = sum(m.cell(a, b)["wood"] for a, b in m.around(x, y, 4))
        wd = m.wdist[y][x]
        water = 3.0 if wd <= 2 else 1.5 if wd <= 4 else 0.0
        edge = 1.0 if 3 <= x < m.n - 3 and 3 <= y < m.n - 3 else -3.0
        return (water + fert * 0.12 + wood * 0.04 + self.C[cul]["biome_pref"].get(c["biome"], 0.0) * 1.5
                + edge + unit(self.seed, "site", cul, x, y) * 0.6)

    def best_site(self, cul, near=None):
        best = None
        for y in range(self.map.n):
            for x in range(self.map.n):
                s = self.site_score(cul, x, y)
                if s is None:
                    continue
                if near is not None:
                    nx, ny = self.st[near]["cell"]
                    d = ((nx - x) ** 2 + (ny - y) ** 2) ** 0.5 * self.map.cell_m
                    if d > self.R["politics"]["raid_range_m"] * 1.3:
                        continue
                if best is None or s > best[0]:
                    best = (s, x, y)
        return None if best is None else (best[1], best[2])

    def new_settlement(self, cul, cell, founder):
        sid = self.nid("s")
        N = self.C[cul]["names"]
        used = {json.dumps(s["name"]) for s in self.st.values()}
        for att in range(20):
            nm = {"c": cul, "s": ["o%d" % (shash(self.seed, sid, att, "o") % len(N["onset"])),
                                  "p%d" % (shash(self.seed, sid, att, "p") % len(N["place"]))]}
            if json.dumps(nm) not in used:
                break
        cap = sum(self.map.cell(a, b)["fert"] for a, b in self.map.around(cell[0], cell[1], self.R["economy"]["radius_cells"]))
        self.st[sid] = {"id": sid, "name": nm, "cul": cul, "cell": list(cell), "founded": self.y, "stage": "hamlet",
                        "scheme": self.C[cul]["settlement_scheme"], "status": "alive", "households": [], "stock": 0.0,
                        "cap": cap * self.R["economy"]["cell_cap"] * self.R["economy"]["fert_mult"],
                        "chief": None, "mandate": None, "legends": [], "famines": [], "ended": None}
        return sid

    def grant(self, sid, pid, how):
        M = self.R["mandate"]["chief"]
        s = self.st[sid]
        old = self.mand.get(s["mandate"])
        if old:
            old["history"].append({"holder": old["holder"], "from": old["since"], "to": self.y, "how": old["granted_by"]})
            mid = old["id"]
        else:
            mid = self.nid("m")
            self.mand[mid] = {"id": mid, "settle": sid, "office": "chief", "powers": M["powers"], "keep": M["keep"],
                              "contest": M["contest"], "history": [], "heir": None, "rival": None, "deposed": []}
        m = self.mand[mid]
        if s["chief"] and s["chief"] in self.people:
            self.people[s["chief"]]["status"] = None if self.people[s["chief"]]["status"] == "chief" else self.people[s["chief"]]["status"]
        m.update({"holder": pid, "dyn": self.people[pid]["dyn"], "granted_by": how, "since": self.y, "heir": None})
        s["chief"], s["mandate"] = pid, mid
        self.people[pid]["status"] = "chief"
        self.year_stat["mandate_change"] = self.year_stat.get("mandate_change", 0) + 1

    # --- начало мира
    def begin(self):
        self.year_stat = {}
        for g, grp in enumerate(self.H["start_settlements"]):
            cul = grp["culture"]
            cell = self.best_site(cul)
            sid = self.new_settlement(cul, cell, None)
            heads = []
            for i in range(grp["founders"]):
                hid = self.founder_family(cul, sid, "f%d_%d" % (g, i))
                heads.append(self.hh[hid]["head"])
            self.ensure_coverage(sid, silent=True)
            chief = heads[0]
            self.grant(sid, chief, "founding")
            for h in self.st[sid]["households"]:
                self.build_house(h, silent=True)
            self.emit("founding", {"a": {"p": chief}, "house": {"d": self.people[chief]["dyn"]}, "place": {"s": sid},
                      "stage": {"t": "stage", "id": "hamlet"}}, sid, [(chief, "founder")], key="hist.ev.founding_first")
            self.st[sid]["stock"] = self.need(sid) * 0.8
        self.stats.append(self.collect())

    def teach(self, pid, k):
        for req in self.K[k]["requires"]:
            self.teach(pid, req)
        if k not in self.people[pid]["knows"]:
            self.people[pid]["knows"].append(k)
            self.people[pid]["knows"].sort()

    def lone_person(self, cul, sid, tag):
        sex = "m" if unit(self.seed, tag, "sex") < 0.5 else "f"
        nm = self.name_parts(cul, sex, tag)
        did = self.new_dynasty(cul, nm)
        pid = self.new_person(cul, sex, self.y - 25 - int(unit(self.seed, tag, "age") * 15), did, tag=tag)
        self.people[pid]["name"] = nm
        self.dyn[did]["founder"] = self.dyn[did]["head"] = pid
        hid = self.new_household(sid, pid, did)
        self.move(pid, hid)
        self.start_knowledge(pid)
        return pid, hid

    def ensure_coverage(self, sid, silent):
        """Знания по household_must/settlement_must (knowledge.json). Основателям — сразу, в срезе — странником."""
        missing = [k for k in self.K_settle if k not in self.known_in(sid)]
        ad = self.adults(sid)
        for i, k in enumerate(missing):
            if silent and ad:
                self.teach(ad[shash(self.seed, sid, k) % len(ad)], k)
        for h in self.st[sid]["households"]:
            ad_h = [p for p in self.hh[h]["members"] if self.stage(self.people[p]) in ("adult", "elder")]
            for k in self.K_house:
                if ad_h and not any(k in self.people[p]["knows"] for p in ad_h):
                    self.teach(ad_h[0], k)
                    if not silent:
                        self.repairs.append({"kind": "household_learned", "household": h, "person": ad_h[0], "know": k})
        return missing

    # --- год
    def need(self, sid):
        N = self.R["economy"]["need"]
        return sum(N[self.stage(self.people[p])] for p in self.residents(sid))

    def economy(self):
        E = self.R["economy"]
        wv = (self.r("weather") - 0.5) * 2 * E["harvest_var"]
        if self.years - self.y < E.get("final_poor_years", 0):
            wv = -E["harvest_var"] * 1.5
        self.famine = {}
        for sid in self.alive_st():
            s = self.st[sid]
            work = sum(E["yield"][self.stage(self.people[p])] for p in self.residents(sid))
            known = self.known_in(sid)
            tools = 1.0 if "toolmaking" in known else E["no_tools_mult"]
            local = (self.r("harvest", sid) - 0.5) * E["harvest_var"]
            prod = min(work * tools, s["cap"]) * (1 + wv + local)
            prod = max(prod, self.need(sid) * E["forage_floor"])
            has_gran = any(b["program"] == "granary" and b["settle"] == sid and b["state"] == "standing" for b in self.bld.values())
            spoil = E["granary_spoil"] if has_gran else E["spoil"]
            need = self.need(sid)
            s["last_prod"] = prod
            s["stock"] = s["stock"] * (1 - spoil) + prod - need
            if s["stock"] < 0:
                self.famine[sid] = min(1.0, -s["stock"] / max(need, 1.0))
                s["stock"] = 0.0
                s["famines"].append(self.y)
            s["stock"] = min(s["stock"], need * E["stock_cap_years"])
            if 1 + wv + local > 1.22 and sid not in self.famine:
                self.emit("good_harvest", {"place": {"s": sid}}, sid)

    def mortality(self):
        M = self.R["mortality"]
        dead = []
        for sid in self.alive_st():
            med = "medicine" in self.known_in(sid)
            for pid in self.residents(sid):
                p = self.people[pid]
                a = self.age(p)
                q = 0.0
                for lo, v in M["bands"]:
                    if a >= lo:
                        q = v
                if a >= self.R["ages"]["max"]:
                    q = 1.0
                for t, mult in M["trait_mult"].items():
                    if t in p["traits"]:
                        q *= mult
                if self.hh[p["hh"]]["house"] is None:
                    q *= M["homeless_mult"]
                if med:
                    q *= M["medicine_mult"]
                f = self.famine.get(sid, 0.0)
                st = self.stage(p)
                fam = f * M["famine_add"]["child" if st == "child" else "elder" if st == "elder" else "adult"]
                q += fam + M["accident"]
                if self.r("die", pid) < q:
                    if fam > 0 and self.r("cause", pid) < fam / q:
                        cause = "famine"
                    elif a < 5:
                        cause = "infant"
                    elif a >= 60 and self.r("cause2", pid) < 0.75:
                        cause = "age"
                    elif self.r("cause3", pid) < M["accident"] / q:
                        cause = "accident"
                    else:
                        cause = "illness"
                    dead.append((pid, cause))
        deaths_by_st = {}
        for pid, cause in dead:
            sid = self.people[pid]["settle"]
            deaths_by_st[sid] = deaths_by_st.get(sid, 0) + (1 if cause == "famine" else 0)
            self.kill(pid, cause)
        for sid in sorted(self.famine):
            n = deaths_by_st.get(sid, 0)
            self.emit("famine", {"place": {"s": sid}, "n": n}, sid, key=None if n else "hist.ev.famine_nodeaths")

    def kill(self, pid, cause, killer=None, place_ev=True):
        p = self.people[pid]
        if p["died"] is not None:
            return
        sid = p["settle"]
        before = self.known_in(sid) if sid in self.st else set()
        p["died"], p["cause"] = self.y, cause
        self.year_stat["deaths"] = self.year_stat.get("deaths", 0) + 1
        self.year_stat["death_" + cause] = self.year_stat.get("death_" + cause, 0) + 1
        if place_ev:
            self.emit("death", {"a": {"p": pid}, "n": self.age(p), "house": {"d": p["dyn"]}}, sid, [(pid, "deceased")],
                      key="hist.ev.death." + cause)
        if p["spouse"] and p["spouse"] in self.people:
            self.people[p["spouse"]]["spouse"] = None
            self.people[p["spouse"]]["widowed"] = self.y
        h = self.hh.get(p["hh"])
        if h and pid in h["members"]:
            h["members"].remove(pid)
            if h["head"] == pid:
                self.new_head(h["id"])
        d = self.dyn[p["dyn"]]
        if d["head"] == pid:
            self.dyn_succession(d["id"], pid)
        if sid in self.st and self.st[sid]["chief"] == pid:
            self.chief_succession(sid, pid)
        if sid in self.st and self.st[sid]["status"] == "alive":
            for k in sorted(before - self.known_in(sid)):
                if k in self.K_settle or self.K[k].get("family_knowledge"):
                    self.emit("knowledge_lost", {"a": {"p": pid}, "place": {"s": sid}, "know": {"t": "knowledge", "id": k}}, sid)

    def new_head(self, hid):
        h = self.hh[hid]
        ad = [p for p in h["members"] if self.stage(self.people[p]) in ("adult", "elder")]
        if ad:
            ad.sort(key=lambda q: (self.people[q]["dyn"] != h["dyn"], self.people[q]["born"], q))
            h["head"] = ad[0]
            h["dyn"] = self.people[ad[0]]["dyn"]
            return
        sid = h["settle"]
        for c in list(h["members"]):
            self.foster(c, sid)
        self.dissolve(hid)

    def foster(self, pid, sid):
        """Сироту берёт ближайшая родня в поселении, иначе дом той же династии, иначе любой."""
        p = self.people[pid]
        best = None
        for h in self.st[sid]["households"]:
            H = self.hh[h]
            if not H["members"] or pid in H["members"]:
                continue
            ad = [q for q in H["members"] if self.stage(self.people[q]) in ("adult", "elder")]
            if not ad:
                continue
            score = 3 if any(self.kin(pid, q, 2) for q in ad) else 2 if H["dyn"] == p["dyn"] else 1
            if best is None or score > best[0]:
                best = (score, h)
        if best:
            self.move(pid, best[1])

    def dissolve(self, hid):
        h = self.hh[hid]
        if h["members"]:
            return
        if hid in self.st[h["settle"]]["households"]:
            self.st[h["settle"]]["households"].remove(hid)
        h["ended"] = self.y
        if h["house"]:
            self.bld[h["house"]]["owner"] = None

    def dyn_succession(self, did, old):
        d = self.dyn[did]
        live = [q for q in d["members"] if self.alive(q) and q != old]
        if not live:
            d["head"], d["extinct"] = None, self.y
            return
        old_p = self.people[old]
        kids = [q for q in old_p["children"] if q in live]
        pool = kids or live
        pool.sort(key=lambda q: (self.stage(self.people[q]) not in ("adult", "elder"), self.people[q]["born"], q))
        d["head"] = pool[0]
        for rel in d["relics"]:
            if rel["holder"] == old:
                rel["holder"] = pool[0]
                self.emit("relic_inherited", {"a": {"p": pool[0]}, "house": {"d": did}, "relic": {"t": "relic", "id": rel["kind"]}},
                          self.people[pool[0]]["settle"], [(pool[0], "heir")])
        if old_p["died"] is not None and (self.dyn[did]["founder"] == old or old_p["status"] == "chief") and not d["relics"]:
            if self.r("relic", did) < 0.35:
                kind = ("axe", "idol", "cloak")[shash(self.seed, did, "relic") % 3]
                d["relics"].append({"id": self.nid("r"), "kind": kind, "made_by": old, "holder": pool[0], "year": self.y})
                self.emit("relic_made", {"a": {"p": old}, "relic": {"t": "relic", "id": kind}}, old_p["settle"], [(pool[0], "heir")])

    def candidates_rule(self, sid, old):
        """Кандидаты в главы по норме культуры, лучший первым."""
        s = self.st[sid]
        rule = self.C[s["cul"]]["norms"]["succession"]
        op = self.people[old]
        adults = [q for q in self.adults(sid) if q != old and self.people[q]["status"] != "exile"]
        if rule == "eldest_son":
            sons = sorted([q for q in op["children"] if q in adults and self.people[q]["sex"] == "m"], key=lambda q: self.people[q]["born"])
            kin = sorted([q for q in adults if self.people[q]["dyn"] == op["dyn"]], key=lambda q: self.people[q]["born"])
            return sons + [q for q in kin if q not in sons]
        kin = [q for q in adults if self.people[q]["dyn"] == op["dyn"] or self.kin(q, old, 1)]
        return sorted(kin, key=lambda q: (-self.respect(q, sid), q))

    def respect(self, pid, sid):
        p = self.people[pid]
        a = self.age(p)
        v = 0.3 + (0.2 if 30 <= a <= 60 else 0.0) + 0.05 * len(p["knows"]) / 4
        for t, d in (("proud", 0.05), ("diligent", 0.1), ("generous", 0.1), ("honest", 0.05), ("lazy", -0.1), ("unscrupulous", -0.1)):
            if t in p["traits"]:
                v += d
        for q in self.adults(sid):
            v += (self.rget(q, pid, "aff") - self.rget(q, pid, "enm")) * 0.05
        return v

    def chief_succession(self, sid, old):
        m = self.mand[self.st[sid]["mandate"]]
        heir = m.get("heir")
        cands = self.candidates_rule(sid, old)
        if heir and self.alive(heir) and self.people[heir]["settle"] == sid and self.stage(self.people[heir]) in ("adult", "elder"):
            new = heir
        elif cands:
            new = cands[0]
        else:
            ad = [q for q in self.adults(sid) if q != old]
            if not ad:
                self.st[sid]["chief"] = None
                return
            new = sorted(ad, key=lambda q: (-self.respect(q, sid), q))[0]
            self.grant(sid, new, "acclamation")
            self.emit("succession", {"a": {"p": new}, "b": {"p": old}, "place": {"s": sid}}, sid, [(new, "chief")],
                      key="hist.ev.succession_acclaimed")
            return
        rival = m.get("rival")
        if heir and new == heir and cands and cands[0] != heir:
            rival = cands[0]
        elif rival == new or not (rival and self.alive(rival)):
            rival = None
        self.grant(sid, new, "succession")
        m["rival"] = rival
        if rival:
            self.emit("succession_contested", {"a": {"p": new}, "b": {"p": old}, "c": {"p": rival}, "place": {"s": sid}}, sid,
                      [(new, "chief"), (rival, "rival")])
            self.radd(rival, new, "enm", 0.4)
        else:
            self.emit("succession", {"a": {"p": new}, "b": {"p": old}, "place": {"s": sid}}, sid, [(new, "chief")])

    def births(self):
        F = self.R["fertility"]
        for sid in self.alive_st():
            fam = self.famine.get(sid, 0.0)
            for pid in self.residents(sid):
                p = self.people[pid]
                if p["sex"] != "f" or not (F["min_age"] <= self.age(p) <= F["max_age"]) or not p["spouse"]:
                    continue
                hus = self.people[p["spouse"]]
                if hus["hh"] != p["hh"]:
                    continue
                kids = len([c for c in p["children"] if self.alive(c)])
                q = max(F["floor"], F["base"] - F["per_child"] * kids) * (F["famine_mult"] if fam > 0.2 else 1.0)
                q *= max(F["crowd_floor"], F["crowd_k"] - self.need(sid) / max(1.0, self.st[sid]["cap"]))
                if self.r("birth", pid) >= q:
                    continue
                cul = self.st[sid]["cul"]
                lin = self.C[cul]["norms"]["lineage"]
                dyn = hus["dyn"] if lin == "patrilineal" else p["dyn"]
                sex = "m" if self.r("sex", pid) < 0.51 else "f"
                c = self.new_person(cul, sex, self.y, dyn, hus["id"], pid)
                self.move(c, p["hh"])
                self.year_stat["births"] = self.year_stat.get("births", 0) + 1
                self.emit("birth", {"child": {"p": c}, "mother": {"p": pid}, "father": {"p": hus["id"]}}, sid,
                          [(pid, "mother"), (hus["id"], "father")])
                if self.r("maternal", pid) < self.R["mortality"]["maternal"] * (0.5 if "medicine" in self.known_in(sid) else 1.0):
                    self.kill(pid, "childbirth")

    def marriages(self):
        Mr = self.R["marriage"]
        single = []
        for sid in self.alive_st():
            for pid in self.residents(sid):
                p = self.people[pid]
                mn = self.C[p["cul"]]["norms"]["marriage_min_age"]
                if not p["spouse"] and self.age(p) >= mn and self.age(p) <= 55 and p["status"] != "exile":
                    single.append(pid)
        taken = set()
        for pid in single:
            if pid in taken:
                continue
            p = self.people[pid]
            seek = Mr["seek"]
            for t, m in Mr["trait_mult"].items():
                if t in p["traits"]:
                    seek *= m
            if p.get("widowed") and self.y - p["widowed"] < 2:
                continue
            if self.r("seek", pid) >= seek:
                continue
            opts = []
            for q in single:
                if q in taken or q == pid:
                    continue
                Q = self.people[q]
                if Q["sex"] == p["sex"] or abs(Q["born"] - p["born"]) > Mr["max_age_gap"]:
                    continue
                if self.kin(pid, q, self.C[p["cul"]]["norms"]["kin_ban_degree"]) or (self.has_office(pid) and self.has_office(q)):
                    continue
                w = 1.0 + self.rget(pid, q, "aff") - self.rget(pid, q, "enm")
                if Q["settle"] != p["settle"]:
                    if self.dist_m(Q["settle"], p["settle"]) > Mr["neighbor_m"]:
                        continue
                    w *= Mr["other_settlement_w"]
                if Q["cul"] != p["cul"]:
                    w *= Mr["other_culture_w"]
                if self.feud_of(p["dyn"], Q["dyn"]):
                    w *= 0.3
                if w > 0:
                    opts.append((w, q))
            if not opts:
                continue
            tot = sum(w for w, _ in opts)
            x = self.r("match", pid) * tot
            for w, q in opts:
                x -= w
                if x <= 0:
                    break
            self.marry(pid, q)
            taken |= {pid, q}

    def has_office(self, pid):
        return self.people[pid]["status"] == "chief"

    def chief_in(self, hid):
        return any(self.people[q]["status"] == "chief" for q in self.hh[hid]["members"])

    def feud_of(self, a, b):
        return self.feuds.get(tuple(sorted((a, b))))

    def marry(self, a, b):
        A, B = self.people[a], self.people[b]
        hus, wife = (a, b) if A["sex"] == "m" else (b, a)
        rg = self.C[self.people[hus]["cul"]]["norms"]["residence"]
        rb = self.C[self.people[wife]["cul"]]["norms"]["residence"]
        res = rg if rg == rb else ("patrilocal" if self.r("res", hus, wife) < 0.5 else "matrilocal")
        stay, mover = (hus, wife) if res == "patrilocal" else (wife, hus)
        if self.has_office(mover):
            stay, mover = mover, stay
        A["spouse"], B["spouse"] = b, a
        self.radd(a, b, "aff", 0.3)
        self.radd(b, a, "aff", 0.3)
        S = self.people[stay]
        H = self.hh[S["hh"]]
        old_settle = self.people[mover]["settle"]
        if H["head"] != stay and (len(H["members"]) >= self.R["housing"]["max_household"] - 2 or self.r("split_hh", stay) < 0.5):
            nh = self.new_household(S["settle"], stay, S["dyn"])
            self.move(stay, nh)
            self.move(mover, nh)
            self.build_house(nh)
        else:
            self.move(mover, S["hh"])
        for h in list(self.st[old_settle]["households"]):
            if not self.hh[h]["members"]:
                self.dissolve(h)
            elif self.hh[h]["head"] not in self.hh[h]["members"]:
                self.new_head(h)
        sid = S["settle"]
        self.year_stat["marriages"] = self.year_stat.get("marriages", 0) + 1
        self.emit("marriage", {"a": {"p": hus}, "b": {"p": wife}, "place": {"s": sid}}, sid, [(hus, "groom"), (wife, "bride")])
        da, db = A["dyn"], B["dyn"]
        chiefs = {self.st[s]["mandate"] and self.mand[self.st[s]["mandate"]]["dyn"] for s in self.alive_st()}
        f = self.feud_of(da, db)
        if f:
            del self.feuds[tuple(sorted((da, db)))]
            self.emit("feud_end", {"a": {"p": hus}, "b": {"p": wife}, "house": {"d": da}, "house2": {"d": db}}, sid,
                      [(hus, "groom"), (wife, "bride")], key="hist.ev.feud_end.marriage")
        elif da in chiefs and db in chiefs and da != db:
            self.emit("alliance", {"a": {"p": hus}, "b": {"p": wife}, "house": {"d": da}, "house2": {"d": db}}, sid,
                      [(hus, "groom"), (wife, "bride")])
            for s1 in self.alive_st():
                for s2 in self.alive_st():
                    if s1 < s2 and {self.mand[self.st[s1]["mandate"]]["dyn"], self.mand[self.st[s2]["mandate"]]["dyn"]} == {da, db}:
                        self.srel[(s1, s2)] = self.srel.get((s1, s2), 0.0) - 0.4

    def learning(self):
        L = self.R["learning"]
        for sid in self.alive_st():
            res = self.residents(sid)
            for pid in res:
                p = self.people[pid]
                a = self.age(p)
                if a < 6:
                    continue
                bias = self.C[p["cul"]]["knowledge_bias"]
                hhm = [q for q in self.hh[p["hh"]]["members"] if q != pid]
                learned = 0
                for k in sorted(self.K):
                    if k in p["knows"]:
                        continue
                    K = self.K[k]
                    if not all(r in p["knows"] for r in K["requires"]):
                        continue
                    st = K.get("start")
                    if st == "all_from_child" or (st == "all_from_youth" and a >= 12) or (st == "all_adults" and a >= 16):
                        p["knows"].append(k)
                        continue
                    if a < 12 or learned >= L["per_year"]:
                        continue
                    fam = K.get("family_knowledge")
                    teach_h = [q for q in hhm if k in self.people[q]["knows"]]
                    teach_s = [q for q in res if q != pid and k in self.people[q]["knows"]
                               and (not fam or L["family_knowledge_outside_kin"] or self.people[q]["dyn"] == p["dyn"])]
                    q = L["household"] if teach_h else L["settlement"] if teach_s else (L["self"] if K.get("self_ticks") else 0.0)
                    q *= bias.get(k, 1.0) * (L["curious_mult"] if "curious" in p["traits"] and not teach_s else 1.0)
                    q *= L["adult_mult"] if a >= 30 else 1.0
                    if self.r("learn", pid, k) < q:
                        p["knows"].append(k)
                        learned += 1
                        if teach_h and fam:
                            t = teach_h[0]
                            self.emit("learned_family", {"a": {"p": t}, "b": {"p": pid}, "know": {"t": "knowledge", "id": k}}, sid,
                                      [(t, "teacher"), (pid, "learner")])
                        elif not teach_h and not teach_s:
                            self.emit("discovered", {"a": {"p": pid}, "know": {"t": "knowledge", "id": k}}, sid, [(pid, "discoverer")])
                p["knows"].sort()

    # --- постройки (заглушки BLUEPRINTS §5.4)
    def build_house(self, hid, silent=False):
        h = self.hh[hid]
        sid = h["settle"]
        k = self.known_in(sid)
        prog = "cottage" if {"building", "woodcutting", "toolmaking"} <= k else "hut"
        bid = self.add_building(sid, prog, hid)
        h["house"] = bid
        if not silent and h["head"]:
            self.emit("house_built", {"a": {"p": h["head"]}, "prog": {"t": "program", "id": prog}, "place": {"s": sid}}, sid,
                      [(h["head"], "builder")])

    def add_building(self, sid, prog, owner):
        bid = self.nid("b")
        self.bld[bid] = {"id": bid, "settle": sid, "plot_id": "%s.plot%02d" % (sid, sum(1 for b in self.bld.values() if b["settle"] == sid)),
                         "program": prog, "size_class": {"hut": "s", "cottage": "m", "longhouse": "l"}.get(prog, "m"),
                         "material_tier": 0 if prog == "hut" else 1, "built_year": self.y, "extensions": [],
                         "condition": 1.0, "owner": owner, "state": "standing"}
        return bid

    def housing(self):
        Hs = self.R["housing"]
        for bid in sorted(self.bld):
            b = self.bld[bid]
            if b["state"] != "standing":
                continue
            d = Hs["abandoned_decay"] if (b["owner"] is None and b["program"] in ("hut", "cottage", "longhouse")) else \
                Hs["decay"][0] + (Hs["decay"][1] - Hs["decay"][0]) * self.r("decay", bid)
            if self.st[b["settle"]]["status"] != "alive":
                d = Hs["abandoned_decay"]
            b["condition"] -= d
            if b["owner"] and b["owner"] in self.hh and self.hh[b["owner"]]["head"] and "diligent" in self.people[self.hh[b["owner"]]["head"]]["traits"]:
                b["condition"] = min(1.0, b["condition"] + Hs["repair_diligent"])
            if b["condition"] < Hs["ruin_below"]:
                b["state"] = "ruin"
                if b["owner"] and b["owner"] in self.hh:
                    self.hh[b["owner"]]["house"] = None
                b["owner"] = None
                if self.st[b["settle"]]["status"] == "alive":
                    self.emit("house_ruined", {"place": {"s": b["settle"]}}, b["settle"])
        for sid in self.alive_st():
            for hid in sorted(self.st[sid]["households"]):
                h = self.hh[hid]
                if h["house"] is None:
                    free = [b for b in sorted(self.bld) if self.bld[b]["settle"] == sid and self.bld[b]["owner"] is None
                            and self.bld[b]["state"] == "standing" and self.bld[b]["program"] in ("hut", "cottage", "longhouse")]
                    if free:
                        h["house"] = free[0]
                        self.bld[free[0]]["owner"] = hid
                    elif self.r("build", hid) < 0.6:
                        self.build_house(hid)
                elif len(h["members"]) > 6 and self.bld[h["house"]]["program"] == "cottage" and self.r("extend", hid) < 0.15:
                    self.bld[h["house"]]["extensions"].append({"year": self.y, "request": "bedroom"})
            pop = len(self.residents(sid))
            k = self.known_in(sid)
            have = {b["program"] for b in self.bld.values() if b["settle"] == sid and b["state"] == "standing"}
            for pub in Hs["public"]:
                if pub["program"] not in have and pop >= pub["pop"] and pub["knows"] in k and self.r("pub", sid, pub["program"]) < 0.3:
                    self.add_building(sid, pub["program"], "settlement")
                    self.emit("public_built", {"prog": {"t": "program", "id": pub["program"]}, "place": {"s": sid}}, sid)
                    have.add(pub["program"])
            up = Hs["stage_up"]["village"]
            if self.st[sid]["stage"] == "hamlet" and pop >= up["pop"] and set(up["needs"]) <= have:
                self.st[sid]["stage"] = "village"
                self.emit("stage_up", {"place": {"s": sid}}, sid)

    # --- общество
    def compat(self, a, b):
        A, B = self.people[a], self.people[b]
        c = 0.0
        for P in (A, B):
            c += 0.25 if "sociable" in P["traits"] else 0.0
            c -= 0.2 if "loner" in P["traits"] else 0.0
            c += 0.15 if "generous" in P["traits"] else 0.0
        if A["dyn"] == B["dyn"]:
            c += 0.3
        if "proud" in A["traits"] and "proud" in B["traits"]:
            c -= 0.4
        if ("honest" in A["traits"] and "unscrupulous" in B["traits"]) or ("honest" in B["traits"] and "unscrupulous" in A["traits"]):
            c -= 0.4
        if self.feud_of(A["dyn"], B["dyn"]):
            c -= 0.8
        if A["cul"] != B["cul"]:
            c -= 0.2
        return c

    def social(self):
        S = self.R["social"]
        for sid in self.alive_st():
            ad = self.adults(sid)
            if len(ad) < 2:
                continue
            for i in range(int(len(ad) * S["pairs_per_person"])):
                a = ad[shash(self.seed, self.y, sid, i, "a") % len(ad)]
                b = ad[shash(self.seed, self.y, sid, i, "b") % len(ad)]
                if a == b or not self.alive(a) or not self.alive(b):
                    continue
                c = self.compat(a, b) + (self.r("mood", sid, i) - 0.5) * 0.8
                if c >= 0:
                    self.radd(a, b, "aff", S["affinity_step"] * c * 2)
                    self.radd(b, a, "aff", S["affinity_step"] * c * 2)
                else:
                    self.radd(a, b, "enm", -S["affinity_step"] * c * 2)
                    self.radd(b, a, "enm", -S["affinity_step"] * c * 2)
                if self.rget(a, b, "aff") > S["friend_at"] and self.rget(b, a, "aff") > S["friend_at"] and not self.rget(a, b, "friend"):
                    self.rel(a, b)["friend"] = self.rel(b, a)["friend"] = 1.0
                    self.emit("friendship", {"a": {"p": a}, "b": {"p": b}}, sid, [(a, "friend"), (b, "friend")])
                e = self.rget(a, b, "enm")
                if e > S["brawl_at"] and self.r("brawl", a, b) < 0.25:
                    self.emit("brawl", {"a": {"p": a}, "b": {"p": b}}, sid, [(a, "fighter"), (b, "fighter")])
                    self.radd(b, a, "enm", 0.1)
                if e > S["murder_at"] and any(t in self.people[a]["traits"] for t in ("proud", "stubborn", "unscrupulous")) \
                        and self.r("murder", a, b) < S["murder_base"] * self.vol * 2:
                    self.murder(sid, a, b)
            self.thefts(sid)

    def murder(self, sid, a, b):
        S = self.R["social"]
        known = self.r("witness", a, b) < S["witness"]
        self.emit("murder", {"a": {"p": a}, "b": {"p": b}, "place": {"s": sid}}, sid, [(a, "killer"), (b, "victim")],
                  known=known, extra={"public_key": None if known else "hist.ev.murder.secret"})
        vk = [q for q in [self.people[b]["spouse"], self.people[b]["father"], self.people[b]["mother"]] + self.people[b]["children"] if q]
        self.kill(b, "murder", place_ev=False)
        for q in vk:
            self.radd(q, a, "enm", 0.8 if known else 0.0)
        if not known:
            return
        chief = self.st[sid]["chief"]
        norms = self.C[self.st[sid]["cul"]]["norms"]
        da, db = self.people[a]["dyn"], self.people[b]["dyn"]
        if norms["punish_murder"] == "exile" and chief and chief != a:
            self.exile(sid, chief, a)
        if da != db and (norms["punish_murder"] == "feud" or self.r("feud", a, b) < norms["feud_tolerance"]) and not self.feud_of(da, db):
            ev = self.emit("feud_start", {"house": {"d": db}, "house2": {"d": da}}, sid, [(q, "kin") for q in vk if self.alive(q)])
            self.feuds[tuple(sorted((da, db)))] = {"since": self.y, "ev": ev["id"], "cause": "murder"}

    def exile(self, sid, judge, pid):
        self.emit("exile", {"a": {"p": judge}, "b": {"p": pid}, "place": {"s": sid}}, sid, [(judge, "judge"), (pid, "exiled")])
        p = self.people[pid]
        others = [s for s in self.alive_st() if s != sid]
        others.sort(key=lambda s: (self.st[s]["cul"] != p["cul"], self.dist_m(s, sid), s))
        if p["spouse"] and self.alive(p["spouse"]):
            self.people[p["spouse"]]["spouse"] = None
            p["spouse"] = None
        oldh = p["hh"]
        if others:
            nh = self.new_household(others[0], pid, p["dyn"])
            self.move(pid, nh)
            self.build_house(nh, silent=True)
            p["status"] = "exile"
            p["exiled_from"] = sid
            p["exiled_by"] = judge
            self.radd(pid, judge, "enm", 0.7)
        else:
            self.hh[oldh]["members"].remove(pid)
            p["status"] = "gone"
        if oldh in self.hh:
            if not self.hh[oldh]["members"]:
                self.dissolve(oldh)
            elif self.hh[oldh]["head"] == pid:
                self.new_head(oldh)
        if self.st[sid]["chief"] == pid:
            self.chief_succession(sid, pid)
        if self.dyn[p["dyn"]]["head"] == pid and p["status"] == "gone":
            self.dyn_succession(p["dyn"], pid)

    def thefts(self, sid):
        S = self.R["social"]
        hungry = self.famine.get(sid, 0.0) > 0 or self.st[sid]["stock"] < self.need(sid) * 0.15
        for pid in self.adults(sid):
            if not self.alive(pid) or "unscrupulous" not in self.people[pid]["traits"]:
                continue
            q = S["theft_base"] * self.vol * (2.0 if hungry else 0.3)
            if self.r("theft", pid) >= q:
                continue
            vict = [self.hh[h]["head"] for h in self.st[sid]["households"]
                    if self.hh[h]["dyn"] != self.people[pid]["dyn"] and self.hh[h]["head"] and self.hh[h]["head"] != pid]
            if not vict:
                continue
            v = vict[shash(self.seed, self.y, pid, "v") % len(vict)]
            known = self.r("thw", pid) < S["witness"]
            self.emit("theft", {"a": {"p": pid}, "b": {"p": v}}, sid, [(pid, "thief"), (v, "victim")], known=known,
                      extra={"public_key": None if known else "hist.ev.theft.secret"})
            if not known:
                continue
            self.radd(v, pid, "enm", 0.4)
            chief = self.st[sid]["chief"]
            how = self.C[self.st[sid]["cul"]]["norms"]["punish_theft"]
            if how == "blood_price":
                self.emit("blood_price", {"a": {"p": chief} if chief else {"p": v}, "b": {"p": pid}, "house": {"d": self.people[v]["dyn"]}},
                          sid, [(pid, "culprit"), (v, "victim")])
                self.radd(v, pid, "enm", -0.2)
            elif chief and chief != pid:
                self.emit("punished", {"a": {"p": chief}, "b": {"p": pid}}, sid, [(chief, "judge"), (pid, "culprit")])
                self.radd(pid, chief, "enm", 0.2)

    def feud_decay(self):
        S = self.R["social"]
        for k in sorted(self.feuds):
            f = self.feuds[k]
            a, b = k
            dead = not any(self.alive(q) for q in self.dyn[a]["members"]) or not any(self.alive(q) for q in self.dyn[b]["members"])
            if dead or (self.y - f["since"] > S["feud_end_years"] and self.r("feud_end", a, b) < S["feud_end_chance"]):
                del self.feuds[k]
                if not dead:
                    self.emit("feud_end", {"house": {"d": a}, "house2": {"d": b}}, None, key="hist.ev.feud_end.time")

    # --- власть, расселение, набеги
    def legitimacy(self, sid):
        s = self.st[sid]
        c = s["chief"]
        if not c:
            return 0.0
        p = self.people[c]
        m = self.mand[s["mandate"]]
        a = self.age(p)
        kin = len([q for q in self.adults(sid) if self.people[q]["dyn"] == p["dyn"]])
        v = 0.35 + 0.06 * min(5, kin) + (0.1 if 30 <= a <= 60 else -0.1 if a < 25 else -0.15 if a > 70 else 0.0)
        v -= 0.1 * len([y for y in s["famines"] if y > self.y - 5 and y >= m["since"]])
        v += 0.1 if m["granted_by"] == "founding" else -0.05 if m["granted_by"] == "seizure" else 0.0
        v += self.respect(c, sid) * 0.2
        return max(0.0, min(1.0, v))

    def politics(self):
        P = self.R["politics"]
        for sid in self.alive_st():
            s = self.st[sid]
            c = s["chief"]
            if c and not self.alive(c):
                self.chief_succession(sid, c)
                c = s["chief"]
            if not c:
                ad = self.adults(sid)
                if ad:
                    new = sorted(ad, key=lambda q: (-self.respect(q, sid), q))[0]
                    self.grant(sid, new, "acclamation")
                continue
            m = self.mand[s["mandate"]]
            if self.age(self.people[c]) >= P["heir_name_age"] and not m["heir"]:
                cands = self.candidates_rule(sid, c)
                if cands:
                    heir = cands[0]
                    kids = [q for q in self.people[c]["children"] if q in cands]
                    if any(t in self.people[c]["traits"] for t in ("proud", "fickle")) and len(kids) > 1 and self.r("fav", c) < 0.3:
                        heir = kids[shash(self.seed, c, "fav") % len(kids)]
                        m["rival"] = cands[0] if cands[0] != heir else None
                    m["heir"] = heir
                    self.emit("heir_named", {"a": {"p": c}, "b": {"p": heir}}, sid, [(c, "chief"), (heir, "heir")])
            self.try_coup(sid)
            self.try_split(sid)
        self.raids()
        for sid in self.alive_st():
            if len(self.residents(sid)) < P["abandon_below"]:
                self.abandon(sid)
        if self.y % P["newcomer_every"] == 0:
            self.newcomers()

    def try_coup(self, sid):
        P = self.R["politics"]
        s = self.st[sid]
        c = s["chief"]
        if self.legitimacy(sid) >= P["legit_low"]:
            return
        best = None
        for q in self.adults(sid):
            Q = self.people[q]
            if q == c or Q["dyn"] == self.people[c]["dyn"] or Q["status"] == "exile" or self.age(Q) > 65:
                continue
            sc = 0.3 + sum(d for t, d in (("proud", 0.25), ("stubborn", 0.15), ("diligent", 0.1), ("honest", -0.1)) if t in Q["traits"])
            sc += 0.05 * len([x for x in self.adults(sid) if self.people[x]["dyn"] == Q["dyn"]]) + self.rget(q, c, "enm") * 0.5
            if best is None or sc > best[0]:
                best = (sc, q)
        if not best or best[0] < P["challenger_min"] or self.r("coup", sid) >= P["coup_base"] * self.vol * 2:
            return
        ch = best[1]
        sup_ch = sup_c = 0.0
        for q in self.adults(sid):
            if q in (ch, c):
                continue
            sup_ch += max(0.0, self.rget(q, ch, "aff")) + (0.3 if self.people[q]["dyn"] == self.people[ch]["dyn"] else 0) + max(0.0, self.rget(q, c, "enm"))
            sup_c += max(0.0, self.rget(q, c, "aff")) + (0.3 if self.people[q]["dyn"] == self.people[c]["dyn"] else 0) + max(0.0, self.rget(q, ch, "enm"))
        if sup_ch > sup_c:
            m = self.mand[s["mandate"]]
            m["deposed"].append({"dyn": self.people[c]["dyn"], "year": self.y, "holder": c})
            self.emit("coup", {"a": {"p": ch}, "b": {"p": c}, "place": {"s": sid}}, sid, [(ch, "usurper"), (c, "deposed")])
            self.grant(sid, ch, "seizure")
            self.radd(c, ch, "enm", 0.9)
            for q in self.dyn[self.people[c]["dyn"]]["members"]:
                self.radd(q, ch, "enm", 0.5)
        else:
            self.emit("coup_failed", {"a": {"p": ch}, "b": {"p": c}, "place": {"s": sid}}, sid, [(ch, "usurper"), (c, "chief")])
            self.exile(sid, c, ch)

    def try_split(self, sid):
        P = self.R["politics"]
        s = self.st[sid]
        pop = len(self.residents(sid))
        if pop < P["split_min_pop"] or len(self.alive_st()) >= self.H["settlement_count_max"]:
            return
        crowded = self.need(sid) > s["cap"] * P["split_pop_frac"]
        tension = any(self.rget(self.hh[h]["head"], s["chief"], "enm") > 0.4 for h in s["households"] if self.hh[h]["head"])
        if not (crowded or tension) or self.r("split", sid) >= P["split_base"] * (0.5 + self.vol):
            return
        heads = [self.hh[h]["head"] for h in s["households"] if self.hh[h]["head"] and self.hh[h]["head"] != s["chief"]
                 and self.stage(self.people[self.hh[h]["head"]]) == "adult"]
        if not heads:
            return
        leader = sorted(heads, key=lambda q: (-(self.respect(q, sid) + self.rget(q, s["chief"], "enm")
                                                + (0.2 if "proud" in self.people[q]["traits"] else 0)), q))[0]
        cell = self.best_site(s["cul"], near=sid)
        if not cell:
            return
        L = self.people[leader]
        if self.chief_in(L["hh"]):
            return
        fol = sorted([h for h in s["households"] if self.hh[h]["head"] and self.hh[h]["head"] not in (leader, s["chief"]) and not self.chief_in(h)
                      and (self.rget(self.hh[h]["head"], leader, "aff") > 0.1 or self.hh[h]["dyn"] == L["dyn"])],
                     key=lambda h: (-self.rget(self.hh[h]["head"], leader, "aff"), h))[:P["followers_max"]]
        nsid = self.new_settlement(s["cul"], cell, leader)
        old_d = L["dyn"]
        if self.dyn[old_d]["head"] != leader:
            nd = self.new_dynasty(s["cul"], L["name"], branch_of=old_d)
            self.dyn[nd]["founder"] = self.dyn[nd]["head"] = leader
            for q in [leader] + [x for x in self.hh[L["hh"]]["members"] if self.people[x]["dyn"] == old_d and x != leader
                                 and (self.people[x]["father"] == leader or self.people[x]["mother"] == leader)]:
                self.dyn[old_d]["members"].remove(q)
                self.dyn[nd]["members"].append(q)
                self.people[q]["dyn"] = nd
            self.hh[L["hh"]]["dyn"] = nd
        moving = [L["hh"]] + fol
        for h in moving:
            s["households"].remove(h)
            self.st[nsid]["households"].append(h)
            self.hh[h]["settle"] = nsid
            for q in self.hh[h]["members"]:
                self.people[q]["settle"] = nsid
            if self.hh[h]["house"]:
                self.bld[self.hh[h]["house"]]["owner"] = None
            self.hh[h]["house"] = None
            self.build_house(h, silent=True)
        self.grant(nsid, leader, "founding")
        self.st[nsid]["stock"] = min(s["stock"] * 0.3, self.need(nsid))
        s["stock"] -= self.st[nsid]["stock"]
        self.emit("founding", {"a": {"p": leader}, "place": {"s": nsid}, "place2": {"s": sid}, "n": len(fol),
                               "stage": {"t": "stage", "id": "hamlet"}}, nsid, [(leader, "founder")])

    def raids(self):
        P = self.R["politics"]
        al = self.alive_st()
        for a in al:
            for b in al:
                if a == b or self.st[a]["status"] != "alive" or self.st[b]["status"] != "alive":
                    continue
                if self.dist_m(a, b) > P["raid_range_m"] or not self.st[a]["chief"] or not self.st[b]["chief"]:
                    continue
                A, B = self.st[a], self.st[b]
                key = tuple(sorted((a, b)))
                motive = (0.6 if a in self.famine else 0.0) + self.srel.get(key, 0.0) + P["raid_rival"] + (P["raid_other_culture"] if A["cul"] != B["cul"] else 0.0)
                motive += 0.5 if self.feud_of(self.people[A["chief"]]["dyn"], self.people[B["chief"]]["dyn"]) else 0.0
                motive += 0.2 if "proud" in self.people[A["chief"]]["traits"] else 0.0
                if motive <= 0 or self.r("raid", a, b) >= P["raid_base"] * self.vol * 2 * motive:
                    continue
                aa, ab = self.adults(a), self.adults(b)
                if len(aa) < 4 or not ab:
                    continue
                deaths = []
                for side, pool in (("a", aa), ("b", ab)):
                    k = int(self.r("rd", a, b, side) * (P["raid_deaths_max"] + 1))
                    for i in range(k):
                        v = pool[shash(self.seed, self.y, a, b, side, i) % len(pool)]
                        if self.alive(v) and v not in deaths and v != self.st[a]["chief"]:
                            deaths.append(v)
                loot = B["stock"] * P["raid_steal"]
                B["stock"] -= loot
                A["stock"] += loot
                self.srel[key] = min(1.0, self.srel.get(key, 0.0) + 0.3)
                lead = A["chief"]
                self.emit("raid", {"a": {"p": lead}, "place": {"s": a}, "place2": {"s": b}, "n": len(deaths)}, b,
                          [(lead, "raider")] + [(q, "defender") for q in ab[:3]])
                for v in deaths:
                    self.kill(v, "raid")
                    dv, dl = self.people[v]["dyn"], self.people[lead]["dyn"]
                    tol = self.C[B["cul"]]["norms"]["feud_tolerance"]
                    if dv != dl and not self.feud_of(dv, dl) and self.r("rfeud", v) < tol:
                        ev = self.emit("feud_start", {"house": {"d": dv}, "house2": {"d": dl}}, b,
                                       [(q, "kin") for q in self.dyn[dv]["members"] if self.alive(q)][:6])
                        self.feuds[tuple(sorted((dv, dl)))] = {"since": self.y, "ev": ev["id"], "cause": "raid"}
                for q in self.adults(b):
                    self.radd(q, lead, "enm", 0.3)
                break

    def abandon(self, sid):
        s = self.st[sid]
        others = [x for x in self.alive_st() if x != sid]
        others.sort(key=lambda x: (self.st[x]["cul"] != s["cul"], self.dist_m(x, sid), x))
        s["status"], s["ended"] = "abandoned", self.y
        if s["mandate"]:
            m = self.mand[s["mandate"]]
            m["history"].append({"holder": m["holder"], "from": m["since"], "to": self.y, "how": m["granted_by"]})
            m["holder"], m["ended"] = None, self.y
        if s["chief"] and self.people[s["chief"]]["status"] == "chief":
            self.people[s["chief"]]["status"] = None
        s["chief"] = None
        if others:
            dst = others[0]
            self.emit("abandoned", {"place": {"s": sid}, "place2": {"s": dst}}, sid)
            for h in list(s["households"]):
                s["households"].remove(h)
                self.st[dst]["households"].append(h)
                self.hh[h]["settle"] = dst
                for q in self.hh[h]["members"]:
                    self.people[q]["settle"] = dst
                if self.hh[h]["house"]:
                    self.bld[self.hh[h]["house"]]["owner"] = None
                self.hh[h]["house"] = None
                self.st[dst]["stock"] += s["stock"] / max(1, len(s["households"]) + 1)
        else:
            self.emit("abandoned", {"place": {"s": sid}}, sid, key="hist.ev.abandoned.none")
            for h in list(s["households"]):
                for q in list(self.hh[h]["members"]):
                    self.people[q]["status"] = "gone"
                    self.hh[h]["members"].remove(q)
                self.dissolve(h)

    def newcomers(self):
        P = self.R["politics"]
        total = sum(len(self.residents(s)) for s in self.alive_st())
        if total >= P["newcomer_target_pop"] or self.r("newcomers") >= P["newcomer_chance"]:
            return
        cults = list(self.H["cultures"])
        cul = cults[shash(self.seed, self.y, "nc") % len(cults)]
        dst = [s for s in self.alive_st() if self.st[s]["cul"] == cul]
        if dst:
            sid = sorted(dst, key=lambda s: (len(self.residents(s)), s))[0]
        else:
            cell = self.best_site(cul)
            if not cell:
                return
            sid = self.new_settlement(cul, cell, None)
        hid = self.founder_family(cul, sid, "nc%d" % self.y)
        self.build_house(hid, silent=True)
        head = self.hh[hid]["head"]
        if not self.st[sid]["chief"]:
            self.grant(sid, head, "founding")
            self.st[sid]["stock"] = self.need(sid) * 0.5
            self.emit("founding", {"a": {"p": head}, "house": {"d": self.people[head]["dyn"]}, "place": {"s": sid},
                                   "stage": {"t": "stage", "id": "hamlet"}}, sid, [(head, "founder")], key="hist.ev.founding_first")
        else:
            self.emit("newcomers", {"a": {"p": head}, "place": {"s": sid}}, sid, [(head, "settler")])

    def migration(self):
        """Семьи из голодных поселений уходят к своим, где есть место."""
        for sid in self.alive_st():
            if self.famine.get(sid, 0.0) < 0.3:
                continue
            for hid in sorted(self.st[sid]["households"]):
                h = self.hh[hid]
                if not h["head"] or self.chief_in(hid) or self.r("migr", hid) >= 0.25:
                    continue
                dst = [x for x in self.alive_st() if x != sid and self.st[x]["cul"] == self.st[sid]["cul"]
                       and self.need(x) < self.st[x]["cap"] * 0.7 and x not in self.famine]
                if not dst:
                    continue
                d = sorted(dst, key=lambda x: (self.dist_m(x, sid), x))[0]
                self.st[sid]["households"].remove(hid)
                self.st[d]["households"].append(hid)
                h["settle"] = d
                for q in h["members"]:
                    self.people[q]["settle"] = d
                if h["house"]:
                    self.bld[h["house"]]["owner"] = None
                h["house"] = None
                self.emit("migrated", {"a": {"p": h["head"]}, "place": {"s": sid}, "place2": {"s": d}}, d, [(h["head"], "head")])

    def decay(self):
        S, M = self.R["social"], self.R["memory"]
        lasting = set(M["lasting"])
        etype = {}
        for sid in self.alive_st():
            for pid in self.residents(sid):
                p = self.people[pid]
                for q in sorted(p["rel"]):
                    r = p["rel"][q]
                    for k in ("aff", "enm", "trust", "fear"):
                        if k in r:
                            r[k] *= S["enmity_decay"] if k == "enm" else S["relation_decay"]
                    if not self.alive(q) or all(abs(r.get(k, 0.0)) < S["prune"] for k in ("aff", "enm", "trust", "fear")) and not r.get("friend"):
                        del p["rel"][q]
                keep = []
                for m in p["mem"]:
                    if m["ev"] not in etype:
                        etype[m["ev"]] = self.events[int(m["ev"][1:]) - 1]["type"]
                    m["sig"] *= M["lasting_decay"] if etype[m["ev"]] in lasting else M["decay"]
                    if m["sig"] >= M["keep_min"]:
                        keep.append(m)
                keep.sort(key=lambda m: (-m["sig"], m["ev"]))
                p["mem"] = keep[:M["per_person"]]

    def collect(self):
        al = self.alive_st()
        pop = sum(len(self.residents(s)) for s in al)
        out = {"y": self.y, "pop": pop, "settlements": len(al),
               "dynasties_alive": len([d for d in self.dyn.values() if d["extinct"] is None and any(self.alive(q) for q in d["members"])]),
               "feuds": len(self.feuds)}
        out.update(self.year_stat)
        return out

    def run(self):
        self.begin()
        for y in range(1, self.years + 1):
            self.y = y
            self.year_stat = {}
            self.economy()
            self.mortality()
            self.births()
            self.marriages()
            self.learning()
            self.housing()
            self.social()
            self.feud_decay()
            self.politics()
            self.migration()
            self.decay()
            self.stats.append(self.collect())
        return self

    # ---------------------------------------------------------------- срез
    def snapshot(self):
        R = self.R["snapshot"]
        self.year_stat = {}
        for sid in self.alive_st():
            miss = [k for k in self.K_settle if k not in self.known_in(sid)]
            if miss:
                head, hid = self.lone_person(self.st[sid]["cul"], sid, "w%s" % sid)
                for k in miss:
                    self.teach(head, k)
                self.build_house(hid, silent=True)
                self.emit("wanderer", {"a": {"p": head}, "place": {"s": sid}, "know": {"t": "knowledge", "id": miss[0]}}, sid, [(head, "wanderer")])
                self.repairs.append({"kind": "wanderer", "settlement": sid, "person": head, "knows": miss})
            for hid in sorted(self.st[sid]["households"]):
                if not [q for q in self.hh[hid]["members"] if self.stage(self.people[q]) in ("adult", "elder")]:
                    for c in list(self.hh[hid]["members"]):
                        self.foster(c, sid)
                    self.repairs.append({"kind": "orphans_fostered", "household": hid})
                    self.dissolve(hid)
            self.ensure_coverage(sid, silent=False)
            ch = self.st[sid]["chief"]
            if not ch or not self.alive(ch) or self.people[ch]["settle"] != sid or self.stage(self.people[ch]) not in ("adult", "elder"):
                ad = self.adults(sid)
                if ad:
                    self.grant(sid, sorted(ad, key=lambda q: (-self.respect(q, sid), q))[0], "acclamation")
                    self.repairs.append({"kind": "chief_acclaimed", "settlement": sid})
        for d in self.dyn.values():
            if d["head"] and not self.alive(d["head"]):
                self.dyn_succession(d["id"], d["head"])
        people, households = {}, {}
        alive_ids = sorted(q for s in self.alive_st() for q in self.residents(s))
        for pid in alive_ids:
            p = self.people[pid]
            people[pid] = {
                "id": pid, "name": p["name"], "sex": p["sex"], "born": p["born"], "age_years": self.age(p), "age": self.stage(p),
                "culture": p["cul"], "dynasty": p["dyn"], "settlement": p["settle"], "household": p["hh"],
                "father": p["father"], "mother": p["mother"], "spouse": p["spouse"], "children": p["children"],
                "traits": p["traits"], "knows": p["knows"], "status": p["status"],
                "office": "chief" if p["status"] == "chief" else None,
                "needs": {n: round(0.45 + 0.5 * unit(self.seed, pid, n), 3) for n in ("hunger", "energy", "warmth", "social")},
                "memory": [{"ev": m["ev"], "type": m["type"], "role": m["role"], "sig": round(m["sig"], 4), "src": m["src"], "cert": m["cert"]}
                           for m in p["mem"]],
                "relations": {q: {k: round(v, 4) for k, v in sorted(r.items())} for q, r in sorted(p["rel"].items()) if self.alive(q)},
            }
        for sid in self.alive_st():
            s = self.st[sid]
            need = self.need(sid)
            days = (s["stock"] + s.get("last_prod", 0.0) * 0.5) * 365.0 / max(need, 1.0)
            for hid in sorted(s["households"]):
                h = self.hh[hid]
                n = len(h["members"])
                households[hid] = {"id": hid, "settlement": sid, "head": h["head"], "members": h["members"], "dynasty": h["dyn"],
                                   "house": h["house"] is not None, "building": h["house"],
                                   "storage": {"meal": min(int(days * n * 0.3), 12), "roots": min(int(days * n * 0.7), 30),
                                               "firewood": 3 + int(unit(self.seed, hid, "fw") * 6)},
                                   "food_days": round(days, 1)}
        live_dyn = sorted(d for d in self.dyn if any(q in people for q in self.dyn[d]["members"]))
        dyns = {}
        for did in sorted(self.dyn):
            d = self.dyn[did]
            alive_m = [q for q in d["members"] if q in people]
            fk = sorted({k for q in alive_m for k in people[q]["knows"] if self.K[k].get("family_knowledge")})
            dyns[did] = {"id": did, "name": d["name"], "culture": d["cul"], "founder": d["founder"], "head": d["head"] if d["head"] in people else None,
                         "created": d["created"], "extinct": d["extinct"] if not alive_m else None, "branch_of": d["branch_of"],
                         "alive": len(alive_m), "members_total": len(d["members"]), "family_knowledge": fk, "relics": d["relics"],
                         "holdings": sorted(m for m in self.mand if self.mand[m]["holder"] in people and self.mand[m]["dyn"] == did)}
        setts = {}
        for sid in sorted(self.st):
            s = self.st[sid]
            setts[sid] = {"id": sid, "name": s["name"], "culture": s["cul"], "cell": s["cell"],
                          "pos_m": [(s["cell"][0] + 0.5) * self.map.cell_m, (s["cell"][1] + 0.5) * self.map.cell_m],
                          "founded": s["founded"], "ended": s["ended"], "status": s["status"], "stage": s["stage"], "scheme": s["scheme"],
                          "institution": {"type": "chief", "holder": s["chief"], "mandate": s["mandate"], "legitimacy": round(self.legitimacy(sid), 3) if s["status"] == "alive" else None},
                          "households": sorted(s["households"]) if s["status"] == "alive" else [],
                          "population": len(self.residents(sid)) if s["status"] == "alive" else 0,
                          "stock_food_years": round(s["stock"], 2), "capacity": round(s["cap"], 1),
                          "known": sorted(self.known_in(sid)) if s["status"] == "alive" else [],
                          "legends": s["legends"][-8:], "famines": s["famines"][-10:]}
        mands = {}
        for mid in sorted(self.mand):
            m = self.mand[mid]
            mands[mid] = {k: m.get(k) for k in ("id", "settle", "office", "holder", "dyn", "granted_by", "since", "powers", "keep", "contest",
                                                "heir", "rival", "deposed", "history", "ended")}
        conflicts = self.conflicts(people, setts)
        starts = self.starts(people, dyns, setts)
        snap = {"schema": "altera.hist.snapshot/1", "version": VERSION, "seed": self.seed, "years": self.years, "now": self.y,
                "season": self.H.get("start_season", "autumn"), "preset": self.H.get("preset"),
                "world": {"size_m": self.tw["size_m"], "cell_m": self.map.cell_m, "rows": self.map.rows(),
                          "legend": {"m": "meadow", "f": "forest", "w": "marsh", "~": "river"}},
                "cultures": self.H["cultures"], "settlements": setts, "dynasties": dyns, "mandates": mands,
                "households": households, "people": people,
                "buildings": {b: v for b, v in sorted(self.bld.items()) if v["settle"] in setts},
                "feuds": [{"a": k[0], "b": k[1], **v} for k, v in sorted(self.feuds.items())],
                "settlement_relations": [{"a": k[0], "b": k[1], "enmity": round(v, 3)} for k, v in sorted(self.srel.items())],
                "conflicts": conflicts, "starts": starts, "repairs": self.repairs}
        snap["genealogy"] = {pid: {"name": p["name"], "sex": p["sex"], "born": p["born"], "died": p["died"], "cause": p["cause"],
                                   "father": p["father"], "mother": p["mother"], "dynasty": p["dyn"]}
                             for pid, p in sorted(self.people.items()) if pid not in people}
        return snap

    def conflicts(self, people, setts):
        R = self.R["snapshot"]
        out = []
        for (a, b), f in sorted(self.feuds.items()):
            out.append({"kind": "feud", "parties": [a, b], "since": f["since"], "key": "conflict.feud",
                        "args": {"house": {"d": a}, "house2": {"d": b}, "y": f["since"]}})
        for sid, s in setts.items():
            if s["status"] != "alive":
                continue
            m = self.mand.get(s["institution"]["mandate"])
            if m and m.get("rival") in people and m["holder"] in people:
                out.append({"kind": "contested", "settlement": sid, "parties": [m["holder"], m["rival"]], "key": "conflict.contested",
                            "args": {"a": {"p": m["holder"]}, "c": {"p": m["rival"]}, "place": {"s": sid}}})
            if m:
                for d in m["deposed"]:
                    if self.y - d["year"] <= R["recent_years"] * 2 and any(q in people for q in self.dyn[d["dyn"]]["members"]) and d["dyn"] != m["dyn"]:
                        out.append({"kind": "deposed", "settlement": sid, "parties": [d["dyn"], m["dyn"]], "since": d["year"],
                                    "key": "conflict.deposed", "args": {"house": {"d": d["dyn"]}, "place": {"s": sid}, "y": d["year"]}})
            days = (self.st[sid]["stock"] + self.st[sid].get("last_prod", 0.0) * 0.5) * 365.0 / max(1.0, self.need(sid))
            if days < 60:
                out.append({"kind": "hunger", "settlement": sid, "key": "conflict.hunger",
                            "args": {"place": {"s": sid}, "n": max(1, int(days) + 1)}})
        for (a, b), v in sorted(self.srel.items()):
            if v > 0.5 and setts[a]["status"] == "alive" and setts[b]["status"] == "alive":
                out.append({"kind": "raid_threat", "parties": [a, b], "key": "conflict.raid_threat",
                            "args": {"place": {"s": a}, "place2": {"s": b}}})
        grudges = []
        for pid in sorted(people):
            for q, r in self.people[pid]["rel"].items():
                if q in people and r.get("enm", 0.0) >= R["grudge_at"] and people[q]["settlement"] == people[pid]["settlement"]:
                    grudges.append((-r["enm"], pid, q))
        for _, pid, q in sorted(grudges)[:R["grudges_max"]]:
            out.append({"kind": "grudge", "parties": [pid, q], "settlement": people[pid]["settlement"], "key": "conflict.grudge",
                        "args": {"a": {"p": pid}, "b": {"p": q}}})
        for sid, s in setts.items():
            ch = s["institution"]["holder"] if s["status"] == "alive" else None
            if not ch or ch not in people:
                continue
            m = self.mand[s["institution"]["mandate"]]
            kids = [c for c in self.people[ch]["children"] if c in people and people[c]["age"] == "adult" and people[c]["settlement"] == sid]
            if len(kids) >= 2 and not m.get("rival") and (not m["heir"] or any("proud" in people[c]["traits"] for c in kids if c != m["heir"])):
                kids.sort(key=lambda c: (people[c]["born"], c))
                out.append({"kind": "rival_heirs", "settlement": sid, "parties": kids[:2], "key": "conflict.rival_heirs",
                            "args": {"a": {"p": kids[0]}, "b": {"p": kids[1]}, "c": {"p": ch}, "place": {"s": sid}}})
        for pid in sorted(people):
            p = self.people[pid]
            if p["status"] == "exile" and p.get("exiled_by") in people:
                out.append({"kind": "exile", "parties": [pid, p["exiled_by"]], "key": "conflict.exile",
                            "args": {"a": {"p": pid}, "b": {"p": p["exiled_by"]}, "place": {"s": p["settle"]}}})
        return out

    def starts(self, people, dyns, setts):
        out = []
        for did in sorted(dyns):
            d = dyns[did]
            if d["alive"] < 2:
                continue
            adults = sorted([q for q in self.dyn[did]["members"] if q in people and people[q]["age"] in ("adult", "elder")],
                            key=lambda q: (people[q]["born"], q))
            if not adults:
                continue
            if d["holdings"]:
                m = self.mand[d["holdings"][0]]
                out.append({"kind": "dynasty_with_mandate", "dynasty": did, "person": m["holder"], "settlement": m["settle"],
                            "mandate": m["id"], "key": "start.with_mandate",
                            "args": {"house": {"d": did}, "a": {"p": m["holder"]}, "place": {"s": m["settle"]}}})
            else:
                sid = people[adults[0]]["settlement"]
                out.append({"kind": "dynasty_landless", "dynasty": did, "person": d["head"] or adults[0], "settlement": sid,
                            "key": "start.landless", "args": {"house": {"d": did}, "place": {"s": sid}}})
                young = [q for q in adults if 18 <= people[q]["age_years"] <= 40]
                if young and len(self.alive_st()) < self.H["settlement_count_max"] + 2 and self.best_site(self.dyn[did]["cul"]):
                    out.append({"kind": "found_colony", "dynasty": did, "person": young[0], "settlement": sid,
                                "site_cell": list(self.best_site(self.dyn[did]["cul"])), "key": "start.found_colony",
                                "args": {"house": {"d": did}, "a": {"p": young[0]}}})
        return out


# ---------------------------------------------------------------- проверки

def validate(snap, H, rules, knowledge, traits, used_keys):
    E, W = [], []
    P, HH, ST, D, M = snap["people"], snap["households"], snap["settlements"], snap["dynasties"], snap["mandates"]
    G = snap["genealogy"]
    allp = dict(G)
    allp.update(P)
    now = snap["now"]
    excl = [set(x) for x in traits.get("exclusive", [])]
    for pid, p in P.items():
        if p["household"] not in HH or pid not in HH[p["household"]]["members"]:
            E.append("V2 %s не в своём домохозяйстве" % pid)
        if ST[p["settlement"]]["status"] != "alive":
            E.append("V2 %s живёт в покинутом поселении" % pid)
        for par, lo, hi in (("mother", 14, 50), ("father", 14, 75)):
            q = p[par]
            if q:
                if q not in allp:
                    E.append("V1 %s: нет %s %s" % (pid, par, q))
                    continue
                gap = p["born"] - allp[q]["born"]
                if not lo <= gap <= hi:
                    E.append("V2 %s: возраст %s при рождении %d" % (pid, par, gap))
                if allp[q].get("died") is not None and allp[q]["died"] < p["born"] - (1 if par == "father" else 0):
                    E.append("V2 %s родился после смерти %s" % (pid, par))
        if p["spouse"]:
            s = P.get(p["spouse"])
            if not s or s["spouse"] != pid:
                E.append("V2 %s: супруг %s несимметричен" % (pid, p["spouse"]))
        for e in excl:
            if e <= set(p["traits"]):
                E.append("V2 %s: несовместимые черты %s" % (pid, sorted(e)))
    for sid, s in ST.items():
        if s["status"] != "alive":
            continue
        if s["population"] < rules["politics"]["abandon_below"]:
            E.append("V1 %s: население %d" % (sid, s["population"]))
        miss = [k for k in knowledge["settlement_must"] if k not in s["known"]]
        if miss:
            E.append("V3 %s: нет знаний %s" % (sid, miss))
        hold = s["institution"]["holder"]
        if hold not in P or P[hold]["settlement"] != sid or P[hold]["age"] not in ("adult", "elder"):
            E.append("V4 %s: глава %s не живой взрослый житель" % (sid, hold))
        m = M.get(s["institution"]["mandate"])
        if not m or m["holder"] != hold or (hold in P and m["dyn"] != P[hold]["dynasty"]):
            E.append("V4 %s: мандат не совпадает с главой" % sid)
        homeless = [h for h in s["households"] if not HH[h]["house"]]
        if len(homeless) > 1:
            W.append("W %s: без крова %d домохозяйств" % (sid, len(homeless)))
    for hid, h in HH.items():
        ad = [q for q in h["members"] if P[q]["age"] in ("adult", "elder")]
        if not ad:
            E.append("V2 %s: нет взрослых" % hid)
        for k in knowledge["household_must"]:
            if ad and not any(k in P[q]["knows"] for q in ad):
                E.append("V3 %s: нет %s" % (hid, k))
        if h["food_days"] < rules["snapshot"]["min_food_days"]:
            W.append("W %s: еды на %.1f дн." % (hid, h["food_days"]))
    for pid, p in P.items():
        sp = p["spouse"]
        if sp and sp in P:
            a, b = pid, sp
            pa = {allp[a]["father"], allp[a]["mother"]} - {None}
            pb = {allp[b]["father"], allp[b]["mother"]} - {None}
            if pa & pb or a in pb or b in pa:
                E.append("V2 брак близких родичей %s-%s" % (a, b))
    if len(snap["conflicts"]) < rules["snapshot"]["min_conflicts"]:
        W.append("W5 конфликтов %d < %d" % (len(snap["conflicts"]), rules["snapshot"]["min_conflicts"]))
    if len([d for d in D.values() if d["alive"]]) < 3:
        W.append("W домов в живых меньше 3")
    if not snap["starts"]:
        E.append("V6 нет вариантов старта")
    le, lw = validate_locales(LOC, ["ru", "en"], used_keys)
    return E + le, W + lw


# ---------------------------------------------------------------- вывод

def used_keys(snap, events):
    ks = set()
    for e in events:
        ks.add(e["key"])
        if e.get("public_key"):
            ks.add(e["public_key"])
        for v in e["args"].values():
            if isinstance(v, dict) and "t" in v:
                ks.add("culture.%s.name" % v["id"] if v["t"] == "culture" else "%s.%s" % (v["t"], v["id"]))
    for c in snap["conflicts"] + snap["starts"]:
        ks.add(c["key"])
    return ks


def render_chronicle(hist, lang, min_sig, truth=False):
    R = Renderer(Locale(LOC, lang), hist)
    lines = []
    for e in sorted(hist.events, key=lambda e: (e["y"], SEASONS.index(e["season"]), e["id"])):
        if e["sig"] < min_sig:
            continue
        key = e["key"] if (truth or e["known"] or not e.get("public_key")) else e["public_key"]
        txt = R.text(key, e["args"], e["id"])
        lines.append(R.text("hist.line", {"y": e["y"], "season": {"t": "season", "id": e["season"]}, "text": txt}, e["id"]))
    return lines


def render_report(hist, snap, lang, errs, warns):
    L = Locale(LOC, lang)
    R = Renderer(L, hist)
    t = lambda k, a=None: R.text(k, a or {})
    out = ["# " + t("report.title", {"seed": hist.seed, "n": hist.years}), ""]
    cols = ["decade", "population", "births", "deaths", "marriages", "settlements", "famines", "conflicts", "mandate_changes"]
    out.append("| " + " | ".join(t("report." + c) for c in cols) + " |")
    out.append("|" + "---|" * len(cols))
    for y0 in range(0, hist.years + 1, 20):
        rows = [s for s in hist.stats if y0 <= s["y"] < y0 + 20]
        if not rows:
            continue
        last = rows[-1]
        sm = lambda k: sum(r.get(k, 0) for r in rows)
        out.append("| %d-%d | %d | %d | %d | %d | %d | %d | %d | %d |" % (
            y0, rows[-1]["y"], last["pop"], sm("births"), sm("deaths"), sm("marriages"), last["settlements"], sm("famine"),
            sm("murder") + sm("raid") + sm("coup") + sm("feud_start") + sm("theft"), sm("mandate_change")))
    causes = {}
    for s in hist.stats:
        for k, v in s.items():
            if k.startswith("death_"):
                causes[k[6:]] = causes.get(k[6:], 0) + v
    out += ["", "**%s:** " % t("report.deaths_by_cause") + ", ".join("%s %d" % (t("death_cause." + c), n) for c, n in sorted(causes.items(), key=lambda x: -x[1]))]
    out += ["", "**%s:** %d, **%s:** %d" % (t("report.dynasties"), len(snap["dynasties"]), t("report.dynasties_alive"),
                                              len([d for d in snap["dynasties"].values() if d["alive"]]))]
    out += ["", "## " + t("report.conflicts_now")] + ["- " + R.text(c["key"], c["args"]) for c in snap["conflicts"]]
    out += ["", "## " + t("report.starts")] + ["- " + R.text(c["key"], c["args"]) for c in snap["starts"]]
    out += ["", "## " + t("report.validation")] + (["- " + x for x in errs + warns] or ["- " + t("report.ok")])
    return "\n".join(out) + "\n"


def canon(obj):
    def rnd(o):
        if isinstance(o, float):
            return round(o, 6)
        if isinstance(o, dict):
            return {k: rnd(v) for k, v in o.items()}
        if isinstance(o, list):
            return [rnd(v) for v in o]
        return o
    return json.dumps(rnd(obj), ensure_ascii=False, sort_keys=True, separators=(",", ":"))


def load_all(args):
    tw = jload(os.path.join(DATA, "test_world.json"))
    rules = jload(os.path.join(DATA, tw["history"]["rules"]))
    if args.preset:
        pr = jload(os.path.join(DATA, "presets.json"))["presets"][args.preset]
        root = {"history": tw["history"], "rules": rules}
        for k, v in pr.items():
            set_path(root, k, v)
        tw["history"]["preset"] = args.preset
    if args.volatility is not None:
        tw["history"]["volatility"] = args.volatility
    cultures = jload(os.path.join(DATA, "cultures.json"))
    traits = jload(os.path.join(CONTENT_AI, "traits.json"))
    knowledge = jload(os.path.join(CONTENT_AI, "knowledge.json"))
    return tw, rules, cultures, traits, knowledge


def generate(args, seed=None, years=None):
    tw, rules, cultures, traits, knowledge = load_all(args)
    h = History(tw, rules, cultures, traits, knowledge, seed=seed if seed is not None else args.seed, years=years if years is not None else args.years).run()
    snap = h.snapshot()
    keys = used_keys(snap, h.events)
    errs, warns = validate(snap, tw["history"], rules, knowledge, traits, keys)
    snap["digest"] = "%016x" % shash(canon(snap), canon(h.events))
    return h, snap, errs, warns


def write_out(h, snap, errs, warns, langs, out_dir):
    os.makedirs(out_dir, exist_ok=True)
    with open(os.path.join(out_dir, "snapshot.json"), "w", encoding="utf-8") as f:
        json.dump(snap, f, ensure_ascii=False, indent=1)
    with open(os.path.join(out_dir, "chronicle.json"), "w", encoding="utf-8") as f:
        json.dump(h.events, f, ensure_ascii=False, indent=0)
    with open(os.path.join(out_dir, "report.json"), "w", encoding="utf-8") as f:
        json.dump({"seed": h.seed, "years": h.years, "digest": snap["digest"], "stats": h.stats, "errors": errs, "warnings": warns},
                  f, ensure_ascii=False, indent=0)
    ms = h.R["snapshot"]["chronicle_min_sig"]
    for lang in langs:
        with open(os.path.join(out_dir, "chronicle_%s.txt" % lang), "w", encoding="utf-8") as f:
            f.write("\n".join(render_chronicle(h, lang, ms)) + "\n")
        with open(os.path.join(out_dir, "report_%s.md" % lang), "w", encoding="utf-8") as f:
            f.write(render_report(h, snap, lang, errs, warns))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seed", type=int, default=None)
    ap.add_argument("--years", type=int, default=None)
    ap.add_argument("--preset", default=None)
    ap.add_argument("--volatility", type=float, default=None)
    ap.add_argument("--lang", default="ru,en")
    ap.add_argument("--out", default=None)
    ap.add_argument("--selftest", action="store_true")
    a = ap.parse_args()
    if a.selftest:
        ok = True
        for seed in (1, 2, 3, 4, 5):
            for preset in (None, "hungry", "border") if seed == 1 else (None,):
                a.preset = preset
                h, snap, errs, warns = generate(a, seed=seed, years=200)
                h2, snap2, _, _ = generate(a, seed=seed, years=200)
                det = snap["digest"] == snap2["digest"]
                last = h.stats[-1]
                print("seed %d %-7s pop %3d settl %d dyn %2d events %5d conflicts %d starts %d errors %d warns %d det %s digest %s" % (
                    seed, preset or "-", last["pop"], last["settlements"], last["dynasties_alive"], len(h.events),
                    len(snap["conflicts"]), len(snap["starts"]), len(errs), len(warns), "ok" if det else "FAIL", snap["digest"]))
                for e in errs[:5]:
                    print("   E", e)
                ok &= det and not errs
        print("SELFTEST", "OK" if ok else "FAIL")
        sys.exit(0 if ok else 1)
    h, snap, errs, warns = generate(a)
    out = a.out or os.path.join(HERE, "out", "seed_%d%s" % (h.seed, "_" + a.preset if a.preset else ""))
    write_out(h, snap, errs, warns, a.lang.split(","), out)
    last = h.stats[-1]
    print("seed %d: %d лет, население %d, поселений %d, домов %d, событий %d, конфликтов %d, стартов %d, digest %s" % (
        h.seed, h.years, last["pop"], last["settlements"], last["dynasties_alive"], len(h.events), len(snap["conflicts"]),
        len(snap["starts"]), snap["digest"]))
    for e in errs:
        print("E", e)
    for w in warns:
        print("W", w)
    print("->", out)
    sys.exit(1 if errs else 0)


if __name__ == "__main__":
    main()

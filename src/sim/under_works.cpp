#include "sim/underground_dig.hpp"
#include "sim/under_works.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <set>

#include "sim/culture.hpp"
#include "sim/data_fs.hpp"
#include "sim/under_nav.hpp"
#include "sim/underground.hpp"
#include "sim/world.hpp"

namespace lr::sim {

namespace {

constexpr double kTwoPi = 6.28318530717958647692;

struct Form {
    double w = 3.0, l = 4.0, h = 2.0;
    bool inRock = false;
    double roofM = 2.5, depthM = 1.5, dromosM = 1.0;
    std::string line;
    int niches = 0, floorSlots = 0;
};
struct TraceKind {
    std::string id, form;
    double chance = 0.0;
    std::vector<std::string> veins;
    double depthLo = 2.0, depthHi = 16.0, galLo = 8.0, galHi = 18.0, rubble = 0.3, timberEvery = 2.0;
    int rotted = 60;
};
struct WorksRules {
    double distLo = 40.0, distHi = 90.0, clearM = 10.0;
    std::vector<std::string> receives;
    std::map<std::string, std::string> byBurial;
    std::map<std::string, Form> forms;
    double minYears = 60.0, ringLo = 150.0, ringHi = 450.0;
    std::vector<TraceKind> traces;
};

void pair2(const Json& j, const char* k, double& lo, double& hi) {
    if (j.contains(k) && j[k].is_array() && j[k].size() == 2) {
        lo = j[k][0].get<double>();
        hi = j[k][1].get<double>();
    }
}

WorksRules rulesFromJson(const Json& j) {
    WorksRules r;
    const Json cr = j.value("crypts", Json::object());
    pair2(cr, "distance_m", r.distLo, r.distHi);
    r.clearM = cr.value("clear_m", r.clearM);
    r.receives = cr.value("receives", std::vector<std::string>{});
    const Json by = cr.value("by_burial", Json::object()), forms = cr.value("forms", Json::object());
    for (const auto& [k, v] : by.items())
        if (v.is_string()) r.byBurial[k] = v.get<std::string>();
    for (const auto& [k, v] : forms.items()) {
        Form f;
        if (v.contains("chamber_m") && v["chamber_m"].is_array() && v["chamber_m"].size() == 3) {
            f.w = v["chamber_m"][0].get<double>();
            f.l = v["chamber_m"][1].get<double>();
            f.h = v["chamber_m"][2].get<double>();
        }
        f.inRock = v.value("in_rock", false);
        f.roofM = v.value("roof_m", f.roofM);
        f.depthM = v.value("depth_m", f.depthM);
        f.dromosM = v.value("dromos_m", f.dromosM);
        f.line = v.value("line", std::string());
        f.niches = v.value("niches", 0);
        f.floorSlots = v.value("floor_slots", 0);
        r.forms[k] = f;
    }
    const Json tr = j.value("traces", Json::object());
    r.minYears = tr.value("min_history_years", r.minYears);
    pair2(tr, "ring_m", r.ringLo, r.ringHi);
    const Json kinds = tr.value("kinds", Json::array());
    for (const auto& kj : kinds) {
        TraceKind t;
        t.id = kj.value("id", std::string());
        t.form = kj.value("form", std::string());
        t.chance = kj.value("chance", 0.0);
        t.veins = kj.value("veins", std::vector<std::string>{});
        pair2(kj, "depth_m", t.depthLo, t.depthHi);
        pair2(kj, "gallery_m", t.galLo, t.galHi);
        t.rubble = kj.value("rubble_share", t.rubble);
        t.timberEvery = kj.value("timber_every_m", t.timberEvery);
        t.rotted = kj.value("rotted", t.rotted);
        if (!t.id.empty()) r.traces.push_back(std::move(t));
    }
    return r;
}

const WorksRules& worksRules(const World& w) {
    static std::mutex mu;
    static std::map<const Content*, std::unique_ptr<WorksRules>> cache;
    std::lock_guard<std::mutex> lock(mu);
    auto& slot = cache[&w.content()];
    if (!slot) {
        Json j = Json::object();
        if (!w.content().dir.empty()) {
            data::InFile in(w.content().dir + "/../world/under_works.json");
            if (in) j = Json::parse(in, nullptr, false);
            if (j.is_discarded()) j = Json::object();
        }
        slot = std::make_unique<WorksRules>(rulesFromJson(j));
    }
    return *slot;
}

int floorDivI(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

// writes voxels and keeps which chunks it wrote (old works are let rest: off the physics' watch)
struct Carve {
    World& w;
    std::set<std::int64_t> keys;
    void set(VoxPos v, int mat, int state = kVoxWhole) {
        setVoxel(w, v, mat, state);
        keys.insert(voxChunkKey(floorDivI(v.x, kVoxChunk), floorDivI(v.y, kVoxChunk), floorDivI(v.z, kVoxChunk)));
    }
    void rest() {
        for (std::int64_t k : keys) w.underground().watch.erase(k);
    }
};

int topVox(const World& w, int x, int y) { return surfaceVoxZ(w, x, y); }

std::string burialOf(const World& w, EntityId id, const Settlement& st) {
    const SettlementBelief b = settlementBelief(w, id);
    std::string faith;
    int most = 0;
    for (const auto& [f, n] : b.faiths)
        if (n > most) most = n, faith = f;
    if (faith.empty()) faith = cultureFaith(w.content(), st.culture);
    const FaithDef* f = cultureRules(w.content()).faithDef(faith);
    return f ? f->burial : std::string();
}

bool clearAt(const World& w, Vec2 p, double r) {
    const double s = w.map().sizeM;
    if (p.x < r || p.y < r || p.x > s - r || p.y > s - r) return false;
    if (w.map().waterAt(p)) return false;
    for (const auto& [id, o] : w.objects())
        if (!o.under && dist(o.pos, p) < r) return false;
    for (const UnderWork& o : w.underground().works)
        if (dist(o.at, p) < r * 2.0) return false;
    return true;
}

bool spotNear(const World& w, Vec2 c, double lo, double hi, double clear, Rng& r, Vec2& out) {
    for (int i = 0; i < 24; ++i) {
        const double a = r.range(0.0, kTwoPi), d = r.range(lo, hi);
        const Vec2 p{c.x + std::cos(a) * d, c.y + std::sin(a) * d};
        if (clearAt(w, p, clear)) {
            out = p;
            return true;
        }
    }
    return false;
}

// a stepped trench out east from the voxel column x0 (floor fz, rows y0..y1) up to the surface;
// returns the mouth (plan) or false when it ran too long
bool dromos(World& w, Carve& c, int x0, int y0, int y1, int fz, Vec2& mouth) {
    for (int k = 0; k < 80; ++k) {
        const int x = x0 + k, f = fz + k;
        int top = f;
        for (int y = y0; y <= y1; ++y) top = std::max(top, topVox(w, x, y));
        for (int y = y0; y <= y1; ++y)
            for (int z = f; z <= top; ++z) c.set({x, y, z}, 0);
        if (f >= top - 1) {
            mouth = voxelCentreXY({x, (y0 + y1) / 2, 0});
            return true;
        }
    }
    return false;
}

// a chamber of a form at p (its long side along y), its dromos out east; slots and where it is
bool cutChamber(World& w, Carve& c, const Form& f, Vec2 p, UnderWork& out) {
    const UnderConfig& cfg = underConfig(w);
    const UnderColumn col = underColumn(w, p);
    const int nx = std::max(2, static_cast<int>(std::lround(f.w / kVoxM)));
    const int ny = std::max(2, static_cast<int>(std::lround(f.l / kVoxM)));
    const int nh = std::max(3, static_cast<int>(std::lround(f.h / kVoxM)));
    const double floor = f.inRock ? col.looseEndZ - f.roofM - f.h : col.surfaceZ - f.depthM - f.h;
    const VoxPos lo = voxelOf({p.x - f.w * 0.5, p.y - f.l * 0.5}, floor + kVoxM * 0.5);
    const VoxPos hi{lo.x + nx - 1, lo.y + ny - 1, lo.z + nh - 1};
    const int line = f.line.empty() ? -1 : cfg.idOf(f.line);
    if (line > 0)
        for (int z = lo.z - 1; z <= hi.z + 1; ++z)
            for (int y = lo.y - 1; y <= hi.y + 1; ++y)
                for (int x = lo.x - 1; x <= hi.x + 1; ++x)
                    if (x < lo.x || x > hi.x || y < lo.y || y > hi.y || z < lo.z || z > hi.z) c.set({x, y, z}, line);
    for (int z = lo.z; z <= hi.z; ++z)
        for (int y = lo.y; y <= hi.y; ++y)
            for (int x = lo.x; x <= hi.x; ++x) c.set({x, y, z}, 0);
    out.at = {(lo.x + hi.x + 1) * kVoxM * 0.5, (lo.y + hi.y + 1) * kVoxM * 0.5};
    out.floorZ = lo.z * kVoxM;
    out.r = nx * kVoxM * 0.5;
    out.slots.clear();
    // niches in the long walls, a bed's height over the floor
    if (f.niches > 0 && line <= 0) {
        const int seg = std::max(1, ny / f.niches);
        for (int side = 0; side < 2; ++side) {
            const int x = side == 0 ? lo.x - 1 : hi.x + 1;
            for (int i = 0; i < f.niches; ++i) {
                const int ya = lo.y + i * seg, yb = std::min(hi.y, ya + seg - 1);
                if (yb - ya < 1) continue;
                for (int y = ya; y <= yb; ++y) c.set({x, y, lo.z + 1}, 0);
                out.slots.push_back({voxelCentreXY({x, 0, 0}).x, (ya + yb + 1) * kVoxM * 0.5, (lo.z + 1) * kVoxM});
            }
        }
    }
    for (int i = 0; i < f.floorSlots; ++i)
        out.slots.push_back({out.at.x + (i % 2 ? 0.25 : -0.25) * f.w, lo.y * kVoxM + (i + 0.5) * f.l / std::max(1, f.floorSlots), out.floorZ});
    // the dromos: its door in the middle of the east wall
    const int dw = std::max(2, static_cast<int>(std::lround(f.dromosM / kVoxM)));
    const int y0 = (lo.y + hi.y) / 2 - dw / 2 + 1, y1 = y0 + dw - 1;
    return dromos(w, c, hi.x + 1, y0, y1, lo.z, out.mouthAt);
}

void rubbleFloor(World& w, Carve& c, VoxPos lo, VoxPos hi, double share, Rng& r) {
    const int rub = underConfig(w).idOf("rubble");
    if (rub <= 0 || share <= 0.0) return;
    for (int y = lo.y; y <= hi.y; ++y)
        for (int x = lo.x; x <= hi.x; ++x)
            if (r.chance(share)) c.set({x, y, lo.z}, rub);
}

bool cutCrypt(World& w, EntityId sid, const Settlement& st, const std::string& form, Rng& r) {
    const WorksRules& R = worksRules(w);
    auto f = R.forms.find(form);
    if (f == R.forms.end()) return false;
    Vec2 p;
    if (!spotNear(w, st.center, R.distLo, R.distHi, R.clearM, r, p)) return false;
    Carve c{w, {}};
    UnderWork u;
    u.kind = "crypt";
    u.form = form;
    u.settlement = sid;
    if (!cutChamber(w, c, f->second, p, u)) return false;
    w.underground().works.push_back(std::move(u));
    return true;
}

// the first spot of the ring whose rock holds one of the veins, and the vein's height there
bool veinSpot(const World& w, Vec2 c, const WorksRules& R, const TraceKind& t, Rng& r, Vec2& at, double& z) {
    const UnderConfig& cfg = underConfig(w);
    std::set<int> want;
    for (const std::string& v : t.veins)
        if (int id = cfg.idOf(v); id > 0) want.insert(id);
    for (int i = 0; i < 24; ++i) {
        const double a = r.range(0.0, kTwoPi), d = r.range(R.ringLo, R.ringHi);
        const Vec2 p{c.x + std::cos(a) * d, c.y + std::sin(a) * d};
        if (!clearAt(w, p, 6.0)) continue;
        const double s = underSurfaceZ(w, p);
        for (double dep = t.depthLo; dep <= t.depthHi; dep += 0.5)
            if (want.count(baseVoxel(w, voxelOf(p, s - dep)))) {
                at = p;
                z = s - dep;
                return true;
            }
    }
    return false;
}

// an old mine: a gallery along the vein, an adit up west to the surface with rotted timber
void cutOldMine(World& w, EntityId sid, const Settlement& st, const TraceKind& t, Rng& r) {
    const WorksRules& R = worksRules(w);
    Vec2 p;
    double vz = 0.0;
    if (!veinSpot(w, st.center, R, t, r, p, vz)) return;
    const int timber = underConfig(w).idOf("timber");
    Carve c{w, {}};
    const VoxPos f = voxelOf(p, vz);
    const int half = static_cast<int>(std::lround(r.range(t.galLo, t.galHi) / kVoxM / 2.0));
    const VoxPos glo{f.x, f.y - half, f.z}, ghi{f.x + 1, f.y + half, f.z + 3};
    for (int z = glo.z; z <= ghi.z; ++z)
        for (int y = glo.y; y <= ghi.y; ++y)
            for (int x = glo.x; x <= ghi.x; ++x) c.set({x, y, z}, 0);
    const int every = std::max(1, static_cast<int>(std::lround(t.timberEvery / kVoxM)));
    if (timber > 0)
        for (int y = glo.y; y <= ghi.y; y += every)
            for (int x = glo.x; x <= ghi.x; ++x) c.set({x, y, ghi.z + 1}, timber, t.rotted);
    // the adit: one voxel up for one west, a tunnel 2 wide and 4 tall, open where it comes out
    UnderWork u;
    u.kind = "mine";
    u.form = t.id;
    u.settlement = sid;
    u.past = true;
    bool out = false;
    for (int k = 0; k < 80 && !out; ++k) {
        const int x = glo.x - 1 - k, fz = glo.z + k;
        int top = 0;
        for (int y = f.y; y <= f.y + 1; ++y) top = std::max(top, topVox(w, x, y));
        out = fz >= top - 1;
        const int roof = out ? top : fz + 3;
        for (int y = f.y; y <= f.y + 1; ++y) {
            for (int z = fz; z <= roof; ++z) c.set({x, y, z}, 0);
            if (!out && timber > 0 && k % every == 0) c.set({x, y, roof + 1}, timber, t.rotted);
        }
        if (out) u.mouthAt = voxelCentreXY({x, f.y, 0});
    }
    if (!out) return;
    Rng rr = r;
    rubbleFloor(w, c, glo, ghi, t.rubble, rr);
    c.rest();
    u.at = {(glo.x + ghi.x + 1) * kVoxM * 0.5, p.y};
    u.floorZ = glo.z * kVoxM;
    u.r = 1.0 * kVoxM * 2.0 * 0.5;
    w.underground().works.push_back(std::move(u));
}

void cutOldTomb(World& w, EntityId sid, const Settlement& st, const TraceKind& t, Rng& r) {
    const WorksRules& R = worksRules(w);
    auto f = R.forms.find(t.form);
    if (f == R.forms.end()) return;
    Vec2 p;
    if (!spotNear(w, st.center, R.ringLo, R.ringHi, R.clearM, r, p)) return;
    Carve c{w, {}};
    UnderWork u;
    u.kind = "crypt";
    u.form = t.id;
    u.settlement = sid;
    u.past = true;
    if (!cutChamber(w, c, f->second, p, u)) return;
    const VoxPos lo = voxelOf({u.at.x - f->second.w * 0.5 + 0.01, u.at.y - f->second.l * 0.5 + 0.01}, u.floorZ + kVoxM * 0.5);
    const VoxPos hi = voxelOf({u.at.x + f->second.w * 0.5 - 0.01, u.at.y + f->second.l * 0.5 - 0.01}, u.floorZ + kVoxM * 0.5);
    rubbleFloor(w, c, lo, hi, t.rubble, r);
    c.rest();
    u.slots.clear();   // its dead lie there already
    w.underground().works.push_back(std::move(u));
}

int historyYears(const World& w) {
    const Json* s = w.moduleState("ways");
    return s && s->is_object() && s->contains("years") && (*s)["years"].is_number_integer() ? (*s)["years"].get<int>() : 0;
}

} // namespace

void underWorksDaily(World& w) {
    const WorksRules& R = worksRules(w);
    if (R.forms.empty() && R.traces.empty()) return;
    Underground& u = w.underground();
    for (const auto& [sid, st] : w.settlements()) {
        if (!st.full() || st.ruined) continue;
        // the traces of those before, once
        if (!u.worked.count(sid)) {
            u.worked.insert(sid);
            if (historyYears(w) >= R.minYears)
                for (const TraceKind& t : R.traces) {
                    Rng r(hashCombine(hashCombine(w.seed(), sid), hashStr("trace:" + t.id)));
                    if (!r.chance(t.chance)) continue;
                    if (!t.form.empty()) cutOldTomb(w, sid, st, t, r);
                    else cutOldMine(w, sid, st, t, r);
                }
        }
        // the crypt its faith asks for
        const bool has = std::any_of(u.works.begin(), u.works.end(),
                                     [&](const UnderWork& x) { return x.settlement == sid && !x.past && x.kind == "crypt"; });
        if (has) continue;
        auto form = R.byBurial.find(burialOf(w, sid, st));
        if (form == R.byBurial.end()) continue;
        Rng r(hashCombine(hashCombine(w.seed(), sid), hashStr("crypt")));
        cutCrypt(w, sid, st, form->second, r);
    }
    underMouths(w);   // LR-321: their ways in, marked on the surface
}

bool underCutCrypt(World& w, EntityId settlement, const std::string& form) {
    auto it = w.settlements().find(settlement);
    if (it == w.settlements().end()) return false;
    Rng r(hashCombine(hashCombine(w.seed(), settlement), hashStr("crypt:" + form)));
    return cutCrypt(w, settlement, it->second, form, r);
}

bool placeInWork(World& w, const Character& by, WorldObject& o) {
    const WorksRules& R = worksRules(w);
    if (std::find(R.receives.begin(), R.receives.end(), o.type) == R.receives.end()) return false;
    EntityId sid = by.status.settlement;
    if (sid == kNone)
        if (const Family* f = w.familyOf(by)) sid = f->settlement;
    if (sid == kNone) return false;
    for (UnderWork& x : w.underground().works) {
        if (x.settlement != sid || x.past || x.kind != "crypt") continue;
        if (x.used >= static_cast<int>(x.slots.size())) continue;
        const auto& s = x.slots[static_cast<std::size_t>(x.used++)];
        o.pos = {s[0], s[1]};
        o.under = true;
        o.floorZ = s[2];
        return true;
    }
    return false;
}

std::vector<const UnderWork*> underWorksOf(const World& w, EntityId settlement) {
    std::vector<const UnderWork*> out;
    for (const UnderWork& x : w.underground().works)
        if (settlement == kNone || x.settlement == settlement) out.push_back(&x);
    return out;
}

Json underWorkToJson(const UnderWork& u) {
    Json slots = Json::array();
    for (const auto& s : u.slots) slots.push_back({s[0], s[1], s[2]});
    Json j = {{"kind", u.kind}, {"form", u.form}, {"settlement", u.settlement}, {"at", u.at}, {"floor_z", u.floorZ},
              {"r", u.r}, {"mouth", u.mouthAt}, {"slots", std::move(slots)}, {"used", u.used}};
    if (u.past) j["past"] = true;
    return j;
}

UnderWork underWorkFromJson(const Json& j) {
    UnderWork u;
    u.kind = j.value("kind", std::string());
    u.form = j.value("form", std::string());
    u.settlement = j.value("settlement", kNone);
    u.past = j.value("past", false);
    u.at = j.value("at", Vec2{});
    u.floorZ = j.value("floor_z", 0.0);
    u.r = j.value("r", 1.0);
    u.mouthAt = j.value("mouth", Vec2{});
    for (const auto& s : j.value("slots", Json::array()))
        if (s.is_array() && s.size() == 3) u.slots.push_back({s[0].get<double>(), s[1].get<double>(), s[2].get<double>()});
    u.used = j.value("used", 0);
    return u;
}

} // namespace lr::sim

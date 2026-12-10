#include "sim/underground_dig.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <mutex>

#include "sim/data_fs.hpp"
#include "sim/world.hpp"
#include "sim/under_nav.hpp"
#include "sim/under_works.hpp"

namespace lr::sim {

DigConfig DigConfig::fromJson(const Json& j) {
    DigConfig c;
    if (!j.is_object()) {
        c.tools["hands"] = {1.0, 0.0};
        return c;
    }
    c.workPerAct = std::max(0.5, j.value("work_per_act", c.workPerAct));
    c.skill = j.value("skill", c.skill);
    c.skillMult = j.value("skill_mult", c.skillMult);
    c.maxVolumeM3 = j.value("max_volume_m3", c.maxVolumeM3);
    const Json tools = j.value("tools", Json::object());
    for (auto it = tools.begin(); it != tools.end(); ++it)
        if (it->is_object()) c.tools[it.key()] = {it->value("loose", 0.0), it->value("rock", 0.0)};
    if (!c.tools.count("hands")) c.tools["hands"] = {1.0, 0.0};
    return c;
}

const DigConfig& digConfig(const World& w) {
    static std::mutex mu;
    static std::map<const Content*, std::unique_ptr<DigConfig>> cache;
    std::lock_guard<std::mutex> lock(mu);
    auto& slot = cache[&w.content()];
    if (!slot) {
        Json j = Json::object();
        if (!w.content().dir.empty()) {
            data::InFile in(w.content().dir + "/../world/underground.json");
            if (in) j = Json::parse(in, nullptr, false);
            if (j.is_discarded()) j = Json::object();
        }
        slot = std::make_unique<DigConfig>(DigConfig::fromJson(j.value("dig", Json::object())));
    }
    return *slot;
}

namespace {

bool looseGround(const UnderMaterial& m) { return m.loose || m.hard <= 2; }

DigPlan* planOf(World& w, EntityId site) {
    auto it = w.underground().digs.find(site);
    return it == w.underground().digs.end() ? nullptr : &it->second;
}
const DigPlan* planOf(const World& w, EntityId site) {
    auto it = w.underground().digs.find(site);
    return it == w.underground().digs.end() ? nullptr : &it->second;
}

// the next voxel of the plan that is still solid (skipping what is already empty); -1: none
long long nextSolid(const World& w, const DigPlan& d, long long from) {
    const UnderConfig& cfg = underConfig(w);
    for (long long i = from; i < d.total(); ++i)
        if (cfg.mat(voxelMat(w, d.at(i))).solid) return i;
    return -1;
}

} // namespace

EntityId planDig(World& w, EntityId family, VoxPos lo, VoxPos hi, const std::string& kind, Vec2 sitePos,
                 std::string* why) {
    auto fail = [&](const char* r) {
        if (why) *why = r;
        return kNone;
    };
    DigPlan d;
    d.lo = {std::min(lo.x, hi.x), std::min(lo.y, hi.y), std::min(lo.z, hi.z)};
    d.hi = {std::max(lo.x, hi.x), std::max(lo.y, hi.y), std::max(lo.z, hi.z)};
    if (d.hi.x - d.lo.x > 400 || d.hi.y - d.lo.y > 400 || d.hi.z - d.lo.z > 400) return fail("bad_box");
    if (d.total() * kVoxM * kVoxM * kVoxM > digConfig(w).maxVolumeM3) return fail("too_big");
    d.kind = kind.empty() ? "pit" : kind;
    d.family = family;
    if (nextSolid(w, d, 0) < 0) return fail("nothing_to_dig");
    WorldObject o;
    o.type = "dig_site";
    o.pos = sitePos;
    o.ownerFamily = family;
    WorldObject& site = w.addObject(o);
    d.site = site.id;
    w.underground().digs[d.site] = d;
    // the household knows its dig
    if (auto f = w.families().find(family); f != w.families().end())
        for (EntityId m : f->second.members)
            if (Character* ch = w.character(m)) ch->knownObjects.insert(d.site);
    return d.site;
}

double digPower(const World& w, const Character& c, int material) {
    const DigConfig& dc = digConfig(w);
    const UnderMaterial& m = underConfig(w).mat(material);
    const bool loose = looseGround(m);
    double best = 0.0;
    for (const auto& [item, t] : dc.tools) {
        if (item != "hands" && c.has(item) <= 0) continue;
        best = std::max(best, loose ? t.loose : t.rock);
    }
    return best;
}

int digWork(World& w, Character& c, WorldObject& site, bool* blocked) {
    if (blocked) *blocked = false;
    DigPlan* d = planOf(w, site.id);
    if (!d) return 0;
    const UnderConfig& cfg = underConfig(w);
    const DigConfig& dc = digConfig(w);
    double skill = 0.0;
    if (auto s = c.skills.find(dc.skill); s != c.skills.end()) skill = s->second;
    double budget = dc.workPerAct * (1.0 + dc.skillMult * skill);
    int dug = 0;
    std::map<int, int> out;
    while (d->done < d->total()) {
        VoxPos v = d->at(d->done);
        int m = voxelMat(w, v);
        const UnderMaterial& mat = cfg.mat(m);
        if (!mat.solid) {   // already empty (a cave met, a collapse cleared): free
            if (mat.liquid) setVoxel(w, v, 0);
            ++d->done;
            continue;
        }
        const double power = digPower(w, c, m);
        if (power <= 0.0) {
            if (blocked) *blocked = true;
            break;
        }
        const double cost = mat.hard / power;
        if (dug > 0 && cost > budget) break;
        budget -= cost;
        setVoxel(w, v, 0);
        ++out[m];
        ++dug;
        ++d->done;
        if (budget <= 0.0) break;
    }
    // what came out: whole things to the digger, the rest waits in the plan
    const double voxM3 = kVoxM * kVoxM * kVoxM;
    for (const auto& [m, n] : out) {
        const UnderMaterial& mat = cfg.mat(m);
        if (mat.yields.empty() || mat.perM3 <= 0.0) continue;
        double& carry = d->carry[mat.yields];
        carry += mat.perM3 * voxM3 * n;
        const int whole = static_cast<int>(std::floor(carry + 1e-9));
        if (whole > 0) {
            c.inventory[mat.yields] += whole;
            carry -= whole;
        }
    }
    if (d->done >= d->total())
        w.chronicle("dig", {c.id}, "chronicle.dig_done", {{"who", c.id}, {"kind", d->kind}});
    return dug;
}

bool shoreUp(World& w, Character& c, WorldObject& site) {
    DigPlan* d = planOf(w, site.id);
    if (!d || d->done == 0) return false;
    const UnderConfig& cfg = underConfig(w);
    const int timber = cfg.idOf("timber");
    if (timber <= 0) return false;
    // the last dug spot's column: from the floor up to the roof
    VoxPos top = d->at(d->done - 1);
    VoxPos floor = top;
    while (floor.z > d->lo.z && !cfg.mat(voxelMat(w, {floor.x, floor.y, floor.z - 1})).solid) --floor.z;
    VoxPos roof = top;
    while (roof.z < d->hi.z + 64 && !cfg.mat(voxelMat(w, {roof.x, roof.y, roof.z + 1})).solid) ++roof.z;
    const int h = roof.z - floor.z + 1;
    const int logs = std::max(1, static_cast<int>(std::ceil(h * kVoxM)));
    if (c.has("log") < logs) return false;
    fillBox(w, floor, {floor.x, floor.y, roof.z}, timber);
    c.inventory["log"] -= logs;
    if (c.inventory["log"] <= 0) c.inventory.erase("log");
    return true;
}

double digValue(const World& w, const Character& c, const std::string& key) {
    if (key == "under") return c.under ? 1.0 : 0.0;   // LR-321
    const EntityId fam = c.status.family;
    if (fam == kNone) return 0.0;
    int sites = 0, work = 0;
    for (const auto& [id, d] : w.underground().digs) {
        if (d.family != fam || d.done >= d.total()) continue;
        ++sites;
        long long i = nextSolid(w, d, d.done);
        if (i >= 0 && digPower(w, c, voxelMat(w, d.at(i))) > 0.0) ++work;
    }
    if (key == "sites") return sites;
    if (key == "work") return work > 0 ? 1.0 : 0.0;
    return 0.0;
}

void digEffect(World& w, Character& c, WorldObject& site, const std::string& key) {
    if (key == "work") digWork(w, c, site);
    else if (key == "shore") shoreUp(w, c, site);
    else if (key == "down") underGoDown(w, c, site.pos);   // LR-321
}

namespace {
constexpr const char* kMouth = "under_mouth";
bool isMouth(const std::string& t) { return t == kMouth || t == "dig_site"; }
// an object of `type` within r metres of p
bool objectNear(const World& w, const std::string& type, Vec2 p, double r) {
    for (const auto& [id, o] : w.objects())
        if (o.type == type && dist(o.pos, p) <= r) return true;
    return false;
}
EntityId addMouth(World& w, Vec2 at, EntityId settlement) {
    WorldObject o;
    o.type = kMouth;
    o.pos = at;
    const EntityId id = w.addObject(o).id;
    for (auto& [cid, ch] : w.characters())
        if (!ch.isAnimal() && (settlement == kNone || ch.status.settlement == settlement)) ch.knownObjects.insert(id);
    return id;
}
} // namespace

bool underFloorNear(const World& w, Vec2 at, VoxPos& out) {
    constexpr int kR = 8, kDepth = 80;   // 4 m round, 40 m down
    const VoxPos c = voxelOf(at, 0.0);
    double best = 1e18;
    for (int dy = -kR; dy <= kR; ++dy)
        for (int dx = -kR; dx <= kR; ++dx) {
            const int x = c.x + dx, y = c.y + dy;
            const int sz = surfaceVoxZ(w, x, y);
            for (int z = sz - 1; z >= sz - kDepth; --z) {
                const VoxPos v{x, y, z};
                if (!underFloor(w, v)) continue;
                // the nearest across first, then the shallowest
                const double score = std::hypot(dx, dy) * kVoxM + (sz - z) * kVoxM * 0.25;
                if (score < best) best = score, out = v;
                break;
            }
        }
    return best < 1e17;
}

bool underGoDown(World& w, Character& c, Vec2 at) {
    if (c.under) return false;
    VoxPos v;
    if (!underFloorNear(w, at, v)) return false;
    c.pos = voxelCentreXY(v);
    c.under = true;
    c.floorZ = v.z * kVoxM;
    return true;
}

bool underGoUp(World& w, Character& c) {
    if (!c.under) return false;
    const WorldObject* m = nullptr;
    for (const auto& [id, o] : w.objects())
        if (isMouth(o.type) && (!m || dist(o.pos, c.pos) < dist(m->pos, c.pos))) m = &o;
    Vec2 out = m ? m->pos : c.pos;
    std::vector<WayPoint> way;
    if (m && underWay(w, placeOf(c), Place{m->pos, false, 0.0}, way) && !way.empty()) out = way.back().xy;
    c.pos = out;
    c.under = false;
    c.floorZ = 0.0;
    return true;
}

void underMouths(World& w) {
    std::vector<std::pair<Vec2, EntityId>> want;
    for (const UnderWork* u : underWorksOf(w, kNone))
        if (u->mouthAt.x != 0.0 || u->mouthAt.y != 0.0) want.push_back({u->mouthAt, u->settlement});
    for (const auto& [at, sid] : want)
        if (!objectNear(w, kMouth, at, 3.0)) addMouth(w, at, sid);
}

void digTick(World& w) {
    std::vector<EntityId> done;
    for (const auto& [id, d] : w.underground().digs)
        if (d.done >= d.total() || !w.object(id)) done.push_back(id);
    for (EntityId id : done) {
        const auto d = w.underground().digs.find(id);
        const bool dug = d != w.underground().digs.end() && d->second.done > 0;
        w.underground().digs.erase(id);
        if (const WorldObject* o = w.object(id)) {
            // LR-321: a dug hollow keeps its way in
            const Vec2 at = o->pos;
            w.removeObject(id);
            if (dug && !objectNear(w, kMouth, at, 1.0)) addMouth(w, at, kNone);
        }
    }
}

namespace {

bool handle(World& w, Command& cmd) {
    if (cmd.type != "under_dig") return false;
    const Json& a = cmd.args;
    const Vec2 at{a.value("x", 0.0), a.value("y", 0.0)};
    const double depth = std::max(kVoxM, a.value("depth_m", 2.5));
    const double wM = std::max(kVoxM, a.value("w_m", 2.0)), lM = std::max(kVoxM, a.value("l_m", 2.0)),
                 hM = std::max(kVoxM, a.value("h_m", 2.0));
    const double top = underSurfaceZ(w, at);
    VoxPos lo = voxelOf(at, top - depth);
    VoxPos hi{lo.x + static_cast<int>(std::lround(wM / kVoxM)) - 1, lo.y + static_cast<int>(std::lround(lM / kVoxM)) - 1,
              lo.z + static_cast<int>(std::lround(hM / kVoxM)) - 1};
    // whose: the family named, else the player's person's
    EntityId family = a.value("family", kNone);
    const int player = cmd.source.rfind("player:", 0) == 0 ? std::atoi(cmd.source.c_str() + 7) : -1;
    if (family == kNone)
        for (auto& [cid, ch] : w.characters())
            if (ch.controller.isPlayer() && ch.controller.playerId == player) family = ch.status.family;
    std::string why;
    const EntityId site = planDig(w, family, lo, hi, a.value("kind", std::string("pit")), at, &why);
    if (site == kNone) {
        cmd.result = "rejected:" + why;
        return true;
    }
    for (auto& [cid, ch] : w.characters())
        if (ch.controller.isPlayer() && ch.controller.playerId == player) ch.knownObjects.insert(site);
    cmd.args["object"] = site;
    cmd.result = "ok";
    return true;
}

} // namespace

void installDigging(World& w) { w.addCommandHandler(handle); }

} // namespace lr::sim

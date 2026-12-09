#include "sim/under_nav.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <mutex>
#include <queue>
#include <unordered_map>

#include "sim/collapse.hpp"
#include "sim/data_fs.hpp"
#include "sim/world.hpp"

namespace lr::sim {

UnderNav UnderNav::fromJson(const Json& nav, const Json& people) {
    UnderNav n;
    if (nav.is_object()) {
        n.clearM = std::max(kVoxM, nav.value("clear_m", n.clearM));
        n.stepM = std::max(0.0, nav.value("step_m", n.stepM));
        n.climbMult = std::max(1.0, nav.value("climb_mult", n.climbMult));
        n.maxNodes = std::max(100, nav.value("max_nodes", n.maxNodes));
    }
    if (people.is_object()) {
        n.caveInPerM = people.value("cave_in_per_m", n.caveInPerM);
        n.caveInMax = people.value("cave_in_max", n.caveInMax);
        n.airHours = std::max(0.5, people.value("air_hours", n.airHours));
    }
    return n;
}

const UnderNav& underNav(const World& w) {
    static std::mutex mu;
    static std::map<const Content*, std::unique_ptr<UnderNav>> cache;
    std::lock_guard<std::mutex> lock(mu);
    auto& slot = cache[&w.content()];
    if (!slot) {
        Json j = Json::object();
        if (!w.content().dir.empty()) {
            data::InFile in(w.content().dir + "/../world/underground.json");
            if (in) j = Json::parse(in, nullptr, false);
            if (j.is_discarded()) j = Json::object();
        }
        slot = std::make_unique<UnderNav>(
            UnderNav::fromJson(j.value("nav", Json::object()), j.value("people", Json::object())));
    }
    return *slot;
}

Place placeOf(const Character& c) { return {c.pos, c.under, c.floorZ}; }
Place placeOf(const WorldObject& o) { return {o.pos, o.under, o.floorZ}; }

bool sameLevel(const Place& a, const Place& b) {
    if (a.under != b.under) return false;
    return !a.under || std::abs(a.z - b.z) < 1.0;
}

int surfaceVoxZ(const World& w, int x, int y) {
    const Vec2 c = voxelCentreXY({x, y, 0});
    const double s = underSurfaceZ(w, c);
    const int z = static_cast<int>(std::floor(s / kVoxM));
    return voxelCentreZ({x, y, z}) >= s ? z : z + 1;
}

namespace {

int clearVox(const UnderNav& n) { return std::max(1, static_cast<int>(std::ceil(n.clearM / kVoxM - 1e-9))); }

bool passable(const World& w, VoxPos v) {
    const UnderMaterial& m = underConfig(w).mat(voxelMat(w, v));
    return !m.solid && !m.liquid;
}
bool climbable(const World& w, VoxPos v) { return underConfig(w).mat(voxelMat(w, v)).climb; }

// the floor test with the column's surface already known
bool floorAt(const World& w, VoxPos v, int sz, int clear) {
    if (v.z >= sz) return false;   // that is the surface's own level
    if (!passable(w, v)) return false;
    if (!climbable(w, v)) {
        const VoxPos below{v.x, v.y, v.z - 1};
        if (!voxelSolid(w, below) && !climbable(w, below)) return false;
    }
    for (int k = 1; k < clear; ++k)
        if (voxelSolid(w, {v.x, v.y, v.z + k})) return false;
    return true;
}

struct Search {
    const World& w;
    const UnderNav& nav;
    int clear;
    std::unordered_map<std::int64_t, int> sz;   // column -> surface voxel z

    int surf(int x, int y) {
        const std::int64_t k = voxChunkKey(x, y, 0);
        auto it = sz.find(k);
        if (it != sz.end()) return it->second;
        const int z = surfaceVoxZ(w, x, y);
        sz.emplace(k, z);
        return z;
    }
    bool floor(VoxPos v) { return floorAt(w, v, surf(v.x, v.y), clear); }
    bool mouth(VoxPos v) { return v.z >= surf(v.x, v.y) - static_cast<int>(std::lround(nav.stepM / kVoxM)); }

    // A* from `start`: to the voxel `goal` (toSurface false) or out to the surface at `p`.
    // Fills the voxels start..end; false: none within max_nodes.
    bool run(VoxPos start, bool toSurface, VoxPos goal, Vec2 p, std::vector<VoxPos>& out) {
        struct Node {
            double g = 0.0;
            std::int64_t parent = 0;
            VoxPos v;
            bool closed = false;
        };
        constexpr std::int64_t kExit = INT64_MIN;
        auto key = [](VoxPos v) { return voxChunkKey(v.x, v.y, v.z); };
        auto h = [&](VoxPos v) {
            const Vec2 c = voxelCentreXY(v);
            if (toSurface) return dist(c, p);
            const Vec2 gc = voxelCentreXY(goal);
            return std::hypot(dist(c, gc), (v.z - goal.z) * kVoxM);
        };
        std::unordered_map<std::int64_t, Node> nodes;
        using QE = std::pair<double, std::int64_t>;
        std::priority_queue<QE, std::vector<QE>, std::greater<QE>> open;
        const std::int64_t sk = key(start);
        nodes[sk] = {0.0, sk, start, false};
        open.push({h(start), sk});
        double exitG = 1e18;
        std::int64_t exitFrom = 0;
        int expanded = 0;
        const int step = std::max(1, static_cast<int>(std::lround(nav.stepM / kVoxM)));
        while (!open.empty()) {
            const auto [f, k] = open.top();
            open.pop();
            if (k == kExit) {
                // out: the way to the mouth `exitFrom`
                std::vector<VoxPos> rev;
                for (std::int64_t at = exitFrom;; at = nodes[at].parent) {
                    rev.push_back(nodes[at].v);
                    if (at == sk) break;
                }
                out.assign(rev.rbegin(), rev.rend());
                return true;
            }
            Node& n = nodes[k];
            if (n.closed) continue;
            n.closed = true;
            if (++expanded > nav.maxNodes) return false;
            const VoxPos v = n.v;
            const double g = n.g;
            if (!toSurface && v.x == goal.x && v.y == goal.y && v.z == goal.z) {
                std::vector<VoxPos> rev;
                for (std::int64_t at = k;; at = nodes[at].parent) {
                    rev.push_back(nodes[at].v);
                    if (at == sk) break;
                }
                out.assign(rev.rbegin(), rev.rend());
                return true;
            }
            if (toSurface && mouth(v)) {
                const double eg = g + dist(voxelCentreXY(v), p);
                if (eg < exitG) {
                    exitG = eg;
                    exitFrom = k;
                    open.push({eg, kExit});
                }
            }
            auto relax = [&](VoxPos m, double cost) {
                const std::int64_t mk = key(m);
                auto it = nodes.find(mk);
                const double ng = g + cost;
                if (it != nodes.end() && (it->second.closed || it->second.g <= ng)) return;
                nodes[mk] = {ng, k, m, false};
                open.push({ng + h(m), mk});
            };
            // across and up or down a step
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    const bool diag = dx != 0 && dy != 0;
                    if (diag && (!passable(w, {v.x + dx, v.y, v.z}) || !passable(w, {v.x, v.y + dy, v.z}) ||
                                 voxelSolid(w, {v.x + dx, v.y, v.z + 1}) || voxelSolid(w, {v.x, v.y + dy, v.z + 1})))
                        continue;
                    for (int dz = -step; dz <= step; ++dz) {
                        if (diag && dz != 0) continue;
                        const VoxPos m{v.x + dx, v.y + dy, v.z + dz};
                        if (!floor(m)) continue;
                        // head room over the step: up, over where one stands; down, over where one goes
                        if (dz > 0 && voxelSolid(w, {v.x, v.y, v.z + clear + dz - 1})) continue;
                        if (dz < 0 && voxelSolid(w, {m.x, m.y, m.z + clear - dz - 1})) continue;
                        const double hm = (diag ? 1.4142135623730951 : 1.0) * kVoxM;
                        relax(m, std::hypot(hm, dz * kVoxM));
                    }
                }
            // a ladder: up and down
            for (int dz = -1; dz <= 1; dz += 2) {
                const VoxPos m{v.x, v.y, v.z + dz};
                if (!climbable(w, v) && !climbable(w, m)) continue;
                if (!floor(m)) continue;
                relax(m, kVoxM * nav.climbMult);
            }
        }
        return false;
    }
};

// a floor at or next to `v` (a thing stands in its voxel; one stands beside it if not)
bool floorNear(Search& s, VoxPos v, VoxPos& out) {
    for (int r = 0; r <= 2; ++r)
        for (int dz = 0; dz <= r; ++dz)
            for (int sgn = 1; sgn >= -1; sgn -= 2) {
                const int z = v.z + sgn * dz;
                for (int dy = -r; dy <= r; ++dy)
                    for (int dx = -r; dx <= r; ++dx) {
                        if (std::max({std::abs(dx), std::abs(dy), dz}) != r) continue;
                        const VoxPos m{v.x + dx, v.y + dy, z};
                        if (s.floor(m)) {
                            out = m;
                            return true;
                        }
                    }
                if (dz == 0) break;
            }
    return false;
}

WayPoint pointOf(VoxPos v) { return {voxelCentreXY(v), v.z * kVoxM, true}; }

} // namespace

bool underFloor(const World& w, VoxPos v) {
    const UnderNav& nav = underNav(w);
    return floorAt(w, v, surfaceVoxZ(w, v.x, v.y), clearVox(nav));
}

VoxPos standVoxel(const Place& p) { return voxelOf(p.xy, p.z + kVoxM * 0.5); }

bool underWay(const World& w, const Place& from, const Place& to, std::vector<WayPoint>& out) {
    out.clear();
    if (!from.under && !to.under) return false;
    const UnderNav& nav = underNav(w);
    Search s{w, nav, clearVox(nav), {}};
    VoxPos a{}, b{};
    if (from.under && !floorNear(s, standVoxel(from), a)) return false;
    if (to.under && !floorNear(s, standVoxel(to), b)) return false;
    std::vector<VoxPos> vs;
    if (from.under && to.under) {
        if (s.run(a, false, b, {}, vs)) {
            for (const VoxPos& v : vs) out.push_back(pointOf(v));
            out.push_back({to.xy, to.z, true});
            return true;
        }
        // not joined under the ground: out, across the surface, and in again
        std::vector<VoxPos> back;
        if (!s.run(a, true, {}, to.xy, vs)) return false;
        if (!s.run(b, true, {}, voxelCentreXY(vs.back()), back)) return false;
        for (const VoxPos& v : vs) out.push_back(pointOf(v));
        out.push_back({voxelCentreXY(vs.back()), 0.0, false});
        out.push_back({voxelCentreXY(back.back()), 0.0, false});
        for (auto it = back.rbegin(); it != back.rend(); ++it) out.push_back(pointOf(*it));
        out.push_back({to.xy, to.z, true});
        return true;
    }
    if (from.under) {   // out
        if (!s.run(a, true, {}, to.xy, vs)) return false;
        for (const VoxPos& v : vs) out.push_back(pointOf(v));
        out.push_back({to.xy, 0.0, false});
        return true;
    }
    // in: across the surface to the mouth, then down
    if (!s.run(b, true, {}, from.xy, vs)) return false;
    out.push_back({voxelCentreXY(vs.back()), 0.0, false});
    for (auto it = vs.rbegin(); it != vs.rend(); ++it) out.push_back(pointOf(*it));
    out.push_back({to.xy, to.z, true});
    return true;
}

bool walkWay(Character& c, std::vector<WayPoint>& way, double step) {
    while (!way.empty() && step > 0.0) {
        const WayPoint& p = way.front();
        const double dz = (p.under && c.under) ? p.z - c.floorZ : 0.0;
        const double d = std::hypot(dist(c.pos, p.xy), dz);
        if (d <= step + 1e-9) {
            c.pos = p.xy;
            c.under = p.under;
            c.floorZ = p.under ? p.z : 0.0;
            step -= d;
            way.erase(way.begin());
            continue;
        }
        const double t = step / d;
        c.pos.x += (p.xy.x - c.pos.x) * t;
        c.pos.y += (p.xy.y - c.pos.y) * t;
        if (p.under && c.under) c.floorZ += dz * t;
        else if (p.under && !c.under) {   // stepping in at the mouth
            c.under = true;
            c.floorZ = p.z;
        }
        step = 0.0;
    }
    return way.empty();
}

bool underBuried(const World& w, EntityId who) { return w.underground().buried.count(who) > 0; }

void underPeople(World& w, const std::vector<Collapse>& fell) {
    Underground& u = w.underground();
    const UnderNav& nav = underNav(w);
    const UnderConfig& cfg = underConfig(w);
    const int rubble = cfg.idOf("rubble");
    for (auto& [id, c] : w.characters()) {
        if (!c.under) continue;
        if (!c.body.alive) {
            u.buried.erase(id);
            continue;
        }
        const VoxPos v = standVoxel(placeOf(c));
        // the fall's rubble on one's spot
        for (const Collapse& f : fell) {
            if (dist(c.pos, voxelCentreXY(f.at)) > f.radiusM + kVoxM) continue;
            if (f.at.z < v.z || f.at.z - v.z > 32) continue;
            int on = 0;
            for (int k = 0; k < 8 && voxelMat(w, {v.x, v.y, v.z + k}) == rubble; ++k) ++on;
            if (on == 0) continue;
            const double hit = std::min(nav.caveInMax, nav.caveInPerM * on * kVoxM);
            c.body.health = std::max(0.0, c.body.health - hit);
            w.chronicle("cave_in", {c.id}, "chronicle.cave_in", {{"who", c.id}});
            if (c.body.health <= 0.0) {
                c.body.alive = false;
                c.body.causeOfDeath = "cave_in";
                w.chronicle("death", {c.id}, "chronicle.death", {{"who", c.id}, {"cause", "cave_in"}});
            }
            break;
        }
        if (!c.body.alive) {
            u.buried.erase(id);
            continue;
        }
        const bool inRock = voxelSolid(w, v);
        if (inRock && voxelMat(w, v) == rubble) {
            auto [it, fresh] = u.buried.emplace(id, w.now());
            const double hours = static_cast<double>(w.now() - it->second) / (kTicksPerDay / 24.0);
            if (!fresh && hours >= nav.airHours) {
                c.body.alive = false;
                c.body.health = 0.0;
                c.body.causeOfDeath = "buried";
                w.chronicle("death", {c.id}, "chronicle.death", {{"who", c.id}, {"cause", "buried"}});
                u.buried.erase(id);
            }
            continue;
        }
        u.buried.erase(id);
        // standing nowhere under the ground (put somewhere by other means): back on the surface
        if (inRock || !voxelSolid(w, {v.x, v.y, v.z - 1})) {
            bool ok = false;
            for (int dz = -1; dz <= 1 && !ok; ++dz) ok = underFloor(w, {v.x, v.y, v.z + dz});
            if (!ok) {
                c.under = false;
                c.floorZ = 0.0;
                c.ai.fsm.way.clear();
            }
        }
    }
}

} // namespace lr::sim

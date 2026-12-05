#include "sim/nature.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>

#include "sim/data_fs.hpp"
#include "sim/world.hpp"

namespace lr::sim {

namespace {

constexpr double kBucketM = 32.0;   // the gone places are kept in squares of this side
constexpr Tick kCheckEvery = 6;     // natureTick looks at the claimed things this often
constexpr double kSeenM = 150.0;    // the people this near a thing claimed know of it

long long cm(double v) { return std::llround(v * 100.0); }

std::string bucketKey(double x, double y) {
    return std::to_string(long(std::floor(x / kBucketM))) + ":" + std::to_string(long(std::floor(y / kBucketM)));
}

std::vector<std::string> strings(const Json& j) {
    std::vector<std::string> out;
    if (j.is_string()) out.push_back(j.get<std::string>());
    else if (j.is_array())
        for (const auto& s : j)
            if (s.is_string()) out.push_back(s.get<std::string>());
    return out;
}

Json& state(World& w) {
    Json& s = w.moduleState("nature");
    if (!s.is_object()) s = Json::object();
    if (!s.contains("claimed") || !s["claimed"].is_object()) s["claimed"] = Json::object();
    if (!s.contains("gone") || !s["gone"].is_object()) s["gone"] = Json::object();
    return s;
}

// The gone entry at the place (an array [xcm, ycm, left]) or null.
Json* goneAt(Json& st, double x, double y) {
    auto b = st["gone"].find(bucketKey(x, y));
    if (b == st["gone"].end() || !b->is_array()) return nullptr;
    const long long X = cm(x), Y = cm(y);
    for (auto& e : *b)
        if (e.is_array() && e.size() >= 3 && e[0].get<long long>() == X && e[1].get<long long>() == Y) return &e;
    return nullptr;
}

bool spentOut(const WorldObject& o, const NatureRule& r) {
    if (r.spent.empty()) return false;
    for (const auto& k : r.spent) {
        const auto it = o.stock.find(k);
        if (it != o.stock.end() && it->second > 0) return false;
    }
    return true;
}

} // namespace

const NatureRule* NatureConfig::ruleOf(const std::string& art) const {
    if (art.empty()) return nullptr;
    for (const auto& r : rules)
        for (const auto& m : r.match)
            if (!m.empty() && art.find(m) != std::string::npos) return r.none ? nullptr : &r;
    return nullptr;
}

NatureConfig parseNatureConfig(const Json& j) {
    NatureConfig c;
    if (!j.is_object()) return c;
    if (const Json g = j.value("grass", Json::object()); g.is_object()) {
        c.grassObject = g.value("object", c.grassObject);
        c.grassCellM = std::max(0.5, g.value("cell_m", c.grassCellM));
    }
    if (const Json n = j.value("npc", Json::object()); n.is_object()) {
        c.npcRadiusM = std::max(0.0, n.value("radius_m", c.npcRadiusM));
        c.npcPerType = std::max(0, n.value("per_type", c.npcPerType));
        c.npcEveryDays = std::max(1, n.value("every_days", c.npcEveryDays));
    }
    for (const auto& r : j.value("rules", Json::array())) {
        if (!r.is_object()) continue;
        NatureRule n;
        n.match = strings(r.value("match", Json::array()));
        n.none = r.value("none", false);
        n.object = r.value("object", std::string());
        n.spent = strings(r.value("spent", Json::array()));
        n.leaves = r.value("leaves", std::string());
        if (const Json sk = r.value("stock", Json::object()); sk.is_object())
            for (const auto& [k, v] : sk.items())
                if (v.is_number_integer()) n.stock[k] = std::max(0, v.get<int>());
        if (n.match.empty()) c.warnings.push_back("rule without match");
        else if (!n.none && n.object.empty()) c.warnings.push_back("rule " + n.match[0] + ": no object");
        c.rules.push_back(std::move(n));
    }
    return c;
}

const NatureConfig& natureConfig(const World& w) {
    static std::mutex mu;
    static std::map<const Content*, std::unique_ptr<NatureConfig>> cache;
    std::lock_guard<std::mutex> lock(mu);
    auto& slot = cache[&w.content()];
    if (!slot) {
        Json j = Json::object();
        if (!w.content().dir.empty()) {
            data::InFile in(w.content().dir + "/../world/nature.json");
            if (in) j = Json::parse(in, nullptr, false);
            if (j.is_discarded()) j = Json::object();
        }
        slot = std::make_unique<NatureConfig>(parseNatureConfig(j));
    }
    return *slot;
}

std::string natureKey(double x, double y) { return std::to_string(cm(x)) + ":" + std::to_string(cm(y)); }

EntityId natureClaim(World& w, double x, double y, const std::string& art, std::string* why) {
    auto fail = [&](const char* code) {
        if (why) *why = code;
        return kNone;
    };
    const NatureConfig& cfg = natureConfig(w);
    std::string type;
    const NatureRule* rule = nullptr;
    if (art == "grass") {   // the thick grass: a whole cell of it
        const double c = cfg.grassCellM;
        x = (std::floor(x / c) + 0.5) * c, y = (std::floor(y / c) + 0.5) * c;
        type = cfg.grassObject;
    } else {
        rule = cfg.ruleOf(art);
        if (!rule) return fail("not_natural");
        type = rule->object;
    }
    if (!w.content().objects.count(type)) return fail("unknown_object");
    x = double(cm(x)) / 100.0, y = double(cm(y)) / 100.0;
    Json& st = state(w);
    const std::string key = natureKey(x, y);
    if (auto it = st["claimed"].find(key); it != st["claimed"].end()) {
        const EntityId id = it->value("id", kNone);
        if (w.object(id)) return id;
        st["claimed"].erase(it);   // removed by something else (a fire, a builder): claimed anew
    }
    if (const Json* g = goneAt(st, x, y)) {   // only what it left there can be had
        const std::string left = (*g)[2].get<std::string>();
        if (left.empty() || !rule || cfg.ruleOf(left) != rule) return fail("gone");
    }
    const ObjectDef& def = w.content().objects.at(type);
    WorldObject o;
    o.type = type;
    o.pos = {x, y};
    o.stock = def.stock;
    if (rule)   // LR-221: one felling fells the tree, one handful empties the scree
        for (const auto& [k, n] : rule->stock) o.stock[k] = n;
    const WorldObject& made = w.addObject(o);
    if (def.regrowEvery > 0) w.schedule({w.now() + def.regrowEvery, 0, "regrow", kNone, kNone, made.id, {}});
    st["claimed"][key] = {{"id", made.id}, {"art", art}};
    // the people about see it (the acts find their targets among the things one knows)
    for (auto& [cid, ch] : w.characters())
        if (!ch.isAnimal() && ch.body.alive && dist(ch.pos, made.pos) <= kSeenM) ch.knownObjects.insert(made.id);
    return made.id;
}

std::vector<NatureGone> natureGoneIn(const World& w, double x0, double y0, double x1, double y1) {
    std::vector<NatureGone> out;
    const Json* st = w.moduleState("nature");
    if (!st || !st->is_object() || !st->contains("gone")) return out;
    const Json& gone = (*st)["gone"];
    for (long by = long(std::floor(y0 / kBucketM)); by <= long(std::floor(y1 / kBucketM)); ++by)
        for (long bx = long(std::floor(x0 / kBucketM)); bx <= long(std::floor(x1 / kBucketM)); ++bx) {
            const auto b = gone.find(std::to_string(bx) + ":" + std::to_string(by));
            if (b == gone.end() || !b->is_array()) continue;
            for (const auto& e : *b) {
                if (!e.is_array() || e.size() < 3) continue;
                const double x = e[0].get<long long>() / 100.0, y = e[1].get<long long>() / 100.0;
                if (x < x0 || x >= x1 || y < y0 || y >= y1) continue;
                out.push_back({x, y, e[2].get<std::string>()});
            }
        }
    return out;
}

std::set<EntityId> natureClaimedIds(const World& w) {
    std::set<EntityId> ids;
    const Json* st = w.moduleState("nature");
    if (!st || !st->is_object() || !st->contains("claimed")) return ids;
    for (const auto& [k, v] : (*st)["claimed"].items()) ids.insert(v.value("id", kNone));
    return ids;
}

namespace {
std::mutex sourceMu;
NatureSource& sourceSlot() {
    static NatureSource src;
    return src;
}
} // namespace

void setNatureSource(NatureSource src) {
    std::lock_guard<std::mutex> lock(sourceMu);
    sourceSlot() = std::move(src);
}

int natureClaimForSettlements(World& w) {
    NatureSource src;
    {
        std::lock_guard<std::mutex> lock(sourceMu);
        src = sourceSlot();
    }
    const NatureConfig& cfg = natureConfig(w);
    if (!src || cfg.npcPerType <= 0 || cfg.npcRadiusM <= 0) return 0;
    int made = 0;
    std::set<EntityId> peopled;   // only the settlements people live in (not a realm's far places)
    for (const auto& [cid, ch] : w.characters())
        if (!ch.isAnimal() && ch.body.alive && ch.status.settlement != kNone) peopled.insert(ch.status.settlement);
    for (const auto& [sid, s] : w.settlements()) {
        if (!peopled.count(sid)) continue;
        const Vec2 c = s.center;
        const double R = cfg.npcRadiusM;
        // what each type already has claimed and standing near the settlement
        std::map<std::string, int> have;
        if (const Json* st = static_cast<const World&>(w).moduleState("nature"); st && st->is_object() && st->contains("claimed"))
            for (const auto& [k, v] : (*st)["claimed"].items())
                if (const WorldObject* o = w.object(v.value("id", kNone)); o && dist(o->pos, c) <= R) ++have[o->type];
        std::vector<NatureSpot> spots = src(w, c.x, c.y, R);
        std::vector<std::pair<double, std::size_t>> order;
        order.reserve(spots.size());
        for (std::size_t i = 0; i < spots.size(); ++i) {
            const double d = std::hypot(spots[i].x - c.x, spots[i].y - c.y);
            if (d <= R) order.push_back({d, i});
        }
        std::sort(order.begin(), order.end());
        std::vector<EntityId> got;
        for (const auto& [d, i] : order) {
            const NatureSpot& sp = spots[i];
            const NatureRule* r = sp.art == "grass" ? nullptr : cfg.ruleOf(sp.art);
            const std::string type = sp.art == "grass" ? cfg.grassObject : r ? r->object : std::string();
            if (type.empty() || have[type] >= cfg.npcPerType) continue;
            if (const Json* st = static_cast<const World&>(w).moduleState("nature"); st && st->contains("claimed")) {
                const double q = sp.art == "grass" ? cfg.grassCellM : 0.0;   // the grass's cell is keyed by its centre
                const double kx = q > 0 ? (std::floor(sp.x / q) + 0.5) * q : sp.x, ky = q > 0 ? (std::floor(sp.y / q) + 0.5) * q : sp.y;
                if ((*st)["claimed"].contains(natureKey(kx, ky))) continue;   // claimed already (and counted, if near)
            }
            const EntityId id = natureClaim(w, sp.x, sp.y, sp.art);
            if (id == kNone) continue;
            ++have[type], ++made;
            got.push_back(id);
        }
        if (got.empty()) continue;
        // the settlement's own people know them wherever they are now
        for (auto& [cid, ch] : w.characters())
            if (!ch.isAnimal() && ch.body.alive && ch.status.settlement == sid)
                for (const EntityId id : got) ch.knownObjects.insert(id);
    }
    return made;
}

void natureTick(World& w) {
    if (w.now() % kTicksPerDay == kTicksPerDay / 2) {   // LR-201: at noon, every every_days
        const int every = natureConfig(w).npcEveryDays;
        if (w.day() % every == 0) natureClaimForSettlements(w);
    }
    if (w.now() % kCheckEvery != 0) return;
    const Json* peek = static_cast<const World&>(w).moduleState("nature");
    if (!peek || !peek->is_object() || !peek->contains("claimed") || (*peek)["claimed"].empty()) return;
    const NatureConfig& cfg = natureConfig(w);
    Json& st = state(w);
    std::vector<std::string> drop;
    for (const auto& [key, v] : st["claimed"].items()) {
        const EntityId id = v.value("id", kNone);
        const WorldObject* o = w.object(id);
        if (!o) {
            drop.push_back(key);
            continue;
        }
        const NatureRule* r = cfg.ruleOf(v.value("art", std::string()));
        if (!r || !spentOut(*o, *r)) continue;
        const double x = o->pos.x, y = o->pos.y;
        if (Json* g = goneAt(st, x, y)) (*g)[2] = r->leaves;   // a stump dug out: nothing is left
        else st["gone"][bucketKey(x, y)].push_back({cm(x), cm(y), r->leaves});
        w.removeObject(id);
        drop.push_back(key);
    }
    for (const auto& k : drop) st["claimed"].erase(k);
}

namespace {

bool handle(World& w, Command& cmd) {
    if (cmd.type != "nature_claim") return false;
    std::string why;
    const EntityId id = natureClaim(w, cmd.args.value("x", 0.0), cmd.args.value("y", 0.0),
                                    cmd.args.value("art", std::string()), &why);
    if (id == kNone) {
        cmd.result = "rejected:" + why;
        return true;
    }
    // the player who turned to it knows it wherever their person is (they walk there to do the act)
    const int player = cmd.args.contains("player") && cmd.args["player"].is_number_integer() ? cmd.args["player"].get<int>()
                       : cmd.source.rfind("player:", 0) == 0 ? std::atoi(cmd.source.c_str() + 7) : -1;
    for (auto& [cid, ch] : w.characters())
        if (ch.controller.isPlayer() && ch.controller.playerId == player) ch.knownObjects.insert(id);
    cmd.args["object"] = id;   // the caller reads the thing it got (the 2D client opens its acts)
    cmd.result = "ok";
    return true;
}

} // namespace

void installNature(World& w) { w.addCommandHandler(handle); }

} // namespace lr::sim

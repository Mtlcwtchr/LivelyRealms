// LR-186: the settlement's government - offices, the ladder of will, influence, proposals and
// votes, orders, zones (see governance.hpp).
#include "sim/governance.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <mutex>

#include "sim/bestiary.hpp"
#include "sim/building.hpp"
#include "sim/content.hpp"
#include "sim/data_fs.hpp"
#include "sim/realm.hpp"
#include "sim/ways.hpp"

namespace lr::sim {

namespace fs = std::filesystem;

namespace {

std::vector<std::string> strs(const Json& j, const char* k) {
    std::vector<std::string> out;
    if (!j.is_object() || !j.contains(k) || !j[k].is_array()) return out;
    for (const auto& s : j[k])
        if (s.is_string()) out.push_back(s.get<std::string>());
    return out;
}
std::string str(const Json& j, const char* k) {
    return j.is_object() && j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string();
}
double num(const Json& j, const char* k, double d) {
    return j.is_object() && j.contains(k) && j[k].is_number() ? j[k].get<double>() : d;
}
std::vector<double> nums(const Json& j, const char* k, std::vector<double> d) {
    if (!j.is_object() || !j.contains(k) || !j[k].is_array()) return d;
    std::vector<double> out;
    for (const auto& v : j[k])
        if (v.is_number()) out.push_back(v.get<double>());
    while (out.size() < 4) out.push_back(out.empty() ? 0.0 : out.back());
    return out;
}
std::vector<GovLock> locksOf(const Json& j) {
    std::vector<GovLock> out;
    for (const auto& l : j.value("locks", Json::array()))
        if (l.is_object()) out.push_back({str(l, "action"), str(l, "why"), int(num(l, "below", 0))});
    return out;
}

std::unique_ptr<GovRules> loadRules(const fs::path& dir) {
    auto r = std::make_unique<GovRules>();
    if (!data::isDir(dir.string())) return r;
    for (const fs::path& fp : data::listPaths(dir)) {
        Json j;
        try {
            j = data::readJson(fp.string());
        } catch (...) {
            continue;
        }
        const std::string kind = str(j, "kind");
        if (kind == "government_rules") {
            for (const auto& a : j.value("actions", Json::array()))
                r->actions.push_back({str(a, "id"), str(a, "name"), str(a, "icon"), a.value("free", false), int(num(a, "cost", 0))});
            r->locks = locksOf(j);
            r->orderCost = int(num(j, "order_cost", r->orderCost));
            r->decreeCost = int(num(j, "decree_cost", r->decreeCost));
            r->orderDays = int(num(j, "order_days", r->orderDays));
            r->councilSize = std::max(1, int(num(j, "council_size", r->councilSize)));
            r->npcEvery = int(num(j, "npc_every", r->npcEvery));
            const Json inf = j.value("influence", Json::object());
            r->inflStart = nums(inf, "start", r->inflStart);
            r->inflDaily = nums(inf, "daily", r->inflDaily);
            r->inflCap = nums(inf, "cap", r->inflCap);
            const Json v = j.value("vote", Json::object());
            GovVoteRules& V = r->vote;
            V.days = int(num(v, "days", V.days));
            V.base = num(v, "base", V.base);
            V.min = num(v, "min", V.min);
            V.max = num(v, "max", V.max);
            V.influenceDiv = std::max(0.1, num(v, "influence_div", V.influenceDiv));
            V.influenceCap = num(v, "influence_cap", V.influenceCap);
            V.relationK = num(v, "relation_k", V.relationK);
            V.novelty = num(v, "novelty", V.novelty);
            V.agitateCost = num(v, "agitate_cost", V.agitateCost);
            V.agitateGain = num(v, "agitate_gain", V.agitateGain);
            V.agitateStamina = num(v, "agitate_stamina", V.agitateStamina);
            V.giftCoins = num(v, "gift_coins", V.giftCoins);
            V.giftGain = num(v, "gift_gain", V.giftGain);
            V.voteYes = num(v, "vote_yes", V.voteYes);
            V.voteNo = num(v, "vote_no", V.voteNo);
            V.stance = num(v, "stance", V.stance);
            V.showVoters = int(num(v, "show_voters", V.showVoters));
            const Json cp = j.value("coup", Json::object());
            GovCoupRules& C = r->coup;
            C.base = num(cp, "base", C.base);
            C.min = num(cp, "min", C.min);
            C.max = num(cp, "max", C.max);
            C.influenceK = num(cp, "influence_k", C.influenceK);
            C.councilK = num(cp, "council_k", C.councilK);
            for (const auto& z : j.value("zone_types", Json::array()))
                r->zoneTypes.push_back({str(z, "id"), str(z, "name"), str(z, "colour"), str(z, "action"), str(z, "owner"), strs(z, "kinds"),
                                        strs(z, "kinds_prefix"), strs(z, "rooms")});
            for (const auto& s : j.value("stores", Json::array()))
                r->stores.push_back({str(s, "name"), str(s, "icon"), strs(s, "items"), num(s, "per_head", 1.0)});
        } else if (kind == "government") {
            GovCulture g;
            g.id = str(j, "id");
            if (g.id.empty()) continue;
            g.govType = str(j, "gov_type");
            g.about = str(j, "about");
            g.ruler = str(j, "ruler");
            g.council = str(j, "council");
            g.assembly = str(j, "assembly");
            g.water = str(j, "water");
            g.customWhy = str(j, "custom_why");
            g.succession = j.value("succession", Json::object());   // LR-188
            g.coup = num(j, "coup", 0.0);                          // LR-328
            g.belts = strs(j, "belts");
            g.cultures = strs(j, "cultures");
            g.offices = strs(j, "offices");
            while (g.offices.size() < 4) g.offices.push_back("");
            g.sphere = strs(j, "sphere");
            g.decree = strs(j, "decree");
            g.locks = locksOf(j);
            const Json custom = j.value("custom", Json::object());
            for (const auto& [k, v] : custom.items())
                if (v.is_number()) g.custom[k] = v.get<double>();
            g.isDefault = j.value("default", false);
            if (g.isDefault || r->defaultCulture.empty()) r->defaultCulture = g.id;
            r->cultures[g.id] = std::move(g);
        }
    }
    // a default file wins over the first one read
    for (const auto& [id, g] : r->cultures)
        if (g.isDefault) r->defaultCulture = id;
    return r;
}

bool has(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }

// rotated rect test, the frame of village_plan (u along yaw)
bool inside(const Vec2& c, double yaw, double hw, double hd, const Vec2& p) {
    const double dx = p.x - c.x, dy = p.y - c.y, cs = std::cos(yaw), sn = std::sin(yaw);
    const double u = dx * cs + dy * sn, v = -dx * sn + dy * cs;
    return std::abs(u) <= hw && std::abs(v) <= hd;
}

std::uint64_t mix(std::uint64_t x) {
    x += 0x9e3779b97f4a7c15ull;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
    return x ^ (x >> 31);
}

const Settlement* settlementOf(const World& w, EntityId sid) {
    auto it = w.settlements().find(sid);
    return it == w.settlements().end() ? nullptr : &it->second;
}

bool member(const World& w, EntityId sid, const Character& c) {
    return c.body.alive && !c.isAnimal() && c.status.settlement == sid && !c.captivity.held();
}

std::string zoneTypeOfKind(const GovRules& r, const std::string& kind) {
    for (const auto& t : r.zoneTypes) {
        if (has(t.kinds, kind)) return t.id;
        for (const auto& p : t.kindsPrefix)
            if (kind.rfind(p, 0) == 0) return t.id;
    }
    if (kind.rfind("gov:", 0) == 0) return kind.substr(4);
    return "";
}
std::string zoneTypeOfRoom(const GovRules& r, const std::string& room) {
    for (const auto& t : r.zoneTypes)
        if (has(t.rooms, room)) return t.id;
    return "";
}

}  // namespace

const GovAction* GovRules::action(const std::string& id) const {
    for (const auto& a : actions)
        if (a.id == id) return &a;
    return nullptr;
}
const GovZoneType* GovRules::zoneType(const std::string& id) const {
    for (const auto& t : zoneTypes)
        if (t.id == id) return &t;
    return nullptr;
}

const GovRules& govRules(const Content& c) {
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<GovRules>> cache;
    static const GovRules kNoRules;
    if (c.dir.empty()) return kNoRules;
    std::lock_guard<std::mutex> lock(mu);
    const std::string key = data::cacheKey(c.dir);
    auto it = cache.find(key);
    if (it == cache.end()) it = cache.emplace(key, loadRules(fs::path(c.dir).parent_path() / "culture" / "government")).first;
    return *it->second;
}

const GovCulture& govCulture(const World& w, const Settlement& s, const std::string& force) {
    static const GovCulture kNoCulture = [] {
        GovCulture g;
        g.offices = {"", "", "", ""};
        return g;
    }();
    const GovRules& r = govRules(w.content());
    if (!force.empty()) {
        auto it = r.cultures.find(force);
        if (it != r.cultures.end()) return it->second;
    }
    for (const auto& [id, g] : r.cultures)
        if (has(g.cultures, s.culture)) return composeGovernment(w, s, g);   // LR-287: bent by its orders
    const std::string belt = s.culture.empty() ? std::string() : beltOfCulture(w.content(), s.culture);
    if (!belt.empty())
        for (const auto& [id, g] : r.cultures)
            if (has(g.belts, belt)) return composeGovernment(w, s, g);
    auto it = r.cultures.find(r.defaultCulture);
    return it != r.cultures.end() ? composeGovernment(w, s, it->second) : kNoCulture;
}

// --- state ----------------------------------------------------------------------------------

GovState govState(const World& w) {
    GovState s;
    const Json* j = w.moduleState("gov");
    if (!j || !j->is_object()) return s;
    s.nextId = j->value("next", 1);
    for (const auto& o : j->value("offices", Json::array()))
        if (o.is_array() && o.size() == 2) s.offices[o[0].get<EntityId>()] = o[1].get<int>();
    for (const auto& o : j->value("influence", Json::array()))
        if (o.is_array() && o.size() == 2) s.influence[o[0].get<EntityId>()] = o[1].get<double>();
    for (const auto& pj : j->value("proposals", Json::array())) {
        GovProposal p;
        p.id = pj.value("id", 0);
        p.action = pj.value("action", std::string());
        p.body = pj.value("body", std::string());
        p.state = pj.value("state", std::string("open"));
        p.by = pj.value("by", kNone);
        p.settlement = pj.value("settlement", kNone);
        p.day = pj.value("day", 0);
        p.voteDay = pj.value("vote_day", 0);
        p.closedDay = pj.value("closed", -1);
        p.agit = pj.value("agit", 0);
        p.gifts = pj.value("gifts", 0);
        for (const auto& v : pj.value("votes", Json::array()))
            if (v.is_array() && v.size() == 2) p.votes[v[0].get<EntityId>()] = v[1].get<int>();
        p.zoneOp = pj.value("zone_op", std::string());
        p.zoneType = pj.value("zone_type", std::string());
        p.zone = pj.value("zone", -1);
        const auto rc = pj.value("rect", std::vector<double>{});
        if (rc.size() == 4) p.cx = rc[0], p.cy = rc[1], p.hw = rc[2], p.hd = rc[3];
        s.proposals.push_back(std::move(p));
    }
    for (const auto& oj : j->value("orders", Json::array())) {
        GovOrder o;
        o.id = oj.value("id", 0);
        o.action = oj.value("action", std::string());
        o.kind = oj.value("kind", std::string());
        o.by = oj.value("by", kNone);
        o.settlement = oj.value("settlement", kNone);
        o.day = oj.value("day", 0);
        o.until = oj.value("until", 0);
        o.proposal = oj.value("proposal", 0);
        o.zoneType = oj.value("zone_type", std::string());
        o.zone = oj.value("zone", -1);
        s.orders.push_back(std::move(o));
    }
    return s;
}

void saveGovState(World& w, const GovState& s) {
    Json j = Json::object();
    j["next"] = s.nextId;
    Json off = Json::array(), inf = Json::array(), ps = Json::array(), os = Json::array();
    for (const auto& [id, o] : s.offices) off.push_back({id, o});
    for (const auto& [id, v] : s.influence) inf.push_back({id, std::round(v * 100.0) / 100.0});
    for (const auto& p : s.proposals) {
        Json pj = {{"id", p.id}, {"action", p.action}, {"body", p.body}, {"state", p.state}, {"by", p.by}, {"settlement", p.settlement},
                   {"day", p.day}, {"vote_day", p.voteDay}, {"closed", p.closedDay}, {"agit", p.agit}, {"gifts", p.gifts}};
        Json vs = Json::array();
        for (const auto& [id, v] : p.votes) vs.push_back({id, v});
        pj["votes"] = vs;
        if (!p.zoneOp.empty()) {
            pj["zone_op"] = p.zoneOp;
            pj["zone_type"] = p.zoneType;
            pj["zone"] = p.zone;
            pj["rect"] = {p.cx, p.cy, p.hw, p.hd};
        }
        ps.push_back(std::move(pj));
    }
    for (const auto& o : s.orders)
        os.push_back({{"id", o.id}, {"action", o.action}, {"kind", o.kind}, {"by", o.by}, {"settlement", o.settlement}, {"day", o.day},
                      {"until", o.until}, {"proposal", o.proposal}, {"zone_type", o.zoneType}, {"zone", o.zone}});
    j["offices"] = off;
    j["influence"] = inf;
    j["proposals"] = ps;
    j["orders"] = os;
    w.moduleState("gov") = std::move(j);
}

// --- offices --------------------------------------------------------------------------------

std::vector<EntityId> govCouncil(const World& w, EntityId sid) {
    std::vector<EntityId> out;
    const Settlement* s = settlementOf(w, sid);
    if (!s) return out;
    const EntityId chief = mandateHolder(w, sid);
    if (chief != kNone) out.push_back(chief);
    std::vector<const Character*> heads;
    for (EntityId fid : s->families) {
        auto f = w.families().find(fid);
        if (f == w.families().end()) continue;
        const Character* head = nullptr;
        for (EntityId m : f->second.members) {
            const Character* c = w.character(m);
            if (!c || !member(w, sid, *c) || c->body.stage() == "child") continue;
            if (!head || c->body.ageDays > head->body.ageDays || (c->body.ageDays == head->body.ageDays && c->id < head->id)) head = c;
        }
        if (head && head->id != chief) heads.push_back(head);
    }
    std::sort(heads.begin(), heads.end(), [](const Character* a, const Character* b) {
        return a->body.ageDays != b->body.ageDays ? a->body.ageDays > b->body.ageDays : a->id < b->id;
    });
    const std::size_t n = std::size_t(govRules(w.content()).councilSize);
    for (const Character* h : heads) {
        if (out.size() >= n) break;
        out.push_back(h->id);
    }
    return out;
}

namespace {
int officeIn(const World& w, const GovState& st, EntityId sid, EntityId person, const std::vector<EntityId>& council) {
    const Character* c = w.character(person);
    if (!c || c->status.settlement != sid) return 0;
    if (person == mandateHolder(w, sid)) return 3;
    if (std::find(council.begin(), council.end(), person) != council.end()) return 2;
    auto it = st.offices.find(person);
    return it != st.offices.end() ? std::clamp(it->second, 0, 1) : 0;
}
double startInfluence(const GovRules& r, int office) { return r.inflStart[std::size_t(std::clamp(office, 0, 3))]; }
}  // namespace

int govOffice(const World& w, EntityId sid, EntityId person) {
    return officeIn(w, govState(w), sid, person, govCouncil(w, sid));
}

double govInfluence(const World& w, EntityId person) {
    const GovState st = govState(w);
    auto it = st.influence.find(person);
    if (it != st.influence.end()) return it->second;
    const Character* c = w.character(person);
    return startInfluence(govRules(w.content()), c ? govOffice(w, c->status.settlement, person) : 0);
}

// --- the ladder -----------------------------------------------------------------------------

std::string govBody(const GovCulture& g, int office) { return office >= 2 || g.assembly.empty() ? "council" : "assembly"; }

GovLevel govLevel(const World& w, const Settlement&, const GovCulture& g, int office, const std::string& action) {
    const GovRules& r = govRules(w.content());
    const GovAction* a = r.action(action);
    GovLevel l;
    if (a && a->free) {
        l.k = "free";
        return l;
    }
    if (office >= 3) {
        if (has(g.decree, action)) {
            l.k = "decree";
            l.cost = r.decreeCost;
        } else {
            l.k = "prop";
            l.to = g.assembly.empty() ? "council" : "assembly";
            l.why = "gov.why.ruler_needs";
        }
        return l;
    }
    for (const auto* list : {&g.locks, &r.locks})
        for (const auto& lk : *list)
            if (lk.action == action && office < lk.below) {
                l.k = "lock";
                l.why = lk.why;
                return l;
            }
    if (office >= 1 && has(g.sphere, action)) {
        l.k = "order";
        l.cost = a && a->cost > 0 ? a->cost : r.orderCost;
        return l;
    }
    l.k = "prop";
    l.to = govBody(g, office);
    return l;
}

// --- zones ----------------------------------------------------------------------------------

std::vector<GovZone> govZones(const World& w, const Settlement& s) {
    const GovRules& r = govRules(w.content());
    std::vector<GovZone> out;
    for (std::size_t i = 0; i < s.zones.size(); ++i) {
        const auto& z = s.zones[i];
        GovZone g;
        g.index = int(i);
        g.kind = z.kind;
        g.type = !z.govType.empty() ? z.govType : zoneTypeOfKind(r, z.kind);
        if (g.type.empty()) continue;
        g.c = z.c;
        g.yaw = z.yaw;
        g.hw = z.hw;
        g.hd = z.hd;
        g.family = z.family;
        g.owner = !z.owner.empty() ? z.owner : z.family != kNone ? "family" : "";
        if (g.owner.empty() && z.kind == "field") {
            // a household's strip: its field stands in it
            for (EntityId oid : w.objectsOfType("field")) {
                const WorldObject* o = w.object(oid);
                if (o && o->ownerFamily != kNone && inside(z.c, z.yaw, z.hw, z.hd, o->pos)) {
                    g.owner = "family";
                    g.family = o->ownerFamily;
                    break;
                }
            }
        }
        if (g.owner.empty()) {
            const GovZoneType* t = r.zoneType(g.type);
            g.owner = t && !t->owner.empty() ? t->owner : "com";
        }
        out.push_back(std::move(g));
    }
    // the buildings round the settlement, by what they are for
    const double cell = w.content().build.cellM;
    const int base = int(s.zones.size());
    int bi = 0;
    for (const RoomBuilding& b : w.roomBuildings()) {
        const int idx = bi++;
        const Vec2 c{(b.x0 + b.x1) * 0.5 * cell, (b.y0 + b.y1) * 0.5 * cell};
        if (dist(c, s.center) > 600.0) continue;
        GovZone g;
        g.index = base + idx;
        g.building = true;
        g.kind = b.purpose;
        g.type = zoneTypeOfRoom(r, b.purpose);
        if (g.type.empty()) continue;
        g.c = c;
        g.hw = (b.x1 - b.x0) * 0.5 * cell;
        g.hd = (b.y1 - b.y0) * 0.5 * cell;
        EntityId fam = kNone;
        for (const auto& [pid, p] : w.pieces())
            if (p.built && p.x >= b.x0 && p.x < b.x1 && p.y >= b.y0 && p.y < b.y1) {
                fam = p.family;
                break;
            }
        if (fam != kNone && fam != s.id && std::find(s.families.begin(), s.families.end(), fam) != s.families.end()) {
            g.owner = "family";
            g.family = fam;
        } else {
            const GovZoneType* t = r.zoneType(g.type);
            g.owner = t && !t->owner.empty() ? t->owner : "com";
        }
        out.push_back(std::move(g));
    }
    return out;
}

GovLevel govZoneLevel(const World& w, const Settlement& s, const GovCulture& g, const GovZone& z, EntityId person, int office) {
    GovLevel l;
    const Character* c = w.character(person);
    if (z.owner == "family") {
        if (c && c->status.family == z.family) l.k = "free";
        else {
            l.k = "lock";
            l.why = "gov.lock.private";
        }
        return l;
    }
    const GovZoneType* t = govRules(w.content()).zoneType(z.type);
    const std::string action = t ? t->action : z.type;
    l = govLevel(w, s, g, office, action);
    if (l.k == "free") {   // one's own is free; the common land of that kind is the body's
        l.k = office >= 3 ? "decree" : "prop";
        l.to = office >= 3 ? "" : govBody(g, office);
        l.cost = office >= 3 ? govRules(w.content()).decreeCost : 0;
    }
    return l;
}

// --- votes ----------------------------------------------------------------------------------

namespace {

double leaning(const World& w, const Character& voter, const GovProposal& p, const GovCulture& g, std::string& why) {
    if (voter.id == p.by) {
        why = "gov.why.self";
        return 1.0;
    }
    double s = 0;
    const Character* by = w.character(p.by);
    auto it = voter.relations.find(p.by);
    if (it != voter.relations.end()) {
        const Relation& r = it->second;
        s += r.affinity + r.trust + 0.5 * r.respect - r.enmity - 0.3 * r.fear;
    }
    bool kin = false;
    if (by && by->status.family != kNone && by->status.family == voter.status.family) kin = true;
    if (by && by->status.dynasty != kNone && by->status.dynasty == voter.status.dynasty) kin = true;
    if (kin) s += 0.3;
    auto cu = g.custom.find(p.action);
    const double custom = cu != g.custom.end() ? cu->second / 20.0 : 0.0;
    s += custom;
    if (kin) why = "gov.why.kin";
    else if (std::abs(custom) >= 0.3) why = custom > 0 ? "gov.why.custom_yes" : "gov.why.custom_no";
    else if (s > 0.15) why = "gov.why.friend";
    else if (s < -0.15) why = "gov.why.enemy";
    else why = "gov.why.undecided";
    return s;
}

}  // namespace

std::vector<GovVoter> govVoters(const World& w, const GovProposal& p) {
    std::vector<GovVoter> out;
    const Settlement* s = settlementOf(w, p.settlement);
    if (!s) return out;
    const GovCulture& g = govCulture(w, *s);
    const double th = govRules(w.content()).vote.stance;
    std::vector<EntityId> ids;
    if (p.body == "assembly") {
        for (EntityId fid : s->families) {
            auto f = w.families().find(fid);
            if (f == w.families().end()) continue;
            for (EntityId m : f->second.members) {
                const Character* c = w.character(m);
                if (c && member(w, p.settlement, *c) && c->body.lifeYears() >= 18) ids.push_back(m);
            }
        }
    } else ids = govCouncil(w, p.settlement);
    for (EntityId id : ids) {
        const Character* c = w.character(id);
        if (!c) continue;
        GovVoter v;
        v.id = id;
        auto cast = p.votes.find(id);
        if (cast != p.votes.end()) {
            v.cast = true;
            v.stance = cast->second > 0 ? 1 : -1;
            v.why = "gov.why.cast";
        } else {
            const double l = leaning(w, *c, p, g, v.why);
            v.stance = l > th ? 1 : l < -th ? -1 : 0;
        }
        out.push_back(std::move(v));
    }
    return out;
}

double govChance(const World& w, const GovProposal& p, std::vector<GovFactor>* factors) {
    const GovRules& r = govRules(w.content());
    const GovVoteRules& V = r.vote;
    const Settlement* s = settlementOf(w, p.settlement);
    if (!s) return V.min;
    const GovCulture& g = govCulture(w, *s);
    std::vector<GovFactor> fs;
    const double infl = govInfluence(w, p.by);
    fs.push_back({"gov.f.influence", std::round(std::min(V.influenceCap, infl / V.influenceDiv)), {{"n", int(std::round(infl))}}});
    double lean = 0;
    int n = 0;
    for (const GovVoter& v : govVoters(w, p)) {
        const Character* c = w.character(v.id);
        if (!c || v.id == p.by) continue;
        std::string why;
        const double custom = g.custom.count(p.action) ? g.custom.at(p.action) / 20.0 : 0.0;
        lean += std::clamp(leaning(w, *c, p, g, why) - custom, -1.0, 1.0);
        ++n;
    }
    if (n > 0) fs.push_back({"gov.f.relations", std::round(lean / n * V.relationK), Json::object()});
    if (auto cu = g.custom.find(p.action); cu != g.custom.end() && cu->second != 0)
        fs.push_back({g.customWhy.empty() ? "gov.f.custom" : g.customWhy, cu->second, Json::object()});
    if (s->unrest > 0.3) fs.push_back({"gov.f.unrest", std::round(-(s->unrest - 0.3) * 20.0), Json::object()});
    if (p.agit == 0 && p.by != mandateHolder(w, p.settlement)) fs.push_back({"gov.f.novelty", V.novelty, Json::object()});
    if (p.agit > 0) fs.push_back({"gov.f.agitation", p.agit * V.agitateGain, {{"n", p.agit}}});
    if (p.gifts > 0) fs.push_back({"gov.f.gifts", p.gifts * V.giftGain, {{"n", p.gifts}}});
    double cast = 0;
    for (const auto& [id, v] : p.votes) cast += v > 0 ? V.voteYes : V.voteNo;
    if (cast != 0) fs.push_back({"gov.f.votes", cast, {{"n", int(p.votes.size())}}});
    double sum = V.base;
    for (const auto& f : fs) sum += f.v;
    if (factors) *factors = std::move(fs);
    return std::clamp(std::round(sum), V.min, V.max);
}

// --- commands and the day -------------------------------------------------------------------

namespace {

void spend(GovState& st, const World& w, EntityId who, double v) {
    if (!st.influence.count(who)) st.influence[who] = govInfluence(w, who);
    st.influence[who] -= v;
}

// A zone becomes `type` (set) or a new one is laid out (new).
void applyZone(World& w, Settlement& s, const std::string& op, int zone, const std::string& type, double cx, double cy, double hw,
               double hd, EntityId family) {
    if (op == "new") {
        Settlement::Zone z{"gov:" + type, {cx, cy}, 0.0, std::max(2.0, hw), std::max(2.0, hd)};
        z.govType = type;
        if (family != kNone) {
            z.owner = "family";
            z.family = family;
        }
        s.zones.push_back(std::move(z));
    } else if (zone >= 0 && zone < int(s.zones.size())) {
        auto& z = s.zones[std::size_t(zone)];
        if (!type.empty()) z.govType = type;
        if (hw > 0 && hd > 0) {
            z.c = {cx, cy};
            z.hw = hw;
            z.hd = hd;
        }
    }
}

bool handleGov(World& w, Command& cmd) {
    const std::string& t = cmd.type;
    if (t.rfind("gov_", 0) != 0) return false;
    Character* actor = w.character(cmd.args.value("id", kNone));
    if (!actor || !actor->body.alive || actor->isAnimal()) {
        cmd.result = "rejected:no_such_character";
        return true;
    }
    auto sit = w.settlements().find(actor->status.settlement);
    if (sit == w.settlements().end()) {
        cmd.result = "rejected:no_settlement";
        return true;
    }
    Settlement& s = sit->second;
    const GovRules& r = govRules(w.content());
    const GovCulture& g = govCulture(w, s, cmd.args.value("gov", std::string()));
    GovState st = govState(w);
    const std::vector<EntityId> council = govCouncil(w, s.id);
    const int office = officeIn(w, st, s.id, actor->id, council);
    const int day = w.day();
    auto infl = [&](EntityId who) {
        auto it = st.influence.find(who);
        return it != st.influence.end() ? it->second : startInfluence(r, officeIn(w, st, s.id, who, council));
    };
    auto newProposal = [&](const std::string& action, const std::string& body) -> GovProposal& {
        GovProposal p;
        p.id = st.nextId++;
        p.action = action;
        p.body = body;
        p.by = actor->id;
        p.settlement = s.id;
        p.day = day;
        p.voteDay = day + r.vote.days;
        st.proposals.push_back(std::move(p));
        return st.proposals.back();
    };
    auto newOrder = [&](const std::string& action, const std::string& kind, int proposal) -> GovOrder& {
        GovOrder o;
        o.id = st.nextId++;
        o.action = action;
        o.kind = kind;
        o.by = actor->id;
        o.settlement = s.id;
        o.day = day;
        o.until = day + r.orderDays;
        o.proposal = proposal;
        st.orders.push_back(std::move(o));
        return st.orders.back();
    };
    const std::string action = cmd.args.value("action", std::string());

    if (t == "gov_order" || t == "gov_propose") {
        if (!r.action(action)) {
            cmd.result = "rejected:unknown_action";
            return true;
        }
        const GovLevel l = govLevel(w, s, g, office, action);
        if (l.k == "lock") {
            cmd.result = "rejected:locked";
            return true;
        }
        if (t == "gov_order") {
            if (l.k == "free") {
                cmd.result = "ok";
                return true;
            }
            if (l.k != "order" && l.k != "decree") {
                cmd.result = "rejected:not_in_office";
                return true;
            }
            if (infl(actor->id) < l.cost) {
                cmd.result = "rejected:no_influence";
                return true;
            }
            spend(st, w, actor->id, l.cost);
            newOrder(action, l.k, 0);
            w.chronicle("gov", {actor->id}, "chronicle.gov." + l.k, {{"who", actor->id}, {"gov", action}});
        } else {
            const std::string body = l.k == "prop" ? l.to : govBody(g, office);
            GovProposal& p = newProposal(action, body);
            w.chronicle("gov", {actor->id}, "chronicle.gov.proposed", {{"who", actor->id}, {"gov", action}});
            cmd.result = "ok";
        }
        saveGovState(w, st);
        return true;
    }
    if (t == "gov_zone") {
        const std::string op = cmd.args.value("op", std::string("set"));
        const std::string type = cmd.args.value("type", std::string());
        const GovZoneType* zt = r.zoneType(type);
        GovLevel l;
        int zone = -1;
        double cx = 0, cy = 0, hw = 0, hd = 0;
        const auto rect = cmd.args.value("rect", std::vector<double>{});
        if (rect.size() == 4) cx = rect[0], cy = rect[1], hw = rect[2], hd = rect[3];
        EntityId fam = kNone;
        if (op == "new") {
            if (!zt) {
                cmd.result = "rejected:unknown_zone_type";
                return true;
            }
            if (zt->action == "home") {   // one's own yard: only round one's own house
                l.k = "free";
                fam = actor->status.family;
            } else {
                GovZone gz;
                gz.type = type;
                gz.owner = zt->owner.empty() ? "com" : zt->owner;
                l = govZoneLevel(w, s, g, gz, actor->id, office);
            }
        } else {
            zone = cmd.args.value("zone", -1);
            const auto zs = govZones(w, s);
            const GovZone* z = nullptr;
            for (const auto& q : zs)
                if (q.index == zone) z = &q;
            if (!z) {
                cmd.result = "rejected:no_zone";
                return true;
            }
            if (z->building) {
                cmd.result = "rejected:building";   // a building changes by building
                return true;
            }
            l = govZoneLevel(w, s, g, *z, actor->id, office);
        }
        if (l.k == "lock") {
            cmd.result = "rejected:locked";
            return true;
        }
        if (l.k == "prop") {
            GovProposal& p = newProposal(zt ? zt->action : "fields", l.to.empty() ? govBody(g, office) : l.to);
            p.zoneOp = op;
            p.zoneType = type;
            p.zone = zone;
            p.cx = cx, p.cy = cy, p.hw = hw, p.hd = hd;
            w.chronicle("gov", {actor->id}, "chronicle.gov.proposed", {{"who", actor->id}, {"gov", p.action}});
            cmd.result = "ok";
        } else {
            if (infl(actor->id) < l.cost) {
                cmd.result = "rejected:no_influence";
                return true;
            }
            if (l.cost > 0) spend(st, w, actor->id, l.cost);
            applyZone(w, s, op, zone, type, cx, cy, hw, hd, fam);
            if (l.k != "free") {
                GovOrder& o = newOrder(zt ? zt->action : "fields", l.k, 0);
                o.zoneType = type;
                o.zone = op == "new" ? int(s.zones.size()) - 1 : zone;
            }
            cmd.result = "ok";
        }
        saveGovState(w, st);
        return true;
    }
    if (t == "gov_appoint") {
        if (office < 3) {
            cmd.result = "rejected:no_mandate";
            return true;
        }
        const EntityId to = cmd.args.value("to", kNone);
        const Character* c = w.character(to);
        if (!c || !member(w, s.id, *c)) {
            cmd.result = "rejected:not_of_the_colony";
            return true;
        }
        const int o = std::clamp(cmd.args.value("office", 1), 0, 1);
        if (o == 0) st.offices.erase(to);
        else {
            for (auto it = st.offices.begin(); it != st.offices.end();) {   // one holder of office 1 per settlement
                const Character* h = w.character(it->first);
                it = h && h->status.settlement == s.id ? st.offices.erase(it) : std::next(it);
            }
            st.offices[to] = o;
        }
        w.chronicle("office", {actor->id, to}, "chronicle.gov.appointed", {{"a", actor->id}, {"b", to}});
        saveGovState(w, st);
        return true;
    }
    // the proposal commands
    const int pid = cmd.args.value("proposal", 0);
    GovProposal* p = nullptr;
    for (auto& q : st.proposals)
        if (q.id == pid) p = &q;
    if (!p || p->settlement != s.id) {
        cmd.result = "rejected:no_proposal";
        return true;
    }
    if (p->state != "open") {
        cmd.result = "rejected:closed";
        return true;
    }
    if (t == "gov_vote") {
        GovProposal probe = *p;
        probe.votes.clear();
        bool may = false;
        for (const auto& v : govVoters(w, probe)) may = may || v.id == actor->id;
        if (!may) {
            cmd.result = "rejected:not_a_voter";
            return true;
        }
        p->votes[actor->id] = cmd.args.value("yes", true) ? 1 : -1;
    } else if (t == "gov_agitate" || t == "gov_gift" || t == "gov_withdraw") {
        if (p->by != actor->id) {
            cmd.result = "rejected:not_yours";
            return true;
        }
        if (t == "gov_withdraw") {
            p->state = "withdrawn";
            p->closedDay = day;
        } else if (t == "gov_agitate") {
            if (infl(actor->id) < r.vote.agitateCost) {
                cmd.result = "rejected:no_influence";
                return true;
            }
            spend(st, w, actor->id, r.vote.agitateCost);
            if (actor->body.stamina > 0 && actor->body.staminaMax > 0)
                actor->body.stamina = std::max(0.0, actor->body.stamina - actor->body.staminaMax * r.vote.agitateStamina);
            ++p->agit;
        } else {
            const int coins = int(std::round(r.vote.giftCoins));
            auto it = actor->inventory.find("coin");
            if (it == actor->inventory.end() || it->second < coins) {
                cmd.result = "rejected:no_coin";
                return true;
            }
            it->second -= coins;
            if (it->second <= 0) actor->inventory.erase(it);
            ++p->gifts;
        }
    } else {
        cmd.result = "rejected:unknown command";
        return true;
    }
    saveGovState(w, st);
    return true;
}

}  // namespace

void governanceDaily(World& w) {
    const GovRules& r = govRules(w.content());
    if (r.cultures.empty() && r.actions.empty()) return;
    GovState st = govState(w);
    const int day = w.day();
    bool changed = false;
    for (auto& [sid, s] : w.settlements()) {
        if (!s.full()) continue;
        const std::vector<EntityId> council = govCouncil(w, sid);
        // office 1 empty: the ruler names the eldest grown member outside the council
        bool held = false;
        for (const auto& [id, o] : st.offices) {
            const Character* c = w.character(id);
            held = held || (o >= 1 && c && member(w, sid, *c));
        }
        if (!held) {
            const Character* pick = nullptr;
            for (EntityId fid : s.families) {
                auto f = w.families().find(fid);
                if (f == w.families().end()) continue;
                for (EntityId m : f->second.members) {
                    const Character* c = w.character(m);
                    if (!c || !member(w, sid, *c) || c->body.lifeYears() < 18) continue;
                    if (std::find(council.begin(), council.end(), m) != council.end()) continue;
                    if (!pick || c->body.ageDays > pick->body.ageDays || (c->body.ageDays == pick->body.ageDays && c->id < pick->id)) pick = c;
                }
            }
            if (pick) {
                st.offices[pick->id] = 1;
                changed = true;
            }
        }
        // influence grows up to the office's cap
        for (EntityId fid : s.families) {
            auto f = w.families().find(fid);
            if (f == w.families().end()) continue;
            for (EntityId m : f->second.members) {
                const Character* c = w.character(m);
                if (!c || !member(w, sid, *c) || c->body.stage() == "child") continue;
                const int o = officeIn(w, st, sid, m, council);
                auto it = st.influence.find(m);
                const double now = it != st.influence.end() ? it->second : startInfluence(r, o);
                const double cap = r.inflCap[std::size_t(o)];
                const double next = now < cap ? std::min(cap, now + r.inflDaily[std::size_t(o)]) : now;
                if (it == st.influence.end() || next != now) {
                    st.influence[m] = next;
                    changed = true;
                }
            }
        }
    }
    // the council brings matters of its own, every npc_every days, by what the settlement lacks
    if (r.npcEvery > 0 && day % r.npcEvery == 0)
        for (auto& [sid, s] : w.settlements()) {
            if (!s.full()) continue;
            bool open = false;
            for (const auto& p : st.proposals) open = open || (p.settlement == sid && p.state == "open");
            if (open) continue;
            const std::vector<EntityId> council = govCouncil(w, sid);
            const Character* by = nullptr;
            for (EntityId id : council) {
                const Character* c = w.character(id);
                if (c && c->controller.kind != Controller::Kind::Player && id != mandateHolder(w, sid)) {
                    by = c;
                    break;
                }
            }
            if (!by) continue;
            const char* action = s.unrest > 0.35 ? "feast" : day - s.lastRaided < 30 ? "militia" : s.morale < 0.45 ? "store" : (day / r.npcEvery) % 2 ? "fields" : "graze";
            GovProposal p;
            p.id = st.nextId++;
            p.action = action;
            p.body = "council";
            p.by = by->id;
            p.settlement = sid;
            p.day = day;
            p.voteDay = day + r.vote.days;
            st.proposals.push_back(std::move(p));
            changed = true;
            w.chronicle("gov", {by->id}, "chronicle.gov.proposed", {{"who", by->id}, {"gov", std::string(action)}});
        }
    // votes due
    for (auto& p : st.proposals) {
        if (p.state != "open" || day < p.voteDay) continue;
        saveGovState(w, st);   // the chance reads the state as it stands
        const double ch = govChance(w, p);
        const double roll = double(mix(w.seed() ^ (std::uint64_t(p.id) * 0x2545F4914F6CDD1Dull)) % 10000) / 100.0;
        p.state = roll < ch ? "passed" : "failed";
        p.closedDay = day;
        changed = true;
        w.chronicle("gov", {p.by}, "chronicle.gov." + p.state, {{"who", p.by}, {"gov", p.action}});
        if (p.state != "passed") continue;
        auto sit = w.settlements().find(p.settlement);
        if (sit == w.settlements().end()) continue;
        if (!p.zoneOp.empty()) {
            const Character* by = w.character(p.by);
            const GovZoneType* zt = r.zoneType(p.zoneType);
            applyZone(w, sit->second, p.zoneOp, p.zone, p.zoneType, p.cx, p.cy, p.hw, p.hd,
                      zt && zt->action == "home" && by ? by->status.family : kNone);
        }
        GovOrder o;
        o.id = st.nextId++;
        o.action = p.action;
        o.kind = "passed";
        o.by = p.by;
        o.settlement = p.settlement;
        o.day = day;
        o.until = day + r.orderDays;
        o.proposal = p.id;
        o.zoneType = p.zoneType;
        o.zone = p.zone;
        st.orders.push_back(std::move(o));
    }
    // orders out of force; closed proposals kept a while for the window
    const auto before = st.orders.size() + st.proposals.size();
    st.orders.erase(std::remove_if(st.orders.begin(), st.orders.end(), [&](const GovOrder& o) { return day > o.until; }), st.orders.end());
    st.proposals.erase(std::remove_if(st.proposals.begin(), st.proposals.end(),
                                      [&](const GovProposal& p) { return p.state != "open" && day > p.closedDay + 30; }),
                       st.proposals.end());
    changed = changed || before != st.orders.size() + st.proposals.size();
    if (changed) saveGovState(w, st);
}

// --- acts (LR-328) -------------------------------------------------------------------------

namespace {
double affinityTo(const Character& c, EntityId other) {
    auto it = c.relations.find(other);
    return it == c.relations.end() ? 0.0 : it->second.affinity;
}
}  // namespace

bool govBack(World& w, Character& voter, const Character& proposer, std::string* why) {
    auto fail = [&](const char* k) {
        if (why) *why = k;
        return false;
    };
    const EntityId sid = voter.status.settlement;
    if (sid == kNone || !w.settlements().count(sid)) return fail("no_settlement");
    GovState st = govState(w);
    GovProposal* p = nullptr;
    for (auto& q : st.proposals)
        if (q.state == "open" && q.by == proposer.id && q.settlement == sid && (!p || q.id > p->id)) p = &q;
    if (!p) return fail("no_proposal");
    GovProposal probe = *p;
    probe.votes.clear();
    bool may = false;
    for (const auto& v : govVoters(w, probe)) may = may || v.id == voter.id;
    if (!may) return fail("not_a_voter");
    p->votes[voter.id] = 1;
    saveGovState(w, st);
    return true;
}

double govCoupChance(const World& w, const Character& doer, const Character& chief, std::vector<GovFactor>* factors) {
    const GovRules& r = govRules(w.content());
    const GovCoupRules& C = r.coup;
    auto sit = w.settlements().find(chief.status.settlement);
    if (sit == w.settlements().end()) return 0.0;
    const GovCulture& g = govCulture(w, sit->second);
    auto add = [&](const char* key, double v) {
        if (factors && std::abs(v) >= 0.5) factors->push_back({key, std::round(v), Json::object()});
        return v;
    };
    double s = add("gov.f.coup_base", C.base);
    s += add("gov.f.coup_custom", g.coup);
    s += add("gov.f.coup_influence", (govInfluence(w, doer.id) - govInfluence(w, chief.id)) * C.influenceK);
    double lean = 0;
    int n = 0;
    for (EntityId id : govCouncil(w, sit->first)) {
        if (id == doer.id || id == chief.id) continue;
        const Character* m = w.character(id);
        if (!m || !m->body.alive) continue;
        lean += std::clamp(affinityTo(*m, doer.id) - affinityTo(*m, chief.id), -1.0, 1.0);
        ++n;
    }
    if (n > 0) s += add("gov.f.coup_council", lean / n * C.councilK);
    return std::clamp(s, C.min, C.max) / 100.0;
}

bool govSeize(World& w, Character& doer, Character& chief, std::string* why) {
    const EntityId sid = doer.status.settlement;
    auto sit = w.settlements().find(sid);
    if (sit == w.settlements().end() || sit->second.chief != chief.id || chief.id == doer.id) {
        if (why) *why = "not_chief";
        return false;
    }
    const double p = govCoupChance(w, doer, chief);
    Rng rng = w.rng(doer.id, "coup");
    if (rng.uniform() >= p) {
        if (why) *why = "failed";
        w.remember(chief, MemoryEntry{0, "coup_foiled", {doer.id}, kNone, -0.6, 0.0, "seen", 1.0});
        w.chronicle("coup_failed", {doer.id, chief.id}, "chronicle.coup_failed", {{"a", doer.id}, {"b", chief.id}, {"settlement", sid}});
        return false;
    }
    for (const auto& r : w.content().config.rights) chief.status.rights.erase(r);
    sit->second.chief = doer.id;
    for (const auto& r : w.content().config.rights) doer.status.rights.insert(r);
    w.remember(chief, MemoryEntry{0, "deposed", {doer.id}, kNone, -0.9, 0.0, "seen", 1.0});
    w.chronicle("coup", {doer.id, chief.id}, "chronicle.coup", {{"a", doer.id}, {"b", chief.id}, {"settlement", sid}});
    return true;
}

void installGovernance(World& w) {
    w.addCommandHandler(handleGov);
    static const bool once = [] {
        addRealmHook([](World& w, RealmState&) { governanceDaily(w); });
        return true;
    }();
    (void)once;
    // a new world: the government is seated at once (office 1 named, the council's first matter)
    const Json* st = static_cast<const World&>(w).moduleState("gov");
    if ((!st || st->is_null()) && !w.settlements().empty()) governanceDaily(w);
}

}  // namespace lr::sim

// LR-186: the settlement window's JSON (settle2d.hpp).
#include "client2d/settle2d.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <set>

#include "sim/building.hpp"
#include "sim/content.hpp"
#include "sim/data_fs.hpp"
#include "sim/governance.hpp"
#include "sim/loc.hpp"
#include "sim/rooms.hpp"

namespace lr::client2d {

using namespace lr::sim;

namespace {

std::string L(const ViewText& t, const std::string& key, const Json& args = Json::object()) {
    if (key.empty()) return "";
    if (t.loc && t.loc->has(t.lang, key)) return t.loc->text(t.lang, key, args);
    return key;
}
std::string num0(double v) { return std::to_string(int(std::lround(v))); }
std::string signed0(double v) {
    const long n = std::lround(v);
    return (n > 0 ? "+" : n < 0 ? "−" : "") + std::to_string(std::labs(n));
}

struct Words {   // the culture's names of power, in the game's language
    std::string ruler, council, assembly, water, rulerName;
    Json args() const { return {{"ruler", ruler}, {"council", council}, {"assembly", assembly}, {"water", water}, {"ruler_name", rulerName}}; }
    std::string body(const std::string& b) const { return b == "assembly" && !assembly.empty() ? assembly : council; }
};

std::string nameOf(const World& w, EntityId id) {
    const Character* c = w.person(id);
    return c ? c->name : std::string();
}

const Json& blueprints(const World& w) {
    static Json cache;
    static std::string key;
    const std::string k = data::cacheKey(w.content().dir);
    if (k != key) {
        key = k;
        try {
            cache = data::readJsonOr((std::filesystem::path(w.content().dir) / "blueprints.json").string(), Json::object());
        } catch (...) {
            cache = Json::object();
        }
    }
    return cache;
}

// a member array of a lasting JSON, by reference (an empty one when missing)
const Json& arr(const Json& j, const char* k) {
    static const Json kEmpty = Json::array();
    return j.is_object() && j.contains(k) && j[k].is_array() ? j[k] : kEmpty;
}

const Json* furnitureDef(const Json& bp, const std::string& id) {
    for (const auto& f : arr(bp, "furniture"))
        if (f.value("id", std::string()) == id) return &f;
    return nullptr;
}

std::string levelMeta(const ViewText& t, const GovLevel& l, const Words& wd) {
    if (l.k == "free") return L(t, "ui2d.st.meta.free");
    if (l.k == "order") return L(t, "ui2d.st.meta.order", {{"n", l.cost}});
    if (l.k == "decree") return L(t, "ui2d.st.meta.decree", {{"n", l.cost}});
    if (l.k == "prop") return L(t, "ui2d.st.meta.prop", {{"body", wd.body(l.to)}});
    return L(t, l.why, wd.args());
}

}  // namespace

Json settleJson(const World& w, const ViewText& t, EntityId viewer, int officeTry, const std::string& gov) {
    const Character* me = w.character(viewer);
    EntityId sid = me ? me->status.settlement : kNone;
    if (sid == kNone || !w.settlements().count(sid))
        for (const auto& [id, s] : w.settlements())
            if (s.full()) {
                sid = id;
                break;
            }
    auto sit = w.settlements().find(sid);
    if (sit == w.settlements().end()) return nullptr;
    const Settlement& s = sit->second;
    const GovRules& R = govRules(w.content());
    const GovCulture& g = govCulture(w, s, gov);
    const GovState st = govState(w);
    const int day = w.day();
    const int officeReal = me ? govOffice(w, sid, viewer) : 0;
    const int office = officeTry >= 0 && officeTry <= 3 ? officeTry : officeReal;
    const EntityId chief = mandateHolder(w, sid);
    Words wd{L(t, g.ruler), L(t, g.council), g.assembly.empty() ? std::string() : L(t, g.assembly), L(t, g.water), nameOf(w, chief)};
    const Json A = wd.args();

    Json j = {{"id", sid}, {"name", s.name}, {"culture", g.id}, {"me", viewer}, {"hero", me ? me->name : std::string()}};
    j["gov_type"] = L(t, g.govType);
    j["about"] = L(t, g.about);
    j["office"] = office;
    j["office_real"] = officeReal;
    Json offs = Json::array();
    for (int i = 0; i < 4; ++i) offs.push_back(L(t, g.offices[std::size_t(i)]));
    j["offices"] = offs;
    j["office_name"] = offs[std::size_t(office)];
    const std::string body = govBody(g, office);
    j["office_note"] = L(t, "ui2d.st.note." + std::to_string(office), {{"body", wd.body(body)}, {"council", wd.council}});
    j["influence"] = int(std::floor(me ? govInfluence(w, viewer) : 0));
    j["ruler_t"] = wd.ruler;
    j["council_t"] = wd.council;
    j["assembly_t"] = wd.assembly;

    // --- the overview: power, people, stores, mood, what is going on ---------------------------
    const std::vector<EntityId> council = govCouncil(w, sid);
    int friends = 0;
    for (EntityId id : council) {
        const Character* c = w.character(id);
        if (!c || !me || id == viewer) continue;
        auto it = c->relations.find(viewer);
        if (it != c->relations.end() && it->second.affinity + it->second.trust - it->second.enmity > 0.15) ++friends;
    }
    std::string rulerD = L(t, "ui2d.st.ruler_far");
    if (me && chief != kNone && chief != viewer) {
        const Character* c = w.character(chief);
        if (c) {
            auto it = c->relations.find(viewer);
            const double v = it != c->relations.end() ? it->second.affinity + it->second.trust - it->second.enmity : 0.0;
            rulerD = L(t, v > 0.15 ? "ui2d.st.ruler_friend" : v < -0.15 ? "ui2d.st.ruler_foe" : "ui2d.st.ruler_far");
        }
    } else if (chief == viewer && me) rulerD = L(t, "ui2d.st.ruler_you");
    int adults = 0;
    std::vector<const Character*> people;
    for (EntityId fid : s.families) {
        auto f = w.families().find(fid);
        if (f == w.families().end()) continue;
        for (EntityId m : f->second.members) {
            const Character* c = w.character(m);
            if (!c || !c->body.alive || c->isAnimal()) continue;
            people.push_back(c);
            adults += c->body.lifeYears() >= 18;
        }
    }
    j["powers"] = Json::array({
        {{"icon", "crown"}, {"n", wd.ruler + ": " + (wd.rulerName.empty() ? L(t, "ui2d.st.nobody") : wd.rulerName)}, {"d", rulerD}},
        {{"icon", "people"}, {"n", wd.council}, {"d", L(t, "ui2d.st.council_d", {{"n", int(council.size())}, {"k", friends}})}},
        {{"icon", "talk"},
         {"n", wd.assembly.empty() ? L(t, "ui2d.st.no_assembly") : wd.assembly},
         {"d", wd.assembly.empty() ? L(t, "ui2d.st.no_assembly_d", A) : L(t, "ui2d.st.assembly_d", {{"n", adults}})}},
    });
    int freeN = 0, strangers = 0, deps = 0;
    std::set<EntityId> fams;
    for (const Character* c : people) {
        fams.insert(c->status.family);
        if (c->captivity.held() || c->status.role == "slave" || c->status.role == "servant") ++deps;
        else if (!s.culture.empty() && !c->culture.empty() && c->culture != s.culture) ++strangers;
        else ++freeN;
    }
    j["people"] = {{"n", int(people.size())}, {"families", int(fams.size())}, {"free", freeN}, {"strangers", strangers}, {"deps", deps}};
    // the stores: the households' stocks against the heads they must feed
    std::set<EntityId> famSet(s.families.begin(), s.families.end());
    Json stores = Json::array();
    double grainDays = -1;
    for (const auto& gs : R.stores) {
        double have = 0;
        for (const auto& [oid, o] : w.objects())
            if (o.ownerFamily != kNone && famSet.count(o.ownerFamily))
                for (const auto& it : gs.items)
                    if (auto f = o.stock.find(it); f != o.stock.end()) have += f->second;
        const double need = std::max(1.0, people.size() * gs.perHead);
        const double pct = std::clamp(have / need, 0.0, 1.0);
        if (grainDays < 0) grainDays = people.empty() ? 0 : have / std::max<std::size_t>(1, people.size()) * 10.0;
        stores.push_back({{"icon", gs.icon}, {"n", L(t, gs.name)}, {"pct", pct}, {"v", L(t, "ui2d.st.units", {{"n", int(have)}})}});
    }
    j["stores"] = stores;
    Json moods = Json::array();
    double mood = 0;
    auto moodRow = [&](const std::string& key, double v, const Json& a = Json::object()) {
        moods.push_back({{"n", L(t, key, a)}, {"v", v}});
        mood += v;
    };
    if (s.unrest > 0.25) moodRow("ui2d.st.mood.unrest", -std::round(s.unrest * 20));
    if (day - s.lastRaided < 30) moodRow("ui2d.st.mood.raided", -10);
    if (grainDays >= 0) moodRow(grainDays < 20 ? "ui2d.st.mood.hungry" : "ui2d.st.mood.fed", grainDays < 20 ? -8 : 6);
    int openN = 0;
    for (const auto& p : st.proposals) openN += p.settlement == sid && p.state == "open";
    if (openN > 0) moodRow("ui2d.st.mood.disputes", -2.0 * openN, {{"n", openN}});
    if (s.morale > 0.6) moodRow("ui2d.st.mood.spirit", std::round((s.morale - 0.5) * 20));
    const double moodV = std::clamp(0.5 + mood / 60.0, 0.0, 1.0);
    j["mood"] = {{"v", moodV},
                 {"word", L(t, moodV < 0.35 ? "ui2d.st.mood.w_bad" : moodV < 0.55 ? "ui2d.st.mood.w_uneasy" : "ui2d.st.mood.w_good")},
                 {"items", moods}};

    // --- the ladder ---------------------------------------------------------------------------
    std::map<std::string, Json> col;
    for (const char* k : {"free", "order", "prop", "decree", "lock"}) col[k] = Json::array();
    for (const auto& a : R.actions) {
        const GovLevel l = govLevel(w, s, g, office, a.id);
        Json it = {{"id", a.id}, {"n", L(t, a.name, A)}, {"icon", l.k == "lock" ? "lock" : a.icon}, {"m", levelMeta(t, l, wd)}, {"k", l.k}};
        col[l.k].push_back(std::move(it));
    }
    Json ladder = Json::array();
    const std::string sphere = L(t, g.offices[1]);
    ladder.push_back({{"k", "free"}, {"step", "I"}, {"n", L(t, "ui2d.st.lad.free")}, {"d", L(t, "ui2d.st.lad.free_d")}, {"items", col["free"]}});
    ladder.push_back({{"k", "order"},
                      {"step", "II"},
                      {"n", L(t, "ui2d.st.lad.order")},
                      {"d", L(t, office >= 1 ? "ui2d.st.lad.order_d" : "ui2d.st.lad.order_none", {{"office", sphere}})},
                      {"items", col["order"]}});
    Json props = col["prop"];
    for (const auto& x : col["lock"]) props.push_back(x);
    ladder.push_back({{"k", "prop"}, {"step", "III"}, {"n", L(t, "ui2d.st.lad.prop")}, {"d", L(t, "ui2d.st.lad.prop_d", {{"body", wd.body(body)}})}, {"items", props}});
    Json decrees = col["decree"];
    if (office != 3) decrees.push_back({{"id", ""}, {"n", L(t, "ui2d.st.lad.unavailable")}, {"icon", "lock"}, {"m", L(t, "ui2d.st.lad.need_office", {{"office", L(t, g.offices[3])}})}, {"k", "lock"}});
    ladder.push_back({{"k", "decree"},
                      {"step", "IV"},
                      {"n", L(t, "ui2d.st.lad.decree")},
                      {"d", L(t, office == 3 ? "ui2d.st.lad.decree_d" : "ui2d.st.lad.decree_none", A)},
                      {"items", decrees},
                      {"off", office != 3}});
    j["ladder"] = ladder;

    // --- zones --------------------------------------------------------------------------------
    const auto zones = govZones(w, s);
    Json zj = Json::array();
    double x0 = s.center.x - 60, y0 = s.center.y - 40, x1 = s.center.x + 60, y1 = s.center.y + 40;
    std::map<std::string, int> typeN;
    for (const auto& z : zones) {
        const GovZoneType* zt = R.zoneType(z.type);
        const double r = std::max(z.hw, z.hd) * (std::abs(std::sin(z.yaw)) > 0.2 ? 1.0 : 0.0);
        const double hw = r > 0 ? r : z.hw, hd = r > 0 ? r : z.hd;
        if (dist(z.c, s.center) > 500) continue;
        x0 = std::min(x0, z.c.x - hw), x1 = std::max(x1, z.c.x + hw), y0 = std::min(y0, z.c.y - hd), y1 = std::max(y1, z.c.y + hd);
        ++typeN[z.type];
        std::string own = z.owner, ownT;
        if (z.owner == "family") {
            own = me && me->status.family == z.family ? "me" : "rival";
            auto f = w.families().find(z.family);
            ownT = f != w.families().end() ? f->second.name : L(t, "ui2d.st.own.family");
            if (own == "me") ownT = L(t, "ui2d.st.own.mine", {{"name", ownT}});
        } else if (z.owner == "ruler") ownT = wd.ruler + (wd.rulerName.empty() ? "" : " " + wd.rulerName);
        else ownT = L(t, "ui2d.st.own." + z.owner);
        const std::string tname = zt ? L(t, zt->name) : z.type;
        std::string name = z.building ? L(t, "room." + z.kind) : L(t, "ui2d.st.zkind." + (z.kind.rfind("work:", 0) == 0 ? std::string("work") : z.kind));
        if (name.rfind("ui2d.", 0) == 0 || name.rfind("room.", 0) == 0) name = tname;
        if (z.owner == "family") {
            auto f = w.families().find(z.family);
            if (f != w.families().end()) name += ": " + f->second.name;
        }
        const GovLevel l = govZoneLevel(w, s, g, z, viewer, office);
        std::string right, why, btn;
        if (l.k == "free") right = L(t, "ui2d.st.r.free"), why = L(t, "ui2d.st.r.free_d"), btn = L(t, "ui2d.st.btn.edit");
        else if (l.k == "order") right = L(t, "ui2d.st.r.order", {{"n", l.cost}}), why = L(t, "ui2d.st.r.order_d"), btn = L(t, "ui2d.st.btn.edit");
        else if (l.k == "decree") right = L(t, "ui2d.st.r.decree"), why = L(t, "ui2d.st.r.decree_d"), btn = L(t, "ui2d.st.btn.edit");
        else if (l.k == "prop") right = L(t, "ui2d.st.r.prop"), why = L(t, "ui2d.st.r.prop_d", {{"body", wd.body(l.to)}}), btn = L(t, "ui2d.st.btn.propose");
        else right = L(t, "ui2d.st.r.lock"), why = L(t, l.why, {{"owner", ownT}, {"body", wd.body(body)}, {"ruler", wd.ruler}, {"council", wd.council}}), btn = L(t, "ui2d.st.btn.suit");
        const double area = z.hw * z.hd * 4.0;
        zj.push_back({{"i", z.index}, {"type", z.type}, {"tname", tname}, {"colour", zt ? zt->colour : "#888888"}, {"name", name},
                      {"own", own}, {"owner", ownT}, {"x", z.c.x}, {"y", z.c.y}, {"hw", hw}, {"hd", hd}, {"building", z.building},
                      {"area", L(t, "ui2d.st.area", {{"n", int(std::lround(area))}})},
                      {"use", z.building ? L(t, "room." + z.kind) : L(t, "ui2d.st.use." + z.type)},
                      {"k", l.k}, {"right", right}, {"why", why}, {"btn", btn}});
    }
    j["zones"] = zj;
    j["area"] = {x0 - 10, y0 - 10, x1 + 10, y1 + 10};
    Json roads = Json::array();
    for (std::size_t i = 0; i < s.roads.size(); ++i) {
        Json line = Json::array();
        for (const Vec2& p : s.roads[i]) line.push_back({p.x, p.y});
        roads.push_back({{"w", i < s.roadWidth.size() ? s.roadWidth[i] : 3.0}, {"pts", line}});
    }
    j["roads"] = roads;
    j["square"] = {s.square.x, s.square.y, s.squareR};
    Json zt = Json::array();
    for (const auto& ty : R.zoneTypes) {
        GovLevel l;
        if (ty.action == "home") l.k = "free";
        else {
            GovZone gz;
            gz.type = ty.id;
            gz.owner = ty.owner.empty() ? "com" : ty.owner;
            l = govZoneLevel(w, s, g, gz, viewer, office);
        }
        const bool draw = l.k == "free" || l.k == "order" || l.k == "decree";
        const std::string mode = l.k == "lock" ? L(t, "ui2d.st.zt.lock") : l.k == "order" ? L(t, "ui2d.st.zt.order")
                                : l.k == "decree" ? L(t, "ui2d.st.zt.decree") : draw ? L(t, "ui2d.st.zt.draw") : L(t, "ui2d.st.zt.prop");
        zt.push_back({{"id", ty.id}, {"n", L(t, ty.name)}, {"colour", ty.colour}, {"k", l.k}, {"draw", draw}, {"mode", mode},
                      {"why", l.k == "lock" ? L(t, l.why, A) : ty.action == "home" ? L(t, "ui2d.st.zt.home_tip") : ""},
                      {"count", typeN.count(ty.id) ? typeN[ty.id] : 0}});
    }
    j["ztypes"] = zt;

    // --- orders and proposals -----------------------------------------------------------------
    auto actName = [&](const std::string& a, const std::string& ztype) {
        const GovAction* ga = R.action(a);
        std::string n = ga ? L(t, ga->name, A) : a;
        if (!ztype.empty())
            if (const GovZoneType* ty = R.zoneType(ztype)) n = L(t, "ui2d.st.zone_change", {{"type", L(t, ty->name)}});
        return n;
    };
    auto actIcon = [&](const std::string& a) {
        const GovAction* ga = R.action(a);
        return ga ? ga->icon : std::string("scroll");
    };
    Json orders = Json::array();
    for (const auto& o : st.orders) {
        if (o.settlement != sid) continue;
        std::string by;
        if (o.kind == "decree") by = L(t, "ui2d.st.by.decree", {{"ruler", wd.ruler}, {"name", nameOf(w, o.by)}});
        else if (o.kind == "passed") by = L(t, "ui2d.st.by.passed", {{"name", nameOf(w, o.by)}});
        else by = L(t, o.by == viewer ? "ui2d.st.by.mine" : "ui2d.st.by.order", {{"name", nameOf(w, o.by)}, {"office", sphere}});
        const double span = std::max(1, o.until - o.day);
        orders.push_back({{"icon", actIcon(o.action)}, {"n", actName(o.action, o.zoneType)}, {"by", by},
                          {"due", L(t, "ui2d.st.days_left", {{"n", std::max(0, o.until - day)}})}, {"pct", std::clamp((day - o.day) / span, 0.0, 1.0)}});
    }
    j["orders"] = orders;
    j["no_orders"] = orders.empty() ? L(t, office == 0 ? "ui2d.st.no_orders0" : "ui2d.st.no_orders") : "";
    Json pj = Json::array();
    std::vector<const GovProposal*> ps;
    for (const auto& p : st.proposals)
        if (p.settlement == sid) ps.push_back(&p);
    std::stable_sort(ps.begin(), ps.end(), [](const GovProposal* a, const GovProposal* b) { return (a->state == "open") > (b->state == "open"); });
    for (const GovProposal* p : ps) {
        std::vector<GovFactor> fs;
        const double ch = govChance(w, *p, &fs);
        const auto voters = govVoters(w, *p);
        int ys = 0, us = 0;
        bool canVote = false;
        int myVote = 0;
        for (const auto& v : voters) {
            ys += v.stance > 0, us += v.stance == 0;
            if (v.id == viewer) canVote = true, myVote = v.cast ? v.stance : 0;
        }
        Json factors = Json::array();
        for (const auto& f : fs) {
            Json fa = f.args;
            for (auto& [k, v] : A.items()) fa[k] = v;
            factors.push_back({{"n", L(t, f.key, fa)}, {"v", signed0(f.v)}, {"good", f.v > 0}});
        }
        // the voters shown: those who already cast, then the council by office, up to show_voters
        std::vector<GovVoter> shown = voters;
        std::stable_sort(shown.begin(), shown.end(), [&](const GovVoter& a, const GovVoter& b) {
            return govOffice(w, sid, a.id) > govOffice(w, sid, b.id);
        });
        if (int(shown.size()) > R.vote.showVoters) shown.resize(std::size_t(R.vote.showVoters));
        Json vs = Json::array();
        for (const auto& v : shown) {
            const int o = govOffice(w, sid, v.id);
            std::string n = nameOf(w, v.id);
            if (o >= 2 && v.id != chief) n = L(t, "ui2d.st.elder", {{"name", n}});
            if (v.id == chief) n = wd.ruler + " " + n;
            vs.push_back({{"n", n}, {"s", v.stance}, {"why", L(t, v.why)}});
        }
        std::string due = p->state == "open" ? L(t, "ui2d.st.vote_in", {{"n", std::max(0, p->voteDay - day)}}) : L(t, "ui2d.st.state." + p->state);
        const double tot = std::max<std::size_t>(1, voters.size());
        pj.push_back({{"id", p->id}, {"n", actName(p->action, p->zoneType)}, {"icon", actIcon(p->action)},
                      {"by", p->by == viewer ? L(t, "ui2d.st.you", {{"name", nameOf(w, p->by)}}) : nameOf(w, p->by)},
                      {"to", wd.body(p->body)}, {"due", due}, {"state", p->state}, {"ch", ch}, {"mine", p->by == viewer},
                      {"yes", ys / tot}, {"und", us / tot}, {"factors", factors}, {"votes", vs}, {"can_vote", canVote && p->by != viewer},
                      {"my_vote", myVote}, {"agit", p->agit}});
    }
    j["props"] = pj;
    j["cost"] = {{"agitate", int(R.vote.agitateCost)}, {"gift", int(R.vote.giftCoins)}, {"agit_gain", int(R.vote.agitateGain)}};
    Json evs = Json::array();
    for (const GovProposal* p : ps) {
        if (p->state != "open" || evs.size() >= 2) continue;
        evs.push_back({{"icon", actIcon(p->action)}, {"n", actName(p->action, p->zoneType)},
                       {"d", L(t, "ui2d.st.ev.vote", {{"by", nameOf(w, p->by)}, {"body", wd.body(p->body)}, {"n", std::max(0, p->voteDay - day)}})},
                       {"a", L(t, "ui2d.st.ev.to_vote")}, {"tab", "orders"}, {"col", "warn"}, {"prop", p->id}});
    }
    if (s.unrest > 0.35)
        evs.push_back({{"icon", "eye"}, {"n", L(t, "ui2d.st.ev.unrest")}, {"d", L(t, "ui2d.st.ev.unrest_d")}, {"a", L(t, "ui2d.st.ev.to_rights")}, {"tab", "rights"}, {"col", "bad"}});
    if (grainDays >= 0 && grainDays < 20)
        evs.push_back({{"icon", "sack"}, {"n", L(t, "ui2d.st.ev.hunger")}, {"d", L(t, "ui2d.st.ev.hunger_d")}, {"a", L(t, "ui2d.st.ev.to_zones")}, {"tab", "zones"}, {"col", "bad"}});
    if (evs.size() < 4) {   // the latest of the chronicle round the settlement
        const Json log = chronicleJson(w, t, 0, 60);
        const auto& list = log.value("list", Json::array());
        std::set<EntityId> folk;
        for (const Character* c : people) folk.insert(c->id);
        for (auto it = list.rbegin(); it != list.rend() && evs.size() < 4; ++it) {
            bool ours = false;
            for (const auto& wv : it->value("who", Json::array()))
                if (wv.is_number_integer() && folk.count(wv.get<EntityId>())) ours = true;
            if (!ours || it->value("text", std::string()).empty()) continue;
            evs.push_back({{"icon", it->value("type", std::string()) == "gov" ? "scroll" : "eye"}, {"n", L(t, "ui2d.st.ev.news")},
                           {"d", it->value("text", std::string())}, {"a", L(t, "ui2d.st.ev.to_journal")}, {"tab", ""}, {"col", "magic"}});
        }
    }
    j["events"] = evs;

    // --- the build tab ------------------------------------------------------------------------
    const Json& bp = blueprints(w);
    Json bps = Json::array(), furn = Json::array();
    for (const auto& f : bp.value("furniture", Json::array()))
        furn.push_back({{"id", f.value("id", std::string())}, {"n", L(t, f.value("name", std::string()))}, {"icon", f.value("icon", std::string())}});
    for (const auto& b : bp.value("blueprints", Json::array())) {
        std::string req;
        const Json needs = b.value("needs", Json::object());
        for (const auto& [k, mm] : needs.items()) {
            const Json* fd = furnitureDef(bp, k);
            const std::string fn = fd ? L(t, fd->value("name", std::string())) : k;
            const int mn = mm.is_array() && !mm.empty() ? mm[0].get<int>() : 0, mx = mm.is_array() && mm.size() > 1 ? mm[1].get<int>() : 99;
            const std::string part = mx == 0 ? L(t, "ui2d.st.bp.without", {{"what", fn}}) : mn > 1 ? fn + " ×" + std::to_string(mn) : fn;
            req += (req.empty() ? "" : ", ") + part;
        }
        bps.push_back({{"id", b.value("id", std::string())}, {"n", L(t, b.value("name", std::string()))}, {"req", L(t, "ui2d.st.bp.needs", {{"what", req}})},
                       {"preset", b.value("preset", Json::object())}});
    }
    // the household's raising: its pieces by stage
    std::map<std::string, std::pair<int, int>> stage;   // stage -> built, all
    const BuildCatalog& cat = w.content().build;
    if (me && me->status.family != kNone)
        for (const auto& [pid, p] : w.pieces()) {
            if (p.family != me->status.family) continue;
            const BuildPieceDef* d = cat.find(p.kind);
            const std::string sl = d ? d->slot : "";
            const std::string k = sl == "roof" ? "roof" : sl == "edge" ? "walls" : sl == "thing" ? "furnish" : "base";
            ++stage[k].second;
            stage[k].first += p.built;
        }
    Json stages = Json::array();
    const bool any = !stage.empty();
    stages.push_back({{"n", L(t, "ui2d.st.stage.mark")}, {"pct", any ? 1.0 : 0.0}});
    for (const char* k : {"base", "walls", "roof", "furnish"}) {
        const auto it = stage.find(k);
        stages.push_back({{"n", L(t, std::string("ui2d.st.stage.") + k)}, {"pct", it == stage.end() || it->second.second == 0 ? 0.0 : double(it->second.first) / it->second.second}});
    }
    std::string builders;
    std::string ask;
    if (me && me->status.family != kNone) {
        auto f = w.families().find(me->status.family);
        if (f != w.families().end())
            for (EntityId m : f->second.members) {
                const Character* c = w.character(m);
                if (!c || !c->body.alive || c->body.lifeYears() < 14) continue;
                builders += (builders.empty() ? "" : ", ") + c->name;
            }
        // kin of the dynasty outside the household: ask them (the chance by how they feel)
        for (const auto& [cid, c] : w.characters()) {
            if (!c.body.alive || c.isAnimal() || c.status.dynasty == kNone || c.status.dynasty != me->status.dynasty || c.status.family == me->status.family ||
                c.body.lifeYears() < 18)
                continue;
            auto it = c.relations.find(viewer);
            const double v = it != c.relations.end() ? it->second.affinity + it->second.trust : 0.0;
            ask = L(t, "ui2d.st.ask", {{"name", c.name}, {"n", int(std::clamp(35.0 + v * 40.0, 5.0, 95.0))}});
            break;
        }
    }
    j["build"] = {{"bps", bps}, {"furn", furn}, {"grid", bp.value("grid", Json::array({12, 9}))}, {"door", bp.value("door", -1)},
                  {"window", bp.value("window", -1)}, {"stages", stages},
                  {"builders", L(t, "ui2d.st.builders", {{"names", builders.empty() ? L(t, "ui2d.st.nobody") : builders}}) + (ask.empty() ? "" : " · " + ask)}};
    return j;
}

Json settleRoomJson(const World& w, const ViewText& t, const Json& q) {
    const Json& bp = blueprints(w);
    const RoomCatalog& rules = w.content().rooms;
    std::map<std::string, int> cnt;
    std::vector<std::string> things;
    int total = 0;
    const Json placed = q.value("placed", Json::object());
    for (const auto& [cell, f] : placed.items()) {
        if (!f.is_string()) continue;
        const Json* fd = furnitureDef(bp, f.get<std::string>());
        if (!fd) continue;
        ++cnt[f.get<std::string>()];
        ++total;
        things.push_back(fd->value("object", std::string()));
    }
    const std::string type = roomType(rules, things, true);
    const bool fallback = type == rules.closedFallback || type == rules.openFallback;
    std::string name = fallback ? L(t, total ? "ui2d.st.room.none" : "ui2d.st.room.empty") : L(t, "room." + type);
    std::string desc = fallback ? L(t, total ? "ui2d.st.room.none_d" : "ui2d.st.room.empty_d") : L(t, "ui2d.st.room_d." + type);
    if (desc.rfind("ui2d.", 0) == 0) desc.clear();
    const Json* b = nullptr;
    for (const auto& x : arr(bp, "blueprints"))
        if (x.value("id", std::string()) == q.value("bp", std::string())) b = &x;
    bool match = false, allMet = true;
    Json reqs = Json::array();
    if (b) {
        for (const auto& r : b->value("rooms", Json::array())) match = match || (r.is_string() && r.get<std::string>() == type);
        const Json needs = b->value("needs", Json::object());
        for (const auto& [k, mm] : needs.items()) {
            const Json* fd = furnitureDef(bp, k);
            const std::string fn = fd ? L(t, fd->value("name", std::string())) : k;
            const int mn = mm.is_array() && !mm.empty() ? mm[0].get<int>() : 0, mx = mm.is_array() && mm.size() > 1 ? mm[1].get<int>() : 99;
            const int have = cnt.count(k) ? cnt[k] : 0;
            const bool good = have >= mn && have <= mx;
            allMet = allMet && good;
            reqs.push_back({{"n", mx == 0 ? L(t, "ui2d.st.bp.without", {{"what", fn}}) : mn > 1 ? fn + " ×" + std::to_string(mn) : fn},
                            {"v", have}, {"good", good}});
        }
    }
    const auto grid = bp.value("grid", Json::array({12, 9}));
    const int gw = grid.size() > 0 ? grid[0].get<int>() : 12, gh = grid.size() > 1 ? grid[1].get<int>() : 9;
    const int space = std::max(0, (gw - 2) * (gh - 2));
    bool dirty = false;
    for (const auto& pair : bp.value("dirty", Json::array())) {
        bool all = pair.is_array() && !pair.empty();
        for (const auto& k : pair) all = all && k.is_string() && cnt.count(k.get<std::string>());
        dirty = dirty || all;
    }
    Json quality = Json::array({
        {{"n", L(t, "ui2d.st.q.space")}, {"v", L(t, space >= 50 ? "ui2d.st.q.space_big" : "ui2d.st.q.space_small", {{"n", space}})}, {"good", space >= 50 ? 1 : 0}},
        {{"n", L(t, "ui2d.st.q.light")}, {"v", L(t, "ui2d.st.q.light_one")}, {"good", 0}},
        {{"n", L(t, "ui2d.st.q.clean")}, {"v", L(t, dirty ? "ui2d.st.q.dirty" : "ui2d.st.q.tidy")}, {"good", dirty ? -1 : 1}},
    });
    return {{"type", type}, {"name", name}, {"d", desc}, {"purpose", !fallback}, {"match", match && allMet}, {"fits", match},
            {"reqs", reqs}, {"quality", quality}, {"count", total}};
}

}  // namespace lr::client2d

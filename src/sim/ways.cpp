#include "sim/ways.hpp"
#include "sim/lore.hpp"

#include <algorithm>
#include <filesystem>
#include <memory>
#include <mutex>
#include <set>

#include "sim/content.hpp"
#include "sim/culture.hpp"
#include "sim/data_fs.hpp"
#include "sim/governance.hpp"
#include "sim/history/histgen.hpp"
#include "sim/world.hpp"

namespace lr::sim {

namespace fs = std::filesystem;
using history::OJ;

namespace {

constexpr const char* kState = "ways";

struct GovCanon {
    std::string id;
    std::vector<std::string> belts, cultures;
    bool isDefault = false;
    std::map<std::string, std::string> orders;
};

struct Loaded {
    OrdersDef def;
    std::vector<GovCanon> govs;
};

std::vector<std::string> strs(const Json& j, const char* k) {
    std::vector<std::string> out;
    if (j.is_object() && j.contains(k) && j[k].is_array())
        for (const auto& x : j[k])
            if (x.is_string()) out.push_back(x.get<std::string>());
    return out;
}

std::map<std::string, std::string> smap(const Json& j) {
    std::map<std::string, std::string> out;
    if (j.is_object())
        for (auto it = j.begin(); it != j.end(); ++it)
            if (it.value().is_string()) out[it.key()] = it.value().get<std::string>();
    return out;
}

std::unique_ptr<Loaded> load(const fs::path& culture) {
    auto r = std::make_unique<Loaded>();
    try {
        const fs::path f = culture / "orders.json";
        if (data::exists(f)) {
            const Json j = data::readJson(f.string());
            for (const auto& sl : j.value("slots", Json::array())) {
                const std::string slot = sl.value("id", std::string());
                if (slot.empty()) continue;
                r->def.slots.push_back(slot);
                for (const auto& o : sl.value("options", Json::array())) {
                    OrderOption d;
                    d.slot = slot;
                    d.id = o.value("id", std::string());
                    if (o.contains("values") && o["values"].is_object())
                        for (auto it = o["values"].begin(); it != o["values"].end(); ++it)
                            if (it.value().is_number()) d.values[it.key()] = it.value().get<double>();
                    d.norms = o.value("norms", Json::object());
                    d.gov = o.value("gov", Json::object());
                    r->def.options[slot].push_back(std::move(d));
                }
            }
            r->def.loaded = true;
        }
        for (const fs::path& fp : data::listPaths(culture / "government")) {
            const Json j = data::readJson(fp.string());
            if (j.value("kind", std::string()) != "government") continue;
            GovCanon g;
            g.id = j.value("id", fp.stem().string());
            g.belts = strs(j, "belts");
            g.cultures = strs(j, "cultures");
            g.isDefault = j.value("default", false);
            g.orders = smap(j.value("orders", Json::object()));
            r->govs.push_back(std::move(g));
        }
    } catch (const std::exception&) {
        // a broken file leaves the orders empty (content validation reports it)
    }
    return r;
}

const Loaded& loaded(const Content& c) {
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<Loaded>> cache;
    static const Loaded kNone;
    if (c.dir.empty()) return kNone;
    std::lock_guard<std::mutex> lock(mu);
    const std::string key = data::cacheKey(c.dir);
    auto it = cache.find(key);
    if (it == cache.end()) it = cache.emplace(key, load(fs::path(c.dir).parent_path() / "culture")).first;
    return *it->second;
}

// a string field, "" when absent or null (value() throws on null)
template <class J> std::string sget(const J& j, const char* k) {
    return j.is_object() && j.contains(k) && j.at(k).is_string() ? j.at(k).template get<std::string>() : std::string();
}

bool has(const std::vector<std::string>& v, const std::string& x) { return std::find(v.begin(), v.end(), x) != v.end(); }

const GovCanon* govOf(const Loaded& L, const Content& c, const std::string& culture) {
    const GovCanon* dflt = nullptr;
    for (const auto& g : L.govs) {
        if (has(g.cultures, culture)) return &g;
        if (g.isDefault) dflt = &g;
    }
    const Json* cd = cultureData(c, culture);
    const std::string belt = cd ? cd->value("belt", std::string()) : std::string();
    if (!belt.empty())
        for (const auto& g : L.govs)
            if (has(g.belts, belt)) return &g;
    return dflt;
}

const GovCanon* govById(const Loaded& L, const std::string& id) {
    for (const auto& g : L.govs)
        if (g.id == id) return &g;
    return nullptr;
}

const Json* settlementState(const World& w, EntityId sid) {
    const Json* s = w.moduleState(kState);
    if (!s || !s->is_object() || !s->contains("settlements")) return nullptr;
    const Json& ss = (*s)["settlements"];
    const std::string key = std::to_string(sid);
    return ss.contains(key) ? &ss[key] : nullptr;
}

// --- runtime names ------------------------------------------------------------------------

std::mutex namesMu;
std::map<std::string, std::map<std::string, std::string>> names;   // "kind:id" -> lang -> text

void putName(const std::string& kind, const std::string& id, const Json& byLang) {
    if (!byLang.is_object()) return;
    std::lock_guard<std::mutex> lock(namesMu);
    for (auto it = byLang.begin(); it != byLang.end(); ++it)
        if (it.value().is_string()) names[kind + ":" + id][it.key()] = it.value().get<std::string>();
}

// a history name {c: culture id, s: ["o3", "p1"]} out of its kit's syllables: {ru, en}
std::string cap(const std::string& s, bool cyr) {
    if (s.empty()) return s;
    if (!cyr) {
        std::string o = s;
        o[0] = char(std::toupper(static_cast<unsigned char>(o[0])));
        return o;
    }
    // the first Cyrillic letter (2 bytes, U+0430..U+044F) to upper case
    const unsigned char a = static_cast<unsigned char>(s[0]), b = s.size() > 1 ? static_cast<unsigned char>(s[1]) : 0;
    if (a == 0xD0 && b >= 0xB0 && b <= 0xBF) return std::string{char(0xD0), char(b - 0x20)} + s.substr(2);
    if (a == 0xD1 && b >= 0x80 && b <= 0x8F) return std::string{char(0xD0), char(b + 0x20)} + s.substr(2);
    if (a == 0xD1 && b == 0x91) return std::string{char(0xD0), char(0x81)} + s.substr(2);   // ё
    return s;
}

Json nameOf(const OJ& name, const OJ& kits, const OJ& gameCultures) {
    if (!name.is_object() || !name.contains("s")) return nullptr;
    const std::string c = sget(name, "c");
    std::string belt;
    if (gameCultures.contains(c)) belt = gameCultures.at(c).value("belt", std::string());
    const OJ& kit = kits.contains(belt) ? kits.at(belt) : kits.begin().value();
    const OJ& nm = kit.at("names");
    std::string lat, cyr;
    for (const auto& part : name.at("s")) {
        const std::string p = part.get<std::string>();
        if (p.size() < 2) continue;
        const char* list = p[0] == 'o' ? "onset" : p[0] == 'p' ? "place" : p[0] == 'm' ? "mid" : nullptr;
        if (!list || !nm.contains(list)) continue;
        const std::size_t i = std::stoul(p.substr(1));
        if (i >= nm.at(list).size()) continue;
        lat += nm.at(list).at(i).at(0).get<std::string>();
        cyr += nm.at(list).at(i).at(1).get<std::string>();
    }
    return Json{{"en", cap(lat, false)}, {"ru", cap(cyr, true)}};
}

Json toJson(const OJ& o) { return Json::parse(o.dump()); }

// a content file through the data layers (a setting, mods), in its own key order when the top
// layer replaces the file (the history walks some objects in file order); a merged one by keys
// LR-302: a world module's patch merged into a file read in its own order (keys it adds go last)
void mergeOrdered(OJ& into, const Json& p) {
    if (!p.is_object() || !into.is_object()) {
        into = OJ::parse(p.dump());
        return;
    }
    for (const auto& [k, v] : p.items()) {
        if (k == "_merge") continue;
        if (v.is_object() && into.contains(k) && into[k].is_object()) mergeOrdered(into[k], v);
        else into[k] = OJ::parse(v.dump());
    }
}

OJ readLayered(const std::string& path) {
    std::string text;
    if (data::readText(path, text) && text.find("\"_merge\"") == std::string::npos) {
        OJ out = OJ::parse(text);
        for (const Json& p : data::modulePatchesOf(path)) mergeOrdered(out, p);   // LR-302: "states" & co
        return out;
    }
    return OJ::parse(data::readJson(path).dump());
}

// the history's inputs out of the game's content as it is mounted (LR-288: the setting's layer)
history::HistInput layeredInput(const std::string& root) {
    history::HistInput in;
    in.world = readLayered(root + "/history/world.json");
    in.rules = readLayered(root + "/history/" + in.world.at("history").value("rules", std::string("history_rules.json")));
    in.cultures = readLayered(root + "/history/cultures.json");
    in.traits = readLayered(root + "/ai/traits.json");
    in.knowledge = readLayered(root + "/ai/knowledge.json");
    OJ g = OJ::object();
    for (const char* k : {"cultures", "religions", "governments", "traditions"}) g[k] = OJ::object();
    auto dir = [&](const std::string& d, const char* key) {
        for (const auto& f : data::listFiles(root + "/" + d)) {
            if (f.empty() || f[0] == '_') continue;
            OJ j = readLayered(root + "/" + d + "/" + f);
            const std::string id = j.contains("id") && j.at("id").is_string() ? j.at("id").get<std::string>() : fs::path(f).stem().string();
            g[key][id] = std::move(j);
        }
    };
    dir("species/cultures", "cultures");
    dir("culture/religions", "religions");
    dir("culture/government", "governments");
    g["values"] = readLayered(root + "/culture/values.json").at("values");
    const OJ tj = readLayered(root + "/culture/traditions.json");
    for (const auto& t : tj.at("traditions")) {
        g["traditions"][t.at("id").get<std::string>()] = t.value("values", OJ::object());
        if (t.contains("trait_views")) g["trad_views"][t.at("id").get<std::string>()] = t.at("trait_views");   // LR-297
    }
    if (data::exists(root + "/culture/orders.json")) g["orders"] = readLayered(root + "/culture/orders.json");
    if (data::exists(root + "/culture/doctrines.json")) g["doctrines"] = readLayered(root + "/culture/doctrines.json");   // LR-297
    in.game = std::move(g);
    if (data::exists(root + "/ai/fate.json")) in.fate = readLayered(root + "/ai/fate.json");   // LR-289
    return in;
}

// a faith of the history as a faith of the game: a sect or a blend starts from its base faith
// (holy days, burial, clergy, magic), a born faith from nothing; the history's rites, sins,
// values, zeal and tolerance over it
FaithDef faithFromHistory(const CultureRules& r, const Json& f) {
    FaithDef d;
    const std::string base = sget(f, "base");
    std::string root = base;
    for (int guard = 0; guard < 8 && !root.empty() && !r.faithDef(root); ++guard) {
        const auto p = root.find('~');
        root = p == std::string::npos ? std::string() : root.substr(0, p);
    }
    if (const FaithDef* b = root.empty() ? nullptr : r.faithDef(root)) d = *b;
    d.id = sget(f, "id");
    d.heresy = sget(f, "kind") == "sect";
    if (f.contains("worship") && f["worship"].is_string()) d.kind = f["worship"].get<std::string>();
    if (d.kind.empty()) d.kind = "spirits";
    if (f.contains("power") && f["power"].is_string()) d.power = f["power"].get<std::string>();
    if (f.contains("liks") && f["liks"].is_object()) {
        d.liks.clear();
        d.deities.clear();
        for (auto it = f["liks"].begin(); it != f["liks"].end(); ++it) {
            d.liks[it.key()] = strs(f["liks"], it.key().c_str());
            for (const auto& l : d.liks[it.key()])
                if (std::none_of(d.deities.begin(), d.deities.end(), [&](const FaithDef::Deity& x) { return x.id == l; }))
                    d.deities.push_back({l, d.power});
        }
    }
    auto dm = [&](const char* k) {
        std::map<std::string, double> m;
        if (f.contains(k) && f[k].is_object())
            for (auto it = f[k].begin(); it != f[k].end(); ++it)
                if (it.value().is_number()) m[it.key()] = it.value().get<double>();
        return m;
    };
    d.rites = dm("rites");
    d.sins = dm("sins");
    d.values = dm("values");
    d.zeal = f.value("zeal", d.zeal);
    d.tolerance = f.value("tolerance", d.tolerance);
    if (d.burial.empty()) d.burial = "inter";
    if (f.contains("doctrines") && f["doctrines"].is_object())   // LR-297: the history's doctrines win over the base's
        for (auto it = f["doctrines"].begin(); it != f["doctrines"].end(); ++it)
            if (it.value().is_string()) d.doctrines[it.key()] = it.value().get<std::string>();
    applyDoctrines(r, d, false);   // the history already moved its zeal and tolerance
    return d;
}

void registerFrom(World& w, const Json& s) {
    const CultureRules& r = cultureRules(w.content());
    if (s.contains("faiths") && s["faiths"].is_object())
        for (auto it = s["faiths"].begin(); it != s["faiths"].end(); ++it) {
            if (r.faithDef(it.key())) continue;   // a faith of the setting, or already registered
            registerFaith(faithFromHistory(r, it.value()));
            putName("faith", it.key(), it.value().value("display", Json()));
        }
    if (s.contains("cultures") && s["cultures"].is_object())
        for (auto it = s["cultures"].begin(); it != s["cultures"].end(); ++it)
            putName("culture", it.key(), it.value().value("display", Json()));
    // LR-302: the region's places the back-story named (realm settlements "hist:<en name>")
    if (s.contains("realm_places") && s["realm_places"].is_object())
        for (auto it = s["realm_places"].begin(); it != s["realm_places"].end(); ++it) putName("place", it.key(), it.value());
}

} // namespace

const OrderOption* OrdersDef::find(const std::string& slot, const std::string& id) const {
    auto it = options.find(slot);
    if (it == options.end()) return nullptr;
    for (const auto& o : it->second)
        if (o.id == id) return &o;
    return nullptr;
}

const OrdersDef& ordersDef(const Content& c) { return loaded(c).def; }

std::map<std::string, std::string> canonOrders(const Content& c, const std::string& culture) {
    const Loaded& L = loaded(c);
    std::map<std::string, std::string> out;
    if (const GovCanon* g = govOf(L, c, culture)) out = g->orders;
    if (const Json* cd = cultureData(c, culture))
        for (const auto& [k, v] : smap(cd->value("orders", Json::object())))
            if (L.def.find(k, v)) out[k] = v;
    return out;
}

std::map<std::string, std::string> settlementOrders(const World& w, EntityId sid) {
    if (const Json* s = settlementState(w, sid); s && s->contains("orders")) return smap((*s)["orders"]);
    auto it = w.settlements().find(sid);
    return it == w.settlements().end() ? std::map<std::string, std::string>{} : canonOrders(w.content(), it->second.culture);
}

std::map<std::string, double> historyValues(const World& w, EntityId sid) {
    std::map<std::string, double> out;
    if (const Json* s = settlementState(w, sid); s && s->contains("values") && (*s)["values"].is_object())
        for (auto it = (*s)["values"].begin(); it != (*s)["values"].end(); ++it)
            if (it.value().is_number()) out[it.key()] = it.value().get<double>();
    return out;
}

const GovCulture& composeGovernment(const World& w, const Settlement& s, const GovCulture& base) {
    const Json* st = settlementState(w, s.id);
    if (!st || !st->contains("orders")) return base;
    const Loaded& L = loaded(w.content());
    const GovCanon* canon = govById(L, base.id);
    const auto mine = smap((*st)["orders"]);
    // only what differs from the government's own canon changes it
    std::vector<const OrderOption*> diff;
    std::string key = base.id;
    for (const auto& [slot, o] : mine) {
        if (canon && canon->orders.count(slot) && canon->orders.at(slot) == o) continue;
        if (const OrderOption* opt = L.def.find(slot, o)) {
            diff.push_back(opt);
            key += "|" + slot + "." + o;
        }
    }
    if (diff.empty()) return base;
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<GovCulture>> cache;
    std::lock_guard<std::mutex> lock(mu);
    key += "#" + data::cacheKey(w.content().dir);
    auto it = cache.find(key);
    if (it != cache.end()) return *it->second;
    auto g = std::make_unique<GovCulture>(base);
    for (const OrderOption* o : diff) {
        const Json& j = o->gov;
        if (!j.is_object()) continue;
        if (j.contains("ruler") && j["ruler"].is_string()) g->ruler = j["ruler"].get<std::string>();
        if (j.contains("council") && j["council"].is_string()) g->council = j["council"].get<std::string>();
        if (j.contains("assembly")) g->assembly = j["assembly"].is_string() ? j["assembly"].get<std::string>() : std::string();
        if (j.contains("succession") && j["succession"].is_object()) {
            if (!g->succession.is_object()) g->succession = Json::object();
            for (auto it2 = j["succession"].begin(); it2 != j["succession"].end(); ++it2) g->succession[it2.key()] = it2.value();
        }
        for (const auto& a : strs(j, "decree_add"))
            if (!has(g->decree, a)) g->decree.push_back(a);
        for (const auto& a : strs(j, "decree_drop")) g->decree.erase(std::remove(g->decree.begin(), g->decree.end(), a), g->decree.end());
        for (const auto& a : strs(j, "locks_drop"))
            g->locks.erase(std::remove_if(g->locks.begin(), g->locks.end(), [&](const GovLock& l) { return l.action == a; }), g->locks.end());
        if (j.contains("custom") && j["custom"].is_object())
            for (auto it2 = j["custom"].begin(); it2 != j["custom"].end(); ++it2)
                if (it2.value().is_number()) g->custom[it2.key()] = it2.value().get<double>();
    }
    g->id = base.id;   // the same government, bent
    return *cache.emplace(key, std::move(g)).first->second;
}

HistoryStart applyHistoryStart(World& w, const Json& cfg) {
    HistoryStart res;
    if (!cfg.is_object() || !cfg.contains("historic_orders") || w.content().dir.empty()) return res;
    const bool historic = cfg["historic_orders"].is_boolean() ? cfg["historic_orders"].get<bool>() : true;
    res.mode = historic ? "canonical" : "emergent";
    // the village the game starts in
    const Settlement* home = nullptr;
    for (const auto& [id, s] : w.settlements())
        if (s.full() && !s.culture.empty()) {
            home = &s;
            break;
        }
    if (!home) {
        res.error = "no village";
        return res;
    }
    const std::string culture = home->culture;
    const std::string root = fs::path(w.content().dir).parent_path().string();
    try {
        history::HistInput in = layeredInput(root);
        const OJ& gc = in.game.at("cultures");
        if (!gc.contains(culture)) {
            res.error = "the history does not know " + culture;
            return res;
        }
        // its people and a neighbour of the same belt (the one the seed picks)
        const std::string belt = gc.at(culture).value("belt", std::string());
        std::vector<std::string> kin;
        for (const auto& [id, c] : gc.items())
            if (id != culture && c.value("belt", std::string()) == belt && c.contains("faith")) kin.push_back(id);
        OJ& H = in.world["history"];
        H["orders"] = res.mode;
        if (!data::setting().empty()) H["setting"] = data::setting();   // LR-291: the fate of the setting in play
        OJ cultures = OJ::array({culture});
        OJ starts = OJ::array({OJ{{"culture", culture}, {"founders", 4}}, OJ{{"culture", culture}, {"founders", 3}}});
        if (!kin.empty()) {
            const std::string other = kin[w.seed() % kin.size()];
            cultures.push_back(other);
            starts.push_back(OJ{{"culture", other}, {"founders", 3}});
        } else starts.push_back(OJ{{"culture", culture}, {"founders", 3}});
        // LR-302: with the states (world module "states": history.polities) the back-story is a
        // land of several peoples, big enough for two or three states to grow (preset realms)
        const bool states = H.contains("polities") && H["polities"].is_boolean() && H["polities"].get<bool>();
        if (states) {
            const OJ& big = in.rules.contains("polities") ? in.rules.at("polities").value("game_start", OJ::object()) : OJ::object();
            cultures = OJ::array({culture});
            starts = OJ::array();
            for (const auto& f : big.value("home_founders", OJ::array({4, 4, 3, 3, 3})))
                starts.push_back(OJ{{"culture", culture}, {"founders", f}});
            const std::size_t nk = std::min<std::size_t>(kin.size(), big.value("kin_peoples", 2));
            for (std::size_t k = 0; k < nk; ++k) {
                const std::string other = kin[(w.seed() + k) % kin.size()];
                if (std::find(cultures.begin(), cultures.end(), OJ(other)) != cultures.end()) continue;
                cultures.push_back(other);
                for (const auto& f : big.value("kin_founders", OJ::array({4, 3, 3, 3})))
                    starts.push_back(OJ{{"culture", other}, {"founders", f}});
            }
            if (big.contains("size_m")) in.world["size_m"] = big.at("size_m");
            if (big.contains("settlement_count_max")) H["settlement_count_max"] = big.at("settlement_count_max");
        }
        H["cultures"] = cultures;
        H["start_settlements"] = starts;
        const int years = cfg.value("history_years", H.value("years", 200));
        const history::HistResult r = history::generateHistory(in, w.seed(), years);
        res.digest = r.digest;
        res.years = years;
        const OJ& snap = r.snapshot;
        const OJ derived = snap.value("derived_cultures", OJ::object());
        auto rootOf = [&](const std::string& c) { return derived.contains(c) ? derived.at(c).value("root", c) : c; };
        // the history's village of our people that grew the most
        std::map<std::string, int> pop;
        for (const auto& [pid, p] : snap.at("people").items()) ++pop[sget(p, "settlement")];
        std::string best;
        int bestPop = -1;
        for (const auto& [sid, s] : snap.at("settlements").items()) {
            if (sget(s, "status") != "alive" || !s.contains("culture_state")) continue;
            const int n = pop[sid] + (rootOf(sget(s, "culture")) == culture ? 100000 : 0);
            if (n > bestPop) {
                bestPop = n;
                best = sid;
            }
        }
        if (best.empty()) {
            res.error = "no village lived through the history";
            return res;
        }
        const OJ& hs = snap.at("settlements").at(best);
        const OJ& cs = hs.at("culture_state");
        const OJ& kits = in.cultures.at("kits");
        Json state = Json{{"mode", res.mode}, {"digest", r.digest}, {"years", years}, {"from", best}};
        // the culture: a new one the history made (with its name), or the canon
        const std::string hcul = hs.value("culture", culture);
        Json cultures2 = Json::object();
        if (derived.contains(hcul)) {
            const OJ& d = derived.at(hcul);
            cultures2[hcul] = Json{{"base", culture}, {"proto", d.value("proto", false)}, {"born", d.value("born", 0)},
                                   {"display", nameOf(d.at("name"), kits, gc)}};
        }
        state["cultures"] = cultures2;
        // the faith: a canon faith, or one the history made (registered as a faith of the game)
        std::string faith = cs.at("faith").is_string() ? cs.at("faith").get<std::string>() : std::string();
        Json faiths = Json::object();
        const OJ hfaiths = snap.value("faiths", OJ::object());
        if (faith.empty()) {   // a people with no faith of its own keeps that of the most of the land
            std::map<std::string, int> n;
            for (const auto& [sid, s] : snap.at("settlements").items())
                if (sget(s, "status") == "alive" && s.contains("culture_state") && s["culture_state"]["faith"].is_string())
                    n[s["culture_state"]["faith"].get<std::string>()] += pop[sid];
            int m = 0;
            for (const auto& [f, k] : n)
                if (k > m) {
                    m = k;
                    faith = f;
                }
        }
        const CultureRules& cr = cultureRules(w.content());
        if (!faith.empty() && !cr.faithDef(faith) && hfaiths.contains(faith)) {
            Json f = toJson(hfaiths.at(faith));
            const OJ fn = hfaiths.at(faith).value("name", OJ());
            Json disp = nameOf(fn, kits, gc);
            // a sect or a blend has no name of its own: the client names it after its root
            f["display"] = disp;
            faiths[faith] = f;
        }
        state["faiths"] = faiths;
        // the village: its orders, values, customs, faith and piety
        Json mine = Json{{"culture", hcul}, {"faith", faith}, {"piety", cs.value("piety", 0.5)}};
        mine["orders"] = toJson(cs.value("orders", OJ::object()));
        mine["values"] = toJson(cs.value("values", OJ::object()));
        Json customs = Json::object();
        const OJ tr = cs.value("traditions", OJ::object());
        for (const auto& t : cs.value("customs", OJ::array())) {
            const std::string id = t.get<std::string>();
            customs[id] = tr.contains(id) ? tr.at(id).get<double>() : 0.5;
        }
        mine["customs"] = customs;
        // what the village remembers: its legends, a few of every kind first (LR-293:
        // content/ai/lore.json pick), the persons, houses and places of the history spelled out
        // so the people can tell them in the game (sim/lore)
        Json legends = Json::array();
        const LoreRules& LR = loreRules(w.content());
        const Json evj = toJson(r.events);
        std::vector<size_t> picked;
        if (!LR.types.empty()) picked = pickLegends(LR, evj, best);
        else { // no lore.json: the weightiest dozen as before
            std::vector<std::pair<double, size_t>> evs;
            for (size_t i = 0; i < evj.size(); ++i)
                if (evj[i].contains("place") && evj[i]["place"].is_string() && evj[i]["place"].get<std::string>() == best)
                    evs.push_back({-(evj[i]["sig"].is_number() ? evj[i]["sig"].get<double>() : 0.0), i});
            std::stable_sort(evs.begin(), evs.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            for (size_t i = 0; i < evs.size() && i < 12; ++i) picked.push_back(evs[i].second);
            std::sort(picked.begin(), picked.end());
        }
        const Json names = toJson(r.names);
        auto spelled = [&](const Json& v) {
            if (!v.is_object()) return v;
            for (const char* k : {"p", "d", "s"}) {
                if (!v.contains(k) || !v[k].is_string()) continue;
                Json o = v;
                const std::string id = v[k].get<std::string>();
                if (names.contains(k) && names[k].contains(id))
                    for (auto it = names[k][id].begin(); it != names[k][id].end(); ++it) o[it.key()] = *it;
                if (std::string(k) == "s" && id == best) o["here"] = true;
                return o;
            }
            return v;
        };
        for (size_t i : picked) {
            const Json& e = evj[i];
            Json args = Json::object();
            const Json ea = e.value("args", Json::object());
            for (auto it = ea.begin(); it != ea.end(); ++it) args[it.key()] = spelled(*it);
            legends.push_back(Json{{"y", e.value("y", 0) - years}, {"type", e.value("type", std::string())},
                                   {"key", e.value("key", std::string())}, {"sig", e.value("sig", 0.0)}, {"args", args}});
        }
        mine["legends"] = legends;
        state["settlements"] = Json{{std::to_string(home->id), mine}};
        // LR-302: the states of the back-story, for the realm to lay out (realm genesis): their
        // settlements spelled, where they lie, who rules, with whom they are at war
        if (snap.contains("polities")) {
            Json places = Json::object(), pols = Json::array();
            for (const auto& [sid, s] : snap.at("settlements").items()) {
                if (sget(s, "status") != "alive") continue;
                Json o = spelled(Json{{"s", sid}});
                o.erase("s");
                o.erase("here");
                if (s.contains("pos_m")) o["pos"] = toJson(s.at("pos_m"));
                places[sid] = o;
            }
            for (const auto& [pid, p] : snap.at("polities").items()) {
                if (!p.at("ended").is_null()) continue;
                Json o = Json{{"id", pid}, {"title", p.value("title", OJ()).is_string() ? p.at("title").get<std::string>() : std::string()},
                              {"capital", p.value("capital", std::string())}, {"members", toJson(p.at("members"))},
                              {"ruler", spelled(Json{{"p", p.value("ruler", OJ()).is_string() ? p.at("ruler").get<std::string>() : std::string()}})},
                              {"faith", toJson(p.value("faith", OJ()))}};
                Json wars = Json::array();
                for (const auto& wv : p.value("wars", OJ::array())) wars.push_back(wv.value("with", std::string()));
                o["wars"] = wars;
                pols.push_back(o);
            }
            state["places"] = places;
            state["polities"] = pols;
        }
        w.moduleState(kState) = state;
        registerFrom(w, state);
        // lay it on the village: its customs and its people's faith
        Json& cul = w.moduleState("culture");
        if (!cul.is_object()) cul = Json::object();
        if (!cul.contains("trad") || !cul["trad"].is_object()) cul["trad"] = Json::object();
        Json tj = Json::object();
        for (auto it = customs.begin(); it != customs.end(); ++it)
            if (cr.trad(it.key())) tj[it.key()] = Json{{"s", it.value().get<double>()}, {"since", 0}, {"p", 0.0}};
        cul["trad"][std::to_string(home->id)] = tj;
        if (!faith.empty() && cr.faithDef(faith))
            for (auto& [id, c] : w.characters()) {
                if (c.isAnimal() || !c.body.alive) continue;
                const Family* f = w.familyOf(c);
                if ((f && f->settlement == home->id) || c.status.settlement == home->id) c.faith = faith;
            }
        res.ran = true;
    } catch (const std::exception& e) {
        res.error = e.what();
    }
    return res;
}

void installWays(World& w) {
    const Json* s = static_cast<const World&>(w).moduleState(kState);
    if (s && s->is_object()) registerFrom(w, *s);
}

void registerPlaceName(World& w, const std::string& id, const Json& byLang) {
    Json& s = w.moduleState(kState);
    if (!s.is_object()) return;
    if (!s.contains("realm_places") || !s["realm_places"].is_object()) s["realm_places"] = Json::object();
    s["realm_places"][id] = byLang;
    putName("place", id, byLang);
}

const std::string* runtimeName(const std::string& kind, const std::string& id, const std::string& lang) {
    std::lock_guard<std::mutex> lock(namesMu);
    auto it = names.find(kind + ":" + id);
    if (it == names.end() || it->second.empty()) return nullptr;
    auto l = it->second.find(lang);
    if (l == it->second.end()) l = it->second.find("en");
    return l == it->second.end() ? &it->second.begin()->second : &l->second;
}

} // namespace lr::sim

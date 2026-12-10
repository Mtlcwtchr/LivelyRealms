// The world around as a root of talk (LR-259). See ambient.hpp.

#include "sim/ambient.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <mutex>

#include "sim/ai.hpp"
#include "sim/data_fs.hpp"
#include "sim/loc.hpp"
#include "sim/rumors.hpp"
#include "sim/world.hpp"
#include "sim/world_fields.hpp"

namespace lr::sim {

namespace {

constexpr const char* kPrefix = "obs.";

const Ref* arg(const Utterance& u, const char* k) {
    auto it = u.args.find(k);
    return it == u.args.end() ? nullptr : &it->second;
}

std::map<std::string, double> numMap(const Json& j) {
    std::map<std::string, double> out;
    if (!j.is_object()) return out;
    for (auto it = j.begin(); it != j.end(); ++it)
        if (it->is_number()) out[it.key()] = it->get<double>();
    return out;
}

std::string str(const Json& j) { return j.is_string() ? j.get<std::string>() : std::string(); }

// The first letter in upper case (ASCII and Cyrillic), for a part that opens a sentence.
std::string upperFirst(std::string s) {
    if (s.empty()) return s;
    const unsigned char c0 = static_cast<unsigned char>(s[0]);
    if (c0 < 0x80) {
        s[0] = static_cast<char>(std::toupper(c0));
        return s;
    }
    if (s.size() < 2) return s;
    const unsigned char c1 = static_cast<unsigned char>(s[1]);
    if (c0 == 0xD0 && c1 >= 0xB0 && c1 <= 0xBF) s[1] = static_cast<char>(c1 - 0x20);
    else if (c0 == 0xD1 && c1 >= 0x80 && c1 <= 0x8F) {
        s[0] = static_cast<char>(0xD0);
        s[1] = static_cast<char>(c1 + 0x20);
    } else if (c0 == 0xD1 && c1 == 0x91) {
        s[0] = static_cast<char>(0xD0);
        s[1] = static_cast<char>(0x81);
    }
    return s;
}

void applyDeltas(Character& from, EntityId to, const std::map<std::string, double>& d) {
    if (d.empty()) return;
    Relation& r = from.relations[to];
    for (const auto& [axis, v] : d)
        if (double* p = r.axis(axis)) *p = std::clamp(*p + v, -1.0, 1.0);
}

double moodValence(const std::string& mood) {
    if (mood == "glad") return 0.3;
    if (mood == "sad") return -0.3;
    if (mood == "alarm") return -0.4;
    if (mood == "grumble") return -0.15;
    if (mood == "eerie") return -0.2;
    return 0.0;
}

// An observation keeps, in MemoryEntry::goods: "day0" the day it began, "last" the
// last day it held, "n" the sensor that scales it (rounded), "i" the intensity x 1000.
int good(const MemoryEntry& m, const char* k, int fallback = 0) {
    auto it = m.goods.find(k);
    return it == m.goods.end() ? fallback : it->second;
}

bool isObs(const MemoryEntry& m) { return m.type.rfind(kPrefix, 0) == 0; }
std::string obsId(const MemoryEntry& m) { return m.type.substr(4); }
EntityId ownerOf(const MemoryEntry& m) { return m.who.empty() ? kNone : m.who.front(); }

double mult(const std::map<std::string, double>& m, const std::string& k) {
    auto it = m.find(k);
    return it == m.end() ? 1.0 : it->second;
}

// The work a person is known for: occupation, else his best skill above the bar.
std::string workOf(const Character& c, double minSkill) {
    if (!c.occupation.empty()) return c.occupation;
    // LR-322: the work known by deeds (fame) before a mere skill
    if (c.deal.is_object() && c.deal.contains("fame") && c.deal["fame"].is_object()) {
        std::string fw;
        double ff = 0.15;
        for (auto it = c.deal["fame"].begin(); it != c.deal["fame"].end(); ++it)
            if (it->is_number() && it->get<double>() > ff) ff = it->get<double>(), fw = it.key();
        if (!fw.empty()) return fw;
    }
    std::string best;
    double bv = minSkill;
    for (const auto& [id, v] : c.skills)
        if (v > bv) {
            bv = v;
            best = id;
        }
    return best;
}

double traitMult(const Character& c, const std::map<std::string, double>& m) {
    double x = 1.0;
    for (const auto& t : c.traits) x *= mult(m, t);
    return x;
}

EntityId settlementOf(const World& w, const Character& c) {
    if (c.status.settlement != kNone) return c.status.settlement;
    if (const Family* f = w.familyOf(c)) return f->settlement;
    return kNone;
}

bool kin(const Character& a, const Character& b) {
    return a.status.spouse == b.id || b.status.spouse == a.id ||
           (a.status.family != kNone && a.status.family == b.status.family);
}

// --- the sky of a settlement's day -----------------------------------------------------------

struct Sky {
    DayWeather today, yesterday;
    int wetDays = 0, dryDays = 0;
    int dryBefore = 0; // the dry run that ended yesterday (or goes on)
    double weekTemp = 0.0;
};

Sky skyOf(const World& w, EntityId settlement) {
    Sky s;
    const int ep = w.startDay() + w.day();
    s.today = weatherAt(w, settlement, ep);
    s.yesterday = weatherAt(w, settlement, ep - 1);
    double sum = 0.0;
    bool wetRun = s.today.wet, dryRun = !s.today.wet, beforeRun = true;
    for (int k = 0; k < 21; ++k) {
        const DayWeather d = k == 0 ? s.today : (k == 1 ? s.yesterday : weatherAt(w, settlement, ep - k));
        if (k >= 1 && k <= 7) sum += d.tempC;
        if (wetRun) {
            if (d.wet) ++s.wetDays;
            else wetRun = false;
        }
        if (dryRun) {
            if (!d.wet) ++s.dryDays;
            else dryRun = false;
        }
        if (k >= 1 && beforeRun) {
            if (!d.wet) ++s.dryBefore;
            else beforeRun = false;
        }
        if (!wetRun && !dryRun && !beforeRun && k >= 7) break;
    }
    s.weekTemp = sum / 7.0;
    return s;
}

void skyFacts(ContextFacts& f, const Sky& s) {
    f.set("weather.temp", s.today.tempC);
    f.set("weather.rain", s.today.rainMm);
    f.set("weather.wet", s.today.wet ? 1.0 : 0.0);
    f.set("weather.wind", s.today.windMs);
    f.set("weather.temp_y", s.yesterday.tempC);
    f.set("weather.wet_y", s.yesterday.wet ? 1.0 : 0.0);
    f.set("weather.wind_y", s.yesterday.windMs);
    f.set("weather.temp_delta", s.today.tempC - s.yesterday.tempC);
    f.set("weather.wet_days", static_cast<double>(s.wetDays));
    f.set("weather.dry_days", static_cast<double>(s.dryDays));
    f.set("weather.dry_before", static_cast<double>(s.dryBefore));
    f.set("weather.week_temp", s.weekTemp);
    f.set("weather.warmer", s.today.tempC - s.weekTemp);
}

void seasonFacts(ContextFacts& f, const World& w) {
    const int doy = (w.startDay() + w.day()) % kDaysPerYear;
    const int len = std::max(1, kDaysPerYear / 4);
    f.set("season", w.season());
    f.set("season.day", static_cast<double>(doy % len));
    f.set("season.left", static_cast<double>(len - 1 - doy % len));
    f.set("year.day", static_cast<double>(doy));
}

void fieldFacts(ContextFacts& f, const World& w, const Character& c) {
    if (c.status.family == kNone) return;
    int count = 0, sown = 0, ripe = 0, dry = 0, logged = 0, frost = 0, weeds = 0;
    double outlook = 0.0;
    int judged = 0;
    for (const auto& [type, def] : w.content().objects) {
        if (!def.hasCrop) continue;
        const CropDef& cd = def.crop;
        for (EntityId id : w.objectsOfType(type)) {
            const WorldObject* o = w.object(id);
            if (!o || o->ownerFamily != c.status.family) continue;
            ++count;
            auto st = [&](const char* k) {
                auto it = o->stock.find(k);
                return it == o->stock.end() ? 0 : it->second;
            };
            if (st("ripe") > 0) ++ripe;
            if (st("sown") <= 0) continue;
            ++sown;
            const double cap = std::max(20, o->stock.count("capacity") ? st("capacity") : 120);
            const double rel = (o->stock.count("moisture") ? st("moisture") : cap * 0.7) / cap;
            if (rel < cd.droughtAt) ++dry;
            if (rel > cd.waterlogAt) ++logged;
            if (st("frost") > 0) ++frost;
            weeds = std::max(weeds, st("weeds"));
            if (st("grown") * 3 >= std::max(1, cd.growDays)) { // a third of the way: one can tell
                outlook += cropYield(w, *o) / std::max(0.1, cd.yieldHi);
                ++judged;
            }
        }
    }
    if (count == 0) return;
    f.set("field.count", static_cast<double>(count));
    f.set("field.sown", static_cast<double>(sown));
    f.set("field.ripe", static_cast<double>(ripe));
    f.set("field.dry", static_cast<double>(dry));
    f.set("field.waterlogged", static_cast<double>(logged));
    f.set("field.frost", static_cast<double>(frost));
    f.set("field.weeds", static_cast<double>(weeds));
    if (judged > 0) f.set("field.outlook", outlook / judged);
}

void homeFacts(ContextFacts& f, const World& w, const Character& c) {
    const Family* fam = w.familyOf(c);
    if (!fam) return;
    f.set("home.members", static_cast<double>(fam->members.size()));
    int children = 0, newborn = 0, sick = 0;
    for (EntityId id : fam->members) {
        const Character* m = w.person(id);
        if (!m || !m->body.alive || m->isAnimal()) continue;
        if (m->body.stage() == "child") ++children;
        if (m->body.ageDays <= 2) ++newborn;
        if (m->id != c.id && (m->body.health < 0.6 || !m->wounds.empty())) ++sick;
    }
    f.set("home.children", static_cast<double>(children));
    f.set("home.newborn", static_cast<double>(newborn));
    f.set("home.sick", static_cast<double>(sick));
    f.set("home.hearth", fam->hearth != kNone && w.object(fam->hearth) ? 1.0 : 0.0);
    if (fam->storage != kNone && w.object(fam->storage)) {
        f.set("home.food_days", homeFoodDays(w, c));
        double wear = 0.0;
        for (EntityId id : {fam->storage, fam->hearth}) {
            const WorldObject* o = w.object(id);
            if (!o) continue;
            const int mx = objectIntegrityMax(w, *o);
            const int now = objectIntegrity(w, *o);
            if (mx > 0 && now >= 0) wear = std::max(wear, 1.0 - static_cast<double>(now) / mx);
        }
        f.set("home.wear", wear);
    }
}

void selfFacts(ContextFacts& f, const World& w, const Character& c, const AmbientRules& R) {
    f.set("self.fatigue", c.body.fatigue);
    f.set("self.health", c.body.health);
    f.set("self.hurt", static_cast<double>(c.wounds.size() + c.injuries.size()));
    f.set("self.hunger", 1.0 - c.need("hunger"));
    f.set("self.cold", 1.0 - c.need("warmth"));
    f.set("self.lonely", 1.0 - c.need("social"));
    f.set("self.mood", c.mood(w.now()));
    f.set("self.age_years", static_cast<double>(c.body.lifeYears()));
    f.set("self.stage", c.body.stage());
    f.set("self.sex", std::string(1, c.body.sex));
    const std::string work = workOf(c, R.workMinSkill);
    if (!work.empty()) f.set("self.work", work);
    for (const auto& t : c.traits) f.add("self.trait", t);
    if (c.controller.isPlayer()) f.set("self.is_player", 1.0);
}

void relFacts(ContextFacts& f, const World& w, const Character& c) {
    if (c.status.spouse != kNone)
        if (const Character* s = w.person(c.status.spouse); s && s->body.alive) {
            f.set("rel.spouse", 1.0);
            auto it = c.relations.find(s->id);
            const double aff = it == c.relations.end() ? 0.0 : it->second.affinity;
            const double en = it == c.relations.end() ? 0.0 : it->second.enmity;
            f.set("rel.spouse_affinity", aff);
            f.set("rel.spouse_enmity", en);
        }
    double foe = 0.0, friendAff = 0.0;
    for (const auto& [id, r] : c.relations) {
        const Character* o = w.person(id);
        if (!o || !o->body.alive || o->isAnimal()) continue;
        foe = std::max(foe, r.enmity);
        if (!kin(c, *o)) friendAff = std::max(friendAff, r.affinity);
    }
    f.set("rel.foe", foe);
    f.set("rel.friend", friendAff);
}

void villageFacts(ContextFacts& f, const World& w, const Character& c) {
    const EntityId s = settlementOf(w, c);
    auto it = w.settlements().find(s);
    if (it == w.settlements().end()) return;
    f.set("village.families", static_cast<double>(it->second.families.size()));
    if (it->second.chief == c.id) f.set("village.chief", 1.0);
    else if (it->second.chief == kNone) f.set("village.no_chief", 1.0);
}

ContextFacts sensorsWith(const World& w, const Character& c, const Sky& sky) {
    const AmbientRules& R = ambientRules(w.content());
    ContextFacts f;
    skyFacts(f, sky);
    seasonFacts(f, w);
    fieldFacts(f, w, c);
    homeFacts(f, w, c);
    selfFacts(f, w, c, R);
    relFacts(f, w, c);
    villageFacts(f, w, c);
    return f;
}

double factNum(const ContextFacts& f, const std::string& k) {
    auto it = f.num.find(k);
    return it == f.num.end() ? 0.0 : it->second;
}

double intensityOf(const AmbientType& t, const ContextFacts& f) {
    if (t.scaleKey.empty() || t.scaleTo == t.scaleFrom) return 1.0;
    const double x = (factNum(f, t.scaleKey) - t.scaleFrom) / (t.scaleTo - t.scaleFrom);
    return 0.5 + 0.5 * std::clamp(x, 0.0, 1.0);
}

double roll01(const World& w, EntityId who, const std::string& id, int day) {
    const std::uint64_t h = hashCombine(hashCombine(hashCombine(w.seed(), static_cast<std::uint64_t>(who)), hashStr(id)),
                                        static_cast<std::uint64_t>(day));
    return static_cast<double>(mix64(h) >> 11) / static_cast<double>(1ull << 53);
}

double noticeChance(const AmbientType& t, const Character& c, const std::string& work) {
    double p = t.notice;
    if (!work.empty()) p *= mult(t.noticeWork, work);
    p *= traitMult(c, t.noticeTraits);
    p *= mult(t.noticeStage, c.body.stage());
    return std::clamp(p, 0.0, 1.0);
}

MemoryEntry* findObs(Character& c, const std::string& memType, const char* source) {
    for (auto& m : c.memory)
        if (m.type == memType && m.source == source) return &m;
    return nullptr;
}

const MemoryEntry* findObs(const Character& c, const std::string& memType, bool seenOnly) {
    for (const auto& m : c.memory)
        if (m.type == memType && (!seenOnly || m.source == "seen")) return &m;
    return nullptr;
}

double freshness(const World& w, const MemoryEntry& m, const AmbientType& t) {
    const double since = std::max(0, w.day() - good(m, "last", w.day()));
    return std::pow(0.5, since / std::max(0.25, t.halfLifeDays));
}

// The memory an "event" ref of an observation points to: the owner's (or anybody of the two's) memory.
const MemoryEntry* obsMemory(const World& w, const Utterance& u, const Ref& r, const Character** holder) {
    if (r.kind != "event" || r.key.rfind(kPrefix, 0) != 0) return nullptr;
    for (EntityId id : {u.speaker, u.listener}) {
        const Character* c = w.character(id);
        if (!c) c = w.person(id);
        if (!c) continue;
        for (const auto& m : c->memory)
            if (m.type == r.key && ownerOf(m) == r.id && good(m, "day0") == static_cast<int>(r.num)) {
                if (holder) *holder = c;
                return &m;
            }
    }
    return nullptr;
}

Ref obsRef(const MemoryEntry& m) {
    Ref r;
    r.kind = "event";
    r.id = ownerOf(m);
    r.key = m.type;
    r.num = good(m, "day0");
    return r;
}

// What was talked over (SaidMemory topic): one's own or household's thing by its owner and the
// day it began; the settlement's weather and season by the few days it is talked of (both saw
// the same rain: one topic; a rain still going a few days on may be grumbled over again).
std::string obsTopic(const World& w, const MemoryEntry& m, const AmbientType* t) {
    if (t && t->scope == "settlement") return "obs:" + obsId(m) + ":b" + std::to_string(w.day() / 4);
    return "obs:" + obsId(m) + ":" + std::to_string(good(m, "day0")) + ":" + std::to_string(ownerOf(m));
}

} // namespace

// --- rules -----------------------------------------------------------------------------

const AmbientType* AmbientRules::of(const std::string& id) const {
    for (const auto& t : types)
        if (t.id == id) return &t;
    return nullptr;
}

AmbientRules AmbientRules::fromJson(const Json& j) {
    AmbientRules r;
    r.maxAgeDays = j.value("max_age_days", r.maxAgeDays);
    r.maxPerPerson = j.value("max_per_person", r.maxPerPerson);
    r.minWeight = j.value("min_weight", r.minWeight);
    r.sharedMult = j.value("shared_mult", r.sharedMult);
    r.heardMult = j.value("heard_mult", r.heardMult);
    r.ownMult = j.value("own_mult", r.ownMult);
    r.workMinSkill = j.value("work_min_skill", r.workMinSkill);
    r.radiusM = j.value("radius_m", r.radiusM);
    const Json after = j.value("after", Json::object());
    r.afterTold = numMap(after.value("told", Json::object()));
    r.afterShared = numMap(after.value("shared", Json::object()));
    r.afterSympathy = numMap(after.value("sympathy", Json::object()));
    const Json talks = j.value("talks", Json::object());
    for (auto it = talks.begin(); it != talks.end(); ++it) {
        if (!it->is_object()) continue;
        AmbientTalk t;
        t.on = it->value("on", true);
        t.hotFirst = it->value("hot_first", t.hotFirst);
        r.talks[it.key()] = t;
    }
    const Json types = j.value("types", Json::object());
    for (auto it = types.begin(); it != types.end(); ++it) {
        if (!it->is_object()) continue;
        AmbientType t;
        t.id = it.key();
        t.topic = it->value("topic", t.topic);
        t.mood = it->value("mood", t.mood);
        t.scope = it->value("scope", t.scope);
        for (const auto& c : it->value("when", Json::array())) {
            Criterion cr;
            std::string err;
            if (c.is_string() && Criterion::parse(c.get<std::string>(), cr, &err)) t.when.push_back(cr);
            else r.errors.push_back("ambient: " + t.id + ": " + (c.is_string() ? c.get<std::string>() : c.dump()) + " " + err);
        }
        t.reactive = it->value("reactive", false);
        t.onceDays = it->value("once_days", t.onceDays);
        t.heat = it->value("heat", t.heat);
        t.halfLifeDays = it->value("half_life_days", t.halfLifeDays);
        if (const Json sc = it->value("scale", Json()); sc.is_object()) {
            t.scaleKey = sc.value("key", "");
            t.scaleFrom = sc.value("from", 0.0);
            t.scaleTo = sc.value("to", 1.0);
        }
        if (const Json n = it->value("notice", Json()); n.is_object()) {
            t.notice = n.value("base", 1.0);
            t.noticeWork = numMap(n.value("work", Json::object()));
            t.noticeTraits = numMap(n.value("traits", Json::object()));
            t.noticeStage = numMap(n.value("stage", Json::object()));
        } else if (n.is_number()) t.notice = n.get<double>();
        if (const Json c = it->value("care", Json()); c.is_object()) {
            t.careWork = numMap(c.value("work", Json::object()));
            t.careTraits = numMap(c.value("traits", Json::object()));
        }
        t.gossip = it->value("gossip", false);
        t.fact = it->value("fact", "");
        if (const Json m = it->value("moodlet", Json()); m.is_object()) {
            t.moodlet = m.value("id", "");
            t.moodletValue = m.value("value", 0.0);
            t.moodletDays = m.value("days", 1.0);
        }
        r.types.push_back(std::move(t));
    }
    return r;
}

const AmbientRules& ambientRules(const Content& c) {
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<AmbientRules>> cache;
    std::lock_guard<std::mutex> lock(mu);
    auto it = cache.find(data::cacheKey(c.dir));
    if (it != cache.end()) return *it->second;
    auto r = std::make_unique<AmbientRules>();
    if (!c.dir.empty()) {
        data::InFile f(std::filesystem::path(c.dir) / "ambient.json");
        if (f) {
            try {
                *r = AmbientRules::fromJson(Json::parse(f));
            } catch (const std::exception&) {
                // a broken file means nobody notices anything; validate_content reports it
            }
        }
    }
    auto* out = r.get();
    cache[data::cacheKey(c.dir)] = std::move(r);
    return *out;
}

std::string ambientMemType(const std::string& id) { return std::string(kPrefix) + id; }

ContextFacts ambientSensors(const World& w, const Character& c) {
    return sensorsWith(w, c, skyOf(w, settlementOf(w, c)));
}

// --- noticing ---------------------------------------------------------------------------

namespace {

// LR-262: the event of a type with a pred as a fact of the registry of truth: one for the
// settlement (household, person) and the day it began; who notices it is its witness.
EntityId ambientFact(World& w, const Character& c, const AmbientType& t) {
    const EntityId s = settlementOf(w, c);
    const char* role = t.scope == "settlement" ? "settlement" : (t.scope == "family" ? "family" : "person");
    const EntityId who = t.scope == "settlement" ? s : (t.scope == "family" ? c.status.family : c.id);
    if (who == kNone) return kNone;
    const std::string tag = "ambient:" + t.id;
    auto& facts = w.facts();
    const Tick since = (static_cast<Tick>(w.day()) - std::max(1, t.onceDays)) * kTicksPerDay;
    for (size_t k = facts.size(), n = 0; k-- > 0 && n < 400; ++n) {
        Fact& f = facts[k];
        if (f.tick < since) break;
        if (f.pred != t.fact || f.role(role) != who || std::find(f.tags.begin(), f.tags.end(), tag) == f.tags.end()) continue;
        if (std::find(f.witnesses.begin(), f.witnesses.end(), c.id) == f.witnesses.end()) f.witnesses.push_back(c.id);
        return f.id;
    }
    Fact f;
    f.pred = t.fact;
    f.roles[role] = who;
    if (t.scope != "settlement" && s != kNone) f.roles["settlement"] = s;
    if (t.scope == "family" && c.home != kNone) f.roles["object"] = c.home;
    f.place = c.pos;
    f.witnesses = {c.id};
    f.tags = {"ambient", tag};
    f.outcome = "event";
    return w.addFact(std::move(f)).id;
}

std::vector<std::string> noticeWith(World& w, Character& c, const ContextFacts& f) {
    const AmbientRules& R = ambientRules(w.content());
    std::vector<std::string> noticed;
    const int today = w.day();
    const std::string work = workOf(c, R.workMinSkill);
    for (const auto& t : R.types) {
        bool holds = !t.when.empty();
        for (const auto& cr : t.when)
            if (!cr.match(f)) {
                holds = false;
                break;
            }
        if (!holds) continue;
        const std::string memType = ambientMemType(t.id);
        MemoryEntry* m = findObs(c, memType, "seen");
        const double inten = intensityOf(t, f);
        const int n = t.scaleKey.empty() ? 0 : static_cast<int>(std::lround(factNum(f, t.scaleKey)));
        if (m && !t.reactive && good(*m, "last") >= today - 1) { // still holds: kept fresh
            m->goods["last"] = today;
            m->goods["n"] = n;
            m->goods["i"] = static_cast<int>(std::lround(inten * 1000.0));
            m->salience = t.heat * inten;
            m->tick = w.now();
            continue;
        }
        if (m && t.reactive && today - good(*m, "day0") < t.onceDays) continue;
        if (roll01(w, c.id, t.id, today) >= noticeChance(t, c, work)) continue;
        if (!m) {
            c.memory.push_back(MemoryEntry{});
            m = &c.memory.back();
        }
        *m = MemoryEntry{};
        m->tick = w.now();
        m->type = memType;
        m->who = {c.id};
        m->object = t.scope == "family" ? (c.home != kNone ? c.home : kNone) : kNone;
        m->valence = moodValence(t.mood);
        m->salience = t.heat * inten;
        m->source = "seen";
        m->confidence = 1.0;
        m->goods["day0"] = today;
        m->goods["last"] = today;
        m->goods["n"] = n;
        m->goods["i"] = static_cast<int>(std::lround(inten * 1000.0));
        if (!t.fact.empty()) {
            const EntityId fid = ambientFact(w, c, t);
            m = findObs(c, memType, "seen"); // the registry may not move memories, but stay safe
            if (m) m->fact = fid;
        }
        if (m && !t.moodlet.empty() && t.moodletValue != 0.0) {
            const Tick until = w.now() + static_cast<Tick>(t.moodletDays * kTicksPerDay);
            bool had = false;
            for (auto& md : c.moodlets)
                if (md.id == t.moodlet) {
                    md.value = t.moodletValue;
                    md.until = std::max(md.until, until);
                    had = true;
                }
            if (!had) c.moodlets.push_back({t.moodlet, t.moodletValue, until});
        }
        noticed.push_back(t.id);
        trace(w, c, 'P', "ambient.noticed", {{"type", t.id}, {"n", n}});
    }
    // forget what stopped holding long ago; keep the hottest few
    c.memory.erase(std::remove_if(c.memory.begin(), c.memory.end(),
                                  [&](const MemoryEntry& m) {
                                      return isObs(m) && (today - good(m, "last", today) > R.maxAgeDays || !R.of(obsId(m)));
                                  }),
                   c.memory.end());
    std::vector<std::pair<double, size_t>> obs;
    for (size_t i = 0; i < c.memory.size(); ++i)
        if (isObs(c.memory[i])) {
            const AmbientType* t = R.of(obsId(c.memory[i]));
            obs.emplace_back(c.memory[i].salience * freshness(w, c.memory[i], *t), i);
        }
    if (obs.size() > R.maxPerPerson) {
        std::sort(obs.begin(), obs.end(), [](const auto& a, const auto& b) {
            return a.first != b.first ? a.first > b.first : a.second < b.second;
        });
        std::set<size_t> drop;
        for (size_t k = R.maxPerPerson; k < obs.size(); ++k) drop.insert(obs[k].second);
        std::vector<MemoryEntry> kept;
        kept.reserve(c.memory.size() - drop.size());
        for (size_t i = 0; i < c.memory.size(); ++i)
            if (!drop.count(i)) kept.push_back(std::move(c.memory[i]));
        c.memory = std::move(kept);
    }
    return noticed;
}

} // namespace

std::vector<std::string> noticeAmbient(World& w, Character& c) {
    if (c.isAnimal() || !c.body.alive) return {};
    if (ambientRules(w.content()).types.empty()) return {};
    return noticeWith(w, c, ambientSensors(w, c));
}

void ambientDaily(World& w) {
    const AmbientRules& R = ambientRules(w.content());
    if (R.types.empty()) return;
    std::map<EntityId, Sky> skies;
    for (auto& [id, c] : w.characters()) {
        if (c.isAnimal() || !c.body.alive || c.body.lifeYears() < 4) continue; // the very young notice nothing worth telling
        const EntityId s = settlementOf(w, c);
        auto it = skies.find(s);
        if (it == skies.end()) it = skies.emplace(s, skyOf(w, s)).first;
        noticeWith(w, c, sensorsWith(w, c, it->second));
    }
}

// --- telling ------------------------------------------------------------------------------

std::vector<Observation> observationsToTell(const World& w, const Character& c, const Character* other) {
    const AmbientRules& R = ambientRules(w.content());
    std::vector<Observation> out;
    if (R.types.empty() || !c.body.alive || c.isAnimal()) return out;
    const std::string work = workOf(c, R.workMinSkill);
    for (const auto& m : c.memory) {
        if (!isObs(m)) continue;
        const AmbientType* t = R.of(obsId(m));
        if (!t) continue;
        Observation o;
        o.memory = &m;
        o.type = t;
        o.heard = m.source != "seen";
        if (o.heard && !t->gossip) continue;
        o.topic = obsTopic(w, m, t);
        const EntityId owner = ownerOf(m);
        if (other) {
            if (owner == other->id) continue; // nobody is told of his own roof
            if (w.said().topicCount(c.id, other->id, o.topic) > 0 || w.said().topicCount(other->id, c.id, o.topic) > 0) continue;
            const MemoryEntry* theirs = findObs(*other, m.type, false);
            if (theirs && theirs->source != "seen" && ownerOf(*theirs) == owner) continue; // heard it already
            if (theirs && theirs->source == "seen" && t->scope == "settlement" && w.day() - good(*theirs, "last") <= 1)
                o.shared = true;
            if (theirs && theirs->source == "seen" && t->scope == "family" && kin(c, *other)) o.shared = true;
        }
        double weight = m.salience * freshness(w, m, *t);
        if (!work.empty()) weight *= mult(t->careWork, work);
        weight *= traitMult(c, t->careTraits);
        if (o.shared) weight *= R.sharedMult;
        if (o.heard) weight *= R.heardMult * std::max(0.2, m.confidence);
        else if (t->scope != "settlement") weight *= R.ownMult;
        o.weight = weight;
        if (o.weight < R.minWeight) continue;
        out.push_back(o);
    }
    std::stable_sort(out.begin(), out.end(), [](const Observation& a, const Observation& b) {
        if (a.weight != b.weight) return a.weight > b.weight;
        return a.memory->type < b.memory->type;
    });
    return out;
}

namespace {

// The hearer's own observation of the same topic he could answer with.
const Observation* echoOf(const std::vector<Observation>& his, const Observation& told) {
    for (const auto& o : his)
        if (!o.heard && o.type->topic == told.type->topic && o.memory->type != told.memory->type) return &o;
    return nullptr;
}

bool tellObs(World& w, Character& teller, Character& hearer, const Observation& o, const std::string& intent) {
    const AmbientRules& R = ambientRules(w.content());
    std::map<std::string, Ref> args;
    args["ambient"] = obsRef(*o.memory);
    const MemoryEntry told = *o.memory; // say() may grow the memory vector
    const AmbientType* t = o.type;
    Epistemic epi;
    epi.source = o.heard ? told.source : "seen";
    epi.confidence = told.confidence;
    epi.chain = told.chain;
    if (!say(w, teller, hearer, "small_talk", std::nullopt, epi, "", intent, args).ok()) return false;
    const std::string topic = o.topic;
    w.said().record("ambient", teller.id, hearer.id, topic, w.now());
    // the hearer's answer: agrees when he saw it too, else his own of the same topic, else takes it in
    const auto his = observationsToTell(w, hearer, &teller);
    const bool playerAnswers = hearer.controller.isPlayer() && !teller.controller.isPlayer(); // the talk window answers
    const Observation* echo = o.shared || playerAnswers ? nullptr : echoOf(his, o);
    if (playerAnswers) {
        // the player answers it himself (ambientTopics)
    } else if (o.shared) {
        say(w, hearer, teller, "small_talk_agree", std::nullopt, Epistemic{}, "", intent, args);
        w.said().record("ambient", hearer.id, teller.id, topic, w.now());
    } else if (echo) {
        std::map<std::string, Ref> a2;
        a2["ambient"] = obsRef(*echo->memory);
        const std::string topic2 = echo->topic;
        say(w, hearer, teller, "small_talk_echo", std::nullopt, Epistemic{}, "", intent, a2);
        w.said().record("ambient", hearer.id, teller.id, topic2, w.now());
    } else {
        say(w, hearer, teller, "small_talk_reply", std::nullopt, Epistemic{}, "", intent, args);
    }
    // word of it: the hearer now knows (heard), unless it is his own or he saw it
    if (!o.shared && (t->gossip || t->scope == "settlement") && ownerOf(told) != hearer.id &&
        !findObs(static_cast<const Character&>(hearer), told.type, true)) {
        MemoryEntry h = told;
        h.source = told.source == "seen" ? "heard" : "rumor";
        h.chain.insert(h.chain.begin(), teller.id);
        if (h.chain.size() > Epistemic::kMaxChain) h.chain.resize(Epistemic::kMaxChain);
        h.confidence = std::clamp(told.confidence * 0.9, 0.05, 1.0);
        h.salience = told.salience * 0.8;
        h.tick = w.now();
        bool replaced = false;
        for (auto& m : hearer.memory)
            if (m.type == told.type && m.source != "seen") {
                m = h;
                replaced = true;
                break;
            }
        if (!replaced) hearer.memory.push_back(std::move(h));
    }
    if (told.fact != kNone) // LR-262: the rumour of the event gets this retelling on its route
        recordRetelling(w, told.fact, teller.id, hearer.id, told.confidence, static_cast<int>(told.chain.size()) + 1);
    applyDeltas(hearer, teller.id, R.afterTold);
    applyDeltas(teller, hearer.id, R.afterTold);
    if (playerAnswers) {
        trace(w, teller, 'D', "ambient.told", {{"type", obsId(told)}, {"to", hearer.id}, {"player", true}});
        return true;
    }
    if (o.shared || echo) {
        applyDeltas(hearer, teller.id, R.afterShared);
        applyDeltas(teller, hearer.id, R.afterShared);
    }
    if (!o.heard && t->scope != "settlement" && moodValence(t->mood) < 0.0) applyDeltas(teller, hearer.id, R.afterSympathy);
    trace(w, teller, 'D', "ambient.told",
          {{"type", obsId(told)}, {"to", hearer.id}, {"shared", o.shared}, {"echo", echo != nullptr}, {"heard", o.heard}});
    return true;
}

} // namespace

bool smallTalk(World& w, Character& teller, Character& hearer, const std::string& talk, int turn, bool hotOnly) {
    if (teller.id == hearer.id || hearer.isAnimal() || !hearer.body.alive || teller.isAnimal()) return false;
    const AmbientRules& R = ambientRules(w.content());
    auto t = R.talks.find(talk);
    if (t == R.talks.end() || !t->second.on) return false;
    auto obs = observationsToTell(w, teller, &hearer);
    if (hotOnly)
        obs.erase(std::remove_if(obs.begin(), obs.end(), [&](const Observation& o) { return o.weight < t->second.hotFirst; }),
                  obs.end());
    if (obs.empty()) return false;
    const Observation& o = obs[static_cast<size_t>(std::max(0, turn)) % std::min<size_t>(obs.size(), 2)];
    return tellObs(w, teller, hearer, o, talk);
}

int answerLife(World& w, Character& answerer, Character& asker) {
    auto obs = observationsToTell(w, answerer, &asker);
    obs.erase(std::remove_if(obs.begin(), obs.end(), [](const Observation& o) { return o.heard; }), obs.end());
    // one's own life first: the home, work, health, kin before the weather
    std::stable_sort(obs.begin(), obs.end(), [](const Observation& a, const Observation& b) {
        const bool ao = a.type->scope != "settlement", bo = b.type->scope != "settlement";
        return ao != bo ? ao : false;
    });
    if (obs.empty())
        return say(w, answerer, asker, "life_fine", std::nullopt, Epistemic{}, "", "ask_life").ok() ? 1 : 0;
    const size_t before = answerer.ai.trace.size();
    if (!tellObs(w, answerer, asker, obs.front(), "ask_life")) return 0;
    int n = 0;
    for (size_t i = before; i < answerer.ai.trace.size(); ++i)
        n += answerer.ai.trace[i].code == "say.line" && answerer.ai.trace[i].params.value("speaker", kNone) == answerer.id;
    return std::max(1, n);
}

// --- small talk with the player -------------------------------------------------------------

bool openSmallTalk(World& w, Character& npc, Character& player, const std::string& talk) {
    if (npc.controller.isPlayer() || !player.controller.isPlayer()) return false;
    return smallTalk(w, npc, player, talk, 0);
}

namespace {

constexpr Tick kAnswerWithin = kTicksPerDay / 6; // a small talk left unanswered this long is let go

// The newest line between the two, if it is their small talk to me not answered yet: its ambient ref.
std::optional<Ref> pendingSmallTalk(const World& w, const Character& me, const Character& them) {
    for (auto it = me.ai.trace.rbegin(); it != me.ai.trace.rend(); ++it) {
        if (it->code != "say.line") continue;
        const EntityId sp = it->params.value("speaker", kNone), li = it->params.value("listener", kNone);
        if (!((sp == me.id && li == them.id) || (sp == them.id && li == me.id))) continue;
        if (sp != them.id || w.now() - it->tick > kAnswerWithin) return std::nullopt;
        const std::string act = it->params.value("act", std::string());
        if (act != "small_talk" && act != "small_talk_more") return std::nullopt;
        Utterance u;
        if (!it->params.contains("utt") || !fromJson(it->params["utt"], u)) return std::nullopt;
        auto a = u.args.find("ambient");
        if (a == u.args.end() || a->second.kind != "event") return std::nullopt;
        return a->second;
    }
    return std::nullopt;
}

MenuTopic ambientMenu(const std::string& act, const Ref& r) {
    MenuTopic t;
    t.act = act;
    t.topic = act + ":" + r.key + ":" + std::to_string(r.id);
    t.args["ambient"] = r;
    return t;
}

} // namespace

bool isAmbientTopic(const std::string& act) { return act.rfind("amb_", 0) == 0 || act == "small_talk"; }

std::vector<MenuTopic> ambientTopics(const World& w, const Character& me, const Character& them, size_t maxTell) {
    std::vector<MenuTopic> out;
    if (me.id == them.id || them.isAnimal() || !them.body.alive) return out;
    const AmbientRules& R = ambientRules(w.content());
    if (R.types.empty()) return out;
    if (const auto r = pendingSmallTalk(w, me, them)) {
        const AmbientType* t = R.of(r->key.substr(4));
        const std::string mood = t ? t->mood : "neutral";
        const bool theirs = r->id == them.id;
        const MemoryEntry* mine = findObs(me, r->key, true);
        if (mine && t && t->scope == "settlement") out.push_back(ambientMenu("amb_agree", *r));
        if (theirs && (mood == "sad" || mood == "alarm" || mood == "grumble")) out.push_back(ambientMenu("amb_sympathy", *r));
        if (theirs && mood == "glad") out.push_back(ambientMenu("amb_glad", *r));
        out.push_back(ambientMenu("amb_ask_more", *r));
        // his own of the same topic
        if (t)
            for (const auto& o : observationsToTell(w, me, &them))
                if (!o.heard && o.type->topic == t->topic && o.memory->type != r->key) {
                    MenuTopic e = ambientMenu("amb_echo", obsRef(*o.memory));
                    e.args["answer_to"] = *r;
                    out.push_back(std::move(e));
                    break;
                }
        out.push_back(ambientMenu("amb_shrug", *r));
    }
    size_t told = 0;
    for (const auto& o : observationsToTell(w, me, &them)) {
        if (told >= maxTell) break;
        MenuTopic t = ambientMenu("small_talk", obsRef(*o.memory));
        t.weight = o.weight;
        t.epi.source = o.heard ? o.memory->source : "seen";
        t.epi.confidence = o.memory->confidence;
        t.epi.chain = o.memory->chain;
        out.push_back(std::move(t));
        ++told;
    }
    return out;
}

int sayAmbientTopic(World& w, Character& me, Character& them, const MenuTopic& tp) {
    const AmbientRules& R = ambientRules(w.content());
    auto lines = [&](size_t from) {
        int n = 0;
        for (size_t i = from; i < me.ai.trace.size(); ++i) n += me.ai.trace[i].code == "say.line";
        return n;
    };
    const size_t before = me.ai.trace.size();
    if (tp.act == "small_talk") { // tell one's own: they answer it as anybody would
        for (const auto& o : observationsToTell(w, me, &them))
            if (tp.args.count("ambient") && obsRef(*o.memory) == tp.args.at("ambient")) {
                tellObs(w, me, them, o, "chat");
                break;
            }
        return lines(before);
    }
    auto ai = tp.args.find("ambient");
    if (ai == tp.args.end()) return 0;
    const Ref r = ai->second;
    std::map<std::string, Ref> args;
    args["ambient"] = r;
    const std::string topic = "obs:" + r.key.substr(4) + ":" + std::to_string(static_cast<long long>(r.num)) + ":" + std::to_string(r.id);
    if (tp.act == "amb_agree") {
        say(w, me, them, "small_talk_agree", std::nullopt, Epistemic{}, "", "chat", args);
        applyDeltas(them, me.id, R.afterShared);
        applyDeltas(me, them.id, R.afterShared);
        // they go on: the next thing on their mind, else a word that they are of one mind
        if (!smallTalk(w, them, me, "chat", 1)) say(w, them, me, "small_talk_pleased", std::nullopt, Epistemic{}, "", "chat", args);
    } else if (tp.act == "amb_sympathy" || tp.act == "amb_glad") {
        say(w, me, them, "small_talk_reply", std::nullopt, Epistemic{}, "", "chat", args);
        say(w, them, me, "small_talk_thanks", std::nullopt, Epistemic{}, "", "chat", args);
        applyDeltas(them, me.id, R.afterSympathy);
    } else if (tp.act == "amb_ask_more") {
        say(w, me, them, "small_talk_ask_more", std::nullopt, Epistemic{}, "", "chat", args);
        say(w, them, me, "small_talk_more", std::nullopt, Epistemic{}, "", "chat", args);
        applyDeltas(them, me.id, R.afterTold);
    } else if (tp.act == "amb_echo") {
        say(w, me, them, "small_talk_echo", std::nullopt, Epistemic{}, "", "chat", args);
        w.said().record("ambient", me.id, them.id, topic, w.now());
        say(w, them, me, "small_talk_reply", std::nullopt, Epistemic{}, "", "chat", args);
        applyDeltas(them, me.id, R.afterShared);
        applyDeltas(me, them.id, R.afterShared);
    } else if (tp.act == "amb_shrug") {
        say(w, me, them, "small_talk_shrug", std::nullopt, Epistemic{}, "", "chat", args);
        say(w, them, me, "small_talk_hurt", std::nullopt, Epistemic{}, "", "chat", args);
        applyDeltas(them, me.id, {{"affinity", -0.01}});
    } else return 0;
    trace(w, me, 'D', "ambient.answered", {{"act", tp.act}, {"to", them.id}, {"type", r.key}});
    return lines(before);
}

// --- lines ------------------------------------------------------------------------------

void addAmbientArgs(const Loc& loc, const std::string& lang, const World& w, const Utterance& u, Json& args) {
    const Ref* r = arg(u, "ambient");
    auto fallback = [&] {
        if (!args.contains("obs") || !args["obs"].is_string()) args["obs"] = loc.text(lang, "ambient.what.any", args);
        if (!args.contains("obs_heard")) args["obs_heard"] = args["obs"];
        if (!args.contains("whose")) args["whose"] = loc.noun(lang, "memory.somebody", "");
        args["obs_up"] = upperFirst(str(args["obs"]));
        args["obs_heard_up"] = upperFirst(str(args["obs_heard"]));
    };
    if (!r || r->kind != "event" || r->key.rfind(kPrefix, 0) != 0) {
        fallback(); // a line that may ask for these without an observation: nothing raw is left
        return;
    }
    const std::string id = r->key.substr(4);
    const Character* holder = nullptr;
    const MemoryEntry* m = obsMemory(w, u, *r, &holder);
    const Character* owner = w.person(r->id);
    // the clause in the owner's voice: {self} is whoever saw it
    Json own = args;
    if (owner) own["self"] = own["speaker"] = loc.personNoun(lang, *owner);
    if (m) own["n"] = good(*m, "n");
    const std::string what = "ambient.what." + id;
    args["obs"] = loc.has(lang, what) ? loc.text(lang, what, own) : loc.text(lang, "ambient.what.any", own);
    const std::string heard = "ambient.heard." + id;
    Json their = args;
    if (owner) their["whose"] = their["person"] = loc.personNoun(lang, *owner);
    if (m) their["n"] = good(*m, "n");
    args["obs_heard"] = loc.has(lang, heard) ? Json(loc.text(lang, heard, their)) : args["obs"];
    if (owner) args["whose"] = loc.personNoun(lang, *owner);
    if (m) {
        args["n"] = good(*m, "n");
        args["days"] = std::max(1, w.day() - good(*m, "day0") + 1);
    }
    args["obs_up"] = upperFirst(str(args["obs"]));
    args["obs_heard_up"] = upperFirst(str(args["obs_heard"]));
}

void installAmbientFacts() {
    registerFactProvider(
        "ambient",
        [](ContextFacts& f, const World& w, const Utterance& u) {
            const AmbientRules& R = ambientRules(w.content());
            if (const Character* sp = w.person(u.speaker)) {
                const std::string work = workOf(*sp, R.workMinSkill);
                if (!work.empty()) f.set("ambient.work", work);
            }
            if (const Character* li = w.person(u.listener)) {
                const std::string work = workOf(*li, R.workMinSkill);
                if (!work.empty()) f.set("ambient.listener_work", work);
            }
            // what a person mutters to himself (barks): the observations of today and yesterday
            if (u.act == "bark")
                if (const Character* sp = w.person(u.speaker))
                    for (const auto& m : sp->memory)
                        if (isObs(m) && m.source == "seen" && w.day() - good(m, "last") <= 1) f.add("ambient.self", obsId(m));
            const Ref* r = arg(u, "ambient");
            if (!r || r->kind != "event" || r->key.rfind(kPrefix, 0) != 0) return;
            const std::string id = r->key.substr(4);
            f.set("ambient", 1.0);
            f.set("ambient.id", id);
            if (const AmbientType* t = R.of(id)) {
                f.set("ambient.topic", t->topic);
                f.set("ambient.mood", t->mood);
                f.set("ambient.scope", t->scope);
            }
            const Character* holder = nullptr;
            const MemoryEntry* m = obsMemory(w, u, *r, &holder);
            if (!m || !holder) return;
            f.set("ambient.n", static_cast<double>(good(*m, "n")));
            f.set("ambient.intensity", good(*m, "i", 1000) / 1000.0);
            f.set("ambient.days", static_cast<double>(std::max(0, w.day() - good(*m, "day0"))));
            const EntityId owner = ownerOf(*m);
            if (owner == u.speaker) f.set("ambient.own", 1.0);
            else if (owner == u.listener) f.set("ambient.listeners", 1.0);
            else f.set("ambient.heard", 1.0);
            // the other one saw it too (a reply that agrees reads it from the speaker's side)
            const Character* other = w.person(holder->id == u.speaker ? u.listener : u.speaker);
            if (other)
                if (const MemoryEntry* theirs = findObs(*other, m->type, true); theirs && w.day() - good(*theirs, "last") <= 1)
                    f.set("ambient.both", 1.0);
        },
        {"ambient"});
}

namespace {
[[maybe_unused]] const bool kAmbientFactsInstalled = (installAmbientFacts(), true);
} // namespace

bool ambientFactKey(const std::string& k) { return k == "ambient" || k.rfind("ambient.", 0) == 0; }

void sampleAmbientFacts(const std::string& act, const DialogueRuleDef* target, ContextFacts& f) {
    static const std::set<std::string> acts = {"small_talk",        "small_talk_reply",  "small_talk_agree", "small_talk_echo",
                                               "small_talk_pleased", "small_talk_thanks", "small_talk_ask_more",
                                               "small_talk_more",    "small_talk_shrug",  "small_talk_hurt"};
    if (acts.count(act)) {
        f.set("ambient", 1.0);
        f.set("ambient.id", "rain_spell");
        f.set("ambient.topic", "weather");
        f.set("ambient.mood", "grumble");
        f.set("ambient.scope", "settlement");
        f.set("ambient.days", 1.0);
        f.set("ambient.n", 3.0);
        f.set("ambient.intensity", 0.7);
        f.set("ambient.own", 1.0);
    }
    if (!target) return;
    for (const auto& c : target->when) {
        if (!ambientFactKey(c.key)) continue;
        switch (c.op) {
        case Criterion::Op::Eq:
            if (c.values.empty()) break;
            if (c.key == "ambient.self") f.list[c.key] = {c.values.front()};
            else f.set(c.key, c.values.front());
            break;
        case Criterion::Op::Has: f.set(c.key, 1.0); break;
        case Criterion::Op::Gt: f.set(c.key, c.number + 0.1); break;
        case Criterion::Op::Ge: f.set(c.key, c.number); break;
        case Criterion::Op::Lt: f.set(c.key, c.number - 0.1); break;
        case Criterion::Op::Le: f.set(c.key, c.number); break;
        case Criterion::Op::Not:
            f.str.erase(c.key);
            f.num.erase(c.key);
            f.list.erase(c.key);
            break;
        default: break;
        }
        if (c.key == "ambient.heard" && c.op == Criterion::Op::Has) f.num.erase("ambient.own");
        if (c.key == "ambient.listeners" && c.op == Criterion::Op::Has) f.num.erase("ambient.own");
    }
}

void sampleAmbientArgs(const Loc& loc, const std::string& lang, Json& args) {
    const Json self = args.value("self", args.value("speaker", Json()));
    Json a = args;
    a["self"] = a["speaker"] = self;
    a["n"] = 3;
    args["obs"] = loc.text(lang, "ambient.what.rain_spell", a);
    Json b = args;
    b["whose"] = args.value("person", args.value("listener", Json()));
    b["n"] = 3;
    args["obs_heard"] = loc.has(lang, "ambient.heard.roof_damaged") ? Json(loc.text(lang, "ambient.heard.roof_damaged", b)) : args["obs"];
    args["whose"] = b["whose"];
    args["n"] = 3;
    args["days"] = 2;
    args["obs_up"] = upperFirst(str(args["obs"]));
    args["obs_heard_up"] = upperFirst(str(args["obs_heard"]));
}

} // namespace lr::sim

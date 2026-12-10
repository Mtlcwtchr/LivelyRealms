#include "sim/apprentice.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <mutex>
#include <stdexcept>

#include "sim/ai.hpp"
#include "sim/character.hpp"
#include "sim/data_fs.hpp"
#include "sim/player_asks.hpp"
#include "sim/stats.hpp"
#include "sim/world.hpp"

namespace lr::sim {

namespace {

constexpr const char* kState = "apprentice";
constexpr const char* kPair = "master_apprentice";

bool person(const Character* c) { return c && c->body.alive && !c->isAnimal(); }
int years(const Character& c) { return c.body.lifeYears(); }
bool adult(const Character& c) { return c.body.stage() == "adult" || c.body.stage() == "elder"; }

const ApprenticeRules& R(const World& w) { return apprenticeRules(w.content()); }

Json& bonds(World& w) {
    Json& s = w.moduleState(kState);
    if (!s.is_object()) s = Json::object();
    if (!s.contains("bonds") || !s["bonds"].is_array()) s["bonds"] = Json::array();
    return s["bonds"];
}

const Json* bondsC(const World& w) {
    const Json* s = w.moduleState(kState);
    if (!s || !s->is_object() || !s->contains("bonds") || !(*s)["bonds"].is_array()) return nullptr;
    return &(*s)["bonds"];
}

Json* bondOf(World& w, EntityId master, EntityId pupil) {
    for (Json& b : bonds(w))
        if (b.value("master", kNone) == master && b.value("pupil", kNone) == pupil) return &b;
    return nullptr;
}

void readMap(const Json& j, const char* key, std::map<std::string, double>& out) {
    if (!j.contains(key) || !j[key].is_object()) return;
    out.clear();
    for (const auto& [k, v] : j[key].items())
        if (v.is_number()) out[k] = v.get<double>();
}

double relSum(const Character& from, EntityId to, const std::map<std::string, double>& weights) {
    auto it = from.relations.find(to);
    if (it == from.relations.end()) return 0.0;
    double s = 0.0;
    for (const auto& [axis, k] : weights) s += k * it->second.get(axis);
    return s;
}

double attrOf(const Character& c, const std::string& a) {
    if (auto it = c.attrsNow.find(a); it != c.attrsNow.end()) return it->second;
    if (auto it = c.attrs.find(a); it != c.attrs.end()) return it->second;
    return 0.5;
}

double skillOf(const Character& c, const std::string& k) {
    auto it = c.skills.find(k);
    return it == c.skills.end() ? 0.0 : it->second;
}

bool kin(const Character& a, const Character& b) {
    return (a.status.dynasty != kNone && a.status.dynasty == b.status.dynasty) ||
           (a.status.family != kNone && a.status.family == b.status.family);
}

double clampChance(const ApprenticeRules& r, double p) { return std::clamp(p, r.minChance, r.maxChance); }

// One roll a day per pair and kind: asking again the same day gets the same answer.
bool roll(const World& w, EntityId a, EntityId b, const char* what, double p) {
    Rng rng = agentRng(w.seed(), a, w.now() / kTicksPerDay, std::string("appr:") + what + ":" + std::to_string(b));
    return rng.uniform() < p;
}

// Same as village_life's: the person joins another household (members, home, the things known).
void moveToFamily(World& w, Character& c, EntityId famId, const std::string& role) {
    if (c.status.family == famId) {
        c.status.role = role;
        return;
    }
    if (auto old = w.families().find(c.status.family); old != w.families().end()) {
        auto& m = old->second.members;
        m.erase(std::remove(m.begin(), m.end(), c.id), m.end());
    }
    auto nf = w.families().find(famId);
    if (nf == w.families().end()) return;
    nf->second.members.push_back(c.id);
    c.status.family = famId;
    c.status.role = role;
    c.status.settlement = nf->second.settlement;
    c.home = nf->second.storage;
    for (EntityId id : nf->second.members) {
        if (id == c.id) continue;
        Character* m = w.character(id);
        if (!m) continue;
        Relation& a = c.relations[id];
        Relation& b = m->relations[c.id];
        a.familiarity = std::max(a.familiarity, 0.6);
        b.familiarity = std::max(b.familiarity, 0.6);
        a.affinity = std::max(a.affinity, 0.2);
        b.affinity = std::max(b.affinity, 0.2);
    }
    for (const auto& [oid, o] : w.objects())
        if (o.ownerFamily == famId) c.knownObjects.insert(oid);
}

void pair(World& w, Character& master, Character& pupil, bool on) {
    auto one = [&](Character& x, Character& y) {
        if (on) x.status.pairs[y.id].insert(kPair);
        else if (auto it = x.status.pairs.find(y.id); it != x.status.pairs.end()) {
            it->second.erase(kPair);
            if (it->second.empty()) x.status.pairs.erase(it);
        }
    };
    one(master, pupil);
    one(pupil, master);
    w.chronicle(on ? "status_pair" : "status_pair_end", {master.id, pupil.id},
                std::string(on ? "chronicle.status_pair." : "chronicle.status_pair_end.") + kPair,
                {{"a", master.id}, {"b", pupil.id}, {"pair", kPair}});
}

bool together(const World& w, const Character& a, const Character& b) {
    return a.under == b.under && dist(a.pos, b.pos) <= R(w).rangeM;
}

// A lesson of `ticks` at `master`: the knowledge the pupil lacks first, else the skill.
void lesson(World& w, Character& master, Character& pupil, Json& bond, double ticks) {
    const ApprenticeRules& r = R(w);
    const auto what = teachable(w, master, pupil);
    if (what.empty()) return;
    const std::string& k = what.front();
    if (!pupil.knowledge.count(k)) {
        Json& prog = bond["lesson"];
        if (!prog.is_object()) prog = Json::object();
        const double done = prog.value(k, 0.0) + ticks * r.knowledgeMult;
        const KnowledgeDef& kd = w.content().knowledge.at(k);
        if (done + 1e-9 >= static_cast<double>(std::max<Tick>(1, kd.learnTicks))) {
            pupil.knowledge.insert(k);
            pupil.skills[k] = std::max(skillOf(pupil, k), r.startSkill);
            prog.erase(k);
            w.remember(pupil, MemoryEntry{0, "learned_skill", {master.id}, kNone, 0.4, 0.0, "seen", 1.0});
            trace(w, pupil, 'S', "apprentice.learned", {{"master", master.id}, {"knowledge", k}});
        } else {
            prog[k] = done;
        }
        return;
    }
    const double gap = skillOf(master, k) - skillOf(pupil, k);
    if (gap <= 0.0) return;
    const double gain = r.skillPerLesson * gap * ticks / std::max<double>(1.0, static_cast<double>(r.lessonEvery));
    if (statRules(w.content())) practiceSkill(w, pupil, k, gain);
    else pupil.skills[k] = std::clamp(skillOf(pupil, k) + gain, 0.0, 1.0);
}

void endBondAt(World& w, size_t i, const std::string& reason) {
    Json& bs = bonds(w);
    const Json b = bs[i];
    bs.erase(bs.begin() + static_cast<std::ptrdiff_t>(i));
    Character* m = w.character(b.value("master", kNone));
    Character* p = w.character(b.value("pupil", kNone));
    if (m && p) {
        pair(w, *m, *p, false);
        if (reason == "graduated" || reason == "term")
            for (const auto& [axis, dv] : R(w).doneRel) {
                if (double* v = m->relations[p->id].axis(axis)) *v = std::clamp(*v + dv, -1.0, 1.0);
                if (double* v = p->relations[m->id].axis(axis)) *v = std::clamp(*v + dv, -1.0, 1.0);
            }
        if (p->body.alive) w.remember(*p, MemoryEntry{0, "apprentice_done", {m->id}, kNone, 0.3, 0.0, "seen", 1.0});
    }
    if (p) {
        if (p->deal.is_object()) p->deal.erase("apprentice");
        const EntityId home = b.value("home_was", kNone);
        if (home != kNone && p->home == (m ? m->home : kNone)) p->home = home;
        w.chronicle("apprentice_end", {b.value("master", kNone), p->id}, "chronicle.apprentice." + reason,
                    {{"a", b.value("master", kNone)}, {"b", p->id}});
    }
}

// The shelter of a settlement: the household keeping a shrine, else the most pious one.
EntityId shelterOf(const World& w, EntityId settlement) {
    const ApprenticeRules& r = R(w);
    auto st = w.settlements().find(settlement);
    if (st == w.settlements().end()) return kNone;
    for (const auto& [oid, o] : w.objects()) {
        if (o.ownerFamily == kNone || std::find(r.shelterObjects.begin(), r.shelterObjects.end(), o.type) == r.shelterObjects.end())
            continue;
        if (std::find(st->second.families.begin(), st->second.families.end(), o.ownerFamily) != st->second.families.end())
            return o.ownerFamily;
    }
    EntityId best = kNone;
    double piety = r.shelterMinPiety;
    for (EntityId fid : st->second.families) {
        auto f = w.families().find(fid);
        if (f == w.families().end()) continue;
        for (EntityId m : f->second.members) {
            const Character* c = w.character(m);
            if (person(c) && adult(*c) && c->piety >= piety) piety = c->piety, best = fid;
        }
    }
    return best;
}

bool hasAdult(const World& w, EntityId family, EntityId except = kNone) {
    auto f = w.families().find(family);
    if (f == w.families().end()) return false;
    for (EntityId m : f->second.members) {
        const Character* c = w.character(m);
        if (m != except && person(c) && adult(*c)) return true;
    }
    return false;
}

bool hasChild(const World& w, EntityId family) {
    auto f = w.families().find(family);
    if (f == w.families().end()) return false;
    for (EntityId m : f->second.members) {
        const Character* c = w.character(m);
        if (person(c) && years(*c) < R(w).childUnderYears) return true;
    }
    return false;
}

const Character* headOf(const World& w, EntityId family) {
    auto f = w.families().find(family);
    if (f == w.families().end()) return nullptr;
    const Character* best = nullptr;
    for (EntityId m : f->second.members) {
        const Character* c = w.character(m);
        if (!person(c) || !adult(*c)) continue;
        if (!best || c->status.role == "head") best = c;
    }
    return best;
}

// An orphan goes to kin (a household of the dynasty in the settlement with an adult) or the shelter.
void placeOrphan(World& w, Character& c) {
    const Family* own = w.familyOf(c);
    EntityId best = kNone;
    double food = -1.0;
    if (c.status.dynasty != kNone)
        for (const auto& [fid, f] : w.families()) {
            if (fid == c.status.family || f.dynasty != c.status.dynasty || f.settlement != c.status.settlement) continue;
            if (!hasAdult(w, fid)) continue;
            const Character* h = headOf(w, fid);
            const double d = h ? homeFoodDays(w, *h) : 0.0;
            if (d > food) food = d, best = fid;
        }
    std::string how = "orphan_kin";
    if (best == kNone) {
        best = shelterOf(w, c.status.settlement);
        how = "orphan_shelter";
    }
    if (best == kNone || (own && own->id == best)) return;
    moveToFamily(w, c, best, how == "orphan_kin" ? "kin" : "ward");
    w.remember(c, MemoryEntry{0, "orphaned", {}, kNone, -0.5, 0.0, "seen", 1.0});
    const Character* h = headOf(w, best);
    w.chronicle("orphan_taken", {c.id}, "chronicle.apprentice." + how, {{"a", h ? h->id : kNone}, {"b", c.id}});
}

// NPC: a youth with few trades looks for a master in the settlement.
void seekMaster(World& w, Character& c) {
    const ApprenticeRules& r = R(w);
    if (c.controller.isPlayer() || masterOf(w, c.id) != kNone) return;
    const int y = years(c);
    if (y < r.pupilMinYears || y > r.pupilMaxYears) return;
    int trades = 0;
    for (const auto& [k, v] : c.skills) trades += c.knowledge.count(k) && v >= r.teachMin;
    if (trades >= r.seekUntilKnows) return;
    Rng rng = w.rng(c.id, "appr:seek");
    if (!rng.chance(r.seekDaily)) return;
    Character* best = nullptr;
    double score = 0.0;
    for (auto& [id, m] : w.characters()) {
        if (!person(&m) || id == c.id || m.status.settlement != c.status.settlement || !adult(m)) continue;
        if (m.status.family == c.status.family && c.status.family != kNone) continue; // the household teaches anyway
        const double p = apprenticeChance(w, m, c, true) * apprenticeChance(w, c, m, false);
        const double s = p * static_cast<double>(teachable(w, m, c).size());
        if (s > score) score = s, best = &m;
    }
    if (!best) return;
    if (asksPlayer(c, *best)) {
        postAsk(w, *best, c, "apprentice", Json::object());
        return;
    }
    if (rng.chance(apprenticeChance(w, *best, c, true))) startApprenticeship(w, *best, c);
}

// A childless couple (or the shelter asking the player's house) takes a ward.
void adoptWards(World& w) {
    const ApprenticeRules& r = R(w);
    std::vector<EntityId> wards;
    for (const auto& [id, c] : w.characters())
        if (person(&c) && isWard(c)) wards.push_back(id);
    if (wards.empty()) return;
    for (const auto& [fid, f] : w.families()) {
        if (wards.empty()) break;
        if (hasChild(w, fid)) continue;
        Character* taker = nullptr;
        for (EntityId m : f.members) {
            Character* c = w.character(m);
            if (person(c) && adult(*c) && c->status.spouse != kNone && (!taker || c->controller.isPlayer())) taker = c;
        }
        if (!taker) continue;
        for (size_t i = 0; i < wards.size(); ++i) {
            Character* ward = w.character(wards[i]);
            if (!ward || ward->status.settlement != taker->status.settlement || ward->status.family == fid) continue;
            const Character* keeper = headOf(w, ward->status.family);
            Rng rng = w.rng(taker->id, "appr:adopt");
            if (taker->controller.isPlayer()) {
                if (keeper && !keeper->controller.isPlayer() && rng.chance(r.askPlayerDaily))
                    postAsk(w, *taker, *keeper, "adopt", {{"ward", ward->id}});
                break;
            }
            if (homeFoodDays(w, *taker) < r.keeperFoodDays || !rng.chance(r.adoptDaily)) break;
            if (!rng.chance(adoptChance(w, *taker, *ward))) break;
            adoptInto(w, *taker, *ward, "adopted");
            wards.erase(wards.begin() + static_cast<std::ptrdiff_t>(i));
            break;
        }
    }
}

int playerOf(const Command& cmd) {
    if (cmd.args.contains("player")) return cmd.args["player"].get<int>();
    if (cmd.source.rfind("player:", 0) == 0) return std::stoi(cmd.source.substr(7));
    return 0;
}

std::string pct(double p) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.2f", p);
    return buf;
}

bool handle(World& w, Command& cmd) {
    static const std::vector<std::string> kTypes = {"apprentice_quote", "apprentice_ask", "apprentice_take",
                                                    "apprentice_end", "adopt_quote", "adopt"};
    if (std::find(kTypes.begin(), kTypes.end(), cmd.type) == kTypes.end()) return false;
    Character* me = w.character(cmd.args.at("id").get<EntityId>());
    if (!me) throw std::runtime_error("no such character");
    const bool byPlayer = cmd.source.rfind("player:", 0) == 0 || cmd.args.contains("player");
    if (byPlayer && (!me->controller.isPlayer() || me->controller.playerId != playerOf(cmd)))
        throw std::runtime_error("not controlled by player");
    auto other = [&](const char* key) -> Character& {
        Character* o = w.character(cmd.args.at(key).get<EntityId>());
        if (!person(o) || o->id == me->id) throw std::runtime_error("no such person");
        return *o;
    };
    if (cmd.type == "apprentice_quote") {
        Character& o = other("other");
        const bool meLearns = cmd.args.value("as", std::string("pupil")) == "pupil";
        // the other decides: as master when I would learn, else as pupil
        cmd.result = "ok:" + pct(meLearns ? apprenticeChance(w, o, *me, true) : apprenticeChance(w, o, *me, false));
    } else if (cmd.type == "apprentice_ask" || cmd.type == "apprentice_take") {
        const bool meLearns = cmd.type == "apprentice_ask";
        Character& o = other(meLearns ? "master" : "pupil");
        Character& master = meLearns ? o : *me;
        Character& pupil = meLearns ? *me : o;
        const double p = apprenticeChance(w, o, *me, meLearns);
        if (p <= 0.0) cmd.result = "rejected:cannot";
        else if (!o.controller.isPlayer() && !roll(w, o.id, me->id, meLearns ? "teach" : "learn", p)) {
            cmd.result = "refused";
            w.remember(*me, MemoryEntry{0, "was_refused", {o.id}, kNone, -0.1, 0.0, "seen", 1.0});
        } else if (o.controller.isPlayer()) {
            cmd.result = "rejected:ask_them";   // another player answers for themselves
        } else {
            cmd.result = startApprenticeship(w, master, pupil) ? "ok" : "rejected:cannot";
        }
    } else if (cmd.type == "apprentice_end") {
        Character& o = other("other");
        const bool ok = endApprenticeship(w, me->id, o.id, "left") || endApprenticeship(w, o.id, me->id, "left");
        cmd.result = ok ? "ok" : "rejected:no_bond";
    } else if (cmd.type == "adopt_quote") {
        cmd.result = "ok:" + pct(adoptChance(w, *me, other("who")));
    } else {
        Character& o = other("who");
        const double p = adoptChance(w, *me, o);
        if (p <= 0.0) cmd.result = "rejected:cannot";
        else if (!roll(w, o.id, me->id, "adopt", p)) cmd.result = "refused";
        else cmd.result = adoptInto(w, *me, o, adult(o) ? "joined" : "adopted") ? "ok" : "rejected:cannot";
    }
    return true;
}

} // namespace

ApprenticeRules ApprenticeRules::fromJson(const Json& root) {
    ApprenticeRules r;
    const Json& j = root.contains("apprentice") ? root["apprentice"] : root;
    r.on = j.value("on", r.on);
    r.teachMin = j.value("teach_min", r.teachMin);
    r.graduateShare = j.value("graduate_share", r.graduateShare);
    if (j.contains("pupil_years") && j["pupil_years"].is_array() && j["pupil_years"].size() == 2)
        r.pupilMinYears = j["pupil_years"][0].get<int>(), r.pupilMaxYears = j["pupil_years"][1].get<int>();
    r.maxPupils = j.value("max_pupils", r.maxPupils);
    r.termDays = j.value("term_days", r.termDays);
    r.rangeM = j.value("range_m", r.rangeM);
    r.lessonEvery = std::max<Tick>(1, j.value("lesson_every", r.lessonEvery));
    r.knowledgeMult = j.value("knowledge_mult", r.knowledgeMult);
    r.skillPerLesson = j.value("skill_per_lesson", r.skillPerLesson);
    r.startSkill = j.value("start_skill", r.startSkill);
    r.practiceMult = j.value("practice_mult", r.practiceMult);
    r.householdMult = j.value("household_mult", r.householdMult);
    r.livesInUnderYears = j.value("lives_in_under_years", r.livesInUnderYears);
    r.learnActMult = j.value("learn_act_mult", r.learnActMult);
    r.seekDaily = j.value("seek_daily", r.seekDaily);
    r.seekUntilKnows = j.value("seek_until_knows", r.seekUntilKnows);
    r.pupilPriority = j.value("pupil_priority", r.pupilPriority);
    if (j.contains("accept") && j["accept"].is_object()) {
        const Json& a = j["accept"];
        r.acceptBase = a.value("base", r.acceptBase);
        readMap(a, "rel", r.acceptRel);
        r.acceptKin = a.value("kin", r.acceptKin);
        readMap(a, "pupil_attrs", r.acceptPupilAttrs);
        r.acceptMasterSkill = a.value("master_skill", r.acceptMasterSkill);
        r.perPupil = a.value("per_pupil", r.perPupil);
        r.minChance = a.value("min", r.minChance);
        r.maxChance = a.value("max", r.maxChance);
    }
    readMap(j, "done_rel", r.doneRel);
    const Json& ad = root.contains("adoption") ? root["adoption"] : Json::object();
    if (ad.is_object()) {
        r.adoptOn = ad.value("on", r.adoptOn);
        r.childUnderYears = ad.value("child_under_years", r.childUnderYears);
        if (ad.contains("shelter_objects") && ad["shelter_objects"].is_array())
            r.shelterObjects = ad["shelter_objects"].get<std::vector<std::string>>();
        r.shelterMinPiety = ad.value("shelter_min_piety", r.shelterMinPiety);
        r.adoptDaily = ad.value("adopt_daily", r.adoptDaily);
        r.askPlayerDaily = ad.value("ask_player_daily", r.askPlayerDaily);
        r.renameChild = ad.value("rename_child", r.renameChild);
        r.adoptAdultBase = ad.value("adult_base", r.adoptAdultBase);
        readMap(ad, "adult_rel", r.adoptAdultRel);
        r.keeperBase = ad.value("keeper_base", r.keeperBase);
        readMap(ad, "keeper_rel", r.keeperRel);
        r.keeperFoodDays = ad.value("keeper_food_days", r.keeperFoodDays);
    }
    return r;
}

const ApprenticeRules& apprenticeRules(const Content& c) {
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<ApprenticeRules>> cache;
    static const ApprenticeRules kDefaults;
    if (c.dir.empty()) return kDefaults;
    std::lock_guard<std::mutex> lock(mu);
    auto it = cache.find(data::cacheKey(c.dir));
    if (it != cache.end()) return *it->second;
    auto r = std::make_unique<ApprenticeRules>();
    data::InFile f(std::filesystem::path(c.dir) / "apprentice.json");
    if (f) {
        try {
            *r = ApprenticeRules::fromJson(Json::parse(f));
        } catch (const std::exception&) {
            // a broken file keeps the defaults; checkApprentice reports it
        }
    }
    auto* out = r.get();
    cache[data::cacheKey(c.dir)] = std::move(r);
    return *out;
}

EntityId masterOf(const World& w, EntityId pupil) {
    if (const Json* bs = bondsC(w))
        for (const Json& b : *bs)
            if (b.value("pupil", kNone) == pupil) return b.value("master", kNone);
    return kNone;
}

std::vector<EntityId> pupilsOf(const World& w, EntityId master) {
    std::vector<EntityId> out;
    if (const Json* bs = bondsC(w))
        for (const Json& b : *bs)
            if (b.value("master", kNone) == master) out.push_back(b.value("pupil", kNone));
    return out;
}

std::vector<std::string> teachable(const World& w, const Character& master, const Character& pupil) {
    const ApprenticeRules& r = R(w);
    const Content& ct = w.content();
    std::vector<std::string> lacks, better;
    for (const auto& [k, v] : master.skills) {
        if (v < r.teachMin || !master.knowledge.count(k) || !ct.knowledge.count(k)) continue;
        if (!pupil.knowledge.count(k)) {
            bool ready = true;   // its requirements first (taught before, or known)
            for (const auto& req : ct.knowledge.at(k).requiresKnowledge) ready = ready && pupil.knowledge.count(req);
            if (ready) lacks.push_back(k);
            continue;
        }
        if (skillOf(pupil, k) < r.graduateShare * v) better.push_back(k);
    }
    // the requirements of what is lacked, when the master can teach them, come as their own lessons
    auto gapOf = [&](const std::string& k) { return skillOf(master, k) - skillOf(pupil, k); };
    std::sort(better.begin(), better.end(), [&](const std::string& a, const std::string& b) { return gapOf(a) > gapOf(b); });
    lacks.insert(lacks.end(), better.begin(), better.end());
    return lacks;
}

double apprenticeChance(const World& w, const Character& decider, const Character& other, bool asMaster) {
    const ApprenticeRules& r = R(w);
    if (!r.on || !person(&decider) || !person(&other) || decider.id == other.id) return 0.0;
    const Character& master = asMaster ? decider : other;
    const Character& pupil = asMaster ? other : decider;
    if (!adult(master) || masterOf(w, pupil.id) != kNone || masterOf(w, master.id) == pupil.id) return 0.0;
    if (years(pupil) < r.pupilMinYears) return 0.0;
    if (static_cast<int>(pupilsOf(w, master.id).size()) >= r.maxPupils) return 0.0;
    const auto what = teachable(w, master, pupil);
    if (what.empty()) return 0.0;
    double p = r.acceptBase + relSum(decider, other.id, r.acceptRel) + (kin(master, pupil) ? r.acceptKin : 0.0);
    if (asMaster) {
        for (const auto& [a, k] : r.acceptPupilAttrs) p += k * (attrOf(pupil, a) - 0.5);
        p -= r.perPupil * static_cast<double>(pupilsOf(w, master.id).size());
    } else {
        double best = 0.0;
        for (const auto& k : what) best = std::max(best, skillOf(master, k));
        p += r.acceptMasterSkill * best;
    }
    return clampChance(r, p);
}

bool startApprenticeship(World& w, Character& master, Character& pupil) {
    const ApprenticeRules& r = R(w);
    if (!person(&master) || !person(&pupil) || master.id == pupil.id || masterOf(w, pupil.id) != kNone) return false;
    if (teachable(w, master, pupil).empty()) return false;
    Json b = {{"master", master.id}, {"pupil", pupil.id}, {"since", w.now()},
              {"until", w.now() + static_cast<Tick>(r.termDays) * kTicksPerDay}, {"lesson", Json::object()}};
    if (years(pupil) < r.livesInUnderYears && master.home != kNone && pupil.home != master.home) {
        b["home_was"] = pupil.home;
        pupil.home = master.home;
    }
    bonds(w).push_back(b);
    if (!pupil.deal.is_object()) pupil.deal = Json::object();
    pupil.deal["apprentice"] = {{"master", master.id}, {"family", master.status.family}};
    pair(w, master, pupil, true);
    w.remember(pupil, MemoryEntry{0, "became_apprentice", {master.id}, kNone, 0.3, 0.0, "seen", 1.0});
    w.remember(master, MemoryEntry{0, "took_apprentice", {pupil.id}, kNone, 0.2, 0.0, "seen", 1.0});
    trace(w, pupil, 'S', "apprentice.start", {{"master", master.id}});
    return true;
}

bool endApprenticeship(World& w, EntityId master, EntityId pupil, const std::string& reason) {
    Json& bs = bonds(w);
    for (size_t i = 0; i < bs.size(); ++i)
        if (bs[i].value("master", kNone) == master && bs[i].value("pupil", kNone) == pupil) {
            endBondAt(w, i, reason);
            return true;
        }
    return false;
}

double teacherPracticeMult(const World& w, const Character& c, const std::string& skill) {
    const ApprenticeRules& r = R(w);
    if (!r.on) return 1.0;
    const double mine = skillOf(c, skill);
    if (const EntityId m = masterOf(w, c.id); m != kNone)
        if (const Character* mc = w.character(m); person(mc) && skillOf(*mc, skill) > mine && together(w, c, *mc))
            return r.practiceMult;
    if (const Family* f = w.familyOf(c))
        for (EntityId id : f->members) {
            const Character* o = w.character(id);
            if (id != c.id && person(o) && adult(*o) && skillOf(*o, skill) > mine + 0.1 && together(w, c, *o))
                return r.householdMult;
        }
    return 1.0;
}

bool isOrphan(const World& w, const Character& c) {
    if (!person(&c) || years(c) >= R(w).childUnderYears || isWard(c)) return false;
    return c.status.family == kNone || !hasAdult(w, c.status.family, c.id);
}

bool isWard(const Character& c) { return c.status.role == "ward"; }

double adoptChance(const World& w, const Character& taker, const Character& who) {
    const ApprenticeRules& r = R(w);
    if (!r.adoptOn || !person(&taker) || !person(&who) || taker.id == who.id || !adult(taker)) return 0.0;
    if (taker.status.family == kNone || who.status.family == taker.status.family) return 0.0;
    if (who.controller.isPlayer()) return 0.0;
    if (years(who) < r.childUnderYears) {
        if (!isWard(who) && !isOrphan(w, who)) return 0.0;   // a child with a family is not given away
        const Character* keeper = isWard(who) ? headOf(w, who.status.family) : nullptr;
        if (!keeper || keeper->id == taker.id) return 1.0;
        double p = r.keeperBase + relSum(*keeper, taker.id, r.keeperRel);
        if (homeFoodDays(w, taker) < r.keeperFoodDays) p -= 0.3;
        return clampChance(r, p);
    }
    if (who.status.spouse != kNone) return 0.0;   // a married one goes with their spouse, not alone
    return clampChance(r, r.adoptAdultBase + relSum(who, taker.id, r.adoptAdultRel));
}

bool adoptInto(World& w, Character& taker, Character& who, const std::string& how) {
    const ApprenticeRules& r = R(w);
    if (!person(&taker) || !person(&who) || taker.status.family == kNone || who.status.family == taker.status.family) return false;
    const bool child = years(who) < r.childUnderYears;
    moveToFamily(w, who, taker.status.family, child ? "child" : "kin");
    who.status.dynasty = taker.status.dynasty;
    if (child) {
        auto addChild = [&](Character& parent) {
            if (std::find(parent.status.children.begin(), parent.status.children.end(), who.id) == parent.status.children.end())
                parent.status.children.push_back(who.id);
        };
        addChild(taker);
        if (Character* sp = w.character(taker.status.spouse); person(sp) && sp->status.family == taker.status.family) addChild(*sp);
        if (r.renameChild)
            if (const Family* f = w.familyOf(taker); f && !f->name.empty()) {
                const auto sp = who.name.find(' ');
                who.name = (sp == std::string::npos ? who.name : who.name.substr(0, sp)) + " " + f->name;
            }
        Relation& a = taker.relations[who.id];
        Relation& b = who.relations[taker.id];
        a.affinity = std::max(a.affinity, 0.4);
        b.trust = std::max(b.trust, 0.3);
    }
    w.remember(who, MemoryEntry{0, "adopted", {taker.id}, kNone, 0.5, 0.0, "seen", 1.0});
    w.remember(taker, MemoryEntry{0, "adopted", {who.id}, kNone, 0.4, 0.0, "seen", 1.0});
    w.chronicle("adopted", {taker.id, who.id}, "chronicle.apprentice." + how, {{"a", taker.id}, {"b", who.id}});
    trace(w, who, 'S', "adopt." + how, {{"by", taker.id}});
    return true;
}

void apprenticeAfterAct(World& w, Character& actor, const InteractionDef& d, Character* targetChar, bool success) {
    if (!success || !targetChar || (d.baseId != "learn" && d.id != "learn" && d.id.rfind("learn#", 0) != 0)) return;
    if (masterOf(w, actor.id) != targetChar->id) {
        // without a bond the act still teaches: a lesson of its length from whoever knows it
        Json b = {{"lesson", actor.deal.is_object() && actor.deal.contains("lessons") ? actor.deal["lessons"] : Json::object()}};
        lesson(w, *targetChar, actor, b, static_cast<double>(d.duration) * R(w).learnActMult);
        if (!actor.deal.is_object()) actor.deal = Json::object();
        actor.deal["lessons"] = b["lesson"];
        if (actor.deal["lessons"].empty()) actor.deal.erase("lessons");
        return;
    }
    if (Json* b = bondOf(w, targetChar->id, actor.id))
        lesson(w, *targetChar, actor, *b, static_cast<double>(d.duration) * R(w).learnActMult);
}

bool apprenticeAskAnswered(World& w, Character& player, Character& from, const Json& ask, bool accept, std::string& why) {
    const std::string kind = ask.value("kind", std::string());
    if (!accept) return true;
    if (kind == "apprentice") {
        if (!startApprenticeship(w, player, from)) return why = "ask_cannot", false;
        return true;
    }
    if (kind == "adopt") {
        Character* ward = w.character(ask.value("ward", kNone));
        if (!person(ward) || !isWard(*ward)) return why = "ask_cannot", false;
        if (!adoptInto(w, player, *ward, "adopted")) return why = "ask_cannot", false;
        return true;
    }
    return why = "ask_unknown", false;
}

Json bondOffers(const World& w, const Character& me, const Character& them) {
    Json out = Json::array();
    if (!person(&me) || !person(&them) || them.controller.isPlayer()) return out;
    auto add = [&](const std::string& cmd, Json args, const std::string& text, double p) {
        args["id"] = me.id;
        out.push_back({{"cmd", cmd}, {"args", args}, {"text", text}, {"chance", std::round(p * 100.0) / 100.0}});
    };
    if (masterOf(w, me.id) == them.id || masterOf(w, them.id) == me.id) {
        add("apprentice_end", {{"other", them.id}}, "ui2d.talk.bond.end", 1.0);
    } else {
        if (const double p = apprenticeChance(w, them, me, true); p > 0.0)
            add("apprentice_ask", {{"master", them.id}}, "ui2d.talk.bond.ask_master", p);
        if (const double p = apprenticeChance(w, them, me, false); p > 0.0)
            add("apprentice_take", {{"pupil", them.id}}, "ui2d.talk.bond.take_pupil", p);
    }
    if (const double p = adoptChance(w, me, them); p > 0.0)
        add("adopt", {{"who", them.id}}, adult(them) ? "ui2d.talk.bond.join_house" : "ui2d.talk.bond.adopt", p);
    return out;
}

void apprenticeTick(World& w) {
    const ApprenticeRules& r = R(w);
    if (!r.on || w.now() % r.lessonEvery != 0) return;
    const Json* bs = bondsC(w);
    if (!bs || bs->empty()) return;
    Json& all = bonds(w);
    for (size_t i = all.size(); i-- > 0;) {
        Json& b = all[i];
        Character* m = w.character(b.value("master", kNone));
        Character* p = w.character(b.value("pupil", kNone));
        if (!person(m) || !person(p)) {
            endBondAt(w, i, "death");
            continue;
        }
        if (w.now() >= b.value("until", Tick{0})) {
            endBondAt(w, i, "term");
            continue;
        }
        if (teachable(w, *m, *p).empty()) {
            endBondAt(w, i, "graduated");
            continue;
        }
        if (together(w, *m, *p)) lesson(w, *m, *p, b, static_cast<double>(r.lessonEvery));
    }
}

void apprenticeDaily(World& w) {
    const ApprenticeRules& r = R(w);
    if (r.on) {
        std::vector<EntityId> ids;
        for (const auto& [id, c] : w.characters())
            if (person(&c)) ids.push_back(id);
        for (EntityId id : ids)
            if (Character* c = w.character(id); person(c)) seekMaster(w, *c);
        // an NPC pupil goes to the master for the lesson of the day (a learn act)
        if (const Json* bs = bondsC(w))
            for (const Json& b : *bs) {
                Character* m = w.character(b.value("master", kNone));
                Character* p = w.character(b.value("pupil", kNone));
                if (!person(m) || !person(p) || p->controller.isPlayer()) continue;
                const auto what = teachable(w, *m, *p);
                if (what.empty() || p->knowledge.count(what.front())) continue;
                const std::string act = "learn#skill=" + what.front();
                if (!w.content().interaction(act)) continue;
                const bool queued = std::any_of(p->ai.queue.begin(), p->ai.queue.end(),
                                                [&](const QueuedTask& q) { return q.task == act; });
                if (!queued) p->ai.queue.push_back(QueuedTask{act, m->id, r.pupilPriority, w.now(), kTicksPerDay, "apprentice", "apprentice"});
            }
    }
    if (r.adoptOn) {
        std::vector<EntityId> orphans;
        for (const auto& [id, c] : w.characters())
            if (isOrphan(w, c)) orphans.push_back(id);
        for (EntityId id : orphans)
            if (Character* c = w.character(id)) placeOrphan(w, *c);
        adoptWards(w);
    }
}

std::vector<std::string> apprenticeLocKeys(const Content& c) {
    std::vector<std::string> k;
    if (c.dir.empty() || !data::exists(std::filesystem::path(c.dir) / "apprentice.json")) return k;
    for (const char* e : {"term", "graduated", "left", "death", "orphan_kin", "orphan_shelter", "adopted", "joined"})
        k.push_back(std::string("chronicle.apprentice.") + e);
    for (const char* m : {"became_apprentice", "took_apprentice", "apprentice_done", "orphaned"})
        k.push_back(std::string("memory.") + m + ".text");
    for (const char* t : {"end", "ask_master", "take_pupil", "join_house", "adopt"}) k.push_back(std::string("ui2d.talk.bond.") + t);
    for (const char* a : {"apprentice", "adopt"}) k.push_back(std::string("ui2d.talk.ask.") + a);
    return k;
}

std::vector<std::string> checkApprentice(const Content& c) {
    std::vector<std::string> err;
    if (c.dir.empty()) return err;
    data::InFile f(std::filesystem::path(c.dir) / "apprentice.json");
    if (!f) return err;
    try {
        const ApprenticeRules r = ApprenticeRules::fromJson(Json::parse(f));
        if (r.teachMin <= 0.0 || r.teachMin > 1.0) err.push_back("apprentice.json: teach_min must be in (0, 1]");
        if (r.pupilMinYears > r.pupilMaxYears) err.push_back("apprentice.json: pupil_years is backwards");
        if (r.maxPupils < 1) err.push_back("apprentice.json: max_pupils < 1");
        if (!c.interaction("learn")) err.push_back("apprentice.json: the catalog has no learn act");
    } catch (const std::exception& e) {
        err.push_back(std::string("apprentice.json: ") + e.what());
    }
    return err;
}

void installApprentice(World& w) { w.addCommandHandler(handle); }

} // namespace lr::sim

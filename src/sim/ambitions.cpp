#include "sim/ambitions.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <mutex>
#include <set>

#include "sim/ai.hpp"
#include "sim/character.hpp"
#include "sim/content.hpp"
#include "sim/data_fs.hpp"
#include "sim/world.hpp"

namespace lr::sim {

namespace {

constexpr const char* kKey = "ambition";
constexpr const char* kSource = "ambition";

bool person(const Character* c) { return c && c->body.alive && !c->isAnimal(); }
bool grown(const Character& c) { return c.body.stage() == "adult" || c.body.stage() == "elder"; }

void readMap(const Json& j, const char* key, std::map<std::string, double>& out) {
    if (!j.contains(key) || !j[key].is_object()) return;
    out.clear();
    for (const auto& [k, v] : j[key].items())
        if (v.is_number()) out[k] = v.get<double>();
}

std::vector<std::string> strings(const Json& j, const char* key) {
    std::vector<std::string> out;
    if (j.contains(key) && j[key].is_array())
        for (const auto& s : j[key])
            if (s.is_string()) out.push_back(s.get<std::string>());
    return out;
}

double traitSum(const Character& c, const std::map<std::string, double>& w) {
    double s = 0.0;
    for (const auto& [t, v] : w)
        if (c.hasTrait(t)) s += v;
    return s;
}

Json& state(Character& c) {
    if (!c.deal.is_object()) c.deal = Json::object();
    Json& s = c.deal[kKey];
    if (!s.is_object()) s = Json::object();
    if (!s.contains("seed") || !s["seed"].is_object()) s["seed"] = Json::object();
    if (!s.contains("active") || !s["active"].is_object()) s["active"] = Json::object();
    return s;
}

const Json* activeOf(const Character& c) {
    if (!c.deal.is_object()) return nullptr;
    auto it = c.deal.find(kKey);
    if (it == c.deal.end() || !it->is_object()) return nullptr;
    auto a = it->find("active");
    return a != it->end() && a->is_object() ? &*a : nullptr;
}

void mood(World& w, Character& c, const std::string& id, double hours) {
    const MoodletDef* def = nullptr;
    if (auto it = w.content().moodlets.find(id); it != w.content().moodlets.end()) def = &it->second;
    if (!def) return;
    const Tick until = w.now() + static_cast<Tick>(hours * (kTicksPerDay / 24.0));
    auto it = std::find_if(c.moodlets.begin(), c.moodlets.end(), [&](const Moodlet& m) { return m.id == id; });
    if (it != c.moodlets.end()) {
        it->value = def->value;
        it->until = std::max(it->until, until);
    } else {
        c.moodlets.push_back({id, def->value, until});
    }
}

void dropMood(Character& c, const std::string& id) {
    c.moodlets.erase(std::remove_if(c.moodlets.begin(), c.moodlets.end(), [&](const Moodlet& m) { return m.id == id; }),
                     c.moodlets.end());
}

void remember(World& w, Character& c, const std::string& type, std::vector<EntityId> who, double valence) {
    if (type.empty()) return;
    w.remember(c, MemoryEntry{0, type, std::move(who), kNone, valence, 0.0, "seen", 1.0});
}

void bendRel(Character& from, EntityId to, const std::map<std::string, double>& d) {
    if (to == kNone || to == from.id) return;
    Relation& r = from.relations[to];
    for (const auto& [axis, v] : d)
        if (double* a = r.axis(axis)) *a = std::clamp(*a + v, -1.0, 1.0);
}

// The measure of a person in kind/subject: the skill, or what is counted of the trade
// (carried and in the home store).
double measure(const World& w, const Character& c, const AmbitionKind& k, const std::string& subject) {
    if (k.from == "skill") {
        auto it = c.skills.find(subject);
        return it == c.skills.end() ? 0.0 : it->second;
    }
    double v = c.has(k.item);
    if (const WorldObject* home = w.object(c.home)) {
        auto it = home->stock.find(k.item);
        if (it != home->stock.end()) v += it->second;
    }
    return v;
}

// Who of the peers is ahead the most (the one at the top), kNone when none.
EntityId topPeer(const World& w, const Character& c, const AmbitionKind& k, const std::string& subject) {
    EntityId best = kNone;
    double bv = measure(w, c, k, subject);
    for (const auto& [id, o] : w.characters()) {
        if (id == c.id || !person(&o) || o.status.settlement != c.status.settlement) continue;
        const double v = measure(w, o, k, subject);
        if (v > bv + 1e-9) bv = v, best = id;
    }
    return best;
}

// Practised lately and good enough to call it one's work.
bool practised(const Character& c, const AmbitionKind& k, const std::string& s) {
    if (k.from != "skill") return false;
    auto it = c.skills.find(s);
    if (it == c.skills.end() || it->second < k.minSkill) return false;
    auto d = c.skillDay.find(s);
    return d != c.skillDay.end() && c.body.ageDays - d->second <= k.practiceDays;
}

int stageIndex(const AmbitionKind& k, const std::string& id) {
    for (size_t i = 0; i < k.stages.size(); ++i)
        if (k.stages[i].id == id) return static_cast<int>(i);
    return -1;
}

// The highest stage the drive lets one aim at, from `from` on.
int aimFor(const AmbitionKind& k, double drive, int from) {
    int s = -1;
    for (int i = std::max(0, from); i < static_cast<int>(k.stages.size()); ++i)
        if (drive >= k.stages[static_cast<size_t>(i)].minDrive) s = i;
        else break;
    return s;
}

bool stageReached(const AmbitionStage& st, int ahead, int peers) {
    if (peers <= 1) return true; // alone in it: nobody to be better than
    return ahead <= static_cast<int>(std::floor(st.topShare * (peers - 1) + 1e-9));
}

} // namespace

AmbitionRules AmbitionRules::fromJson(const Json& j) {
    AmbitionRules r;
    r.on = j.value("on", r.on);
    if (j.contains("drive") && j["drive"].is_object()) {
        const Json& d = j["drive"];
        readMap(d, "traits", r.drive);
        r.driveBase = d.value("base", r.driveBase);
        r.driveMin = d.value("min", r.driveMin);
    }
    if (j.contains("form") && j["form"].is_object()) {
        const Json& f = j["form"];
        r.seedPerDay = f.value("seed_per_day", r.seedPerDay);
        r.seedDecay = f.value("seed_decay", r.seedDecay);
        r.formAt = f.value("form_at", r.formAt);
        r.loseDays = f.value("lose_days", r.loseDays);
        r.stallDays = f.value("stall_days", r.stallDays);
    }
    r.goalBoost = j.value("goal_boost", r.goalBoost);
    if (j.contains("moodlets") && j["moodlets"].is_object()) {
        const Json& m = j["moodlets"];
        r.kindledMood = m.value("kindled", r.kindledMood);
        r.achievedMood = m.value("achieved", r.achievedMood);
        r.frustratedMood = m.value("frustrated", r.frustratedMood);
        r.overtakenMood = m.value("overtaken", r.overtakenMood);
        r.moodHours = m.value("hours", r.moodHours);
    }
    if (j.contains("memories") && j["memories"].is_object()) {
        const Json& m = j["memories"];
        r.formedMemory = m.value("formed", r.formedMemory);
        r.reachedMemory = m.value("reached", r.reachedMemory);
        r.overtakenMemory = m.value("overtaken", r.overtakenMemory);
        r.droppedMemory = m.value("dropped", r.droppedMemory);
    }
    if (j.contains("rival") && j["rival"].is_object()) {
        const Json& v = j["rival"];
        readMap(v, "rel", r.rivalRel);
        readMap(v, "envious_rel", r.enviousRel);
        r.enviousTrait = v.value("envious_trait", r.enviousTrait);
    }
    if (j.contains("kinds") && j["kinds"].is_array())
        for (const Json& kj : j["kinds"]) {
            if (!kj.is_object()) continue;
            AmbitionKind k;
            k.id = kj.value("id", "");
            k.from = kj.value("from", "skill");
            k.skills = strings(kj, "skills");
            k.occupations = strings(kj, "occupations");
            k.item = kj.value("item", k.item);
            k.minSkill = kj.value("min_skill", k.minSkill);
            k.practiceDays = kj.value("practice_days", k.practiceDays);
            readMap(kj, "traits", k.traits);
            if (kj.contains("works") && kj["works"].is_object())
                for (const auto& [wk, sk] : kj["works"].items())
                    if (sk.is_string()) k.works[wk] = sk.get<std::string>();
            if (kj.contains("goals") && kj["goals"].is_object())
                for (const auto& [s, gs] : kj["goals"].items())
                    if (gs.is_array())
                        for (const auto& g : gs)
                            if (g.is_string()) k.goals[s].push_back(g.get<std::string>());
            if (kj.contains("stages") && kj["stages"].is_array())
                for (const Json& sj : kj["stages"]) {
                    if (!sj.is_object()) continue;
                    AmbitionStage st;
                    st.id = sj.value("id", "");
                    st.topShare = sj.value("top_share", st.topShare);
                    st.minDrive = sj.value("min_drive", st.minDrive);
                    k.stages.push_back(st);
                }
            r.kinds.push_back(std::move(k));
        }
    return r;
}

const AmbitionKind* AmbitionRules::kind(const std::string& id) const {
    for (const auto& k : kinds)
        if (k.id == id) return &k;
    return nullptr;
}

const AmbitionRules& ambitionRules(const Content& c) {
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<AmbitionRules>> cache;
    static const AmbitionRules kOff = [] {
        AmbitionRules r;
        r.on = false;
        return r;
    }();
    if (c.dir.empty()) return kOff;
    std::lock_guard<std::mutex> lock(mu);
    const std::string key = data::cacheKey(c.dir);
    auto it = cache.find(key);
    if (it != cache.end()) return *it->second;
    auto r = std::make_unique<AmbitionRules>();
    r->on = false; // no file: no ambitions
    data::InFile f(std::filesystem::path(c.dir) / "ambitions.json");
    if (f) {
        try {
            *r = AmbitionRules::fromJson(Json::parse(f));
        } catch (const std::exception&) {
            r->on = false; // validateAmbitions reports it
        }
    }
    auto* out = r.get();
    cache[key] = std::move(r);
    return *out;
}

double ambitionDrive(const Content& ct, const Character& c) {
    const AmbitionRules& R = ambitionRules(ct);
    return R.driveBase + traitSum(c, R.drive);
}

std::vector<Ambition> ambitionsOf(const Character& c) {
    std::vector<Ambition> out;
    const Json* a = activeOf(c);
    if (!a) return out;
    for (const auto& [id, v] : a->items()) {
        if (!v.is_object()) continue;
        Ambition x;
        x.id = id;
        x.kind = v.value("kind", "");
        x.subject = v.value("subject", "");
        x.stage = v.value("stage", "");
        x.strength = v.value("s", 0.0);
        x.reached = v.value("reached", false);
        out.push_back(std::move(x));
    }
    return out;
}

double ambitionValue(const Character& c, const std::string& key) {
    double best = 0.0;
    for (const Ambition& a : ambitionsOf(c))
        if (key == "any" || key.empty() || key == a.kind || key == a.id) best = std::max(best, a.strength);
    return best;
}

std::vector<std::string> ambitionSources(const World& w, const Character& c, const AmbitionKind& k) {
    std::vector<std::string> out;
    if (k.from == "skill") {
        // one's work is what one does and stands out in: of the skills practised lately, the
        // one where the fewest of the settlement are ahead (then the higher level) - not every
        // chore everybody does
        std::set<std::string> seen;
        std::string pick;
        double pickShare = 2.0, pickLevel = 0.0;
        for (const std::string& s : k.skills) {
            if (!practised(c, k, s)) continue;
            auto it = c.skills.find(s);
            const auto [ahead, peers] = ambitionRank(w, c, k, s);
            const double share = peers > 1 ? static_cast<double>(ahead) / (peers - 1) : 0.0;
            if (share < pickShare - 1e-9 || (share < pickShare + 1e-9 && it->second > pickLevel))
                pick = s, pickShare = share, pickLevel = it->second;
        }
        if (!pick.empty()) seen.insert(pick), out.push_back(pick);
        // LR-322: the work one is known for (the sign at the house, fame) counts as practised
        if (c.deal.is_object()) {
            auto addWork = [&](const std::string& work) {
                auto it = k.works.find(work);
                if (it == k.works.end()) return;
                auto sk = c.skills.find(it->second);
                if (sk != c.skills.end() && sk->second >= k.minSkill && seen.insert(it->second).second) out.push_back(it->second);
            };
            if (auto s = c.deal.find("sign"); s != c.deal.end() && s->is_string()) addWork(s->get<std::string>());
            if (auto f = c.deal.find("fame"); f != c.deal.end() && f->is_object())
                for (const auto& [work, v] : f->items())
                    if (v.is_number() && v.get<double>() > 0.0) addWork(work);
        }
    } else if (k.from == "trade") {
        if (std::find(k.occupations.begin(), k.occupations.end(), c.occupation) != k.occupations.end()) out.push_back(k.item);
    }
    return out;
}

std::pair<int, int> ambitionRank(const World& w, const Character& c, const AmbitionKind& k, const std::string& subject) {
    const double mine = measure(w, c, k, subject);
    int ahead = 0, peers = 1;
    for (const auto& [id, o] : w.characters()) {
        if (id == c.id || !person(&o) || !grown(o) || o.status.settlement != c.status.settlement) continue;
        const double v = measure(w, o, k, subject);
        if (k.from == "skill" && v <= 0.0) continue; // only those who do it at all
        ++peers;
        if (v > mine + 1e-9) ++ahead;
    }
    return {ahead, peers};
}

void ambitionsDaily(World& w) {
    const AmbitionRules& R = ambitionRules(w.content());
    if (!R.on || R.kinds.empty()) return;
    for (auto& [id, c] : w.characters()) {
        if (!person(&c) || !grown(c)) continue;
        const int today = c.body.ageDays; // the person's own clock, like the skills' practice days
        const double baseDrive = ambitionDrive(w.content(), c);
        const bool hadState = c.deal.is_object() && c.deal.contains(kKey);
        if (baseDrive < R.driveMin && !hadState) continue; // the undemanding: nothing grows
        Json& st = state(c);
        Json& seeds = st["seed"];
        Json& active = st["active"];
        bool achievedAny = false, frustratedAny = false;
        std::set<std::string> live;
        for (const AmbitionKind& k : R.kinds) {
            if (k.stages.empty()) continue;
            const double drive = baseDrive + traitSum(c, k.traits);
            const std::vector<std::string> src = ambitionSources(w, c, k);
            const std::set<std::string> srcSet(src.begin(), src.end());
            // seeds: grow while the source holds and the drive is there, wither else
            for (const std::string& s : src) {
                const std::string aid = k.id + "." + s;
                if (active.contains(aid) || drive < R.driveMin) continue;
                double x = seeds.value(aid, 0.0) + R.seedPerDay * drive;
                if (x >= R.formAt) {
                    const int aim = aimFor(k, drive, 0);
                    if (aim < 0) {
                        seeds[aid] = R.formAt; // the drive does not reach even the first stage
                        continue;
                    }
                    seeds.erase(aid);
                    active[aid] = {{"kind", k.id},
                                   {"subject", s},
                                   {"stage", k.stages[static_cast<size_t>(aim)].id},
                                   {"s", std::clamp(drive, 0.0, 1.0)},
                                   {"since", today},
                                   {"seen", today},
                                   {"prog", today},
                                   {"best", measure(w, c, k, s)},
                                   {"reached", false}};
                    remember(w, c, R.formedMemory, {}, 0.2);
                    mood(w, c, R.kindledMood, R.moodHours * 1.5);
                } else {
                    seeds[aid] = x;
                }
            }
            for (auto it = seeds.begin(); it != seeds.end();) {
                const std::string sid = it.key();
                if (sid.rfind(k.id + ".", 0) != 0 || srcSet.count(sid.substr(k.id.size() + 1))) {
                    ++it;
                    continue;
                }
                const double x = it->get<double>() - R.seedDecay;
                if (x <= 0.0) it = seeds.erase(it);
                else *it = x, ++it;
            }
            // the active ones of the kind
            std::vector<std::string> drop;
            for (auto& [aid, a] : active.items()) {
                if (a.value("kind", "") != k.id) continue;
                const std::string subject = a.value("subject", "");
                if (srcSet.count(subject) || practised(c, k, subject)) a["seen"] = today; // still at it
                if (drive < R.driveMin || today - a.value("seen", today) > R.loseDays) {
                    drop.push_back(aid);
                    continue;
                }
                live.insert(aid);
                a["s"] = std::clamp(drive, 0.0, 1.0);
                const double now = measure(w, c, k, subject);
                if (now > a.value("best", 0.0) + 1e-6) a["best"] = now, a["prog"] = today;
                int si = stageIndex(k, a.value("stage", ""));
                if (si < 0) si = std::max(0, aimFor(k, drive, 0)), a["stage"] = k.stages[static_cast<size_t>(si)].id;
                const auto [ahead, peers] = ambitionRank(w, c, k, subject);
                const bool reached = stageReached(k.stages[static_cast<size_t>(si)], ahead, peers);
                const bool was = a.value("reached", false);
                if (reached && !was) {
                    a["reached"] = true;
                    a["prog"] = today;
                    remember(w, c, R.reachedMemory, {}, 0.5);
                    // a higher stage, when the drive is strong enough for it
                    const int next = aimFor(k, drive, si + 1);
                    if (next > si) a["stage"] = k.stages[static_cast<size_t>(next)].id, a["reached"] = false;
                } else if (!reached && was) {
                    a["reached"] = false;
                    a["prog"] = today;
                    // a lead lost and won back by a hair day after day hurts once, not daily
                    const bool fresh = today - a.value("lost", -100000) > R.stallDays;
                    a["lost"] = today;
                    if (!fresh) continue;
                    const EntityId rival = topPeer(w, c, k, subject);
                    remember(w, c, R.overtakenMemory, rival != kNone ? std::vector<EntityId>{rival} : std::vector<EntityId>{}, -0.4);
                    mood(w, c, R.overtakenMood, R.moodHours * 2.5);
                    bendRel(c, rival, R.rivalRel);
                    if (c.hasTrait(R.enviousTrait)) bendRel(c, rival, R.enviousRel);
                }
                if (a.value("reached", false)) achievedAny = true;
                else if (today - a.value("prog", today) > R.stallDays) frustratedAny = true;
            }
            for (const std::string& aid : drop) {
                active.erase(aid);
                remember(w, c, R.droppedMemory, {}, -0.1);
            }
        }
        if (achievedAny) mood(w, c, R.achievedMood, R.moodHours);
        else dropMood(c, R.achievedMood);
        if (frustratedAny && !achievedAny) mood(w, c, R.frustratedMood, R.moodHours);
        else dropMood(c, R.frustratedMood);
        // the mind of an NPC: the goals of the work lean up (the player's person: never)
        auto& mods = c.ai.mods;
        mods.erase(std::remove_if(mods.begin(), mods.end(), [](const WeightMod& m) { return m.source == kSource; }), mods.end());
        if (!c.controller.isPlayer() && R.goalBoost > 0.0) {
            std::map<std::string, double> lean;
            for (const Ambition& a : ambitionsOf(c)) {
                if (a.reached) continue; // held: no need to strive harder
                const AmbitionKind* k = R.kind(a.kind);
                if (!k) continue;
                auto g = k->goals.find(a.subject);
                if (g == k->goals.end()) g = k->goals.find("*");
                if (g == k->goals.end()) continue;
                for (const std::string& goal : g->second) lean[goal] = std::max(lean[goal], R.goalBoost * a.strength);
            }
            for (const auto& [goal, d] : lean) {
                WeightMod m;
                m.target = "goal_mult:" + goal;
                m.delta = d;
                m.created = w.now();
                m.ttl = kTicksPerDay + 1;
                m.decay = "none";
                m.reason = kSource;
                m.source = kSource;
                mods.push_back(m);
            }
        }
        if (seeds.empty() && active.empty()) c.deal.erase(kKey);
    }
}

std::vector<std::string> ambitionLocKeys(const Content& c) {
    std::vector<std::string> k;
    const AmbitionRules& R = ambitionRules(c);
    if (!R.on) return k;
    for (const std::string& m : {R.kindledMood, R.achievedMood, R.frustratedMood, R.overtakenMood})
        k.push_back("moodlet." + m + ".name");
    for (const std::string& m : {R.formedMemory, R.reachedMemory, R.overtakenMemory, R.droppedMemory}) {
        k.push_back("memory." + m + ".text");
        k.push_back("memory.moment." + m);
    }
    for (const AmbitionKind& kd : R.kinds) {
        k.push_back("ambition." + kd.id + ".name");
        for (const AmbitionStage& s : kd.stages) k.push_back("ambition." + kd.id + "." + s.id);
    }
    return k;
}

void validateAmbitions(const Content& c, ValidationReport& r) {
    if (c.dir.empty() || !data::exists(std::filesystem::path(c.dir) / "ambitions.json")) return;
    try {
        data::InFile f(std::filesystem::path(c.dir) / "ambitions.json");
        (void)AmbitionRules::fromJson(Json::parse(f));
    } catch (const std::exception& e) {
        r.errors.push_back(std::string("ambitions.json: ") + e.what());
        return;
    }
    const AmbitionRules& R = ambitionRules(c);
    auto trait = [&](const std::string& t, const std::string& where) {
        if (!c.traits.count(t)) r.errors.push_back("ambitions.json: " + where + ": unknown trait '" + t + "'");
    };
    for (const auto& [t, v] : R.drive) trait(t, "drive");
    for (const std::string& m : {R.kindledMood, R.achievedMood, R.frustratedMood, R.overtakenMood})
        if (!c.moodlets.count(m)) r.errors.push_back("ambitions.json: unknown moodlet '" + m + "'");
    std::set<std::string> ids;
    for (const AmbitionKind& k : R.kinds) {
        if (k.id.empty() || !ids.insert(k.id).second) r.errors.push_back("ambitions.json: kind id empty or twice: " + k.id);
        if (k.from != "skill" && k.from != "trade") r.errors.push_back("ambitions.json: " + k.id + ": from must be skill or trade");
        if (k.stages.empty()) r.errors.push_back("ambitions.json: " + k.id + ": no stages");
        for (size_t i = 1; i < k.stages.size(); ++i)
            if (k.stages[i].topShare > k.stages[i - 1].topShare || k.stages[i].minDrive < k.stages[i - 1].minDrive)
                r.errors.push_back("ambitions.json: " + k.id + ": stages must go up (top_share down, min_drive up)");
        for (const auto& [t, v] : k.traits) trait(t, k.id);
        for (const auto& [s, gs] : k.goals)
            for (const std::string& g : gs)
                if (!c.goal(g)) r.errors.push_back("ambitions.json: " + k.id + ": unknown goal '" + g + "'");
    }
}

} // namespace lr::sim

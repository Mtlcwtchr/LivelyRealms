#include "sim/taming.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <mutex>
#include <stdexcept>

#include "sim/ai.hpp"
#include "sim/character.hpp"
#include "sim/content.hpp"
#include "sim/data_fs.hpp"
#include "sim/world.hpp"

namespace lr::sim {

namespace {

constexpr const char* kState = "taming";

const TamingRules& R(const World& w) { return tamingRules(w.content()); }

bool person(const Character* c) { return c && c->body.alive && !c->isAnimal(); }
bool beastOk(const Character* c) { return c && c->body.alive && c->isAnimal(); }

double skillOf(const Character& c, const std::string& s) {
    auto it = c.skills.find(s);
    return it == c.skills.end() ? 0.0 : it->second;
}

int dayOf(const World& w) { return w.day(); }

void to_json(Json& j, const BeastBond& b) {
    j = Json{{"beast", b.beast}, {"master", b.master}, {"trust", b.trust}, {"cmds", b.commands}, {"work", b.work},
             {"target", b.target}, {"tamed", b.tamed}, {"since", b.since}, {"care", b.lastCare},
             {"fd", b.feedsDay}, {"fn", b.feeds}, {"ld", b.lessonsDay}, {"ln", b.lessons}, {"gd", b.groomDay},
             {"ad", b.alarmDay}};
}

void from_json(const Json& j, BeastBond& b) {
    b.beast = j.value("beast", kNone);
    b.master = j.value("master", kNone);
    b.trust = j.value("trust", 0.0);
    if (j.contains("cmds")) b.commands = j["cmds"].get<std::map<std::string, double>>();
    b.work = j.value("work", std::string());
    b.target = j.value("target", kNone);
    b.tamed = j.value("tamed", false);
    b.since = j.value("since", Tick{0});
    b.lastCare = j.value("care", Tick{0});
    b.feedsDay = j.value("fd", -1);
    b.feeds = j.value("fn", 0);
    b.lessonsDay = j.value("ld", -1);
    b.lessons = j.value("ln", 0);
    b.groomDay = j.value("gd", -1);
    b.alarmDay = j.value("ad", -1);
}

Json& bondsJ(World& w) {
    Json& s = w.moduleState(kState);
    if (!s.is_object()) s = Json::object();
    if (!s.contains("bonds") || !s["bonds"].is_object()) s["bonds"] = Json::object();
    return s["bonds"];
}

const Json* bondsC(const World& w) {
    const Json* s = w.moduleState(kState);
    if (!s || !s->is_object() || !s->contains("bonds") || !(*s)["bonds"].is_object()) return nullptr;
    return &(*s)["bonds"];
}

bool loadBond(const World& w, EntityId beast, BeastBond& out) {
    const Json* bs = bondsC(w);
    if (!bs || bs->empty()) return false;
    auto it = bs->find(std::to_string(beast));
    if (it == bs->end()) return false;
    from_json(*it, out);
    return true;
}

void saveBond(World& w, const BeastBond& b) {
    Json j;
    to_json(j, b);
    bondsJ(w)[std::to_string(b.beast)] = std::move(j);
}

void dropBond(World& w, EntityId beast) {
    if (bondsC(w)) bondsJ(w).erase(std::to_string(beast));
}

void remember(World& w, Character& c, const std::string& kind, std::vector<EntityId> who, double valence) {
    const TamingRules& r = R(w);
    auto it = r.memory.find(kind);
    if (it == r.memory.end() || it->second.empty()) return;
    w.remember(c, MemoryEntry{0, it->second, std::move(who), kNone, valence, 0.0, "seen", 1.0});
}

void addTrust(World& w, BeastBond& b, double d);

// A bond to `beast` by `who`, made on first care. Another's beast: no.
BeastBond* bondFor(World& w, Character& who, Character& beast, BeastBond& tmp, std::string& why) {
    const TamingRules& r = R(w);
    const TamingRules::Beast* bd = r.beast(beast.species);
    if (!bd) {
        why = "not_tamable";
        return nullptr;
    }
    if (loadBond(w, beast.id, tmp)) {
        if (tmp.master != who.id) {
            // a household's beast follows any of the house only by its master's word
            why = "not_yours";
            return nullptr;
        }
        return &tmp;
    }
    const SpeciesDef* s = w.content().speciesOf(beast.species);
    const bool domestic = s && s->domestic;
    if (beast.status.family != kNone && beast.status.family != who.status.family) {
        why = "not_yours";
        return nullptr;
    }
    if (skillOf(who, r.skill) < bd->minSkill) {
        why = "unskilled";
        return nullptr;
    }
    tmp = BeastBond{};
    tmp.beast = beast.id;
    tmp.master = who.id;
    tmp.since = w.now();
    tmp.lastCare = w.now();
    tmp.trust = domestic ? r.domesticTrust : 0.0;
    tmp.tamed = domestic;
    return &tmp;
}

// Tame: the beast is the master's household's (and becomes its `into` kind).
void becomeTame(World& w, BeastBond& b) {
    Character* a = w.character(b.beast);
    Character* m = w.character(b.master);
    if (!beastOk(a) || !m) return;
    const TamingRules::Beast* bd = R(w).beast(a->species);
    b.tamed = true;
    if (bd && !bd->into.empty() && w.content().speciesOf(bd->into)) {
        a->species = bd->into;
        a->name = bd->into;
    }
    a->status.family = m->status.family;
    if (const Family* f = w.familyOf(*m))
        if (const WorldObject* st = w.object(f->storage)) a->den = st->pos;
    a->moodlets.erase(std::remove_if(a->moodlets.begin(), a->moodlets.end(), [](const Moodlet& md) { return md.id == "alarmed"; }),
                      a->moodlets.end());
    remember(w, *m, "tamed", {a->id}, 0.3);
    w.chronicle("taming", {m->id, a->id}, "chronicle.taming.tamed", Json{{"species", a->species}});
}

void addTrust(World& w, BeastBond& b, double d) {
    b.trust = std::clamp(b.trust + d, 0.0, 1.0);
    if (!b.tamed) {
        const Character* a = w.character(b.beast);
        const TamingRules::Beast* bd = a ? R(w).beast(a->species) : nullptr;
        if (bd && b.trust >= bd->tameAt) becomeTame(w, b);
    }
}

void runAway(World& w, const BeastBond& b, Character& a) {
    if (Character* m = w.character(b.master)) remember(w, *m, "ran_away", {a.id}, -0.2);
    w.chronicle("taming", {b.master, a.id}, "chronicle.taming.ran_away", Json{{"species", a.species}});
    const SpeciesDef* s = w.content().speciesOf(a.species);
    if (!(s && s->domestic)) a.status.family = kNone; // a wild kind goes back to the wild; livestock stays the house's
    dropBond(w, a.id);
}

bool near(const Character& a, const Character& b, double m) { return dist(a.pos, b.pos) <= m; }

void stepToward(Character& a, Vec2 to, double speed) {
    const double d = dist(a.pos, to);
    if (d < 1e-6) return;
    const double k = std::min(1.0, speed / d);
    a.pos.x += (to.x - a.pos.x) * k;
    a.pos.y += (to.y - a.pos.y) * k;
}

std::string takeFood(Character& who, const TamingRules::Beast& bd) {
    for (const auto& f : bd.food) {
        auto it = who.inventory.find(f);
        if (it == who.inventory.end() || it->second <= 0) continue;
        if (--it->second <= 0) who.inventory.erase(it);
        return f;
    }
    return "";
}

int playerOf(const Command& cmd) {
    if (cmd.args.contains("player")) return cmd.args["player"].get<int>();
    if (cmd.source.rfind("player:", 0) == 0) return std::stoi(cmd.source.substr(7));
    return 0;
}

bool handle(World& w, Command& cmd) {
    static const std::vector<std::string> kTypes = {"beast_feed", "beast_groom", "beast_train", "beast_order", "beast_catch",
                                                    "beast_catch_quote", "beast_hit", "beast_load", "beast_release"};
    if (std::find(kTypes.begin(), kTypes.end(), cmd.type) == kTypes.end()) return false;
    Character* me = w.character(cmd.args.at("id").get<EntityId>());
    if (!person(me)) throw std::runtime_error("no such character");
    const bool byPlayer = cmd.source.rfind("player:", 0) == 0 || cmd.args.contains("player");
    if (byPlayer && (!me->controller.isPlayer() || me->controller.playerId != playerOf(cmd)))
        throw std::runtime_error("not controlled by player");
    Character* beast = cmd.args.contains("beast") ? w.character(cmd.args["beast"].get<EntityId>()) : nullptr;
    if (cmd.type != "beast_catch" && cmd.type != "beast_catch_quote" && !beastOk(beast)) throw std::runtime_error("no such beast");
    std::string why;
    if (cmd.type == "beast_feed") why = beastFeed(w, *me, *beast);
    else if (cmd.type == "beast_groom") why = beastGroom(w, *me, *beast);
    else if (cmd.type == "beast_train") why = beastTrain(w, *me, *beast, cmd.args.value("command", std::string()));
    else if (cmd.type == "beast_order") why = beastOrder(w, *me, *beast, cmd.args.value("work", std::string()));
    else if (cmd.type == "beast_hit") why = beastHit(w, *me, *beast);
    else if (cmd.type == "beast_load") why = beastLoad(w, *me, *beast, cmd.args.value("item", std::string()), cmd.args.value("n", 1));
    else if (cmd.type == "beast_release") why = beastRelease(w, *me, *beast);
    else {
        const std::string sp = beast ? beast->species : cmd.args.value("species", std::string());
        if (cmd.type == "beast_catch_quote") {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "ok:%.2f", catchChance(w, *me, sp));
            cmd.result = buf;
            return true;
        }
        EntityId got = kNone;
        why = beastCatch(w, *me, beast, sp, &got);
        if (why.empty()) {
            cmd.result = "ok:" + std::to_string(got);
            return true;
        }
    }
    cmd.result = why.empty() ? "ok" : (why == "failed" ? "failed" : "rejected:" + why);
    return true;
}

void readStrs(const Json& j, const char* k, std::vector<std::string>& out) {
    if (j.contains(k) && j[k].is_array()) out = j[k].get<std::vector<std::string>>();
}

} // namespace

TamingRules TamingRules::fromJson(const Json& root) {
    TamingRules r;
    const Json& j = root.contains("taming") ? root["taming"] : root;
    r.on = j.value("on", r.on);
    r.skill = j.value("skill", r.skill);
    r.careRangeM = j.value("care_range_m", r.careRangeM);
    r.feedTrust = j.value("feed_trust", r.feedTrust);
    r.groomTrust = j.value("groom_trust", r.groomTrust);
    r.feedsPerDay = j.value("feeds_per_day", r.feedsPerDay);
    r.keeperTrust = j.value("keeper_trust", r.keeperTrust);
    r.trustDecayDaily = j.value("trust_decay_daily", r.trustDecayDaily);
    r.neglectDays = j.value("neglect_days", r.neglectDays);
    r.runawayBelow = j.value("runaway_below", r.runawayBelow);
    r.hitTrust = j.value("hit_trust", r.hitTrust);
    r.approachAt = j.value("approach_at", r.approachAt);
    r.calmAt = j.value("calm_at", r.calmAt);
    r.domesticTrust = j.value("domestic_trust", r.domesticTrust);
    r.catchTrust = j.value("catch_trust", r.catchTrust);
    r.catchBase = j.value("catch_base", r.catchBase);
    r.lessonsPerDay = j.value("lessons_per_day", r.lessonsPerDay);
    r.followM = j.value("follow_m", r.followM);
    r.guardM = j.value("guard_m", r.guardM);
    r.alarmM = j.value("alarm_m", r.alarmM);
    if (j.contains("hunt")) {
        const Json& h = j["hunt"];
        r.huntDaily = h.value("daily", r.huntDaily);
        r.huntPreyM = h.value("prey_m", r.huntPreyM);
        readStrs(h, "prey", r.huntPrey);
        r.huntItem = h.value("item", r.huntItem);
        r.huntUnits = h.value("units", r.huntUnits);
    }
    if (j.contains("npc")) {
        const Json& n = j["npc"];
        r.npcTameDaily = n.value("tame_daily", r.npcTameDaily);
        r.npcMinSkill = n.value("min_skill", r.npcMinSkill);
        r.npcReachM = n.value("reach_m", r.npcReachM);
        r.npcMaxBeasts = n.value("max_beasts", r.npcMaxBeasts);
        readStrs(n, "hunter_skills", r.npcHunterSkills);
        r.npcHunterMin = n.value("hunter_min", r.npcHunterMin);
    }
    if (j.contains("commands") && j["commands"].is_array())
        for (const Json& c : j["commands"]) {
            Command cm;
            cm.id = c.at("id").get<std::string>();
            cm.minTrust = c.value("min_trust", cm.minTrust);
            cm.lessons = std::max(1, c.value("lessons", cm.lessons));
            r.commands.push_back(cm);
        }
    if (j.contains("work") && j["work"].is_object())
        for (const auto& [k, v] : j["work"].items()) r.workNeeds[k] = v.get<std::string>();
    if (j.contains("beasts") && j["beasts"].is_array())
        for (const Json& b : j["beasts"]) {
            Beast bd;
            bd.species = b.at("species").get<std::string>();
            bd.ease = b.value("ease", bd.ease);
            bd.minSkill = b.value("min_skill", bd.minSkill);
            bd.tameAt = b.value("tame_at", bd.tameAt);
            bd.into = b.value("into", bd.into);
            readStrs(b, "food", bd.food);
            readStrs(b, "commands", bd.commands);
            bd.catchYoung = b.value("catch_young", bd.catchYoung);
            bd.carryUnits = b.value("carry_units", bd.carryUnits);
            if (b.contains("source")) {
                readStrs(b["source"], "biomes", bd.sourceBiomes);
                bd.sourceChance = b["source"].value("chance", 0.0);
            }
            r.beasts[bd.species] = bd;
        }
    if (j.contains("memory") && j["memory"].is_object())
        for (const auto& [k, v] : j["memory"].items()) r.memory[k] = v.get<std::string>();
    return r;
}

const TamingRules::Beast* TamingRules::beast(const std::string& species) const {
    auto it = beasts.find(species);
    return it == beasts.end() ? nullptr : &it->second;
}

const TamingRules::Command* TamingRules::command(const std::string& id) const {
    for (const auto& c : commands)
        if (c.id == id) return &c;
    return nullptr;
}

const TamingRules& tamingRules(const Content& c) {
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<TamingRules>> cache;
    static const TamingRules kDefaults;
    if (c.dir.empty()) return kDefaults;
    std::lock_guard<std::mutex> lock(mu);
    auto it = cache.find(data::cacheKey(c.dir));
    if (it != cache.end()) return *it->second;
    auto r = std::make_unique<TamingRules>();
    r->on = false; // no file: nothing to tame
    data::InFile f(std::filesystem::path(c.dir) / "taming.json");
    if (f) {
        try {
            *r = TamingRules::fromJson(Json::parse(f));
        } catch (const std::exception&) {
            r->on = false; // checkTaming reports it
        }
    }
    auto* out = r.get();
    cache[data::cacheKey(c.dir)] = std::move(r);
    return *out;
}

std::vector<std::string> checkTaming(const Content& c) {
    std::vector<std::string> err;
    if (c.dir.empty()) return err;
    data::InFile f(std::filesystem::path(c.dir) / "taming.json");
    if (!f) return err;
    try {
        const TamingRules r = TamingRules::fromJson(Json::parse(f));
        for (const auto& [w, cmd] : r.workNeeds)
            if (!r.command(cmd)) err.push_back("taming.json: work '" + w + "' needs unknown command '" + cmd + "'");
        for (const auto& [id, b] : r.beasts) {
            if (!c.speciesOf(id)) err.push_back("taming.json: unknown species '" + id + "'");
            if (!b.into.empty() && !c.speciesOf(b.into)) err.push_back("taming.json: " + id + ".into unknown species '" + b.into + "'");
            for (const auto& f2 : b.food)
                if (!c.items.count(f2)) err.push_back("taming.json: " + id + ".food unknown item '" + f2 + "'");
            for (const auto& cm : b.commands)
                if (!r.command(cm)) err.push_back("taming.json: " + id + " unknown command '" + cm + "'");
            if (b.tameAt <= 0.0 || b.tameAt > 1.0) err.push_back("taming.json: " + id + ".tame_at must be in (0, 1]");
        }
        if (!c.items.count(r.huntItem)) err.push_back("taming.json: hunt.item unknown '" + r.huntItem + "'");
    } catch (const std::exception& e) {
        err.push_back(std::string("taming.json: ") + e.what());
    }
    return err;
}

std::vector<std::string> tamingLocKeys(const Content& c) {
    std::vector<std::string> k;
    const TamingRules& r = tamingRules(c);
    if (!r.on) return k;
    for (const char* e : {"tamed", "ran_away", "caught"}) k.push_back(std::string("chronicle.taming.") + e);
    for (const auto& [kind, m] : r.memory) k.push_back("memory." + m + ".text");
    for (const auto& cm : r.commands) k.push_back("taming.command." + cm.id);
    for (const auto& [wk, cm] : r.workNeeds) k.push_back("taming.work." + wk);
    return k;
}

const BeastBond* bondOf(const World& w, EntityId beast) {
    thread_local BeastBond tmp;
    return loadBond(w, beast, tmp) ? &tmp : nullptr;
}

std::vector<BeastBond> bondsOfMaster(const World& w, EntityId master) {
    std::vector<BeastBond> out;
    if (const Json* bs = bondsC(w))
        for (const auto& [k, v] : bs->items()) {
            BeastBond b;
            from_json(v, b);
            if (b.master == master) out.push_back(b);
        }
    return out;
}

bool knowsCommand(const World& w, EntityId beast, const std::string& command) {
    BeastBond b;
    if (!loadBond(w, beast, b)) return false;
    auto it = b.commands.find(command);
    return it != b.commands.end() && it->second >= 1.0;
}

std::string beastFeed(World& w, Character& who, Character& beast) {
    const TamingRules& r = R(w);
    if (!r.on) return "off";
    BeastBond tmp;
    std::string why;
    BeastBond* b = bondFor(w, who, beast, tmp, why);
    if (!b) return why;
    if (!near(who, beast, r.careRangeM)) return "too_far";
    if (b->trust < r.approachAt && beast.hasMoodlet("alarmed", w.now())) return "shy";
    const TamingRules::Beast& bd = *r.beast(beast.species);
    if (b->feedsDay != dayOf(w)) b->feedsDay = dayOf(w), b->feeds = 0;
    if (b->feeds >= r.feedsPerDay) return "sated";
    if (takeFood(who, bd).empty()) return "no_food";
    ++b->feeds;
    b->lastCare = w.now();
    beast.needs["hunger"] = std::min(1.0, beast.need("hunger") + 0.3);
    addTrust(w, *b, r.feedTrust * bd.ease * (0.5 + skillOf(who, r.skill)));
    saveBond(w, *b);
    return "";
}

std::string beastGroom(World& w, Character& who, Character& beast) {
    const TamingRules& r = R(w);
    if (!r.on) return "off";
    BeastBond tmp;
    std::string why;
    BeastBond* b = bondFor(w, who, beast, tmp, why);
    if (!b) return why;
    if (!near(who, beast, r.careRangeM)) return "too_far";
    if (b->trust < r.calmAt) return "shy";
    if (b->groomDay == dayOf(w)) return "done_today";
    b->groomDay = dayOf(w);
    b->lastCare = w.now();
    addTrust(w, *b, r.groomTrust * r.beast(beast.species)->ease);
    saveBond(w, *b);
    return "";
}

std::string beastTrain(World& w, Character& who, Character& beast, const std::string& command) {
    const TamingRules& r = R(w);
    if (!r.on) return "off";
    BeastBond b;
    if (!loadBond(w, beast.id, b) || b.master != who.id) return "not_yours";
    const TamingRules::Beast* bd = r.beast(beast.species);
    const TamingRules::Command* cm = r.command(command);
    if (!bd || !cm || std::find(bd->commands.begin(), bd->commands.end(), command) == bd->commands.end()) return "cannot_learn";
    if (!near(who, beast, r.careRangeM)) return "too_far";
    if (b.trust < cm->minTrust) return "no_trust";
    if (b.commands[command] >= 1.0) return "knows";
    if (b.lessonsDay != dayOf(w)) b.lessonsDay = dayOf(w), b.lessons = 0;
    if (b.lessons >= r.lessonsPerDay) return "tired";
    ++b.lessons;
    b.lastCare = w.now();
    const double step = bd->ease * (0.5 + skillOf(who, r.skill)) / cm->lessons;
    b.commands[command] = std::min(1.0, b.commands[command] + step);
    saveBond(w, b);
    return "";
}

std::string beastOrder(World& w, Character& who, Character& beast, const std::string& work) {
    const TamingRules& r = R(w);
    if (!r.on) return "off";
    BeastBond b;
    if (!loadBond(w, beast.id, b) || b.master != who.id) return "not_yours";
    if (!work.empty() && work != "none") {
        auto it = r.workNeeds.find(work);
        if (it == r.workNeeds.end()) return "unknown_work";
        auto c = b.commands.find(it->second);
        if (c == b.commands.end() || c->second < 1.0) return "not_trained";
        if (const TamingRules::Command* cm = r.command(it->second); cm && b.trust < cm->minTrust) return "no_trust";
    }
    b.work = work == "none" ? "" : work;
    b.target = kNone;
    if (b.work == "guard")
        if (const Family* f = w.familyOf(who)) b.target = f->storage;
    saveBond(w, b);
    return "";
}

std::string beastHit(World& w, Character& who, Character& beast) {
    const TamingRules& r = R(w);
    BeastBond b;
    if (!loadBond(w, beast.id, b) || b.master != who.id) return "not_yours";
    b.trust = std::clamp(b.trust + r.hitTrust, 0.0, 1.0);
    if (b.trust < r.runawayBelow) {
        runAway(w, b, beast);
        return "";
    }
    saveBond(w, b);
    return "";
}

std::string beastLoad(World& w, Character& who, Character& beast, const std::string& item, int n) {
    const TamingRules& r = R(w);
    BeastBond b;
    if (!loadBond(w, beast.id, b) || b.master != who.id) return "not_yours";
    const TamingRules::Beast* bd = r.beast(beast.species);
    if (!bd || bd->carryUnits <= 0) return "cannot_carry";
    if (!knowsCommand(w, beast.id, r.workNeeds.count("carry") ? r.workNeeds.at("carry") : "carry")) return "not_trained";
    if (!near(who, beast, r.careRangeM)) return "too_far";
    int load = 0;
    for (const auto& [k, v] : beast.inventory) load += v;
    if (n < 0) { // unload
        auto it = beast.inventory.find(item);
        if (it == beast.inventory.end()) return "none";
        const int k = std::min(-n, it->second);
        who.inventory[item] += k;
        if ((it->second -= k) <= 0) beast.inventory.erase(it);
        return "";
    }
    auto it = who.inventory.find(item);
    if (it == who.inventory.end() || it->second <= 0) return "none";
    const int k = std::min({n, it->second, bd->carryUnits - load});
    if (k <= 0) return "full";
    beast.inventory[item] += k;
    if ((it->second -= k) <= 0) who.inventory.erase(it);
    return "";
}

std::string beastRelease(World& w, Character& who, Character& beast) {
    BeastBond b;
    if (!loadBond(w, beast.id, b) || b.master != who.id) return "not_yours";
    const SpeciesDef* s = w.content().speciesOf(beast.species);
    if (!(s && s->domestic)) beast.status.family = kNone;
    dropBond(w, beast.id);
    return "";
}

double catchChance(const World& w, const Character& who, const std::string& species) {
    const TamingRules& r = R(w);
    const TamingRules::Beast* bd = r.beast(species);
    if (!r.on || !bd) return 0.0;
    const double sk = skillOf(who, r.skill);
    if (sk < bd->minSkill) return 0.0;
    return std::clamp(r.catchBase * bd->ease * (0.5 + sk), 0.0, 0.95);
}

std::string beastCatch(World& w, Character& who, Character* group, const std::string& species, EntityId* out) {
    const TamingRules& r = R(w);
    if (!r.on) return "off";
    const TamingRules::Beast* bd = r.beast(species);
    if (!bd) return "not_tamable";
    if (skillOf(who, r.skill) < bd->minSkill) return "unskilled";
    double p = catchChance(w, who, species);
    Vec2 at = who.pos;
    if (group) {
        if (!bd->catchYoung) return "cannot_catch";
        if (group->group < 2) return "too_few";
        if (group->status.family != kNone) return "not_yours";
        if (!near(who, *group, r.careRangeM * 3.0)) return "too_far";
        at = group->pos;
    } else {
        if (bd->sourceBiomes.empty() || bd->sourceChance <= 0.0) return "none_here";
        if (w.map().waterAt(who.pos)) return "none_here";
        const std::string& b = w.map().biomeAt(who.pos);
        if (std::find(bd->sourceBiomes.begin(), bd->sourceBiomes.end(), b) == bd->sourceBiomes.end()) return "none_here";
        p *= bd->sourceChance;
    }
    Rng rng = agentRng(w.seed(), who.id, w.now(), "catch:" + species);
    if (rng.uniform() >= p) {
        if (group && !group->hasMoodlet("alarmed", w.now())) group->moodlets.push_back({"alarmed", 0.0, w.now() + 6});
        return "failed";
    }
    if (group) --group->group;
    Character a;
    a.species = species;
    a.name = species;
    a.group = 1;
    a.pos = {who.pos.x + 1.0, who.pos.y};
    a.den = at;
    a.needs["hunger"] = 0.6;
    a.body.ageDays = 30;
    a.body.sex = rng.uniform() < 0.5 ? 'f' : 'm';
    Character& born = w.addCharacter(std::move(a));
    BeastBond b;
    b.beast = born.id;
    b.master = who.id;
    b.trust = r.catchTrust;
    b.since = b.lastCare = w.now();
    saveBond(w, b);
    remember(w, who, "caught", {born.id}, 0.15);
    w.chronicle("taming", {who.id, born.id}, "chronicle.taming.caught", Json{{"species", species}});
    if (out) *out = born.id;
    return "";
}

bool bondThink(World& w, Character& a, const SpeciesDef& s) {
    const Json* bs = bondsC(w);
    if (!bs || bs->empty()) return false;
    const TamingRules& r = R(w);
    BeastBond b;
    if (!r.on || !loadBond(w, a.id, b)) return false;
    Character* m = w.character(b.master);
    if (!person(m)) return false;
    const double speed = std::max(1.0, s.speedMPerTick);
    if (b.trust < r.calmAt) {
        // not yet calm: it stays put by its master instead of running, else it is wild
        if (b.trust >= r.approachAt && near(a, *m, r.careRangeM * 4.0)) return true;
        return false;
    }
    if (b.work == "follow" || b.work == "carry" || b.work == "hunt") {
        if (!near(a, *m, r.followM)) stepToward(a, m->pos, speed);
        return true;
    }
    if (b.work == "stay") return true;
    if (b.work == "guard") {
        const WorldObject* st = w.object(b.target);
        const Vec2 home = st ? st->pos : a.den;
        if (dist(a.pos, home) > r.guardM * 0.3) stepToward(a, home, speed * 0.6);
        if (!w.isNight() || b.alarmDay == dayOf(w)) return true;
        // a stranger near the home at night is barked at: the household hears it
        for (const auto& [id, c] : w.characters()) {
            if (!person(&c) || c.status.family == a.status.family || dist(c.pos, home) > r.guardM) continue;
            b.alarmDay = dayOf(w);
            saveBond(w, b);
            if (const Family* f = w.families().count(a.status.family) ? &w.families().at(a.status.family) : nullptr)
                for (EntityId mid : f->members)
                    if (Character* fm = w.character(mid); person(fm) && dist(fm->pos, home) <= r.alarmM)
                        remember(w, *fm, "alarm", {c.id, a.id}, -0.05);
            if (Character* in = w.character(id); in && !in->hasMoodlet("barked_at", w.now()))
                in->moodlets.push_back({"barked_at", -0.05, w.now() + 6});
            break;
        }
        return true;
    }
    if (!b.tamed) {
        // calm but not yet the house's: keeps near the master
        if (!near(a, *m, r.careRangeM * 2.0)) stepToward(a, m->pos, speed * 0.5);
        return true;
    }
    if (s.domestic) return false; // no work: livestock keep the den as their kind does
    // a tamed beast of a wild kind keeps to its den and lets people be
    if (dist(a.pos, a.den) > std::max(20.0, s.territoryM * 0.2)) stepToward(a, a.den, speed * 0.5);
    return true;
}

void tamingDaily(World& w) {
    const TamingRules& r = R(w);
    if (!r.on) return;
    const int today = dayOf(w);
    if (const Json* bs = bondsC(w); bs && !bs->empty()) {
        std::vector<BeastBond> all;
        for (const auto& [k, v] : bs->items()) {
            BeastBond b;
            from_json(v, b);
            all.push_back(b);
        }
        for (BeastBond& b : all) {
            Character* a = w.character(b.beast);
            Character* m = w.character(b.master);
            if (!beastOk(a)) {
                dropBond(w, b.beast);
                continue;
            }
            if (!person(m)) {
                // the master is gone: another of the house takes the beast on, else it is alone
                EntityId heir = kNone;
                if (a->status.family != kNone)
                    if (auto f = w.families().find(a->status.family); f != w.families().end())
                        for (EntityId mid : f->second.members)
                            if (person(w.character(mid))) {
                                heir = mid;
                                break;
                            }
                if (heir == kNone) {
                    runAway(w, b, *a);
                    continue;
                }
                b.master = heir;
                b.trust *= 0.7;
            }
            const TamingRules::Beast* bd = r.beast(a->species);
            // the household's store feeds a tamed beast that has not been fed by hand today
            bool cared = b.feedsDay == today || b.lessonsDay == today || b.groomDay == today;
            if (!cared && b.tamed && bd && a->status.family != kNone)
                if (auto f = w.families().find(a->status.family); f != w.families().end())
                    if (WorldObject* st = w.object(f->second.storage))
                        for (const auto& food : bd->food) {
                            auto it = st->stock.find(food);
                            if (it == st->stock.end() || it->second <= 0) continue;
                            if (--it->second <= 0) st->stock.erase(it);
                            a->needs["hunger"] = std::min(1.0, a->need("hunger") + 0.4);
                            addTrust(w, b, r.keeperTrust);
                            cared = true;
                            break;
                        }
            const SpeciesDef* s = w.content().speciesOf(a->species);
            if (cared || (s && s->domestic && a->need("hunger") > 0.4)) b.lastCare = w.now();
            if (w.now() - b.lastCare > static_cast<Tick>(r.neglectDays) * kTicksPerDay) b.trust -= r.trustDecayDaily;
            if (b.trust < r.runawayBelow && (b.tamed || w.now() - b.since > static_cast<Tick>(r.neglectDays) * kTicksPerDay)) {
                runAway(w, b, *a);
                continue;
            }
            // hunting: game of a wild group near the beast goes to the household's store
            if (b.work == "hunt" && b.tamed && a->status.family != kNone) {
                const std::string cmd = r.workNeeds.count("hunt") ? r.workNeeds.at("hunt") : "hunt";
                const double p = r.huntDaily * b.trust * std::min(1.0, b.commands[cmd]);
                Rng rng = agentRng(w.seed(), a->id, w.now(), "beast_hunt");
                if (rng.uniform() < p) {
                    Character* prey = nullptr;
                    double best = r.huntPreyM;
                    for (auto& [id, c] : w.characters()) {
                        if (!c.isAnimal() || !c.body.alive || c.status.family != kNone || c.group < 2) continue;
                        if (std::find(r.huntPrey.begin(), r.huntPrey.end(), c.species) == r.huntPrey.end()) continue;
                        const double d = dist(c.pos, a->pos);
                        if (d < best) best = d, prey = &c;
                    }
                    if (prey) {
                        loseHeads(w, *prey, 1, "hunted");
                        if (auto f = w.families().find(a->status.family); f != w.families().end())
                            if (WorldObject* st = w.object(f->second.storage)) st->stock[r.huntItem] += r.huntUnits;
                    }
                }
            }
            saveBond(w, b);
        }
    }
    // NPCs: one with the skill catches a young one of a tamable kind near home, trains
    // what it has and sets it to work by what the person does.
    std::vector<EntityId> ids;
    for (const auto& [id, c] : w.characters())
        if (person(&c) && !c.controller.isPlayer() && c.body.stage() == "adult" && skillOf(c, r.skill) >= r.npcMinSkill)
            ids.push_back(id);
    for (EntityId id : ids) {
        Character* c = w.character(id);
        if (!person(c)) continue;
        auto mine = bondsOfMaster(w, id);
        // lessons and work for the beasts it has
        for (const BeastBond& b : mine) {
            Character* a = w.character(b.beast);
            if (!beastOk(a)) continue;
            const TamingRules::Beast* bd = r.beast(a->species);
            if (!bd) continue;
            const Vec2 keep = c->pos;
            c->pos = a->pos; // a lesson at the beast (the day's own walk is not simulated for it)
            if (!b.tamed) {
                const std::string food = bd->food.empty() ? "" : bd->food.front();
                if (!food.empty() && c->has(food) == 0)
                    if (const Family* f = w.familyOf(*c))
                        if (WorldObject* st = w.object(f->storage); st && st->stock.count(food) && st->stock[food] > 0) {
                            if (--st->stock[food] <= 0) st->stock.erase(food);
                            c->inventory[food] += 1;
                        }
                beastFeed(w, *c, *a);
            } else {
                for (const auto& cm : bd->commands)
                    if (!knowsCommand(w, a->id, cm) && beastTrain(w, *c, *a, cm).empty()) break;
                std::string want = "guard";
                for (const auto& hs : r.npcHunterSkills)
                    if (skillOf(*c, hs) >= r.npcHunterMin) want = "hunt";
                if (const BeastBond* cur = bondOf(w, a->id); cur && cur->work.empty()) beastOrder(w, *c, *a, want);
            }
            c->pos = keep;
        }
        if (static_cast<int>(mine.size()) >= r.npcMaxBeasts) continue;
        Rng rng = agentRng(w.seed(), id, w.now(), "npc_tame");
        if (rng.uniform() >= r.npcTameDaily) continue;
        Vec2 home = c->pos;
        if (const Family* f = w.familyOf(*c))
            if (const WorldObject* st = w.object(f->storage)) home = st->pos;
        Character* best = nullptr;
        double bestD = r.npcReachM;
        for (auto& [gid, g] : w.characters()) {
            if (!g.isAnimal() || !g.body.alive || g.status.family != kNone || g.group < 2) continue;
            const TamingRules::Beast* bd = r.beast(g.species);
            if (!bd || !bd->catchYoung || skillOf(*c, r.skill) < bd->minSkill) continue;
            const double d = dist(g.pos, home);
            if (d < bestD) bestD = d, best = &g;
        }
        if (!best) continue;
        const Vec2 keep = c->pos;
        c->pos = best->pos;
        beastCatch(w, *c, best, best->species);
        c->pos = keep;
    }
}

void installTaming(World& w) { w.addCommandHandler(handle); }

} // namespace lr::sim

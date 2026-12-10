#include "sim/messengers.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <mutex>
#include <stdexcept>

#include "sim/character.hpp"
#include "sim/content.hpp"
#include "sim/data_fs.hpp"
#include "sim/rumors.hpp"
#include "sim/taming.hpp"
#include "sim/world.hpp"

namespace lr::sim {

namespace {

constexpr const char* kState = "messages";

const MessageRules& R(const World& w) { return messageRules(w.content()); }
bool person(const Character* c) { return c && c->body.alive && !c->isAnimal(); }

void to_json(Json& j, const Message& m) {
    j = Json{{"id", m.id}, {"from", m.from}, {"to", m.to}, {"fact", m.fact}, {"kind", m.kind}, {"carrier", m.carrier},
             {"cid", m.carrierId}, {"sealed", m.sealed}, {"broken", m.sealBroken}, {"ask", m.ask}, {"sent", m.sent},
             {"due", m.due}, {"km", m.km}, {"conf", m.conf}, {"status", m.status}, {"by", m.interceptor},
             {"read", m.readBy}};
}

void from_json(const Json& j, Message& m) {
    m.id = j.value("id", kNone);
    m.from = j.value("from", kNone);
    m.to = j.value("to", kNone);
    m.fact = j.value("fact", kNone);
    m.kind = j.value("kind", std::string("word"));
    m.carrier = j.value("carrier", std::string("courier"));
    m.carrierId = j.value("cid", kNone);
    m.sealed = j.value("sealed", false);
    m.sealBroken = j.value("broken", false);
    m.ask = j.contains("ask") ? j["ask"] : Json();
    m.sent = j.value("sent", Tick{0});
    m.due = j.value("due", Tick{0});
    m.km = j.value("km", 0.0);
    m.conf = j.value("conf", 1.0);
    m.status = j.value("status", std::string("on_way"));
    m.interceptor = j.value("by", kNone);
    if (j.contains("read")) m.readBy = j["read"].get<std::vector<EntityId>>();
}

Json& stateJ(World& w) {
    Json& s = w.moduleState(kState);
    if (!s.is_object()) s = Json::object();
    if (!s.contains("list") || !s["list"].is_array()) s["list"] = Json::array();
    if (!s.contains("next")) s["next"] = 1;
    return s;
}

const Json* listC(const World& w) {
    const Json* s = w.moduleState(kState);
    if (!s || !s->is_object() || !s->contains("list")) return nullptr;
    return &(*s)["list"];
}

std::vector<Message> loadAll(const World& w) {
    std::vector<Message> out;
    if (const Json* l = listC(w))
        for (const Json& j : *l) {
            Message m;
            from_json(j, m);
            out.push_back(std::move(m));
        }
    return out;
}

void saveAll(World& w, const std::vector<Message>& all) {
    Json& s = stateJ(w);
    Json l = Json::array();
    for (const Message& m : all) {
        Json j;
        to_json(j, m);
        l.push_back(std::move(j));
    }
    s["list"] = std::move(l);
}

EntityId settlementOf(const World& w, const Character& c) {
    if (const Family* f = w.familyOf(c); f && f->settlement != kNone) return f->settlement;
    return c.status.settlement;
}

void remember(World& w, Character& c, const char* kind, std::vector<EntityId> who, EntityId fact, double conf, double valence,
              const char* source) {
    const MessageRules& r = R(w);
    auto it = r.memory.find(kind);
    if (it == r.memory.end() || it->second.empty()) return;
    MemoryEntry m{0, it->second, std::move(who), kNone, valence, 0.0, source, conf};
    m.fact = fact;
    if (!m.who.empty()) m.chain = {m.who.front()};
    w.remember(c, std::move(m));
}

// `reader` learns the message's fact (a retelling from the sender).
void readBy(World& w, Message& m, Character& reader, double conf) {
    if (std::find(m.readBy.begin(), m.readBy.end(), reader.id) != m.readBy.end()) return;
    m.readBy.push_back(reader.id);
    recordRetelling(w, m.fact, m.from, reader.id, conf, 1);
    remember(w, reader, "read", {m.from, m.to}, m.fact, conf, 0.0, "heard");
}

Rng rngOf(const World& w, const Message& m, const char* salt) {
    return agentRng(w.seed(), m.id, w.now() / kTicksPerDay, std::string("msg:") + salt);
}

// The one most hostile to the sender or the addressee (not them, not the carrier), kNone = robbers.
EntityId interceptorOf(World& w, const Message& m) {
    EntityId best = kNone;
    double top = 0.2;
    for (const auto& [id, c] : w.characters()) {
        if (!person(&c) || id == m.from || id == m.to || id == m.carrierId) continue;
        for (EntityId t : {m.from, m.to}) {
            auto it = c.relations.find(t);
            if (it != c.relations.end() && it->second.enmity > top) top = it->second.enmity, best = id;
        }
    }
    return best;
}

void deliver(World& w, Message& m) {
    const MessageRules& r = R(w);
    m.status = "delivered";
    Character* to = w.character(m.to);
    if (!person(to)) {
        m.status = "lost";
        return;
    }
    recordRetelling(w, m.fact, m.from, m.to, m.conf, 1);
    remember(w, *to, "received", {m.from}, m.fact, m.conf, 0.1, "told");
    if (std::find(m.readBy.begin(), m.readBy.end(), m.to) == m.readBy.end()) m.readBy.push_back(m.to);
    if (m.sealed && m.sealBroken && rngOf(w, m, "seen").uniform() < r.sealBrokenSeen)
        remember(w, *to, "seal_broken", {m.from}, m.fact, 1.0, -0.1, "seen");
    w.chronicle("message", {m.from, m.to}, "chronicle.message.delivered", Json{{"kind", m.kind}, {"carrier", m.carrier}});
    // an errand: the NPC addressee takes it up (the player's person only knows of it)
    if (m.ask.is_object() && !to->controller.isPlayer()) {
        const std::string act = m.ask.value("act", std::string());
        if (!act.empty() && w.content().interaction(act))
            to->ai.queue.push_back(QueuedTask{act, m.ask.value("target", kNone), r.askPriority, w.now(), 3 * kTicksPerDay,
                                              "message", "message"});
    }
}

bool handle(World& w, Command& cmd) {
    if (cmd.type != "message_send" && cmd.type != "message_list") return false;
    Character* me = w.character(cmd.args.at("id").get<EntityId>());
    if (!person(me)) throw std::runtime_error("no such character");
    const bool byPlayer = cmd.source.rfind("player:", 0) == 0 || cmd.args.contains("player");
    if (byPlayer) {
        const int pid = cmd.args.contains("player") ? cmd.args["player"].get<int>() : std::stoi(cmd.source.substr(7));
        if (!me->controller.isPlayer() || me->controller.playerId != pid) throw std::runtime_error("not controlled by player");
    }
    if (cmd.type == "message_list") {
        cmd.result = "ok:" + std::to_string(messagesOf(w, me->id).size());
        return true;
    }
    SendSpec s;
    s.to = cmd.args.at("to").get<EntityId>();
    s.fact = cmd.args.value("fact", kNone);
    s.kind = cmd.args.value("kind", s.kind);
    s.carrier = cmd.args.value("carrier", s.carrier);
    s.carrierId = cmd.args.value("carrier_id", kNone);
    s.sealed = cmd.args.value("sealed", s.sealed);
    if (cmd.args.contains("ask")) s.ask = cmd.args["ask"];
    EntityId id = kNone;
    const std::string why = sendMessage(w, *me, s, &id);
    cmd.result = why.empty() ? "ok:" + std::to_string(id) : "rejected:" + why;
    return true;
}

// The news of a chronicle entry goes to the kin of its subject who live elsewhere.
void newsHook(World& w, const ChronicleEntry& e) {
    const MessageRules& r = R(w);
    if (!r.on || e.who.empty()) return;
    if (std::find(r.newsChronicle.begin(), r.newsChronicle.end(), e.type) == r.newsChronicle.end()) return;
    const Character* subj = w.character(e.who.front());
    if (!subj || subj->isAnimal() || subj->status.dynasty == kNone) return;
    const EntityId here = settlementOf(w, *subj);
    // the sender: the subject alive, else a living member of the subject's household
    Character* from = person(w.character(subj->id)) ? w.character(subj->id) : nullptr;
    if (!from)
        if (auto f = w.families().find(subj->status.family); f != w.families().end())
            for (EntityId mid : f->second.members)
                if (Character* c = w.character(mid); person(c)) {
                    from = c;
                    break;
                }
    if (!from) return;
    std::vector<EntityId> kin;
    for (const auto& [id, c] : w.characters())
        if (person(&c) && c.status.dynasty == subj->status.dynasty && id != from->id && settlementOf(w, c) != here)
            kin.push_back(id);
    if (kin.empty()) return;
    Rng rng = agentRng(w.seed(), from->id, w.now(), "news:" + e.type);
    if (rng.uniform() >= r.newsChance) return;
    Fact f;
    f.pred = e.type;
    f.roles["subject"] = subj->id;
    f.place = subj->pos;
    f.witnesses = {from->id};
    f.tags = {"news"};
    f.outcome = "event";
    const EntityId fact = w.addFact(std::move(f)).id;
    int n = 0;
    for (EntityId k : kin) {
        if (n >= r.newsMaxKin) break;
        SendSpec s;
        s.to = k;
        s.fact = fact;
        s.kind = from->knowledge.count(r.letterKnowledge) ? "letter" : "word";
        s.carrier = "courier";
        for (const BeastBond& b : bondsOfMaster(w, from->id))
            if (const auto* c = r.carrier("bird"); c && knowsCommand(w, b.beast, c->needsCommand) && s.kind == "letter")
                s.carrier = "bird", s.carrierId = b.beast;
        if (sendMessage(w, *from, s).empty()) ++n;
    }
}

} // namespace

MessageRules MessageRules::fromJson(const Json& root) {
    MessageRules r;
    const Json& j = root.contains("messengers") ? root["messengers"] : root;
    r.on = j.value("on", r.on);
    if (j.contains("carriers") && j["carriers"].is_object())
        for (const auto& [k, v] : j["carriers"].items()) {
            Carrier c;
            c.kmDay = v.value("km_day", c.kmDay);
            c.loseDaily = v.value("lose_daily", c.loseDaily);
            c.interceptDaily = v.value("intercept_daily", c.interceptDaily);
            c.readsLetter = v.value("reads_letter", c.readsLetter);
            c.conf = v.value("conf", c.conf);
            c.maxKm = v.value("max_km", c.maxKm);
            c.letterOnly = v.value("letter_only", c.letterOnly);
            c.needsPerson = v.value("needs_person", c.needsPerson);
            c.needsCommand = v.value("needs_command", c.needsCommand);
            c.fee = v.value("fee", c.fee);
            r.carriers[k] = c;
        }
    r.letterKnowledge = j.value("letter_knowledge", r.letterKnowledge);
    r.interceptKeeps = j.value("intercept_keeps", r.interceptKeeps);
    r.sealBrokenSeen = j.value("seal_broken_seen", r.sealBrokenSeen);
    if (j.contains("memory") && j["memory"].is_object())
        for (const auto& [k, v] : j["memory"].items()) r.memory[k] = v.get<std::string>();
    if (j.contains("npc")) {
        const Json& n = j["npc"];
        if (n.contains("news_chronicle")) r.newsChronicle = n["news_chronicle"].get<std::vector<std::string>>();
        r.newsChance = n.value("news_chance", r.newsChance);
        r.newsMaxKin = n.value("news_max_kin", r.newsMaxKin);
        r.askPriority = n.value("ask_priority", r.askPriority);
    }
    return r;
}

const MessageRules::Carrier* MessageRules::carrier(const std::string& id) const {
    auto it = carriers.find(id);
    return it == carriers.end() ? nullptr : &it->second;
}

const MessageRules& messageRules(const Content& c) {
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<MessageRules>> cache;
    static const MessageRules kDefaults = [] {
        MessageRules r;
        r.on = false;
        return r;
    }();
    if (c.dir.empty()) return kDefaults;
    std::lock_guard<std::mutex> lock(mu);
    auto it = cache.find(data::cacheKey(c.dir));
    if (it != cache.end()) return *it->second;
    auto r = std::make_unique<MessageRules>();
    r->on = false;
    data::InFile f(std::filesystem::path(c.dir) / "messengers.json");
    if (f) {
        try {
            *r = MessageRules::fromJson(Json::parse(f));
        } catch (const std::exception&) {
            r->on = false;
        }
    }
    auto* out = r.get();
    cache[data::cacheKey(c.dir)] = std::move(r);
    return *out;
}

std::vector<std::string> checkMessages(const Content& c) {
    std::vector<std::string> err;
    if (c.dir.empty()) return err;
    data::InFile f(std::filesystem::path(c.dir) / "messengers.json");
    if (!f) return err;
    try {
        const MessageRules r = MessageRules::fromJson(Json::parse(f));
        if (r.carriers.empty()) err.push_back("messengers.json: no carriers");
        for (const auto& [id, cr] : r.carriers) {
            if (cr.kmDay <= 0.0) err.push_back("messengers.json: " + id + ".km_day must be > 0");
            if (cr.loseDaily < 0.0 || cr.loseDaily > 1.0 || cr.interceptDaily < 0.0 || cr.interceptDaily > 1.0)
                err.push_back("messengers.json: " + id + " chances must be in [0, 1]");
            if (!cr.needsCommand.empty()) {
                const TamingRules& t = tamingRules(c);
                if (!t.command(cr.needsCommand)) err.push_back("messengers.json: " + id + " needs unknown command '" + cr.needsCommand + "'");
            }
        }
        if (!r.carrier("courier")) err.push_back("messengers.json: the courier carrier is missing (NPC news use it)");
    } catch (const std::exception& e) {
        err.push_back(std::string("messengers.json: ") + e.what());
    }
    return err;
}

std::vector<std::string> messageLocKeys(const Content& c) {
    std::vector<std::string> k;
    const MessageRules& r = messageRules(c);
    if (!r.on) return k;
    for (const char* e : {"delivered", "intercepted"}) k.push_back(std::string("chronicle.message.") + e);
    for (const auto& [kind, m] : r.memory) k.push_back("memory." + m + ".text");
    for (const auto& [id, cr] : r.carriers) k.push_back("message.carrier." + id);
    for (const char* kd : {"letter", "word"}) k.push_back(std::string("message.kind.") + kd);
    return k;
}

double messageKm(const World& w, const Character& a, const Character& b) {
    const EntityId sa = settlementOf(w, a), sb = settlementOf(w, b);
    if (sa != kNone && sb != kNone && sa != sb) {
        auto ia = w.settlements().find(sa), ib = w.settlements().find(sb);
        if (ia != w.settlements().end() && ib != w.settlements().end()) return dist(ia->second.center, ib->second.center) / 1000.0;
    }
    return dist(a.pos, b.pos) / 1000.0;
}

std::string sendMessage(World& w, Character& from, const SendSpec& spec, EntityId* out) {
    const MessageRules& r = R(w);
    if (!r.on) return "off";
    Character* to = w.character(spec.to);
    if (!person(to) || to->id == from.id) return "no_addressee";
    const MessageRules::Carrier* cr = r.carrier(spec.carrier);
    if (!cr) return "unknown_carrier";
    if (spec.kind != "letter" && spec.kind != "word") return "unknown_kind";
    if (spec.kind == "letter" && !from.knowledge.count(r.letterKnowledge)) return "cannot_write";
    if (cr->letterOnly && spec.kind != "letter") return "letter_only";
    const double km = messageKm(w, from, *to);
    if (cr->maxKm > 0.0 && km > cr->maxKm) return "too_far";
    EntityId carrierId = spec.carrierId;
    if (spec.carrier == "self") carrierId = from.id;
    if (cr->needsPerson) {
        Character* c = w.character(carrierId);
        if (!person(c) || c->id == to->id) return "no_carrier";
    }
    if (!cr->needsCommand.empty()) {
        const BeastBond* b = bondOf(w, carrierId);
        if (!b || b->master != from.id || !knowsCommand(w, carrierId, cr->needsCommand)) return "no_carrier";
    }
    if (cr->fee > 0) {
        auto it = from.inventory.find("coin");
        if (it == from.inventory.end() || it->second < cr->fee) return "no_coin";
        if ((it->second -= cr->fee) <= 0) from.inventory.erase(it);
    }
    EntityId fact = spec.fact;
    if (fact == kNone || fact > static_cast<EntityId>(w.facts().size())) {
        if (spec.fact != kNone) return "no_fact";
        // an errand of its own: the message is the fact
        Fact f;
        f.pred = "errand";
        f.roles["sender"] = from.id;
        f.roles["addressee"] = to->id;
        if (spec.ask.is_object()) f.roles["object"] = spec.ask.value("target", kNone);
        f.place = from.pos;
        f.witnesses = {from.id};
        f.tags = {"message"};
        f.outcome = "event";
        fact = w.addFact(std::move(f)).id;
    }
    rumorOfFact(w, fact, from.id);
    Json& s = stateJ(w);
    Message m;
    m.id = s["next"].get<EntityId>();
    s["next"] = m.id + 1;
    m.from = from.id;
    m.to = to->id;
    m.fact = fact;
    m.kind = spec.kind;
    m.carrier = spec.carrier;
    m.carrierId = carrierId;
    m.sealed = spec.kind == "letter" && spec.sealed;
    m.ask = spec.ask;
    m.sent = w.now();
    m.km = km;
    m.conf = spec.kind == "word" ? cr->conf : 1.0;
    m.due = w.now() + static_cast<Tick>(std::ceil(km / cr->kmDay * kTicksPerDay));
    // a spoken word is known to whoever carries it
    std::vector<Message> all = loadAll(w);
    if (spec.kind == "word")
        if (Character* c = w.character(carrierId); person(c) && c->id != from.id) {
            readBy(w, m, *c, m.conf);
            remember(w, *c, "carried", {from.id, to->id}, fact, m.conf, 0.0, "told");
        }
    all.push_back(m);
    saveAll(w, all);
    if (out) *out = m.id;
    return "";
}

const Message* messageById(const World& w, EntityId id) {
    thread_local Message tmp;
    if (const Json* l = listC(w))
        for (const Json& j : *l)
            if (j.value("id", kNone) == id) {
                from_json(j, tmp);
                return &tmp;
            }
    return nullptr;
}

std::vector<Message> messagesOf(const World& w, EntityId p) {
    std::vector<Message> out;
    for (Message& m : loadAll(w))
        if (m.from == p || m.to == p) out.push_back(std::move(m));
    return out;
}

void messagesDaily(World& w) {
    const MessageRules& r = R(w);
    if (!r.on) return;
    const Json* l = listC(w);
    if (!l || l->empty()) return;
    std::vector<Message> all = loadAll(w);
    bool changed = false;
    for (Message& m : all) {
        if (m.status != "on_way") continue;
        changed = true;
        const MessageRules::Carrier* cr = r.carrier(m.carrier);
        if (!cr) {
            m.status = "lost";
            continue;
        }
        // the carrier is dead: the message is lost with them
        if (m.carrierId != kNone)
            if (const Character* c = w.character(m.carrierId); !c || !c->body.alive) {
                m.status = "lost";
                continue;
            }
        if (rngOf(w, m, "lose").uniform() < cr->loseDaily) {
            m.status = "lost";
            continue;
        }
        if (rngOf(w, m, "intercept").uniform() < cr->interceptDaily) {
            const EntityId by = interceptorOf(w, m);
            m.interceptor = by;
            if (Character* ic = w.character(by); person(ic)) readBy(w, m, *ic, 1.0);
            if (m.sealed) m.sealBroken = true;
            w.chronicle("message", {m.from, m.to}, "chronicle.message.intercepted", Json{{"by", by}});
            if (rngOf(w, m, "keep").uniform() < r.interceptKeeps) {
                m.status = "intercepted";
                // the fact behind it is a deed that can be found out
                Fact f;
                f.pred = r.interceptPred;
                f.roles["doer"] = by;
                f.roles["victim"] = m.from;
                f.roles["object"] = m.to;
                f.tags = {"message"};
                w.addFact(std::move(f));
                continue;
            }
        }
        // the carrier reads a letter: sealed by chance, open at once
        if (m.kind == "letter" && m.carrierId != kNone && m.carrierId != m.from)
            if (Character* c = w.character(m.carrierId); person(c)) {
                const bool reads = !m.sealed || rngOf(w, m, "peek").uniform() < cr->readsLetter;
                if (reads && c->knowledge.count(r.letterKnowledge)) {
                    readBy(w, m, *c, 1.0);
                    if (m.sealed) m.sealBroken = true;
                }
            }
        if (w.now() >= m.due) deliver(w, m);
    }
    // finished messages are kept a while for the record, then leave
    const Tick keep = 28 * kTicksPerDay;
    all.erase(std::remove_if(all.begin(), all.end(), [&](const Message& m) { return m.status != "on_way" && w.now() - m.due > keep; }),
              all.end());
    if (changed || all.size() != l->size()) saveAll(w, all);
}

void installMessengers(World& w) {
    w.addCommandHandler(handle);
    w.addChronicleHook(newsHook);
}

} // namespace lr::sim

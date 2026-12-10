#include "sim/outings.hpp"
#include "sim/player_asks.hpp"

#include <algorithm>
#include <stdexcept>

#include "sim/ai.hpp"
#include "sim/amends.hpp"
#include "sim/apprentice.hpp"
#include "sim/ask_answers.hpp"
#include "sim/character.hpp"
#include "sim/dialogue_say.hpp"
#include "sim/orders.hpp"
#include "sim/social_chain.hpp"
#include "sim/trade.hpp"
#include "sim/world.hpp"

namespace lr::sim {

namespace {

Tick ttlOf(const World& w) {
    const SocialRules* R = socialRules(w.content());
    return R ? R->playerAnswerTicks : 36;
}

bool live(const World& w, const Json& a) {
    if (w.now() - a.value("tick", Tick{0}) > ttlOf(w)) return false;
    const Character* f = w.character(a.value("from", kNone));
    return f && f->body.alive;
}

Json* asksOf(Character& c) {
    if (!c.deal.is_object() || !c.deal.contains("asks") || !c.deal["asks"].is_array()) return nullptr;
    return &c.deal["asks"];
}

void drop(Character& c, size_t i) {
    if (Json* a = asksOf(c)) {
        a->erase(a->begin() + static_cast<std::ptrdiff_t>(i));
        if (a->empty()) c.deal.erase("asks");
    }
}

// A yes to a favour: the player's person does the act it asked for (its effects,
// from the catalog) now, when it has the asked thing.
bool favorYes(World& w, Character& player, Character& from, const Json& ask, std::string& why) {
    const std::string want = ask.value("want", std::string());
    const InteractionDef* d = w.content().interaction(ask.value("act", std::string()));
    if (!d) return why = "ask_no_act", false;
    if (!want.empty() && player.has(want) <= 0) return why = "ask_no_" + want, false;
    applyEffectList(w, player, d->eff, nullptr, &from, nullptr);
    // LR-322: a guest's ask: the food set out is eaten, the guest counts as served
    if (ask.value("consume", false) && !want.empty()) {
        if (--player.inventory[want] <= 0) player.inventory.erase(want);
    }
    if (ask.value("guest", false)) guestServed(w, player, from);
    return true;
}

// A yes to help: the task goes into the player's own orders, done as any order.
bool helpYes(World& w, Character& player, Character& from, const Json& ask, std::string& why) {
    const std::string task = ask.value("task", std::string());
    if (task.empty() || !w.content().task(task)) return why = "ask_no_task", false;
    player.ai.queue.push_back(QueuedTask{task, ask.value("at", from.id), 0.75, w.now(), kTicksPerDay, "asked_help",
                                         "player"});
    trace(w, from, 'S', "help.promised", {{"helper", player.id}, {"task", task}});
    return true;
}

int playerOf(const Command& cmd) {
    if (cmd.args.contains("player")) return cmd.args["player"].get<int>();
    if (cmd.source.rfind("player:", 0) == 0) return std::stoi(cmd.source.substr(7));
    return 0;
}

bool handle(World& w, Command& cmd) {
    if (cmd.type != "answer_ask") return false;
    Character* c = w.character(cmd.args.at("id").get<EntityId>());
    if (!c) throw std::runtime_error("no such character");
    const bool byPlayer = cmd.source.rfind("player:", 0) == 0 || cmd.args.contains("player");
    if (!c->controller.isPlayer() || (byPlayer && c->controller.playerId != playerOf(cmd)))
        throw std::runtime_error("not controlled by player");
    std::string why;
    if (const std::string v = cmd.args.value("variant", std::string()); !v.empty()) {
        bool won = false;
        if (!answerWith(w, *c, v, won, why, cmd.args.value("from", kNone))) cmd.result = "rejected:" + why;
        else if (!won) cmd.result = "answer_failed:" + v;
        return true;
    }
    if (!answerAsk(w, *c, cmd.args.value("accept", false), why, cmd.args.value("from", kNone)))
        cmd.result = "rejected:" + why;
    return true;
}

} // namespace

bool asksPlayer(const Character& from, const Character& to) {
    return to.controller.isPlayer() && !from.controller.isPlayer() && from.id != to.id;
}

void postAsk(World& w, Character& player, const Character& from, const std::string& kind, Json payload) {
    if (!payload.is_object()) payload = Json::object();
    payload["from"] = from.id;
    payload["kind"] = kind;
    payload["tick"] = w.now();
    if (!player.deal.is_object()) player.deal = Json::object();
    Json& asks = player.deal["asks"];
    if (!asks.is_array()) asks = Json::array();
    for (size_t i = 0; i < asks.size(); ++i)
        if (asks[i].value("from", kNone) == from.id && asks[i].value("kind", std::string()) == kind) {
            asks.erase(asks.begin() + static_cast<std::ptrdiff_t>(i));
            break;
        }
    asks.push_back(payload);
    Json t = payload;
    t["who"] = from.id;
    trace(w, player, 'S', "ask.posted", t);
}

const Json* pendingAsk(const World& w, const Character& player, EntityId from) {
    if (!player.deal.is_object() || !player.deal.contains("asks") || !player.deal["asks"].is_array()) return nullptr;
    for (const Json& a : player.deal["asks"])
        if ((from == kNone || a.value("from", kNone) == from) && live(w, a)) return &a;
    return nullptr;
}

Json* pendingAskMut(const World& w, Character& player, EntityId from) {
    Json* asks = asksOf(player);
    if (!asks) return nullptr;
    for (Json& a : *asks)
        if ((from == kNone || a.value("from", kNone) == from) && live(w, a)) return &a;
    return nullptr;
}

bool answerAsk(World& w, Character& player, bool accept, std::string& why, EntityId from) {
    Json* asks = asksOf(player);
    if (!asks) return why = "no_ask", false;
    size_t i = 0;
    for (; i < asks->size(); ++i)
        if ((from == kNone || (*asks)[i].value("from", kNone) == from) && live(w, (*asks)[i])) break;
    if (i == asks->size()) return why = "no_ask", false;
    const Json ask = (*asks)[i];
    Character* f = w.character(ask.value("from", kNone));
    const std::string kind = ask.value("kind", std::string());
    bool ok = true;
    if (kind == "trade") ok = tradeAskAnswered(w, player, *f, ask, accept, why);
    else if (kind == "order") ok = orderAskAnswered(w, player, *f, ask, accept, why);
    else if (kind == "apology") apologyAnswered(w, player, *f, accept, ask.value("chance", 0.5));
    else if (accept && kind == "favor") {
        ok = favorYes(w, player, *f, ask, why);
        // LR-323: a favour done is a give contract kept: the asker's offer is paid
        if (ok) favorContractDone(w, player, *f, ask.value("want", std::string()), 1, ask.value("offer", Json::object()));
    } else if (accept && kind == "help") {
        ok = helpYes(w, player, *f, ask, why);
        // LR-323: help promised is work for the asker's household, the offer paid when done
        if (ok) ok = helpContract(w, player, *f, ask.value("task", std::string()), ask.value("offer", Json::object()), why);
    }
    else if (kind == "apprentice" || kind == "adopt") ok = apprenticeAskAnswered(w, player, *f, ask, accept, why); // LR-319
    if (!ok) return false;   // a yes that cannot be done: the ask stays, the player may say no
    // LR-286: a pay the player asked for and got (ask_answers ask_pay) is handed over with the yes
    if (accept && ask.value("pay", 0) > 0) payCoins(*f, player, ask.value("pay", 0), w.content());
    if (!accept && kind != "apology" && kind != "order") {
        w.remember(*f, MemoryEntry{0, "was_refused", {player.id}, kNone, -0.2, 0.0, "seen", 1.0});
        if (kind != "trade") sayRefusal(w, player, *f, "consent", "ui2d.talk.ask." + kind);
    }
    const Json t = {{"who", f->id}, {"kind", kind}, {"accept", accept}};
    trace(w, player, 'S', "ask.answered", t);
    trace(w, *f, 'S', "ask.answered", {{"who", player.id}, {"kind", kind}, {"accept", accept}});
    // the index may have moved if the answer posted something: find the ask again
    if (Json* a = asksOf(player))
        for (size_t k = 0; k < a->size(); ++k)
            if ((*a)[k] == ask) {
                drop(player, k);
                break;
            }
    return true;
}

void asksTick(World& w) {
    if (w.now() % 6 != 0) return;
    for (auto& [id, c] : w.characters()) {
        Json* asks = asksOf(c);
        if (!asks) continue;
        for (size_t i = asks->size(); i-- > 0;) {
            const Json a = (*asks)[i];
            if (live(w, a)) continue;
            drop(c, i);
            asks = asksOf(c);
            if (Character* f = w.character(a.value("from", kNone)); f && f->body.alive) {
                trace(w, *f, 'S', "ask.unanswered", {{"who", c.id}, {"kind", a.value("kind", std::string())}});
                w.remember(*f, MemoryEntry{0, "was_refused", {c.id}, kNone, -0.1, 0.0, "seen", 1.0});
            }
            if (!asks) break;
        }
    }
}

void installPlayerAsks(World& w) { w.addCommandHandler(handle); }

} // namespace lr::sim

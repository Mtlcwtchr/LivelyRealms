#include "sim/ask_answers.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <set>

#include "sim/ai.hpp"
#include "sim/amends.hpp"
#include "sim/char_expr.hpp"
#include "sim/character.hpp"
#include "sim/content.hpp"
#include "sim/data_fs.hpp"
#include "sim/dialogue_say.hpp"
#include "sim/expr.hpp"
#include "sim/orders.hpp"
#include "sim/player_asks.hpp"
#include "sim/rules.hpp"
#include "sim/trade.hpp"
#include "sim/world.hpp"

namespace lr::sim {

namespace fs = std::filesystem;

namespace {

struct VariantDef {
    std::string id, act, label;
    std::vector<std::string> kinds;
    Expr reveal, success;
    double k = 0.0;
    std::vector<Effect> onFail;
    std::string revealSrc, successSrc;
};

struct AnswerRules {
    double lo = 0.03, hi = 0.95;
    std::vector<VariantDef> variants;
    std::vector<std::string> errors; // compile errors, for the validator
};

const char* const kActs[] = {"haggle", "appraise", "more_time", "ask_pay", "demand_amends"};
const char* const kKinds[] = {"trade", "order", "favor", "help", "apology"};

const AnswerRules* rulesOf(const Content& c) {
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<AnswerRules>> cache;
    if (c.dir.empty()) return nullptr;
    std::lock_guard<std::mutex> lock(mu);
    auto it = cache.find(data::cacheKey(c.dir));
    if (it != cache.end()) return it->second.get();
    std::unique_ptr<AnswerRules> r;
    const fs::path p = fs::path(c.dir) / "ask_answers.json";
    if (data::exists(p)) {
        data::InFile f(p, std::ios::binary);
        const Json j = Json::parse(f);
        r = std::make_unique<AnswerRules>();
        const Json cfg = j.value("config", Json::object());
        r->lo = cfg.value("min", r->lo);
        r->hi = cfg.value("max", r->hi);
        const Json vs = j.value("variants", Json::array());
        for (const Json& v : vs) {
            VariantDef d;
            d.id = v.value("id", std::string());
            d.act = v.value("do", std::string());
            d.label = v.value("label", std::string());
            d.k = v.value("k", 0.0);
            for (const Json& k : v.value("kinds", Json::array()))
                if (k.is_string()) d.kinds.push_back(k.get<std::string>());
            for (const Json& e : v.value("on_fail", Json::array()))
                if (e.is_string()) d.onFail.push_back(parseEffect(e.get<std::string>()));
            d.revealSrc = v.value("reveal", std::string("0"));
            d.successSrc = v.value("success", std::string("0"));
            std::string err;
            d.reveal = Expr::compile(d.revealSrc, &err);
            if (!err.empty()) r->errors.push_back("ask_answers " + d.id + ": reveal: " + err);
            err.clear();
            d.success = Expr::compile(d.successSrc, &err);
            if (!err.empty()) r->errors.push_back("ask_answers " + d.id + ": success: " + err);
            r->variants.push_back(std::move(d));
        }
    }
    const AnswerRules* out = r.get();
    cache[data::cacheKey(c.dir)] = std::move(r);
    return out;
}

const VariantDef* defOf(const AnswerRules& R, const std::string& id) {
    for (const auto& d : R.variants)
        if (d.id == id) return &d;
    return nullptr;
}

bool forKind(const VariantDef& d, const std::string& kind) {
    return std::find(d.kinds.begin(), d.kinds.end(), kind) != d.kinds.end();
}

std::string tried(const Json& ask, const std::string& id) {
    if (!ask.contains("tried") || !ask["tried"].is_object()) return "";
    return ask["tried"].value(id, std::string());
}

// The coins on each side of a trade ask: what the asker gives, what it takes.
int coinsIn(const Json& goods, const std::string& coin) { return goods.is_object() ? goods.value(coin, 0) : 0; }

// Whether the variant has anything to work on in this ask (a haggle needs coin in it, ...).
bool applies(const World& w, const VariantDef& d, const Json& ask, const Character& from) {
    const std::string kind = ask.value("kind", std::string());
    const std::string coin = coinOf(w.content());
    if (d.act == "haggle") {
        if (kind == "order") return ask.value("price", 0) > 0;
        const int g = coinsIn(ask.value("give", Json::object()), coin);
        return coinsIn(ask.value("take", Json::object()), coin) > 0 || (g > 0 && from.has(coin) > g);
    }
    if (d.act == "appraise") return kind == "trade" || !ask.value("item", std::string()).empty();
    if (d.act == "more_time") return kind == "order";
    if (d.act == "ask_pay" || d.act == "demand_amends") return from.has(coin) > 0 && !ask.contains("pay");
    return false;
}

double chanceOf(const AnswerRules& R, const VariantDef& d, const Character& player, const Character& from) {
    const CharExprCtx ctx(player, &from);
    return std::clamp(d.success.eval(ctx, 0.0), R.lo, R.hi);
}

// The hidden roll: one per ask and variant, the same however often the window asks.
bool revealed(const World& w, const VariantDef& d, const Character& player, const Character& from, const Json& ask) {
    const CharExprCtx ctx(player, &from);
    const double p = d.reveal.eval(ctx, 0.0);
    Rng r = agentRng(w.seed(), player.id, ask.value("tick", Tick{0}), "reveal:" + d.id + ":" + std::to_string(from.id));
    return r.uniform() < p;
}

int share(int n, double k) { return std::max(1, static_cast<int>(std::lround(n * k))); }

// A success. Returns true when the ask is settled by it (removed by answerAsk).
bool succeed(World& w, const VariantDef& d, Character& player, Character& from, Json& ask, std::string& why) {
    const std::string kind = ask.value("kind", std::string());
    const std::string coin = coinOf(w.content());
    if (d.act == "haggle" && kind == "order") {
        const int price = ask.value("price", 0) + share(ask.value("price", 0), d.k);
        const auto o = orderById(w, ask.value("order", 0));
        if (!o || !reviseOrder(w, o->id, price, o->due)) return why = "no_order", false;
        ask["price"] = price;
    } else if (d.act == "haggle") {
        Json& give = ask["give"];
        Json& take = ask["take"];
        if (!give.is_object()) give = Json::object();
        if (!take.is_object()) take = Json::object();
        if (const int t = coinsIn(take, coin); t > 0) {
            const int left = std::max(0, t - share(t, d.k));
            if (left > 0) take[coin] = left;
            else take.erase(coin);
        } else {
            const int g = coinsIn(give, coin);
            give[coin] = std::min(from.has(coin), g + share(g, d.k));
        }
    } else if (d.act == "appraise") {
        int worthGive = 0, worthTake = 0;
        if (kind == "order") {
            worthGive = askingPrice(w, player, from, ask.value("item", std::string()), ask.value("n", 1));
        } else {
            for (const auto& [it, n] : ask.value("give", Json::object()).items())
                if (n.is_number()) worthGive += it == coin ? n.get<int>() : askingPrice(w, from, player, it, n.get<int>());
            for (const auto& [it, n] : ask.value("take", Json::object()).items())
                if (n.is_number()) worthTake += it == coin ? n.get<int>() : askingPrice(w, player, from, it, n.get<int>());
        }
        ask["worth"] = {{"give", worthGive}, {"take", worthTake}};
    } else if (d.act == "more_time") {
        const auto o = orderById(w, ask.value("order", 0));
        const int days = std::max(1, static_cast<int>(std::lround(d.k)));
        if (!o || !reviseOrder(w, o->id, o->price, o->due + static_cast<Tick>(days) * kTicksPerDay))
            return why = "no_order", false;
        ask["due_days"] = ask.value("due_days", 0) + days;
    } else if (d.act == "ask_pay") {
        ask["pay"] = std::min(from.has(coin), std::max(1, static_cast<int>(std::lround(d.k))));
    } else if (d.act == "demand_amends") {
        const int n = std::min(from.has(coin), std::max(1, static_cast<int>(std::lround(d.k))));
        payCoins(from, player, n, w.content());
        ask["pay"] = n;
        return true;
    }
    return false;
}

} // namespace

std::vector<AnswerVariant> answerVariants(const World& w, const Character& player, const Json& ask) {
    std::vector<AnswerVariant> out;
    const AnswerRules* R = rulesOf(w.content());
    const Character* from = w.character(ask.value("from", kNone));
    if (!R || !from) return out;
    const std::string kind = ask.value("kind", std::string());
    for (const auto& d : R->variants) {
        if (!forKind(d, kind)) continue;
        const std::string t = tried(ask, d.id);
        // a tried one stays in view with its outcome; an untried one must be open and useful
        if (t.empty() && (!revealed(w, d, player, *from, ask) || !applies(w, d, ask, *from))) continue;
        out.push_back(AnswerVariant{d.id, d.label, chanceOf(*R, d, player, *from), t});
    }
    return out;
}

bool answerWith(World& w, Character& player, const std::string& variant, bool& won, std::string& why, EntityId from) {
    won = false;
    const AnswerRules* R = rulesOf(w.content());
    if (!R) return why = "no_answers", false;
    const VariantDef* d = defOf(*R, variant);
    if (!d) return why = "no_variant", false;
    Json* ask = pendingAskMut(w, player, from);
    if (!ask) return why = "no_ask", false;
    Character* f = w.character(ask->value("from", kNone));
    if (!f) return why = "no_ask", false;
    if (!forKind(*d, ask->value("kind", std::string()))) return why = "no_variant", false;
    if (!tried(*ask, d->id).empty()) return why = "answer_tried", false;
    if (!revealed(w, *d, player, *f, *ask) || !applies(w, *d, *ask, *f)) return why = "no_variant", false;
    const double p = chanceOf(*R, *d, player, *f);
    Rng r = agentRng(w.seed(), player.id, w.now(), "answer:" + d->id + ":" + std::to_string(f->id));
    won = r.uniform() < p;
    const Json t = {{"who", f->id}, {"variant", d->id}, {"chance", std::round(p * 100.0) / 100.0}, {"won", won}};
    trace(w, player, 'S', "ask.variant", t);
    trace(w, *f, 'S', "ask.variant", {{"who", player.id}, {"variant", d->id}, {"won", won}});
    if (!won) {
        (*ask)["tried"][d->id] = "fail";
        applyEffectList(w, player, d->onFail, nullptr, f, nullptr);
        sayRefusal(w, *f, player, "consent", d->label);
        return true;
    }
    Json copy = *ask;
    if (!copy.contains("tried") || !copy["tried"].is_object()) copy["tried"] = Json::object();
    copy["tried"][d->id] = "ok";
    const bool settled = succeed(w, *d, player, *f, copy, why);
    if (!settled && !why.empty()) return false;
    // the ask may have moved while it was worked on: write the change back by its asker
    Json* a = pendingAskMut(w, player, f->id);
    if (!a) return true;
    *a = copy;
    if (settled && d->act == "demand_amends") {
        // the wrong is paid for: forgiven as a taken apology (the ask leaves); the pay is in hand
        a->erase("pay");
        std::string w2;
        answerAsk(w, player, true, w2, f->id);
    }
    return true;
}

void validateAskAnswers(const Content& c, ValidationReport& r) {
    const AnswerRules* R = rulesOf(c);
    if (!R) return;
    for (const auto& e : R->errors) r.errors.push_back(e);
    std::set<std::string> seen;
    for (const auto& d : R->variants) {
        const std::string where = "ask_answers " + d.id;
        if (d.id.empty() || !seen.insert(d.id).second) r.errors.push_back(where + ": empty or duplicate id");
        if (std::find(std::begin(kActs), std::end(kActs), d.act) == std::end(kActs))
            r.errors.push_back(where + ": unknown do '" + d.act + "'");
        if (d.kinds.empty()) r.errors.push_back(where + ": no kinds");
        for (const auto& k : d.kinds)
            if (std::find(std::begin(kKinds), std::end(kKinds), k) == std::end(kKinds))
                r.errors.push_back(where + ": unknown kind '" + k + "'");
        if (d.label.rfind("ui2d.", 0) != 0) r.errors.push_back(where + ": label is not a loc key");
        for (const Expr* e : {&d.reveal, &d.success})
            for (const auto& n : e->names()) {
                std::string why;
                if (!exprNameKnown(n, &why) || (!charExprNameKnown(c, n, &why) && !why.empty()))
                    r.errors.push_back(where + ": " + (why.empty() ? "unknown name '" + n + "'" : why));
            }
    }
}

} // namespace lr::sim

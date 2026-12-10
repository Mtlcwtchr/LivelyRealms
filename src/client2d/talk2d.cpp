#include "client2d/talk2d.hpp"
#include "client2d/llm2d.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "sim/apprentice.hpp"
#include "sim/impressions.hpp"
#include "sim/ask_answers.hpp"
#include "sim/ambient.hpp"
#include "sim/dialogue_say.hpp"
#include "sim/news.hpp"
#include "sim/orders.hpp"
#include "sim/player_asks.hpp"
#include "sim/social_chain.hpp"
#include "sim/talk_circle.hpp"
#include "sim/topic_marks.hpp"
#include "sim/tones.hpp"
#include "sim/trade.hpp"
#include "sim/taste.hpp"

namespace lr::client2d {

using namespace lr::sim;

namespace {

double r2(double v) { return std::round(v * 100) / 100; }

std::string text(const ViewText& t, const std::string& key, const Json& args = Json::object()) {
    return t.loc && t.loc->has(t.lang, key) ? t.loc->text(t.lang, key, args) : "";
}

std::string clockOf(Tick tick) {
    const int minutes = int((tick % kTicksPerDay) * (24 * 60) / kTicksPerDay);
    char b[16];
    std::snprintf(b, sizeof b, "%02d:%02d", minutes / 60, minutes % 60);
    return b;
}

// What the person is in the village, said short: the trade role, else the head of a household.
std::string roleText(const ViewText& t, const Character& c) {
    if (!c.occupation.empty())
        if (std::string s = text(t, "trade.role." + c.occupation); !s.empty()) return s;
    if (!c.status.role.empty())
        if (std::string s = text(t, "ui2d.role." + c.status.role); !s.empty()) return s;
    return "";
}

// The name in the page's language with the cases a window's captions need
// ("Разговор с Томасом", "Отношение Томаса к вам").
Json sideJson(const World& w, const ViewText& t, const Character& c, const Character& other) {
    const Json n = t.loc ? t.loc->personNoun(t.lang, c) : Json();
    auto form = [&](const char* k) { return n.is_object() ? n.value(k, c.name) : c.name; };
    return {{"id", c.id},          {"name", form("nom")},        {"name_ins", form("ins")}, {"name_gen", form("gen")},
            {"role", roleText(t, c)}, {"vy", addressedVy(w, other.id, c.id)}};
}

std::string goodsText(const ViewText& t, const Goods& g) {
    std::string out;
    for (const auto& [it, n] : g) out += (out.empty() ? "" : ", ") + t.name("item", it) + " ×" + std::to_string(n);
    return out;
}

} // namespace

TalkCatalog TalkCatalog::make(const Json& wheel) {
    TalkCatalog c;
    if (!wheel.is_object()) return c;
    for (const auto& sp : wheel.value("spheres", Json::array())) {
        Sphere s;
        s.id = sp.value("id", std::string());
        for (const auto& sub : sp.value("subs", Json::array())) {
            std::pair<std::string, std::vector<std::string>> sb{sub.value("id", std::string()), {}};
            for (const auto& id : sub.value("interactions", Json::array())) {
                s.acts.push_back(id.get<std::string>());
                sb.second.push_back(id.get<std::string>());
            }
            s.subs.push_back(std::move(sb));
        }
        if (!s.acts.empty()) c.spheres.push_back(std::move(s));
    }
    return c;
}

Json talkJson(World& w, const ViewText& t, ActCatalog& acts, TalkCatalog& cat, EntityId meId, EntityId targetId,
              const std::string& toneIn, const std::string& actFor) {
    Character* me = w.character(meId);
    Character* them = w.character(targetId);
    if (!me || !them || me == them || them->isAnimal() || !t.loc) return {{"ok", false}};
    Json j = {{"ok", true}, {"me", sideJson(w, t, *me, *them)}, {"them", sideJson(w, t, *them, *me)}};
    j["alive"] = them->body.alive;

    // how they feel about the player's person
    Json rel = Json::object();
    const auto ri = them->relations.find(me->id);
    for (const char* axis : {"affinity", "trust", "fear", "respect", "familiarity", "enmity"})
        rel[axis] = ri == them->relations.end() ? 0.0 : r2(ri->second.get(axis));
    j["rel"] = rel;
    j["rel_names"] = Json::object();
    for (const auto& [axis, v] : rel.items()) j["rel_names"][axis] = text(t, "hud.axis." + axis);

    // LR-266: in a talk circle of three and more: its members, and every line said in it
    const EntityId host = me->ai.circle.active() ? me->ai.circle.host : kNone;
    const auto members = host != kNone ? circleMembers(static_cast<const World&>(w), host) : std::vector<const Character*>{};
    const bool group = members.size() >= 3 && them->ai.circle.host == host;
    auto nameOf = [&](EntityId id) {
        const Character* c = w.character(id);
        return c ? sideJson(w, t, *c, *me).value("name", c->name) : std::string();
    };
    if (group) {
        const Character* H = w.character(host);
        const bool awaiting = H && H->ai.circle.awaiting == me->id;
        Json ms = Json::array();
        for (const Character* m : members) {
            if (m == me) continue;
            Json s = sideJson(w, t, *m, *me);
            const auto r = m->relations.find(me->id);
            s["affinity"] = r == m->relations.end() ? 0.0 : r2(r->second.affinity);
            const double mood = m->mood(w.now());
            s["mood"] = r2(mood);
            s["mood_word"] = text(t, mood > 0.3 ? "ui2d.talk.mood.good" : mood < -0.2 ? "ui2d.talk.mood.bad" : "ui2d.talk.mood.ok");
            s["waits"] = awaiting && H->ai.circle.lastSpeaker == m->id;
            s["player"] = m->controller.isPlayer();
            s["react_me"] = circleReaction(w, *m, *me);   // how my words go down with them
            ms.push_back(std::move(s));
        }
        Json near = Json::array();
        if (const CircleRules* CR = circleRules(w)) {
            const Vec2 mid = circleMiddle(w, host);
            std::vector<std::pair<double, const Character*>> by;
            for (const auto& [id, c] : w.characters())
                if (!c.controller.isPlayer() && !c.isAnimal() && c.body.alive && !c.ai.circle.active() &&
                    !c.ai.social.active() && dist(c.pos, mid) <= std::max(CR->joinRadiusM, w.content().config.talkRangeM))
                    by.push_back({dist(c.pos, mid), &c});
            std::sort(by.begin(), by.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            for (size_t k = 0; k < by.size() && k < 3; ++k) {
                Json n = sideJson(w, t, *by[k].second, *me);
                n["m"] = int(std::lround(by[k].first));
                n["chance"] = r2(joinChance(w, *by[k].second, host, true));
                near.push_back(std::move(n));
            }
        }
        j["circle"] = {{"host", host}, {"members", ms}, {"awaiting", awaiting}, {"near", near},
                       {"last_to", H ? H->ai.circle.lastTo : kNone}};
    }
    auto inCircle = [&](EntityId id) {
        for (const Character* m : members)
            if (m->id == id) return true;
        return false;
    };
    // the topics to bring up (built first: an underlined word of a line points at its "ask" entry)
    std::vector<MenuTopic> menu = them->body.alive ? askTopics(w, *me, *them) : std::vector<MenuTopic>{};
    for (auto& tp : dialogueTopics(w, *me, *them)) menu.push_back(std::move(tp));
    for (auto& tp : ambientTopics(w, *me, *them)) menu.push_back(std::move(tp)); // LR-259: small talk, answers to it
    // LR-260: the index of the menu's ask for a noticed topic of a line (-1: none to ask)
    auto askIndexFor = [&](const Ref& r) {
        int fallback = -1;
        for (std::size_t k = 0; k < menu.size(); ++k) {
            if (menu[k].act.rfind("ask_", 0) != 0) continue;
            for (const auto& [name, a] : menu[k].args)
                if (a == r) return int(k);
            if (fallback < 0 && ((r.kind == "char" && menu[k].act == "ask_person") ||
                                 (r.kind == "place" && menu[k].act == "ask_place") ||
                                 (r.kind != "char" && r.kind != "place" && menu[k].act == "ask_news")))
                fallback = int(k);
        }
        return fallback;
    };
    // the lines of the two, oldest first (each is in my trace once: mine as the speaker's copy, theirs as the listener's)
    std::vector<Json> lines;
    for (auto it = me->ai.trace.rbegin(); it != me->ai.trace.rend() && lines.size() < 14; ++it) {
        if (group && it->tick < me->ai.circle.joined) break;
        if (group && (it->code == "circle.join" || it->code == "circle.leave")) {
            const EntityId who = it->params.value("who", kNone);
            if (who == me->id) continue;
            lines.push_back({{"t", clockOf(it->tick)}, {"tick", it->tick}, {"sys", true},
                             {"text", text(t, it->code == "circle.join" ? "ui2d.talk.circle.came" : "ui2d.talk.circle.went",
                                           {{"who", nameOf(who)}})}});
            continue;
        }
        if (it->code != "say.line") continue;
        const EntityId sp = it->params.value("speaker", kNone), li = it->params.value("listener", kNone);
        if (group) {
            if (!inCircle(sp) || !inCircle(li)) continue;
        } else if (!((sp == me->id && li == them->id) || (sp == them->id && li == me->id))) continue;
        std::string line;
        Utterance u;
        const std::string lkey = it->params.value("key", std::string());
        // LR-316: the player's own words as said; the listener's answer the model writes (none yet: "…")
        if (it->params.contains("said") && it->params["said"].is_string()) line = it->params["said"].get<std::string>();
        else if (lkey == "llm.reply") line = text(t, "ui2d.talk.llm.reply_wait");
        else if (it->params.contains("utt") && fromJson(it->params["utt"], u))
            line = utteranceText(*t.loc, t.lang, w, u, it->params.value("key", std::string()));
        if (line.empty()) line = lineText(*t.loc, t.lang, w, it->params);
        if (line.empty()) continue;
        Json ln = {{"t", clockOf(it->tick)}, {"tick", it->tick}, {"who", sp}, {"text", line}};
        // LR-298: the line's key for the language model (llmVoiceLines strips it); LR-316: to whom
        ln["_lk"] = sim::llm::lineKey(it->tick, sp, li, lkey);
        ln["_li"] = li;
        if (lkey == "llm.free") ln["free"] = true;
        if (lkey == "llm.reply") ln["_nodraft"] = true;
        if (li == me->id && sp != me->id && !u.topics.empty()) { // LR-260: the words I notice (an automatic check)
            Json marks = topicMarksJson(markTopics(w, *me, u));
            for (auto& m : marks) {
                const std::size_t ix = std::size_t(m.value("i", 0));
                m["ask"] = ix < u.topics.size() && m.value("noticed", false) ? askIndexFor(u.topics[ix]) : -1;
                if (ix < u.topics.size() && u.topics[ix].kind == "char") m["word"] = nameOf(u.topics[ix].id); // the underlined text
            }
            ln["marks"] = marks;
        }
        if (group) { // LR-266: to whom, and how the others took it
            const bool all = it->params.value("to_all", false);
            ln["to"] = all ? kNone : li;
            ln["who_name"] = nameOf(sp);
            ln["to_name"] = all ? text(t, "ui2d.talk.circle.to_all") : li == me->id ? text(t, "ui2d.talk.circle.to_me") : nameOf(li);
            Json rs = Json::array();
            for (const auto& r : it->params.value("reacts", Json::array()))
                rs.push_back({{"who", r.value("who", kNone)}, {"kind", r.value("kind", std::string())},
                              {"text", text(t, "ui2d.talk.circle.react." + r.value("kind", std::string()),
                                            {{"who", nameOf(r.value("who", kNone))}})}});
            if (!rs.empty()) ln["reacts"] = rs;
        }
        lines.push_back(std::move(ln));
    }
    std::reverse(lines.begin(), lines.end());
    // LR-316: the player's own words stand for the ready line the sim then said for them (a topic,
    // an act the model read in the words): the next line of the player's within the hour is not shown
    {
        std::vector<Json> kept;
        Tick freeAt = -1;
        for (auto& ln : lines) {
            if (ln.value("who", kNone) == me->id && !ln.value("sys", false)) {
                if (ln.value("free", false)) freeAt = ln.value("tick", Tick(0));
                else if (freeAt >= 0) {
                    const bool same = ln.value("tick", Tick(0)) - freeAt <= kTicksPerDay / 24;
                    freeAt = -1;
                    if (same) continue;
                }
            }
            kept.push_back(std::move(ln));
        }
        lines = std::move(kept);
    }
    // LR-298: with the toggle on the model voices the other side's lines (the rules' text is the draft)
    {
        sim::llm::Broker& lb = sim::llm::broker();
        llmApplyDone(w, t, lb);
        Json arr = Json(lines);
        llmVoiceLines(w, t, lb, me->id, arr);
        lines = arr.get<std::vector<Json>>();
        if (lb.enabled()) {
            Json st = lb.status();
            st["free"] = lb.free(me->id, them->id);
            j["llm"] = st;
        }
    }
    j["lines"] = lines;
    // what they mutter aside (presentation only, not recorded)
    if (them->body.alive) {
        const SaidLine b = chooseBark(w, *them);
        if (b.ok()) j["aside"] = utteranceText(*t.loc, t.lang, w, b.utterance, b.key, b.pre, b.post);
    }

    // the topics to bring up
    Json topics = Json::array();
    int i = 0;
    // AL-111: the questions first (what's new, about yourself, a person, a place), then what to tell
    for (const auto& tp : menu) {
        topics.push_back({{"i", i++},
                          {"ask", tp.act.rfind("ask_", 0) == 0},
                          {"act", tp.act},
                          {"verb", text(t, "hud.talk.act." + tp.act)},
                          {"label", menuLabel(*t.loc, t.lang, w, *me, *them, tp)},
                          {"rumor", tp.epi.source == "rumor" || tp.epi.source == "heard" || tp.epi.hops() > 0},
                          {"sure", r2(tp.epi.confidence)}});
    }
    j["topics"] = topics;

    // tones
    const ToneRules* tr = toneRules(w.content());
    std::string tone = toneIn.empty() ? me->controller.tone : toneIn;
    Json tones = Json::array();
    if (tr) {
        if (!tr->tones.count(tone)) tone = tr->order.empty() ? "" : tr->order.front();
        for (const auto& id : tr->order) tones.push_back({{"id", id}, {"name", t.name("tone", id)}});
    } else tone.clear();
    j["tones"] = tones;
    j["tone"] = tone;

    // the acts of the wheel by sphere: can / why from the act check, the chance in this tone
    const Json all = actsJson(w, t, acts, me->id, them->id);
    std::map<std::string, const Json*> byId;
    for (const auto& a : all) byId[a.value("id", std::string())] = &a;
    const std::string ck = std::to_string(me->id) + ":" + std::to_string(them->id) + ":" + tone;
    TalkCatalog::Cached& cc = cat.cache[ck];
    if (w.now() - cc.at >= 6 || !cc.chances.is_object()) {
        cc.chances = Json::object();
        cc.at = w.now();
        if (them->body.alive)
            for (const auto& sp : cat.spheres)
                for (const auto& id : sp.acts) {
                    const InteractionDef* d = w.content().interaction(id);
                    if (!d) continue;
                    const ActChance ac = actChance(w, *me, *d, them, tone);
                    cc.chances[id] = {r2(ac.p), ac.kind};
                }
    }
    Json spheres = Json::array();
    for (const auto& sp : cat.spheres) {
        Json list = Json::array();
        // LR-247: the wheel's sections of the sphere (wheel.json subs), with the acts that are here
        Json subs = Json::array();
        for (const auto& [sid, ids] : sp.subs) {
            Json in = Json::array();
            for (const auto& id : ids)
                if (byId.count(id)) in.push_back(id);
            if (!in.empty()) subs.push_back({{"id", sid}, {"name", text(t, "hud.wheel.sub." + sid)}, {"acts", in}});
        }
        for (const auto& id : sp.acts) {
            auto it = byId.find(id);
            if (it == byId.end()) continue;
            Json a = *it->second;
            if (cc.chances.contains(id)) {
                a["chance"] = cc.chances[id][0];
                a["kind"] = cc.chances[id][1];
            }
            list.push_back(std::move(a));
        }
        if (!list.empty()) spheres.push_back({{"id", sp.id}, {"name", text(t, "hud.wheel.sphere." + sp.id)}, {"acts", list}, {"subs", subs}});
    }
    j["spheres"] = spheres;
    // LR-247: the wheel's last step: one act's chance in every tone (the sim's own roll)
    if (!actFor.empty() && tr && them->body.alive)
        if (const InteractionDef* d = w.content().interaction(actFor)) {
            Json at = Json::array();
            for (const auto& id : tr->order) {
                const ActChance ac = actChance(w, *me, *d, them, id);
                at.push_back({{"id", id}, {"name", t.name("tone", id)}, {"chance", r2(ac.p)}, {"kind", ac.kind}});
            }
            j["act_tones"] = {{"act", actFor}, {"tones", at}};
        }

    // they ask something and wait for the answer
    const SocialLink& l = me->ai.social;
    if (l.active() && l.role == "target" && l.phase == "answer" && l.partner == them->id)
        j["ask"] = {{"act", l.chain},
                    {"name", t.name("interaction", l.chain)},
                    {"tone", l.tone.empty() ? "" : t.name("tone", l.tone)},
                    {"left", std::max<Tick>(0, l.until - w.now())}};
    // LR-274: what they ask of the player's person waits for the player's answer (answer_ask)
    if (const Json* pa = pendingAsk(w, *me, them->id)) {
        auto goods = [&](const Json& g) {
            Json a = Json::array();
            if (g.is_object())
                for (const auto& [it, n] : g.items()) a.push_back({{"item", it}, {"name", t.name("item", it)}, {"n", n}});
            return a;
        };
        const std::string kind = pa->value("kind", std::string());
        const std::string okind = pa->value("order_kind", std::string());
        const bool hire = kind == "order" && okind == "work";   // LR-286
        // LR-323: a contract of another kind (teach, give, keep, silence) says what it is
        const bool other = kind == "order" && !okind.empty() && okind != "make" && okind != "work";
        Json pj = {{"kind", kind},
                   {"text", text(t, hire ? "ui2d.talk.ask.hire" : other ? "ui2d.talk.ask.contract." + okind : "ui2d.talk.ask." + kind)}};
        if (hire) pj["what"] = t.name("task", pa->value("task", std::string())) + ", " +
                               std::to_string(pa->value("price", 0)) + " " + t.name("item", "coin");
        if (kind == "trade") {
            pj["mode"] = pa->value("mode", std::string());
            pj["give"] = goods(pa->value("give", Json::object()));
            pj["take"] = goods(pa->value("take", Json::object()));
        }
        if (pa->contains("want")) pj["what"] = t.name("item", pa->value("want", std::string()));
        if (!pa->value("item", std::string()).empty())
            pj["what"] = t.name("item", pa->value("item", std::string())) + " x" + std::to_string(pa->value("n", 1)) + ", " +
                         std::to_string(pa->value("price", 0)) + " " + t.name("item", "coin");
        if (pa->contains("task") && !hire && !pa->value("task", std::string()).empty())
            pj["what"] = t.name("task", pa->value("task", std::string()));
        if (!pa->value("skill", std::string()).empty())   // LR-323: teach
            pj["what"] = t.name("knowledge", pa->value("skill", std::string())) + ", " + std::to_string(pa->value("price", 0)) +
                         " " + t.name("item", "coin");
        // LR-323: what the asker gives for it beside coin (offer of a favour or help, terms of a contract)
        auto termText = [&](const Json& x) -> std::string {
            if (!x.is_object()) return "";
            if (x.contains("coin")) return std::to_string(x.value("coin", 0)) + " " + t.name("item", "coin");
            const std::string tt = x.value("t", std::string());
            if (x.contains("item") && (tt.empty() || tt == "item"))
                return t.name("item", x.value("item", std::string())) + " x" + std::to_string(x.value("n", 1));
            if (tt == "pledge")
                return text(t, "ui2d.talk.term.pledge") + " " + t.name("item", x.value("item", std::string())) + " x" +
                       std::to_string(x.value("n", 1));
            if (tt == "oath") return text(t, "ui2d.talk.term.oath");
            const Json sv = tt == "service" ? x : x.value("service", Json());
            if (sv.is_object() && !sv.empty()) {
                const std::string sk = sv.value("kind", std::string("work"));
                std::string w2 = text(t, "ui2d.talk.term.service." + sk);
                if (!sv.value("task", std::string()).empty()) w2 += " (" + t.name("task", sv.value("task", std::string())) + ")";
                if (!sv.value("skill", std::string()).empty()) w2 += " (" + t.name("knowledge", sv.value("skill", std::string())) + ")";
                return w2;
            }
            return "";
        };
        {
            std::string offer = termText(pa->value("offer", Json()));
            for (const Json& x : pa->value("terms", Json::array()))
                if (const std::string s2 = termText(x); !s2.empty()) offer += (offer.empty() ? "" : ", ") + s2;
            if (!offer.empty()) pj["offer"] = offer;
        }
        if (const Character* ward = kind == "adopt" ? w.character(pa->value("ward", kNone)) : nullptr)   // LR-319
            pj["what"] = sideJson(w, t, *ward, *me).value("name", ward->name);
        if (const auto wi = pa->find("wish"); wi != pa->end() && wi->is_array() && !wi->empty()) {
            std::string ws; // LR-273: what the client asks of the thing
            for (const Json& x : *wi) {
                const std::string a = x.is_string() ? x.get<std::string>() : std::string();
                if (a.size() < 2) continue;
                ws += (ws.empty() ? "" : ", ") + text(t, "taste.axis." + a.substr(0, a.size() - 1) + (a.back() == '-' ? ".neg" : ".pos"));
            }
            if (!ws.empty()) pj["what"] = pj.value("what", std::string()) + " (" + ws + ")";
        }
        // LR-286: what the player's answers changed, and the answers open to the player's person
        if (pa->contains("due_days")) pj["due_days"] = pa->value("due_days", 0);
        if (pa->value("pay", 0) > 0) pj["pay"] = pa->value("pay", 0);
        if (pa->contains("worth")) pj["worth"] = (*pa)["worth"];
        Json ans = Json::array();
        for (const AnswerVariant& v : answerVariants(w, *me, *pa))
            ans.push_back({{"id", v.id}, {"text", text(t, v.label)}, {"chance", std::round(v.chance * 100.0) / 100.0},
                           {"result", v.result}});
        pj["answers"] = ans;
        j["pending"] = pj;
    }
    // LR-274: orders between the two (open ones), and what they would make to order
    {
        Json os = Json::array();
        for (const Order& o : ordersOf(w, me->id)) {
            if (o.status != "open" || (o.maker != them->id && o.client != them->id)) continue;
            os.push_back({{"id", o.id},
                          {"kind", o.kind},
                          {"what", o.kind == "loan"   ? std::to_string(o.n - o.paid) + " " + t.name("item", o.item)
                                   : !o.skill.empty() ? t.name("knowledge", o.skill)
                                   : !o.item.empty() ? t.name("item", o.item)
                                                     : t.name("task", o.task)},
                          {"acts", o.acts},   // LR-323: lessons given
                          {"n", o.n},
                          {"price", o.price},
                          {"paid", o.paid},
                          {"days_left", std::max<Tick>(0, (o.due - w.now() + kTicksPerDay - 1) / kTicksPerDay)},
                          {"mine", o.maker == me->id},
                          {"can_deliver", (o.maker == me->id && o.kind == "make" && me->has(o.item) >= o.n) ||
                                              (o.kind == "loan" && o.client == me->id && me->has(o.item) > 0)},
                          {"deliver", o.kind == "loan" ? text(t, "ui2d.talk.loan.repay") : std::string()},
                          {"wish", [&] { // LR-273: what the client asked of the thing
                               Json ws = Json::array();
                               for (const auto& x : o.wish)
                                   if (x.size() > 1)
                                       ws.push_back(text(t, "taste.axis." + x.substr(0, x.size() - 1) +
                                                                (x.back() == '-' ? ".neg" : ".pos")));
                               return ws;
                           }()}});
        }
        j["orders"] = os;
        Json can = Json::array();
        if (const TradeRole* role = roleOf(w, *them); role && !them->controller.isPlayer() && !role->sellsTags.empty()) {
            for (const auto& [id, d] : w.content().items) {
                if (can.size() >= 6) break;
                bool tagged = false;
                for (const auto& tg : d.tags)
                    tagged = tagged || std::find(role->sellsTags.begin(), role->sellsTags.end(), tg) != role->sellsTags.end();
                if (!tagged || producerOf(w, *them, id).empty()) continue;
                Order o;
                o.client = me->id;
                o.maker = them->id;
                o.item = id;
                o.via = "x";
                o.price = askingPrice(w, *them, *me, id, 1);
                o.due = w.now() + 3 * kTicksPerDay;
                can.push_back({{"item", id}, {"name", t.name("item", id)}, {"price", o.price},
                               {"chance", r2(orderChance(w, *me, *them, o))}});
            }
        }
        j["orderable"] = can;
        // LR-286: what the player's household could hire them for now (price, days, chance)
        Json hire = Json::array();
        if (!them->controller.isPlayer())
            for (const HireOffer& h : hireOffers(w, *me, *them))
                hire.push_back({{"task", h.task}, {"name", t.name("task", h.task)}, {"price", h.price}, {"days", h.days},
                                {"chance", r2(h.chance)}});
        j["hireable"] = hire;
        // LR-323: what they could teach the player's person (a teach contract): skill, price, chance
        Json teach = Json::array();
        if (!them->controller.isPlayer() && !contractSubject(w.content(), "teach").empty()) {
            std::vector<std::pair<double, std::string>> best;
            for (const auto& [sk, v] : them->skills) {
                const double mine = me->skills.count(sk) ? me->skills.at(sk) : 0.0;
                if (v > mine + 0.1) best.push_back({v - mine, sk});
            }
            std::sort(best.rbegin(), best.rend());
            for (const auto& [gap, sk] : best) {
                if (teach.size() >= 4) break;
                Order o;
                o.kind = "teach";
                o.skill = sk;
                o.client = me->id;
                o.maker = them->id;
                o.due = w.now() + static_cast<Tick>(contractDays(w.content(), "teach")) * kTicksPerDay;
                o.price = static_cast<int>(std::lround(contractWorth(w, *me, *them, o)));
                const double p = orderChance(w, *me, *them, o);
                if (p <= 0.0) continue;
                teach.push_back({{"skill", sk}, {"name", t.name("knowledge", sk)}, {"price", o.price}, {"chance", r2(p)}});
            }
        }
        j["teachable"] = teach;
        // LR-323: a loan they could give (the sum, what is given back, the days, the chance)
        Json loans = Json::array();
        if (!them->controller.isPlayer() && contractSubject(w.content(), "loan") == "loan")
            for (int amount : loanAmounts(w.content(), "loan")) {
                Order o;
                o.kind = "loan";
                o.price = amount;
                o.client = me->id;
                o.maker = them->id;
                o.due = w.now() + static_cast<Tick>(contractDays(w.content(), "loan")) * kTicksPerDay;
                const double p = orderChance(w, *me, *them, o);
                if (p <= 0.0) continue;
                const int back = loanRepayOf(w, o);
                loans.push_back({{"amount", amount}, {"repay", back}, {"days", contractDays(w.content(), "loan")}, {"chance", r2(p)},
                                 {"text", text(t, "ui2d.talk.loan.ask") + ": " + std::to_string(amount) + " -> " + std::to_string(back) +
                                              " " + t.name("item", "coin")}});
            }
        j["loanable"] = loans;
    }
    // LR-319: apprenticeship and taking into the house, each with the chance they agree
    {
        Json bs = Json::array();
        for (Json b : bondOffers(w, *me, *them)) {
            b["text"] = text(t, b.value("text", std::string()));
            bs.push_back(std::move(b));
        }
        j["bonds"] = bs;
    }
    // LR-157: a talk they opened and the player took up: the player leads it from here
    j["led"] = ledTalkWith(*me) == them->id;
    j["trade"] = tradeRules(w.content()) != nullptr;
    return j;
}

std::string offerMode(const Content& C, const Goods& give, const Goods& take) {
    auto money = [&](const std::string& it) {
        auto d = C.items.find(it);
        return d != C.items.end() && std::find(d->second.tags.begin(), d->second.tags.end(), "money") != d->second.tags.end();
    };
    bool giveCoin = !give.empty(), takeCoin = !take.empty();
    for (const auto& [it, n] : give) giveCoin = giveCoin && money(it);
    for (const auto& [it, n] : take) takeCoin = takeCoin && money(it);
    if (take.empty()) return "gift";
    if (giveCoin) return "buy";
    if (takeCoin) return "sell";
    return "barter";
}

Json tradeJson(const World& w, const ViewText& t, EntityId meId, EntityId targetId, const Json& giveJ, const Json& takeJ) {
    const Character* me = w.character(meId);
    const Character* them = w.character(targetId);
    if (!me || !them || me == them || them->isAnimal() || !t.loc || !tradeRules(w.content())) return {{"ok", false}};
    const Content& C = w.content();
    Json j = {{"ok", true}, {"me", sideJson(w, t, *me, *them)}, {"them", sideJson(w, t, *them, *me)}};
    j["role"] = them->occupation.empty() ? "" : text(t, "trade.role." + them->occupation);
    auto money = [&](const std::string& it) {
        auto d = C.items.find(it);
        return d != C.items.end() && std::find(d->second.tags.begin(), d->second.tags.end(), "money") != d->second.tags.end();
    };
    int coin = 0, theirCoin = 0;
    // each thing as the other side weighs it: the personal price (their worth of one) and their taste
    auto goods = [&](const Character& holder, int& coins) {
        Json out = Json::array();
        for (const auto& [it, n] : holder.inventory) {
            const int k = spare(holder, it);
            if (k <= 0) continue;
            if (money(it)) coins += k;
            const double tv = itemTaste(w, *them, it);
            out.push_back({{"item", it},
                           {"name", t.name("item", it)},
                           {"n", k},
                           {"worth", r2(worthTo(w, *them, it, holder))},
                           {"taste", tv > 0.2 ? 1 : (tv < -0.2 ? -1 : 0)},
                           {"money", money(it)}});
        }
        return out;
    };
    j["mine"] = goods(*me, coin);
    j["theirs"] = goods(*them, theirCoin);
    j["coin"] = coin;
    j["their_coin"] = theirCoin;
    Json likes = Json::array(), dislikes = Json::array();
    // LR-273: the strongest taste axes first (taste.axis.<id>.pos / .neg), then the old
    // categories for what no axis covers (tools, toys, faith...)
    const TasteRules* TR = tasteRules(C);
    for (const auto& [ax, v] : knownTaste(w, *me, *them, 4)) { // T3: only what `me` has learned (kin: all)
        const std::string n = text(t, "taste.axis." + ax + (v > 0 ? ".pos" : ".neg"));
        if (!n.empty()) (v > 0 ? likes : dislikes).push_back(n);
    }
    for (const auto& [cat, v] : tasteOf(w, *them)) {
        if (TR && std::find(TR->legacyCategories.begin(), TR->legacyCategories.end(), cat) == TR->legacyCategories.end())
            continue;
        const std::string n = text(t, "trade.cat." + cat);
        if (n.empty()) continue;
        if (v > 0.2) likes.push_back(n);
        else if (v < -0.2) dislikes.push_back(n);
    }
    j["likes"] = likes;
    j["dislikes"] = dislikes;

    Offer o;
    o.give = goodsFrom(C, giveJ.is_object() ? giveJ : Json::object());
    o.take = goodsFrom(C, takeJ.is_object() ? takeJ : Json::object());
    o.mode = offerMode(C, o.give, o.take);
    j["mode"] = o.mode;
    j["mode_name"] = text(t, "hud.trade.mode." + o.mode);
    j["give"] = goodsJson(o.give);
    j["take"] = goodsJson(o.take);
    if (!o.give.empty() || !o.take.empty()) {
        const DealEval e = weighDeal(w, *me, *them, o);
        j["verdict"] = e.verdict;
        j["reason"] = e.reason.empty() ? "" : text(t, "reason.trade_" + e.reason);
        j["gain"] = r2(e.gain);
        j["loss"] = r2(e.loss);
        j["keep"] = r2(e.keep);
        j["ratio"] = r2(e.ratio);
        if (e.verdict == "counter")
            j["their_counter"] = {{"give", goodsJson(e.counter.give)},
                                  {"take", goodsJson(e.counter.take)},
                                  {"text", text(t, "hud.trade.counter_offer",
                                                {{"give", goodsText(t, e.counter.give)}, {"take", goodsText(t, e.counter.take)}})}};
    }
    if (const Json* pc = pendingCounter(w, *them, me->id)) {
        const Goods g = goodsFrom(C, pc->value("give", Json::object())), tk = goodsFrom(C, pc->value("take", Json::object()));
        j["counter"] = {{"give", goodsJson(g)},
                        {"take", goodsJson(tk)},
                        {"text", text(t, "hud.trade.counter_offer", {{"give", goodsText(t, g)}, {"take", goodsText(t, tk)}})}};
    }
    Json last = Json::array();
    for (auto it = me->ai.trace.rbegin(); it != me->ai.trace.rend() && last.size() < 4; ++it)
        if (it->code.rfind("trade.", 0) == 0 && it->code != "trade.weigh")
            last.insert(last.begin(), traceText(*t.loc, t.lang, w, *me, *it));
    j["last"] = last;
    return j;
}

std::string sayTopic(World& w, EntityId meId, EntityId targetId, int index, bool toAll) {
    Character* me = w.character(meId);
    Character* them = w.character(targetId);
    if (!me || !them || me == them) return "no_person";
    // the same list as talkJson's topics: the questions, then dialogueTopics
    std::vector<MenuTopic> topics = them->body.alive ? askTopics(w, *me, *them) : std::vector<MenuTopic>{};
    for (auto& tp : dialogueTopics(w, *me, *them)) topics.push_back(std::move(tp));
    for (auto& tp : ambientTopics(w, *me, *them)) topics.push_back(std::move(tp)); // LR-259
    if (index < 0 || index >= int(topics.size())) return "no_topic";
    // LR-128: a topic is said within earshot, not across the village
    if (dist(me->pos, them->pos) > w.content().config.talkRangeM) return "out_of_range";
    const MenuTopic& tp = topics[std::size_t(index)];
    if (ledTalkWith(*me) == them->id) keepLedTalk(w, *me); // LR-157: the talk goes on
    acquaintByTalk(w, *me, *them);   // LR-321: talked with face to face: known to each other ("Inspect")
    if (isAmbientTopic(tp.act)) { // LR-259: small talk on the world around, and answers to theirs
        sayAmbientTopic(w, *me, *them, tp);
        return "";
    }
    if (tp.act.rfind("ask_", 0) == 0) { // AL-111: they answer from what they know
        askAndAnswer(w, *me, *them, tp);
    } else {
        std::optional<Prop> content;
        if (!tp.prop.pred.empty()) content = tp.prop;
        say(w, *me, *them, tp.act, content, tp.epi, "", "", tp.args);
    }
    // LR-266: said in a talk circle (or one begins): all of it hears, the one spoken to answers
    if (!them->isAnimal() && them->body.alive) circleAfterPlayerLine(w, *me, *them, toAll);
    return "";
}

} // namespace lr::client2d

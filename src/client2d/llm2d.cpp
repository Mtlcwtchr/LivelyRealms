// LR-298: the talk window's side of the language model (see llm2d.hpp).
#include "client2d/llm2d.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "client2d/talk2d.hpp"
#include "sim/ai.hpp"
#include "sim/character.hpp"
#include "sim/content.hpp"
#include "sim/impressions.hpp"
#include "sim/loc.hpp"

namespace lr::client2d {

using namespace lr::sim;

namespace {

double r2(double v) { return std::round(v * 100) / 100; }

std::string nameText(const ViewText& t, const Character& c) {
    if (!t.loc) return c.name;
    const Json n = t.loc->personNoun(t.lang, c);
    if (n.is_object() && n.contains("nom") && n["nom"].is_string()) return n["nom"].get<std::string>();
    if (n.is_string()) return n.get<std::string>();
    return c.name;
}

// "kind.id.name" when the loc has it, else "" (an id is no use to the model)
std::string named(const ViewText& t, const std::string& kind, const std::string& id) {
    if (id.empty()) return {};
    const std::string s = t.name(kind, id);
    return s == id ? std::string() : s;
}

// LR-313: `knower` sees `c` only as far as they know them (sim/impressions.hpp): believed traits,
// known skills and stats in words, nothing of the other's needs; nullptr = the person themself.
// the model reads levels in plain words (impressionLevel bands)
const char* const kLevelWords[] = {"very poor", "poor", "average", "good", "excellent"};

Json personCard(const World& w, const ViewText& t, const Character& c, const Character* knower = nullptr) {
    const bool outside = knower && knower->id != c.id && !knowsWhole(*knower, c);
    Json j = {{"name", nameText(t, c)}, {"sex", c.body.sex == 'm' ? "male" : "female"},
              {"age", c.body.ageDays / kDaysPerYear}};
    if (const std::string k = named(t, "species", c.race.empty() ? std::string("human") : c.race); !k.empty()) j["kind"] = k;
    if (const std::string s = named(t, "culture", c.culture); !s.empty()) j["culture"] = s;
    if (const std::string s = named(t, "faith", c.faith); !s.empty()) j["faith"] = s;
    if (!c.occupation.empty()) j["occupation"] = c.occupation;
    if (c.status.role != "member") j["role"] = c.status.role;
    Json tr = Json::array();
    if (!outside) {
        for (const auto& id : c.traits)
            if (const std::string s = named(t, "trait", id); !s.empty()) tr.push_back(s);
    } else {
        const ImpressionRules& IR = impressionRules(w.content());
        auto word = [&](double v) { return std::string(kLevelWords[std::clamp(impressionLevel(IR, v), 0, 4)]); };
        auto about = [&](Json e, const Belief& b) {
            if (!b.exact && b.conf < IR.sureConf) e["sure"] = false;
            if (b.src == 'h')
                if (const Character* by = w.character(b.by)) e["heard_from"] = nameText(t, *by);
            return e;
        };
        for (const auto& [id, b] : believedTraits(w.content(), *knower, c))
            if (const std::string s = named(t, "trait", id); !s.empty()) tr.push_back(about({{"trait", s}}, b));
        Json sk = Json::array(), bd = Json::array();
        for (const auto& [id, b] : believedOf(w.content(), *knower, c, "skill."))
            if (const std::string s = named(t, "knowledge", id); !s.empty()) sk.push_back(about({{"skill", s}, {"level", word(b.v)}}, b));
        for (const auto& [id, b] : believedOf(w.content(), *knower, c, "attr."))
            if (const std::string s = named(t, "attr", id); !s.empty()) bd.push_back(about({{"stat", s}, {"level", word(b.v)}}, b));
        if (!sk.empty()) j["known_skills"] = sk;
        if (!bd.empty()) j["known_build"] = bd;
    }
    if (!tr.empty()) j["traits"] = tr;
    const double mood = c.mood(w.now());
    j["mood"] = mood > 0.3 ? "good" : mood < -0.2 ? "bad" : "calm";
    Json needs = Json::array();
    if (!outside)
        for (const auto& [id, v] : c.needs)
        if (v < 0.3)
            if (const std::string s = named(t, "need", id); !s.empty()) needs.push_back(s);
    if (!needs.empty()) j["lacks"] = needs;
    if (!c.body.alive) j["dead"] = true;
    return j;
}

// The speaker's memories worth telling the model: about the listener first, then the
// strongest of the last season; the text by the loc (memory.moment.<type>), never raw ids.
Json memoriesOf(const World& w, const ViewText& t, const llm::Rules& R, const Character& sp, const Character& li) {
    struct Pick {
        const MemoryEntry* m;
        double score;
    };
    std::vector<Pick> picks;
    const Tick now = w.now();
    for (const auto& m : sp.memory) {
        const bool about = std::find(m.who.begin(), m.who.end(), li.id) != m.who.end();
        const double ageDays = double(now - m.tick) / double(kTicksPerDay);
        if (!about && ageDays > 28) continue;
        const double score = (about ? 2.0 : 0.0) + m.salience + std::abs(m.valence) - ageDays / 56.0;
        picks.push_back({&m, score});
    }
    std::sort(picks.begin(), picks.end(), [](const Pick& a, const Pick& b) { return a.score > b.score; });
    Json out = Json::array();
    for (const auto& p : picks) {
        if (int(out.size()) >= R.memories) break;
        const MemoryEntry& m = *p.m;
        std::string what;
        if (m.type.rfind("llm.", 0) == 0) {
            // what the model itself chose to remember last time
            what = m.prop.is_object() ? m.prop.value("note", std::string()) : std::string();
            if (what.empty()) what = m.type.substr(4);
        } else if (t.loc) {
            const std::string key = "memory.moment." + m.type;
            if (t.loc->has(t.lang, key)) what = t.loc->text(t.lang, key, {{"self", t.loc->personNoun(t.lang, sp)}});
        }
        if (what.empty()) continue;
        Json e = {{"what", what}, {"days_ago", int((now - m.tick) / kTicksPerDay)},
                  {"feeling", m.valence > 0.2 ? "good" : m.valence < -0.2 ? "bad" : "mixed"}};
        if (std::find(m.who.begin(), m.who.end(), li.id) != m.who.end()) e["about_listener"] = true;
        if (m.source == "heard" || m.source == "rumor") e["heard"] = true;
        out.push_back(std::move(e));
    }
    return out;
}

std::string fill(std::string s, const std::map<std::string, std::string>& args) {
    for (const auto& [k, v] : args)
        for (size_t p = s.find("{" + k + "}"); p != std::string::npos; p = s.find("{" + k + "}", p + v.size()))
            s.replace(p, k.size() + 2, v);
    return s;
}

std::string langName(const llm::Rules& R, const std::string& lang) {
    const auto it = R.langNames.find(lang);
    return it == R.langNames.end() ? lang : it->second;
}

} // namespace

llm::ProviderConfig llmConfig(const llm::Rules& R, const Json& S, bool* enabled) {
    const std::string kind = S.is_object() ? S.value("llm_provider", std::string("local")) : std::string("local");
    llm::ProviderConfig p;
    if (const auto it = R.providers.find(kind); it != R.providers.end()) p = it->second;
    p.kind = kind;
    if (S.is_object()) {
        if (const std::string u = S.value("llm_url", std::string()); !u.empty()) p.baseUrl = u;
        if (const std::string m = S.value("llm_model", std::string()); !m.empty()) p.model = m;
        p.apiKey = S.value("llm_key", std::string());
    }
    if (const char* k = std::getenv("LR_LLM_API_KEY"); k && *k) p.apiKey = k;
    if (enabled) *enabled = S.is_object() && S.value("llm_dialogue", false);
    return p;
}

Json llmContext(const World& w, const ViewText& t, const llm::Rules& R, const Character& sp, const Character& li,
                const std::vector<TalkLine>& talk, const std::string& draft, const std::vector<EntityId>& present) {
    Json j = {{"lang", t.lang}, {"speaker", personCard(w, t, sp)}, {"listener", personCard(w, t, li, &sp)}};
    Json rel = Json::object();
    const auto ri = sp.relations.find(li.id);
    for (const char* axis : {"affinity", "trust", "respect", "fear", "familiarity", "enmity", "attraction"})
        rel[axis] = ri == sp.relations.end() ? 0.0 : r2(ri->second.get(axis));
    j["relation"] = rel;
    j["memories"] = memoriesOf(w, t, R, sp, li);
    Json tk = Json::array();
    const size_t from = talk.size() > size_t(std::max(0, R.lines)) ? talk.size() - size_t(R.lines) : 0;
    auto whoOf = [&](EntityId id) -> std::string {
        if (id == sp.id) return "speaker";
        if (id == li.id) return "listener";
        const Character* c = w.character(id);
        return c ? nameText(t, *c) : std::string("someone");
    };
    for (size_t i = from; i < talk.size(); ++i) tk.push_back({{"who", whoOf(talk[i].who)}, {"text", talk[i].text}});
    j["talk"] = tk;
    if (!draft.empty()) j["draft"] = draft;
    // LR-316: the others of the talk circle hear every word (never "while we are alone")
    Json others = Json::array();
    for (const EntityId id : present)
        if (id != sp.id && id != li.id)
            if (const Character* c = w.character(id)) others.push_back(nameText(t, *c));
    if (!others.empty()) j["others_present"] = others;
    Json allowed = Json::object();
    for (const auto& ir : R.intents) {
        if (ir.id == "want") allowed["want"] = ir.acts;
        else if (ir.id == "feel") allowed["feel"] = ir.axes;
        else if (ir.id == "remember") allowed["remember"] = ir.kinds;
        else allowed[ir.id] = true;
    }
    j["allowed"] = allowed;
    return j;
}

std::vector<llm::Message> llmMessages(const llm::Rules& R, const std::string& lang, const Json& ctx, bool freeSpeech) {
    const std::map<std::string, std::string> args = {
        {"lang", langName(R, lang)},
        {"speaker", ctx.value("speaker", Json::object()).value("name", std::string())},
        {"listener", ctx.value("listener", Json::object()).value("name", std::string())}};
    std::string sys;
    for (const auto& l : freeSpeech ? R.systemFree : R.system) sys += fill(l, args) + "\n";
    return {{"system", sys}, {"user", ctx.dump()}};
}

void llmVoiceLines(World& w, const ViewText& t, llm::Broker& b, EntityId me, Json& lines) {
    const bool on = b.enabled();
    const Character* mc = w.character(me);
    const llm::Rules& R = llm::rules(w.content());
    std::vector<TalkLine> talk;
    int newest = -1;
    for (int i = 0; i < int(lines.size()); ++i) {
        Json& ln = lines[size_t(i)];
        if (!ln.contains("_lk")) continue;
        const EntityId who = ln.value("who", kNone);
        if (on && who != me) {
            const std::string key = ln["_lk"].get<std::string>();
            if (const auto v = b.line(key); v && !v->empty()) {
                ln["text"] = *v;
                ln["llm"] = true;
            } else if (!v) newest = i;
        }
        talk.push_back({who, ln.value("text", std::string())});
    }
    if (on && mc && newest >= 0) {
        Json& ln = lines[size_t(newest)];
        const std::string key = ln["_lk"].get<std::string>();
        const EntityId who = ln.value("who", kNone);
        const Character* sp = w.character(who);
        // LR-316: the line's own listener (in a circle one of the others), the rest of it present
        const Character* li = w.character(ln.value("_li", me));
        if (!li || li == sp) li = mc;
        std::vector<EntityId> present{me};
        for (const auto& l : lines) {
            const EntityId a = l.value("who", kNone), c = l.value("_li", kNone);
            for (const EntityId id : {a, c})
                if (id != kNone && std::find(present.begin(), present.end(), id) == present.end()) present.push_back(id);
        }
        if (sp && !b.asked(key)) {
            // the talk up to the line, the line itself is the draft
            std::vector<TalkLine> before;
            for (int i = 0; i < newest; ++i)
                if (lines[size_t(i)].contains("_lk")) before.push_back({lines[size_t(i)].value("who", kNone), lines[size_t(i)].value("text", std::string())});
            llm::Job job;
            job.kind = "line";
            job.key = key;
            job.speaker = sp->id;
            job.listener = li->id;
            job.tick = ln.value("tick", Tick(0));
            job.cfg = b.config();
            const std::string draft = ln.value("_nodraft", false) ? std::string() : ln.value("text", std::string());
            const Json ctx = llmContext(w, t, R, *sp, *li, before, draft, present);
            job.req = llm::buildRequest(job.cfg, llmMessages(R, t.lang, ctx));
            job.meta = {{"draft", ln.value("text", std::string())}};
            b.submit(std::move(job), R.pendingMax);
        }
        if (!b.line(key)) ln["llm_wait"] = true;
    }
    for (auto& ln : lines) {
        ln.erase("_lk");
        ln.erase("_li");
        ln.erase("_nodraft");
    }
}

int llmApplyDone(World& w, const ViewText& t, llm::Broker& b) {
    const llm::Rules& R = llm::rules(w.content());
    int n = 0;
    for (const auto& d : b.takeDone()) {
        std::string text, err;
        const bool ok = llm::parseResponse(d.job.cfg, d.resp, text, err);
        llm::Turn turn;
        const bool parsed = ok && llm::parseTurn(text, turn);
        Character* sp = w.character(d.job.speaker);
        Character* li = w.character(d.job.listener);
        if (d.job.kind == "free") {
            Json st = b.free(d.job.speaker, d.job.listener);
            if (!st.is_object()) st = Json::object();
            if (!parsed || !sp || !li) {
                st["status"] = "fail";
                st["error"] = err.empty() ? std::string("unparsed") : err;
                b.setFree(d.job.speaker, d.job.listener, st);
                ++n;
                continue;
            }
            // the pick must be one of the options the window offered
            const Json& opt = d.job.meta.value("options", Json::object());
            std::string result = "none";
            if (!turn.pickTopic.empty()) {
                int idx = -1;
                try {
                    idx = std::stoi(turn.pickTopic);
                } catch (...) {
                }
                bool offered = false;
                for (const auto& tp : opt.value("topics", Json::array())) offered |= tp.value("i", -2) == idx;
                if (offered) {
                    const std::string why = sayTopic(w, sp->id, li->id, idx);
                    result = why.empty() ? "topic" : "rejected:" + why;
                }
            } else if (!turn.pickOffer.empty()) {
                // LR-329: an offer of the talk, the same command its button sends (the sim's own checks)
                int k = -1;
                try {
                    k = std::stoi(turn.pickOffer);
                } catch (...) {
                }
                for (const auto& x : opt.value("offers", Json::array()))
                    if (x.value("k", -2) == k) {
                        Command c;
                        c.source = "player:" + std::to_string(t.player);
                        c.type = x.value("cmd", std::string());
                        c.args = x.value("args", Json::object());
                        c.args["id"] = sp->id;
                        const Command r = w.applyNow(c);
                        result = r.result.empty() || r.result == "ok" || r.result.rfind("ok:", 0) == 0 ? "offer" : r.result;
                        st["offer"] = turn.pickOffer;
                    }
            } else if (!turn.pickAct.empty()) {
                bool offered = false;
                for (const auto& a : opt.value("acts", Json::array())) offered |= a.value("act", std::string()) == turn.pickAct;
                std::string tone = turn.pickTone;
                bool toneOk = tone.empty();
                for (const auto& tn : opt.value("tones", Json::array())) toneOk |= tn.is_string() && tn.get<std::string>() == tone;
                if (offered && toneOk) {
                    Command c;
                    c.source = "player:" + std::to_string(t.player);
                    c.type = "perform";
                    c.args = {{"id", sp->id}, {"interaction", turn.pickAct}, {"target", li->id}, {"player", t.player}};
                    if (!tone.empty()) c.args["tone"] = tone;
                    const Command r = w.applyNow(c);
                    result = r.result.empty() || r.result == "ok" ? "act" : r.result;
                }
            }
            // LR-316: words that carry none of the options are answered by the listener themself:
            // a line of theirs the model writes with no draft (talk2d: key llm.reply)
            if (result == "none" && li->body.alive && !li->isAnimal()) {
                const Json params = {{"speaker", li->id}, {"listener", sp->id}, {"key", "llm.reply"}, {"act", "reply"}};
                trace(w, *li, 'S', "say.line", params);
                trace(w, *sp, 'S', "say.line", params);
            }
            st["status"] = "ok";
            st["line"] = st.value("words", std::string());   // the player's words stay theirs
            st["result"] = result;
            if (!turn.pickTopic.empty()) st["topic"] = turn.pickTopic;
            if (!turn.pickAct.empty()) st["act"] = turn.pickAct;
            st["tick"] = w.now();
            b.setFree(d.job.speaker, d.job.listener, st);
            ++n;
            continue;
        }
        if (!parsed) {
            b.setLine(d.job.key, "");   // the draft stays
            ++n;
            continue;
        }
        const std::string line = llm::cleanLine(turn.line, R.maxLineChars);
        b.setLine(d.job.key, line);
        if (sp && li && sp->body.alive) {
            std::vector<std::string> why;
            const auto ok2 = llm::validate(R, w.content(), turn.intents, &why);
            if (llm::applyIntents(w, *sp, *li, R, ok2)) {
                Command c;
                c.source = "llm";
                c.type = "end_talk";
                c.args = {{"id", li->id}};
                w.applyNow(c);
            }
        }
        ++n;
    }
    return n;
}

namespace {
// LR-329: an act the words may do, as the button would: only one that can be done now; a
// parametric one (give, ask for food...) as its choices that can, each its own act
void addFreeAct(Json& o, const Json& a) {
    const std::string id = a.value("id", std::string());
    if (id.empty() || id.rfind("transport.", 0) == 0) return;
    for (const auto& x : o["acts"])
        if (x.value("act", std::string()) == id) return;
    if (a.contains("choices") && a["choices"].is_array() && !a["choices"].empty()) {
        for (const auto& ch : a["choices"])
            if (ch.value("can", false))
                addFreeAct(o, {{"id", ch.value("id", std::string())},
                               {"name", a.value("name", std::string()) + ": " + ch.value("name", std::string())}, {"can", true}});
        return;
    }
    if (a.value("can", true)) o["acts"].push_back({{"act", id}, {"name", a.value("name", std::string())}});
}
} // namespace

Json freeOptions(const Json& talk) {
    Json o = {{"topics", Json::array()}, {"acts", Json::array()}, {"tones", Json::array()}, {"talk", Json::array()}};
    if (!talk.is_object()) return o;
    for (const auto& tp : talk.value("topics", Json::array()))
        o["topics"].push_back({{"i", tp.value("i", -1)}, {"label", tp.value("label", std::string())}, {"act", tp.value("act", std::string())}});
    for (const auto& sp : talk.value("spheres", Json::array()))
        for (const auto& a : sp.value("acts", Json::array())) addFreeAct(o, a);
    for (const auto& tn : talk.value("tones", Json::array()))
        if (tn.is_object()) o["tones"].push_back(tn.value("id", std::string()));
    // LR-329: the talk's offers the buttons make (each a command with its args): hand over an
    // order, order a thing, hire for work, apprenticeship and taking in (with the chance they agree)
    Json offers = Json::array();
    const long long themId = talk.value("them", Json::object()).value("id", (long long)kNone);
    const long long meId = talk.value("me", Json::object()).value("id", (long long)kNone);
    auto offer = [&](const std::string& text, const std::string& cmd, const Json& args, double chance) {
        Json x = {{"k", int(offers.size())}, {"text", text}, {"cmd", cmd}, {"args", args}};
        if (chance >= 0) x["chance"] = chance;
        offers.push_back(std::move(x));
    };
    for (const auto& od : talk.value("orders", Json::array()))
        if (od.value("can_deliver", false))
            offer("hand over the order: " + od.value("what", std::string()), "order_deliver", {{"id", meId}, {"order", od.value("id", 0LL)}}, -1);
    for (const auto& od : talk.value("orderable", Json::array()))
        offer("order to be made: " + od.value("name", std::string()) + ", price " + std::to_string(od.value("price", 0)), "order_place",
              {{"id", meId}, {"maker", themId}, {"item", od.value("item", std::string())}}, od.value("chance", 0.0));
    for (const auto& od : talk.value("hireable", Json::array()))
        offer("hire for work: " + od.value("name", std::string()) + ", price " + std::to_string(od.value("price", 0)) + ", days " +
                  std::to_string(od.value("days", 0)),
              "order_place",
              {{"id", meId}, {"maker", themId}, {"kind", "work"}, {"task", od.value("task", std::string())}, {"price", od.value("price", 0)},
               {"days", od.value("days", 0)}},
              od.value("chance", 0.0));
    for (const auto& ld : talk.value("loanable", Json::array()))   // LR-323: a loan at interest
        offer("ask a loan of " + std::to_string(ld.value("amount", 0)) + ", give back " + std::to_string(ld.value("repay", 0)) +
                  " in " + std::to_string(ld.value("days", 0)) + " days",
              "order_place", {{"id", meId}, {"maker", themId}, {"kind", "loan"}, {"price", ld.value("amount", 0)}}, ld.value("chance", 0.0));
    for (const auto& td : talk.value("teachable", Json::array()))   // LR-323: a teach contract for a fee
        offer("ask to be taught: " + td.value("name", std::string()) + ", price " + std::to_string(td.value("price", 0)), "order_place",
              {{"id", meId}, {"maker", themId}, {"kind", "teach"}, {"skill", td.value("skill", std::string())}, {"price", td.value("price", 0)}},
              td.value("chance", 0.0));
    for (const auto& bd : talk.value("bonds", Json::array()))
        offer(bd.value("text", std::string()), bd.value("cmd", std::string()), bd.value("args", Json::object()), bd.value("chance", 0.0));
    o["offers"] = offers;
    const long long me = talk.value("me", Json::object()).value("id", (long long)kNone);
    const std::string them = talk.value("them", Json::object()).value("name", std::string());
    const Json& ls = talk.value("lines", Json::array());
    for (size_t i = ls.size() > 8 ? ls.size() - 8 : 0; i < ls.size(); ++i) {
        const Json& l = ls[i];
        if (l.value("sys", false)) continue;
        const bool mine = l.value("who", (long long)kNone) == me;
        o["talk"].push_back({{"who", mine ? std::string("player") : l.value("who_name", them)}, {"text", l.value("text", std::string())}});
    }
    return o;
}

Json freeOptionsFor(World& w, const ViewText& t, ActCatalog& acts, TalkCatalog& cat, EntityId me, EntityId target) {
    Json o = freeOptions(talkJson(w, t, acts, cat, me, target, "", ""));
    // LR-329: the acts beyond the wheel (free_speech.extra_acts), checked as the button checks them
    const llm::Rules& R = llm::rules(w.content());
    if (!R.freeActs.empty()) {
        ActCatalog more;
        more.personActs = R.freeActs;
        for (const auto& a : actsJson(w, t, more, me, target)) addFreeAct(o, a);
    }
    return o;
}

std::string llmSayFree(World& w, const ViewText& t, llm::Broker& b, EntityId me, EntityId target, const std::string& words,
                       const Json& optionsIn) {
    if (!b.enabled()) return "off";
    Character* mc = w.character(me);
    Character* tc = w.character(target);
    if (!mc || !tc || mc == tc) return "no_target";
    const std::string said = llm::cleanLine(words, 400);
    if (said.empty()) return "empty";
    const llm::Rules& R = llm::rules(w.content());
    Json options = optionsIn.is_object() ? optionsIn : Json::object();
    const Json talk = options.value("talk", Json::array());
    options.erase("talk");
    Json shown = options;   // LR-329: the model sees an offer's words and chance, not its command
    for (auto& x : shown["offers"]) {
        x.erase("cmd");
        x.erase("args");
    }
    if (shown.contains("offers") && shown["offers"].empty()) shown.erase("offers");
    Json ctx = llmContext(w, t, R, *mc, *tc, {}, "");
    ctx.erase("allowed");   // the player's person wishes nothing on their own
    ctx.erase("memories");
    ctx["talk"] = talk;
    ctx["words"] = said;
    ctx["options"] = shown;
    llm::Job job;
    job.kind = "free";
    job.key = "free:" + std::to_string(me) + ":" + std::to_string(target) + ":" + std::to_string(w.now()) + ":" + said;
    job.speaker = me;
    job.listener = target;
    job.tick = w.now();
    job.cfg = b.config();
    job.req = llm::buildRequest(job.cfg, llmMessages(R, t.lang, ctx, true));
    job.meta = {{"options", options}};
    if (!b.submit(std::move(job), R.pendingMax)) return "busy";
    // LR-316: the words are said as they are, now (the talk shows them; no ready line in their place)
    const Json params = {{"speaker", me}, {"listener", target}, {"key", "llm.free"}, {"act", "free"}, {"said", said}};
    trace(w, *mc, 'S', "say.line", params);
    trace(w, *tc, 'S', "say.line", params);
    b.setFree(me, target, {{"status", "wait"}, {"words", said}, {"tick", w.now()}});
    return {};
}

} // namespace lr::client2d

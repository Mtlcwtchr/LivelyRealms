// Saying a line in the sim (AL-53, AL-36). See dialogue_say.hpp.

#include "sim/dialogue_say.hpp"
#include "sim/reactions.hpp"

#include <algorithm>
#include <cmath>

#include "sim/ai.hpp"
#include "sim/dialogue_corpus.hpp"
#include "sim/dialogue_memory.hpp"
#include "sim/dialogue_rules.hpp"
#include "sim/loc.hpp"
#include "sim/loc_gen.hpp"
#include "sim/memory_talk.hpp"
#include "sim/ambient.hpp"
#include "sim/lore.hpp"
#include "sim/news.hpp"
#include "sim/world.hpp"

namespace lr::sim {

void installDialogueFacts() {
    // AL-49's memory facts (memory.deed*, memory.kind*, listener.reputation.*) for every line
    registerFactProvider(
        "memory",
        [](ContextFacts& f, const World& w, const Utterance& u) {
            const Character* s = w.character(u.speaker);
            const Character* l = w.character(u.listener);
            if (!s || !l) return;
            // only memory.*: listener.reputation.* is the world facts' own (dialogue_rules)
            ContextFacts m;
            addMemoryFacts(w, *s, *l, m);
            auto mine = [](const std::string& k) { return k.rfind("memory.", 0) == 0; };
            for (auto& [k, v] : m.str)
                if (mine(k)) f.str[k] = v;
            for (auto& [k, v] : m.num)
                if (mine(k)) f.num[k] = v;
            for (auto& [k, v] : m.list)
                if (mine(k)) f.list[k] = v;
        },
        {"memory."});
    // the speaker's own state: speaker.need.<id> (1 = satisfied), speaker.fsm (barks)
    registerFactProvider(
        "self",
        [](ContextFacts& f, const World& w, const Utterance& u) {
            const Character* s = w.character(u.speaker);
            if (!s) return;
            for (const auto& [id, v] : s->needs) f.set("speaker.need." + id, v);
            f.set("speaker.fsm", s->ai.fsm.state);
        },
        {"speaker.need.", "speaker.fsm"});
}

namespace {
// Registered before any rule is checked or chosen (validation asks the providers' prefixes).
[[maybe_unused]] const bool kFactsInstalled = (installDialogueFacts(), true);
} // namespace

namespace {

// LR-204: the line's variant steps on from the last time this key was said in the
// speaker's hearing (by them or to them, the last few days): a pool of n variants
// goes round all n before one comes back, and an answer never echoes the same
// words ("Свидимся." - "Свидимся."). The variant is lineVariantHash % n, n <= 8 or
// a divisor of 840, so one step of the residue mod 840 is one step for every such n.
std::uint64_t varySeed(const World& w, const Character& speaker, const std::string& key, std::uint64_t seed) {
    constexpr std::uint64_t kRing = 840;
    const Tick since = w.now() - 3 * kTicksPerDay;
    const Json* last = nullptr;
    int looked = 0;
    for (auto it = speaker.ai.trace.rbegin(); it != speaker.ai.trace.rend() && looked < 400; ++it, ++looked) {
        if (it->tick < since) break;
        if (it->code != "say.line" || it->params.value("key", std::string()) != key) continue;
        if (it->params.contains("utt") && it->params["utt"].contains("seed")) {
            last = &it->params["utt"]["seed"];
            break;
        }
    }
    if (!last || !last->is_number_unsigned()) return seed;
    const std::uint64_t want = (lineVariantHash(last->get<std::uint64_t>(), key) % kRing + 1) % kRing;
    std::uint64_t s = seed;
    for (int i = 0; i < 20000; ++i) {
        if (lineVariantHash(s, key) % kRing == want) return s;
        s = s * 6364136223846793005ULL + 1442695040888963407ULL;
    }
    return seed;
}

// LR-258: why the line is said and what in it can be asked about. The cause is the news entry
// the line tells, else the fact its content stands on; the topics are the persons, places and
// things it names besides the two talking.
void noteCauseTopics(Utterance& u) {
    auto it = u.args.find("news");
    auto am = u.args.find("ambient"); // LR-259: an ambient observation (kind event)
    if (it != u.args.end() && it->second.kind == "news") u.cause = it->second;
    else if (am != u.args.end() && am->second.kind == "event") u.cause = am->second;
    else if (u.content && u.content->fact != kNone) {
        Ref r;
        r.kind = "prop";
        r.id = u.content->fact;
        u.cause = r;
    }
    auto add = [&](const Ref& r) {
        if (r.kind != "char" && r.kind != "place" && r.kind != "object" && r.kind != "item" && r.kind != "family") return;
        if (r.kind == "char" && (r.id == u.speaker || r.id == u.listener)) return;
        for (const Ref& t : u.topics)
            if (t == r) return;
        u.topics.push_back(r);
    };
    if (u.content)
        for (const auto& [role, r] : u.content->roles) add(r);
    for (const char* k : {"person", "place"}) {
        auto a = u.args.find(k);
        if (a != u.args.end()) add(a->second);
    }
}

} // namespace

SaidLine say(World& w, Character& speaker, Character& listener, const std::string& act, std::optional<Prop> content,
             Epistemic epi, const std::string& tone, const std::string& intent, std::map<std::string, Ref> args) {
    SaidLine out;
    Utterance& u = out.utterance;
    u.speaker = speaker.id;
    u.listener = listener.id;
    u.act = act;
    u.tone = tone;
    u.intent = intent;
    u.content = std::move(content);
    u.epi = std::move(epi);
    u.args = std::move(args);
    u.seed = w.rng(speaker.id, "say:" + act).next();
    noteCauseTopics(u);
    const DialogueGenData& D = dialogueGenData(w.content());
    ContextFacts facts;
    const RuleChoice choice = chooseLine(D, w, u, &w.said(), false, &facts);
    if (!choice.rule) return out;
    out.key = choice.say();
    out.rule = choice.rule->id;
    u.seed = varySeed(w, speaker, out.key, u.seed); // LR-204: not the same words twice running
    // the parts around the line (DIALOGUE_GEN §5.4, slots.json): one of each group, the
    // first that has a rule; which of tone / voice goes first alternates by the seed
    const bool swap = (u.seed & 1) != 0;
    auto part = [&](std::vector<std::string> group, std::vector<std::string>& into) {
        if (swap && group.size() > 1) std::swap(group.front(), group.back());
        for (const auto& slot : group) {
            const RuleChoice c = chooseSlot(D, facts, u, slot, w.now(), &w.said());
            if (!c.rule || c.repeat) continue; // a part on cooldown is left out
            into.push_back(c.say());
            return;
        }
    };
    part({"noise.open"}, out.pre);
    part({"tone.open", "voice.open"}, out.pre);
    if (act.rfind("ask_", 0) != 0) part({"voice.tail", "tone.tail"}, out.post); // AL-111: a question ends on its "?"
    Json params = {{"speaker", speaker.id}, {"listener", listener.id}, {"key", out.key},
                   {"rule", out.rule},      {"act", act},              {"utt", toJson(u)}};
    if (!out.pre.empty()) params["pre"] = out.pre;
    if (!out.post.empty()) params["post"] = out.post;
    trace(w, speaker, 'S', "say.line", params);
    if (listener.id != speaker.id) trace(w, listener, 'S', "say.line", params);
    noteSaid(w, u, out.rule); // AL-111: told news is known now
    if (listener.id != speaker.id) reactToLine(w, listener, speaker, u); // LR-261: the listener reacts
    return out;
}

SaidLine sayRefusal(World& w, Character& refuser, Character& asker, const std::string& why,
                    const std::string& actionKey) {
    std::optional<Prop> content;
    Epistemic epi;
    for (const auto& rc : recall(w, refuser, asker.id))
        if (rc.kind == "deed") {
            content = rc.prop;
            epi = rc.epi;
            break;
        }
    std::map<std::string, Ref> args;
    if (!actionKey.empty()) args["action"] = Ref{"text", kNone, actionKey, 0.0, {}};
    return say(w, refuser, asker, "refuse", std::move(content), std::move(epi), "", why, std::move(args));
}

SaidLine sayFailReaction(World& w, Character& target, Character& actor, const InteractionDef& d) {
    std::map<std::string, Ref> args;
    if (!d.id.empty()) args["action"] = Ref{"text", kNone, "interaction." + d.id + ".name", 0.0, {}};
    return say(w, target, actor, "ignore", std::nullopt, Epistemic{}, "", "fail", std::move(args));
}

std::vector<MenuTopic> dialogueTopics(const World& w, const Character& speaker, const Character& listener,
                                      size_t max) {
    std::vector<MenuTopic> out;
    for (const auto& rc : recall(w, speaker, kNone)) {
        const Ref* doer = rc.prop.role("doer");
        if (!doer || doer->kind != "char") continue;
        MenuTopic t;
        if (doer->id == listener.id) t.act = rc.kind == "deed" ? "accuse" : "thank";
        else if (rc.kind == "deed") t.act = "inform";
        else continue; // somebody else's kindness is not news worth a menu line
        t.prop = rc.prop;
        t.epi = rc.epi;
        t.topic = rc.topic;
        t.weight = rc.weight;
        out.push_back(std::move(t));
        if (out.size() >= max) break;
    }
    // AL-111: then the news, as many as fit
    if (out.size() < max)
        for (auto& t : newsTopics(w, speaker, listener, max - out.size())) out.push_back(std::move(t));
    return out;
}

std::string menuLabel(const Loc& loc, const std::string& lang, const World& w, const Character& speaker,
                      const Character& listener, const MenuTopic& t) {
    Utterance u;
    u.speaker = speaker.id;
    u.listener = listener.id;
    u.act = t.act;
    if (!t.prop.pred.empty()) u.content = t.prop;
    u.epi = t.epi;
    u.args = t.args;
    return utteranceText(loc, lang, w, u, "dialogue.menu." + t.act);
}

SaidLine chooseBark(const World& w, const Character& c) {
    SaidLine out;
    if (!c.body.alive || c.isAnimal() || c.ai.fsm.state == "Sleep" || c.ai.fsm.state == "Incapacitated") return out;
    Utterance& u = out.utterance;
    u.speaker = c.id;
    u.listener = c.id;
    u.act = "bark";
    u.seed = w.rng(c.id, "bark").next();
    const DialogueGenData& D = dialogueGenData(w.content());
    const ContextFacts f = dialogueFacts(D, &w, nullptr, u);
    SayContext ctx;
    ctx.speaker = c.id;
    ctx.listener = c.id;
    ctx.now = w.now();
    ctx.seed = u.seed;
    const RuleChoice choice = chooseRule(D, f, nullptr, ctx);
    if (!choice.rule) return out;
    out.key = choice.say();
    out.rule = choice.rule->id;
    return out;
}

Json agentContent(const Utterance& u) {
    if (!u.content) return {{"kind", "none"}};
    const Prop& p = *u.content;
    Json j = {{"kind", "fact"}, {"params", toJson(p)}, {"epi", toJson(u.epi)}};
    j["ref"] = p.fact != kNone ? "fact:" + std::to_string(p.fact) : topicOf(p);
    return j;
}

bool addressedVy(const World& w, EntityId speaker, EntityId listener) {
    if (speaker == listener) return false;
    const Character* l = w.character(listener);
    return l && std::find(l->traits.begin(), l->traits.end(), "noble") != l->traits.end();
}

namespace {
// A person as a loc argument: the name's forms plus id (so the line says "ты/вы" to the
// listener and "я" for the speaker); toward the nobility reg=vy and the address word.
Json personArg(const Loc& loc, const std::string& lang, const World& w, EntityId id, bool vy, bool given = false) {
    const Character* c = w.person(id);   // LR-293: one off the map (a realm figure) has a name too
    if (!c) return Json::object();
    // LR-134: the one spoken to is addressed by the given name ("Слышь, Маттиас"), not the full name
    const std::string first = c->name.substr(0, c->name.find(' '));
    Json n = given && c->nameForms.empty() && !first.empty() ? loc.personNoun(lang, first, c->body.sex) : loc.personNoun(lang, *c);
    n["id"] = id;
    if (vy) {
        n["reg"] = "vy";
        const std::string key = c->body.sex == 'm' ? "addr.lord" : "addr.lady";
        if (loc.has(lang, key)) n["addr"] = loc.noun(lang, key, "");
    }
    return n;
}
} // namespace

Json needArg(const Loc& loc, const std::string& lang, const std::string& need) {
    const std::string want = "need." + need + ".want";
    if (loc.has(lang, want)) return Json(loc.text(lang, want));
    return loc.noun(lang, "need." + need + ".name", need);
}

Json utteranceArgs(const Loc& loc, const std::string& lang, const World& w, const Utterance& u) {
    Json params = u.content ? propParams(w, *u.content) : Json::object();
    if (!u.epi.chain.empty()) params["from"] = u.epi.chain.front();
    const Character* self = w.character(u.speaker);
    Json args = locArgs(loc, lang, w, params, self);
    const bool vy = addressedVy(w, u.speaker, u.listener);
    if (u.speaker != kNone) args["speaker"] = args["self"] = personArg(loc, lang, w, u.speaker, false);
    if (u.listener != kNone) args["listener"] = personArg(loc, lang, w, u.listener, vy, true);
    // the teller of a rumour: {src} of say.json (v0.2), {from} of the v0.1 lines
    if (!u.epi.chain.empty()) args["src"] = personArg(loc, lang, w, u.epi.chain.front(), false);
    // {reason} of the old refuse lines: dialogue.reason.<intent> when there is one
    if (!args.contains("reason"))
        args["reason"] = loc.has(lang, "dialogue.reason." + u.intent) ? loc.text(lang, "dialogue.reason." + u.intent, args)
                                                                     : std::string();
    auto refNoun = [&](const Ref& r) -> Json {
        if (r.kind == "char") {
            if (w.person(r.id)) return personArg(loc, lang, w, r.id, vy && r.id == u.listener);
            // LR-293: a person the world no longer keeps is "somebody", never a number
            return loc.noun(lang, "memory.somebody", "");
        }
        if (r.kind == "object") {
            if (const WorldObject* o = w.object(r.id)) return loc.noun(lang, "object." + o->type + ".name", o->type);
            return Json("?");
        }
        if (r.kind == "item") return loc.noun(lang, "item." + r.key + ".name", r.key);
        if (r.kind == "family") {
            // LR-204: one's own household is "us" / "me" (the speaker), the listener's is "you"
            const Character* sp = w.character(u.speaker);
            const Character* li = w.character(u.listener);
            if (sp && sp->status.family == r.id) return personArg(loc, lang, w, u.speaker, false);
            if (li && li->status.family == r.id && u.listener != u.speaker)
                return personArg(loc, lang, w, u.listener, vy);
            auto it = w.families().find(r.id);
            if (it != w.families().end())
                for (EntityId id : it->second.members)
                    if (const Character* c = w.character(id); c && c->body.alive && !c->isAnimal())
                        return loc.personNoun(lang, *c);
            return Json("?");
        }
        if (r.kind == "text") return loc.noun(lang, r.key, r.key);
        if (r.kind == "num") {
            if (r.num == std::floor(r.num) && std::abs(r.num) < 1e15) return Json(static_cast<long long>(r.num)); // "3", not "3.0"
            return Json(r.num);
        }
        return Json(r.key);
    };
    // LOC v0.2: the content as a proposition argument ({>prop:clause} etc.)
    if (u.content)
        args["prop"] = propLocArg(*u.content, refNoun,
                                  [&](const std::string& unit) { return loc.noun(lang, "unit." + unit, unit); });
    // the moment's own arguments (v0.1 lines)
    std::vector<std::pair<std::string, std::string>> phrases; // phrases with arguments ("дать {item:acc}"), at the end
    for (const auto& [k, r] : u.args) {
        // an act in a sentence: its phrase ("дать хлеба") over the menu caption ("Дать")
        if (r.kind == "text" && r.key.size() > 5 && r.key.compare(r.key.size() - 5, 5, ".name") == 0) {
            const std::string phrase = r.key.substr(0, r.key.size() - 5) + ".phrase";
            if (loc.has(lang, phrase)) {
                if (loc.text(lang, phrase).find('{') == std::string::npos) {
                    args[k] = loc.noun(lang, phrase, "");
                    continue;
                }
                phrases.emplace_back(k, phrase);
            }
        }
        args[k] = refNoun(r);
    }
    addNewsArgs(loc, lang, w, u, args); // AL-111: {news}, {person_trade}, {place}...
    addMomentArgs(loc, lang, w, u, args); // LR-158: {moment}, {moment_we}, {when}, {with}
    addAmbientArgs(loc, lang, w, u, args); // LR-259: {obs}, {obs_heard}, {whose}, {n}, {days}
    addLoreArgs(loc, lang, w, u, args);    // LR-293: {legend}, {ago}, {hero}
    // what a v0.1 line may still ask for, from the moment itself, so no "{action}" is left raw
    const Json something = loc.noun(lang, "thing.something", "");
    if (!args.contains("topic")) {
        std::string key = "thing.something";
        if (u.content)
            if (const Json* fr = loc.find(lang, "frame." + u.content->pred); fr && fr->is_object() && fr->contains("noun") &&
                                                                              (*fr)["noun"].is_string())
                key = (*fr)["noun"].get<std::string>();
        args["topic"] = loc.noun(lang, key, "");
    }
    // LR-293: what was said as a clause ({clause}: "Ксанфа стащила еду у меня"), so a v0.1 line that
    // tells a deed does not shrink it to its noun ("Слушай, Эдит, кража.")
    const std::string clause = u.content ? realizeProp(loc, lang, args["prop"], "clause", "", args, u.seed) : std::string();
    if (!args.contains("clause"))
        args["clause"] = !clause.empty() ? clause : args["topic"].is_object() ? args["topic"].value("nom", std::string()) : std::string();
    if (!args.contains("text"))
        args["text"] = u.content ? tidyLine(clause + ".", true) : tidyLine(something.value("nom", std::string()) + ".", true);
    for (const char* k : {"action", "give", "get", "item"})
        if (!args.contains(k)) args[k] = something;
    if (!args.contains("need") && self && !self->needs.empty()) {
        // the speaker's most pressing need
        auto low = std::min_element(self->needs.begin(), self->needs.end(),
                                    [](const auto& a, const auto& b) { return a.second < b.second; });
        args["need"] = needArg(loc, lang, low->first);
    }
    if (!args.contains("need")) args["need"] = something;
    if (!args.contains("person")) {
        // whom the content is about (the doer), else the teller
        const Ref* doer = u.content ? u.content->role("doer") : nullptr;
        if (doer && doer->kind == "char") args["person"] = refNoun(*doer);
        else if (args.contains("src")) args["person"] = args["src"];
        else args["person"] = something;
    }
    if (!args.contains("deadline")) args["deadline"] = loc.noun(lang, "hud.daypart.evening", "");
    if (!args.contains("price")) args["price"] = 0; // AL-75: coins of a deal (trade lines)
    // LR-204: the amends lines (amends.cpp verdict gives them; a line rendered on its own gets these)
    if (!args.contains("debt")) args["debt"] = 0;
    if (!args.contains("paid")) args["paid"] = 0;
    if (!args.contains("loss")) args["loss"] = loc.noun(lang, "amends.loss", "");
    for (const auto& [k, phrase] : phrases)
        if (const std::string t = loc.text(lang, phrase, args); t.find('{') == std::string::npos) args[k] = t;
    return args;
}

std::string utteranceText(const Loc& loc, const std::string& lang, const World& w, const Utterance& u,
                          const std::string& key) {
    return sayLoc(loc, lang, key, utteranceArgs(loc, lang, w, u), u.seed);
}

std::string utteranceText(const Loc& loc, const std::string& lang, const World& w, const Utterance& u,
                          const std::string& key, const std::vector<std::string>& pre,
                          const std::vector<std::string>& post) {
    const Json args = utteranceArgs(loc, lang, w, u);
    std::vector<std::string> pieces;
    for (const auto& k : pre) pieces.push_back(sayLoc(loc, lang, k, args, u.seed));
    pieces.push_back(sayLoc(loc, lang, key, args, u.seed));
    for (const auto& k : post) pieces.push_back(sayLoc(loc, lang, k, args, u.seed));
    if (pieces.size() == 1) return pieces.front();
    return joinDialogueParts(pieces, dialogueNameWords(args, {"speaker", "listener", "src", "person"}));
}

std::string lineText(const Loc& loc, const std::string& lang, const World& w, const Json& params) {
    Utterance u;
    if (!params.contains("utt") || !fromJson(params["utt"], u)) return loc.text(lang, "trace.say.line", params);
    auto keys = [&](const char* k) {
        std::vector<std::string> v;
        if (params.contains(k) && params[k].is_array())
            for (const auto& e : params[k])
                if (e.is_string()) v.push_back(e.get<std::string>());
        return v;
    };
    const std::string line = utteranceText(loc, lang, w, u, params.value("key", std::string()), keys("pre"), keys("post"));
    Json args = locArgs(loc, lang, w, {{"speaker", u.speaker}, {"listener", u.listener}}, w.character(u.speaker));
    args["line"] = line;
    return loc.text(lang, "trace.say.line", args);
}

} // namespace lr::sim

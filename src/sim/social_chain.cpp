// Social chains (AL-40): see social_chain.hpp.

#include "sim/outings.hpp"
#include "sim/social_chain.hpp"
#include "sim/orders.hpp"
#include "sim/social_talk.hpp"
#include "sim/talk_circle.hpp"
#include "sim/data_fs.hpp"
#include "sim/bt.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <stdexcept>

#include "sim/dialogue_say.hpp"
#include "sim/news.hpp"
#include "sim/memory_talk.hpp"
#include "sim/ambient.hpp"
#include "sim/lore.hpp"
#include "sim/ai.hpp"
#include "sim/character.hpp"
#include "sim/content.hpp"
#include "sim/tones.hpp"
#include "sim/world.hpp"
#include "sim/world_reactions.hpp"
#include "sim/impressions.hpp"

namespace lr::sim {

namespace fs = std::filesystem;
using namespace social_detail;

namespace {

std::vector<Effect> effects(const Json& j, const char* key) {
    std::vector<Effect> out;
    for (const auto& e : j.value(key, std::vector<std::string>{})) out.push_back(parseEffect(e));
    return out;
}

SocialChainDef parseChain(const std::string& id, const Json& j) {
    SocialChainDef sc;
    sc.id = id;
    const Json a = j.value("accept", Json::object());
    sc.accept.base = a.value("base", sc.accept.base);
    sc.accept.kin = a.value("kin", 0.0);
    sc.accept.spouse = a.value("spouse", 0.0);
    sc.accept.mood = a.value("mood", 0.0);
    sc.accept.min = a.value("min", sc.accept.min);
    sc.accept.max = a.value("max", sc.accept.max);
    sc.accept.rel = a.value("rel", std::map<std::string, double>{});
    sc.accept.needs = a.value("needs", std::map<std::string, double>{});
    sc.accept.traits = a.value("traits", std::map<std::string, double>{});
    sc.forbid = j.value("forbid", std::vector<std::string>{});
    sc.minFamiliarity = j.value("min_familiarity", -1.0);
    sc.place = j.value("place", std::string());
    sc.onRefuse = effects(j, "on_refuse");
    sc.onAccept = effects(j, "on_accept");
    for (const auto& s : j.value("stages", Json::array())) {
        SocialStage st;
        st.state = s.value("state", st.state);
        st.anim = s.value("anim", std::string());
        st.actorAnim = s.value("actor_anim", st.anim);
        st.targetAnim = s.value("target_anim", st.anim);
        st.ticks = s.value("ticks", Tick{0});
        st.eff = effects(s, "eff");
        sc.stages.push_back(std::move(st));
    }
    if (j.contains("follow")) {
        const Json f = j["follow"];
        sc.follow = true;
        sc.followTicks = f.value("ticks", sc.followTicks);
        sc.playerLeaderTicks = f.value("player_leader_ticks", sc.playerLeaderTicks);
        sc.joinMoodlet = f.value("join_moodlet", std::string());
    }
    if (!sc.follow && sc.stages.empty()) throw std::runtime_error("social_chains.json: chain '" + id + "' has no stages");
    sc.talk = j.value("talk", std::string());
    sc.talkOnly = !sc.stages.empty() && std::all_of(sc.stages.begin(), sc.stages.end(),
                                                    [](const SocialStage& s) { return s.state == "Talk"; });
    return sc;
}

} // namespace

// LR-266: shared with the talk circle (talk_circle.cpp) through social_talk.hpp
namespace social_detail {

Character* partnerOf(World& w, const Character& c) {
    Character* p = w.character(c.ai.social.partner);
    return p && p->id != c.id ? p : nullptr;
}

bool unable(const World& w, const Character& c) {
    return !c.body.alive || c.body.downUntil > w.now() || c.captivity.held() || c.ai.fsm.state == "Fight";
}

bool closeKin(const Character& a, const Character& b) {
    if (a.status.mother == b.id || a.status.father == b.id || b.status.mother == a.id || b.status.father == a.id)
        return true;
    const bool sameMother = a.status.mother != kNone && a.status.mother == b.status.mother;
    const bool sameFather = a.status.father != kNone && a.status.father == b.status.father;
    return sameMother || sameFather;
}

void show(Character& c, const std::string& state, const std::string& act, EntityId target, const std::string& anim,
          Tick ticks, Tick now) {
    c.ai.fsm.state = state;
    c.ai.fsm.interaction = act;
    c.ai.fsm.target = target;
    c.ai.fsm.dest = c.pos;
    c.ai.fsm.timer = ticks;
    c.ai.fsm.started = now;
    c.ai.fsm.anim = anim;
}

// A critical need (any goal's interrupt) breaks a long wait or a follow.
bool criticalNeed(const World& w, const Character& c) {
    const EvalCtx x{w, c, nullptr, nullptr};
    for (const auto& g : w.content().goals)
        if (g.hasInterrupt && evalCondition(x, g.interrupt)) return true;
    return false;
}

void stepTowards(const World& w, Character& c, Vec2 to, double maxStep) {
    maxStep *= stepMoveFactor(w, c.pos, to, maxStep);   // AL-115: mud, ice, steep ground
    const double d = dist(c.pos, to);
    if (d <= maxStep || d < 1e-9) c.pos = to;
    else {
        c.pos.x += (to.x - c.pos.x) * maxStep / d;
        c.pos.y += (to.y - c.pos.y) * maxStep / d;
    }
}

// The point `gap` metres short of `to` on the way from `from`.
Vec2 shortOf(Vec2 from, Vec2 to, double gap) {
    const double d = dist(from, to);
    if (d <= gap || d < 1e-9) return from;
    return {to.x + (from.x - to.x) * gap / d, to.y + (from.y - to.y) * gap / d};
}

// Clears one side: the FSM back to Idle, a follow put aside comes back.
void release(World& w, Character& c) {
    AiState& ai = c.ai;
    if (WorldObject* o = w.object(ai.social.place); o && o->reservedBy == c.id) o->reservedBy = kNone;
    const bool aside = ai.social.aside;
    ai.social = SocialLink{};
    if (!aside) ai.fsm = FsmState{}; // AL-73: a work talked over goes on
    ai.nextThink = w.now();
    if (ai.followAfter.active()) {
        ai.social = ai.followAfter;
        ai.followAfter = SocialLink{};
    }
}

Tick stageTicks(const SocialStage& s, const InteractionDef& d) {
    return std::max<Tick>(1, s.ticks > 0 ? s.ticks : d.duration);
}

// AL-73: a line of a talk, aloud (say.line: a bubble over the speaker, the
// journal). The beat's intent for the talk's group first ("talk_body.joke"),
// then the beat alone; `content` (a thing to tell) before both.
void talkLine(World& w, Character& speaker, Character& listener, const SocialChainDef& sc, const std::string& act,
              const std::string& beat, const MenuTopic* topic, bool byGroup) {
    if (sc.talk.empty()) return;
    std::map<std::string, Ref> args;
    args["action"] = Ref{"text", kNone, "interaction." + sc.id + ".name", 0.0, {}};
    if (topic) { // AL-111: a deed has its Prop, news its entry in the args
        std::map<std::string, Ref> targs = args;
        for (const auto& [k, r] : topic->args) targs[k] = r;
        std::optional<Prop> content;
        if (!topic->prop.pred.empty()) content = topic->prop;
        if (say(w, speaker, listener, topic->act, content, topic->epi, "", "", targs).ok()) return;
    }
    if (byGroup && say(w, speaker, listener, act, std::nullopt, Epistemic{}, "", beat + "." + sc.talk, args).ok()) return;
    say(w, speaker, listener, act, std::nullopt, Epistemic{}, "", beat, args);
}

// One beat of a talk's stage: one tells, the other answers; the sides take
// turns, and a thing worth telling (dialogueTopics) goes before small talk.
void talkBeat(World& w, Character& a, Character& t, const SocialChainDef& sc, int beat) {
    if (sc.talk.empty()) return;
    const bool turn = beat % 2 == 1 && !t.ai.social.aside; // a busy listener only answers
    Character& teller = turn ? t : a;
    Character& hearer = turn ? a : t;
    const bool hearerBusy = !turn && t.ai.social.aside;
    // LR-313: talk shows the teller's character and mind to the hearer, and the teller may pass on
    // what they believe of someone else (hearsay, with who told it)
    observePerson(w, hearer, teller, "talk");
    if (!hearerBusy) passImpression(w, teller, hearer);
    workInTalk(w, teller, hearer); // LR-322: one says what one does (a trade, an open house)
    std::vector<MenuTopic> topics;
    if (sc.talk == "chat" || sc.talk == "gossip") topics = dialogueTopics(w, teller, hearer, 4);
    else if (sc.talk == "plain" && beat == 0) topics = newsTopics(w, teller, hearer, 1); // AL-111: fresh news first
    const MenuTopic* topic = beat / 2 < static_cast<int>(topics.size()) ? &topics[static_cast<size_t>(beat / 2)] : nullptr;
    // AL-111: told news is known now, so the next new thing to tell is the first one left
    if (!topic && !topics.empty() && topics.front().act == "tell_news") topic = &topics.front();
    // AL-111: nothing new to tell: the news both know is talked over, a story is one's own past
    // LR-158: or a moment one lived through (memory_talk.json talks: which goes first on this turn)
    // (a busy listener still hears a moment out and answers it over his work)
    // LR-259: or the world around (small talk): a hot observation (the roof fell in, the first
    // snow) before the news and moments, the rest only when there is nothing better
    if (!topic) {
        const int turnNo = beat / 2;
        if (!hearerBusy && smallTalk(w, teller, hearer, sc.talk, turnNo, true)) return;
        const bool momentFirst = momentsFirst(w, sc.talk, turnNo);
        // LR-293: or the old days of the village (lore.json talks: an old tale first on some turns)
        const bool legendFirst = !hearerBusy && loreFirst(w, sc.talk, turnNo);
        if (legendFirst && talkOverLore(w, teller, hearer, sc.talk, turnNo)) return;
        if (momentFirst && talkOverMoments(w, teller, hearer, sc.talk, turnNo)) return;
        if (!hearerBusy && talkOverNews(w, teller, hearer, sc.talk, turnNo)) return;
        if (!momentFirst && talkOverMoments(w, teller, hearer, sc.talk, turnNo)) return;
        if (!hearerBusy && !legendFirst && talkOverLore(w, teller, hearer, sc.talk, turnNo)) return;
        if (smallTalk(w, teller, hearer, sc.talk, turnNo)) return;
    }
    talkLine(w, teller, hearer, sc, "inform", "talk_body", topic);
    if (topic && topic->act == "tell_news" && !hearerBusy) { // AL-111: the other takes the news in
        const auto known = newsKnown(w, hearer, newsIndex(w, topic->args.at("news")).value_or(0));
        if (say(w, hearer, teller, "react_news", std::nullopt, known.value_or(topic->epi), "", sc.talk, topic->args).ok()) return;
    }
    // LR-204: the answer fits what was said: one accused of a deed answers to it, word of
    // another's deed or a thanks is taken as such, not with the small talk's "true enough"
    std::string reply = hearerBusy ? "talk_reply_busy" : "talk_reply";
    if (topic && !hearerBusy) {
        if (topic->act == "accuse") reply = "talk_reply_accused";
        else if (topic->act == "inform") reply = "talk_reply_deed";
        else if (topic->act == "thank") reply = "talk_reply_thanked";
    }
    talkLine(w, hearer, teller, sc, "inform", reply, nullptr, reply == "talk_reply" || reply == "talk_reply_busy");
}

} // namespace social_detail

namespace {

void startStage(World& w, Character& a, Character& t, const SocialRules& R, const SocialChainDef& sc,
                const InteractionDef& d, int i) {
    const SocialStage& s = sc.stages[static_cast<size_t>(i)];
    const Tick ticks = stageTicks(s, d);
    a.ai.social.phase = t.ai.social.phase = "stage";
    a.ai.social.stage = t.ai.social.stage = i;
    a.ai.social.until = t.ai.social.until = w.now() + ticks;
    // Side by side for the act (they are within reach already).
    if (i == 0 && dist(a.pos, t.pos) > R.togetherM) a.pos = shortOf(a.pos, t.pos, R.togetherM * 0.5);
    show(a, s.state, sc.id, t.id, s.actorAnim, ticks, w.now());
    if (!t.ai.social.aside) show(t, s.state, sc.id, a.id, s.targetAnim, ticks, w.now());
    trace(w, a, 'F', "social.stage", {{"action", sc.id}, {"stage", i}, {"who", t.id}, {"anim", s.actorAnim}});
    // LR-266: two talking are a circle others may join
    if (i == 0 && sc.talkOnly && !sc.talk.empty() && !t.ai.social.aside) formCircle(w, a, t);
    if (i == 0 && !circleTalks(w, a)) talkBeat(w, a, t, sc, 0);
}

// The place the pair goes to: of the actor's or the target's household,
// free, nearest to the actor.
EntityId findPlace(const World& w, const Character& a, const Character& t, const SocialRules& R,
                   const std::string& type) {
    EntityId best = kNone;
    double bd = R.placeRadiusM;
    for (const auto& [id, o] : w.objects()) {
        if (o.type != type) continue;
        if (o.ownerFamily != kNone && o.ownerFamily != a.status.family && o.ownerFamily != t.status.family) continue;
        if (o.reservedFor(a.id, w.now()) || o.reservedFor(t.id, w.now())) continue;
        const double d = dist(a.pos, o.pos);
        if (d < bd) {
            bd = d;
            best = id;
        }
    }
    return best;
}

// The actor's side ends; the target (and a place) are let go too.
void closePair(World& w, Character& a, Character* t) {
    if (t && t->ai.social.active() && t->ai.social.partner == a.id && t->ai.social.role == "target") release(w, *t);
    release(w, a);
}

void decide(World& w, Character& a, Character& t, const SocialRules& R, const SocialChainDef& sc,
            const InteractionDef& d, bool accept) {
    SocialLink& al = a.ai.social;
    SocialLink& tl = t.ai.social;
    if (!accept) {
        applyEffectList(w, a, sc.onRefuse, nullptr, &t, nullptr);
        w.remember(a, MemoryEntry{0, "was_refused", {t.id}, kNone, -0.2, 0.0, "seen", 1.0});
        al.phase = "refused";
        tl.phase = "refused";
        al.until = tl.until = w.now() + R.refuseTicks;
        show(a, "Talk", sc.id, t.id, R.rejectedAnim, R.refuseTicks, w.now());
        if (!tl.aside) show(t, "Talk", sc.id, a.id, R.refuseAnim, R.refuseTicks, w.now());
        trace(w, a, 'C', "social.refused", {{"action", sc.id}, {"who", t.id}});
        trace(w, t, 'C', "social.said_no", {{"action", sc.id}, {"who", a.id}});
        // AL-36: aloud, with the reason; AL-73: one at work says so
        sayRefusal(w, t, a, tl.aside ? "busy" : "consent", "interaction." + d.id + ".name");
        return;
    }
    applyEffectList(w, a, sc.onAccept, nullptr, &t, nullptr);
    // AL-73: the yes is said (a talk only simply heard has no yes of its own)
    if (!sc.byDefault || d.consent == "target") talkLine(w, t, a, sc, "accept", tl.aside ? "talk_busy" : "talk_yes");
    trace(w, a, 'C', "social.accepted", {{"action", sc.id}, {"who", t.id}});
    trace(w, t, 'C', "social.said_yes", {{"action", sc.id}, {"who", a.id}});
    if (sc.follow) {
        // The target follows the actor from now on; the actor's act is done.
        tl = SocialLink{};
        tl.chain = sc.id;
        tl.role = "follower";
        tl.partner = a.id;
        tl.phase = "follow";
        tl.since = w.now();
        tl.expires = w.now() + (a.controller.isPlayer() ? sc.playerLeaderTicks : sc.followTicks);
        t.ai.fsm = FsmState{};
        al.phase = "done";
        return;
    }
    if (!sc.place.empty()) {
        const EntityId p = findPlace(w, a, t, R, sc.place);
        if (p == kNone) {
            al.phase = "broken";
            al.result = "no_place:" + sc.place;
            return;
        }
        WorldObject* o = w.object(p);
        o->reservedBy = a.id;
        o->reservedUntil = w.now() + R.approachMaxTicks + 24;
        al.place = tl.place = p;
        al.phase = tl.phase = "approach";
        al.until = tl.until = w.now() + R.approachMaxTicks;
        show(a, "Move", sc.id, p, "", R.approachMaxTicks, w.now());
        show(t, "Move", sc.id, p, "", R.approachMaxTicks, w.now());
        trace(w, a, 'F', "social.approach", {{"action", sc.id}, {"who", t.id}, {"object", p}});
        return;
    }
    // LR-157: a talk an NPC opened with the player's person, taken up: the player leads
    // it as one they began (the talk window), not a talk that plays by itself.
    if (sc.talkOnly && t.controller.isPlayer() && !a.controller.isPlayer()) {
        al.phase = tl.phase = "led";
        al.until = tl.until = w.now() + R.playerTalkTicks;
        if (tl.aside) { // one asked over their work puts it down to talk
            if (t.ai.fsm.state != "Idle") abortAction(w, t, "social:" + sc.id);
            releaseReservations(w, t);
            tl.aside = false;
        }
        if (dist(a.pos, t.pos) > R.togetherM) a.pos = shortOf(a.pos, t.pos, R.togetherM * 0.5);
        show(a, "Talk", sc.id, t.id, "talk", R.playerTalkTicks, w.now());
        show(t, "Talk", sc.id, a.id, "talk", R.playerTalkTicks, w.now());
        trace(w, a, 'C', "social.led_by_player", {{"action", sc.id}, {"who", t.id}});
        formCircle(w, t, a); // LR-266: others may join the player's talk
        openSmallTalk(w, a, t, sc.talk.empty() ? "chat" : sc.talk); // LR-259: he opens on the world around; the player answers
        return;
    }
    startStage(w, a, t, R, sc, d, 0);
}

// LR-157: an NPC's act on the player's person that the player answers: one with a
// yes or no of its own, and every talk but the groups only heard (an insult).
bool asksPlayer(const SocialRules& R, const SocialChainDef& sc, const InteractionDef& d, const Character& a,
                const Character& t) {
    if (!t.controller.isPlayer() || a.controller.isPlayer()) return false;
    if (!sc.byDefault || d.consent == "target") return true;
    if (!sc.talkOnly) return false;
    return std::find(R.playerInviteSkip.begin(), R.playerInviteSkip.end(), sc.talk) == R.playerInviteSkip.end();
}

} // namespace

const SocialRules* socialRules(const Content& c) {
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<SocialRules>> cache;
    if (c.dir.empty()) return nullptr;
    std::lock_guard<std::mutex> lock(mu);
    auto it = cache.find(data::cacheKey(c.dir));
    if (it != cache.end()) return it->second.get();
    std::unique_ptr<SocialRules> r;
    const fs::path p = fs::path(c.dir) / "social_chains.json";
    if (data::exists(p)) {
        r = std::make_unique<SocialRules>();
        data::InFile f(p, std::ios::binary);
        const Json j = Json::parse(f);
        const Json cfg = j.value("config", Json::object());
        r->askTicks = cfg.value("ask_ticks", r->askTicks);
        r->refuseTicks = cfg.value("refuse_ticks", r->refuseTicks);
        r->answerTicks = cfg.value("answer_ticks", r->answerTicks);
        r->playerAnswerTicks = cfg.value("player_answer_ticks", r->playerAnswerTicks);
        r->playerTalkTicks = cfg.value("player_talk_ticks", r->playerTalkTicks);
        r->playerInviteSkip = cfg.value("player_invite_skip", r->playerInviteSkip);
        r->approachMaxTicks = cfg.value("approach_max_ticks", r->approachMaxTicks);
        r->refusedCooldown = cfg.value("refused_cooldown_ticks", r->refusedCooldown);
        r->placeRadiusM = cfg.value("place_radius_m", r->placeRadiusM);
        r->togetherM = cfg.value("together_m", r->togetherM);
        r->followM = cfg.value("follow_m", r->followM);
        r->followLostM = cfg.value("follow_lost_m", r->followLostM);
        r->followSpeedMult = cfg.value("follow_speed_mult", r->followSpeedMult);
        r->joinRadiusM = cfg.value("join_radius_m", r->joinRadiusM);
        r->askAnim = cfg.value("ask_anim", r->askAnim);
        r->listenAnim = cfg.value("listen_anim", r->listenAnim);
        r->refuseAnim = cfg.value("refuse_anim", r->refuseAnim);
        r->rejectedAnim = cfg.value("rejected_anim", r->rejectedAnim);
        const Json chains = j.value("chains", Json::object());
        for (auto ci = chains.begin(); ci != chains.end(); ++ci) {
            const InteractionDef* d = c.interaction(ci.key());
            if (!d) throw std::runtime_error("social_chains.json: unknown act '" + ci.key() + "'");
            if (!d->targetsCharacter())
                throw std::runtime_error("social_chains.json: act '" + ci.key() + "' does not target a person");
            SocialChainDef sc = parseChain(ci.key(), ci.value());
            if (!sc.place.empty() && !c.objects.count(sc.place))
                throw std::runtime_error("social_chains.json: chain '" + ci.key() + "' names unknown place '" +
                                         sc.place + "'");
            r->chains[ci.key()] = std::move(sc);
        }
        // AL-73: every other talk to a person (fsm Talk) is a chain too, so the
        // other side hears it, answers it aloud, or says no.
        const Json talk = j.value("talk", Json::object());
        r->talkGroups = talk.value("groups", std::map<std::string, std::string>{});
        r->asideStates = talk.value("aside_states", std::vector<std::string>{"Work", "Interact", "Act"});
        const std::string fallback = talk.value("default_group", std::string("plain"));
        if (talk.contains("default")) {
            const Json def = talk["default"];
            const std::vector<std::string> skip = talk.value("skip", std::vector<std::string>{});
            for (const auto& [id, d] : c.interactions) {
                if (r->chains.count(id) || d.fsm != "Talk" || !d.targetsCharacter()) continue;
                if (std::find(skip.begin(), skip.end(), id) != skip.end()) continue;
                SocialChainDef sc = parseChain(id, def);
                sc.byDefault = true;
                const auto g = r->talkGroups.find(d.social.is_object() ? d.social.value("meaning", std::string()) : std::string());
                sc.talk = g != r->talkGroups.end() ? g->second : fallback;
                r->chains[id] = std::move(sc);
            }
        }
        // LR-274: an act asking the other's yes with no chain of its own: NPCs roll it as
        // before; asked of the player's person, it waits for the player's answer
        if (talk.contains("default"))
            for (const auto& [id, d] : c.interactions) {
                if (r->chains.count(id) || d.consent != "target" || !d.targetsCharacter()) continue;
                SocialChainDef sc = parseChain(id, talk["default"]);
                sc.byDefault = true;
                sc.playerOnly = true;
                r->chains[id] = std::move(sc);
            }
        for (auto& [id, sc] : r->chains)
            if (sc.talk.empty() && sc.talkOnly) sc.talk = fallback;
        // LR-266: the talk circle
        if (j.contains("circle")) {
            const Json k = j["circle"];
            CircleRules& C = r->circle;
            C.on = true;
            C.joinEvery = k.value("join_every_ticks", C.joinEvery);
            C.joinRadiusM = k.value("join_radius_m", C.joinRadiusM);
            C.ringM = k.value("ring_m", C.ringM);
            C.leaveM = k.value("leave_m", C.leaveM);
            C.maxMembers = k.value("max_members", C.maxMembers);
            C.chain = k.value("chain", C.chain);
            C.playerFollowUp = k.value("player_follow_up", C.playerFollowUp);
            C.playerAnswerTicks = k.value("player_answer_ticks", C.playerAnswerTicks);
            const Json jn = k.value("join", Json::object());
            C.joinBase = jn.value("base", C.joinBase);
            C.joinFamiliarity = jn.value("familiarity", C.joinFamiliarity);
            C.joinAffinity = jn.value("affinity", C.joinAffinity);
            C.joinIdle = jn.value("idle", C.joinIdle);
            C.joinMood = jn.value("mood", C.joinMood);
            C.joinMax = jn.value("max", C.joinMax);
            C.joinTraits = jn.value("traits", C.joinTraits);
            const Json lt = k.value("late", Json::object());
            if (lt.contains("hours") && lt["hours"].is_array() && lt["hours"].size() == 2)
                C.lateFrom = lt["hours"][0].get<int>(), C.lateTo = lt["hours"][1].get<int>();
            C.lateJoin = lt.value("join", C.lateJoin);
            C.latePatience = lt.value("patience", C.latePatience);
            const Json lv = k.value("leave", Json::object());
            C.patience = lv.value("patience_ticks", C.patience);
            C.patienceTraits = lv.value("traits", C.patienceTraits);
            C.leaveChance = lv.value("chance", C.leaveChance);
            const Json sp = k.value("speak", Json::object());
            C.speakBase = sp.value("base", C.speakBase);
            C.justSpoke = sp.value("just_spoke", C.justSpoke);
            C.toPlayer = sp.value("to_player", C.toPlayer);
            C.speakTraits = sp.value("traits", C.speakTraits);
            const Json ad = k.value("address", Json::object());
            C.toAll = ad.value("all", C.toAll);
            C.addrBase = ad.value("base", C.addrBase);
            C.addrFamiliarity = ad.value("familiarity", C.addrFamiliarity);
            C.addrAffinity = ad.value("affinity", C.addrAffinity);
            C.addrTopic = ad.value("topic", C.addrTopic);
            const Json rc = k.value("react", Json::object());
            C.reactChance = rc.value("chance", C.reactChance);
            C.agreeAffinity = rc.value("agree_affinity", C.agreeAffinity);
            C.frownAffinity = rc.value("frown_affinity", C.frownAffinity);
            C.frownEnmity = rc.value("frown_enmity", C.frownEnmity);
            C.reactShift = rc.value("shift", C.reactShift);
            if (!r->chains.count(C.chain))
                throw std::runtime_error("social_chains.json: circle.chain '" + C.chain + "' is no talk chain");
        }
    }
    return (cache[data::cacheKey(c.dir)] = std::move(r)).get();
}

const SocialChainDef* socialChain(const Content& c, const std::string& act) {
    const SocialRules* R = socialRules(c);
    if (!R) return nullptr;
    auto it = R->chains.find(act);
    return it == R->chains.end() ? nullptr : &it->second;
}

std::string socialBlock(const World& w, const Character& actor, const Character& target, const SocialChainDef& sc) {
    if (&actor == &target) return "self";
    if (target.isAnimal()) return "not_a_person";
    for (const auto& f : sc.forbid) {
        if (f == "close_kin" && closeKin(actor, target)) return "forbid:close_kin";
        if (f == "child" && (actor.body.stage() == "child" || target.body.stage() == "child")) return "forbid:child";
    }
    if (sc.minFamiliarity >= 0.0) {
        auto rel = target.relations.find(actor.id);
        const double fam = rel == target.relations.end() ? 0.0 : rel->second.familiarity;
        if (fam < sc.minFamiliarity && target.status.family != actor.status.family) return "stranger";
    }
    if (unable(w, target)) return "busy:unable";
    // LR-266: one talking in a circle is talked to there (a passer-by joins it)
    if (target.ai.circle.active() && target.ai.circle.host != actor.ai.circle.host) return "busy:circle";
    const SocialLink& tl = target.ai.social;
    // Following the very actor is no obstacle: the follow waits for the act.
    if (tl.active() && !(tl.role == "follower" && tl.partner == actor.id && tl.phase == "follow")) return "busy:engaged";
    const std::string& st = target.ai.fsm.state;
    if (st != "Idle" && !w.content().fsmInterruptible(st)) return "busy:" + st;
    return "";
}

double socialAcceptChance(const World& w, const Character& actor, const Character& target, const InteractionDef& d,
                          const SocialChainDef& sc, const std::string& tone) {
    if (!target.body.alive) return 0.0;
    // AL-73: a talk with no chain of its own is heard; one the catalog asks
    // consent for is asked as the catalog asks it
    if (sc.byDefault) return d.consent == "target" ? consentChance(w, actor, target, d, tone) : 1.0;
    const SocialAccept& A = sc.accept;
    double p = A.base;
    auto rel = target.relations.find(actor.id);
    if (rel != target.relations.end())
        for (const auto& [axis, k] : A.rel) p += k * rel->second.get(axis);
    if (target.status.family != kNone && target.status.family == actor.status.family) p += A.kin;
    if (target.status.spouse == actor.id) p += A.spouse;
    p += A.mood * target.mood(w.now());
    for (const auto& [need, k] : A.needs) p += k * (1.0 - target.need(need));
    for (const auto& [trait, k] : A.traits)
        if (target.hasTrait(trait)) p += k;
    if (const ToneRules* tr = toneRules(w.content()); tr && !tone.empty()) p += toneShift(*tr, tone, d, actor, target);
    p += contractConsentBonus(w, actor, target, d.id); // LR-323: what was agreed on is welcome
    return std::clamp(p, A.min, A.max);
}

bool beginSocial(World& w, Character& actor, Character& target, const InteractionDef& d, std::string& why) {
    const SocialRules* R = socialRules(w.content());
    const SocialChainDef* sc = socialChain(w.content(), d.id);
    if (!R || !sc) return why = "social.no_chain", false;
    // AL-73: one who is being talked to over their work starts no talk of their own
    if (actor.ai.social.active() && actor.ai.social.role == "target") return why = "busy:engaged", false;
    if (const std::string b = socialBlock(w, actor, target, *sc); !b.empty()) {
        why = "refused:" + d.id + ":" + b;
        // LR-266: one who comes to talk to a member of a talk circle joins the circle
        if (b == "busy:circle" && sc->talkOnly && joinCircle(w, actor, target.ai.circle.host, "talks_to:" + std::to_string(target.id))) {
            why = "joined_circle";
            return false;
        }
        trace(w, actor, 'C', "social.blocked", {{"action", sc->id}, {"who", target.id}, {"why", b}});
        // AL-73: one awake but busy says so, not a silent nothing
        if (b.rfind("busy:", 0) == 0 && b != "busy:unable" && target.ai.fsm.state != "Sleep" && !target.isAnimal())
            sayRefusal(w, target, actor, "busy", "interaction." + d.id + ".name");
        return false;
    }
    // An NPC does not pester somebody who just said no.
    if (!actor.controller.isPlayer())
        for (const auto& m : actor.memory)
            if (m.type == "was_refused" && !m.who.empty() && m.who[0] == target.id &&
                w.now() - m.tick < R->refusedCooldown) {
                why = "refused:" + d.id + ":recently";
                return false;
            }
    if (actor.ai.social.active()) actor.ai.followAfter = actor.ai.social; // a player follower acting
    if (target.ai.social.active()) target.ai.followAfter = target.ai.social; // follows this actor (socialBlock)
    // The target stops what it is doing; its plan keeps its place. AL-73: a
    // talk is heard over work, which goes on.
    const std::string& tst = target.ai.fsm.state;
    const bool aside = sc->talkOnly && !target.ai.social.active() &&
                       std::find(R->asideStates.begin(), R->asideStates.end(), tst) != R->asideStates.end();
    if (!aside) {
        if (target.ai.fsm.state != "Idle") abortAction(w, target, "social:" + d.id);
        releaseReservations(w, target);
    }
    SocialLink al;
    al.chain = sc->id;
    al.role = "actor";
    al.partner = target.id;
    al.phase = "ask";
    al.since = w.now();
    al.until = w.now() + R->askTicks;
    al.tone = toneOf(w, actor, &target);
    SocialLink tl = al;
    tl.role = "target";
    tl.partner = actor.id;
    tl.aside = aside;
    actor.ai.social = al;
    target.ai.social = tl;
    show(actor, "Talk", sc->id, target.id, R->askAnim, R->askTicks, w.now());
    if (!aside) show(target, "Talk", sc->id, actor.id, R->listenAnim, R->askTicks, w.now());
    trace(w, actor, 'C', "social.ask", {{"action", sc->id}, {"who", target.id}});
    trace(w, target, 'C', "social.asked", {{"action", sc->id}, {"who", actor.id}, {"aside", aside}});
    talkLine(w, actor, target, *sc, sc->talk == "rude" ? "insult" : "greet", "talk_open"); // AL-73: the opening, aloud
    return true;
}

namespace {

// The follower's tick. None leaves a player follower to the player.
SocialStep tickFollower(World& w, Character& f, const SocialRules& R, std::string& why) {
    SocialLink& fl = f.ai.social;
    Character* leader = partnerOf(w, f);
    std::string end;
    if (!leader || unable(w, *leader)) end = "leader_gone";
    else if (w.now() >= fl.expires) end = "invitation_over";
    else if (leader->ai.fsm.state == "Sleep") end = "leader_sleeps";
    else if (dist(f.pos, leader->pos) > R.followLostM) end = "lost";
    else if (!f.controller.isPlayer() && fl.phase == "follow" && criticalNeed(w, f)) end = "own_need";
    if (!end.empty()) {
        trace(w, f, 'C', "social.follow_end", {{"who", fl.partner}, {"why", end}});
        release(w, f);
        why = end;
        return f.controller.isPlayer() ? SocialStep::None : SocialStep::Running;
    }
    const AiConfig& cfg = w.content().config;
    if (fl.phase == "join") {
        const InteractionDef* d = w.content().interaction(f.ai.fsm.interaction);
        WorldObject* o = w.object(f.ai.fsm.target);
        if (d && d->continuous) applyEffects(w, f, *d, o, nullptr);
        if (w.now() < fl.until) return SocialStep::Running;
        if (d && !d->continuous) applyEffects(w, f, *d, o, nullptr);
        if (o && o->reservedBy == f.id) o->reservedBy = kNone;
        trace(w, f, 'F', "social.joined_done", {{"action", d ? d->id : std::string()}, {"who", leader->id}});
        fl.phase = "follow";
        f.ai.fsm = FsmState{};
        return SocialStep::Running;
    }
    // A player follower walks on its own once the player gives orders or steers.
    if (f.controller.isPlayer() && (f.ai.goal.valid() || w.now() - f.controller.idleSince < 2)) return SocialStep::None;
    // Join what the leader does (not a person-to-person act: those are chains of their own).
    const FsmState& lf = leader->ai.fsm;
    const InteractionDef* ld = w.content().interaction(lf.interaction);
    if (ld && lf.state != "Idle" && lf.state != "Move" && lf.state != "Wait" && !leader->ai.social.active() &&
        !ld->targetsCharacter() && !ld->targetsCreature() && !ld->targetsCarried()) {
        WorldObject* pick = nullptr;
        bool can = false;
        if (ld->targetsObject()) {
            WorldObject* lo = w.object(lf.target);
            if (lo && !lo->reservedFor(f.id, w.now()) && canPerform(w, f, *ld, lo, nullptr, false)) pick = lo;
            else {
                double bd = R.joinRadiusM;
                for (auto& [id, o] : w.objects()) {
                    if (o.type != ld->targetType || o.reservedFor(f.id, w.now())) continue;
                    const double d = dist(o.pos, leader->pos);
                    if (d < bd && canPerform(w, f, *ld, &o, nullptr, false)) {
                        bd = d;
                        pick = &o;
                    }
                }
            }
            can = pick != nullptr;
        } else {
            can = canPerform(w, f, *ld, nullptr, nullptr, false);
        }
        if (can) {
            const Vec2 at = pick ? pick->pos : leader->pos;
            f.pos = shortOf(f.pos, at, std::min(R.followM, reachOf(w, *ld) * 0.5));
            if (pick && ld->reserve) {
                pick->reservedBy = f.id;
                pick->reservedUntil = w.now() + ld->duration + 2;
            }
            fl.phase = "join";
            fl.until = w.now() + std::max<Tick>(1, ld->duration);
            show(f, ld->fsm, ld->id, pick ? pick->id : kNone, "", ld->duration, w.now());
            if (const SocialChainDef* sc = socialChain(w.content(), fl.chain);
                sc && !sc->joinMoodlet.empty() && w.content().moodlets.count(sc->joinMoodlet)) {
                const std::vector<Effect> m{parseEffect("moodlet:" + sc->joinMoodlet),
                                            parseEffect("t.moodlet:" + sc->joinMoodlet)};
                applyEffectList(w, f, m, nullptr, leader, nullptr);
            }
            trace(w, f, 'F', "social.join", {{"action", ld->id}, {"who", leader->id}});
            return SocialStep::Running;
        }
    }
    // Keep up with the leader, a step behind.
    const double d = dist(f.pos, leader->pos);
    if (d > R.followM) {
        const Vec2 to = shortOf(f.pos, leader->pos, R.followM);
        stepTowards(w, f, to, cfg.walkMPerTick * R.followSpeedMult);
        show(f, "Move", fl.chain, leader->id, "", 1, w.now());
    } else if (f.ai.fsm.state != "Idle") {
        f.ai.fsm = FsmState{};
    }
    return SocialStep::Running;
}

} // namespace

SocialStep tickSocial(World& w, Character& c, std::string& why) {
    SocialLink& l = c.ai.social;
    if (!l.active()) return SocialStep::None;
    const SocialRules* R = socialRules(w.content());
    const SocialChainDef* sc = socialChain(w.content(), l.chain);
    const InteractionDef* d = w.content().interaction(l.chain);
    if (!R || !sc || !d) {
        why = "social.no_chain";
        const bool actor = l.role == "actor";
        release(w, c);
        return actor ? SocialStep::Failed : SocialStep::None;
    }
    if (l.role == "follower") return tickFollower(w, c, *R, why);
    if (l.role == "target") {
        // Held by the actor's side; a target left alone (a load, a lost
        // actor) lets go.
        Character* a = partnerOf(w, c);
        if (!a || !a->ai.social.active() || a->ai.social.partner != c.id) {
            release(w, c);
            return SocialStep::None;
        }
        // A critical need or harm breaks a long wait for the answer or the walk.
        if (unable(w, c) || ((l.phase == "approach") && !c.controller.isPlayer() && criticalNeed(w, c))) {
            endSocial(w, c, "target_interrupted");
            return SocialStep::None;
        }
        return SocialStep::Running;
    }
    // ---- the actor's side drives the pair
    if (l.phase == "broken") {
        why = l.result.empty() ? "social.broken" : l.result;
        if (l.result.rfind("no_place", 0) == 0) trace(w, c, 'C', "social.no_place", {{"action", l.chain}, {"object", sc->place}});
        Character* t = partnerOf(w, c);
        closePair(w, c, t);
        return SocialStep::Failed;
    }
    if (l.phase == "done") {
        Character* t = partnerOf(w, c);
        if (t) {
            applyEffects(w, c, *d, nullptr, t);
            fireInfluences(w, c, *d, nullptr, t);   // LR-269: the act's influence nodes, as the act tree's leaf
        }
        release(w, c);
        return SocialStep::Done;
    }
    Character* t = partnerOf(w, c);
    if (!t || unable(w, *t) || t->ai.social.partner != c.id || t->ai.social.role != "target") {
        why = "social.partner_gone";
        closePair(w, c, t);
        return SocialStep::Failed;
    }
    if (unable(w, c)) {
        why = "social.actor_unable";
        closePair(w, c, t);
        return SocialStep::Failed;
    }
    const AiConfig& cfg = w.content().config;
    if (l.phase == "ask") {
        if (w.now() < l.until) return SocialStep::Running;
        if (asksPlayer(*R, *sc, *d, c, *t)) {
            // LR-157: the player answers (answer_social; the 2D client opens the talk
            // window); the person's own mind does not answer for them.
            l.phase = t->ai.social.phase = "answer";
            l.until = t->ai.social.until = w.now() + R->playerAnswerTicks;
            trace(w, *t, 'C', "social.await_answer", {{"action", l.chain}, {"who", c.id}});
            return SocialStep::Running;
        }
        if (sc->byDefault && d->consent != "target") { // AL-73: heard, nothing to answer yes or no
            decide(w, c, *t, *R, *sc, *d, true);
            return l.phase == "done" || l.phase == "broken" ? tickSocial(w, c, why) : SocialStep::Running;
        }
        if (t->controller.isPlayer()) {
            // a player's ask of another player's person: that player answers; silence = their mind
            l.phase = t->ai.social.phase = "answer";
            l.until = t->ai.social.until = w.now() + R->answerTicks;
            trace(w, *t, 'C', "social.await_answer", {{"action", l.chain}, {"who", c.id}});
            return SocialStep::Running;
        }
        Rng r = agentRng(w.seed(), t->id, w.now(), "social:" + l.chain + ":" + std::to_string(c.id));
        decide(w, c, *t, *R, *sc, *d, r.uniform() < socialAcceptChance(w, c, *t, *d, *sc, l.tone));
        return l.phase == "done" || l.phase == "broken" ? tickSocial(w, c, why) : SocialStep::Running;
    }
    if (l.phase == "answer") {
        if (w.now() < l.until) return SocialStep::Running;
        if (asksPlayer(*R, *sc, *d, c, *t)) {
            // LR-157: no answer from the player: the asker gives up (and does not pester again soon)
            w.remember(c, MemoryEntry{0, "was_refused", {t->id}, kNone, 0.0, 0.0, "seen", 1.0});
            trace(w, c, 'C', "social.unanswered", {{"action", l.chain}, {"who", t->id}});
            why = "refused:" + l.chain + ":unanswered";
            closePair(w, c, t);
            return SocialStep::Failed;
        }
        Rng r = agentRng(w.seed(), t->id, w.now(), "social:" + l.chain + ":" + std::to_string(c.id));
        decide(w, c, *t, *R, *sc, *d, r.uniform() < socialAcceptChance(w, c, *t, *d, *sc, l.tone));
        return l.phase == "done" || l.phase == "broken" ? tickSocial(w, c, why) : SocialStep::Running;
    }
    if (l.phase == "led") {
        // LR-157: the player leads the talk; the asker waits by them while it goes on
        const bool left = !t->controller.isPlayer() || dist(c.pos, t->pos) > R->togetherM * 4;
        if (w.now() < l.until && !left) {
            if (dist(c.pos, t->pos) > R->togetherM * 1.5) stepTowards(w, c, shortOf(c.pos, t->pos, R->togetherM * 0.5), cfg.walkMPerTick);
            c.ai.fsm.dest = c.pos;
            return SocialStep::Running;
        }
        const bool circle = circleTalks(w, c); // LR-266: the circle talks on
        if (!left && !circle) {
            talkLine(w, c, *t, *sc, "farewell", "talk_bye");
            talkLine(w, *t, c, *sc, "farewell", "talk_bye");
        }
        trace(w, c, 'F', "social.done", {{"action", l.chain}, {"who", t->id}, {"led", true}});
        closePair(w, c, t);
        if (!circle) {
            leaveCircle(w, c, "talk_over", false);
            if (left) leaveCircle(w, *t, "talk_over", false);
        }
        return SocialStep::Done;
    }
    if (l.phase == "refused") {
        if (w.now() < l.until) return SocialStep::Running;
        why = "refused:" + l.chain;
        closePair(w, c, t);
        return SocialStep::Failed;
    }
    if (l.phase == "approach") {
        WorldObject* o = w.object(l.place);
        if (!o) {
            why = "social.place_gone";
            closePair(w, c, t);
            return SocialStep::Failed;
        }
        stepTowards(w, c, o->pos, cfg.walkMPerTick);
        stepTowards(w, *t, shortOf(t->pos, o->pos, R->togetherM * 0.5), cfg.walkMPerTick);
        c.ai.fsm.dest = o->pos;
        t->ai.fsm.dest = o->pos;
        if (dist(c.pos, o->pos) <= R->togetherM && dist(t->pos, o->pos) <= R->togetherM) {
            trace(w, c, 'F', "social.arrived", {{"action", l.chain}, {"object", l.place}});
            startStage(w, c, *t, *R, *sc, *d, 0);
            return SocialStep::Running;
        }
        if (w.now() >= l.until) {
            why = "social.approach_timeout";
            closePair(w, c, t);
            return SocialStep::Failed;
        }
        return SocialStep::Running;
    }
    if (l.phase == "stage") {
        if (w.now() < l.until) {
            // AL-73: one who talks to a person at work keeps by them
            if (t->ai.social.aside && dist(c.pos, t->pos) > R->togetherM * 1.5) {
                stepTowards(w, c, shortOf(c.pos, t->pos, R->togetherM * 0.5), cfg.walkMPerTick);
                c.ai.fsm.dest = c.pos;
            }
            const SocialStage& cur = sc->stages[static_cast<size_t>(l.stage)];
            const Tick beat = stageTicks(cur, *d) - (l.until - w.now());
            // LR-266: three and more talk as a circle (its host's beats)
            if (l.stage == 0 && beat > 0 && !circleTalks(w, c)) talkBeat(w, c, *t, *sc, static_cast<int>(beat));
            return SocialStep::Running;
        }
        const SocialStage& s = sc->stages[static_cast<size_t>(l.stage)];
        applyEffectList(w, c, s.eff, w.object(l.place), t, nullptr);
        if (l.stage + 1 < static_cast<int>(sc->stages.size())) {
            startStage(w, c, *t, *R, *sc, *d, l.stage + 1);
            return SocialStep::Running;
        }
        // The act itself: its catalog effects, chance, risks, witnesses (LR-204: an apology's verdict).
        applyEffects(w, c, *d, nullptr, t);
        fireInfluences(w, c, *d, nullptr, t);   // LR-269: the act's influence nodes, as the act tree's leaf
        // AL-73: a talk that fell flat (the act's chance) gets the other's reaction aloud
        if (sc->talkOnly)
            for (auto it = c.ai.trace.rbegin(); it != c.ai.trace.rend() && it->tick == w.now(); ++it)
                if (it->code == "act.outcome") {
                    if (!it->params.value("success", true)) sayFailReaction(w, *t, c, *d);
                    break;
                }
        // AL-73: a talk of some length ends with a goodbye from both (LR-204: after what came of it)
        const bool circle = circleTalks(w, c); // LR-266: the circle talks on, no goodbyes
        if (sc->talkOnly && stageTicks(sc->stages.front(), *d) >= 2 && !circle) {
            talkLine(w, c, *t, *sc, "farewell", "talk_bye");
            talkLine(w, *t, c, *sc, "farewell", t->ai.social.aside ? "talk_bye_busy" : "talk_bye");
        }
        if (d->id == "start_dialog") { // what was asked in it (ask_favor: a meal), as the plain act did
            const Plan& p = c.ai.plan;
            runConversation(w, c, *t, p.stepIndex < p.steps.size() ? p.steps[p.stepIndex].params : Json::object());
        }
        trace(w, c, 'F', "social.done", {{"action", l.chain}, {"who", t->id}});
        closePair(w, c, t);
        // LR-266: a talk of two that is over ends its circle (one with the player's person stays:
        // the talk window ends it)
        if (!circle && sc->talkOnly && !c.controller.isPlayer() && !t->controller.isPlayer() && c.ai.circle.active() &&
            c.ai.circle.host == t->ai.circle.host)
            leaveCircle(w, c, "talk_over", false);
        return SocialStep::Done;
    }
    why = "social.bad_phase:" + l.phase;
    closePair(w, c, t);
    return SocialStep::Failed;
}

void endSocial(World& w, Character& c, const std::string& why) {
    SocialLink& l = c.ai.social;
    if (!l.active()) return;
    trace(w, c, 'C', "social.broken", {{"action", l.chain}, {"why", why}});
    if (l.role == "follower") {
        release(w, c);
        return;
    }
    Character* p = partnerOf(w, c);
    if (l.role == "actor") {
        closePair(w, c, p);
        return;
    }
    // The target breaks it: the actor fails at its next tick.
    if (p && p->ai.social.active() && p->ai.social.partner == c.id && p->ai.social.role == "actor") {
        p->ai.social.phase = "broken";
        p->ai.social.result = "social.broken:" + why;
        if (WorldObject* o = w.object(p->ai.social.place); o && o->reservedBy == p->id) o->reservedBy = kNone;
        p->ai.fsm = FsmState{};
    }
    release(w, c);
}

bool answerSocial(World& w, Character& t, bool accept, std::string& why) {
    SocialLink& tl = t.ai.social;
    if (!tl.active() || tl.role != "target" || tl.phase != "answer") return why = "nothing_to_answer", false;
    Character* a = partnerOf(w, t);
    const SocialRules* R = socialRules(w.content());
    const SocialChainDef* sc = socialChain(w.content(), tl.chain);
    const InteractionDef* d = w.content().interaction(tl.chain);
    if (!a || !R || !sc || !d || a->ai.social.partner != t.id) return why = "asker_gone", false;
    trace(w, t, 'C', "social.player_answer", {{"action", tl.chain}, {"accept", accept}});
    decide(w, *a, t, *R, *sc, *d, accept);
    return true;
}

EntityId pendingInvite(const Character& c) {
    const SocialLink& l = c.ai.social;
    return l.active() && l.role == "target" && l.phase == "answer" ? l.partner : kNone;
}

EntityId ledTalkWith(const Character& c) {
    const SocialLink& l = c.ai.social;
    return l.active() && l.role == "target" && l.phase == "led" ? l.partner : kNone;
}

void keepLedTalk(World& w, Character& player) {
    const SocialRules* R = socialRules(w.content());
    Character* a = ledTalkWith(player) != kNone ? partnerOf(w, player) : nullptr;
    if (!R || !a || a->ai.social.partner != player.id || a->ai.social.phase != "led") return;
    player.ai.social.until = a->ai.social.until = std::max(a->ai.social.until, w.now() + R->playerTalkTicks);
}

bool endLedTalk(World& w, Character& player) {
    Character* a = ledTalkWith(player) != kNone ? partnerOf(w, player) : nullptr;
    if (!a || a->ai.social.partner != player.id || a->ai.social.phase != "led") return false;
    player.ai.social.until = a->ai.social.until = w.now();
    trace(w, player, 'C', "social.player_ends_talk", {{"action", a->ai.social.chain}, {"who", a->id}});
    return true;
}

std::vector<EntityId> followersOf(const World& w, EntityId leader) {
    std::vector<EntityId> out;
    for (const auto& [id, c] : w.characters()) {
        const SocialLink& l = c.ai.social.role == "follower" ? c.ai.social : c.ai.followAfter;
        if (l.active() && l.role == "follower" && l.partner == leader && c.body.alive) out.push_back(id);
    }
    return out;
}

void pullFollowers(World& w, const Character& leader) {
    const SocialRules* R = socialRules(w.content());
    if (!R) return;
    for (auto& [id, f] : w.characters()) {
        SocialLink& l = f.ai.social;
        if (!l.active() || l.role != "follower" || l.partner != leader.id || l.phase != "follow") continue;
        if (unable(w, f) || (f.controller.isPlayer() && f.ai.goal.valid())) continue;
        if (dist(f.pos, leader.pos) > R->followM && dist(f.pos, leader.pos) <= R->followLostM) {
            f.pos = shortOf(f.pos, leader.pos, R->followM);
            f.ai.fsm.dest = f.pos;
        }
    }
}

namespace {

int playerOfCmd(const Command& cmd) {
    if (cmd.args.contains("player")) return cmd.args["player"].get<int>();
    if (cmd.source.rfind("player:", 0) == 0) return std::stoi(cmd.source.substr(7));
    return 0;
}

bool handle(World& w, Command& cmd) {
    const std::string& t = cmd.type;
    if (t != "answer_social" && t != "dismiss_follower" && t != "end_talk") return false;
    Character* c = w.character(cmd.args.at("id").get<EntityId>());
    if (!c) throw std::runtime_error("no such character");
    if (!c->controller.isPlayer() || c->controller.playerId != playerOfCmd(cmd))
        throw std::runtime_error("not controlled by player");
    std::string why;
    if (t == "answer_social") {
        if (!answerSocial(w, *c, cmd.args.at("accept").get<bool>(), why)) cmd.result = "rejected:" + why;
        return true;
    }
    if (t == "end_talk") { // LR-157: the player closes a talk they lead
        if (!endLedTalk(w, *c)) cmd.result = "rejected:no_talk";
        return true;
    }
    // dismiss_follower: the leader lets one (or every) follower go; a
    // follower calling it on itself stops following.
    const EntityId only = cmd.args.value("follower", kNone);
    int n = 0;
    if (c->ai.social.role == "follower" && only == kNone) {
        endSocial(w, *c, "stopped_following");
        ++n;
    }
    for (EntityId id : followersOf(w, c->id)) {
        if (only != kNone && id != only) continue;
        Character* f = w.character(id);
        if (f->ai.social.role == "follower") endSocial(w, *f, "dismissed");
        else f->ai.followAfter = SocialLink{};
        ++n;
    }
    if (n == 0) cmd.result = "rejected:no_followers";
    return true;
}

} // namespace

void installSocial(World& w) { w.addCommandHandler(handle); }

namespace {
thread_local std::string tDutyWhy;
}

BtStatus socialDuty(World& w, Character& c) {
    tDutyWhy.clear();
    switch (tickSocial(w, c, tDutyWhy)) {
    case SocialStep::Running: return BtStatus::Running;
    case SocialStep::Done: return BtStatus::Success;
    default:
        if (tDutyWhy.empty()) tDutyWhy = "social.ended";
        return BtStatus::Failure;
    }
}

const std::string& socialDutyWhy() { return tDutyWhy; }

} // namespace lr::sim

// LR-266: the talk circle, see talk_circle.hpp.

#include "sim/talk_circle.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

#include "sim/ai.hpp"
#include "sim/character.hpp"
#include "sim/content.hpp"
#include "sim/dialogue_say.hpp"
#include "sim/social_chain.hpp"
#include "sim/social_talk.hpp"
#include "sim/world.hpp"

namespace lr::sim {

using namespace social_detail;

namespace {

// LR-316: the small hours (late_hours)
bool lateNight(const World& w, const CircleRules& R) {
    const int h = static_cast<int>((w.now() % kTicksPerDay) * 24 / kTicksPerDay);
    return R.lateFrom > R.lateTo ? (h >= R.lateFrom || h < R.lateTo) : (h >= R.lateFrom && h < R.lateTo);
}


const SocialChainDef* talkOf(const World& w, const CircleRules& R) { return socialChain(w.content(), R.chain); }

double relOf(const Character& who, EntityId toward, const char* axis) {
    const auto it = who.relations.find(toward);
    return it == who.relations.end() ? 0.0 : it->second.get(axis);
}

double traitSum(const Character& c, const std::map<std::string, double>& m) {
    double s = 0.0;
    for (const auto& [t, k] : m)
        if (c.hasTrait(t)) s += k;
    return s;
}

// a weighted pick: the index, -1 when every weight is 0
int pick(const std::vector<double>& wts, double u) {
    double sum = 0.0;
    for (double x : wts) sum += std::max(0.0, x);
    if (sum <= 0.0) return -1;
    double at = u * sum;
    for (size_t i = 0; i < wts.size(); ++i) {
        at -= std::max(0.0, wts[i]);
        if (at < 0.0) return static_cast<int>(i);
    }
    return static_cast<int>(wts.size()) - 1;
}

Character* hostOf(World& w, const Character& c) {
    if (!c.ai.circle.active()) return nullptr;
    Character* h = w.character(c.ai.circle.host);
    return h && h->ai.circle.host == h->id ? h : nullptr;
}

// every member's copy of the circle's state goes to the new host
void rehost(World& w, EntityId from, Character& to) {
    Character* old = w.character(from);
    TalkSeat state = old ? old->ai.circle : TalkSeat{};
    for (auto& [id, c] : w.characters())
        if (c.ai.circle.host == from) c.ai.circle.host = to.id;
    const Tick joined = to.ai.circle.joined, spoke = to.ai.circle.lastSpoke;
    to.ai.circle = state;
    to.ai.circle.host = to.id;
    to.ai.circle.joined = joined;
    to.ai.circle.lastSpoke = spoke;
}

void traceAll(World& w, EntityId host, const std::string& code, const Json& params) {
    for (Character* m : circleMembers(w, host)) trace(w, *m, 'S', code, params);
}

// an NPC member leaves the talk: its mind takes over at once
void freeBody(World& w, Character& c) {
    if (c.controller.isPlayer()) return;
    if (!c.ai.social.active()) c.ai.fsm = FsmState{};
    c.ai.nextThink = w.now();
}

// can `c` be drawn into a talk now (a passer-by, one called in)
bool joinable(const World& w, const Character& c) {
    if (c.isAnimal() || !c.body.alive || unable(w, c)) return false;
    if (c.ai.circle.active() || c.ai.social.active()) return false;
    const std::string& st = c.ai.fsm.state;
    return st == "Idle" || st == "Talk" || w.content().fsmInterruptible(st);
}

// how a member takes a line of `speaker`: agree | frown | "" (LR-261 is to choose this by Utility)
std::string reactionOf(const CircleRules& R, const Character& o, const Character& speaker) {
    const double aff = relOf(o, speaker.id, "affinity"), enm = relOf(o, speaker.id, "enmity");
    if (aff <= R.frownAffinity || enm >= R.frownEnmity) return "frown";
    if (aff >= R.agreeAffinity || (o.status.family != kNone && o.status.family == speaker.status.family)) return "agree";
    return "";
}

// the speaker's newest line of this tick (to mark it said to all)
TraceEntry* newestLine(Character& c, Tick now) {
    for (auto it = c.ai.trace.rbegin(); it != c.ai.trace.rend() && it->tick == now; ++it)
        if (it->code == "say.line" && it->params.value("speaker", kNone) == c.id) return &*it;
    return nullptr;
}

// the speaker tells the player's person a thing (no answer for them: the player answers)
void tellPlayer(World& w, Character& speaker, Character& player, const SocialChainDef& sc) {
    std::vector<MenuTopic> topics = dialogueTopics(w, speaker, player, 1);
    talkLine(w, speaker, player, sc, "inform", "talk_body", topics.empty() ? nullptr : &topics.front());
}

void tryJoins(World& w, Character& host, const CircleRules& R) {
    std::vector<Character*> ms = circleMembers(w, host.id);
    if (static_cast<int>(ms.size()) >= R.maxMembers) return;
    const Vec2 mid = circleMiddle(w, host.id);
    std::vector<EntityId> near;
    for (const auto& [id, c] : w.characters())
        if (!c.controller.isPlayer() && dist(c.pos, mid) <= R.joinRadiusM && joinable(w, c)) near.push_back(id);
    for (EntityId id : near) {
        if (static_cast<int>(circleMembers(w, host.id).size()) >= R.maxMembers) break;
        Character* c = w.character(id);
        Rng r = agentRng(w.seed(), id, w.now(), "circle:join:" + std::to_string(host.id));
        if (r.uniform() < joinChance(w, *c, host.id)) joinCircle(w, *c, host.id, "passing");
    }
}

// the host's beat: who goes, who comes, who speaks
void hostTick(World& w, Character& host, const CircleRules& R) {
    TalkSeat& H = host.ai.circle;
    // members whose patience ran out go (a chain in progress finishes first)
    for (Character* m : circleMembers(w, host.id)) {
        if (m->controller.isPlayer() || m->ai.social.active()) continue;
        const double patience = (static_cast<double>(R.patience) + traitSum(*m, R.patienceTraits)) * (lateNight(w, R) ? R.latePatience : 1.0);
        if (static_cast<double>(w.now() - m->ai.circle.joined) < patience) continue;
        Rng r = agentRng(w.seed(), m->id, w.now(), "circle:leave");
        if (r.uniform() < R.leaveChance) leaveCircle(w, *m, "patience", true);
    }
    Character* h = w.character(host.id);
    if (!h || h->ai.circle.host != h->id) return; // the host itself went: the new one goes on next tick
    std::vector<Character*> ms = circleMembers(w, host.id);
    if (ms.size() < 2) return;
    if (w.now() >= H.nextJoin) {
        H.nextJoin = w.now() + std::max<Tick>(1, R.joinEvery);
        tryJoins(w, host, R);
        ms = circleMembers(w, host.id);
    }
    // a line to the player's person waits for the player a while
    if (H.awaiting != kNone) {
        if (w.now() - H.awaitSince < R.playerAnswerTicks) return;
        H.awaiting = kNone;
    }
    bool player = false;
    for (Character* m : ms) player = player || m->controller.isPlayer();
    // two talking: the chain's own beats (or the talk window) carry it
    if (ms.size() == 2) {
        if (player) return;
        for (Character* m : ms)
            if (m->ai.social.active()) return;
    }
    // a talk chain of a pair in the circle gives its beats to the circle (circleTalks)
    circleExchange(w, host.id);
}

} // namespace

const CircleRules* circleRules(const World& w) {
    const SocialRules* R = socialRules(w.content());
    return R && R->circle.on ? &R->circle : nullptr;
}

std::vector<Character*> circleMembers(World& w, EntityId host) {
    std::vector<Character*> out;
    if (host == kNone) return out;
    for (auto& [id, c] : w.characters())
        if (c.ai.circle.host == host && c.body.alive) out.push_back(&c);
    std::stable_sort(out.begin(), out.end(), [host](const Character* a, const Character* b) {
        if ((a->id == host) != (b->id == host)) return a->id == host;
        return a->ai.circle.joined < b->ai.circle.joined;
    });
    return out;
}

std::vector<const Character*> circleMembers(const World& w, EntityId host) {
    std::vector<const Character*> out;
    for (Character* c : circleMembers(const_cast<World&>(w), host)) out.push_back(c);
    return out;
}

Vec2 circleMiddle(const World& w, EntityId host) {
    Vec2 m{0, 0};
    const auto ms = circleMembers(w, host);
    if (ms.empty()) return m;
    for (const Character* c : ms) {
        m.x += c->pos.x;
        m.y += c->pos.y;
    }
    m.x /= static_cast<double>(ms.size());
    m.y /= static_cast<double>(ms.size());
    return m;
}

std::string circleReaction(const World& w, const Character& o, const Character& speaker) {
    const CircleRules* R = circleRules(w);
    return R ? reactionOf(*R, o, speaker) : std::string();
}

bool circleTalks(const World& w, const Character& c) {
    return c.ai.circle.active() && circleMembers(w, c.ai.circle.host).size() >= 3;
}

double joinChance(const World& w, const Character& c, EntityId host, bool invited) {
    const CircleRules* R = circleRules(w);
    if (!R) return 0.0;
    const auto ms = circleMembers(w, host);
    if (ms.empty()) return 0.0;
    double fam = 0.0, aff = 0.0;
    for (const Character* m : ms) {
        fam += relOf(c, m->id, "familiarity");
        aff += relOf(c, m->id, "affinity");
    }
    fam /= static_cast<double>(ms.size());
    aff /= static_cast<double>(ms.size());
    double p = R->joinBase + R->joinFamiliarity * fam + R->joinAffinity * aff + R->joinMood * c.mood(w.now()) +
               traitSum(c, R->joinTraits);
    if (c.ai.fsm.state == "Idle" && (!c.ai.goal.valid() || c.ai.goal.id == "idle")) p += R->joinIdle;
    if (invited) p += 0.35 + R->joinIdle;
    if (!invited && lateNight(w, *R)) p *= R->lateJoin;   // LR-316
    return std::clamp(p, 0.0, invited ? 0.95 : R->joinMax);
}

bool joinCircle(World& w, Character& c, EntityId host, const std::string& why) {
    const CircleRules* R = circleRules(w);
    Character* h = w.character(host);
    if (!R || !h || h->ai.circle.host != host || c.id == host) return false;
    if (c.ai.circle.host == host) return true;
    if (c.ai.circle.active()) leaveCircle(w, c, "joins_other", false);
    if (!c.controller.isPlayer()) {
        // a talk of a circle or a chain is not broken off; any other act is, a "Talk" act at a
        // thing (stories by the fire) too, or the step into the ring would leave it out of reach
        const bool talking = c.ai.fsm.state == "Talk" && (c.ai.fsm.interaction == R->chain || c.ai.social.active());
        if (c.ai.fsm.state != "Idle" && !talking) abortAction(w, c, "circle:join");
        releaseReservations(w, c);
    }
    c.ai.circle = TalkSeat{};
    c.ai.circle.host = host;
    c.ai.circle.joined = w.now();
    // a step into the ring
    const Vec2 mid = circleMiddle(w, host);
    if (!c.controller.isPlayer() && dist(c.pos, mid) > R->ringM) c.pos = shortOf(c.pos, mid, R->ringM);
    traceAll(w, host, "circle.join", {{"who", c.id}, {"why", why}, {"host", host}});
    // hello to the one they know best there
    if (const SocialChainDef* sc = talkOf(w, *R); sc && !c.controller.isPlayer()) {
        Character* best = nullptr;
        double bf = -1e9;
        for (Character* m : circleMembers(w, host))
            if (m != &c && relOf(c, m->id, "familiarity") > bf) {
                bf = relOf(c, m->id, "familiarity");
                best = m;
            }
        if (best) {
            talkLine(w, c, *best, *sc, "greet", "talk_open");
            circleHeard(w, host);
        }
    }
    return true;
}

void leaveCircle(World& w, Character& c, const std::string& why, bool bye) {
    if (!c.ai.circle.active()) return;
    const EntityId host = c.ai.circle.host;
    const CircleRules* R = circleRules(w);
    std::vector<Character*> ms = circleMembers(w, host);
    if (bye && R && c.body.alive && ms.size() >= 2)
        if (const SocialChainDef* sc = talkOf(w, *R)) {
            Character* to = nullptr;
            for (Character* m : ms)
                if (m != &c && (!to || dist(m->pos, c.pos) < dist(to->pos, c.pos))) to = m;
            if (to) {
                talkLine(w, c, *to, *sc, "farewell", "talk_bye");
                circleHeard(w, host);
            }
        }
    traceAll(w, host, "circle.leave", {{"who", c.id}, {"why", why}, {"host", host}});
    const bool wasHost = c.id == host;
    TalkSeat state = c.ai.circle;
    c.ai.circle = TalkSeat{};
    freeBody(w, c);
    std::vector<Character*> rest;
    for (Character* m : ms)
        if (m != &c) rest.push_back(m);
    if (rest.size() < 2) { // the talk is over
        for (Character* m : rest) {
            trace(w, *m, 'S', "circle.end", {{"host", host}});
            m->ai.circle = TalkSeat{};
            freeBody(w, *m);
        }
        return;
    }
    if (wasHost) {
        // the next host: the first NPC to have come, else the first
        Character* next = rest.front();
        for (Character* m : rest)
            if (!m->controller.isPlayer()) {
                next = m;
                break;
            }
        c.ai.circle = state; // rehost reads the state from the old host
        rehost(w, host, *next);
        c.ai.circle = TalkSeat{};
    }
    // the one who left is no one's to answer
    if (Character* h = w.character(rest.front()->ai.circle.host); h && h->ai.circle.awaiting == c.id)
        h->ai.circle.awaiting = kNone;
}

bool formCircle(World& w, Character& a, Character& b) {
    const CircleRules* R = circleRules(w);
    if (!R || &a == &b || a.isAnimal() || b.isAnimal()) return false;
    if (a.ai.circle.active() && a.ai.circle.host == b.ai.circle.host) return true;
    if (b.ai.circle.active()) return joinCircle(w, a, b.ai.circle.host, "talks_to:" + std::to_string(b.id));
    if (a.ai.circle.active()) return joinCircle(w, b, a.ai.circle.host, "talked_to:" + std::to_string(a.id));
    a.ai.circle = TalkSeat{};
    a.ai.circle.host = a.id;
    a.ai.circle.joined = w.now();
    a.ai.circle.nextJoin = w.now() + std::max<Tick>(1, R->joinEvery);
    b.ai.circle = TalkSeat{};
    b.ai.circle.host = a.id;
    b.ai.circle.joined = w.now();
    traceAll(w, a.id, "circle.form", {{"who", b.id}, {"host", a.id}});
    return true;
}

bool tickCircle(World& w, Character& c) {
    if (!c.ai.circle.active()) return false;
    const CircleRules* R = circleRules(w);
    Character* host = hostOf(w, c);
    if (!R || !host) {
        c.ai.circle = TalkSeat{};
        return false;
    }
    if (unable(w, c)) {
        leaveCircle(w, c, "unable", false);
        return false;
    }
    const Vec2 mid = circleMiddle(w, host->id);
    if (dist(c.pos, mid) > R->leaveM) { // walked off (the player's WASD) or carried off
        leaveCircle(w, c, "walked_off", false);
        return false;
    }
    if (c.controller.isPlayer()) {
        if (c.id == host->id) hostTick(w, c, *R);
        return false;
    }
    if (criticalNeed(w, c)) {
        leaveCircle(w, c, "need", true);
        return false;
    }
    if (c.ai.social.active()) { // a chain in progress holds it (and drives the pair); the host still looks about
        if (c.id == host->id) hostTick(w, c, *R);
        return false;
    }
    if (dist(c.pos, mid) > R->ringM * 1.5) stepTowards(w, c, shortOf(c.pos, mid, R->ringM), w.content().config.walkMPerTick);
    const TalkSeat& H = host->ai.circle;
    // the last speaker, while still in the circle (one who just walked off is not looked at)
    const Character* sp = H.lastSpeaker != kNone ? w.character(H.lastSpeaker) : nullptr;
    const bool seated = sp && sp->ai.circle.active() && sp->ai.circle.host == host->id;
    const EntityId face = seated && H.lastSpeaker != c.id ? H.lastSpeaker : host->id;
    show(c, "Talk", R->chain, face == c.id ? kNone : face, H.lastSpeaker == c.id ? "talk" : "social_listen", 1, w.now());
    if (c.id == host->id) hostTick(w, c, *R);
    return true;
}

bool circleExchange(World& w, EntityId hostId, EntityId noTo) {
    const CircleRules* R = circleRules(w);
    Character* host = w.character(hostId);
    if (!R || !host || host->ai.circle.host != hostId) return false;
    const SocialChainDef* sc = talkOf(w, *R);
    if (!sc) return false;
    TalkSeat& H = host->ai.circle;
    std::vector<Character*> ms = circleMembers(w, hostId);
    if (ms.size() < 2) return false;
    Rng r = agentRng(w.seed(), hostId, w.now(), "circle:beat:" + std::to_string(H.beats));
    // who speaks: an NPC free to talk
    std::vector<Character*> can;
    std::vector<double> wts;
    for (Character* m : ms) {
        if (m->controller.isPlayer() || unable(w, *m)) continue;
        if (m->ai.social.active() && !circleTalks(w, *m)) continue;
        double x = R->speakBase + traitSum(*m, R->speakTraits);
        if (m->id == H.lastSpeaker) x *= R->justSpoke;
        can.push_back(m);
        wts.push_back(x);
    }
    const int si = pick(wts, r.uniform());
    if (si < 0) return false;
    Character& sp = *can[static_cast<size_t>(si)];
    // whom: each of the others, or all of them
    std::vector<Character*> to;
    std::vector<double> tw;
    for (Character* m : ms) {
        if (m == &sp || m->id == noTo) continue;
        double x = R->addrBase + R->addrFamiliarity * relOf(sp, m->id, "familiarity") +
                   R->addrAffinity * std::max(0.0, relOf(sp, m->id, "affinity"));
        if (m->controller.isPlayer()) x = std::max(x, R->toPlayer);
        else if (!dialogueTopics(w, sp, *m, 1).empty()) x += R->addrTopic;
        to.push_back(m);
        tw.push_back(x);
    }
    const int ti = pick(tw, r.uniform());
    if (ti < 0) return false;
    Character& li = *to[static_cast<size_t>(ti)];
    const bool all = ms.size() >= 3 && r.uniform() < R->toAll;
    const int beat = 2 * (H.beats % 4);
    if (li.controller.isPlayer()) {
        tellPlayer(w, sp, li, *sc);
        if (!all) {
            H.awaiting = li.id;
            H.awaitSince = w.now();
        }
    } else {
        talkBeat(w, sp, li, *sc, beat);
        li.ai.circle.lastSpoke = w.now();
    }
    if (all)
        if (TraceEntry* e = newestLine(sp, w.now())) e->params["to_all"] = true;
    sp.ai.circle.lastSpoke = w.now();
    H.lastSpeaker = sp.id;
    H.lastTo = all ? kNone : li.id;
    ++H.beats;
    circleHeard(w, hostId);
    return true;
}

void circleHeard(World& w, EntityId hostId) {
    const CircleRules* R = circleRules(w);
    if (!R) return;
    std::vector<Character*> ms = circleMembers(w, hostId);
    if (ms.size() < 2) return;
    std::set<EntityId> in;
    for (Character* m : ms) in.insert(m->id);
    for (Character* sp : ms) {
        auto& tr = sp->ai.trace;
        // the newest lines first, as far back as the speaker has been in the circle
        std::vector<size_t> idx;
        for (size_t k = tr.size(), seen = 0; k-- > 0 && seen < 24; ++seen) {
            const TraceEntry& e = tr[k];
            if (e.tick < sp->ai.circle.joined) break;
            if (e.code != "say.line" || e.params.value("speaker", kNone) != sp->id || e.params.contains("circle")) continue;
            if (!in.count(e.params.value("listener", kNone))) continue;
            idx.push_back(k);
        }
        std::reverse(idx.begin(), idx.end());
        for (size_t k : idx) {
            Json& p = sp->ai.trace[k].params;
            const EntityId li = p.value("listener", kNone);
            const Tick tick = sp->ai.trace[k].tick;
            p["circle"] = hostId;
            // the others take it: a reaction now and then (not the player's: theirs is their own)
            Json reacts = Json::array();
            for (Character* o : ms) {
                if (o == sp || o->controller.isPlayer() || unable(w, *o)) continue;
                Rng r = agentRng(w.seed(), o->id, tick, "circle:react:" + p.value("key", std::string()));
                if (r.uniform() >= R->reactChance) continue;
                const std::string kind = reactionOf(*R, *o, *sp);
                if (kind.empty()) continue;
                const auto sh = R->reactShift.find(kind);
                if (sh != R->reactShift.end()) {
                    Relation& rel = o->relations[sp->id];
                    rel.affinity = std::clamp(rel.affinity + sh->second, -1.0, 1.0);
                }
                reacts.push_back({{"who", o->id}, {"kind", kind}});
                if (o->ai.social.active() == false && !o->controller.isPlayer())
                    o->ai.fsm.anim = kind == "agree" ? "social_agree" : "social_frown";
            }
            if (!reacts.empty()) p["reacts"] = reacts;
            const Json heard = p;
            // the listener's own copy gets the same marks
            if (Character* lc = w.character(li))
                for (auto it = lc->ai.trace.rbegin(); it != lc->ai.trace.rend() && it->tick >= tick; ++it)
                    if (it->tick == tick && it->code == "say.line" && it->params.value("speaker", kNone) == sp->id &&
                        it->params.value("key", std::string()) == p.value("key", std::string()) && !it->params.contains("circle")) {
                        it->params = heard;
                        break;
                    }
            for (Character* o : ms) {
                if (o == sp || o->id == li) continue;
                Json q = heard;
                q["overheard"] = true;
                trace(w, *o, 'S', "say.line", q);
            }
        }
    }
}

void circleAfterPlayerLine(World& w, Character& player, Character& to, bool toAll) {
    const CircleRules* R = circleRules(w);
    if (!R) return;
    if (!player.ai.circle.active() || player.ai.circle.host != to.ai.circle.host) {
        if (!formCircle(w, player, to)) return;
    }
    Character* host = hostOf(w, player);
    if (!host) return;
    const EntityId hostId = host->id;
    TalkSeat& H = host->ai.circle;
    if (H.awaiting == player.id) H.awaiting = kNone;
    if (toAll)
        if (TraceEntry* e = newestLine(player, w.now())) e->params["to_all"] = true;
    player.ai.circle.lastSpoke = w.now();
    H.lastSpeaker = player.id;
    H.lastTo = toAll ? kNone : to.id;
    circleHeard(w, hostId);
    const SocialChainDef* sc = talkOf(w, *R);
    if (!sc || to.controller.isPlayer() || unable(w, to)) return;
    // the one spoken to answers (a question was answered already)
    bool answered = false;
    for (auto it = to.ai.trace.rbegin(); it != to.ai.trace.rend() && it->tick == w.now(); ++it)
        if (it->code == "say.line" && it->params.value("speaker", kNone) == to.id &&
            it->params.value("listener", kNone) == player.id)
            answered = true;
    if (!answered) talkLine(w, to, player, *sc, "inform", "talk_reply");
    to.ai.circle.lastSpoke = w.now();
    host = w.character(hostId);
    if (!host || host->ai.circle.host != hostId) return;
    host->ai.circle.lastSpeaker = to.id;
    host->ai.circle.lastTo = player.id;
    circleHeard(w, hostId);
    // another may speak up (to anyone but the player: they just spoke)
    if (circleMembers(w, hostId).size() >= 3) {
        Rng r = agentRng(w.seed(), player.id, w.now(), "circle:follow_up:" + std::to_string(host->ai.circle.beats));
        if (r.uniform() < R->playerFollowUp) circleExchange(w, hostId, player.id);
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
    if (t != "circle_join" && t != "circle_listen" && t != "circle_invite" && t != "circle_leave" && t != "circle_aside")
        return false;
    Character* me = w.character(cmd.args.at("id").get<EntityId>());
    if (!me) throw std::runtime_error("no such character");
    if (!me->controller.isPlayer() || me->controller.playerId != playerOfCmd(cmd))
        throw std::runtime_error("not controlled by player");
    const CircleRules* R = circleRules(w);
    if (!R) return cmd.result = "rejected:no_circles", true;
    auto other = [&](const char* key) -> Character* {
        Character* o = w.character(cmd.args.value(key, kNone));
        return o && o != me && !o->isAnimal() && o->body.alive ? o : nullptr;
    };
    if (t == "circle_join") {
        Character* with = other("with");
        if (!with) return cmd.result = "rejected:no_person", true;
        if (dist(me->pos, with->pos) > std::max(R->joinRadiusM, w.content().config.talkRangeM))
            return cmd.result = "rejected:out_of_range", true;
        if (!formCircle(w, *me, *with)) cmd.result = "rejected:cannot";
        return true;
    }
    Character* host = hostOf(w, *me);
    if (!host) return cmd.result = "rejected:no_circle", true;
    const EntityId hostId = host->id;
    if (t == "circle_listen") { // let them talk on: one exchange, not to me
        host->ai.circle.awaiting = kNone;
        trace(w, *me, 'C', "circle.listen", {{"host", hostId}});
        if (!circleExchange(w, hostId, me->id)) cmd.result = "rejected:nobody_speaks";
        return true;
    }
    if (t == "circle_leave") {
        leaveCircle(w, *me, "player", true);
        return true;
    }
    if (t == "circle_invite") {
        Character* who = other("who");
        if (!who || who->controller.isPlayer()) return cmd.result = "rejected:no_person", true;
        if (dist(who->pos, circleMiddle(w, hostId)) > std::max(R->joinRadiusM, w.content().config.talkRangeM))
            return cmd.result = "rejected:out_of_range", true;
        if (!joinable(w, *who)) return cmd.result = "rejected:busy", true;
        Rng r = agentRng(w.seed(), who->id, w.now(), "circle:invite:" + std::to_string(me->id));
        trace(w, *me, 'C', "circle.invite", {{"who", who->id}});
        if (r.uniform() < joinChance(w, *who, hostId, true)) joinCircle(w, *who, hostId, "invited:" + std::to_string(me->id));
        else {
            sayRefusal(w, *who, *me, "busy", "interaction." + R->chain + ".name");
            cmd.result = "refused";
        }
        return true;
    }
    // circle_aside: me and one of the circle step aside, a talk of two
    Character* with = other("with");
    if (!with || with->ai.circle.host != hostId) return cmd.result = "rejected:not_in_circle", true;
    leaveCircle(w, *with, "aside", false);
    leaveCircle(w, *me, "aside", false);
    if (!formCircle(w, *me, *with)) cmd.result = "rejected:cannot";
    else trace(w, *me, 'C', "circle.aside", {{"who", with->id}});
    return true;
}

} // namespace

void installCircle(World& w) { w.addCommandHandler(handle); }

} // namespace lr::sim

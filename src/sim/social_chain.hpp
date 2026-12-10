#pragma once
// Social chains (AL-40, content/ai/social_chains.json), as in The Sims: an act
// one person does to another that the other answers with an act of their own.
// The actor asks, the target listens and decides (its relation to the actor,
// mood, needs, traits, kinship, the player's tone), then either refuses or
// both play their side of the act - in place or at a place they walk to
// together (a bed). An accepted invitation (`follow`) makes the target follow
// the actor - an NPC's plan or a player's WASD - and join what the leader does.
//
// The pair is driven from the actor's tick; the target's own mind is paused
// (its plan keeps its position and resumes afterwards). Everything is
// deterministic (agentRng) and every step leaves a trace code (trace.social.*).

#include <map>
#include <string>
#include <vector>

#include "sim/rules.hpp"

namespace lr::sim {

class World;
struct Character;
struct Content;
struct InteractionDef;

struct SocialAccept {
    double base = 0.3, kin = 0.0, spouse = 0.0, mood = 0.0, min = 0.02, max = 0.97;
    std::map<std::string, double> rel;    // * the target's relation axis toward the actor
    std::map<std::string, double> needs;  // * (1 - the target's need)
    std::map<std::string, double> traits; // + when the target has the trait
};

struct SocialStage {
    std::string state = "Interact"; // FSM state both sides show
    std::string anim, actorAnim, targetAnim;
    Tick ticks = 0;                 // 0 = the act's duration
    std::vector<Effect> eff;        // at the end of the stage (t. = the target)
};

struct SocialChainDef {
    std::string id; // = the catalog act
    SocialAccept accept;
    std::vector<std::string> forbid; // close_kin | child
    double minFamiliarity = -1.0;
    std::string place;               // object type the pair goes to, "" = where they stand
    std::vector<Effect> onRefuse;    // actor = the asker, t. = the one who refused
    std::vector<Effect> onAccept;
    std::vector<SocialStage> stages;
    bool follow = false;
    Tick followTicks = 36, playerLeaderTicks = 72;
    std::string joinMoodlet;
    // AL-73: a talk (every stage is "Talk"): the lines the pair says, by
    // group (social_chains.json talk.groups); a busy listener answers over
    // its work instead of dropping it.
    std::string talk;
    bool talkOnly = false;
    // A talk act with no chain of its own (talk.default): no question of
    // its own - an act the target consents to (consent: target) is asked as
    // the catalog asks it, any other is simply heard.
    bool byDefault = false;
    bool playerOnly = false; // LR-274: a consent act without a chain of its own: a chain only to ask the player
};

// LR-266: the talk circle (social_chains.json "circle"): several people talking
// together, see talk_circle.hpp.
struct CircleRules {
    bool on = false;            // the block is there
    Tick joinEvery = 1;         // how often the host looks for passers-by
    double joinRadiusM = 8.0;   // how near a passer-by must be to join
    double ringM = 1.6;         // how far from the middle the members stand
    double leaveM = 12.0;       // a member this far from the middle has left
    int maxMembers = 6;
    // the chance a passer-by joins: base + familiarity/affinity (mean over the members) +
    // idle (has nothing to do) + mood + traits, clamped to max
    double joinBase = 0.05, joinFamiliarity = 0.3, joinAffinity = 0.2, joinIdle = 0.15, joinMood = 0.05,
           joinMax = 0.6;
    std::map<std::string, double> joinTraits;
    // LR-316: deep in the night (late_hours [from, to)) few join (late.join x the chance) and the
    // members tire soon (late.patience x their patience): no crowds chatting at three in the morning
    int lateFrom = 23, lateTo = 5;
    double lateJoin = 0.1, latePatience = 0.3;
    // a member goes after its patience (+ traits) with this chance a beat, at once on a critical need
    Tick patience = 6;
    std::map<std::string, double> patienceTraits; // ticks more / fewer
    double leaveChance = 0.25;
    // who speaks next: base + traits, x justSpoke for the one who spoke last; the player's
    // person is spoken to with weight toPlayer
    double speakBase = 1.0, justSpoke = 0.3, toPlayer = 0.6;
    std::map<std::string, double> speakTraits;
    // whom: familiarity + affinity of the speaker toward each, a thing to tell them; all of them with toAll
    double toAll = 0.2, addrFamiliarity = 1.0, addrAffinity = 0.5, addrTopic = 1.0, addrBase = 0.2;
    // what the others do when a line is said: react with this chance; agree when they like the
    // speaker this much, frown when they dislike them (affinity) or hold enmity; the relation moves by shift
    double reactChance = 0.6, agreeAffinity = 0.15, frownAffinity = -0.1, frownEnmity = 0.2;
    std::map<std::string, double> reactShift; // agree | frown -> affinity toward the speaker
    // after the player's line to one in the circle: the chance another speaks up too
    double playerFollowUp = 0.5;
    Tick playerAnswerTicks = 6; // the circle waits that long for the player's answer, then talks on
    std::string chain = "chat"; // the talk whose lines the circle says (social_chains / talk.default)
};

struct SocialRules {
    Tick askTicks = 1, refuseTicks = 1, answerTicks = 6, approachMaxTicks = 12, refusedCooldown = 36;
    // LR-157: an NPC's ask of the player's person waits for the player (no answer by
    // the person's own mind); unanswered that long, the asker gives up. A talk the
    // player took up is led by the player (the talk window), the asker waiting by them
    // while the player keeps it going.
    Tick playerAnswerTicks = 36, playerTalkTicks = 36;
    std::vector<std::string> playerInviteSkip; // talk groups only heard, never asked (an insult)
    double placeRadiusM = 1500.0, togetherM = 2.0, followM = 2.5, followLostM = 1500.0, followSpeedMult = 1.2,
           joinRadiusM = 40.0;
    std::string askAnim = "social_ask", listenAnim = "social_listen", refuseAnim = "social_refuse",
                rejectedAnim = "social_rejected";
    std::map<std::string, SocialChainDef> chains;
    std::map<std::string, std::string> talkGroups; // meaning -> line group (talk.groups)
    std::vector<std::string> asideStates;          // a target in these talks over its work
    CircleRules circle;                            // LR-266
};

// Loaded once per content directory; nullptr without the file. Throws on a
// chain that names an unknown act or an act that does not target a person.
const SocialRules* socialRules(const Content& c);
// The chain of an act, nullptr when the act is done the plain way.
const SocialChainDef* socialChain(const Content& c, const std::string& act);

// Why the target cannot be asked at all now ("" = it can): forbid rules,
// a stranger, the target busy (non-interruptible, fighting, down, captive,
// already in another chain).
std::string socialBlock(const World& w, const Character& actor, const Character& target, const SocialChainDef& sc);
// The chance the target says yes (what the interaction wheel shows).
double socialAcceptChance(const World& w, const Character& actor, const Character& target, const InteractionDef& d,
                          const SocialChainDef& sc, const std::string& tone);

// The actor starts asking (the act's FSM start). False + why when the chain
// cannot start (blocked); a refusal later is a Failed tick.
bool beginSocial(World& w, Character& actor, Character& target, const InteractionDef& d, std::string& why);

enum class SocialStep {
    None,    // not in a chain (or a player follower left to the player): think as usual
    Running, // the chain holds the body this tick
    Done,    // the actor's act is done (accepted and played out)
    Failed   // the actor's act failed: refused, broken, no place (why)
};
SocialStep tickSocial(World& w, Character& c, std::string& why);
// LR-269: the leaf duty:social of the actor's tree (bt.json "social"): tickSocial of the actor's
// side, Running/Success/Failure; socialDutyWhy() names the last failure for the plan's replan.
enum class BtStatus;
BtStatus socialDuty(World& w, Character& c);
const std::string& socialDutyWhy();

// Breaks the chain `c` is in (both sides). The actor side, when it is the
// partner, fails with `why` at its next tick.
void endSocial(World& w, Character& c, const std::string& why);
// A player's answer to an NPC's ask (the "answer_social" command).
bool answerSocial(World& w, Character& target, bool accept, std::string& why);
// LR-157: who asks the player's person and waits for the answer (kNone: nobody),
// who talks with them in a talk the player leads (kNone: none).
EntityId pendingInvite(const Character& c);
EntityId ledTalkWith(const Character& c);
// The player said something in the led talk: it goes on (the asker waits longer).
void keepLedTalk(World& w, Character& player);
// The player closes the led talk: goodbyes at the next tick.
bool endLedTalk(World& w, Character& player);
// Moves the followers of `leader` after it (the player's steer/WASD).
void pullFollowers(World& w, const Character& leader);
std::vector<EntityId> followersOf(const World& w, EntityId leader);

// Commands: answer_social {id, accept}, dismiss_follower {id, follower?}, end_talk {id} (LR-157).
void installSocial(World& w);

} // namespace lr::sim

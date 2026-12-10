#pragma once
// LR-337: messengers (content/ai/messengers.json). A message is word of one fact of the
// registry of truth (World::facts) with an addressee: a rumour object (LR-262, rumors.hpp)
// sent on purpose. A letter (written: the sender knows letters) or a spoken word (an errand
// told to the carrier), carried by the sender, a person, a hired courier, a trained bird
// (taming.hpp, command carry_message) or a caravan. An errand may ask the addressee to do
// something (an act, at a target): an NPC addressee takes it up, the player's person only
// learns of it.
//
// On the way (one day a pass, LOD: no walking is simulated) a message may be lost (the
// carrier's kind: a bird is lost more often than a courier), intercepted (by the one with
// most enmity toward the sender or the addressee, else road robbers: they read it, and keep
// it or let it go on with a broken seal) or read by its carrier (a spoken word always; a
// sealed letter by chance). Every reading is a retelling of the fact (recordRetelling) and
// a memory of the reader; the delivery is a retelling from the sender to the addressee.
//
// The sandbox uses it itself: when a death, a wedding... (chronicle types in data) befalls
// one whose kin live in another settlement, the household sends them word.
// Deterministic; state in World::moduleState("messages").

#include <map>
#include <string>
#include <vector>

#include "sim/core.hpp"

namespace lr::sim {

class World;
struct Character;
struct Content;

struct MessageRules {
    bool on = true;
    struct Carrier {
        double kmDay = 30.0;
        double loseDaily = 0.0;
        double interceptDaily = 0.0;
        double readsLetter = 0.0;  // the carrier opens a sealed letter (a day)
        double conf = 1.0;         // how true a spoken word arrives
        double maxKm = 0.0;        // 0 = any distance
        bool letterOnly = false;
        bool needsPerson = false;  // a carrier person must be named
        std::string needsCommand;  // a beast carrier must know this (taming.hpp)
        int fee = 0;               // coin paid by the sender
    };
    std::map<std::string, Carrier> carriers;
    std::string letterKnowledge = "literacy";
    double interceptKeeps = 0.5;     // the interceptor keeps it (else it goes on)
    double sealBrokenSeen = 0.7;     // the addressee sees the seal was broken
    std::string interceptPred = "intercepted_message";
    std::map<std::string, std::string> memory = {{"received", "message_received"}, {"read", "read_message"},
                                                 {"seal_broken", "message_tampered"}, {"carried", "carried_message"}};
    // NPCs
    std::vector<std::string> newsChronicle = {"death", "wedding"};
    double newsChance = 0.6;
    int newsMaxKin = 2;
    double askPriority = 0.5;
    static MessageRules fromJson(const Json& j);
    const Carrier* carrier(const std::string& id) const;
};

const MessageRules& messageRules(const Content& c);
std::vector<std::string> checkMessages(const Content& c);
std::vector<std::string> messageLocKeys(const Content& c);

struct Message {
    EntityId id = kNone;
    EntityId from = kNone, to = kNone;
    EntityId fact = kNone;
    std::string kind = "word";         // letter | word
    std::string carrier = "courier";   // a MessageRules::carriers key
    EntityId carrierId = kNone;        // the person or beast carrying it (kNone: hired, abstract)
    bool sealed = false, sealBroken = false;
    Json ask;                          // {act, target}: what the addressee is asked to do (null = none)
    Tick sent = 0, due = 0;
    double km = 0.0;
    double conf = 1.0;
    std::string status = "on_way";     // on_way | delivered | lost | intercepted
    EntityId interceptor = kNone;
    std::vector<EntityId> readBy;
};

struct SendSpec {
    EntityId to = kNone;
    EntityId fact = kNone;             // kNone: an errand of its own (pred "errand")
    std::string kind = "word";
    std::string carrier = "courier";
    EntityId carrierId = kNone;
    bool sealed = true;
    Json ask;
};

// Sends a message; "" on success (out: its id) or the reason.
std::string sendMessage(World& w, Character& from, const SendSpec& spec, EntityId* out = nullptr);
const Message* messageById(const World& w, EntityId id);
std::vector<Message> messagesOf(const World& w, EntityId person); // sent or addressed
// Distance a message goes between two people, km (settlement centres, else positions).
double messageKm(const World& w, const Character& a, const Character& b);
// The day: messages travel, get lost, intercepted, read, delivered.
void messagesDaily(World& w);
void installMessengers(World& w);

} // namespace lr::sim

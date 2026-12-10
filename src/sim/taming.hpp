#pragma once
// LR-337: taming and training beasts (content/ai/taming.json).
//
// A bond between one person (the master) and one beast group (a Character with a
// species): the beast's trust in the master (0..1), the commands it has learned
// (progress per command, 1 = learned) and the work it is set to. Trust grows by care:
// food the beast takes (feeding by hand, the household's trough), grooming; it falls by
// neglect and blows; below runaway_below an owned beast leaves and is wild again.
//
// Taming a wild beast is the same trust growing: a young one caught from a wild group
// (or, for a beast no group of which lives on the map, from its land: a hawk's nest), a
// grown one won over by food. At tame_at it is the master's household's: a beast with
// `into` becomes that kind (a wolf pup a dog, a boar a pig), a myth beast stays itself
// with an owner. Kinds already domestic (dogs, horses) start a bond at domestic_trust.
//
// Work (by learned command): follow the master, stay, guard the home (at night a stranger
// near it is barked at: the household hears of it), hunt (brings game of a nearby wild
// group to the household's store), carry (a pack: holds units for the master). Beasts with
// carry_message carry letters (messengers.hpp).
//
// The sandbox uses it itself: NPCs with the skill catch and raise young of the kinds near
// home, train their beasts and set them to work by what they do (a hunter hunts with it,
// others guard). Deterministic; state in World::moduleState("taming").

#include <map>
#include <string>
#include <vector>

#include "sim/core.hpp"

namespace lr::sim {

class World;
struct Character;
struct Content;
struct SpeciesDef;

struct TamingRules {
    bool on = true;
    std::string skill = "husbandry";
    double careRangeM = 8.0;
    double feedTrust = 0.06;       // a feeding by hand: x ease x (0.5 + skill)
    double groomTrust = 0.02;      // grooming (no food), once a day
    int feedsPerDay = 3;
    double keeperTrust = 0.01;     // a day fed from the household's store
    double trustDecayDaily = 0.02; // a day of neglect past neglect_days
    int neglectDays = 3;
    double runawayBelow = 0.05;    // an owned beast with less trust leaves
    double hitTrust = -0.25;
    double approachAt = 0.1;       // a wild beast with this trust lets its master near
    double calmAt = 0.3;           // ...and with this follows its orders (no wild drivers)
    double domesticTrust = 0.5;    // a bond to a beast already domestic starts here
    double catchTrust = 0.15;      // a young one just caught
    double catchBase = 0.35;       // x (0.5 + skill) x ease
    int lessonsPerDay = 2;
    double followM = 4.0, guardM = 25.0, alarmM = 60.0;
    // hunting work
    double huntDaily = 0.35;       // x trust x the command's progress
    double huntPreyM = 700.0;
    std::vector<std::string> huntPrey = {"deer", "boar", "hare"};
    std::string huntItem = "meat";
    int huntUnits = 2;
    // NPCs
    double npcTameDaily = 0.01;
    double npcMinSkill = 0.4;
    double npcReachM = 600.0;
    int npcMaxBeasts = 2;
    std::vector<std::string> npcHunterSkills = {"hunting"}; // a person good at these sets beasts to hunt
    double npcHunterMin = 0.3;
    struct Command {
        std::string id;
        double minTrust = 0.2;
        int lessons = 3;
    };
    std::vector<Command> commands;
    std::map<std::string, std::string> workNeeds; // work -> the command it needs
    struct Beast {
        std::string species;
        double ease = 1.0;          // how fast trust and lessons come
        double minSkill = 0.0;      // the tamer's skill to try at all (myth beasts)
        double tameAt = 0.6;
        std::string into;           // the kind it becomes once tame ("" = stays itself)
        std::vector<std::string> food;
        std::vector<std::string> commands;
        bool catchYoung = true;
        int carryUnits = 0;
        // a kind with no group on the map: caught where its land is
        std::vector<std::string> sourceBiomes;
        double sourceChance = 0.0;
    };
    std::map<std::string, Beast> beasts;
    std::map<std::string, std::string> memory = {{"tamed", "tamed_beast"}, {"ran_away", "beast_ran_away"},
                                                 {"alarm", "beast_alarm"}, {"caught", "caught_beast"}};
    static TamingRules fromJson(const Json& j);
    const Beast* beast(const std::string& species) const;
    const Command* command(const std::string& id) const;
};

const TamingRules& tamingRules(const Content& c);
std::vector<std::string> checkTaming(const Content& c);
std::vector<std::string> tamingLocKeys(const Content& c);

struct BeastBond {
    EntityId beast = kNone, master = kNone;
    double trust = 0.0;
    std::map<std::string, double> commands; // progress, 1 = learned
    std::string work;                       // "" = none (a tamed beast keeps to its den)
    EntityId target = kNone;                // guard: the store guarded
    bool tamed = false;
    Tick since = 0, lastCare = 0;
    int feedsDay = -1, feeds = 0, lessonsDay = -1, lessons = 0, groomDay = -1, alarmDay = -1;
};

// The bond of `beast` (nullptr = none).
const BeastBond* bondOf(const World& w, EntityId beast);
std::vector<BeastBond> bondsOfMaster(const World& w, EntityId master);
bool knowsCommand(const World& w, EntityId beast, const std::string& command);

// Acts (also by command: beast_feed, beast_groom, beast_train, beast_order, beast_catch,
// beast_hit, beast_load, beast_release). Each returns "" on success or the reason.
std::string beastFeed(World& w, Character& who, Character& beast);
std::string beastGroom(World& w, Character& who, Character& beast);
std::string beastTrain(World& w, Character& who, Character& beast, const std::string& command);
std::string beastOrder(World& w, Character& who, Character& beast, const std::string& work);
std::string beastHit(World& w, Character& who, Character& beast);
std::string beastLoad(World& w, Character& who, Character& beast, const std::string& item, int n);
std::string beastRelease(World& w, Character& who, Character& beast);
// Catch a young one of `group` (a wild group of a catchable kind, more than one head) or,
// with no group, one of `species` from the land where `who` stands. Out: the new beast.
std::string beastCatch(World& w, Character& who, Character* group, const std::string& species, EntityId* out = nullptr);
// The chance of a catch (shown to the player first).
double catchChance(const World& w, const Character& who, const std::string& species);

// animals.cpp: a beast with a bond the master has calmed is driven here (true = done).
bool bondThink(World& w, Character& a, const SpeciesDef& s);
// The day: care from the household's store, neglect, runaways, hunting, NPC taming.
void tamingDaily(World& w);
void installTaming(World& w);

} // namespace lr::sim

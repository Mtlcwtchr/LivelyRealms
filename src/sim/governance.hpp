#pragma once
// LR-186 (LR-177 stage 2-bis): how a settlement is ruled - the "ladder of will" of the
// settlement window (gdd/ui/client_2d/design_v2/Settlement.dc.html, ANTIQUE_UI_LR177.md).
//
// Data: content/culture/government/_rules.json (the actions one may want of the settlement,
// the common bans of custom, influence by office, the vote, the zone types) and one file per
// culture (kind "government": the ruler, the council, the assembly or none, the offices 0..3,
// the sphere of office 1, what the ruler decrees, the culture's own bans). A settlement's
// culture picks the file by its id list, else by its belt, else the default one.
//
// The ladder: free (one's own house and plot), order (in the sphere of one's office, costs
// influence), prop (a proposal the council or the assembly votes on), lock (custom forbids it,
// with the reason), decree (the ruler alone, within custom). Offices: 3 the chief (the mandate
// holder), 2 the council (the eldest household heads), 1 appointed (the ruler names one; the
// daily pass fills an empty office 1), 0 everyone else.
//
// State (World::moduleState("gov")): appointed offices, influence, proposals, orders in force.
// The council brings a matter of its own every npc_every days when none is open (unrest: a feast,
// a raid: the levy, low spirits: the granary, else the fields or the grazing). Proposals are voted on `vote.days` after they are made; the chance is base + the factors
// (influence, the voters' relations, custom, agitation, gifts, votes cast), and the outcome is
// a deterministic roll of the world's seed. A passed zone proposal changes the zone; any passed
// proposal or given order stands as an order in force for `order_days`.
//
// Commands (args.id = the actor): gov_order {action, zone?}, gov_propose {action, zone?},
// gov_zone {zone | rect, type, op: set|new}, gov_vote {proposal, yes}, gov_agitate {proposal},
// gov_gift {proposal}, gov_withdraw {proposal}, gov_appoint {to, office}.
#include <map>
#include <string>
#include <vector>

#include "sim/core.hpp"
#include "sim/world.hpp"

namespace lr::sim {

struct GovAction {
    std::string id, name, icon;
    bool free = false;
    int cost = 0;   // an order's price (0: the rules' order_cost)
};
struct GovLock {
    std::string action, why;
    int below = 0;   // locked for offices under this
};
struct GovZoneType {
    std::string id, name, colour, action, owner;
    std::vector<std::string> kinds, kindsPrefix, rooms;
};
struct GovStore {
    std::string name, icon;
    std::vector<std::string> items;
    double perHead = 1.0;
};
struct GovCulture {
    std::string id, govType, about, ruler, council, assembly, water, customWhy;   // assembly "": none
    std::vector<std::string> belts, cultures, offices, sphere, decree;
    std::vector<GovLock> locks;
    std::map<std::string, double> custom;
    Json succession;   // LR-188: the law of succession (sim/succession.hpp)
    double coup = 0;   // LR-328: the culture's law on seizing the mandate by force (points to its chance)
    bool isDefault = false;
};
struct GovVoteRules {
    int days = 2;
    double base = 44, min = 1, max = 99, influenceDiv = 3, influenceCap = 15, relationK = 20, novelty = -6;
    double agitateCost = 5, agitateGain = 7, agitateStamina = 0.1, giftCoins = 5, giftGain = 5, voteYes = 6, voteNo = -8, stance = 0.15;
    int showVoters = 8;
};
// LR-328: seizing the mandate (the act seize_power, effect gov:seize). Chance in points:
// base + the culture's coup + (influence of the doer - of the chief) * influence_k
// + the council's lean (mean affinity to the doer - to the chief) * council_k, clamped.
struct GovCoupRules {
    double base = 25, min = 2, max = 90, influenceK = 0.5, councilK = 40;
};
struct GovRules {
    std::vector<GovAction> actions;
    std::vector<GovLock> locks;
    std::vector<GovZoneType> zoneTypes;
    std::vector<GovStore> stores;
    std::vector<double> inflStart{10, 22, 30, 40}, inflDaily{0.2, 0.5, 0.8, 1.2}, inflCap{40, 60, 80, 120};
    int orderCost = 8, decreeCost = 15, orderDays = 12, councilSize = 7;
    int npcEvery = 0;   // days between the council's own proposals (0: never)
    GovVoteRules vote;
    GovCoupRules coup;
    std::map<std::string, GovCulture> cultures;
    std::string defaultCulture;
    const GovAction* action(const std::string& id) const;
    const GovZoneType* zoneType(const std::string& id) const;
};
// The rules (cached by the data generation).
const GovRules& govRules(const Content& c);
// The government of a settlement's culture (`force`: a culture file by id, for shots and tests).
const GovCulture& govCulture(const World& w, const Settlement& s, const std::string& force = "");

// --- offices and influence -------------------------------------------------------------------
// 3 chief, 2 council, 1 appointed, 0 a member (and anyone not of the settlement).
int govOffice(const World& w, EntityId settlement, EntityId person);
// The council: the chief and the eldest household heads (council_size in all).
std::vector<EntityId> govCouncil(const World& w, EntityId settlement);
double govInfluence(const World& w, EntityId person);

// --- the ladder ---------------------------------------------------------------------------
struct GovLevel {
    std::string k;      // free | order | prop | lock | decree
    int cost = 0;       // order / decree: influence
    std::string to;     // prop: council | assembly
    std::string why;    // lock: a loc key (args ruler, council, assembly); prop of a ruler: the body
};
GovLevel govLevel(const World& w, const Settlement& s, const GovCulture& g, int office, const std::string& action);
// Where an office's proposals go: the council for office >= 2 or with no assembly, else the assembly.
std::string govBody(const GovCulture& g, int office);

// --- zones --------------------------------------------------------------------------------
struct GovZone {
    int index = 0;              // < settlement.zones.size(): a zone of the plan; else a building
    std::string type;           // a zone type id ("" none)
    std::string kind;           // the sim's kind (field, pasture...) or the building's purpose
    std::string owner;          // me-agnostic: family | com | ruler | gods
    EntityId family = kNone;
    Vec2 c;
    double yaw = 0, hw = 0, hd = 0;
    bool building = false;
};
std::vector<GovZone> govZones(const World& w, const Settlement& s);
// The right of `person` (office `office`) on a zone: free | order | prop | lock | decree.
GovLevel govZoneLevel(const World& w, const Settlement& s, const GovCulture& g, const GovZone& z, EntityId person, int office);

// --- proposals and orders -----------------------------------------------------------------
struct GovProposal {
    int id = 0;
    std::string action, body, state = "open";   // open | passed | failed | withdrawn
    EntityId by = kNone, settlement = kNone;
    int day = 0, voteDay = 0, closedDay = -1;
    int agit = 0, gifts = 0;
    std::map<EntityId, int> votes;   // cast: +1 / -1
    // a zone change: op set (zone index) | new (rect) to type `zoneType`
    std::string zoneOp, zoneType;
    int zone = -1;
    double cx = 0, cy = 0, hw = 0, hd = 0;
};
struct GovOrder {
    int id = 0;
    std::string action, kind;   // order | decree | passed
    EntityId by = kNone, settlement = kNone;
    int day = 0, until = 0, proposal = 0;
    std::string zoneType;
    int zone = -1;
};
struct GovState {
    std::map<EntityId, int> offices;          // appointed (office 1)
    std::map<EntityId, double> influence;     // once touched; else the office's start
    std::vector<GovProposal> proposals;
    std::vector<GovOrder> orders;
    int nextId = 1;
};
GovState govState(const World& w);
void saveGovState(World& w, const GovState& s);

struct GovFactor {
    std::string key;   // loc key (gov.f.*)
    double v = 0;
    Json args = Json::object();
};
struct GovVoter {
    EntityId id = kNone;
    int stance = 0;     // +1 yes, -1 no, 0 undecided
    bool cast = false;  // voted themselves
    std::string why;    // loc key (gov.why.*)
};
// The chance (min..max) a proposal passes and why.
double govChance(const World& w, const GovProposal& p, std::vector<GovFactor>* factors = nullptr);
// Who votes on a proposal and how they lean.
std::vector<GovVoter> govVoters(const World& w, const GovProposal& p);

// --- acts (LR-328) -----------------------------------------------------------------------
// gov:back - `voter` casts yes on the newest open proposal `proposer` made in the voter's
// settlement (if the voter may vote on it). Returns false (and why) when there is none.
bool govBack(World& w, Character& voter, const Character& proposer, std::string* why = nullptr);
// The chance (0..1) `doer` takes the mandate of `chief` by force, and why (gov.f.* factors).
double govCoupChance(const World& w, const Character& doer, const Character& chief, std::vector<GovFactor>* factors = nullptr);
// gov:seize - `doer` tries to take the mandate from `chief` (the mandate holder of the doer's
// settlement): one deterministic roll of govCoupChance; on success the mandate and the rights
// pass to the doer. Returns false (and why: not_chief | failed) when it does not.
bool govSeize(World& w, Character& doer, Character& chief, std::string* why = nullptr);

void installGovernance(World& w);
// The daily pass (influence, votes due, orders out of force); installGovernance hooks it in.
void governanceDaily(World& w);

}  // namespace lr::sim

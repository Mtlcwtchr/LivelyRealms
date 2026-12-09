#pragma once
// LR-287 (sim/ways): the orders of a settlement out of components, and the start of a new game out of its
// back-story.
//
// A settlement's order is not a ready file but a set of options, one per slot of
// content/culture/orders.json (who rules, succession, council, assembly, the law on theft and
// murder, lineage, residence). The canon of a culture: its government's "orders"
// (content/culture/government/<id>.json), its own "orders" over them (species/cultures/<id>.json).
// Every option may bend the settlement's government in the game ("gov": the ruler's / council's /
// assembly's names, the succession law's fields, what the ruler decrees, the custom's weights).
//
// A new game may start from its back-story (world cfg "historic_orders": true = the historic
// orders, the canon; false = the orders, customs, faiths and cultures grow out of the history
// with no canon, src/sim/history). applyHistoryStart runs the history for the world's culture
// and lays the end of it on the start: the village's customs and their strength, its values,
// its faith (a faith the history made is registered as a faith of the game), its orders, the
// name of its culture when the history made a new one. The state: World::moduleState("ways").
#include <map>
#include <string>
#include <vector>

#include "sim/core.hpp"

namespace lr::sim {

struct Content;
class World;
struct Settlement;
struct GovCulture;

struct OrderOption {
    std::string slot, id;
    std::map<std::string, double> values;   // the values it fits
    Json norms = Json::object();            // what it means to the history (histgen norms)
    Json gov = Json::object();              // its changes to the government in the game
};

struct OrdersDef {
    bool loaded = false;
    std::vector<std::string> slots;
    std::map<std::string, std::vector<OrderOption>> options;   // slot -> options in file order
    const OrderOption* find(const std::string& slot, const std::string& id) const;
};

// content/culture/orders.json (cached per data generation).
const OrdersDef& ordersDef(const Content& c);

// The canon of a culture: slot -> option (its government's orders, its own over them).
std::map<std::string, std::string> canonOrders(const Content& c, const std::string& culture);

// The orders a settlement lives by: those its back-story left (moduleState "ways"), else the
// canon of its culture.
std::map<std::string, std::string> settlementOrders(const World& w, EntityId settlement);

// The government of a settlement with its orders laid over `base` (cached, stable reference).
// `base` itself when the settlement has no orders of its own.
const GovCulture& composeGovernment(const World& w, const Settlement& s, const GovCulture& base);

// The settlement's values the back-story left (empty: none, the culture's apply).
std::map<std::string, double> historyValues(const World& w, EntityId settlement);

struct HistoryStart {
    bool ran = false;
    std::string mode;     // canonical | emergent
    std::string digest;   // of the history
    std::string error;
    int years = 0;
};

// Runs the back-story of a fresh world (cfg "historic_orders": bool; "history_years": override)
// and lays its end on the world's village. Nothing when cfg has no "historic_orders".
HistoryStart applyHistoryStart(World& w, const Json& cfg);

// After a load: registers the faiths and names the back-story made (moduleState "ways").
void installWays(World& w);

// The name of a culture or faith the back-story made ("culture" | "faith", id, "ru" | "en"...);
// nullptr when it is not one of them.
const std::string* runtimeName(const std::string& kind, const std::string& id, const std::string& lang);

// LR-302: a realm place the back-story named: kept in moduleState "ways" (realm_places) so a
// load names it again, and readable by runtimeName("place", id, lang).
void registerPlaceName(World& w, const std::string& id, const Json& byLang);

} // namespace lr::sim

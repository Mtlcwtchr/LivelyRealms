#pragma once
// LR-274: orders and hired work, one template for everyone (content/ai/orders.json).
//
// An order: a client asks a maker to make a thing (kind make) or to do a task
// for some days (kind work), for a price, with an advance and a due day. The
// maker answers: an NPC by its own weights (the price against what the thing
// is worth to it, the relation, how busy it is, whether it can make it at all),
// the player's person by the player (player_asks, kind order). Taken, the
// advance changes hands, an NPC maker queues the making (the catalog act that
// yields the thing, its inputs planned by GOAP) and brings the thing over; the
// rest is paid on delivery. Past the due day unfulfilled, the order is broken:
// the kind's on_breach effects (trust, honesty), the advance owed back as debt.
//
// NPC clients order what their work lacks when no seller has it (trade.cpp
// buyWanted); the player orders and hires by command (the talk window).
// Orders live in World moduleState("orders").

#include <optional>
#include <string>
#include <vector>

#include "sim/core.hpp"

namespace lr::sim {

class World;
struct Character;

struct Order {
    int id = 0;
    std::string kind = "make";  // make | work
    EntityId client = kNone, maker = kNone;
    std::string item;           // make: what is made
    int n = 1;
    std::string task;           // work: the HTN task or catalog act done for the client
    std::string via;            // make: the catalog act that yields the item (NPC maker)
    int price = 0, advance = 0, paid = 0;
    Tick posted = 0, due = 0;
    std::string status = "asked"; // asked | open | done | refused | broken
    std::vector<std::string> wish; // LR-273: make: what the client asks of the thing ("blade+", "showy-")
};

// The catalog act `maker` can plan that yields `item` ("" = it cannot make it now).
std::string producerOf(const World& w, const Character& maker, const std::string& item);

// How likely an NPC maker takes the order, 0..1 (shown to the player before asking).
double orderChance(const World& w, const Character& client, const Character& maker, const Order& o);

// The client asks; false + why when it cannot be asked (no coin for the advance, ...).
// An NPC maker answers at once (rolled), the player's person waits for the player.
bool placeOrder(World& w, Character& client, Character& maker, Order o, std::string& why, int* id = nullptr);

// The player's answer to an order asked of the player's person (player_asks).
bool orderAnswered(World& w, Character& maker, Character& client, int orderId, bool accept, std::string& why);

// The player's person hands a made order over (within reach, has the thing).
bool deliverOrder(World& w, Character& maker, int orderId, std::string& why);

// The orders of a person (as client or maker), open ones first.
std::vector<Order> ordersOf(const World& w, EntityId who);
std::optional<Order> orderById(const World& w, int id);
// A deal carried out (trade.cpp): the maker's open order of that thing for that client is done.
void orderDelivered(World& w, Character& maker, Character& client, const std::string& item, int n);
// player_asks: the player's answer to an order asked of the player's person ({order}).
bool orderAskAnswered(World& w, Character& maker, Character& client, const Json& ask, bool accept, std::string& why);

// Every tick (cheap, by period): NPC makers deliver what is made, work is done, due orders break.
void ordersTick(World& w);

// Commands:
//   order_quote {id, maker, kind?, item|task, n?, price?, days?} -> "ok:<chance>:<price>"
//   order_place {id, maker, kind?, item|task, n?, price?, days?}  the player's person asks
//   order_deliver {id, order}                                     the player's person hands it over
void installOrders(World& w);

} // namespace lr::sim

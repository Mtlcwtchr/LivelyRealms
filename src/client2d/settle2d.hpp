#pragma once
// LR-186 (LR-177 stage 2-bis): the settlement window of the 2D client (V; design
// gdd/ui/client_2d/design_v2/Settlement.dc.html): the overview, the rights (ladder of will),
// the zones, the orders and proposals, the build by blueprints. The rules are the sim's
// (sim/governance.hpp); this reads them into the window's JSON with every text in the game's
// language. Blueprints and furniture: content/ai/blueprints.json.
#include <string>

#include "client2d/view2d.hpp"
#include "sim/world.hpp"

namespace lr::client2d {

// The window: `office` >= 0 tries the ladder on for that office ("примерить должность");
// `gov` forces a culture's government file (shots).
sim::Json settleJson(const sim::World& w, const ViewText& t, sim::EntityId viewer, int office = -1, const std::string& gov = "");
// The build tab's sketch {bp: blueprint id, placed: {cell: furniture id}}: what the room reads as
// by the sim's room rules, the blueprint's requirements met or not, its quality.
sim::Json settleRoomJson(const sim::World& w, const ViewText& t, const sim::Json& q);

}  // namespace lr::client2d

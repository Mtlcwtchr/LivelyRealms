#pragma once
// LR-310 (U5 of epic LR-305, design LR-304): the hollows people made, from the ways of the
// settlements, by content/world/under_works.json:
//   - crypts: a settlement whose faith buries under the ground (burial entomb, barrow, kurgan...
//     by "crypts.by_burial") has its crypt cut once, a little out of the village: a chamber (in
//     the rock for a hypogeum, lined with masonry or timber for a barrow or a kurgan) reached by
//     an open stepped trench (the dromos). Its slots (niches, places on the floor) take what the
//     settlement's burials make ("receives": the grave object of bury_dead goes into it).
//   - traces of the past: a settlement with a back-story (sim/ways) of min_history_years finds
//     round it the works of those before: an old mine down to a vein the rock really has, an old
//     tomb, half fallen in (rubble_share), their timber rotted.
// They are voxels like any other (saved as chunks); the works list says what and where they are
// for the dens of creatures (sim/cave_gen densNear) and the burials. Nothing is spawned in them.

#include <array>
#include <string>
#include <vector>

#include "sim/core.hpp"

namespace lr::sim {

class World;
struct WorldObject;
struct Character;

struct UnderWork {
    std::string kind;    // crypt | mine
    std::string form;    // hypogeum | barrow | kurgan | old_mine | ...: the rule it was cut by
    EntityId settlement = kNone;
    bool past = false;   // a trace of those before
    Vec2 at;             // the chamber's middle (plan)
    double floorZ = 0.0;
    double r = 1.0;      // half the chamber's narrow side
    Vec2 mouthAt;        // where one goes in
    std::vector<std::array<double, 3>> slots;   // x, y, floor z
    int used = 0;
};

// The daily pass: cuts the crypts the ways ask for and, once per settlement, the traces of the past.
void underWorksDaily(World& w);
// Cuts a crypt of a form (under_works.json crypts.forms) for a settlement now; false: no room
// round it or no such form.
bool underCutCrypt(World& w, EntityId settlement, const std::string& form);
// A thing a burial made (a grave) goes into a free slot of its settlement's crypt; false: none.
bool placeInWork(World& w, const Character& by, WorldObject& o);
// The works of a settlement (kNone: all).
std::vector<const UnderWork*> underWorksOf(const World& w, EntityId settlement);

// What lies where for the save (Underground::toJson/fromJson).
Json underWorkToJson(const UnderWork& u);
UnderWork underWorkFromJson(const Json& j);

} // namespace lr::sim

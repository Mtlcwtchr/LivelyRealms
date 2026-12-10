#pragma once
// LR-308 (epic LR-305, design LR-304): digging the underground (sim/underground). A dig is a
// plan like a building's: a box of voxels marked out for free (the command under_dig, by the
// player or by a household's own plan), with a dig_site object standing on it. People work it
// with the act dig_out (content/ai/underground): each act takes the next voxels of the box,
// top layer first, as far as the act's work reaches - the rock's hardness against the tool in
// hand (underground.json "dig": hands and a spade for the loose ground, a hammer or a pick for
// rock; without one the rock stops the dig) - and what comes out goes to the digger's hands
// (materials[].yields). The household's people take up the work as they take up a building
// site (the goal "dig", task dig_task: factor dig:work). Shoring (timber posts) is the act
// shore_up: a post of timber floor to roof at the dug spot the vault physics (sim/collapse)
// reads as a support. What a dug box is for (a cellar, a mine, a crypt) is its kind; the
// rooms and the AI read it.

#include <string>

#include "sim/core.hpp"
#include "sim/underground.hpp"

namespace lr::sim {

class World;
struct Character;
struct WorldObject;

struct DigTool {
    double loose = 0.0, rock = 0.0;   // work an act does in loose ground / rock (0: cannot)
};
struct DigConfig {
    double workPerAct = 6.0;          // hardness points an act takes at power 1
    std::string skill = "mining";
    double skillMult = 1.0;           // + skill x this to the work
    double maxVolumeM3 = 400.0;       // a plan larger than this is refused
    std::map<std::string, DigTool> tools;   // by item id; "hands" with nothing in hand
    static DigConfig fromJson(const Json& j);
};
const DigConfig& digConfig(const World& w);

// Marks a dig of the box lo..hi for a household (kNone: no one's) with its site object at
// `sitePos`; returns the site's id or kNone (why: too_big, nothing_to_dig, bad_box).
EntityId planDig(World& w, EntityId family, VoxPos lo, VoxPos hi, const std::string& kind, Vec2 sitePos,
                 std::string* why = nullptr);
// The best work the character's hands or tools do on a material (0: it cannot dig it).
double digPower(const World& w, const Character& c, int material);
// One act of digging on a site: takes the next voxels as far as the work goes, gives the
// yields; returns the voxels dug (0 with `blocked` set: the next voxel is rock and there is no tool).
int digWork(World& w, Character& c, WorldObject& site, bool* blocked = nullptr);
// A timber post at the site's last dug spot, floor to roof (one log a metre of height); false if none fits.
bool shoreUp(World& w, Character& c, WorldObject& site);
// The factor dig:<key>: work = the household has a dig its member can go on with, sites = how many.
// LR-321: under = 1 while the person stands under the ground.
double digValue(const World& w, const Character& c, const std::string& key);
// A dig site's effect (the act's "dig:work" / "dig:shore").
void digEffect(World& w, Character& c, WorldObject& site, const std::string& key);
// Done digs leave the world (their site object goes; its mouth stays: an under_mouth object).
void digTick(World& w);
// LR-321: going down and up. The floor under the ground nearest a mouth at `at` (within 4 m
// round it, 40 m down); false: none (nothing hollow there).
bool underFloorNear(const World& w, Vec2 at, VoxPos& out);
// The act "dig:down" at a mouth (an under_mouth or a dig site): one stands on the floor under it.
bool underGoDown(World& w, Character& c, Vec2 at);
// The act "dig:up": out by the nearest mouth (the way through the voxels when there is one).
bool underGoUp(World& w, Character& c);
// Every hollow people made has its mouth marked on the surface (under_mouth), once.
void underMouths(World& w);
// The command under_dig {x, y, depth_m, w_m, l_m, h_m, kind, family?}.
void installDigging(World& w);

} // namespace lr::sim

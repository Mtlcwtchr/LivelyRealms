#pragma once
// LR-277 (F1 of epic LR-275): the assembly core of crafting from parts.
// A made thing is a tree of parts: part = part kind (a simple parametric shape with
// named surfaces and attach points) + material + role + layers on its surfaces.
// Operations (cover, plate, attach, wrap, fill, inlay, paint, bind) change the tree;
// metrics come from its geometry by general formulas (code), functions from metrics
// (data: parts.json part_functions), the archetype from a predicate over functions
// (data: part_forms) or, failing that, a makeshift named after its main function.
// No look here (F3), no combat profile (F2). Transforms (reshape, condition, convert,
// divide, join) live in sim/craft/transform.* and go through the same checkOp/runOp/
// previewOp/applyOp when the op id is a parts.json transforms id (LR-290, F1b).
// Deterministic: rolls are a function of (seed, actor, tick, step).

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "sim/craft/craft.hpp"
#include "sim/craft/parts_data.hpp"

namespace lr::sim::craft {

// A layer on one surface of a part (cover, plate, coat, inlay, fill).
struct PartLayer {
    std::string surface;   // "" for fill (the hollow inside)
    std::string kind;      // layer kind id
    std::string material;
    double thick = 0.0;    // m
    double coverage = 1.0; // share of the surface it covers
    double q = 0.5;
    std::vector<std::string> flaws; // local flaws (a loose stitch of this hide)
    std::string origin;    // where the batch came from (a creature kind, a culture), run time only
    std::map<std::string, std::string> story; // LR-283: trophy facts (kind, piece, by, at, culture)
    double cond = 1.0;     // LR-278: wear of this layer 1..0 (0 = worn through)
    std::vector<std::string> treated; // condition transforms its material went through (cure_hide)
};

// One entry of a part's journal (condition patterns read it, F1b). A fired condition
// leaves a marker entry "@<transform id>"; patterns read only what came after it.
struct PartEvent {
    std::string event; // condition_events: heat, cool, wet, dry, smoke, hammer, soak, time
    double at = 0.0;   // level (heat 0..4) or rate (cool 0..1)
    int minutes = 0;
};

struct Part {
    int id = 0;                         // stable inside its assembly; the root is parts[0]
    std::string kind, role, material;
    std::map<std::string, double> size; // the kind's size params, m
    std::map<std::string, double> p;    // material properties of this piece
    std::set<std::string> tags;         // material tags
    double q = 0.5;
    int count = 1;                      // instances (attach by a pattern: 8 tusks in a ring = one node, count 8)
    int parent = -1;                    // id of the part it hangs on; -1 = root
    std::string onSurface, onPoint, pattern;
    double joint = 1.0;                 // strength of its fixing to the parent 0..1
    std::string binder;                 // material that holds it (cord, glue, nail)
    std::string zone;                   // body zone a shell is shaped for ("" = by size)
    std::vector<PartLayer> layers;
    std::vector<std::string> flaws;
    std::vector<PartEvent> log;
    std::vector<std::string> treated;   // transforms this piece went through, in order (sharpen, harden, spin)
    std::string origin, owner;
    std::map<std::string, std::string> story; // LR-283: trophy facts (kind, piece, by, at, culture)
    int thing = 0;                      // 0 = this thing's own; >0 = a whole thing grafted in as a part
    int depth = 0;                      // nesting level of that grafted thing (<= limits.max_depth)
    double cond = 1.0;                  // LR-278: wear of the part 1..0 (0 = broken; counted parts: share left)
};

struct NameMod {
    std::string id;
    std::string material; // for {mat} ("" = none)
};

struct Assembly {
    std::vector<Part> parts; // parts[0] is the root
    int nextId = 1, nextThing = 1;
    double q = 0.5;
    std::vector<std::string> history; // operation ids, in order
    std::uint64_t maker = 0;
    std::string origin, owner;
    // recognition (recognizeAssembly)
    std::map<std::string, double> m;  // metrics: "mass", "coverage.torso", "area.front", ...
    std::map<std::string, double> fn; // part functions
    std::string form;                 // part_forms id or part_improvised id; "" = an intermediate
    double formScore = 0.0;
    bool improvised = false;
    std::vector<std::pair<std::string, double>> secondary; // other archetypes over the improvised floor
    std::vector<NameMod> nameMods;

    bool empty() const { return parts.empty(); }
    const Part* part(int id) const;
    Part* part(int id);
    const Part* root() const { return parts.empty() ? nullptr : &parts.front(); }
    int countRole(const std::string& role) const; // instances
};

// A piece that goes into an operation: one simple part in a material.
struct Piece {
    std::string kind, material;
    std::map<std::string, double> size; // missing params take the kind's default
    double q = 0.5;
    int count = 1;
    std::string role;   // wanted role ("" = the operation decides)
    std::string zone;   // shells: body zone it is shaped for
    std::string origin;
    std::vector<std::string> flaws;
    std::map<std::string, std::string> story; // LR-283: trophy facts
    std::string owner;                         // LR-283: whose it was ("" = the maker's own stock)
};

// A piece of an old-style Item (the shape goes through parts.json legacy_shapes).
Piece pieceOf(const CraftData& d, const Item& it);
// A one-part thing.
Assembly singlePart(const CraftData& d, const Piece& pc, const std::string& role = "body");
// Lift an old Item (single piece or flat assembly) into a tree of parts (legacy_shapes).
Assembly liftItem(const CraftData& d, const Item& it);

struct OpInput {
    std::string op;                    // parts.json operations id
    int part = 0;                      // target part id (0 = the root)
    std::vector<std::string> surfaces; // cover/plate/inlay/paint: one or more surfaces of the target
    std::string point;                 // bind: attach point of the target; attach: optional point
    std::string pattern;               // attach: center | ring | line | grid | edge | scatter
    int count = 0;                     // attach: instances (0 = the pieces' count)
    std::string role;                  // role of a new child part ("" = the first the kind allows)
    std::map<std::string, std::vector<Piece>> slots; // input slot -> pieces
    std::vector<Assembly> things;      // bind/attach a whole thing as the new child (item as a part)
    double coverage = -1.0;            // plate: wanted coverage (default from the plates' area)
    std::map<std::string, double> params; // transforms: convert params (twist, density); clamped to the data range
};

// Can it start? "" = yes, else a parts.json reasons code (craft.parts.reason.<code>).
std::string checkOp(const CraftData& d, const Assembly& a, const OpInput& in, const Workplace& wp,
                    std::string* arg = nullptr);

struct OpResult {
    Outcome outcome = Outcome::NotStarted;
    std::string reason, reasonArg;
    Assembly out;               // the thing after the step (also when flawed); unchanged input when ruined
    bool hasOut = false;
    double difficulty = 0.0, competence = 0.0, margin = 0.0, qStep = 0.0;
    int time = 0;
    std::vector<std::string> newFlaws;
    std::map<std::string, double> skillXp;
    std::vector<Assembly> pieces; // divide: every piece cut off (out is the first); join: empty
};
OpResult runOp(const CraftData& d, const Assembly& a, const OpInput& in, const Actor& actor, const Workplace& wp,
               std::uint64_t seed, std::uint64_t tick, int stepNo);

struct OpPreview {
    bool canStart = false;
    std::string reason, reasonArg;
    double expectedQ = 0.0, pRuin = 0.0, pFlaw = 0.0;
    int time = 0;
    std::string likelyForm; // what the thing would be if the step goes as planned
};
OpPreview previewOp(const CraftData& d, const Assembly& a, const OpInput& in, const Actor& actor, const Workplace& wp);

// The deterministic part of a step: the operation applied at step quality q (no roll).
// Assumes checkOp passed.
Assembly applyOp(const CraftData& d, const Assembly& a, const OpInput& in, double q);

// Metrics, functions, archetype, name mods (called after every step).
void recognizeAssembly(const CraftData& d, Assembly& a);
// The mass of a thing in kg and a stable hash of its tree (F3 look cache, determinism).
double assemblyMass(const CraftData& d, const Assembly& a);
std::uint64_t assemblyHash(const Assembly& a);
// Density (kg/m3) of a material by its tags (metric_params.density_by_tag) and density.
double densityKg(const CraftData& d, const std::string& material);
// LR-278: the mass of one part node (all instances, with layers), and an expression over the
// assembly as part_functions see it (metrics, functions, <role>.<prop>, has/count/mass...),
// with extra variables on top.
double partMassKg(const CraftData& d, const Part& p);
double layerMassKg(const CraftData& d, const Part& p, const PartLayer& l); // LR-283: one layer
double evalOnAssembly(const CraftData& d, const Assembly& a, const Expr& e,
                      const std::map<std::string, double>& extra = {}, double dflt = 0.0);

// Shared with sim/craft/transform.cpp: the geometry of one part.
double partVolume(const CraftData& d, const Part& p);  // m3 of material, one instance
double partHollow(const CraftData& d, const Part& p);  // m3 inside, one instance
double partArea(const CraftData& d, const Part& p, const std::string& surface);
Part partFrom(const CraftData& d, const Piece& pc, const std::string& role);
bool materialTagged(const CraftData& d, const std::string& material, const std::vector<std::string>& tags);

} // namespace lr::sim::craft

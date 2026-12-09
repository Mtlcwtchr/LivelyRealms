#pragma once
// LR-290 (F1b of epic LR-275): transforms of parts on the assembly tree.
//  reshape   - one shape axis of a part (extent, taper, edge_angle, roughness, hollow); the
//              tool tag and the surface tell which (guessReshape: cutting on a tip = taper,
//              a whetstone on an edge = sharpen, on a face = polish).
//  condition - the part's journal of events (heat, cool, wet, dry, smoke ...): a transform
//              fires when the tail of the journal matches its pattern and the material its
//              tags (exposePart). Run as a step it writes its canonical pattern into the log.
//  convert   - one kind into another, keeping the mass (fibre -> cord -> sheet).
//  divide    - a part into pieces (cut by a cut_pattern to the zone measure, saw up), less waste.
//  join      - sew sheet pieces of one zone into a shell with a binder (the seam).
// checkOp/applyOp/runOp/previewOp dispatch here when the op id is a transforms id.

#include <cstdint>
#include <string>
#include <vector>

#include "sim/craft/assembly.hpp"

namespace lr::sim::craft {

std::string checkTransform(const CraftData& d, const Assembly& a, const OpInput& in, const Workplace& wp,
                           std::string* arg = nullptr);
// The deterministic part (no roll). divide: returns the first piece, all of them in *pieces.
Assembly applyTransform(const CraftData& d, const Assembly& a, const OpInput& in, double q,
                        std::vector<Assembly>* pieces);
// The chance of a condition flaw at treatment quality q.
double conditionFlawChance(const CondFlawDef& f, double q);

// Which reshape a gesture means: the tools at hand (wp) on a surface of a part. "" = none.
std::string guessReshape(const CraftData& d, const Assembly& a, int part, const std::string& surface,
                         const Workplace& wp);

struct ExposeResult {
    std::vector<std::string> fired;  // condition transforms that completed now
    std::vector<std::string> flaws;  // flaws they left (crack, burnt)
};
// The part lives through an event (heated to level 3 for 10 min, quenched at rate 0.9):
// it goes into its journal (merged with the last entry when the same), then every
// condition whose pattern the journal now ends with fires on it. q = the care taken
// (flaw chances); rolls are a function of (seed, part, tick). part 0 = the root.
ExposeResult exposePart(const CraftData& d, Assembly& a, int part, const PartEvent& ev, double q,
                        std::uint64_t seed, std::uint64_t tick);
// The whole thing lives through it (each part in turn).
ExposeResult exposeAll(const CraftData& d, Assembly& a, const PartEvent& ev, double q, std::uint64_t seed,
                       std::uint64_t tick);

} // namespace lr::sim::craft

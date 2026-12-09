#pragma once
// LR-277 (F1 of epic LR-275): the abstract templates of crafting from parts
// (content/ai/craft/parts.json, schema doc/design/CRAFT_PARTS.md) loaded for the
// assembly core (sim/craft/assembly.hpp). Only abstract things live here: part
// kinds, roles, surfaces, layers, patterns, operations, metric ids, functions over
// metrics and archetype predicates. Concrete things (whose hide, which lid) exist
// only in a run-time Assembly.

#include <array>
#include <map>
#include <string>
#include <vector>

#include "sim/core.hpp"
#include "sim/craft/craft_expr.hpp"

namespace lr::sim::craft {

struct PartsLimits {
    int maxParts = 24, maxDepth = 3, maxLayersPerSurface = 4, maxPatternCount = 32, maxSurfaces = 6;
};

struct SurfaceDef {
    std::string id, facing; // out | in | side | end
};

struct ZoneDef {
    std::string id, combat;
};

struct RoleDef {
    std::string id, group; // structure | layer | attached | joint
};

struct SizeParam {
    double lo = 0.0, hi = 0.0, dflt = 0.0;
};

struct PartKindDef {
    std::string id, shape, mesh, fit;
    std::map<std::string, SizeParam> size;
    std::vector<std::string> surfaces, points, roles;
    bool flexible = false, hollow = false;
    bool hasSurface(const std::string& s) const;
    bool hasPoint(const std::string& p) const;
    bool allowsRole(const std::string& r) const;
};

struct LayerKindDef {
    std::string id, role;
    std::vector<std::string> tags, shrinksOn;
    double thickLo = 0.0, thickHi = 1.0;
    bool gaps = false, cosmetic = false, needsHollow = false;
};

struct PatternDef {
    std::string id;
    int countLo = 1, countHi = 1;
    std::vector<std::string> on; // empty = any surface
};

struct MetricDef {
    std::string id, scope, unit;
};

struct OpInputDef {
    std::string slot;
    std::vector<std::string> kinds, tags; // kinds "any" = every kind
    int countLo = 1, countHi = 1;
    bool optional = false;
};

struct PartsOpDef {
    std::string id, cls, target, layer, skill, process;
    std::vector<std::pair<std::string, std::string>> skillBy; // material tag -> skill
    std::vector<OpInputDef> inputs;
    std::vector<std::string> tools, flaws;
    int time = 1, timePer = 0;
    double diff = 0.3;
    bool child = false, joins = false, cosmetic = false, needsHollow = false;
    const OpInputDef* input(const std::string& slot) const;
};

// reshape / condition / convert / divide / join (LR-290, F1b; the code is sim/craft/transform.*).
struct CondStepDef {       // one step of a condition pattern over the part's journal
    std::string event;     // condition_events id
    Constraint at, rate;   // on PartEvent::at (heat level / cooling rate)
    bool hasAt = false, hasRate = false;
    int hold = 0;          // minutes the event must last
    int within = -1;       // minutes since the previous step ended (-1 = any)
};
struct CondFlawDef {
    std::string id;
    Expr p;                // chance, var q = the quality of the treatment
};
struct TransformDef {
    std::string id, cls;
    Json raw;
    PartsOpDef op;         // what runOp needs: skill, skill_by, tools, flaws, time, diff
    std::vector<std::string> on, requiresTags, requiresNot, fromKinds, stations, binderTags;
    // reshape
    std::string axis;
    int dir = 0;
    double step = 0.0, lo = 0.0, hi = 0.0;
    // condition
    std::string after;
    std::vector<CondStepDef> pattern;
    std::map<std::string, double> delta;
    std::vector<CondFlawDef> condFlaws;
    // convert
    std::string toKind;
    std::vector<std::pair<std::string, Expr>> derive;
    std::map<std::string, std::array<double, 3>> params; // lo, hi, default
    // divide
    std::string patternFrom, yields;
    Expr waste;            // share of the material lost, var skill (= step quality)
    int piecesLo = 0, piecesHi = 0;
};

struct CutPieceDef {
    std::string role, zone;
    double share = 0.0;
};
struct CutPatternDef {
    std::string id;
    std::vector<CutPieceDef> pieces;
};

struct AsmSlotDef {
    std::string id, role, op, from;
    std::vector<std::string> kinds, tags, on;
    std::map<std::string, Constraint> metric;
    int countLo = 1, countHi = 1;
    bool optional = false;
};
struct AssemblyPatternDef {
    std::string id;
    std::vector<AsmSlotDef> slots; // the first is the root
};

struct NameModDef {
    std::string id;
    Expr when;
    std::string withLayer; // layer_mat(<kind>): the material of that layer goes into {mat}
    int order = 0;
};

struct PartFunctionDef {
    std::string id;
    Expr f;
};

struct PartFormNeed {
    std::string key;
    Expr expr;
    Constraint c;
};
struct PartFormDef {
    std::string id;
    std::string category; // weapon | armor | tool | container | ornament ...
    std::string form;     // forms.json archetype it stands for (derive, item); "" = none yet
    std::vector<PartFormNeed> needs;
};
struct PartImprovisedDef {
    std::string id, fn; // fn "any" = the fallback
};

struct PartsData {
    PartsLimits limits;
    std::vector<SurfaceDef> surfaces;
    std::vector<std::string> attachPoints;
    std::vector<ZoneDef> zones;
    std::vector<RoleDef> roles;
    std::map<std::string, PartKindDef> kinds;
    std::map<std::string, LayerKindDef> layers;
    std::map<std::string, PatternDef> patterns;
    std::vector<MetricDef> metrics;
    std::map<std::string, PartsOpDef> ops;
    std::vector<TransformDef> transforms;
    std::vector<std::string> conditionEvents;
    std::map<std::string, CutPatternDef> cutPatterns;
    std::vector<AssemblyPatternDef> assemblyPatterns;
    std::vector<NameModDef> nameMods; // sorted by order
    std::vector<PartFunctionDef> functions;
    std::vector<PartFormDef> forms;
    std::vector<PartImprovisedDef> improvised;
    std::map<std::string, double> params;      // metric_params: constants of the general formulas
    std::vector<std::pair<std::string, double>> densityByTag; // kg/m3 by material tag (first match)
    std::map<std::string, std::map<std::string, double>> zoneSize; // zone -> girth/height of a body
    std::vector<std::string> reasons;
    std::map<std::string, std::string> legacy; // shapes.json shape -> part kind
    std::vector<std::string> errors;
    bool loaded = false;

    const PartKindDef* kind(const std::string& id) const;
    const LayerKindDef* layer(const std::string& id) const;
    const PatternDef* pattern(const std::string& id) const;
    const PartsOpDef* op(const std::string& id) const;
    const SurfaceDef* surface(const std::string& id) const;
    const RoleDef* role(const std::string& id) const;
    const PartFormDef* form(const std::string& id) const;
    const TransformDef* transform(const std::string& id) const;
    bool isZone(const std::string& id) const;
    bool isReason(const std::string& id) const;
    double param(const std::string& k, double dflt) const;

    static PartsData fromJson(const Json& j);
};

// The metric ids the code computes (sim/craft/assembly.cpp). A metric in parts.json
// that is not here is a load error; one here that the data does not declare is unused.
const std::vector<std::string>& codeMetrics();

// Loc keys the parts content needs (ru and en): mirrors tools/craft_parts_check.py.
std::vector<std::string> partsLocKeys(const PartsData& p);

} // namespace lr::sim::craft

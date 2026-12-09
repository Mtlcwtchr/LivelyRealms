#pragma once
// LR-283 (F7 of epic LR-275): the rules of taking things apart, of "someone else's" and of
// trophies (content/ai/craft/salvage.json). Pure data: the functions live in
// sim/craft/salvage.hpp. CraftData::load reads the file; empty rules = not loaded.

#include <map>
#include <string>
#include <vector>

#include "sim/core.hpp"

namespace lr::sim::craft {

// What one kind of layer gives back when stripped off.
struct LayerSalvageDef {
    std::string kind;             // the part kind it comes off as ("" = lost entirely)
    double keep = 0.0;            // share of the layer's mass at q = 1 (keep * (q_floor + (1-q_floor)*q))
    std::vector<std::string> lostTags; // a material with any of these tags is lost (paint, resin)
    std::vector<std::string> keepTags; // if given, only these come back (a wrapped cord, not a coat of wax)
};

struct SalvageCfg {
    std::string skill = "toolmaking";
    int time = 10, timePerPart = 5, timePerLayer = 15;
    double qBase = 0.35, qSkill = 0.55, qNoise = 0.1;
    double qFloor = 0.6;             // keep at q = 0 is keep * qFloor
    double countKeepLo = 0.7, countKeepHi = 1.0; // counted pieces (8 tusks): share that comes off whole
    double chipChance = 0.4;         // * joint * (1 - q): a part torn off gets chipFlaw
    std::string chipFlaw = "uneven";
    double xp = 0.004;
    double plateArea = 0.01;         // m2 of one plate when a plating comes off as plates
    std::map<std::string, LayerSalvageDef> layers; // layer kind -> what it gives
};

// "Someone else's": a part keeps its owner until it is reworked past recognition.
struct ForeignCfg {
    std::vector<std::string> erasedBy;  // transform classes that make a part new (convert, divide, join)
    int reshapeSteps = 2;               // or this many reshapes (a stolen blade ground into a new knife)
};

struct BodyFeatureDef {           // a trophy piece taken whole (tusks, a skull)
    std::string id;               // trophy part id (tusk, fang, skull)
    std::string kind, material;   // part kind and material of the piece
    std::map<std::string, double> size;
    int count = 1;
};
struct CreatureDef {
    std::string id;
    std::vector<BodyFeatureDef> features;
    std::vector<std::string> tags; // beast, monster, game, predator: what regard rules read
    double trophy = 1.0;          // how much a mark of it weighs (a varg's fang over a hare's)
};

// How a culture or a faith reads a trophy: v per mark, + pride, - taboo.
struct RegardRule {
    std::string culture, faith;   // one of them ("" = any)
    std::vector<std::string> creatureTags, parts; // empty = any
    double v = 0.0;
};

struct TrophyCfg {
    std::map<std::string, double> parts;        // trophy part id -> weight ("*" = the rest)
    std::map<std::string, std::string> items;   // inventory item -> trophy part id (antler -> antler)
    std::map<std::string, std::string> materials; // material -> trophy part id when no story says it
    double hidden = 0.3;          // a mark on a surface facing in counts this much
    double layer = 1.0;           // a layer (a hide cover) counts as one piece times this
    double legacy = 1.0;          // a part with an origin but no rule: as F1 counted it
};

struct SalvageRules {
    SalvageCfg salvage;
    ForeignCfg foreign;
    TrophyCfg trophy;
    std::map<std::string, CreatureDef> creatures; // creature (species) id -> its trophy features and tags
    std::vector<std::string> carcassItems;        // items whose butchering yields the features (carcass)
    std::vector<RegardRule> regard;
    std::vector<std::string> errors;
    bool loaded = false;

    const CreatureDef* creature(const std::string& id) const;
    static SalvageRules fromJson(const Json& j);
};

} // namespace lr::sim::craft

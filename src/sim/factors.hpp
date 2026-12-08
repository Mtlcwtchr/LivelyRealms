#pragma once
// LR-269: the one vocabulary of factors of the AI pipeline (Utility -> HTN -> GOAP -> BT).
// Every number the mind reads about a person, its home, the place or a target goes
// through this registry: Utility considerations (goals.json `input`), the conditions
// of HTN methods, GOAP actions and acts (`pre`, `interrupt`, `until`), and the
// influence nodes built on top of them (modifiers, reactions). Before LR-269 the same
// subjects were read in two places (ai_utility inputValue, ai_eval evalSubject) and
// listed by hand a third time in the validator; now a subject is defined once here.
//
//   condition:  [!][t.]subject:key[op value]     (rules.hpp)
//   input:      subject:key  -> 0..1 for a consideration curve

#include <string>
#include <vector>

#include "sim/ai.hpp"

namespace lr::sim {

struct FactorDef {
    std::string id;
    bool condition = true;  // may be a condition subject
    bool onTarget = false;  // t.<subject>: may be read from the target character
    bool input = false;     // may be a Utility consideration input
    bool scaled = false;    // as an input: clamp01(value / norm); else the value as is (already 0..1)
    std::string keyType;    // what the key names: item | skill | place | need | trait | "" (free)
    std::string doc;
};

// Every registered factor, in a fixed order. Crop subjects (field, garden, any crop
// object type) resolve to the "farm" entry: see factorDef.
const std::vector<FactorDef>& factorDefs();
// The definition of a subject (crop object types map to "farm"); nullptr when unknown.
const FactorDef* factorDef(const Content& ct, const std::string& subject);

// The raw value of subject:key for the context's character (or its target character
// when onTarget). Unknown subjects read 0.
double factorValue(const EvalCtx& x, const std::string& subject, const std::string& key, bool onTarget = false);

// A Utility consideration input ("need:hunger", "has:meal", "const") as 0..1.
// Needs are read as their pull (LR-140: a derived need weighs by care), scaled
// factors as clamp01(value / norm); "const" and unknown inputs read 1.
double factorInput(const World& w, const Character& c, const std::string& input, double norm);

} // namespace lr::sim

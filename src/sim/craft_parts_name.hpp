#pragma once
// LR-277: the name of a thing made from parts, from its archetype (part_form.<id>.name),
// the main material ("дубовый щит") and the name mods of parts.json ("шипастый",
// "обтянутый шкурой": a mod with a material takes it in the instrumental, {mat:ins}).
// In ru a mod with a material follows the noun after a comma; in other languages all
// mods go before it.

#include <string>

#include "sim/craft/assembly.hpp"
#include "sim/loc.hpp"

namespace lr::sim {

std::string assemblyName(const Loc& loc, const std::string& lang, const craft::CraftData& d, const craft::Assembly& a);

} // namespace lr::sim

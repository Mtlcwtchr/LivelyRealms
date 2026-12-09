#include "sim/craft_parts_name.hpp"

namespace lr::sim {

std::string assemblyName(const Loc& loc, const std::string& lang, const craft::CraftData& d, const craft::Assembly& a) {
    if (a.parts.empty()) return "";
    const std::string mainMat = a.parts.front().material;
    if (a.form.empty()) // an intermediate: material and part kind
        return loc.text(lang, "craft.name.raw",
                        Json{{"material", loc.noun(lang, "material." + mainMat + ".name", mainMat)},
                             {"shape", loc.noun(lang, "part_kind." + a.parts.front().kind + ".name", a.parts.front().kind)}});
    const std::string formKey = "part_form." + a.form + ".name";
    const Json noun = loc.noun(lang, formKey, a.form);
    const std::string matKey = "material." + mainMat + ".made";
    std::string base = !a.improvised && loc.has(lang, matKey) ? loc.text(lang, matKey, Json{{"form", noun}})
                                                              : loc.text(lang, formKey);
    std::string before, after;
    for (const auto& m : a.nameMods) {
        Json args{{"form", noun}};
        if (!m.material.empty()) args["mat"] = loc.noun(lang, "material." + m.material + ".name", m.material);
        const std::string t = loc.text(lang, "name_mod." + m.id, args);
        if (t.empty()) continue;
        if (lang == "ru" && !m.material.empty()) after += (after.empty() ? "" : ", ") + t;
        else before += t + " ";
    }
    std::string out = before + base;
    if (!after.empty()) out = loc.text(lang, "craft.parts.name.after", Json{{"base", out}, {"mods", after}});
    (void)d;
    return out;
}

} // namespace lr::sim

#pragma once
// LR-296: world modules - parts of the game a world is made with or without, and their
// options (the "world settings" of a new game, like RimWorld's storyteller and scenario
// toggles, but every module and number is data).
//
// A module is a folder modules/<id>/ in the content (content/modules/, a setting's
// settings/<id>/modules/, a mod's mods/<name>/modules/). It holds module.json and mirrors
// content/ for what it brings: modules/fate_demons/ai/fate.json with "_merge": true adds the
// demons' phenomena, threat and pressures to the fate of the world. When the module is on, its
// folder is a data layer (over the setting, under the mods: sim/data_fs.hpp); when it is off the
// layer is not there, so its content does not exist - nothing in the code knows the module.
//
// module.json (every key optional but name):
//   name, desc        loc keys
//   category          the group on the world settings screen (loc "world_modules.cat.<category>")
//   order             the place in the list and in the layers (lower first); ties by id
//   default           on in a new world (true)
//   always            cannot be turned off (a module that only carries options)
//   settings          only in these settings ([] = in all); a setting's own modules live in its folder
//   requires          modules it needs on (otherwise it is off, why "requires:<id>")
//   conflicts         modules it cannot be on with (the later one is off, why "conflicts:<id>")
//   patch_on          {content path: JSON merged over that file} while it is on
//   patch_off         the same while it is off (to take out what a file of the base carries)
//   options           [{id, kind: toggle | slider | choice, name, desc, default,
//                      slider: min, max, step; choice: choices [{id, name, set}];
//                      set: patches with "$value" (the value) or "=<expr>" (sim/expr, variable value);
//                      toggle: set_on / set_off too}]
// A patch's path "@world" goes to the config of the world being made (history_years...).
//
// A world's choice ({"modules": {id: bool}, "options": {"<module>.<option>": value}}, only the
// changes from the defaults) is saved with the game; configure() lays it on the data layers.
// Independence: lint() reports two modules that bring the same file, id or key, a module that
// changes something the base or the setting already has instead of adding it, unknown ids and
// patch paths - so modules can be turned on and off in any combination.

#include <map>
#include <string>
#include <vector>

#include "sim/core.hpp"

namespace lr::sim::modules {

struct Option {
    std::string id;    // its own id; the config keys it "<module>.<id>"
    std::string kind;  // toggle | slider | choice
    Json def, spec;    // spec: the option's JSON as written
};

struct Module {
    std::string id, source;          // source: base | setting | mod:<folder>
    Json manifest;                   // module.json over every layer that has it
    std::vector<std::string> dirs;   // its real folders, lowest layer first
    int order = 100;
    bool def = true, always = false;
    std::vector<std::string> settings, needs, conflicts;
    std::vector<Option> options;
};

// The modules the setting in play offers, by order. Errors of their manifests go to `errors`.
std::vector<Module> catalog(std::vector<std::string>* errors = nullptr);

struct Resolved {
    std::map<std::string, bool> on;
    std::map<std::string, std::string> why;   // why a module is off against the choice
    std::map<std::string, Json> values;       // "<module>.<option>" -> value
    std::vector<std::string> layers;
    std::map<std::string, std::vector<Json>> patches;
    Json world = Json::object();
    std::vector<std::string> errors;
};
Resolved resolve(const std::vector<Module>& cat, const Json& cfg);

// The world's choice: lays it on the data layers now (the caller reloads the data).
void configure(const Json& cfg);
Json config();
// Lays the choice again over the setting in play (data::setSetting calls it).
void refresh();
// The config with only the changes from the defaults of the setting in play.
Json normalized(const Json& cfg);
// The modules of the setting in play with the choice: [{id, name, desc, category, order, default,
// always, on, why, source, needs, conflicts, options: [{key, id, kind, name, desc, default,
// value, min, max, step, choices: [{id, name}]}]}]. `cfg` null: the choice in play.
Json describe(const Json& cfg = Json());
// The "@world" patches of the choice in play (merged into a new world's config).
Json worldCfg();
// Command line of the runners: "--module <id>=on|off" and "--option <module>.<option>=<value>"
// (value as JSON: 1.5, true, "x"; a bare word is a string) into `cfg`. False when the flag is
// neither or the value is malformed.
bool cliArg(Json& cfg, const std::string& flag, const std::string& val);

// The independence check of the setting in play (see above). Empty when clean.
std::vector<std::string> lint();

} // namespace lr::sim::modules

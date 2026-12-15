#pragma once
// LR-378: the landscape's settings from JSON (content/world/landscape.json). Missing keys keep the
// defaults of landscape.hpp; an unknown field name in a niche is reported, not ignored.

#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "landscape/landscape.hpp"

namespace lr::landscape {

// `errors` gets one line a problem (unknown field, bad group); the rest is still read.
// LR-381: a layer's "species" reads the species' indicator values (Ellenberg / EIVE) from j["species"]
// through j["eiv_map"] into niche terms on the fields the layer's own niche leaves open.
Settings settingsFromJson(const nlohmann::json& j, std::vector<std::string>* errors = nullptr);

// LR-381: landscape.json as a JSON with its includes in: "species_file" (relative to the file) puts that
// file's "species" under "species" (entries written inline win). A missing file gives an empty object.
nlohmann::json readSettingsJson(const std::string& path, std::vector<std::string>* errors = nullptr);

} // namespace lr::landscape

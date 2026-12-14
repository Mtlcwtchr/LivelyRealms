#pragma once
// LR-378: the landscape's settings from JSON (content/world/landscape.json). Missing keys keep the
// defaults of landscape.hpp; an unknown field name in a niche is reported, not ignored.

#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "landscape/landscape.hpp"

namespace lr::landscape {

// `errors` gets one line a problem (unknown field, bad group); the rest is still read.
Settings settingsFromJson(const nlohmann::json& j, std::vector<std::string>* errors = nullptr);

} // namespace lr::landscape

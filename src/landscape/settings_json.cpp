// LR-378: the landscape's settings from JSON; see settings_json.hpp.

#include "landscape/settings_json.hpp"

#include <algorithm>
#include <fstream>
#include <map>

namespace lr::landscape {
namespace {

using Json = nlohmann::json;

template <class T> void get(const Json& j, const char* key, T& v) {
    if (j.is_object() && j.contains(key) && !j[key].is_null()) v = j[key].get<T>();
}

std::array<std::uint8_t, 3> rgb(const Json& j, std::array<std::uint8_t, 3> def) {
    if (!j.is_array() || j.size() != 3) return def;
    return {std::uint8_t(std::clamp(j[0].get<int>(), 0, 255)), std::uint8_t(std::clamp(j[1].get<int>(), 0, 255)),
            std::uint8_t(std::clamp(j[2].get<int>(), 0, 255))};
}

// {"slope_deg": {"max": 30, "soft": 6}, "moisture": {"min": 0.4}}
Niche niche(const Json& j, const std::string& where, std::vector<std::string>* errors) {
    Niche n;
    if (!j.is_object()) return n;
    for (auto it = j.begin(); it != j.end(); ++it) {
        if (!it.key().empty() && it.key()[0] == '_') continue;
        Field f{};
        if (!fieldFromName(it.key(), f)) {
            if (errors) errors->push_back(where + ": unknown field '" + it.key() + "'");
            continue;
        }
        Range r;
        get(it.value(), "min", r.lo);
        get(it.value(), "max", r.hi);
        get(it.value(), "soft", r.soft);
        n.terms.push_back({f, r});
    }
    return n;
}

// LR-381: an indicator scale (Ellenberg L, F, N, T: 1..9, F to 12) read into one field. `anchors` are
// (scale value, field value) pairs, piecewise linear, so a field with a skewed spread (moisture: most of a
// region dry, a little wet) still splits the scale evenly; `half` and `soft` are in scale units.
struct EivAxis {
    Field field{};
    std::vector<std::pair<float, float>> anchors;
    float half = 1.5f, soft = 1.0f;
    std::vector<std::string> skipGroups;   // layers of these groups don't read this axis
    float skipAbove = 1e30f;               // values over this aren't read (F 10..12: in water, the layer's own terms)
    float at(float e) const {
        if (anchors.empty()) return e;
        if (e <= anchors.front().first) return anchors.front().second;
        for (std::size_t k = 1; k < anchors.size(); ++k)
            if (e <= anchors[k].first) {
                const auto [e0, v0] = anchors[k - 1];
                const auto [e1, v1] = anchors[k];
                return v0 + (v1 - v0) * (e - e0) / std::max(1e-6f, e1 - e0);
            }
        return anchors.back().second;
    }
    // the range the species grows in: none below the scale's first anchor, none above its last
    Range range(float e) const {
        Range r;
        const float lo = e - half, hi = e + half;
        if (lo > anchors.front().first) r.lo = at(lo);
        if (hi < anchors.back().first) r.hi = at(hi);
        r.soft = std::max(at(std::min(e + half + soft, anchors.back().first)) - at(e + half),
                          at(e - half) - at(std::max(e - half - soft, anchors.front().first)));
        r.soft = std::max(r.soft, 1e-3f);
        return r;
    }
};

std::map<std::string, EivAxis> eivMap(const Json& j, std::vector<std::string>* errors) {
    std::map<std::string, EivAxis> m;
    if (!j.is_object()) return m;
    for (auto it = j.begin(); it != j.end(); ++it) {
        if (!it.key().empty() && it.key()[0] == '_') continue;
        EivAxis a;
        const std::string f = it.value().value("field", std::string());
        if (!fieldFromName(f, a.field)) {
            if (errors) errors->push_back("eiv_map." + it.key() + ": unknown field '" + f + "'");
            continue;
        }
        for (const Json& p : it.value().value("anchors", Json::array()))
            if (p.is_array() && p.size() == 2) a.anchors.emplace_back(p[0].get<float>(), p[1].get<float>());
        std::sort(a.anchors.begin(), a.anchors.end());
        if (a.anchors.size() < 2) {
            if (errors) errors->push_back("eiv_map." + it.key() + ": needs two anchors or more");
            continue;
        }
        get(it.value(), "half", a.half);
        get(it.value(), "soft", a.soft);
        get(it.value(), "skip_groups", a.skipGroups);
        get(it.value(), "skip_above", a.skipAbove);
        m[it.key()] = a;
    }
    return m;
}

// The species' indicator values as niche terms, only on fields the layer's own niche leaves open.
// A value of null (indifferent, Ellenberg's "x") or an axis with no field (R: no soil pH yet) adds none.
void addSpecies(Layer& L, const std::string& group, const Json& sp, const std::map<std::string, EivAxis>& axes) {
    const Json eiv = sp.value("eiv", Json::object());
    for (const auto& [key, axis] : axes) {
        if (!eiv.contains(key) || !eiv[key].is_number()) continue;
        if (std::find(axis.skipGroups.begin(), axis.skipGroups.end(), group) != axis.skipGroups.end()) continue;
        if (eiv[key].get<float>() > axis.skipAbove) continue;
        const bool set = std::any_of(L.niche.terms.begin(), L.niche.terms.end(),
                                     [&](const auto& t) { return t.first == axis.field; });
        if (!set) L.niche.terms.push_back({axis.field, axis.range(eiv[key].get<float>())});
    }
}

} // namespace

Json readSettingsJson(const std::string& path, std::vector<std::string>* errors) {
    std::ifstream in(path);
    if (!in) return Json::object();
    Json j = Json::parse(in, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        if (errors) errors->push_back(path + ": not a JSON object");
        return Json::object();
    }
    const std::string inc = j.value("species_file", std::string());
    if (!inc.empty()) {
        const std::size_t cut = path.find_last_of("/\\");
        const std::string dir = cut == std::string::npos ? std::string() : path.substr(0, cut + 1);
        std::ifstream sf(dir + inc);
        const Json sp = sf ? Json::parse(sf, nullptr, false) : Json();
        if (!sp.is_object()) {
            if (errors) errors->push_back(path + ": species_file '" + inc + "' missing or not JSON");
        } else {
            Json merged = sp.value("species", Json::object());
            const Json own = j.value("species", Json::object());
            for (auto it = own.begin(); it != own.end(); ++it) merged[it.key()] = it.value();
            j["species"] = merged;
        }
    }
    return j;
}

Settings settingsFromJson(const Json& j, std::vector<std::string>* errors) {
    Settings s;
    if (!j.is_object()) return s;
    if (j.contains("relief")) {
        const Json& r = j["relief"];
        auto& o = s.relief;
        get(r, "size_m", o.sizeM);
        get(r, "cell_m", o.cellM);
        get(r, "macro_cell_m", o.macroCellM);
        get(r, "max_height_m", o.maxHeightM);
        if (r.contains("terraces")) {
            const Json& t = r["terraces"];
            auto& q = o.terraces;
            if (t.contains("step_m")) q.stepMin = t["step_m"][0].get<float>(), q.stepMax = t["step_m"][1].get<float>();
            if (t.contains("riser")) q.riserMin = t["riser"][0].get<float>(), q.riserMax = t["riser"][1].get<float>();
            get(t, "field_m", q.fieldM);
            get(t, "strength", q.strength);
            get(t, "cover", q.cover);
            get(t, "min_m", q.minM);
            get(t, "region_m", q.regionM);
            get(t, "fault_throw_m", q.faultThrowM);
            get(t, "fault_share", q.faultShare);
            get(t, "sea_cliff_m", q.seaCliffM);
            get(t, "river_q", q.riverQ);
            get(t, "river_reach_m", q.riverReachM);
            if (t.contains("river_step_m")) q.riverStepMin = t["river_step_m"][0].get<float>(), q.riverStepMax = t["river_step_m"][1].get<float>();
        }
        get(r, "uplift_base", o.upliftBase);
        get(r, "ranges_uplift", o.rangesUplift);
        get(r, "ranges_scale_m", o.rangesScaleM);
        get(r, "ranges_cover", o.rangesCover);
        get(r, "tilt_m", o.tiltM);
        get(r, "hills_uplift", o.hillsUplift);
        if (r.contains("basins")) {
            const auto& b = r["basins"];
            get(b, "count", o.basins);
            get(b, "radius_min_m", o.basinRadiusMinM);
            get(b, "radius_max_m", o.basinRadiusMaxM);
            get(b, "depth_min_m", o.basinDepthMinM);
            get(b, "depth_max_m", o.basinDepthMaxM);
            get(b, "min_catchment_km2", o.basinMinCatchmentKm2);
            get(b, "max_slope_deg", o.basinMaxSlopeDeg);
        }
        get(r, "hills_scale_m", o.hillsScaleM);
        get(r, "detail_m", o.detailM);
        get(r, "detail_scale_m", o.detailScaleM);
        get(r, "thermal_deg", o.thermalDeg);
        get(r, "thermal_iterations", o.thermalIterations);
        if (r.contains("geology")) {
            const Json& g = r["geology"];
            get(g, "iterations", o.geology.iterations);
            get(g, "diffusion", o.geology.diffusion);
            get(g, "erodibility", o.geology.erodibility);
            get(g, "uplift_rate", o.geology.upliftRate);
        }
        if (r.contains("droplets")) {
            const Json& w = r["droplets"];
            get(w, "drops", o.water.drops);
            get(w, "erosion", o.water.erosion);
            get(w, "deposition", o.water.deposition);
            get(w, "radius", o.water.radius);
        }
    }
    if (j.contains("hydrology")) {
        const Json& h = j["hydrology"];
        auto& o = s.hydrology;
        get(h, "runoff_m3s_km2", o.runoffM3sKm2);
        get(h, "orographic", o.orographic);
        get(h, "channel_min_km2", o.channelMinKm2);
        get(h, "inflow_km2", o.inflowKm2);
        get(h, "width_coef", o.widthCoef);
        get(h, "width_exp", o.widthExp);
        get(h, "depth_coef", o.depthCoef);
        get(h, "depth_exp", o.depthExp);
        get(h, "min_width_m", o.minWidthM);
        get(h, "min_depth_m", o.minDepthM);
        get(h, "freeboard_m", o.freeboardM);
        get(h, "meander", o.meander);
        get(h, "meander_wavelength", o.meanderWavelength);
        get(h, "meander_max_cells", o.meanderMaxCells);
        get(h, "bank_slope", o.bankSlope);
        get(h, "bank_width_min_m", o.bankWidthMin);
        get(h, "fall_slope", o.fallSlope);
        get(h, "fall_step_m", o.fallStepM);
        get(h, "riffle_slope", o.riffleSlope);
        get(h, "rapid_slope", o.rapidSlope);
        get(h, "riffle_shallowing", o.riffleShallowing);
        get(h, "lake_min_depth_m", o.lakeMinDepthM);
        get(h, "lake_min_area_m2", o.lakeMinAreaM2);
        get(h, "marsh_depth_m", o.marshDepthM);
        get(h, "shore_band_m", o.shoreBandM);
    }
    if (j.contains("ecology")) {
        const Json& e = j["ecology"];
        auto& o = s.ecology;
        get(e, "moisture_twi", o.moistureTwi);
        get(e, "moisture_hand", o.moistureHand);
        get(e, "moisture_shore", o.moistureShore);
        get(e, "hand_scale_m", o.handScaleM);
        get(e, "twi_lo", o.twiLo);
        get(e, "twi_hi", o.twiHi);
        get(e, "sun_azimuth_deg", o.sunAzimuthDeg);
        get(e, "sun_altitude_deg", o.sunAltitudeDeg);
        get(e, "soil_base", o.soilBase);
        get(e, "soil_slope", o.soilSlope);
        get(e, "soil_concave", o.soilConcave);
        get(e, "soil_alluvium", o.soilAlluvium);
        get(e, "cliff_deg", o.cliffDeg);
        get(e, "scree_radius_m", o.screeRadiusM);
        get(e, "outcrop_deg", o.outcropDeg);
        get(e, "marsh_hand_m", o.marshHandM);
        get(e, "marsh_slope_deg", o.marshSlopeDeg);
        get(e, "marsh_patch_scale_m", o.marshPatchScaleM);
        get(e, "temp_c", o.tempC);
        get(e, "wind_azimuth_deg", o.windAzimuthDeg);
        get(e, "dry_bed_min_km2", o.dryBedMinKm2);
        get(e, "gully_min_deg", o.gullyMinDeg);
        get(e, "canopy_shade", o.canopyShade);
        if (e.contains("forest")) {
            const Json& f = e["forest"];
            o.forest = niche(f.value("niche", Json::object()), "ecology.forest", errors);
            get(f, "patch_scale_m", o.forestPatchScaleM);
            get(f, "patch_weight", o.forestPatchWeight);
            get(f, "cover", o.forestCover);
            get(f, "soft", o.forestSoft);
            get(f, "blur", o.forestBlur);
            get(f, "grove_scale_m", o.groveScaleM);
            get(f, "grove_lo", o.groveLo);
            get(f, "grove_hi", o.groveHi);
        }
        // LR-390: what a macro world's biome lets grow
        if (e.contains("biomes") && e["biomes"].is_object()) {
            o.biomes.clear();
            for (auto it = e["biomes"].begin(); it != e["biomes"].end(); ++it) {
                if (!it.value().is_object()) {
                    if (errors) errors->push_back("ecology.biomes." + it.key() + ": not an object");
                    continue;
                }
                EcologySettings::BiomeCover b;
                get(it.value(), "wood", b.wood);
                get(it.value(), "marsh", b.marsh);
                o.biomes[it.key()] = b;
            }
        }
        get(e, "biome_smooth_m", o.biomeSmoothM);
    }
    if (j.contains("trails")) {
        const Json& t = j["trails"];
        auto& o = s.trails;
        get(t, "auto_sites", o.autoSites);
        get(t, "site_min_apart_m", o.siteMinApartM);
        get(t, "site_margin_share", o.siteMarginShare);
        if (t.contains("site")) o.site = niche(t["site"], "trails.site", errors);
        get(t, "width_m", o.widthM);
        get(t, "grade_cost", o.gradeCost);
        get(t, "forest_cost", o.forestCost);
        get(t, "ford_max_depth_m", o.fordMaxDepthM);
        get(t, "ford_cost", o.fordCost);
        get(t, "reuse", o.reuse);
        get(t, "extra_links", o.extraLinks);
    }
    for (const Json& g : j.value("groups", Json::array())) {
        Group G;
        get(g, "id", G.id);
        get(g, "spacing_m", G.spacingM);
        get(g, "density", G.density);
        if (g.contains("niche")) G.niche = niche(g["niche"], "group " + G.id, errors);
        if (g.contains("strata")) {
            const Json& t = g["strata"];
            get(t, "interval_m", G.strata.intervalM);
            get(t, "dip", G.strata.dip);
            get(t, "wave_m", G.strata.waveM);
            get(t, "wave_amp_m", G.strata.waveAmpM);
            get(t, "run_m", G.strata.runM);
            get(t, "gap", G.strata.gap);
            get(t, "hard", G.strata.hard);
        }
        s.groups.push_back(G);
    }
    const Json species = j.value("species", Json::object());
    const auto axes = eivMap(j.value("eiv_map", Json::object()), errors);
    for (const Json& l : j.value("layers", Json::array())) {
        Layer L;
        get(l, "id", L.id);
        const std::string group = l.value("group", std::string());
        L.group = -1;
        for (std::size_t g = 0; g < s.groups.size(); ++g)
            if (s.groups[g].id == group) L.group = int(g);
        if (L.group < 0) {
            if (errors) errors->push_back("layer " + L.id + ": unknown group '" + group + "'");
            continue;
        }
        L.niche = niche(l.value("niche", Json::object()), "layer " + L.id, errors);
        if (l.contains("strata")) {
            L.hasStrata = true;
            get(l["strata"], "min", L.strata.lo);
            get(l["strata"], "max", L.strata.hi);
            get(l["strata"], "soft", L.strata.soft);
            get(l["strata"], "line", L.strataLine);
        }
        get(l, "size_field_m", L.sizeFieldM);
        get(l, "weight", L.weight);
        if (l.contains("height_m") && l["height_m"].is_array() && l["height_m"].size() == 2) {
            L.heightMin = l["height_m"][0].get<float>();
            L.heightMax = l["height_m"][1].get<float>();
        }
        get(l, "radius_m", L.radiusM);
        get(l, "draw_m", L.drawM);
        get(l, "sink", L.sink);
        const std::string water = l.value("water", std::string("no"));
        L.water = water == "only" ? WaterMode::Only : water == "allow" ? WaterMode::Allow : WaterMode::No;
        get(l, "clump_scale_m", L.clumpScaleM);
        get(l, "clump", L.clump);
        if (l.contains("cluster")) {   // LR-381: {"parent_m", "sigma_m", "parent_p", "strength"}
            const Json& c = l["cluster"];
            get(c, "parent_m", L.clusterParentM);
            get(c, "sigma_m", L.clusterSigmaM);
            get(c, "parent_p", L.clusterParentP);
            get(c, "strength", L.cluster);
        }
        get(l, "shade", L.shade);
        get(l, "species", L.species);
        if (!L.species.empty()) {
            if (!species.contains(L.species)) {
                if (errors) errors->push_back("layer " + L.id + ": unknown species '" + L.species + "'");
            } else {
                addSpecies(L, group, species[L.species], axes);
            }
        }
        L.rgb = rgb(l.value("rgb", Json()), L.rgb);
        if (l.contains("art")) {   // how a client draws it: {"name": model kind, "height_m": the model's height}
            get(l["art"], "name", L.art);
            get(l["art"], "height_m", L.artHeightM);
        }
        // one group's objects are at least `spacing` apart: a footprint wider than half of it
        // would let two overlap
        const float half = 0.5f * s.groups[std::size_t(L.group)].spacingM;
        if (L.radiusM > half) {
            if (errors) errors->push_back("layer " + L.id + ": radius_m over half its group's spacing_m");
            L.radiusM = half;
        }
        s.layers.push_back(L);
    }
    // LR-381: "near": [{"layer": id, "radius_m", "gain"}], resolved once every layer is known
    for (const Json& l : j.value("layers", Json::array())) {
        const std::string id = l.value("id", std::string());
        auto self = std::find_if(s.layers.begin(), s.layers.end(), [&](const Layer& L) { return L.id == id; });
        if (self == s.layers.end()) continue;
        for (const Json& nj : l.value("near", Json::array())) {
            Layer::Near nr;
            const std::string other = nj.value("layer", std::string());
            for (std::size_t q = 0; q < s.layers.size(); ++q)
                if (s.layers[q].id == other) nr.layer = int(q);
            if (nr.layer < 0) {
                if (errors) errors->push_back("layer " + id + ": near unknown layer '" + other + "'");
                continue;
            }
            get(nj, "radius_m", nr.radiusM);
            get(nj, "gain", nr.gain);
            self->near.push_back(nr);
        }
    }
    for (const Json& g : j.value("ground", Json::array())) {
        GroundLayer G;
        get(g, "id", G.id);
        G.niche = niche(g.value("niche", Json::object()), "ground " + G.id, errors);
        get(g, "weight", G.weight);
        G.rgb = rgb(g.value("rgb", Json()), G.rgb);
        get(g, "art", G.art);
        s.ground.push_back(G);
    }
    return s;
}

} // namespace lr::landscape

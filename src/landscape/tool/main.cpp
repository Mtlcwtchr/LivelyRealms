// LR-378: lr_landscape - generate a landscape from content/world/landscape.json and write a top-down
// preview (PPM: ground layers, hillshade, water by depth, every object as its crown with a shadow)
// and a summary (JSON: rivers, lakes, trails, objects a layer, time). For looking at the generator
// without a client; the clients read the same module.
//
//   lr_landscape [--settings content/world/landscape.json] [--seed 1] [--size 1024] [--px 1]
//                [--x0 0 --y0 0 --view 0] [--out out/landscape]
//   --view: the side in metres of a close-up from (x0, y0); 0: the whole region

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <string>

#include <nlohmann/json.hpp>

#include "landscape/landscape.hpp"
#include "landscape/settings_json.hpp"

using namespace lr::landscape;

namespace {

struct Image {
    int w = 0, h = 0;
    std::vector<float> rgb;
    void set(int x, int y, float r, float g, float b) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        float* p = &rgb[(std::size_t(y) * std::size_t(w) + std::size_t(x)) * 3];
        p[0] = r;
        p[1] = g;
        p[2] = b;
    }
    void mul(int x, int y, float k) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        float* p = &rgb[(std::size_t(y) * std::size_t(w) + std::size_t(x)) * 3];
        for (int c = 0; c < 3; ++c) p[c] *= k;
    }
    bool write(const std::string& path) const {
        std::ofstream f(path, std::ios::binary);
        if (!f) return false;
        f << "P6\n" << w << " " << h << "\n255\n";
        for (const float v : rgb) f.put(char(std::uint8_t(std::clamp(v, 0.f, 255.f))));
        return bool(f);
    }
};

} // namespace

int main(int argc, char** argv) {
    std::string settingsPath = std::string(LR_SIM_SOURCE_DIR) + "/content/world/landscape.json";
    std::string out = "landscape";
    std::uint32_t seed = 1;
    float size = 0, px = 1, x0 = 0, y0 = 0, view = 0;
    for (int a = 1; a + 1 < argc; a += 2) {
        const std::string k = argv[a], v = argv[a + 1];
        if (k == "--settings") settingsPath = v;
        else if (k == "--seed") seed = std::uint32_t(std::stoul(v));
        else if (k == "--size") size = std::stof(v);
        else if (k == "--px") px = std::stof(v);
        else if (k == "--out") out = v;
        else if (k == "--x0") x0 = std::stof(v);
        else if (k == "--y0") y0 = std::stof(v);
        else if (k == "--view") view = std::stof(v);
    }
    if (!std::ifstream(settingsPath)) {
        std::cerr << "no settings: " << settingsPath << "\n";
        return 2;
    }
    std::vector<std::string> errors;
    Settings s = settingsFromJson(readSettingsJson(settingsPath, &errors), &errors);
    for (const auto& e : errors) std::cerr << "settings: " << e << "\n";
    if (size > 0) s.relief.sizeM = size;

    const auto t0 = std::chrono::steady_clock::now();
    const Landscape l = generate(s, seed);
    const auto t1 = std::chrono::steady_clock::now();
    if (view <= 0) {
        x0 = y0 = 0;
        view = l.extentM();
    }
    const std::vector<Object> objs = scatter(l, {x0 - 8, y0 - 8, x0 + view + 8, y0 + view + 8});
    const auto t2 = std::chrono::steady_clock::now();

    // Ground: layer colours, hillshade from the north-west, water by depth.
    Image img;
    img.w = img.h = int(view / px);
    img.rgb.assign(std::size_t(img.w) * std::size_t(img.h) * 3, 0.f);
    std::vector<float> zbuf(std::size_t(img.w) * std::size_t(img.h));
    for (int y = 0; y < img.h; ++y)
        for (int x = 0; x < img.w; ++x) zbuf[std::size_t(y) * std::size_t(img.w) + std::size_t(x)] = l.groundAt({x0 + x * px, y0 + y * px});
    for (int y = 0; y < img.h; ++y)
        for (int x = 0; x < img.w; ++x) {
            const P2 p{x0 + x * px, y0 + y * px};
            const auto Z = [&](int a, int b) {
                return zbuf[std::size_t(std::clamp(b, 0, img.h - 1)) * std::size_t(img.w) + std::size_t(std::clamp(a, 0, img.w - 1))];
            };
            const float gx = (Z(x + 1, y) - Z(x - 1, y)) / (2 * px), gy = (Z(x, y + 1) - Z(x, y - 1)) / (2 * px);
            const float shade = std::clamp(0.75f + (-gx * -0.6f - gy * -0.6f) * 0.9f, 0.45f, 1.25f);
            const auto w = groundWeights(l, p);
            float r = 0, g = 0, b = 0;
            for (std::size_t k = 0; k < w.size(); ++k) {
                r += w[k] * s.ground[k].rgb[0];
                g += w[k] * s.ground[k].rgb[1];
                b += w[k] * s.ground[k].rgb[2];
            }
            r *= shade;
            g *= shade;
            b *= shade;
            float surf = 0;
            if (l.waterAt(p, &surf)) {
                const float depth = std::max(0.f, surf - Z(x, y));
                const float t = std::clamp(depth / 2.5f, 0.15f, 0.92f);
                r = r * (1 - t) + 38 * t;
                g = g * (1 - t) + 72 * t;
                b = b * (1 - t) + 104 * t;
                const float foam = l.fieldAt(Field::Riffle, p);
                if (foam > 0.5f) {
                    r += 40 * foam;
                    g += 44 * foam;
                    b += 40 * foam;
                }
            }
            img.set(x, y, r, g, b);
        }
    // Objects: shadows first, then crowns from the lowest to the highest.
    std::vector<const Object*> order;
    for (const Object& o : objs) order.push_back(&o);
    std::stable_sort(order.begin(), order.end(), [](const Object* a, const Object* b) { return a->height < b->height; });
    for (const Object* o : order) {
        const float rad = std::max(0.6f, o->draw) / px, off = std::min(o->height * 0.25f, 4.f) / px;
        const int cx = int((o->p.x - x0) / px + off), cy = int((o->p.y - y0) / px + off);
        for (int dy = -int(rad) - 1; dy <= int(rad) + 1; ++dy)
            for (int dx = -int(rad) - 1; dx <= int(rad) + 1; ++dx)
                if (dx * dx + dy * dy <= rad * rad) img.mul(cx + dx, cy + dy, 0.82f);
    }
    for (const Object* o : order) {
        const Layer& L = s.layers[o->layer];
        const float rad = std::max(0.6f, o->draw) / px;
        const int cx = int((o->p.x - x0) / px), cy = int((o->p.y - y0) / px);
        for (int dy = -int(rad) - 1; dy <= int(rad) + 1; ++dy)
            for (int dx = -int(rad) - 1; dx <= int(rad) + 1; ++dx) {
                const float d2 = float(dx * dx + dy * dy);
                if (d2 > rad * rad) continue;
                const float lit = std::clamp(1.05f - 0.35f * std::sqrt(d2) / rad - 0.25f * float(dx + dy) / (2 * rad), 0.55f, 1.25f);
                img.set(cx + dx, cy + dy, L.rgb[0] * lit, L.rgb[1] * lit, L.rgb[2] * lit);
            }
    }
    const bool ok = img.write(out + ".ppm");

    std::map<std::string, int> perLayer;
    for (const Object& o : objs) ++perLayer[s.layers[o.layer].id];
    float longest = 0, maxQ = 0;
    for (const River& r : l.rivers) {
        float len = 0;
        for (std::size_t k = 1; k < r.pts.size(); ++k)
            len += std::hypot(r.pts[k].p.x - r.pts[k - 1].p.x, r.pts[k].p.y - r.pts[k - 1].p.y);
        longest = std::max(longest, len);
        for (const RiverPoint& p : r.pts) maxQ = std::max(maxQ, p.discharge);
    }
    nlohmann::json sum;
    sum["seed"] = seed;
    sum["size_m"] = l.extentM();
    sum["generate_ms"] = std::chrono::duration<double, std::milli>(t1 - t0).count();
    sum["scatter_ms"] = std::chrono::duration<double, std::milli>(t2 - t1).count();
    sum["rivers"] = l.rivers.size();
    sum["longest_river_m"] = longest;
    sum["max_discharge_m3s"] = maxQ;
    sum["lakes"] = l.lakes.size();
    sum["trails"] = l.trails.size();
    sum["sites"] = l.sites.size();
    sum["fords"] = l.fords.size();
    sum["objects"] = objs.size();
    sum["per_layer"] = perLayer;
    // shares of the region: how much is forest, water, marsh, bare rock, talus; how steep
    {
        const auto& F = l.fields;
        const std::size_t cells = l.ground.heights.size();
        double forest = 0, water = 0, marsh = 0, outcrop = 0, scree = 0;
        std::vector<float> slopes(F[int(Field::Slope)]);
        for (std::size_t k = 0; k < cells; ++k) {
            forest += F[int(Field::Forest)][k] > 0.5f;
            water += F[int(Field::WaterDepth)][k] > 0.f;
            marsh += F[int(Field::Marsh)][k] > 0.5f;
            outcrop += F[int(Field::Outcrop)][k] > 0.5f;
            scree += F[int(Field::Scree)][k] > 0.25f;
        }
        std::sort(slopes.begin(), slopes.end());
        sum["share"] = {{"forest", forest / double(cells)}, {"water", water / double(cells)}, {"marsh", marsh / double(cells)},
                        {"outcrop", outcrop / double(cells)}, {"scree", scree / double(cells)}};
        sum["slope_p50_p90"] = {slopes[cells / 2], slopes[cells * 9 / 10]};
        // LR-381: the spread of the fields that species' indicator values are read against
        for (Field f : {Field::Moisture, Field::Soil, Field::Light, Field::Sun, Field::TempC}) {
            std::vector<float> v;
            for (std::size_t k = 0; k < cells; ++k)
                if (F[int(Field::WaterDepth)][k] <= 0.f) v.push_back(F[int(f)][k]);
            if (v.empty()) continue;
            std::sort(v.begin(), v.end());
            sum["field_p10_p50_p90"][fieldName(f)] = {v[v.size() / 10], v[v.size() / 2], v[v.size() * 9 / 10]};
        }
        std::vector<float> lens;
        for (const River& r : l.rivers) {
            float len = 0;
            for (std::size_t k = 1; k < r.pts.size(); ++k)
                len += std::hypot(r.pts[k].p.x - r.pts[k - 1].p.x, r.pts[k].p.y - r.pts[k - 1].p.y);
            lens.push_back(len);
        }
        std::sort(lens.rbegin(), lens.rend());
        lens.resize(std::min<std::size_t>(lens.size(), 8));
        sum["river_lengths_m"] = lens;
        std::vector<float> lakeAreas;
        for (const Lake& k : l.lakes) lakeAreas.push_back(k.areaM2);
        sum["lake_areas_m2"] = lakeAreas;
        nlohmann::json places = nlohmann::json::array();
        for (const Lake& k : l.lakes) places.push_back({{"lake", k.areaM2}, {"x", k.centre.x}, {"y", k.centre.y}});
        for (const Ford& f : l.fords) places.push_back({{"ford", f.depth}, {"x", f.p.x}, {"y", f.p.y}});
        for (const Site& t : l.sites) places.push_back({{"site", t.score}, {"x", t.p.x}, {"y", t.p.y}});
        sum["places"] = places;
    }
    std::ofstream(out + ".json") << sum.dump(1) << "\n";
    sum.erase("per_layer");
    std::cout << sum.dump() << "\n";
    return ok ? 0 : 1;
}

// LR-201: see nature_place.hpp. The bodies are the window's (window2d.cpp, LR-179..LR-185) moved here unchanged.
#include "client2d/nature_place.hpp"

#include <algorithm>
#include <cmath>

namespace lr::client2d {

std::uint32_t NaturePlacer::hash2(int x, int y, std::uint32_t seed) {
    std::uint32_t h = std::uint32_t(x) * 374761393u + std::uint32_t(y) * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
double NaturePlacer::noise2(double x, double y, std::uint32_t seed) {
    const double fx = std::floor(x), fy = std::floor(y);
    const int xi = int(fx), yi = int(fy);
    const double tx = x - fx, ty = y - fy, u = tx * tx * (3 - 2 * tx), v = ty * ty * (3 - 2 * ty);
    auto h = [&](int a, int b) { return double(hash2(a, b, seed) & 0xffff) / 65535.0; };
    const double a = h(xi, yi) + (h(xi + 1, yi) - h(xi, yi)) * u, b = h(xi, yi + 1) + (h(xi + 1, yi + 1) - h(xi, yi + 1)) * u;
    return a + (b - a) * v;
}

void NaturePlacer::load(const Json& NATURE, const Json& NART, bool art, const std::function<bool(const std::string&)>& hasSprite,
                        const Json& PAINT) {
    scatterRules.clear();
    const Json sc = NATURE.value("scatter", Json::object());
    seed = std::uint32_t(sc.value("seed", 1));
    clumpM = std::max(2.0, sc.value("clump_m", 22.0)), clearM = sc.value("clear_m", 2.0);
    const Json sn = PAINT.value("snow", Json::object());
    snowFrom = sn.value("from_m", 1e9), snowProm = sn.value("prominence_m", 0.0), snowPromR = std::clamp(sn.value("prominence_r_m", 64.0), 8.0, 128.0);
    Json gr = sc.value("ground", Json::object());
    if (art && NART.contains("scatter_ground") && NART["scatter_ground"].is_object())
        for (const auto& [g, list] : NART["scatter_ground"].items()) gr[g] = list;
    auto names = [&](const Json& l) {
        std::vector<std::string> out;
        if (l.is_array())
            for (const auto& n : l)
                if (n.is_string() && hasSprite(n.get<std::string>())) out.push_back(n.get<std::string>());
        return out;
    };
    for (const auto& [g, list] : gr.items()) {
        if (!list.is_array()) continue;
        for (const auto& r : list) {
            ScatterRule q;
            q.pick = names(r.value("pick", Json::array()));
            if (r.contains("sets") && r["sets"].is_object())
                for (const auto& [set, l] : r["sets"].items())
                    if (auto v = names(l); !v.empty()) q.pickBy[set] = std::move(v);
            q.n = r.value("n", 0.0);
            q.clump = std::clamp(r.value("clump", 0.0), 0.0, 1.0);
            q.slopeMin = r.value("slope_min", -1.0);
            q.slopeMax = r.value("slope_max", 1e9);
            q.shadow = r.value("shadow", false);
            q.clearBelow = r.value("clear_below", 0.0);
            q.space = r.value("space_m", q.shadow ? 1.0 : 0.0);
            q.edge = r.value("edge_m", q.shadow ? 1.8 : 0.0);
            if (!q.pick.empty() && q.n > 0) scatterRules[g].push_back(std::move(q));
        }
    }
    forest = ForestCfg{};
    if (const Json fo = art ? NART.value("forests", Json::object()) : Json::object(); fo.is_object() && fo.contains("sets")) {
        ForestCfg& f = forest;
        f.step = std::max(1.0, fo.value("step_m", f.step)), f.jitter = fo.value("jitter", f.jitter), f.groveM = std::max(4.0, fo.value("grove_m", f.groveM));
        f.noiseM = std::max(4.0, fo.value("noise_m", f.noiseM)), f.clearLo = fo.value("clear_lo", f.clearLo), f.clearHi = fo.value("clear_hi", f.clearHi);
        f.slopeMax = fo.value("slope_max", f.slopeMax), f.edgeM = fo.value("edge_m", f.edgeM), f.lead = fo.value("lead", f.lead), f.second = fo.value("second", f.second);
        if (const Json sz = fo.value("size", Json::array()); sz.size() >= 2) f.sizeLo = sz[0].get<double>(), f.sizeHi = sz[1].get<double>();
        const Json grounds = fo.value("grounds", Json::object());
        for (const auto& [g, v] : grounds.items())
            if (v.is_number()) f.grounds[g] = v.get<double>();
        for (const auto& b : fo.value("bands", Json::array()))
            if (b.is_number()) f.bands.push_back(b.get<double>());
        const Json sh = fo.value("shrubs", Json::object());
        f.shrubStep = std::max(0.5, sh.value("step_m", f.shrubStep)), f.shrubBase = sh.value("base", f.shrubBase), f.shrubEdge = sh.value("edge", f.shrubEdge), f.shrubNear = sh.value("near_tree_m", f.shrubNear);
        static const char* bandNames[4] = {"low", "mid", "high", "krumm"};
        for (const auto& [set, e] : fo["sets"].items()) {
            ForestCfg::Kinds k;
            for (int b = 0; b < 4; ++b)
                for (const auto& n : e.value(bandNames[b], Json::array()))
                    if (n.is_string() && hasSprite(n.get<std::string>())) k.band[b].push_back(n.get<std::string>());
            for (const auto& n : e.value("shrubs", Json::array()))
                if (n.is_string() && hasSprite(n.get<std::string>())) k.shrubs.push_back(n.get<std::string>());
            f.sets[set] = std::move(k);
        }
        if (const Json cr = fo.value("critters", Json::object()); cr.is_object()) {
            f.crStep = std::max(4.0, cr.value("step_m", f.crStep)), f.crChance = cr.value("chance", f.crChance), f.crMinDen = cr.value("min_density", f.crMinDen);
            f.crRange = cr.value("range_m", f.crRange), f.crSpeed = std::max(0.1, cr.value("speed_mps", f.crSpeed)), f.crCycle = std::max(2.0, cr.value("cycle_s", f.crCycle));
            const Json crs = cr.value("sets", Json::object());   // a local: items() of a temporary dangles
            for (const auto& [set, list] : crs.items())
                for (const auto& n : list)
                    if (n.is_string()) f.crSets[set].push_back(n.get<std::string>());
        }
        f.on = !f.sets.empty() && fo.value("enabled", true);
    }
    clusterRules.clear();
    if (art && NART.contains("clusters") && NART["clusters"].is_array()) {
        std::uint32_t k = 0;
        for (const auto& r : NART["clusters"]) {
            ClusterRule q;
            q.seed = 1850u + 97u * k++;
            for (const auto& g : r.value("grounds", Json::array()))
                if (g.is_string()) q.grounds.push_back(g.get<std::string>());
            const std::string wh = r.value("where", std::string("flat"));
            q.where = wh == "foot" ? 1 : wh == "slope" ? 2 : wh == "cliff" ? 3 : wh == "any" ? -1 : 0;
            q.faceSouth = r.value("face_south", false);
            q.every = std::max(2.0, r.value("every_m", 20.0)), q.chance = r.value("chance", 0.5), q.radius = std::max(0.5, r.value("radius_m", 4.0));
            if (const Json c = r.value("count", Json::array()); c.is_array() && c.size() >= 2) q.cmin = c[0].get<int>(), q.cmax = std::max(q.cmin, c[1].get<int>());
            q.core = names(r.value("core", Json::array())), q.rim = names(r.value("rim", Json::array()));
            if (r.contains("sets") && r["sets"].is_object())
                for (const auto& [set, e] : r["sets"].items())
                    if (e.is_object()) q.sets[set] = {names(e.value("core", Json::array())), names(e.value("rim", Json::array()))};
            q.shadow = r.value("shadow", false);
            if (!q.grounds.empty() && (!q.core.empty() || !q.rim.empty() || !q.sets.empty())) clusterRules.push_back(std::move(q));
        }
    }
}

void NaturePlacer::placeForest(const NatureChunk& c, const NatureLand& land, std::vector<NatureDecor>& decor,
                               std::vector<NatureCritter>* critters) const {
    const int x0 = c.x0, y0 = c.y0, w = c.w, h = c.h;
    const std::string &ground = *c.ground, &crop = *c.crop, &placeSet = *c.set;
    const std::vector<std::string>& names = *c.names;
    const std::vector<std::uint8_t>* pcells = c.pcells;
    std::vector<std::uint8_t>& B = *c.busy;
    const ForestCfg& f = forest;
    auto ks = f.sets.find(placeSet);
    if (ks == f.sets.end()) ks = f.sets.find("default");
    if (ks == f.sets.end()) return;
    const ForestCfg::Kinds& K = ks->second;
    std::vector<double> gden(names.size(), 0.0);
    for (std::size_t g = 0; g < names.size(); ++g)
        if (const auto it = f.grounds.find(names[g]); it != f.grounds.end()) gden[g] = it->second;
    auto cellOf = [&](double x, double y) -> long long {
        const int lx = int(std::floor(x)) - x0, ly = int(std::floor(y)) - y0;
        return lx < 0 || ly < 0 || lx >= w || ly >= h ? -1 : (long long)(ly * w + lx);
    };
    // the ground's own density, softened over the neighbours (a wood thins toward its border)
    auto groundDen = [&](double x, double y) {
        double sum = 0;
        int n = 0;
        for (int dy = -2; dy <= 2; ++dy)
            for (int dx = -2; dx <= 2; ++dx) {
                const long long i = cellOf(x + dx * 1.5, y + dy * 1.5);
                if (i < 0) continue;
                const int g = ground[std::size_t(i)] - 97;
                const bool painted = pcells && (*pcells)[std::size_t(i)] && (*pcells)[std::size_t(i)] != 3;   // rock, snow
                sum += g >= 0 && g < int(gden.size()) && !painted ? gden[std::size_t(g)] : 0.0;
                ++n;
            }
        return n ? sum / n : 0.0;
    };
    auto smooth = [](double a, double b, double v) { const double t = std::clamp((v - a) / std::max(1e-6, b - a), 0.0, 1.0); return t * t * (3 - 2 * t); };
    auto density = [&](double x, double y) {
        double d = groundDen(x, y);
        if (d <= 0) return 0.0;
        const double gn = noise2(x / f.noiseM, y / f.noiseM, 1851u) * 0.7 + noise2(x / (f.noiseM * 0.4), y / (f.noiseM * 0.4), 1852u) * 0.3;
        return d * smooth(f.clearLo, f.clearHi, gn);   // the clearings: where the groves' noise is low
    };
    // the height band as the snow sees it (terrain_paint.json snow): snow lies above from_m AND prominence_m over the lowest
    // ground in prominence_r_m, so a high valley's floor is not the tree line; t reaches 1 where the snow begins
    auto band = [&](double x, double y, double z) {
        if (f.bands.size() < 3 || snowFrom > 1e8) return 0;
        double lo = z;
        for (int q = 0; q < 16; ++q) {
            const double r = (q & 1 ? 1.0 : 0.5) * snowPromR, a = q * 0.3927;
            lo = std::min(lo, land.height(x + std::cos(a) * r, y + std::sin(a) * r));
        }
        const double t = std::min(z / std::max(1.0, snowFrom), snowProm > 0 ? 0.5 + 0.5 * (z - lo) / snowProm : 1e9);
        return t < f.bands[0] ? 0 : t < f.bands[1] ? 1 : t < f.bands[2] ? 2 : (f.bands.size() > 3 && t > f.bands[3] ? 4 : 3);
    };
    auto level = [&](double x, double y, double r) {
        const double h0 = land.height(x, y);
        for (int q = 0; q < 8; ++q) {
            const double ax = std::cos(q * 0.7854), ay = std::sin(q * 0.7854);
            // an even slope passes; a drop or a step under the crown (the slope steepening round the tree) does not
            if (std::abs(land.height(x + ax * r, y + ay * r) - h0) > 0.4 + 1.5 * f.slopeMax * r || std::abs(land.height(x + ax * r * 0.5, y + ay * r * 0.5) - h0) > 0.25 + 0.75 * f.slopeMax * r) return false;
        }
        return true;
    };
    std::vector<std::pair<double, double>> trees;
    // trees: one candidate a lattice cell of the footprint, jittered
    const double s = f.step;
    for (int iy = int(std::floor((y0 - s) / s)); iy <= int(std::floor((y0 + h + s) / s)); ++iy)
        for (int ix = int(std::floor((x0 - s) / s)); ix <= int(std::floor((x0 + w + s) / s)); ++ix) {
            const std::uint32_t hc = hash2(ix, iy, 18510u);
            const double px = (ix + 0.5 + (double(hc & 0xff) / 255.0 - 0.5) * f.jitter) * s, py = (iy + 0.5 + (double((hc >> 8) & 0xff) / 255.0 - 0.5) * f.jitter) * s;
            const double d = density(px, py);
            if (double((hc >> 16) & 0xffff) / 65536.0 >= d) continue;
            const long long ci = cellOf(px, py);
            const bool mine = ci >= 0;
            if (mine && (B[std::size_t(ci)] || (std::size_t(ci) < crop.size() && crop[std::size_t(ci)] != '.'))) continue;
            const double z = land.height(px, py);
            const double sl = std::hypot(land.height(px + 1, py) - land.height(px - 1, py), land.height(px, py + 1) - land.height(px, py - 1)) / 2;
            if (sl > f.slopeMax || !level(px, py, f.edgeM)) continue;
            const int b = band(px, py, z);
            if (b > 3 || K.band[b].empty()) continue;
            trees.push_back({px, py});
            if (!mine) continue;
            // the grove's leading kind, a second one, now and then any other of the band
            const std::vector<std::string>& kinds = K.band[b];
            const int gx = int(std::floor(px / f.groveM)), gy = int(std::floor(py / f.groveM));
            const std::uint32_t hg = hash2(gx, gy, 18520u + std::uint32_t(b));
            const double u = double((hc >> 4) & 0xfff) / 4096.0;
            const std::size_t lead = hg % kinds.size(), second = (lead + 1 + (hg >> 8) % std::max<std::size_t>(1, kinds.size() - 1)) % kinds.size();
            const std::size_t pick = u < f.lead ? lead : u < f.lead + f.second ? second : std::size_t(hash2(ix, iy, 18530u) % kinds.size());
            NatureDecor dc;
            dc.x = float(px), dc.y = float(py);
            dc.art = &kinds[pick];
            dc.shadow = true;
            dc.snow = land.snowy(px, py);
            dc.flip = (hc >> 28) & 1;
            // big and old inside the wood, young toward its edge and the clearings
            const double inner = std::clamp((d - 0.25) / 0.6, 0.0, 1.0);
            dc.scale = float((f.sizeLo + (f.sizeHi - f.sizeLo) * inner) * (0.9 + 0.2 * double((hc >> 24) & 0xf) / 15.0) * (b == 3 ? 0.7 : 1.0));
            decor.push_back(dc);
            B[std::size_t(ci)] = 2;
        }
    // LR-185: the woods' animals: a home on the wood's ground (in the glades and at the edge as well), even, below the high band
    auto cs = f.crSets.find(placeSet);
    if (cs == f.crSets.end()) cs = f.crSets.find("default");
    if (cs != f.crSets.end() && !cs->second.empty()) {
        const double t = f.crStep;
        for (int iy = int(std::floor(y0 / t)); iy <= int(std::floor((y0 + h) / t)); ++iy)
            for (int ix = int(std::floor(x0 / t)); ix <= int(std::floor((x0 + w) / t)); ++ix) {
                const std::uint32_t hc = hash2(ix, iy, 18560u);
                if (double(hc & 0xffff) / 65536.0 >= f.crChance) continue;
                const double px = (ix + 0.2 + 0.6 * double((hc >> 16) & 0xff) / 255.0) * t, py = (iy + 0.2 + 0.6 * double((hc >> 24) & 0xff) / 255.0) * t;
                if (cellOf(px, py) < 0 || groundDen(px, py) < f.crMinDen) continue;   // the wood's ground, its glades too: under the crowns they are not seen
                const double sl = std::hypot(land.height(px + 1, py) - land.height(px - 1, py), land.height(px, py + 1) - land.height(px, py - 1)) / 2;
                if (sl > f.slopeMax || band(px, py, land.height(px, py)) > 2) continue;
                NatureCritter cr;
                cr.hx = float(px), cr.hy = float(py), cr.range = float(f.crRange);
                cr.seed = hash2(ix, iy, 18561u);
                cr.kind = &cs->second[cr.seed % cs->second.size()];
                if (critters) critters->push_back(cr);
            }
    }
    // shrubs: at the wood's edge and in the clearings' rims, a few under the trees, never on a trunk
    if (K.shrubs.empty()) return;
    const double t = f.shrubStep;
    for (int iy = int(std::floor(y0 / t)); iy <= int(std::floor((y0 + h) / t)); ++iy)
        for (int ix = int(std::floor(x0 / t)); ix <= int(std::floor((x0 + w) / t)); ++ix) {
            const std::uint32_t hc = hash2(ix, iy, 18540u);
            const double px = (ix + 0.5 + (double(hc & 0xff) / 255.0 - 0.5) * 0.9) * t, py = (iy + 0.5 + (double((hc >> 8) & 0xff) / 255.0 - 0.5) * 0.9) * t;
            const long long ci = cellOf(px, py);
            if (ci < 0 || B[std::size_t(ci)] || (std::size_t(ci) < crop.size() && crop[std::size_t(ci)] != '.')) continue;
            const double g = groundDen(px, py);
            if (g <= 0) continue;
            const double d = density(px, py) / std::max(1e-6, g);   // 0 in a clearing, 1 deep in the wood
            const double edge = 4 * d * (1 - d);                   // the most at the border between them
            if (double((hc >> 16) & 0xffff) / 65536.0 >= std::min(1.0, g) * (f.shrubBase + f.shrubEdge * edge)) continue;
            bool near = false;
            for (const auto& [tx, ty] : trees)
                if (std::hypot(tx - px, ty - py) < f.shrubNear) { near = true; break; }
            if (near) continue;
            const double z = land.height(px, py);
            const double sl = std::hypot(land.height(px + 1, py) - land.height(px - 1, py), land.height(px, py + 1) - land.height(px, py - 1)) / 2;
            if (sl > f.slopeMax * 1.4 || band(px, py, z) > 3) continue;
            NatureDecor dc;
            dc.x = float(px), dc.y = float(py);
            dc.art = &K.shrubs[std::size_t((hc >> 4) % K.shrubs.size())];
            dc.shadow = true;
            dc.snow = land.snowy(px, py);
            dc.flip = (hc >> 28) & 1;
            dc.scale = float(0.75 + 0.4 * double((hc >> 24) & 0xf) / 15.0);
            decor.push_back(dc);
            B[std::size_t(ci)] = 2;
        }
}

void NaturePlacer::place(const NatureChunk& c, const NatureLand& land, std::vector<NatureDecor>& decor,
                         std::vector<NatureCritter>* critters) const {
    if (scatterRules.empty() && clusterRules.empty() && !forest.on) return;
    const int x0 = c.x0, y0 = c.y0, w = c.w, h = c.h;
    if (w <= 0 || h <= 0 || !c.ground || c.ground->size() < std::size_t(w * h) || !c.busy || c.busy->size() < std::size_t(w * h)) return;
    static const std::string none;
    static const std::vector<int> noPaint;
    const std::string &ground = *c.ground, &crop = c.crop ? *c.crop : none, &placeSet = c.set ? *c.set : none;
    const std::vector<std::string>& names = *c.names;
    const std::vector<std::uint8_t>* pcells = c.pcells;
    const std::vector<int>* paintOfGround = c.paintOfGround ? c.paintOfGround : &noPaint;
    std::vector<std::uint8_t>& B = *c.busy;
    const std::vector<ScatterRule>* paintedRules[4] = {nullptr, nullptr, nullptr, nullptr};
    for (int q = 1; q < 4; ++q)
        if (const auto it = scatterRules.find(q == 1 ? "rock" : q == 2 ? "snow" : "dirt"); it != scatterRules.end()) paintedRules[q] = &it->second;
    if (forest.on) placeForest(c, land, decor, critters);
    std::vector<const std::vector<ScatterRule>*> byGround(names.size(), nullptr);
    for (std::size_t g = 0; g < names.size(); ++g)
        if (const auto it = scatterRules.find(names[g]); it != scatterRules.end()) byGround[g] = &it->second;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const std::size_t i = std::size_t(y * w + x);
            const int g = ground[i] - 97;
            if (g < 0 || g >= int(byGround.size()) || B[i]) continue;
            const int pm = pcells && g < int(paintOfGround->size()) && (*paintOfGround)[std::size_t(g)] >= 0 ? (*pcells)[i] : 0;
            const std::vector<ScatterRule>* rulesHere = pm ? paintedRules[pm] : byGround[std::size_t(g)];
            if (!rulesHere) continue;
            if (i < crop.size() && crop[i] != '.') continue;
            const int X = x0 + x, Y = y0 + y;
            double slope = 0;
            if (c.heights) slope = std::hypot(land.corner(X + 1, Y) - land.corner(X, Y), land.corner(X, Y + 1) - land.corner(X, Y));
            // one draw a cell: the rules take their shares of it in turn
            double u = double(hash2(X, Y, seed) & 0xffffff) / double(0x1000000);
            int ri = 0;
            for (const ScatterRule& r : *rulesHere) {
                ++ri;
                if (slope < r.slopeMin || slope > r.slopeMax) continue;
                // clumps: the density swings between 0 and twice its mean with a noise of the rule's own
                const double nz = noise2(X / clumpM, Y / clumpM, seed * 31u + std::uint32_t(ri) * 977u);
                double k = 1.0 + r.clump * (std::clamp((nz - 0.5) * 3.2, -1.0, 1.0));
                if (nz < r.clearBelow) k = 0;   // LR-185: a clearing between the groves
                const double share = r.n / 1000.0 * k;
                if (u < share) {
                    const std::uint32_t hh = hash2(X, Y, seed + 7u + std::uint32_t(ri));
                    NatureDecor d;
                    d.x = float(X + 0.2 + 0.6 * double(hh & 0xff) / 255.0);
                    d.y = float(Y + 0.2 + 0.6 * double((hh >> 8) & 0xff) / 255.0);
                    const auto ps = r.pickBy.find(placeSet);
                    const std::vector<std::string>& pick = ps != r.pickBy.end() ? ps->second : r.pick;
                    if (pick.empty()) break;
                    if (r.edge > 0) {   // LR-185: no crown over a drop or against a rise: the ground round it stays level
                        const double h0 = land.height(d.x, d.y);
                        bool level = true;
                        for (int q = 0; q < 8 && level; ++q) {
                            const double ax = std::cos(q * 0.7854), ay = std::sin(q * 0.7854);
                            level = std::abs(land.height(d.x + ax * r.edge, d.y + ay * r.edge) - h0) < 0.75 && std::abs(land.height(d.x + ax * r.edge * 0.5, d.y + ay * r.edge * 0.5) - h0) < 0.4;
                        }
                        if (!level) break;
                    }
                    d.art = &pick[std::size_t((hh >> 16) % pick.size())];
                    d.shadow = r.shadow;
                    d.snow = land.snowy(d.x, d.y) || pm == 2;
                    d.flip = (hh >> 24) & 1;
                    d.scale = float(0.82 + 0.33 * double((hh >> 25) & 0x7f) / 127.0);
                    decor.push_back(d);
                    B[i] = 2;
                    if (r.space > 0) {   // the crown keeps its room
                        const int rr = int(std::ceil(r.space));
                        for (int dy = -rr; dy <= rr; ++dy)
                            for (int dx = -rr; dx <= rr; ++dx)
                                if (x + dx >= 0 && y + dy >= 0 && x + dx < w && y + dy < h && dx * dx + dy * dy <= r.space * r.space + 0.5) B[std::size_t((y + dy) * w + x + dx)] = 2;
                    }
                    break;
                }
                u -= share;
            }
        }
    // LR-185: clusters. A lattice of the world gives the centres (so a cluster crosses chunk borders whole),
    // the members fall round a centre, the large ones in the middle; each lies only where its kind lies.
    auto landAt = [&](std::size_t i) -> std::string {
        const int g = ground[i] - 97;
        if (g < 0 || g >= int(names.size())) return {};
        const int pm = pcells && g < int(paintOfGround->size()) && (*paintOfGround)[std::size_t(g)] >= 0 ? (*pcells)[i] : 0;
        return pm == 1 ? "rock" : pm == 2 ? "snow" : pm == 3 ? "dirt" : names[std::size_t(g)];
    };
    auto whereAt = [&](double x, double y, bool& south) {
        const double hc = land.height(x, y), gx = (land.height(x + 1, y) - land.height(x - 1, y)) / 2, gy = (land.height(x, y + 1) - land.height(x, y - 1)) / 2, sl = std::hypot(gx, gy);
        south = gy < 0 && std::abs(gy) >= std::abs(gx) * 0.7;
        if (sl > 0.95) return 3;
        if (sl > 0.3) return 2;
        for (int k = 0; k < 8; ++k) {
            const double ax = std::cos(k * 0.7854), ay = std::sin(k * 0.7854);
            if (land.height(x + ax * 2.5, y + ay * 2.5) - hc > 1.3 || land.height(x + ax * 4.5, y + ay * 4.5) - hc > 2.6) return 1;
        }
        return 0;
    };
    for (const ClusterRule& r : clusterRules) {
        const auto bs = r.sets.find(placeSet);
        const std::vector<std::string>& core = bs != r.sets.end() && !bs->second.first.empty() ? bs->second.first : r.core;
        const std::vector<std::string>& rim = bs != r.sets.end() && !bs->second.second.empty() ? bs->second.second : (r.rim.empty() ? core : r.rim);
        if (core.empty() && rim.empty()) continue;
        const int ix0 = int(std::floor((x0 - r.radius) / r.every)), ix1 = int(std::floor((x0 + w + r.radius) / r.every));
        const int iy0 = int(std::floor((y0 - r.radius) / r.every)), iy1 = int(std::floor((y0 + h + r.radius) / r.every));
        for (int iy = iy0; iy <= iy1; ++iy)
            for (int ix = ix0; ix <= ix1; ++ix) {
                const std::uint32_t hc = hash2(ix, iy, seed * 7u + r.seed);
                if (double(hc & 0xffff) / 65536.0 >= r.chance) continue;
                const double cx = (ix + 0.15 + 0.7 * double((hc >> 16) & 0xff) / 255.0) * r.every, cy = (iy + 0.15 + 0.7 * double((hc >> 24) & 0xff) / 255.0) * r.every;
                const std::uint32_t hn = hash2(ix * 3 + 1, iy * 5 + 2, seed + r.seed);
                const int n = r.cmin + int(hn % std::uint32_t(r.cmax - r.cmin + 1));
                for (int m = 0; m < n; ++m) {
                    const std::uint32_t hm = hash2(ix * 31 + m * 3, iy * 17 + m * 7, seed + r.seed + 1u);
                    const double uu = double(hm & 0xffff) / 65536.0, ang = double((hm >> 16) & 0xffff) / 65536.0 * 6.2832;
                    const double rr = m == 0 ? 0.0 : r.radius * std::pow(uu, 0.7);
                    const double px = cx + std::cos(ang) * rr, py = cy + std::sin(ang) * rr;
                    const int lx = int(std::floor(px)) - x0, ly = int(std::floor(py)) - y0;
                    if (lx < 0 || ly < 0 || lx >= w || ly >= h) continue;
                    const std::size_t i = std::size_t(ly * w + lx);
                    if (B[i] || (i < crop.size() && crop[i] != '.')) continue;
                    if (std::find(r.grounds.begin(), r.grounds.end(), landAt(i)) == r.grounds.end()) continue;
                    bool south = false;
                    const int wh = whereAt(px, py, south);
                    if (r.where >= 0 && wh != r.where) continue;
                    if (r.faceSouth && !south) continue;
                    const std::vector<std::string>& from = (rr < r.radius * 0.4 && !core.empty()) || rim.empty() ? core : rim;
                    NatureDecor d;
                    d.x = float(px), d.y = float(py);
                    d.art = &from[std::size_t((hm >> 8) % from.size())];
                    d.shadow = r.shadow;
                    d.snow = land.snowy(px, py) || landAt(i) == "snow";
                    d.flip = (hm >> 28) & 1;
                    d.scale = float(0.85 + 0.3 * double((hm >> 20) & 0xff) / 255.0);
                    decor.push_back(d);
                    B[i] = 2;
                }
            }
    }
}

} // namespace lr::client2d

// LR-363 (U1): the view protocol's server side (view_server.hpp).
#include "view/view_server.hpp"

#include <algorithm>
#include <cmath>
#include <set>

#include "client2d/farm2d.hpp"
#include "client2d/lobby2d.hpp"
#include "client2d/nature_src.hpp"
#include "client2d/relief2d.hpp"
#include "client2d/view2d.hpp"
#include "sim/data_fs.hpp"
#include "sim/nature.hpp"
#include "sim/relief.hpp"
#include "sim/world.hpp"
#include "core/world/world_fields.hpp"
#include "landscape/core_land.hpp"
#include "landscape/landscape.hpp"

namespace lr::view {

using sim::Character;
using sim::EntityId;
using sim::World;

namespace {

constexpr std::size_t kMaxCachedChunks = 1024;
constexpr int kLandscapeMaxLevel = 2;   // LR-378: chunks of up to 256 m take the landscape's cut land

std::uint64_t chunkKey(int level, int cx, int cy) {
    return (std::uint64_t(std::uint32_t(level)) << 56) ^ (std::uint64_t(std::uint32_t(cx) & 0xFFFFFFu) << 28) ^
           std::uint64_t(std::uint32_t(cy) & 0xFFFFFFFu);
}

std::uint64_t mix(std::uint64_t h, std::uint64_t v) {
    h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
    return h;
}

float yawOf(const sim::Vec2& facing) {
    if (facing.x == 0.0 && facing.y == 0.0) return 0.0f;
    return float(std::atan2(facing.y, facing.x));
}

bool moved(float a, float b, float eps) { return std::fabs(a - b) > eps; }

} // namespace

ViewServer::ViewServer() {
    strings_.push_back("");
    stringIds_.emplace("", 0);
}

ViewServer::~ViewServer() = default;

landscape::CoreLand* ViewServer::land(const World& w, const LandRules& rules) {
    if (land_ || landTried_ || !rules.landscape) return land_.get();
    landTried_ = true;
    const auto& core = w.map().coreFields;
    if (!core) return nullptr;
    const sim::Relief* rel = sim::relief(w);
    std::function<float(double, double)> height;
    std::vector<landscape::KeepOut> keep;
    if (rel) {
        height = [rel](double x, double y) { return float(rel->heightAt({x, y})); };
        // the settlements' level ground: their own nature (sim), no wild growth over the yards
        for (const sim::ReliefFlat& f : rel->flats) keep.push_back({{float(f.c.x), float(f.c.y)}, float(f.r + 0.5 * f.fall)});
    }
    land_ = std::make_unique<landscape::CoreLand>(*rules.landscape, std::uint32_t(w.seed()), core, std::move(height), std::move(keep), rules.landscapeOptions);
    return land_.get();
}

std::uint32_t ViewServer::intern(const std::string& s) {
    const auto it = stringIds_.find(s);
    if (it != stringIds_.end()) return it->second;
    const auto id = std::uint32_t(strings_.size());
    strings_.push_back(s);
    stringIds_.emplace(s, id);
    return id;
}

Hello ViewServer::hello(const World& w, int playerId, float normalTicksPerSecond) const {
    Hello h;
    h.worldSizeM = float(w.map().sizeM);
    h.seed = w.seed();
    h.tick = w.now();
    h.ticksPerDay = std::uint32_t(sim::kTicksPerDay);
    h.minutesPerTick = 24.0f * 60.0f / float(sim::kTicksPerDay);
    h.normalTicksPerSecond = normalTicksPerSecond;
    h.setting = sim::data::setting();
    h.playerId = std::uint32_t(std::max(0, playerId));
    h.me = client2d::controlledBy(w, playerId);
    h.groundNames = client2d::groundNames();
    return h;
}

namespace {
// LR-364: the core's world over a chunk: the fields at every 4th cell, the rivers through it
void addCoreWorld(const lr::core::world::Fields& f, Chunk& c, bool rivers) {
    namespace cw = lr::core::world;
    const int step = 1 << c.level;
    const double span = c.sizeM(), x0 = double(c.cx) * span, y0 = double(c.cy) * span;
    for (int b = 0; b < int(cw::Biome::count); ++b) c.biomeNames.push_back(cw::biomeName(cw::Biome(b)));
    c.soilNames = {"rock", "stony", "loam", "alluvium", "peat", "sand"};
    c.fields.resize(std::size_t(kFieldSamples) * kFieldSamples);
    for (int j = 0; j < kFieldSamples; ++j)
        for (int i = 0; i < kFieldSamples; ++i) {
            const double x = x0 + i * 4.0 * step, y = y0 + j * 4.0 * step;
            const int fi = std::clamp(int(x / f.cellM + 0.5), 0, f.n - 1), fj = std::clamp(int(y / f.cellM + 0.5), 0, f.n - 1);
            const std::size_t k = f.at(fi, fj);
            FieldSample& s = c.fields[std::size_t(j * kFieldSamples + i)];
            // still water only (the sea, lakes): a river's surface comes with its line
            s.water = f.wet(k) && (f.lakeOf[k] >= 0 || f.water[k] <= 0.01f) ? f.water[k] : kDry;
            s.biome = std::uint8_t(f.biome[k]);
            s.soil = std::uint8_t(f.soil[k]);
            s.wetness = std::uint8_t(std::clamp(f.sample(f.wetness, x, y) * 12.75f, 0.0f, 255.0f));
            s.sediment = std::uint8_t(std::clamp(f.sample(f.sediment, x, y) * 10.0f, 0.0f, 255.0f));
            s.tempC = std::int8_t(std::clamp(std::lround(f.sample(f.temperature, x, y)), -100L, 100L));
            s.rainMm = std::uint16_t(std::clamp(f.sample(f.rain, x, y), 0.0f, 65535.0f));
        }
    if (!rivers) return;
    // rivers wider than a few cells of this level, the runs of points within a margin of the chunk
    const double margin = 8.0 * step, minWidth = 0.75 * step;
    auto inside = [&](const cw::RiverPoint& p) {
        return p.x >= x0 - margin && p.y >= y0 - margin && p.x <= x0 + span + margin && p.y <= y0 + span + margin;
    };
    for (const cw::River& r : f.rivers) {
        RiverLine line;
        for (std::size_t q = 0; q < r.points.size(); ++q) {
            const cw::RiverPoint& p = r.points[q];
            const bool in = p.width >= minWidth && inside(p);
            const bool nextIn = q + 1 < r.points.size() && r.points[q + 1].width >= minWidth && inside(r.points[q + 1]);
            const bool prevIn = q > 0 && r.points[q - 1].width >= minWidth && inside(r.points[q - 1]);
            if (in || (nextIn && p.width >= minWidth) || prevIn)
                line.points.push_back({float(p.x - x0), float(p.y - y0), p.width, p.depth, p.surface});
            else if (line.points.size() >= 2) {
                c.rivers.push_back(std::move(line));
                line = RiverLine{};
            } else
                line.points.clear();
        }
        if (line.points.size() >= 2) c.rivers.push_back(std::move(line));
    }
}

// LR-378: the landscape's water courses (the core's rivers and the creeks) through a chunk, as above
void addNetwork(const std::vector<landscape::River>& net, Chunk& c) {
    const int step = 1 << c.level;
    const double span = c.sizeM(), x0 = double(c.cx) * span, y0 = double(c.cy) * span;
    const double margin = 8.0 * step, minWidth = 0.75 * step;
    auto inside = [&](const landscape::RiverPoint& p) {
        return p.width >= minWidth && p.p.x >= x0 - margin && p.p.y >= y0 - margin && p.p.x <= x0 + span + margin &&
               p.p.y <= y0 + span + margin;
    };
    for (const landscape::River& r : net) {
        RiverLine line;
        for (std::size_t q = 0; q < r.pts.size(); ++q) {
            const landscape::RiverPoint& p = r.pts[q];
            const bool in = inside(p) || (q + 1 < r.pts.size() && inside(r.pts[q + 1])) || (q > 0 && inside(r.pts[q - 1]));
            if (in) line.points.push_back({float(p.p.x - x0), float(p.p.y - y0), p.width, p.depth, p.surface});
            else if (line.points.size() >= 2) {
                c.rivers.push_back(std::move(line));
                line = RiverLine{};
            } else
                line.points.clear();
        }
        if (line.points.size() >= 2) c.rivers.push_back(std::move(line));
    }
}
} // namespace

const std::vector<client2d::NatureDecor>* ViewServer::decorOf(const sim::World& w, const LandRules& rules, int a, int b, bool compute) {
    if (decorEpoch_ != landEpoch_) decorMemo_.clear(), decorEpoch_ = landEpoch_;
    const std::int64_t k = (std::int64_t(a) << 32) ^ std::int64_t(std::uint32_t(b));
    if (const auto it = decorMemo_.find(k); it != decorMemo_.end()) return &it->second;
    if (!compute || !rules.nature) return nullptr;
    if (decorMemo_.size() > 4096) decorMemo_.clear();
    return &decorMemo_.emplace(k, rules.nature->chunkDecor(w, a, b)).first->second;
}

Chunk ViewServer::buildChunk(const World& w, const LandRules& rules, int level, int cx, int cy) {
    Chunk c;
    c.level = std::uint32_t(level);
    c.cx = cx, c.cy = cy;
    const int step = 1 << level;
    const int x0 = cx * kChunkCells * step, y0 = cy * kChunkCells * step;
    c.heights.resize(std::size_t(kChunkSamples) * kChunkSamples);
    const sim::Relief* rel = sim::relief(w);
    for (int y = 0; y < kChunkSamples; ++y)
        for (int x = 0; x < kChunkSamples; ++x)
            c.heights[std::size_t(y * kChunkSamples + x)] =
                rel ? float(rel->heightAt({double(x0 + x * step), double(y0 + y * step)})) : 0.0f;
    c.ground.resize(std::size_t(kChunkCells) * kChunkCells);
    if (level == 0 && rules.ground) {
        // the cells as the server's other clients see them: roads, fields, the relief's rock and snow
        client2d::Grid2d g = client2d::buildGrid(w, *rules.ground, x0, y0, kChunkCells, kChunkCells);
        if (rules.crops) client2d::paintCrops(w, *rules.crops, g);
        if (rules.relief) client2d::paintRelief(w, *rules.relief, g);
        for (int y = 0; y < kChunkCells; ++y)
            for (int x = 0; x < kChunkCells; ++x) {
                const int gx = x0 + x, gy = y0 + y;
                const bool in = gx >= g.x0 && gy >= g.y0 && gx < g.x0 + g.w && gy < g.y0 + g.h;
                c.ground[std::size_t(y * kChunkCells + x)] = in ? std::uint8_t(g.at(gx, gy)) : std::uint8_t(client2d::Ground::water);
            }
    } else if (rules.ground) {
        // far: the ground at each cell's centre (no fields, no paint)
        for (int y = 0; y < kChunkCells; ++y)
            for (int x = 0; x < kChunkCells; ++x)
                c.ground[std::size_t(y * kChunkCells + x)] =
                    std::uint8_t(client2d::groundAt(w, *rules.ground, x0 + x * step + step / 2, y0 + y * step + step / 2));
    }
    landscape::CoreLand* land = this->land(w, rules);   // LR-378 (null: off)
    if (const auto* cf = w.map().coreFields.get()) addCoreWorld(*cf, c, land == nullptr);   // LR-364
    if (land) addNetwork(land->network(), c);
    if (land && level <= kLandscapeMaxLevel) {
        // LR-378: the land as the landscape cuts it (the creeks' and rivers' channels and banks)
        for (int y = 0; y < kChunkSamples; ++y)
            for (int x = 0; x < kChunkSamples; ++x)
                c.heights[std::size_t(y * kChunkSamples + x)] = land->groundAt(double(x0 + x * step), double(y0 + y * step));
    }
    if (land && level == 0) {
        // the wild ground by the landscape's ecology (forest floor, meadow, marsh, rock); what people
        // made (roads, fields, floors) and the shores stay
        const auto& gl = land->settings().ground;
        for (int y = 0; y < kChunkCells; ++y)
            for (int x = 0; x < kChunkCells; ++x) {
                std::uint8_t& g = c.ground[std::size_t(y * kChunkCells + x)];
                const auto was = client2d::Ground(g);
                if (was != client2d::Ground::grass && was != client2d::Ground::meadow && was != client2d::Ground::forest &&
                    was != client2d::Ground::marsh && was != client2d::Ground::rock)
                    continue;
                const int k = land->groundLayerAt(x0 + x + 0.5, y0 + y + 0.5);
                if (k < 0 || gl[std::size_t(k)].art.empty()) continue;
                g = std::uint8_t(client2d::groundFromName(gl[std::size_t(k)].art, was));
            }
    }
    if (level == 0 && land) {
        // LR-381: the ecology a client dresses the ground by (foam on riffles, drifts of litter, banks,
        // shade), at the core fields' samples
        for (const std::string& name : land->options().ecoFields) {
            landscape::Field f{};
            if (!landscape::fieldFromName(name, f)) continue;
            c.ecoNames.push_back(name);
            for (int j = 0; j < kFieldSamples; ++j)
                for (int i = 0; i < kFieldSamples; ++i) {
                    const float v = land->fieldAt(f, double(x0 + i * 4 * step), double(y0 + j * 4 * step));
                    c.eco.push_back(std::uint8_t(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f));
                }
        }
    }
    if (land && level >= 1 && level <= land->options().farCoverMaxLevel) {
        // LR-384: the far cover (forest, marsh, rock, moisture) from the macro land alone, at the core
        // fields' samples: a client fills the far forest and the meadows by it out to the horizon
        std::vector<landscape::Field> fs;
        for (const std::string& name : land->options().farCoverFields) {
            landscape::Field f{};
            if (!landscape::fieldFromName(name, f)) continue;
            fs.push_back(f);
            c.ecoNames.push_back(name);
        }
        c.eco.assign(fs.size() * std::size_t(kFieldSamples) * kFieldSamples, 0);
        const float spacing = 4.0f * float(step);
        for (int j = 0; j < kFieldSamples; ++j)
            for (int i = 0; i < kFieldSamples; ++i) {
                const auto at = land->coverAt(double(x0 + i * 4 * step), double(y0 + j * 4 * step), spacing);
                for (std::size_t n = 0; n < fs.size(); ++n)
                    c.eco[n * kFieldSamples * kFieldSamples + std::size_t(j * kFieldSamples + i)] =
                        std::uint8_t(std::clamp(at[std::size_t(fs[n])], 0.0f, 1.0f) * 255.0f + 0.5f);
            }
    }
    if (land && level >= 1 && level <= land->options().farNatureMaxLevel) {   // LR-393: past the cut land too (no tile)
        // LR-381: the far forest: only the groups named far (the trees), flag 8 = far; a client draws them
        // as impostors. The sim's own nature (settlements) stays near.
        const auto& opt = land->options();
        const auto& groups = land->settings().groups;
        std::vector<bool> far(groups.size(), false);
        for (std::size_t g = 0; g < groups.size(); ++g)
            far[g] = std::find(opt.farGroups.begin(), opt.farGroups.end(), groups[g].id) != opt.farGroups.end();
        // LR-393: the near trees themselves (the scatter's candidates on the coarse cover, no tile), a stable
        // share of them by the level: a coarser chunk shows some of the finer one's, never others
        std::map<std::string, std::uint32_t> artIds;
        std::vector<landscape::FarObject> objs;
        const int span = kChunkCells * step;
        const auto& keeps = opt.farKeep;
        const float keep = keeps.empty() ? 1.f : keeps[std::size_t(std::min<int>(level, int(keeps.size())) - 1)];
        land->farTreesIn(double(x0), double(y0), double(x0 + span), double(y0 + span), keep, objs, level);
        const std::uint8_t lump = keep <= opt.farStandKeep ? 32 : keep <= opt.farGroveKeep ? 16 : 0;
        const auto& layers = land->settings().layers;
        for (const landscape::FarObject& o : objs) {
            const landscape::Layer& L = layers[o.layer];
            if (L.art.empty() || L.group < 0 || !far[std::size_t(L.group)]) continue;
            const float scale = L.artHeightM > 0 ? o.height / L.artHeightM : 1.0f;
            if (scale < 0.35f) continue;
            const auto [it, added] = artIds.emplace(L.art, std::uint32_t(c.natureArt.size()));
            if (added) c.natureArt.push_back(L.art);
            NatureItem t;
            t.art = it->second;
            t.x = float(o.x - double(x0)), t.y = float(o.y - double(y0));
            t.scale = std::min(scale, 2.5f);
            t.flags = std::uint8_t(4 | 8 | lump | ((std::uint32_t(o.yaw * 1000.f) & 1) ? 1 : 0));
            c.nature.push_back(t);
        }
        // LR-393 (owner: the start's ground went bald flying off): a settlement's ground has no scatter trees, its
        // own are the sim's (level 0 above): the far chunk shows those too, the same keep by a stable rank
        if (rules.nature)
            for (const landscape::KeepOut& k : land->keepOut()) {
                if (k.c.x + k.r < x0 || k.c.y + k.r < y0 || k.c.x - k.r > x0 + span || k.c.y - k.r > y0 + span) continue;
                const int a0 = int(std::floor(std::max<double>(x0, k.c.x - k.r) / kChunkCells));
                const int a1 = int(std::floor(std::min<double>(x0 + span, k.c.x + k.r) / kChunkCells));
                const int b0 = int(std::floor(std::max<double>(y0, k.c.y - k.r) / kChunkCells));
                const int b1 = int(std::floor(std::min<double>(y0 + span, k.c.y + k.r) / kChunkCells));
                for (int b = b0; b <= b1; ++b)
                    for (int a = a0; a <= a1; ++a) {
                        // costly: worked out only for the finest far level, the coarser ones take what the near
                        // and the finest far chunks have (the place the player is and looks at); past level 1 the trees alone
                        const auto* decor = decorOf(w, rules, a, b, level <= 1);
                        if (!decor) continue;
                        const auto gone = sim::natureGoneIn(w, a * kChunkCells, b * kChunkCells, (a + 1) * kChunkCells, (b + 1) * kChunkCells);
                        for (const auto& d : *decor) {
                            if (!d.art || !land->keptOut(d.x, d.y) || d.scale < 0.35f) continue;
                            if (level > 1) {
                                static const char* const kTrees[] = {"birch", "linden", "fruit", "oak", "pine", "spruce", "beech", "willow", "alder", "tree"};
                                bool tree = false;
                                for (const char* k : kTrees) tree = tree || d.art->find(k) != std::string::npos;
                                if (!tree) continue;
                            }
                            if (d.x < x0 || d.y < y0 || d.x >= x0 + span || d.y >= y0 + span) continue;
                            bool isGone = false;
                            for (const auto& g : gone) isGone = isGone || (std::fabs(g.x - d.x) < 0.05 && std::fabs(g.y - d.y) < 0.05);
                            if (isGone) continue;
                            const std::uint32_t h = std::uint32_t(std::lround(d.x * 4)) * 73856093u ^ std::uint32_t(std::lround(d.y * 4)) * 19349663u;
                            if (float(h % 65536u) / 65536.f >= keep) continue;
                            const auto [it, added] = artIds.emplace(*d.art, std::uint32_t(c.natureArt.size()));
                            if (added) c.natureArt.push_back(*d.art);
                            NatureItem t;
                            t.art = it->second;
                            t.x = d.x - float(x0), t.y = d.y - float(y0);
                            t.scale = d.scale;
                            t.flags = std::uint8_t(8 | lump | (d.flip ? 1 : 0) | (d.snow ? 2 : 0));
                            c.nature.push_back(t);
                        }
                    }
            }
    }
    if (level == 0 && land) {
        // LR-378: every plant and stone of the landscape here; a model kind per layer (art), its
        // scale by the object's height; flag 4: placed by the landscape (the client keeps the kind)
        std::map<std::string, std::uint32_t> artIds;
        std::vector<landscape::Object> objs;
        land->objectsIn(x0, y0, x0 + kChunkCells, y0 + kChunkCells, objs);
        const auto& layers = land->settings().layers;
        for (const landscape::Object& o : objs) {
            const landscape::Layer& L = layers[o.layer];
            if (L.art.empty()) continue;
            const float scale = L.artHeightM > 0 ? o.height / L.artHeightM : 1.0f;
            if (scale < 0.35f) continue;   // too small for the model to stand for it
            const auto [it, added] = artIds.emplace(L.art, std::uint32_t(c.natureArt.size()));
            if (added) c.natureArt.push_back(L.art);
            NatureItem t;
            t.art = it->second;
            t.x = o.p.x - float(x0), t.y = o.p.y - float(y0);
            t.scale = std::min(scale, 2.5f);
            t.flags = std::uint8_t(4 | ((std::uint32_t(o.yaw * 1000.f) & 1) ? 1 : 0));
            c.nature.push_back(t);
        }
        // the settlements keep the sim's own nature (gardens, yard trees, what was felled)
        bool nearSettlement = false;   // the sim's decor costs: only where a settlement's ground reaches
        for (const landscape::KeepOut& k : land->keepOut())
            nearSettlement = nearSettlement || (k.c.x + k.r >= x0 && k.c.y + k.r >= y0 && k.c.x - k.r <= x0 + kChunkCells &&
                                                k.c.y - k.r <= y0 + kChunkCells);
        if (rules.nature && nearSettlement) {
            const auto gone = sim::natureGoneIn(w, x0, y0, x0 + kChunkCells, y0 + kChunkCells);
            std::map<std::string, std::uint32_t> simArt;
            for (const auto& d : *decorOf(w, rules, cx, cy, true)) {
                if (!d.art || !land->keptOut(d.x, d.y)) continue;
                bool isGone = false;
                for (const auto& g : gone) isGone = isGone || (std::fabs(g.x - d.x) < 0.05 && std::fabs(g.y - d.y) < 0.05);
                if (isGone) continue;
                const auto [it, added] = artIds.emplace(*d.art, std::uint32_t(c.natureArt.size()));
                if (added) c.natureArt.push_back(*d.art);
                NatureItem t;
                t.art = it->second;
                t.x = d.x - float(x0), t.y = d.y - float(y0);
                if (t.x < 0 || t.y < 0 || t.x > float(kChunkCells) || t.y > float(kChunkCells)) continue;
                t.scale = d.scale;
                t.flags = std::uint8_t((d.flip ? 1 : 0) | (d.snow ? 2 : 0));
                c.nature.push_back(t);
            }
            for (const auto& g : gone)
                if (!g.left.empty()) {
                    const auto [it, added] = artIds.emplace(g.left, std::uint32_t(c.natureArt.size()));
                    if (added) c.natureArt.push_back(g.left);
                    c.nature.push_back({it->second, float(g.x - x0), float(g.y - y0), 1.0f, 0});
                }
        }
    } else if (level == 0 && rules.nature) {
        const auto gone = sim::natureGoneIn(w, x0, y0, x0 + kChunkCells, y0 + kChunkCells);
        auto isGone = [&gone](float x, float y) {
            for (const auto& g : gone)
                if (std::fabs(g.x - x) < 0.05 && std::fabs(g.y - y) < 0.05) return true;
            return false;
        };
        std::map<std::string, std::uint32_t> artIds;
        auto art = [&](const std::string& name) {
            const auto [it, added] = artIds.emplace(name, std::uint32_t(c.natureArt.size()));
            if (added) c.natureArt.push_back(name);
            return it->second;
        };
        for (const auto& d : *decorOf(w, rules, cx, cy, true)) {
            if (!d.art || isGone(d.x, d.y)) continue;
            NatureItem t;
            t.art = art(*d.art);
            t.x = d.x - float(x0), t.y = d.y - float(y0);
            if (t.x < 0 || t.y < 0 || t.x > float(kChunkCells) || t.y > float(kChunkCells)) continue;
            t.scale = d.scale;
            t.flags = std::uint8_t((d.flip ? 1 : 0) | (d.snow ? 2 : 0));
            c.nature.push_back(t);
        }
        for (const auto& g : gone)   // what a felled tree, a broken stone left behind
            if (!g.left.empty()) c.nature.push_back({art(g.left), float(g.x - x0), float(g.y - y0), 1.0f, 0});
    }
    return c;
}

const std::string& ViewServer::chunk(const World& w, const LandRules& rules, int level, int cx, int cy) {
    if (world_ != &w) {
        world_ = &w;
        chunks_.clear();
        sessions_.clear();
        land_.reset();
        landTried_ = false;
        ++landEpoch_;
    }
    level = std::clamp(level, 0, kMaxLevel);
    CachedChunk& cc = chunks_[chunkKey(level, cx, cy)];
    cc.used = ++chunkUse_;
    // far chunks are heights and the coarse ground: they never change; level 0 follows the land
    if (cc.bytes.empty() || (level == 0 && cc.epoch != landEpoch_)) {
        cc.bytes = encodeChunk(buildChunk(w, rules, level, cx, cy));
        cc.epoch = landEpoch_;
    }
    if (chunks_.size() > kMaxCachedChunks) {   // drop the least used quarter
        std::vector<std::pair<std::uint64_t, std::uint64_t>> byUse;
        byUse.reserve(chunks_.size());
        for (const auto& [k, v] : chunks_) byUse.push_back({v.used, k});
        std::nth_element(byUse.begin(), byUse.begin() + std::ptrdiff_t(byUse.size() / 4), byUse.end());
        const std::uint64_t keep = chunkKey(level, cx, cy);
        for (std::size_t i = 0; i < byUse.size() / 4; ++i)
            if (byUse[i].second != keep) chunks_.erase(byUse[i].second);
    }
    return chunks_[chunkKey(level, cx, cy)].bytes;
}

Frame ViewServer::frame(const World& w, int playerId, std::uint64_t ack, double fx, double fy, float ticksPerSecond) {
    if (world_ != &w) {
        world_ = &w;
        chunks_.clear();
        sessions_.clear();
        land_.reset();
        landTried_ = false;
        ++landEpoch_;
    }
    Session& s = sessions_[playerId];
    Frame f;
    // a client that did not get the last frame (or a new one) starts over from a keyframe
    if (ack == 0 || ack != s.seq) {
        s.sent.clear();
        s.stringsSent = 0;
        f.keyframe = true;
    }
    f.seq = ++s.seq;
    f.tick = w.now();
    f.ticksPerSecond = ticksPerSecond;
    f.me = client2d::controlledBy(w, playerId);
    f.landEpoch = landEpoch_;

    const double near2 = lod.nearM * lod.nearM, mid2 = lod.midM * lod.midM, drop2 = lod.dropM * lod.dropM;
    const double obj2 = lod.objectsM * lod.objectsM;
    const auto midPhase = std::uint64_t(lod.midEvery > 0 ? lod.midEvery : 1);
    std::unordered_map<std::uint32_t, char> seen;
    seen.reserve(s.sent.size() + 64);

    // a record of what changed for one entity in reach; `due`: its turn in this frame
    auto update = [&](std::uint32_t id, bool due, const EntityRecord& now, std::uint64_t look) {
        seen[id] = 1;
        auto it = s.sent.find(id);
        const bool fresh = it == s.sent.end();
        if (!fresh && !due) return;
        Sent& old = fresh ? s.sent[id] : it->second;
        std::uint32_t fields = fresh ? fieldAll : 0;
        if (!fresh) {
            if (old.look != look) fields |= fieldLook;
            if (moved(old.x, now.x, 0.01f) || moved(old.y, now.y, 0.01f) || moved(old.z, now.z, 0.02f)) fields |= fieldPos;
            if (moved(old.yaw, now.yaw, 0.01f)) fields |= fieldFacing;
            if (old.state != now.state || old.act != now.act || moved(old.progress, now.progress, 0.02f)) fields |= fieldAct;
            if (old.flags != now.flags || moved(old.health, now.health, 0.01f)) fields |= fieldVital;
        }
        if (!fields) return;
        old = {now.x, now.y, now.z, now.yaw, now.progress, now.health, now.state, now.act, now.flags, look};
        EntityRecord r = now;
        r.fields = fields;
        f.entities.push_back(std::move(r));
    };

    // per person the cheap fields first; the look (what is worn and held: heldItemOf walks the
    // content) only for one new to the client, or when the act changed, or on its turn every
    // `lookEvery` frames; the height only when the place changed
    constexpr std::uint64_t lookEvery = 30;
    for (const auto& [id, c] : w.characters()) {
        const double dx = c.pos.x - fx, dy = c.pos.y - fy, d2 = dx * dx + dy * dy;
        const auto known = s.sent.find(id);
        const bool isKnown = known != s.sent.end();
        // the person the player leads is always sent, however far the focus (the client's camera
        // starts away from them and finds them by this)
        if (id != f.me && d2 > (isKnown ? drop2 : mid2)) continue;
        const bool due = d2 <= near2 || (f.seq + id) % midPhase == 0 || id == f.me;
        if (isKnown && !due) {
            seen[id] = 1;
            continue;
        }
        EntityRecord e;
        e.id = id;
        e.x = float(c.pos.x), e.y = float(c.pos.y);
        const bool samePlace = isKnown && !moved(known->second.x, e.x, 0.01f) && !moved(known->second.y, e.y, 0.01f) &&
                               (known->second.flags & flagUnder) == (c.under ? flagUnder : 0);
        e.z = samePlace ? known->second.z : c.under ? float(c.floorZ) : float(sim::reliefHeightAt(w, c.pos));
        e.yaw = yawOf(c.facing);
        e.state = intern(c.ai.fsm.state);
        e.act = intern(client2d::actIdOf(c));
        const auto& fs = c.ai.fsm;
        if (fs.state != "Idle" && fs.state != "Move" && fs.timer > 0 && w.now() >= fs.started) {
            const double done = double(w.now() - fs.started);
            e.progress = float(done / (done + double(fs.timer)));
        }
        const bool walking = fs.interaction == "goto" || fs.state == "Move";
        if (walking) e.destX = float(fs.dest.x), e.destY = float(fs.dest.y);
        e.flags = std::uint8_t((c.body.alive ? flagAlive : 0) | (c.body.downUntil > w.now() ? flagDown : 0) |
                               (c.controller.isPlayer() ? flagPlayer : 0) | (id == f.me ? flagMe : 0) |
                               (c.under ? flagUnder : 0) | (walking ? flagMoving : 0));
        e.health = float(std::clamp(c.body.health, 0.0, 1.0));
        std::uint64_t look = isKnown ? known->second.look : 0;
        const bool lookDue = !isKnown || known->second.state != e.state || known->second.act != e.act ||
                             (f.seq + id) % lookEvery == 0;
        if (lookDue) {
            e.kind = c.isAnimal() ? EntityKind::beast : EntityKind::person;
            e.species = intern(c.species);
            e.sex = c.body.sex;
            e.culture = intern(c.culture);
            e.age = std::uint8_t(std::clamp(c.body.ageDays / sim::kDaysPerYear, 0, 255));
            for (const auto& [slot, item] : c.worn) e.worn.push_back(intern(item));
            e.held = c.isAnimal() ? 0 : intern(client2d::heldItemOf(w, c));
            look = mix(mix(mix(e.species, e.culture), mix(std::uint64_t(e.sex), e.age)), mix(e.held, std::uint64_t(e.kind)));
            for (auto wv : e.worn) look = mix(look, wv);
        }
        update(id, true, e, look);
    }

    // things: the objects near the focus, picked out of all (tens of thousands) only when the focus
    // moved on or every `objectsEvery` frames; between, the picked ones are looked at
    constexpr std::uint64_t objectsEvery = 20;
    const double refocus2 = 20.0 * 20.0;
    const double ox = fx - s.objectsAtX, oy = fy - s.objectsAtY;
    if (f.keyframe || ox * ox + oy * oy > refocus2 || f.seq % objectsEvery == 0) {
        s.objectsNear.clear();
        const std::set<EntityId> claimed = sim::natureClaimedIds(w);   // drawn as the land's nature
        const double pick2 = (lod.objectsM + 25.0) * (lod.objectsM + 25.0);
        // LR-380: with the landscape on, the wild's resource spots (a herb patch, a fish pool, a lone sim tree:
        // the types the world scatters by biome) are not things to draw: the landscape draws the nature
        const auto& defs = w.content().objects;
        auto wild = [&](const std::string& type) {
            const auto d = defs.find(type);
            return d != defs.end() && d->second.perKm2 > 0.0;
        };
        for (const auto& [id, o] : w.objects()) {
            const double dx = o.pos.x - fx, dy = o.pos.y - fy;
            if (dx * dx + dy * dy <= pick2 && !claimed.count(id) && !(land_ && wild(o.type))) s.objectsNear.push_back(id);
        }
        s.objectsAtX = fx, s.objectsAtY = fy;
    }
    for (const EntityId id : s.objectsNear) {
        const auto it = w.objects().find(id);
        if (it == w.objects().end()) continue;
        const sim::WorldObject& o = it->second;
        const double dx = o.pos.x - fx, dy = o.pos.y - fy;
        if (dx * dx + dy * dy > obj2) continue;
        const auto known = s.sent.find(id);
        if (known != s.sent.end() && !moved(known->second.x, float(o.pos.x), 0.01f) && !moved(known->second.y, float(o.pos.y), 0.01f) &&
            !moved(known->second.yaw, float(o.yaw), 0.01f)) {
            seen[id] = 1;   // a thing that did not move: nothing to say
            continue;
        }
        EntityRecord e;
        e.id = id;
        e.kind = EntityKind::object;
        e.species = intern(o.type);
        e.x = float(o.pos.x), e.y = float(o.pos.y);
        e.z = o.under ? float(o.floorZ) : float(sim::reliefHeightAt(w, o.pos));
        e.yaw = float(o.yaw);
        e.flags = std::uint8_t(flagAlive | (o.under ? flagUnder : 0));
        e.health = 1.0f;
        update(id, true, e, mix(e.species, std::uint64_t(EntityKind::object)));
    }

    for (auto it = s.sent.begin(); it != s.sent.end();) {   // gone, or out of reach
        if (seen.count(it->first)) {
            ++it;
            continue;
        }
        EntityRecord r;
        r.id = it->first;
        r.removed = true;
        f.entities.push_back(r);
        it = s.sent.erase(it);
    }

    f.stringsBase = s.stringsSent;
    f.strings.assign(strings_.begin() + std::ptrdiff_t(s.stringsSent), strings_.end());
    s.stringsSent = std::uint32_t(strings_.size());
    return f;
}

} // namespace lr::view

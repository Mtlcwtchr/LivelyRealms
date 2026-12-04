#pragma once
// LR-201: the land's nature for the sim. The window draws the woods, the scatter and the
// clusters of rocks from the chunks of /api/grid (client2d/nature_place); this source runs
// the same placement on the same chunks (64 m, built here by buildGrid + paintCrops +
// paintRelief as the server does) so the settlements' people find, fell and gather the
// very trees, stones and grass the player sees (sim/nature.hpp natureClaimForSettlements).
// The painted land (rock, snow, bare earth of terrain_paint.json) is taken at each cell's
// centre as the window's painter takes it, with the bilinear height for its smooth one.
// Reads content/sprites_2d (nature2d.json, nature_art.json, terrain_paint.json,
// build_mats.json, map2d.json, crops2d.json, cliffs2d.json, sprites.json) and reloads them
// when they change.

#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "client2d/farm2d.hpp"
#include "client2d/grid2d.hpp"
#include "client2d/nature_place.hpp"
#include "client2d/relief2d.hpp"
#include "sim/nature.hpp"

namespace lr::client2d {

class NatureLandSource {
public:
    static constexpr int kChunk = 64;   // the window's chunk (window2d.cpp CH)

    explicit NatureLandSource(std::string spritesDir);
    // The pictures of the land (and the thick grass's cells, art "grass") within r of (x, y),
    // without those gone for good.
    std::vector<sim::NatureSpot> spots(const sim::World& w, double x, double y, double r);
    // The pictures of one chunk as the window places them (tests).
    std::vector<NatureDecor> chunkDecor(const sim::World& w, int cx, int cy);
    bool loaded() const { return !placer_.empty() || placer_.forest.on; }

private:
    struct Cached {
        bool built = false, painted = false;
        Grid2d g;
        std::vector<std::uint8_t> pc;   // paintCells, once
        std::string ground, crop;
        std::vector<float> hm;   // corners, metres (decimetres rounded, as the window has them)
    };
    struct Heights {
        int x0 = 0, y0 = 0, w = 0, h = 0;
        std::vector<float> v;
        bool reliefDone = false;   // the relief's grounds (rock, snow of paintRelief) found
        std::vector<std::pair<std::uint32_t, std::uint8_t>> over;
    };
    struct Call {   // the grids built for one question
        const sim::World* w = nullptr;
        std::map<long long, Cached> grids;
    };
    void reloadIfChanged();
    const Cached& grid(Call& call, int cx, int cy);
    const Heights& heights(Call& call, int cx, int cy);
    double height(Call& call, double x, double y);
    double corner(Call& call, int gx, int gy);
    const std::vector<std::uint8_t>& paintCells(Call& call, int cx, int cy);
    std::vector<std::uint8_t> paintCellsNow(Call& call, int cx, int cy);
    std::string chunkSet(Call& call, int cx, int cy);
    void placeChunk(Call& call, int cx, int cy, std::vector<NatureDecor>& out, std::vector<std::uint8_t>* busyOut = nullptr);

    std::map<long long, Heights> hms_;
    const sim::World* hmWorld_ = nullptr;
    int hmDay_ = 0;
    std::string dir_;
    std::map<std::string, std::filesystem::file_time_type> stamps_;
    std::vector<std::string> artStore_;   // keeps the names the decor points to alive across reloads of the placer
    NaturePlacer placer_;
    GroundRules ground_ = GroundRules::defaults();
    CropRules crops_;
    ReliefRules relief_;
    std::map<std::string, std::string> styleSets_;
    // the paint (terrain_paint.json)
    bool paintOn_ = false;
    int ppm_ = 8;
    std::vector<std::string> matOfGround_;   // by ground index: the paint material or "" (left as tiles)
    std::set<std::string> mats_;
    double warp_ = 0.8, rockSlope_ = 0.5, rockNoise_ = 0.3, rockNoiseM_ = 7, earthBelow_ = -1e9;
    double snowFrom_ = 1e9, snowNoise_ = 0, snowNoiseScale_ = 26, snowSteep_ = 1e9, snowProm_ = 0, snowPromR_ = 64, snowAlways_ = 1e9;
    // the thick grass: the grounds it grows on (nature_art.json grass.grounds, its sets)
    std::set<std::string> grassGrounds_;
    std::map<std::string, std::set<std::string>> grassSets_;
};

// The source for sim::setNatureSource (one for the process, shared and locked).
sim::NatureSource makeNatureSource(const std::string& spritesDir);

} // namespace lr::client2d

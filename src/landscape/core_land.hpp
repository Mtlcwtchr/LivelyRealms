#pragma once
// LR-378: the living landscape over the core's continent (src/core/world), tile by tile. The core
// makes the large land once: its mountain belts and long ridges, valleys, rivers, lakes, the sea and
// the climate. This keeps all of it as it is (the tiles take its heights unchanged: no geology or
// basins of their own) and adds what lives at the walking scale: the creeks below the core's river
// size, traced down its own flow directions over the whole world (so a creek runs on across tile
// borders), the channels cut with riffles and fords, the ecology fields and every tree, bush, rock
// and log where that ground would grow or keep it.
//
// Used by the view server (src/view) for the UE client; independent of the sim (the land's height
// comes in as a function: the sim's relief with its settlements' flats).
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

#include "landscape/landscape.hpp"

namespace lr::core::world {
struct Fields;
}

namespace lr::landscape {

struct CoreLandOptions {
    float tileM = 512;        // the part of a tile that is used
    float marginM = 96;       // made around it so its fields and scatter agree with the neighbours'
    float creekQ = 0.004f;    // m^3/s: a core cell with more (and under the core's river size) runs a creek
    std::size_t maxTiles = 64;
    // LR-381: the landscape fields a near chunk carries to a client (riffle for foam, litter for drifts,
    // shore, light under crowns...), by name (landscape.hpp fieldName)
    std::vector<std::string> ecoFields{"riffle", "litter", "shore", "light", "dry_bed", "gully", "exposure",
                                       "moisture", "forest", "marsh", "soil"};   // LR-390: soil (the ground under a lone tree on a steep)
    // LR-381: far chunks (levels 1..farNatureMaxLevel) carry the objects of these groups (the trees),
    // so a client draws the far forest as impostors where the landscape stands it
    // LR-384: 0 by default: each far chunk asking for objects builds whole tiles (ecology and scatter, as
    // costly as a near chunk) under the land's lock, so the near chunks waited behind them; the far
    // forest now comes from the coarse cover below
    // LR-393: on again, without tiles: the trees of a far chunk are the scatter's own candidates judged on
    // the coarse cover (farObjects), so they are the near trees (the same places) thinned by a stable rank:
    // farKeep[level - 1] of them (the last for the levels past it); a client draws a far one alone, or as the
    // grove (flag 16) or stand (flag 32) round it as its keep falls under farGroveKeep / farStandKeep
    int farNatureMaxLevel = 0;
    std::vector<std::string> farGroups{"canopy"};
    // LR-393: the coarsest level a far group still goes to (the small things are a few pixels sooner); none named: all
    std::map<std::string, int> farGroupMaxLevel;
    std::vector<float> farKeep{1.f, 1.f, 1.f, 1.f, 0.5f, 1.f / 12};
    float farGroveKeep = 0.1f, farStandKeep = 0.f;
    // LR-384: chunks of levels 1..farCoverMaxLevel carry a coarse cover (forest, marsh, rock, moisture
    // as eco fields) worked out from the macro land alone, no tile: a client fills the far forest and
    // the meadows by it out to the horizon
    int farCoverMaxLevel = 6;
    std::vector<std::string> farCoverFields{"forest", "marsh", "outcrop", "moisture"};
};

class CoreLand {
public:
    // `height`: the land's height at world metres (null: the core's own heights, bilinear)
    CoreLand(const Settings& s, std::uint32_t seed, std::shared_ptr<const lr::core::world::Fields> core,
             std::function<float(double, double)> height, std::vector<KeepOut> keepOut, CoreLandOptions o = {});

    // Every water course of the world in world metres, source to mouth: the core's rivers and the
    // creeks, shaped (riffles, fords' shallows).
    const std::vector<River>& network() const { return network_; }

    struct Tile {
        int tx = 0, ty = 0;
        Landscape land;               // origin at the tile's corner minus the margin
        std::vector<Object> objects;  // world coordinates, in the tile's own square
        bool full = false;            // ecology built and objects scattered (else only the land and water)
    };
    // A tile (cached); `full`: with its ecology and objects (made on first need: far chunks only want
    // the land's heights, which cost a fraction of it)
    const Tile& tile(int tx, int ty, bool full = false);
    std::pair<int, int> tileOf(double x, double y) const;

    // The ground as the landscape cuts it (channels, banks), world metres.
    float groundAt(double x, double y);
    // LR-381: a landscape field at world metres (the tile's ecology, bilinear)
    float fieldAt(Field f, double x, double y);
    // LR-384: the coarse cover at world metres from the macro land and the core's climate alone (no
    // tile, cheap): what the tiles' ecology would grow there on the scale of `spacingM`. Fields filled:
    // Elevation, Slope, Moisture, Soil, Sun, TempC, Marsh, Outcrop, Forest.
    std::array<float, kFieldCount> coverAt(double x, double y, float spacingM);
    // LR-393: the far trees of a rect (world metres), keep of them (farObjects on coverAt; no tile built)
    void farTreesIn(double x0, double y0, double x1, double y1, float keep, std::vector<FarObject>& out, int level = 1);
    // The strongest ground layer at a place (settings.ground index).
    int groundLayerAt(double x, double y);
    // The objects whose position lies in [x0, x1) x [y0, y1), world metres.
    void objectsIn(double x0, double y0, double x1, double y1, std::vector<Object>& out);

    const Settings& settings() const { return settings_; }
    const std::vector<KeepOut>& keepOut() const { return keepOut_; }
    bool keptOut(double x, double y) const;   // inside a settlement's ground (world metres)
    const CoreLandOptions& options() const { return opt_; }
    float height(double x, double y) const;
    float terrace(double x, double y, float h) const;   // LR-395
    float riverTerrace(double x, double y, float h) const;   // the macro land (no channels cut)

private:
    Macro macroFor(int tx, int ty) const;
    void buildNetwork();

    Settings settings_;
    std::uint32_t seed_;
    std::shared_ptr<const lr::core::world::Fields> core_;
    std::function<float(double, double)> height_;
    std::vector<KeepOut> keepOut_;
    CoreLandOptions opt_;
    std::vector<River> network_;
    // LR-390: the core's biomes as wood and marsh (EcologySettings::biomes) on its grid, blended over the borders
    void buildBiomeCover();
    std::shared_ptr<const std::vector<float>> wood_, marsh_;
    // LR-395: river terraces: each core cell's nearest river's water surface and the metres to it (within reach)
    std::vector<float> riverFloor_, riverDist_;
    void buildRiverFloor();
    std::map<std::pair<int, int>, std::vector<int>> riversByTile_;
    // LR-384: the river segments (a, b, half width) by tile, for the far cover's water mask (lazy)
    struct WaterSeg { P2 a, b; float half; };
    std::map<std::pair<int, int>, std::vector<WaterSeg>> waterSegs_;
    const std::vector<WaterSeg>& waterSegsOf(int tx, int ty);
    std::map<std::pair<int, int>, std::pair<std::uint64_t, std::unique_ptr<Tile>>> tiles_;
    std::uint64_t use_ = 0;
    std::recursive_mutex mu_;
};

} // namespace lr::landscape

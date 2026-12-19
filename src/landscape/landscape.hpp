#pragma once
// LR-378: a living landscape made as one piece from a seed: relief, then the water that shaped it
// (rivers that run downhill in channels, lakes in basins, marsh in hollows), then ecology fields
// (moisture, height above the stream, soil, sun, scree, forest), then trails between the places
// people would go, then every tree, bush, rock and log where that ground would grow or keep it,
// each standing on the ground. Not noise plus dice: every object has a reason in the fields.
//
// Independent of the sim (stdlib + terrain_gen only; json only in settings_json.cpp) so the ASCII
// client, the UE client and Campfire can use the same generator. Deterministic in the seed: the
// same seed and settings give the same land, and any part of it can be scattered on its own
// (scatter() of a rect equals that rect of the whole).
//
// Coordinates: metres, x east, y south (the sim's), z up; grid sample (i, j) sits at
// (i * cellM, j * cellM), the region spans [0, (n - 1) * cellM] on both axes.

#include <array>
#include <map>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "sim/terrain_gen.hpp"

namespace lr::landscape {

namespace terrain_gen = lr::sim::terrain_gen;

struct P2 {
    float x = 0, y = 0;
};

// The named fields every niche reads, one value a grid cell (names in fieldName()).
enum class Field : std::uint8_t {
    Elevation,    // metres
    Slope,        // degrees
    Moisture,     // 0..1
    Hand,         // metres above the nearest stream or lake (height above nearest drainage)
    Soil,         // 0..1 depth of soil: thin on crests and steeps, deep in hollows and on alluvium
    Sun,          // 0..1 light on the ground from the sun's side
    Forest,       // 0..1 canopy cover of the stands
    Edge,         // 0..1 the forest's margin (ecotone): bushes and young trees
    Shore,        // 0..1 nearness to a river's or a lake's edge
    Channel,      // 0..1 inside a river channel
    Riffle,       // 0..1 a fast reach (riffle, rapid) of a river here
    Scree,        // 0..1 talus at the foot of a steep slope
    Outcrop,      // 0..1 bare rock: steeps, thin-soiled crests
    Marsh,        // 0..1 wet ground: filled hollows, flat low floodplain
    Trail,        // 0..1 on or by a trail
    WaterDepth,   // metres of water over the ground (0 on land)
    TempC,        // mean annual temperature, C (a region: EcologySettings::tempC; a tile: the macro world's)
    // LR-381: the relief's memory of water and wind, and the light that reaches the ground
    DryBed,       // 0..1 a dry stream bed: water gathers here in wet seasons (a catchment too small for a river)
    Gully,        // 0..1 a ravine / gully: a concave run down a slope, damp and shaded at its floor
    Litter,       // 0..1 where leaves, needles, twigs and drift wood pile up (hollows, the lee, dry beds)
    Exposure,     // 0..1 a crest or windward face swept bare by the wind
    Light,        // 0..1 light under the canopy (sun x gaps; scatter() replaces it by the crowns it placed)
    // LR-390: how much the climate lets woods close (a tile: the macro world's biome, EcologySettings::biomes;
    // a region: 1). Open land (a meadow, a steppe) keeps groves only (EcologySettings::grove*)
    Wood,
    Count
};
constexpr int kFieldCount = int(Field::Count);
const char* fieldName(Field f);
bool fieldFromName(const std::string& name, Field& out);

// Trapezoid membership: 1 in [lo, hi], down to 0 over `soft` beyond each end.
struct Range {
    float lo = -1e30f, hi = 1e30f, soft = 0;
    float eval(float v) const;
};
// A product of ranges over fields: how well a place suits something.
struct Niche {
    std::vector<std::pair<Field, Range>> terms;
    float eval(const std::array<float, kFieldCount>& f) const;
};

struct ReliefSettings {
    float sizeM = 2048, cellM = 4, macroCellM = 32;
    float maxHeightM = 220;
    // Uplift of the geology step: base everywhere, + ranges where a low-frequency mask is high.
    float upliftBase = 0.25f, rangesUplift = 1.0f, rangesScaleM = 3000, rangesCover = 0.45f;
    // LR-395 (owner: the land one height with mountains, no levels): the hills in steps (benches and risers), their
    // height and riser by a smooth field (no two hillsides cut alike), their strength by another (some hills smooth)
    struct Terraces {
        float regionM = 5000;   // LR-395 (owner: not all in levels): the terraced lands are regions of this scale, smooth land between
        float stepMin = 0, stepMax = 0, fieldM = 1400, riserMin = 0.15f, riserMax = 0.4f, strength = 0.85f, cover = 0.6f, minM = 12;
        float faultThrowM = 0, faultShare = 0.5f, seaCliffM = 0;
        float riverQ = 0, riverReachM = 800, riverStepMin = 3, riverStepMax = 9;   // LR-395: river terraces: rivers from riverQ m3/s, within riverReachM   // LR-395: faults' greatest throw, the share of cells with one; sea cliffs' height
    } terraces;
    float tiltM = 30;              // the region leans this much across, one way from the seed (where rivers go)
    terrain_gen::GeologySettings geology{};
    // hills: more uplift in a mid-frequency pattern, so geology carves them with their own valleys
    float hillsUplift = 0.35f, hillsScaleM = 260, detailM = 0.6f, detailScaleM = 36;
    // basins: lakes are scooped where a valley runs slow (glacial hollows), not left by noise
    int basins = 3;
    float basinRadiusMinM = 40, basinRadiusMaxM = 110, basinDepthMinM = 3, basinDepthMaxM = 7;
    float basinMinCatchmentKm2 = 0.05f, basinMaxSlopeDeg = 6;
    terrain_gen::WaterSettings water{};
    float thermalDeg = 36;
    int thermalIterations = 40;
};

struct HydrologySettings {
    float runoffM3sKm2 = 0.015f;   // mean discharge a km2 of catchment (central Europe ~10..20 l/s)
    float orographic = 0.6f;       // more rain on high ground: rain x (1 + orographic * height share)
    float channelMinKm2 = 0.1f;    // catchment where a stream starts
    std::vector<float> inflowKm2;  // rivers that come in across the border, their catchment outside
    // Hydraulic geometry (Leopold & Maddock): width = a Q^b, depth = c Q^f.
    float widthCoef = 4.0f, widthExp = 0.5f, depthCoef = 0.3f, depthExp = 0.4f;
    float minWidthM = 0.8f, minDepthM = 0.15f;
    float freeboardM = 0.5f;       // the water below the valley floor it runs in
    float meander = 1.4f;          // sideways swing in widths, in full on flat reaches
    float meanderWavelength = 11;  // in widths
    float meanderMaxCells = 1.6f;  // cap of the swing in grid cells
    float bankSlope = 0.8f;        // rise a metre outward from the water's edge
    float bankWidthMin = 1.5f;
    // LR-382: the water cuts into the land, never stands on a bank raised for it: its surface follows
    // the ground under it (only down); where the bed falls steeper than fallSlope the surface steps
    // down by fallStepM at a time (pools and falls, a cascade on a cliff)
    float fallSlope = 0.08f, fallStepM = 1.5f;
    float riffleSlope = 0.006f, rapidSlope = 0.03f;
    float riffleShallowing = 0.4f;   // a riffle's depth is this share less, its width half of it more
    float lakeMinDepthM = 0.8f, lakeMinAreaM2 = 1500;
    float marshDepthM = 0.25f;     // a hollow too small for a lake is filled to this below its rim
    float shoreBandM = 14;         // how far from the water's edge the shore field reaches
};

struct EcologySettings {
    float moistureTwi = 0.45f, moistureHand = 0.35f, moistureShore = 0.2f, handScaleM = 4;
    float twiLo = 2, twiHi = 12;
    float sunAzimuthDeg = 180, sunAltitudeDeg = 40;   // azimuth from north, clockwise: 180 = from the south
    float soilBase = 0.6f, soilSlope = 0.9f, soilConcave = 4.0f, soilAlluvium = 0.35f;
    float cliffDeg = 38, screeRadiusM = 24, outcropDeg = 32;
    float marshHandM = 0.8f, marshSlopeDeg = 3, marshPatchScaleM = 120;
    Niche forest;                     // where stands can grow
    float forestPatchScaleM = 260, forestPatchWeight = 0.5f, forestCover = 0.45f, forestSoft = 0.08f;
    int forestBlur = 2;               // passes: how wide the margin (edge) is
    // LR-390: groves on open land (Field::Wood < 1): the stands keep only where this noise is high
    float groveScaleM = 180, groveLo = 0.58f, groveHi = 0.72f;
    // LR-390: what a macro world's biome (by name, e.g. the core's "steppe") lets grow: wood 0..1 (1: woods
    // close where the niche allows, 0: open land with groves), marsh 0..1 (wet ground on its flats).
    // A biome not named: wood 1, marsh 0. smoothM: how far the biomes' borders blend.
    struct BiomeCover {
        float wood = 1, marsh = 0;
    };
    std::map<std::string, BiomeCover> biomes;
    float biomeSmoothM = 160;
    float tempC = 8;                  // the region's mean annual temperature (a tile reads its macro's)
    // LR-381: memory of water and wind
    float windAzimuthDeg = 270;       // the prevailing wind comes from here (azimuth from north): westerlies
    float dryBedMinKm2 = 0.008f;      // catchment where a seasonal (dry) bed starts; below the river's channel_min_km2
    float gullyMinDeg = 10;           // a concave run this steep is a gully
    float canopyShade = 0.85f;        // share of light a closed canopy takes (the field Light before scatter)
    std::uint32_t salt = 0x5eed;
};

struct TrailSettings {
    int autoSites = 3;            // natural settlement sites to find (and join) when none are given
    float siteMinApartM = 500;
    float siteMarginShare = 0.12f; // sites keep this share of the side away from the region's edge
    Niche site;                   // where a settlement would sit
    float widthM = 1.2f;
    float gradeCost = 60;         // cost x (1 + gradeCost * grade^2)
    float forestCost = 0.6f;
    float fordMaxDepthM = 0.6f, fordCost = 25;
    float reuse = 0.5f;           // an existing trail costs this share
    int extraLinks = 1;           // links beyond the spanning tree (to the next nearest site)
};

enum class WaterMode : std::uint8_t { No, Allow, Only };

struct Group {
    std::string id;
    float spacingM = 4;          // Poisson-disc spacing of the candidates
    float density = 1;           // acceptance scale
    // LR-390: what every layer of the group needs on top of its own niche: a tier's ground (trees need
    // deeper soil and gentler slopes than shrubs, shrubs than grass and moss)
    Niche niche;
    // LR-394 (owner: cliffs as Manor Lords and KCD2 have them, not salted over the steep): hard beds every
    // intervalM of height, dipping a little one way and waving, outcrop where they cross the steep, in runs
    // broken by gaps; a layer takes its place in a bed by its `strata` range (0 the bed's foot .. 1 its top)
    struct Strata {
        float intervalM = 0;    // 0: none
        float dip = 0.05f;      // metres of a bed's rise per metre one way (its way from the seed)
        float waveM = 260, waveAmpM = 4;
        float runM = 110, gap = 0.42f;   // runs ~runM long, the share of the bed broken off
        float hard = 1;          // the share of beds hard enough to stand out
    } strata;
};

struct Layer {
    std::string id;
    int group = 0;
    Niche niche;
    bool hasStrata = false;      // LR-394: its place in its group's beds (Group::Strata)
    Range strata;
    float sizeFieldM = 0;        // LR-394: > 0: the size from a smooth field of this scale (a wall's pieces alike, walls not)
    float strataLine = 0;        // > 0: drawn onto the band's middle line from this far (in the band's share) round it: walls
    float weight = 1;
    float heightMin = 1, heightMax = 2;
    float radiusM = 0.3f;        // footprint on the ground (trunk, stone), at heightMax
    float drawM = 1;             // canopy / crown radius for previews, at heightMax
    float sink = 0.02f;          // share of the height set into the ground (stones sit in it)
    WaterMode water = WaterMode::No;
    float clumpScaleM = 0, clump = 0;   // patches of one kind (stands, thickets)
    std::array<std::uint8_t, 3> rgb{60, 90, 50};
    // how a client draws it: a model kind by name ("" = drawn by none) and that model's own height,
    // so an object's scale is height / artHeightM
    std::string art;
    float artHeightM = 0;
    // LR-381: a Thomas cluster process (parents on a `clusterParentM` grid with chance `clusterParentP`,
    // offspring within ~`clusterSigmaM`): stands and drifts around their centres, not noise blobs.
    float clusterParentM = 0, clusterSigmaM = 0, clusterParentP = 0.5f, cluster = 0;
    // LR-381: neighbours already placed (earlier groups, or this one's earlier rows): `gain` > 0 draws
    // this layer near them (deadwood by a dead tree, seedlings round a parent), < 0 keeps it off.
    struct Near {
        int layer = -1;
        float radiusM = 5, gain = 1;
    };
    std::vector<Near> near;
    // LR-381: this layer's crowns shade what comes after (Light under them falls by `shade`).
    float shade = 0;
    // LR-381: the plant species it stands for (content/world/flora/species.json), "" for none; its
    // indicator values filled the niche terms the layer did not set by hand
    std::string species;
};

struct GroundLayer {
    std::string id;
    Niche niche;
    float weight = 1;
    std::array<std::uint8_t, 3> rgb{100, 120, 70};
    std::string art;   // a client's ground kind for it ("" = the client's own)
};

struct Settings {
    ReliefSettings relief;
    HydrologySettings hydrology;
    EcologySettings ecology;
    TrailSettings trails;
    std::vector<Group> groups;
    std::vector<Layer> layers;
    std::vector<GroundLayer> ground;
};

enum class Reach : std::uint8_t { Run, Riffle, Rapid };

struct RiverPoint {
    P2 p;
    float surface = 0, bed = 0, width = 1, depth = 0.2f, discharge = 0, slope = 0;
    Reach reach = Reach::Run;
};
struct River {
    std::vector<RiverPoint> pts;   // source to mouth
    int intoRiver = -1, intoLake = -1, fromLake = -1;
    float catchmentKm2 = 0;
};
struct Lake {
    float level = 0, areaM2 = 0, maxDepthM = 0;
    P2 centre;
    int outflow = -1;
};
struct Trail {
    std::vector<P2> pts;
    float width = 1;
    int from = -1, to = -1;   // sites
};
struct Site {
    P2 p;
    float score = 0;
    bool given = false;       // passed in by the caller (a settlement), not found
};
struct Ford {
    P2 p;
    int river = -1;
    float depth = 0;
};

struct Object {
    std::uint16_t layer = 0;
    P2 p;
    float z = 0;          // base: the lowest ground under the footprint minus the sink
    float radius = 0, height = 0, draw = 0, yaw = 0;
};

struct Rect {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool contains(P2 p) const { return p.x >= x0 && p.x < x1 && p.y >= y0 && p.y < y1; }
};

struct Segment {
    P2 a, b;
    int owner = 0, index = 0;   // river / trail, point index of a
    float reach = 0;            // influence radius around the line
};

// Segments by grid bucket: what is near a point.
class SegmentIndex {
public:
    void build(const std::vector<Segment>& segs, float cellM, float extentM);
    template <class Fn> void near(P2 p, Fn&& fn) const;
    const std::vector<Segment>& segments() const { return segs_; }

private:
    std::vector<Segment> segs_;
    std::vector<std::vector<int>> buckets_;
    float cell_ = 32;
    int n_ = 0;
};

// A circle nothing is scattered in (a settlement's ground).
struct KeepOut {
    P2 c;
    float r = 0;
};

class Landscape {
public:
    std::uint32_t seed = 0;
    Settings settings;
    P2 origin;                                          // the world's coordinates of sample (0, 0): noise and
                                                        // candidates are hashed in world metres, so tiles agree
    std::vector<KeepOut> keepOut;                       // local coordinates
    terrain_gen::Grid ground;                           // heights before the channels are cut
    std::array<std::vector<float>, kFieldCount> fields;
    std::vector<int> lakeId;                            // per cell, -1 none
    std::vector<float> catchmentM2;                     // per cell, rain-weighted area draining through it
    std::vector<River> rivers;
    std::vector<Lake> lakes;
    std::vector<Trail> trails;
    std::vector<Site> sites;
    std::vector<Ford> fords;
    SegmentIndex riverIndex, trailIndex;

    int n() const { return ground.w; }
    float cellM() const { return ground.spacing; }
    float extentM() const { return float(ground.w - 1) * ground.spacing; }
    bool inside(P2 p) const { return p.x >= 0 && p.y >= 0 && p.x <= extentM() && p.y <= extentM(); }

    // The ground with the river channels and banks cut in (what everything stands on).
    float groundAt(P2 p) const;
    // Water over p: its surface (lake level or river surface); false on dry land.
    bool waterAt(P2 p, float* surface = nullptr) const;
    float fieldAt(Field f, P2 p) const;                 // bilinear
    std::array<float, kFieldCount> fieldsAt(P2 p) const;
    // Distance from p to the nearest trail's edge (large when none is near).
    float trailEdgeDistance(P2 p) const;
};

// The whole landscape. `pois`: places that must be joined by trails (settlements); none: the
// generator finds `trails.autoSites` natural sites itself.
Landscape generate(const Settings& s, std::uint32_t seed, const std::vector<P2>& pois = {});

// Every object whose position falls in `r`, each on the ground; the same objects as the same
// rect of a scatter over the whole region.
std::vector<Object> scatter(const Landscape& l, const Rect& r);

// LR-393: a group's objects (the trees) over a world rect without a tile: the scatter's own candidates (the
// same cells, positions, hashes, layers and heights) judged by `fields` (a coarse sampler: CoreLand::coverAt),
// the Poisson neighbours by their priority (their own fit taken as this one's), the crowns' shade left out.
// Thinned by a stable rank: keep k returns those with rank < k, so a smaller keep is a subset of a larger one
// (a far view coarser than a near one shows some of the same trees, never others).
struct FarObject {
    std::uint16_t layer = 0;
    double x = 0, y = 0;   // world metres
    float height = 0, yaw = 0, rank = 0;
};
// LR-394: a world point's place in a group's hard beds (0 a bed's foot .. 1 its top), -1 off them
float strataAt(const Group& G, double wx, double wy, float z, std::uint32_t seed);
void farObjects(const Settings& s, std::uint32_t seed, const std::string& group, double x0, double y0, double x1,
                double y1, float keep, float cellM, const std::function<std::array<float, kFieldCount>(double, double)>& fields,
                std::vector<FarObject>& out);
Rect wholeRegion(const Landscape& l);

// Ground layer weights at p (sum 1), in settings.ground order.
std::vector<float> groundWeights(const Landscape& l, P2 p);

// ---------------------------------------------------------------------------
// Tiles over a larger world (a continent made elsewhere, e.g. src/core/world): the macro world's land
// is kept as it is (its ridges, valleys, rivers and lakes), the tile only adds what lives at the
// walking scale: the ecology fields, the river channels cut and their riffles, and every object.
// Rivers come from the macro world's whole network (shaped once with shapeRiver), so a stream runs
// on across tile borders; candidates are hashed in world metres, so neighbouring tiles agree.
struct Macro {
    std::function<float(double x, double y)> height;       // world metres -> ground height
    std::function<float(double x, double y)> stillWater;   // the sea's or a lake's surface, NaN where none
    std::function<float(double x, double y)> catchmentM2;  // drainage area through the place (null: none)
    std::function<float(double x, double y)> tempC;        // mean annual temperature (null: ecology.tempC)
    std::function<float(double x, double y)> wood;         // LR-390: Field::Wood (null: 1)
    std::function<float(double x, double y)> marsh;        // LR-390: the biome's wet ground 0..1 (null: none)
    std::vector<River> rivers;                             // world coordinates, through the tile and near it
    std::vector<KeepOut> keepOut;                          // world coordinates
};
// A tile of `sizeM` with its corner at `origin` (world metres); objects are scattered in local
// coordinates (add origin), keep a margin of ~100 m inside the tile for the ones you use.
// `ecology` false: the land and water only (buildEcology later gives the same tile).
Landscape generateTile(const Settings& s, std::uint32_t seed, const Macro& m, P2 origin, float sizeM, bool ecology = true);
// Shape a river made of a cell path (source to mouth; p, surface, width, depth, discharge set):
// smoothed, swinging on flat reaches, the surface never rising, riffles and pools, fords' shallows.
// `cellM`: the path's cell size; `salt`: the river's own noise; `reshape` false: a line smoothed
// already (only the slope, the reaches and the riffles' shallows).
// `ground` (LR-382): the land the line runs over (the same coordinates); given, the line is sampled
// every `sampleM` and its surface cut into that land (see HydrologySettings::fallSlope).
using GroundFn = std::function<float(float x, float y)>;
void shapeRiver(River& r, const HydrologySettings& hs, float cellM, std::uint32_t salt, bool reshape = true,
                const GroundFn& ground = {}, float sampleM = 4.f);

// Stages, for the tool and tests.
void buildRelief(Landscape& l);
void buildHydrology(Landscape& l);
void buildEcology(Landscape& l);
void buildTrails(Landscape& l, const std::vector<P2>& pois);
void buildHydrologyTile(Landscape& l, const Macro& m);

// ---------------------------------------------------------------------------

template <class Fn> void SegmentIndex::near(P2 p, Fn&& fn) const {
    if (n_ <= 0) return;
    const int i = int(p.x / cell_), j = int(p.y / cell_);
    if (i < 0 || j < 0 || i >= n_ || j >= n_) return;
    for (int k : buckets_[std::size_t(j) * std::size_t(n_) + std::size_t(i)]) fn(segs_[std::size_t(k)]);
}

} // namespace lr::landscape

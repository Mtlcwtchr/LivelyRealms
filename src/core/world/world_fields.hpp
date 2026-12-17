#pragma once
// LR-364: the core's world - the land, its water, climate, biomes and soils, made once from a seed
// (doc/design/core_worldgen.md). Pure and deterministic: the same seed and settings give the same
// fields on every machine (fixed summation orders, integer-cell noise, no threads inside a stage).
//
// The order is nature's: tectonics -> fluvial erosion (implicit stream power, Braun & Willett 2013,
// routed over a priority-flood surface, Barnes 2014; drainage area by multiple flow directions,
// Freeman 1991) -> climate (temperature by altitude, orographic rain with rain shadow) -> erosion
// again with the rain -> hydrology (sea, lakes by water balance, rivers by discharge) -> biomes
// (Whittaker: temperature x rain, with slope and wetness) -> soils.

#include <cstdint>
#include <vector>

namespace lr::core::world {

struct Settings {
    std::uint64_t seed = 1;
    double sizeM = 12000.0;     // a side of the (square) world
    int samples = 1024;         // fields a side; the solve runs coarse -> fine up to this
    // tectonics
    bool island = false;        // the sea all round (an island), not along one or two sides
    double seaShare = 0.22;     // of the map under the sea (along one or two coasts)
    double beltShare = 0.35;    // of the land in mountain belts
    double upliftMmYr = 1.2;    // in the belts' cores; the lowland a fraction of it
    double lowlandUplift = 0.22;
    // LR-392: the ranges' skirts: a wider band round each ridge line rising this share of the core's uplift (the
    // foothills and the massif's shoulders: a range stands on its own upland, not as a lone wall on the plain); 0 off
    double foothills = 0.0;
    // fluvial erosion: dh/dt = U - K A^m S (n = 1), hillslopes diffuse with Kd
    double k = 7.0e-6;          // m^(1-2m) / yr at hardness 0.5
    double m = 0.5;
    double kd = 0.001;          // m^2 / yr (more rounds the summits into domes: ~sqrt(kd*years) of it)
    double kdFine = 0.001;      // the same on the finer levels: low keeps their gullies and screes while kd sets
                                // how far apart the big valleys lie (LR-379)
    double years = 1.5e6;       // the coarse level's time; finer levels refine it
    double talusSoft = 0.75;    // the steepest slope (tan) of soft rock ...
    double talusHard = 2.2;     // ... and of hard rock (cliffs)
    // climate
    double seaLevelTempC = 14.0;
    double polewardTempC = 8.0; // colder over the map's poleward side (north, -y)
    double lapseCPerKm = 6.5;
    double rainMmYr = 900.0;    // brought by the wind off the sea
    double orographic = 1.0;    // how much a rise wrings out of the air
    double orographicScaleM = 450.0;   // LR-390: a climb of this many metres (x orographic) wrings the air out
    double rainRecycleM = 0.0;  // LR-390: metres of land over which the air regains the land's evaporation
                                // (towards recycleShare of what it brought off the sea); 0: never (a dry lee)
    double recycleShare = 0.6;
    // biomes (LR-390): Whittaker's thresholds and the meadows that are not about rain
    double steppeRainMm = 200.0;      // drier: a steppe (a desert if warm)
    double meadowRainMm = 380.0;      // drier: grassland
    double forestRainMm = 600.0;      // a warm land (over 10 C) needs this + 25 mm a degree for woods, else a meadow
    double marshTwi = 12.0, marshSlope = 0.04;   // a marsh: wetter and flatter than these
    double floodplainSediment = 0.0;  // LR-390: loose deposit (m) on flat ground that makes a floodplain meadow; 0: none
    double floodplainSlope = 0.03;
    double subalpineMeadowC = 0.0;    // LR-390: degrees above the tree line that are mountain meadows; 0: none
    // hydrology
    double inflowKm2 = 900.0;   // a river from beyond the map: its catchment there, entering on the land side
    double riverQ = 0.08;       // m^3/s: a cell with more is a stream or river
    double evaporationMmYr = 700.0;
};

enum class Soil : std::uint8_t { rock = 0, stony = 1, loam = 2, alluvium = 3, peat = 4, sand = 5 };

// Biome ids (content maps them to materials, nature and the AI's cells).
enum class Biome : std::uint8_t {
    ocean = 0, lake, marsh, meadow, steppe, forest, conifer, tundra, alpine, rock, snow, desert, beach,
    count
};
const char* biomeName(Biome b);

struct RiverPoint {
    float x = 0, y = 0;         // metres
    float width = 0, depth = 0; // metres
    float surface = 0;          // the water's height, never rising downstream
    float q = 0;                // m^3/s
};
struct River {
    std::vector<RiverPoint> points;   // from the source down to its mouth
    int into = -1;                    // the river it joins (-1: the sea, a lake or off the map)
};
struct Lake {
    float level = 0;            // the water's height
    float area = 0;             // m^2
    bool endorheic = false;     // never spills: its water only evaporates
};

struct Fields {
    int n = 0;
    double cellM = 0;                   // metres between samples
    std::vector<float> height;          // metres; the sea floor below 0
    std::vector<float> hardness;        // 0 soft .. 1 hard rock
    std::vector<float> area;            // drainage area, m^2 (multiple flow directions)
    std::vector<float> discharge;       // mean flow through the cell, m^3/s
    std::vector<std::uint8_t> flowDir;  // the steepest receiver: 0..7 (E, NE, N, NW, W, SW, S, SE), 255 none
    std::vector<float> sediment;        // metres of loose deposit
    std::vector<float> temperature;     // mean annual, C
    std::vector<float> rain;            // mm / yr
    std::vector<float> wetness;         // topographic wetness index ln(A / tan b), clamped 0..20
    std::vector<float> soilDepth;       // metres
    std::vector<Soil> soil;
    std::vector<Biome> biome;
    std::vector<float> water;           // the water's surface where there is water (sea 0, lakes, rivers), else -1e9
    std::vector<std::int32_t> lakeOf;   // index into lakes, -1
    std::vector<Lake> lakes;
    std::vector<River> rivers;
    // a river from beyond the map enters here (tectonics sets it): its catchment there, m^2 and m^3/s
    double inflowX = -1, inflowY = -1, inflowArea = 0, inflowQ = 0;

    std::size_t at(int i, int j) const { return std::size_t(j) * std::size_t(n) + std::size_t(i); }
    bool wet(std::size_t k) const { return water[k] > -1e8f; }
    // bilinear over the grid at a point in metres (clamped)
    float sample(const std::vector<float>& f, double x, double y) const;
};

struct Timings {
    double tectonics = 0, erosion = 0, climate = 0, hydrology = 0, biomes = 0, total = 0;   // seconds
};

Fields generate(const Settings& s, Timings* t = nullptr);

// The stages, for tests and tools (generate runs them in order).
void tectonics(const Settings& s, Fields& f, std::vector<float>& uplift);
void erode(const Settings& s, Fields& f, const std::vector<float>& uplift, double years, const std::vector<float>* rain);
void route(Fields& f, const std::vector<float>* rain);   // area, discharge, flowDir over the current heights
void climate(const Settings& s, Fields& f);
void hydrology(const Settings& s, Fields& f);
void biomesAndSoils(const Settings& s, Fields& f);

// A hash of every field (determinism checks).
std::uint64_t fingerprint(const Fields& f);

} // namespace lr::core::world

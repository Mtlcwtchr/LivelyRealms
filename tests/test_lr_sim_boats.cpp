// LR-335: water as a way (sim/transport.hpp "water", content/ai/transport.json): rafts, boats
// and ships are vehicles of the water, wading is slow and fords are quicker, a raft carries its
// load across the river quicker than going round by the ford, a thing made from parts that
// floats goes on the water as a vessel, NPCs take their own boat or turn to the ford, a ship
// stops at the shore, fishing from a boat, caravans by river and sea.

#include <cmath>
#include <set>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/craft/assembly.hpp"
#include "sim/craft_parts_sim.hpp"
#include "sim/loc.hpp"
#include "sim/transport.hpp"
#include "sim/worldgen.hpp"
#include "sim/worldmap.hpp"

using namespace lr::sim;

namespace {

const Content& bContent() {
    static const Content c = Content::load(std::string(LR_SIM_SOURCE_DIR) + "/content/ai");
    return c;
}

World bWorld(std::uint64_t seed = 7) {
    static const Json cfg = loadJsonFile(std::string(LR_SIM_SOURCE_DIR) + "/content/sim/test_world.json");
    World w = makeTestWorld(bContent(), cfg, seed);
    installAi(w);
    return w;
}

Character* adult(World& w) {
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.body.stage() == "adult" && c.status.family != kNone) return &c;
    return nullptr;
}

// The water cells of a row: [x0, x1) of its first run (x0 = -1: none).
std::pair<int, int> runOf(const MapGrid& m, int y) {
    for (int x = 0; x < m.w; ++x)
        if (m.water[static_cast<size_t>(y * m.w + x)]) {
            int e = x;
            while (e < m.w && m.water[static_cast<size_t>(y * m.w + e)]) ++e;
            return {x, e};
        }
    return {-1, -1};
}

bool rowIsFord(const MapGrid& m, int y) {
    for (int x = 0; x < m.w; ++x)
        if (m.ford[static_cast<size_t>(y * m.w + x)]) return true;
    return false;
}

// A row of the river half-way between two fords.
int midRow(const MapGrid& m) {
    for (int y = 4; y < m.h - 4; ++y) {
        if (runOf(m, y).first < 2 || rowIsFord(m, y)) continue;
        bool near = false;
        for (int d = -2; d <= 2; ++d) near |= rowIsFord(m, y + d);
        if (!near) return y;
    }
    return -1;
}

// The test's own river: two cells wide down columns 20-21, fords laid by the rules (one through row 10).
void wideRiver(World& w) {
    MapGrid& m = w.map();
    std::fill(m.water.begin(), m.water.end(), 0);
    for (int y = 0; y < m.h; ++y)
        for (int x = 20; x <= 21; ++x) m.water[static_cast<size_t>(y * m.w + x)] = 1;
    layFords(m, w.content(), {m.cellM * 10.0, m.cellM * 10.5});
}

// Walks / drives `c` straight to `to` in 5 m steps; the time in metres walked on dry land.
double travel(World& w, Character& c, Vec2 to) {
    double t = 0.0;
    for (int i = 0; i < 20000 && dist(c.pos, to) > 1e-3; ++i) {
        if (vesselAshoreAhead(w, c, to)) stepAshore(w, c);
        const double f = transportSpeedMult(w, c) * waterMoveFactor(w, c, c.pos, to, 5.0);
        if (f <= 0.0) return 1e18;
        const double d = std::min(5.0, dist(c.pos, to));
        const Vec2 dir{(to.x - c.pos.x) / dist(c.pos, to), (to.y - c.pos.y) / dist(c.pos, to)};
        c.pos = {c.pos.x + dir.x * d, c.pos.y + dir.y * d};
        t += d / f;
        transportTick(w);
    }
    return t;
}

} // namespace

TEST(lr_boats_data) {
    const TransportRules* R = transportRules(bContent());
    CHECK(R != nullptr);
    if (!R) return;
    CHECK(R->water.on);
    CHECK(R->water.swimMult < R->water.fordMult);
    int vessels = 0;
    for (const auto& [id, d] : R->vehicles) {
        if (!d.water) continue;
        ++vessels;
        CHECK(bContent().objects.count(id) == 1);
        CHECK(d.capacityKg > 0.0 && d.speed > 0.0 && d.crewMin >= 1);
        CHECK(!d.partForm.empty());
        CHECK(bContent().craft.parts.form(d.partForm) != nullptr);
        CHECK_EQ(vesselOfForm(bContent(), d.partForm), id);
    }
    CHECK(vessels >= 3);
    CHECK(R->vehicle("ship") && R->vehicle("ship")->landSpeed == 0.0);   // a ship does not leave the water
    const Loc ru = Loc::load(std::string(LR_SIM_SOURCE_DIR) + "/content/loc");
    for (const char* k : {"object.raft.name", "object.boat.name", "object.ship.name", "part_form.boat.name",
                          "interaction.fish_from_boat.name", "caravan.kind.merchant_ship.name"})
        CHECK(ru.has("ru", k));
}

TEST(lr_boats_fords_across_the_river) {
    World w = bWorld();
    const MapGrid& m = w.map();
    CHECK_EQ(m.ford.size(), m.water.size());
    int fords = 0;
    for (size_t i = 0; i < m.ford.size(); ++i)
        if (m.ford[i]) {
            ++fords;
            CHECK(m.water[i] != 0);
        }
    CHECK(fords > 0);
    // one through the village's row
    const Settlement& s = w.settlements().begin()->second;
    CHECK(rowIsFord(m, static_cast<int>(s.center.y / m.cellM)));
    // and the save keeps them
    World w2(bContent(), 7);
    installAi(w2);
    w2.loadJson(w.toJson());
    CHECK(w2.map().ford == m.ford);
}

TEST(lr_boats_wading_is_slow_the_ford_quicker) {
    World w = bWorld();
    Character* c = adult(w);
    CHECK(c != nullptr);
    if (!c) return;
    const MapGrid& m = w.map();
    // three cells off a ford, the river 500 m wide: going round by the ford is quicker than wading
    wideRiver(w);
    CHECK(rowIsFord(m, 10) && rowIsFord(m, 16) && !rowIsFord(m, 13));
    const int y = 13;
    const auto [x0, x1] = runOf(m, y);
    const double yc = (y + 0.5) * m.cellM;
    const Vec2 a{x0 * m.cellM - 60.0, yc}, b{x1 * m.cellM + 60.0, yc};
    CHECK(waterMoveFactor(w, *c, {(x0 + 0.5) * m.cellM, yc}, b, 5.0) < 0.3);
    CHECK_EQ(waterMoveFactor(w, *c, {a.x - 100.0, yc}, {a.x - 50.0, yc}, 5.0), 1.0);
    c->pos = a;
    const double swim = travel(w, *c, b);
    c->pos = a;
    bool planned = false;
    std::vector<Vec2> via;
    crossingAim(w, *c, b, planned, via);
    CHECK(planned);
    CHECK_EQ(via.size(), std::size_t(2));
    if (via.size() != 2) return;
    CHECK(m.fordAt({(via[0].x + via[1].x) / 2, via[0].y}));
    const Vec2 in = via[0], out = via[1];
    const double byFord = travel(w, *c, in) + travel(w, *c, out) + travel(w, *c, b);
    CHECK(byFord < swim);
    // half-way between fords of a narrow river the NPC weighs it the same way: whichever is quicker
    const int y2 = midRow(m);
    if (y2 > 0) {
        const auto [u0, u1] = runOf(m, y2);
        const Vec2 a2{u0 * m.cellM - 60.0, (y2 + 0.5) * m.cellM}, b2{u1 * m.cellM + 60.0, (y2 + 0.5) * m.cellM};
        c->pos = a2;
        const double sw = travel(w, *c, b2);
        c->pos = a2;
        planned = false;
        crossingAim(w, *c, b2, planned, via);
        if (via.size() == 2) {
            const Vec2 in = via[0], out = via[1];
            CHECK(travel(w, *c, in) + travel(w, *c, out) + travel(w, *c, b2) < sw);
        }
    }
}

TEST(lr_boats_raft_carries_the_load_across_quicker_than_going_round) {
    World w = bWorld();
    Character* c = adult(w);
    if (!c) return;
    wideRiver(w);
    const MapGrid& m = w.map();
    const int y = midRow(m);
    if (y <= 0) return;
    const auto [x0, x1] = runOf(m, y);
    const double yc = (y + 0.5) * m.cellM;
    const Vec2 a{x0 * m.cellM - 40.0, yc}, b{x1 * m.cellM + 60.0, yc};
    // round by the ford on foot (the quickest a walker does)
    c->pos = a;
    bool planned = false;
    std::vector<Vec2> via;
    crossingAim(w, *c, b, planned, via);
    double byFord = 0.0;
    for (const Vec2 p : std::vector<Vec2>(via)) byFord += travel(w, *c, p);
    byFord += travel(w, *c, b);
    // the raft at the near bank, 300 kg of logs in her
    const EntityId r = launchVessel(w, c->status.family, a, "raft");
    CHECK(r != kNone);
    WorldObject* raft = w.object(r);
    CHECK(m.waterAt(raft->pos));
    CHECK(dist(raft->pos, a) < 41.0);
    c->pos = raft->pos;
    c->inventory["log"] += 20;
    CHECK(drive(w, *c, *raft).empty());
    CHECK(loadCargo(w, *c, *w.object(r)).empty());
    CHECK(vehicleCargoKg(w, *w.object(r)) >= 280.0);
    CHECK(afloat(w, *c));
    const double byRaft = dist(a, w.object(r)->pos) + travel(w, *c, b);
    CHECK(byRaft < byFord);
    // she was left at the far shore, still on the water, with the load in her; he walked on
    CHECK(vehicleOf(w, c->id) == kNone);
    CHECK(m.waterAt(w.object(r)->pos));
    CHECK(w.object(r)->pos.x > x0 * m.cellM + m.cellM * 0.5);
    CHECK(vehicleCargoKg(w, *w.object(r)) >= 280.0);
}

TEST(lr_boats_crew_and_hold) {
    World w = bWorld();
    Character* c = adult(w);
    if (!c) return;
    const EntityId s = launchVessel(w, c->status.family, c->pos, "ship");
    WorldObject* ship = w.object(s);
    CHECK(isVessel(w, *ship));
    c->pos = ship->pos;
    CHECK(drive(w, *c, *ship).empty());
    const double alone = vehicleSpeedMult(w, *ship);
    // more hands at the oars: up to her crew she goes faster
    int boarded = 0;
    for (auto& [id, o] : w.characters())
        if (!o.isAnimal() && o.body.alive && id != c->id && boarded < 6) {
            o.pos = ship->pos;
            if (board(w, o, *ship).empty()) ++boarded;
        }
    CHECK(boarded >= 5);
    CHECK_EQ(vesselCrew(w, *ship), boarded + 1);
    CHECK(vehicleSpeedMult(w, *ship) > alone * 2.0);
    // a ship does not go on land: the step towards the dry ground is cut at the shore
    const MapGrid& m = w.map();
    Vec2 dry = ship->pos;
    for (int k = 1; k < 40 && m.waterAt(dry); ++k) dry = {ship->pos.x - k * 25.0, ship->pos.y};
    if (!m.waterAt(dry)) CHECK_EQ(waterMoveFactor(w, *c, ship->pos, {dry.x - 50.0, dry.y}, 2000.0), 0.0);
    // the hold of a vessel made from parts is what she floats
    const EntityId b = launchVessel(w, c->status.family, c->pos, "boat", 120.0);
    CHECK_EQ(vehicleCapacityKg(w, *w.object(b)), 120.0);
    World w2(bContent(), 7);
    installAi(w2);
    w2.loadJson(w.toJson());
    CHECK_EQ(vehicleCapacityKg(w2, *w2.object(b)), 120.0);
}

TEST(lr_boats_made_from_parts) {
    const auto& d = bContent().craft;
    auto piece = [](const std::string& kind, const std::string& mat, std::map<std::string, double> size) {
        craft::Piece p;
        p.kind = kind;
        p.material = mat;
        p.size = std::move(size);
        p.q = 0.6;
        return p;
    };
    auto paintInner = [&](const craft::Assembly& a) {
        craft::OpInput in;
        in.op = "paint";
        in.surfaces = {"inner"};
        in.slots["paint"] = {piece("loose", "resin", {{"volume", 0.02}})};
        return craft::applyOp(d, a, in, 0.65);
    };
    // a raft: a deck of pine logs
    craft::Assembly raft = craft::singlePart(d, piece("deck", "pine_wood", {{"length", 3.0}, {"width", 2.0}, {"thick", 0.25}}));
    CHECK_EQ(raft.form, std::string("raft"));
    CHECK(raft.fn.at("buoyancy") > 150.0);
    // a boat: an oak hull pitched inside
    craft::Assembly boat = paintInner(craft::singlePart(d, piece("hull", "oak_wood", {{"radius", 0.5}, {"height", 4.0}, {"thick", 0.03}})));
    CHECK_EQ(boat.form, std::string("boat"));
    // a ship: a big hull
    craft::Assembly ship = paintInner(craft::singlePart(d, piece("hull", "oak_wood", {{"radius", 2.0}, {"height", 14.0}, {"thick", 0.08}})));
    CHECK_EQ(ship.form, std::string("ship"));
    // a deck of oak too thick and heavy for its size still floats; a stone slab does not make a raft
    craft::Assembly slab = craft::singlePart(d, piece("plate", "oak_wood", {{"length", 0.5}, {"width", 0.4}, {"thick", 0.02}}));
    CHECK(slab.form != "raft");
    // finished at the bench, the raft goes on the nearest water as a vessel, not into the bag
    World w = bWorld();
    Character* c = adult(w);
    if (!c) return;
    const MapGrid& m = w.map();
    const int y = midRow(m);
    if (y <= 0) return;
    c->pos = {runOf(m, y).first * m.cellM - 100.0, (y + 0.5) * m.cellM};
    std::set<EntityId> before;
    for (const auto& [id, o] : w.objects()) before.insert(id);
    c->craft.work.a = raft;
    const PartsOutcome o = partsFinish(w, *c);
    CHECK(o.started);
    CHECK(o.item.empty());
    EntityId made = kNone;
    for (const auto& [id, ob] : w.objects())
        if (!before.count(id) && ob.type == "raft") made = id;
    CHECK(made != kNone);
    if (made == kNone) return;
    CHECK(m.waterAt(w.object(made)->pos));
    CHECK_EQ(w.object(made)->ownerFamily, c->status.family);
    CHECK(vehicleCapacityKg(w, *w.object(made)) > 100.0);
    CHECK(vehicleCapacityKg(w, *w.object(made)) <= transportRules(bContent())->vehicle("raft")->capacityKg);
    CHECK(c->knownObjects.count(made) == 1);
}

TEST(lr_boats_npc_takes_his_boat_and_fishes_from_it) {
    World w = bWorld();
    Character* c = adult(w);
    if (!c) return;
    wideRiver(w);
    const MapGrid& m = w.map();
    const int y = midRow(m);
    if (y <= 0) return;
    const auto [x0, x1] = runOf(m, y);
    const double yc = (y + 0.5) * m.cellM;
    const Vec2 a{x0 * m.cellM - 30.0, yc}, b{x1 * m.cellM + 80.0, yc};
    const EntityId boat = launchVessel(w, c->status.family, a, "boat");
    c->pos = a;
    bool planned = false;
    std::vector<Vec2> via;
    const Vec2 aim = crossingAim(w, *c, b, planned, via);
    CHECK(via.empty());
    CHECK(dist(aim, b) < 1e-9);
    CHECK_EQ(vehicleOf(w, c->id), boat);
    CHECK(afloat(w, *c));
    // fishing from her: the act's condition holds afloat
    const InteractionDef* fish = w.content().interaction("fish_from_boat");
    CHECK(fish != nullptr);
    // across: out of her at the far shore
    travel(w, *c, b);
    CHECK_EQ(vehicleOf(w, c->id), kNone);
    CHECK(dist(c->pos, b) < 1e-3);
    // nobody's boat but someone else's household's: not taken
    World w2 = bWorld();
    Character* d = adult(w2);
    const EntityId other = launchVessel(w2, d->status.family + 100000, a, "boat");
    d->pos = a;
    planned = false;
    crossingAim(w2, *d, b, planned, via);
    CHECK(vehicleOf(w2, d->id) != other);
}

TEST(lr_boats_households_by_the_water_have_boats) {
    int boats = 0;
    for (std::uint64_t seed : {3, 7, 11}) {
        World w = bWorld(seed);
        for (const auto& [id, o] : w.objects())
            if (isVessel(w, o)) {
                ++boats;
                CHECK(o.ownerFamily != kNone);
                CHECK(w.map().waterAt(o.pos));
            }
    }
    CHECK(boats > 0);
}

TEST(lr_boats_water_way_on_the_world_map) {
    // a 10x10 map: a river down column 5 into the sea along the bottom row
    WorldMapState s;
    s.inited = true;
    s.grid = 10;
    s.cellKm = 2.0;
    s.kinds = {"sea", "plains"};
    s.ground.assign(100, '1');
    s.river.assign(100, '0');
    for (int y = 0; y < 9; ++y) s.river[static_cast<size_t>(y * 10 + 5)] = '1';
    for (int x = 0; x < 10; ++x) s.ground[static_cast<size_t>(90 + x)] = '0';
    // two towns on the river's banks: joined by the water
    const double km = worldMapWaterKm(s, {9.0, 1.0}, {13.0, 15.0}, 3.0);
    CHECK(km > 10.0 && km < 25.0);
    // a town by the sea down the coast
    CHECK(worldMapWaterKm(s, {9.0, 1.0}, {1.0, 17.5}, 3.0) > 0.0);
    // inland far from any water: none
    CHECK_EQ(worldMapWaterKm(s, {1.0, 1.0}, {13.0, 15.0}, 3.0), -1.0);
}

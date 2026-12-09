// LR-273: personal taste (sim/taste.hpp, content/ai/taste/taste.json). Checked by numbers:
// a thing's axes follow its profile, a person's taste is fixed by the seed, neighbours
// differ, the culture, traits and age move it by what the data says, and trade weighs a
// thing by it.

#include <algorithm>
#include <cmath>
#include <set>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/combat_bridge.hpp"
#include "sim/gear.hpp"
#include "sim/orders.hpp"
#include "sim/player_asks.hpp"
#include "sim/taste.hpp"
#include "sim/trade.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;

namespace {

const Content& realContent() {
    static const Content c = Content::load(std::string(LR_SIM_SOURCE_DIR) + "/content/ai");
    return c;
}

World realWorld(std::uint64_t seed = 7) {
    static const Json cfg = loadJsonFile(std::string(LR_SIM_SOURCE_DIR) + "/content/sim/test_world.json");
    World w = makeTestWorld(realContent(), cfg, seed);
    installAi(w);
    return w;
}

std::vector<Character*> people(World& w) {
    std::vector<Character*> out;
    for (auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive && c.body.stage() == "adult") out.push_back(&c);
    return out;
}

double ax(const std::map<std::string, double>& m, const std::string& k) {
    auto it = m.find(k);
    return it == m.end() ? 0.0 : it->second;
}

} // namespace

TEST(lr_sim_taste_rules_and_item_axes) {
    const Content& ct = realContent();
    const TasteRules* R = tasteRules(ct);
    CHECK(R != nullptr);
    if (!R) return;
    CHECK(R->axes.size() >= 20);
    CHECK(R->domains.size() >= 5);
    ValidationReport rep;
    validateTaste(ct, rep);
    for (const auto& e : rep.errors) std::printf("  taste: %s\n", e.c_str());
    CHECK(rep.errors.empty());
    // food reads the material's flavour and the dish tags
    CHECK(ax(itemAxes(ct, "honey"), "sweet") > 0.5);
    CHECK(ax(itemAxes(ct, "meat"), "meaty") > 0.5);
    CHECK(ax(itemAxes(ct, "vegetables"), "meaty") < 0.0);
    CHECK(ax(itemAxes(ct, "ale"), "strong") > 0.3);
    // weapons read the fighting data: a spear is longer than a seax, a mace is not a blade
    CHECK(ax(itemAxes(ct, "spear"), "long_weapon") > ax(itemAxes(ct, "seax"), "long_weapon"));
    CHECK(ax(itemAxes(ct, "xiphos"), "blade") > 0.3);
    // armour: mail is heavier than a linen corslet
    CHECK(ax(itemAxes(ct, "mail_shirt"), "heavy_armour") > ax(itemAxes(ct, "linothorax"), "heavy_armour"));
    // a thing outside every domain has no taste profile (trade falls back to categories)
    CHECK(itemAxes(ct, "stone").empty());
    // every value stays in -1..1
    for (const auto& [id, d] : ct.items)
        for (const auto& [a, v] : itemAxes(ct, id)) CHECK(v >= -1.0 && v <= 1.0);
}

TEST(lr_sim_taste_fixed_and_different) {
    World w = realWorld();
    auto ps = people(w);
    CHECK(ps.size() >= 10);
    if (ps.size() < 10) return;
    // the born taste (without what life adds by habit, T2) is the same whenever asked
    ps[0]->tasteLife = TasteLife{};
    const Taste t1 = tasteFor(w, *ps[0]);
    for (int i = 0; i < 5; ++i) w.step();
    ps[0]->tasteLife = TasteLife{};
    CHECK(t1.axes == tasteFor(w, *ps[0]).axes);
    CHECK(!t1.axes.empty());
    // neighbours differ: the three strongest axes (with their sign) are rarely the same
    std::set<std::string> sigs;
    for (Character* c : ps) {
        std::string s;
        for (const auto& [a, v] : tasteTop(w, *c, 3)) s += a + (v > 0 ? "+" : "-") + ",";
        sigs.insert(s);
    }
    std::printf("  taste: %zu people, %zu distinct top-3\n", ps.size(), sigs.size());
    CHECK(sigs.size() * 10 >= ps.size() * 9);
    for (const auto& [a, v] : t1.axes) CHECK(v >= -1.0 && v <= 1.0);
}

TEST(lr_sim_taste_culture_traits_age) {
    World w = realWorld();
    const Content& ct = w.content();
    const TasteRules* R = tasteRules(ct);
    CHECK(R != nullptr);
    if (!R) return;
    auto ps = people(w);
    CHECK(!ps.empty());
    if (ps.empty()) return;
    Character& c = *ps[0];
    c.traits.clear();
    // the culture moves the taste by home_k x its home profile (same person, same noise)
    std::vector<std::string> cults;
    for (const auto& [id, cd] : ct.peoples.cultures)
        if (!homeTaste(ct, id).empty()) cults.push_back(id);
    CHECK(cults.size() >= 2);
    if (cults.size() < 2) return;
    const double homeK = R->c("home_k", 0.8);
    int checked = 0;
    c.culture = cults[0];
    const Taste ta = tasteFor(w, c);
    const auto ha = homeTaste(ct, cults[0]);
    for (size_t k = 1; k < cults.size() && checked < 3; ++k) {
        c.culture = cults[k];
        const Taste tb = tasteFor(w, c);
        const auto hb = homeTaste(ct, cults[k]);
        for (const auto& [a, va] : ta.axes) {
            const double vb = ax(tb.axes, a);
            if (std::abs(va) > 0.95 || std::abs(vb) > 0.95) continue; // clamped
            const double want = homeK * (ax(hb, a) - ax(ha, a));
            if (std::abs(want) < 0.05) continue;
            CHECK(std::abs((vb - va) - want) < 1e-9);
            ++checked;
        }
    }
    CHECK(checked > 0);
    c.culture = cults[0];
    // a trait moves its axes by the modifier's taste_bias
    const double plain = ax(tasteFor(w, c).axes, "strong");
    c.traits.push_back("hard_drinker");
    const double drinker = ax(tasteFor(w, c).axes, "strong");
    CHECK(drinker > plain || drinker >= 1.0);
    const double likeDrinker = liking(w, c, "ale");
    c.traits = {"lightweight"};
    const double light = ax(tasteFor(w, c).axes, "strong");
    CHECK(light < plain || light <= -1.0);
    CHECK(liking(w, c, "ale") < likeDrinker);
    c.traits.clear();
    // a child likes sweet more and strong drink less than the same person grown
    const int days = c.body.ageDays;
    const double adultSweet = ax(tasteFor(w, c).axes, "sweet");
    c.body.ageDays = 5 * kDaysPerYear;
    const double childSweet = ax(tasteFor(w, c).axes, "sweet");
    c.body.ageDays = days;
    CHECK(childSweet > adultSweet || childSweet >= 1.0);
}

TEST(lr_sim_taste_moves_trade_worth) {
    World w = realWorld();
    auto ps = people(w);
    CHECK(ps.size() >= 2);
    if (ps.size() < 2) return;
    Character& judge = *ps[0];
    Character& holder = *ps[1];
    holder.inventory["ale"] = 1;
    judge.traits = {"hard_drinker"};
    const double fond = worthTo(w, judge, "ale", holder);
    CHECK(std::abs(itemTaste(w, judge, "ale") - liking(w, judge, "ale")) < 1e-12);
    judge.traits = {"lightweight"};
    const double averse = worthTo(w, judge, "ale", holder);
    CHECK(fond > averse);
    // the person's own or foreign things: nativeness is +1 / -1 / 0
    for (const auto& [id, d] : w.content().items) {
        const double n = nativeness(w, judge, id);
        CHECK(n == 1.0 || n == -1.0 || n == 0.0);
    }
}

// --- T2: eating -------------------------------------------------------------------------

namespace {
const HtnMethod* foodMethod(const Content& ct, const std::string& id) {
    const HtnTask* t = ct.task("obtain_food");
    if (!t) return nullptr;
    for (const auto& m : t->methods)
        if (m.id == id) return &m;
    return nullptr;
}
} // namespace

TEST(lr_sim_taste_eat_choice_and_boredom) {
    World w = realWorld();
    const Content& ct = w.content();
    const InteractionDef* eat = ct.interaction("eat_honey_porridge");
    CHECK(eat != nullptr);
    if (!eat) return;
    CHECK_EQ(eatenItem(ct, *eat), std::string("honey_porridge"));
    const HtnMethod* sweet = foodMethod(ct, "eat_honey_porridge_carried");
    const HtnMethod* meat = foodMethod(ct, "eat_meat_pie_carried");
    CHECK(sweet != nullptr && meat != nullptr);
    if (!sweet || !meat) return;
    CHECK_EQ(methodEats(ct, *sweet), std::string("honey_porridge"));
    auto ps = people(w);
    Character& c = *ps[0];
    c.needs["hunger"] = 0.9;
    c.needs["thirst"] = 0.9;
    c.tasteLife = TasteLife{};
    // the better liked dish is the cheaper method
    const double ls = liking(w, c, "honey_porridge"), lm = liking(w, c, "meat_pie");
    const double bs = tasteMethodBias(w, c, *sweet), bm = tasteMethodBias(w, c, *meat);
    std::printf("  taste: like sweet %.2f meat %.2f, bias %.2f %.2f\n", ls, lm, bs, bm);
    if (std::abs(ls - lm) > 0.05) CHECK((ls > lm) == (bs < bm));
    // the same dish again and again costs more
    for (int i = 0; i < 3; ++i) c.tasteLife.recent.push_back({"honey_porridge", w.now()});
    CHECK_EQ(recentlyEaten(c, "honey_porridge"), 3);
    CHECK(tasteMethodBias(w, c, *sweet) > bs + 0.3);
    // a starving person hardly minds the taste
    c.tasteLife = TasteLife{};
    c.needs["hunger"] = 0.02;
    const double hungry = tasteMethodBias(w, c, *sweet);
    CHECK(std::abs(hungry) < std::abs(bs) * 0.5 + 1e-9);
}

TEST(lr_sim_taste_eat_pleasure_habit_aversion_save) {
    World w = realWorld();
    const Content& ct = w.content();
    auto ps = people(w);
    Character& c = *ps[0];
    c.tasteLife = TasteLife{};
    c.moodlets.clear();
    // make the person love sweet food: pleasure when eating the honey porridge
    c.tasteLife.drift["sweet"] = 0.4;
    c.tasteLife.drift["fancy_food"] = 0.4;
    c.traits = {"gluttonous"};
    const InteractionDef* eat = ct.interaction("eat_honey_porridge");
    CHECK(eat != nullptr);
    if (!eat) return;
    const double like = liking(w, c, "honey_porridge");
    tasteOnAct(w, c, *eat);
    CHECK_EQ(recentlyEaten(c, "honey_porridge"), 1);
    bool delicious = false, disgusting = false;
    for (const auto& m : c.moodlets) {
        if (m.id == "taste_delicious") delicious = m.value > 0;
        if (m.id == "taste_disgusting") disgusting = true;
    }
    std::printf("  taste: liking %.2f, delicious %d\n", like, delicious ? 1 : 0);
    if (like >= 0.3) CHECK(delicious);
    CHECK(!disgusting || like < 0);
    // the best and the worst liked of all the dishes: pleasure and disgust by the numbers
    {
        const InteractionDef *best = nullptr, *worst = nullptr;
        double hi = -2.0, lo = 2.0;
        for (const auto& [id, d] : ct.interactions) {
            const std::string it = eatenItem(ct, d);
            bool has = false;
            if (it.empty()) continue;
            const double l = liking(w, c, it, nullptr, &has);
            if (!has) continue;
            if (l > hi) hi = l, best = &d;
            if (l < lo) lo = l, worst = &d;
        }
        CHECK(best && worst);
        std::printf("  taste: dishes liked %.2f .. %.2f\n", lo, hi);
        const TasteRules* R = tasteRules(ct);
        auto valueOf = [&](const char* id) {
            for (const auto& m : c.moodlets)
                if (m.id == id) return m.value;
            return 0.0;
        };
        for (const InteractionDef* d : {best, worst}) {
            c.moodlets.clear();
            c.tasteLife.recent.clear();
            const double l = liking(w, c, eatenItem(ct, *d));
            tasteOnAct(w, c, *d);
            const double k = R->e("mood_k", 0.12);
            if (l >= R->e("like_at", 0.25)) CHECK(std::abs(valueOf("taste_delicious") - k * l) < 1e-9);
            if (l <= -R->e("like_at", 0.25)) CHECK(std::abs(valueOf("taste_disgusting") - k * l) < 1e-9);
        }
        CHECK(hi > lo + 0.3);
    }
    // habit: eating it pulls the axes a little towards it, within habit_max
    const double before = c.tasteLife.drift["sweet"];
    c.tasteLife.drift.clear();
    c.tasteLife.recent.clear();
    const double cur0 = ax(tasteFor(w, c).axes, "sweet");
    const double dish = ax(itemAxes(ct, "honey_porridge"), "sweet");
    for (int i = 0; i < 20; ++i) tasteOnAct(w, c, *eat);
    const double drift = c.tasteLife.drift["sweet"];
    std::printf("  taste: sweet %.2f dish %.2f drift %.3f\n", cur0, dish, drift);
    CHECK(drift * (dish - cur0) > 0.0);
    CHECK(std::abs(drift) <= 0.4 + 1e-9);
    CHECK(c.tasteLife.recent.size() <= 6);
    c.tasteLife.drift["sweet"] = before;
    c.tasteLife.drift["fancy_food"] = 0.4;
    // falling ill right after a meal turns the person from it, and it fades
    const double pre = liking(w, c, "honey_porridge");
    tasteOnIll(w, c);
    CHECK(aversionOf(w, c, "honey_porridge") > 0.99);
    const double post = liking(w, c, "honey_porridge");
    CHECK(post < pre - 0.5 || post <= -1.0);
    c.tasteLife.aversion["honey_porridge"] = w.now() - 56 * kTicksPerDay;
    CHECK(std::abs(aversionOf(w, c, "honey_porridge") - std::exp(-1.0)) < 1e-6);
    // saved and loaded with the person
    Json j = c;
    Character back = j.get<Character>();
    CHECK(back.tasteLife.recent.size() == c.tasteLife.recent.size());
    CHECK(back.tasteLife.drift == c.tasteLife.drift);
    CHECK(back.tasteLife.aversion == c.tasteLife.aversion);
}

TEST(lr_sim_taste_eat_in_the_world) {
    World w = realWorld();
    for (int i = 0; i < 2 * kTicksPerDay; ++i) w.step();
    int ate = 0;
    for (auto& [id, c] : w.characters())
        if (!c.tasteLife.recent.empty()) ++ate;
    std::printf("  taste: %d people remember what they ate after 2 days\n", ate);
    CHECK(ate > 0);
}

// --- T3: the tavern ---------------------------------------------------------------------

namespace {
std::string coinIdOf(const Content& ct) {
    for (const auto& [id, d] : ct.items)
        if (std::find(d.tags.begin(), d.tags.end(), "money") != d.tags.end()) return id;
    return "";
}
// The dish the person likes best / least among the cooked things (with a taste profile).
std::string dishBy(const World& w, const Character& c, bool best) {
    std::string out;
    double bv = best ? -2.0 : 2.0;
    for (const auto& [id, d] : w.content().items) {
        if (std::find(d.tags.begin(), d.tags.end(), "food") == d.tags.end()) continue;
        bool has = false;
        const double l = liking(w, c, id, nullptr, &has);
        if (has && (best ? l > bv : l < bv)) bv = l, out = id;
    }
    return out;
}
} // namespace

TEST(lr_sim_taste_tavern_choice_tip_and_knowledge) {
    World w = realWorld();
    const Content& ct = w.content();
    const TasteRules* R = tasteRules(ct);
    CHECK(R && !R->tavern.empty());
    if (!R) return;
    auto ps = people(w);
    CHECK(ps.size() >= 4);
    if (ps.size() < 4) return;
    // pick two sellers and a guest of three different households, not kin
    Character* guest = ps[0];
    std::vector<Character*> others;
    for (Character* c : ps)
        if (c != guest && !knowsWholeTaste(w, *guest, *c) && c->status.family != guest->status.family) others.push_back(c);
    CHECK(others.size() >= 2);
    if (others.size() < 2) return;
    Character& a = *others[0];
    Character& b = *others[1];
    guest->tasteLife = TasteLife{};
    a.tasteLife = TasteLife{};
    const std::string loved = dishBy(w, *guest, true), hated = dishBy(w, *guest, false);
    CHECK(!loved.empty() && !hated.empty() && loved != hated);
    a.inventory.clear();
    b.inventory.clear();
    a.inventory[hated] = 3;
    b.inventory[loved] = 3;
    // the same distance: the seller of the loved dish scores higher
    CHECK(placeScore(w, *guest, b, 30.0) > placeScore(w, *guest, a, 30.0));
    // distance counts: one unit of score per dist_m
    CHECK(std::abs((placeScore(w, *guest, b, 0.0) - placeScore(w, *guest, b, R->tv("dist_m", 60))) - 1.0) < 1e-9);
    // a good meal remembered makes the place better, a bad one worse
    const double before = placeScore(w, *guest, a, 30.0);
    guest->tasteLife.places[a.id] = -0.8;
    CHECK(placeScore(w, *guest, a, 30.0) < before);
    guest->tasteLife.places.erase(a.id);
    // a meal of the loved dish: a tip in coin when it pleased enough, the place remembered
    const std::string coin = coinIdOf(ct);
    guest->inventory[coin] = 20;
    b.inventory[coin] = 0;
    guest->tasteLife.recent.clear();
    const double like = liking(w, *guest, loved);
    const int tip = tasteOnMeal(w, *guest, b, loved, 4);
    std::printf("  taste: loved %s %.2f tip %d\n", loved.c_str(), like, tip);
    CHECK(guest->tasteLife.visits[b.id] == 1);
    CHECK(guest->tasteLife.places.count(b.id) == 1);
    if (like >= R->tv("tip_at", 0.4)) {
        CHECK(tip >= 1);
        CHECK_EQ(b.inventory[coin], tip);
        CHECK_EQ(guest->inventory[coin], 20 - tip);
    } else {
        CHECK_EQ(tip, 0);
    }
    // the seller learned one axis of the guest's taste from the face; it knows no more
    const auto known = knownTaste(w, b, *guest, 8);
    std::printf("  taste: seller knows %zu axes\n", known.size());
    CHECK(known.size() <= 1);
    for (const auto& [ax, v] : known) CHECK(b.tasteLife.known[guest->id].count(ax) == 1);
    // a stranger knows nothing, kin all of it
    CHECK(knownTaste(w, a, *guest, 8).empty() || !a.tasteLife.known[guest->id].empty());
    CHECK(knowsWholeTaste(w, *guest, *guest));
    // saved and loaded
    Json j = *guest;
    Character back = j.get<Character>();
    CHECK(back.tasteLife.places == guest->tasteLife.places);
    CHECK(back.tasteLife.visits == guest->tasteLife.visits);
    Json jb = b;
    CHECK(jb.get<Character>().tasteLife.known == b.tasteLife.known);
}

// --- T4: gear and orders ------------------------------------------------------------------

namespace {
bool tracedT(const Character& c, const std::string& code) {
    return std::any_of(c.ai.trace.begin(), c.ai.trace.end(), [&](const TraceEntry& e) { return e.code == code; });
}
} // namespace

TEST(lr_sim_taste_gear_dress_and_wield) {
    World w = realWorld();
    const Content& ct = w.content();
    const TasteRules* R = tasteRules(ct);
    const GearRules* G = gearRules(ct);
    CHECK(R && !R->gear.empty() && G);
    if (!R || !G) return;
    auto ps = people(w);
    // worn layers: for some person and some layer two carried things that please differently
    int swapped = 0;
    for (Character* c : ps) {
        for (const auto& s : G->slots)
            for (const auto& l : s.layers) {
                std::vector<std::pair<double, std::string>> v;
                for (const auto& [id, g] : G->items) {
                    if (g.slot != s.id || g.layer != l || !ct.items.count(id)) continue;
                    bool has = false;
                    const double lk = liking(w, *c, id, nullptr, &has);
                    if (has) v.emplace_back(lk, id);
                }
                if (v.size() < 2) continue;
                std::sort(v.begin(), v.end());
                const auto& lo = v.front();
                const auto& hi = v.back();
                if (hi.first - lo.first <= R->g("keep", 0.1) + 1e-6) continue;
                Character& p = *c;
                p.inventory.clear();
                p.worn.clear();
                p.inventory[lo.second] = 1;
                p.inventory[hi.second] = 1;
                p.worn[s.id + ":" + l] = lo.second;
                tasteDress(w, p);
                const auto on = p.worn.find(s.id + ":" + l);
                // the liked one goes on unless the slot's bulk forbids it (then the old stays)
                CHECK(on != p.worn.end());
                if (on != p.worn.end() && on->second == hi.second) ++swapped;
                if (swapped >= 3) break;
            }
        if (swapped >= 3) break;
    }
    std::printf("  taste: swapped %d layers to the liked thing\n", swapped);
    CHECK(swapped >= 1);
    // the weapon in hand: the combat order bent by taste, by the formula
    const CombatBridge* b = combatBridge(ct);
    CHECK(b && b->weaponItems.size() >= 2);
    if (!b || b->weaponItems.size() < 2) return;
    int bent = 0;
    for (Character* c : ps) {
        Character& p = *c;
        p.inventory.clear();
        p.worn.clear();
        std::vector<std::string> ws;
        for (const auto& it : b->weaponItems)
            if (ct.items.count(it)) ws.push_back(it), p.inventory[it] = 1;
        std::string expect;
        double bv = -1e9;
        for (size_t i = 0; i < ws.size(); ++i) {
            const double v = liking(w, p, ws[i]) - R->g("rank_k", 0.5) * static_cast<double>(i) +
                             (i == 0 ? R->g("keep", 0.1) : 0.0);
            if (v > bv) bv = v, expect = ws[i];
        }
        tasteDress(w, p);
        if (expect == ws.front()) {
            CHECK(wielded(p).empty()); // the combat data picks the first anyway
        } else {
            CHECK_EQ(wielded(p), expect);
            ++bent;
        }
        // one weapon only: nothing taken in hand by taste
        p.inventory.clear();
        p.inventory[ws.back()] = 1;
        tasteDress(w, p);
        CHECK(wielded(p).empty());
        // a thing taken in hand on purpose (not a weapon of the data) stays
        p.inventory = {{ws[0], 1}, {ws[1], 1}, {"stone", 1}};
        p.worn[kWieldKey] = "stone";
        if (ct.items.count("stone") && !b->weaponOfItem.count("stone")) {
            tasteDress(w, p);
            CHECK_EQ(wielded(p), std::string("stone"));
        }
    }
    std::printf("  taste: %d of %zu took a liked weapon over the first\n", bent, ps.size());
    // the player's person is not dressed by taste
    Character& pl = *ps[0];
    pl.controller.kind = Controller::Kind::Player;
    pl.inventory.clear();
    pl.worn.clear();
    for (const auto& it : b->weaponItems)
        if (ct.items.count(it)) pl.inventory[it] = 1;
    tasteDress(w, pl);
    CHECK(wielded(pl).empty());
}

TEST(lr_sim_taste_gear_gain_wishes_and_order) {
    World w = realWorld();
    const Content& ct = w.content();
    const TasteRules* R = tasteRules(ct);
    const CombatBridge* b = combatBridge(ct);
    CHECK(R && b);
    if (!R || !b) return;
    auto ps = people(w);
    CHECK(ps.size() >= 2);
    if (ps.size() < 2) return;
    Character& c = *ps[0];
    Character& m = *ps[1];
    c.inventory.clear();
    c.worn.clear();
    // not gear: nothing to gain
    CHECK(gearGain(w, c, "coin") < -1e6);
    // gain against the best own weapon
    std::vector<std::pair<double, std::string>> ws;
    for (const auto& it : b->weaponItems)
        if (ct.items.count(it)) ws.emplace_back(liking(w, c, it), it);
    std::sort(ws.begin(), ws.end());
    CHECK(ws.size() >= 2);
    if (ws.size() < 2) return;
    CHECK(std::abs(gearGain(w, c, ws.back().second) - ws.back().first) < 1e-9); // nothing own yet
    c.inventory[ws.front().second] = 1;
    CHECK(std::abs(gearGain(w, c, ws.back().second) - (ws.back().first - ws.front().first)) < 1e-9);
    c.inventory[ws.back().second] = 1;
    CHECK(std::abs(gearGain(w, c, ws.front().second) - (ws.front().first - ws.back().first)) < 1e-9);
    // wishes: signed axes of the thing's domains, strong enough, the strongest first
    const std::string item = ws.back().second;
    const auto wish = tasteWishes(w, c, item);
    const Taste t = tasteFor(w, c);
    const auto doms = itemDomains(ct, item);
    CHECK(wish.size() <= 3);
    for (const auto& x : wish) {
        const std::string id = x.substr(0, x.size() - 1);
        const TasteAxis* a = R->axis(id);
        CHECK(a != nullptr);
        if (!a) continue;
        CHECK(a->domain == "*" || std::find(doms.begin(), doms.end(), a->domain) != doms.end());
        const double v = t.axes.at(id);
        CHECK(std::abs(v) >= R->g("wish_at", 0.4));
        CHECK((v > 0) == (x.back() == '+'));
    }
    std::printf("  taste: wishes for %s: %zu\n", item.c_str(), wish.size());
    // the order handed over: liking plus what the wishes met; warmer or colder; the maker learns
    c.relations.erase(m.id);
    m.tasteLife = TasteLife{};
    const double base = liking(w, c, item);
    const double p = tasteOnOrder(w, c, m, item, {});
    CHECK(std::abs(p - base) < 1e-9);
    const double aff = c.relations[m.id].affinity;
    if (p >= R->g("like_at", 0.25)) CHECK(aff > 0);
    else if (p <= R->g("dislike_at", -0.3)) CHECK(aff < 0);
    else CHECK(aff == 0);
    CHECK(tracedT(c, "order.liked"));
    // a wish the thing cannot meet lowers it by wish_k
    const double p2 = tasteOnOrder(w, c, m, item, {"no_such_axis+"});
    CHECK(std::abs(p2 - std::clamp(base - R->g("wish_k", 0.3), -1.0, 1.0)) < 1e-9);
}

TEST(lr_sim_taste_buys_liked_gear_and_orders_with_wishes) {
    World w = realWorld();
    const Content& ct = w.content();
    const TasteRules* R = tasteRules(ct);
    const CombatBridge* b = combatBridge(ct);
    CHECK(R && b);
    if (!R || !b) return;
    // the NPC buyer and the player's person as a smith beside it
    Character* npc = nullptr;
    Character* me = nullptr;
    std::string lo, hi;
    for (Character* c : people(w)) {
        if (!npc) {
            std::vector<std::pair<double, std::string>> ws;
            for (const auto& it : b->weaponItems)
                if (ct.items.count(it)) ws.emplace_back(liking(w, *c, it), it);
            std::sort(ws.begin(), ws.end());
            if (ws.size() >= 2 && ws.back().first - ws.front().first >= R->g("buy_gain", 0.5) + 0.05)
                npc = c, lo = ws.front().second, hi = ws.back().second;
        } else if (c->status.family != npc->status.family) {
            me = c;
            break;
        }
    }
    CHECK(npc && me);
    if (!npc || !me) return;
    me->status.settlement = npc->status.settlement;
    Command tc;
    tc.type = "take_control";
    tc.args = {{"id", me->id}};
    CHECK_EQ(w.applyNow(tc).result, std::string("ok"));
    Command so;
    so.type = "set_occupation";
    so.args = {{"id", me->id}, {"role", "smith"}};
    CHECK_EQ(w.applyNow(so).result, std::string("ok"));
    const std::string coin = coinIdOf(ct);
    me->inventory[hi] = 1;
    npc->inventory.clear();
    npc->worn.clear();
    npc->inventory[lo] = 1;
    npc->inventory[coin] = 400;
    npc->ai.lastFailReason.clear();
    me->pos = npc->pos;
    std::printf("  taste: start gain %.2f price %d\n", gearGain(w, *npc, hi), askingPrice(w, *me, *npc, hi, 1));
    const int steps = static_cast<int>(R->g("look_days", 3) * kTicksPerDay) + 12;
    for (int i = 0; i < steps && !tracedT(*npc, "trade.liked"); ++i) {
        npc->inventory = {{lo, 1}, {coin, 400}}; // what it picks up meanwhile does not count
        npc->ai.lastFailReason.clear();
        w.step();
    }
    std::printf("  taste: %s over %s, gain %.2f, npc has %zu things, last %s\n", hi.c_str(), lo.c_str(), gearGain(w, *npc, hi),
                npc->inventory.size(), npc->ai.trace.empty() ? "" : npc->ai.trace.back().code.c_str());
    CHECK(tracedT(*npc, "trade.liked"));
    // an order with wishes keeps them through the saved list
    Order o;
    o.kind = "make";
    o.item = hi;
    o.price = 1;
    o.due = w.now() + kTicksPerDay;
    o.wish = {"blade+", "showy-"};
    std::string why;
    int id = 0;
    npc->inventory[coin] = 400;
    CHECK(placeOrder(w, *npc, *me, o, why, &id));
    const auto got = orderById(w, id);
    CHECK(got.has_value());
    if (got) CHECK(got->wish == o.wish);
    const Json* a = pendingAsk(w, *me, npc->id);
    CHECK(a != nullptr);
    if (a) CHECK(a->contains("wish"));
}

// --- T5: fashion ------------------------------------------------------------------------

TEST(lr_sim_taste_fashion_pull_and_drift) {
    World w = realWorld();
    const TasteRules* R = tasteRules(w.content());
    CHECK(R && !R->fashion.empty());
    if (!R) return;
    auto ps = people(w);
    CHECK(ps.size() >= 3);
    if (ps.size() < 3) return;
    Character& fan = *ps[0];
    Character& idol = *ps[1];
    Character& other = *ps[2];
    idol.status.settlement = other.status.settlement = fan.status.settlement;
    for (Character* c : ps) c->tasteLife = TasteLife{}, c->relations.clear();
    // nobody looked up to: no pull
    CHECK(admiredBy(w, fan).empty());
    CHECK(fashionPull(w, fan).empty());
    // respect makes an idol; plain acquaintance does not
    fan.relations[idol.id].respect = 0.8;
    fan.relations[other.id].familiarity = 0.9;
    const auto ad = admiredBy(w, fan);
    CHECK_EQ(ad.size(), size_t{1});
    if (ad.size() != 1) return;
    CHECK_EQ(ad[0].first, idol.id);
    // the pull of one idol is the idol's taste
    const Taste ti = tasteFor(w, idol);
    const auto pull = fashionPull(w, fan);
    for (const auto& [a, v] : ti.axes) CHECK(std::abs(pull.at(a) - v) < 1e-9);
    // a day: each axis moves towards the idol by rate x (0.5 + novelty)
    const Taste t0 = tasteFor(w, fan);
    std::string far;
    double gap = 0.0;
    for (const auto& [a, v] : ti.axes)
        if (std::abs(v - t0.axes.at(a)) > gap) gap = std::abs(v - t0.axes.at(a)), far = a;
    CHECK(gap > 0.1);
    tasteFashionDaily(w);
    const double k = R->f("rate", 0.02) * (0.5 + t0.novelty);
    const double want = k * (ti.axes.at(far) - t0.axes.at(far));
    CHECK(std::abs(fan.tasteLife.drift[far] - want) < 1e-9);
    // the idol looks up to nobody: unmoved
    CHECK(idol.tasteLife.drift.empty());
    // many days: closer, but no further than max from the born taste
    for (int d = 0; d < 400; ++d) tasteFashionDaily(w);
    const Taste t1 = tasteFor(w, fan);
    std::printf("  taste: %s gap %.2f -> %.2f\n", far.c_str(), gap, std::abs(ti.axes.at(far) - t1.axes.at(far)));
    CHECK(std::abs(ti.axes.at(far) - t1.axes.at(far)) < gap);
    for (const auto& [a, d] : fan.tasteLife.drift) CHECK(std::abs(d) <= R->f("max", 0.5) + 1e-9);
    // the settlement's fashion: what its admired like, strongest first, at most n
    const auto sf = settlementFashion(w, fan.status.settlement, 4);
    CHECK(!sf.empty() && sf.size() <= 4);
    for (size_t i = 1; i < sf.size(); ++i) CHECK(std::abs(sf[i - 1].second) >= std::abs(sf[i].second));
    for (const auto& [a, v] : sf) CHECK(std::abs(v) <= 1.0);
    // another settlement's idol does not pull
    fan.tasteLife = TasteLife{};
    idol.status.settlement = fan.status.settlement + 1000;
    CHECK(fashionPull(w, fan).empty());
}

TEST(lr_sim_taste_fashion_in_the_world) {
    // the daily pass runs in the world: a fan's drift moves within a few days
    World w = realWorld();
    auto ps = people(w);
    CHECK(ps.size() >= 2);
    if (ps.size() < 2) return;
    Character& fan = *ps[0];
    Character& idol = *ps[1];
    idol.status.settlement = fan.status.settlement;
    fan.relations[idol.id].respect = 0.9;
    fan.tasteLife.drift.clear();
    for (int i = 0; i < 2 * kTicksPerDay; ++i) {
        fan.relations[idol.id].respect = 0.9;
        w.step();
    }
    double moved = 0.0;
    for (const auto& [a, d] : fan.tasteLife.drift) moved += std::abs(d);
    std::printf("  taste: drift after 2 days %.3f\n", moved);
    CHECK(moved > 0.0);
}

// LR-273: personal taste (sim/taste.hpp, content/ai/taste/taste.json). Checked by numbers:
// a thing's axes follow its profile, a person's taste is fixed by the seed, neighbours
// differ, the culture, traits and age move it by what the data says, and trade weighs a
// thing by it.

#include <algorithm>
#include <cmath>
#include <set>

#include "framework.hpp"
#include "sim/ai.hpp"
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
    const Taste t1 = tasteFor(w, *ps[0]);
    for (int i = 0; i < 5; ++i) w.step();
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

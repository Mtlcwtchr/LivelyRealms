// LR-282 (F6): mixtures - ingredients with a history of treatment, continuous heat,
// a profile instead of shape metrics, archetypes of dishes and potions, distilling.
// The criterion of the stage: reference dishes and potions give the expected
// profiles and archetypes; everything is deterministic.

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>

#include "framework.hpp"
#include "sim/content.hpp"
#include "sim/craft/mixture.hpp"
#include "sim/taste.hpp"

using namespace lr::sim;
using namespace lr::sim::craft;

namespace {

const Content& mixContent() {
    static const Content c = Content::load(std::string(LR_SIM_SOURCE_DIR) + "/content/ai");
    return c;
}
const CraftData& D() { return mixContent().craft; }
const MixRules& R() {
    static const MixRules* r = mixRules(mixContent());
    return *r;
}

Mixture pot(std::initializer_list<std::pair<const char*, double>> list) {
    Mixture m;
    for (const auto& [mat, mass] : list) add(m, ingredientOf(D(), mat, mass));
    return m;
}

double ev(const MixProfile& p, const std::string& e) {
    auto it = p.effects.find(e);
    return it == p.effects.end() ? 0.0 : it->second;
}
double tv(const MixProfile& p, const std::string& a) {
    auto it = p.taste.find(a);
    return it == p.taste.end() ? 0.0 : it->second;
}

void dump(const char* what, const MixProfile& p) {
    if (!std::getenv("LR_MIX_DUMP")) return;
    std::cout << "[mix] " << what << ": " << p.archetype << " stage=" << p.stage << " tex=" << p.texture
              << " liq=" << p.liquid << " nut=" << p.nutrition << " tox=" << p.toxic << " pot=" << p.potency
              << " stab=" << p.stability << " alc=" << p.alcohol << " temp=" << p.temp << " mass=" << p.mass << "\n  ";
    for (const auto& [k, v] : p.taste) std::cout << k << "=" << v << " ";
    std::cout << "\n  ";
    for (const auto& [k, v] : p.effects) std::cout << k << "=" << v << " ";
    std::cout << "\n  name: " << p.name.taste << " | " << p.name.form << " | " << p.name.effect << "\n";
}

MixProfile prof(const char* what, const Mixture& m) {
    MixProfile p = profileOf(D(), R(), m);
    dump(what, p);
    return p;
}

// ---- the reference dishes and potions

Mixture stew() { // meat and vegetables cut up, in water, simmered two hours
    Mixture m = pot({{"water", 2.0}, {"meat_raw", 1.0}, {"garden_veg", 1.0}, {"salt", 0.05}});
    cut(R(), m, 1, 0.5);
    cut(R(), m, 2, 0.5);
    heat(D(), R(), m, 0.5, 2.0);
    return m;
}

Mixture roast(double hours) { // a piece of meat over the fire, no water
    Mixture m = pot({{"meat_raw", 1.0}});
    heat(D(), R(), m, 0.7, hours);
    return m;
}

Mixture porridge() { // flour, milk, honey stirred over a low fire
    Mixture m = pot({{"flour", 1.0}, {"milk", 1.0}, {"honey", 0.3}});
    heat(D(), R(), m, 0.4, 1.0);
    return m;
}

Mixture tea() { // mint in hot water, poured off
    Mixture m = pot({{"water", 2.0}, {"mint", 0.2}});
    cut(R(), m, 1, 0.5);
    heat(D(), R(), m, 0.4, 0.5);
    return strain(m);
}

Mixture healing() { // yarrow and silphium ground, steeped in spirit, poured off
    Mixture m = pot({{"spirit", 1.0}, {"yarrow", 0.5}, {"silphium", 0.5}});
    grind(R(), m, 1, 1.0);
    grind(R(), m, 2, 1.0);
    soak(R(), m, 24.0);
    return strain(m);
}

Mixture hemlockPoison() {
    Mixture m = pot({{"water", 1.0}, {"hemlock", 0.6}});
    grind(R(), m, 1, 1.0);
    soak(R(), m, 12.0, 0.3);
    return strain(m);
}

Mixture aleBrew() { // malt and hops boiled in water, then left to work for a week
    Mixture m = pot({{"water", 4.0}, {"barley_malt", 1.0}, {"hops", 0.1}});
    heat(D(), R(), m, 0.5, 1.0);
    rest(R(), m, 24.0);
    ferment(D(), R(), m, 144.0);
    return strain(m);
}

Mixture madderDye() {
    Mixture m = pot({{"water", 2.0}, {"madder", 0.5}});
    cut(R(), m, 1, 0.6);
    heat(D(), R(), m, 0.4, 2.0);
    return strain(m);
}

Mixture perfume() { // linden flowers and frankincense steeped in spirit, then distilled
    Mixture m = pot({{"spirit", 1.0}, {"linden_flower", 0.4}, {"frankincense", 0.2}});
    grind(R(), m, 1, 0.8);
    grind(R(), m, 2, 0.8);
    soak(R(), m, 24.0);
    return distill(D(), R(), m, 0.35, 0.8);
}

} // namespace

TEST(lr_sim_mixture_rules_load) {
    const MixRules* r = mixRules(mixContent());
    CHECK(r != nullptr);
    for (const auto& e : r->errors) std::cerr << "mixtures.json: " << e << "\n";
    CHECK(r->errors.empty());
    CHECK(r->archetypes.size() >= 10);
    CHECK(r->archetype(r->fallback) == nullptr || true);
    // every archetype points at a real item, and forms at real forms
    for (const auto& a : r->archetypes) {
        if (!a.item.empty() && !mixContent().items.count(a.item)) std::cerr << "no item " << a.item << "\n";
        CHECK(a.item.empty() || mixContent().items.count(a.item));
        CHECK(a.form.empty() || D().form(a.form) != nullptr);
    }
    // the liquids boil, the solids do not
    CHECK(D().material("alcohol")->p.at("volatility") > D().material("water")->p.at("volatility"));
    CHECK(isProp("volatility"));
}

TEST(lr_sim_mixture_heat_is_continuous_and_staged) {
    // cook grows with heat x time, through raw -> done -> over -> burnt
    std::string last = "raw";
    const char* order[] = {"raw", "done", "over", "burnt"};
    int idx = 0;
    double prev = -1.0;
    for (double h = 0.0; h <= 6.0; h += 0.25) {
        Mixture m = roast(h);
        const double c = m.parts.front().cook;
        CHECK(c >= prev - 1e-12);
        prev = c;
        const std::string st = cookStage(R(), c);
        while (idx < 4 && st != order[idx]) ++idx;
        CHECK(idx < 4); // stages only move forward
    }
    CHECK(cookStage(R(), roast(6.0).parts.front().cook) == "burnt");
    // half the heat for twice the time cooks about the same (an integral)
    Mixture a = pot({{"meat_raw", 1.0}}), b = pot({{"meat_raw", 1.0}});
    heat(D(), R(), a, 0.6, 1.0);
    heat(D(), R(), b, 0.3, 2.0);
    CHECK(std::abs(a.parts[0].cook - b.parts[0].cook) < 1e-9);
    // finer pieces cook faster
    Mixture f = pot({{"meat_raw", 1.0}});
    cut(R(), f, 0, 0.6);
    heat(D(), R(), f, 0.6, 1.0);
    CHECK(f.parts[0].cook > a.parts[0].cook);
    // each piece keeps its history
    CHECK(f.parts[0].history.size() == 2);
    CHECK(f.parts[0].history[0].op == "cut");
    CHECK(f.parts[0].history[1].op == "heat");
}

TEST(lr_sim_mixture_water_saves_from_burning) {
    // a wet pot over a low fire never burns; boiled dry over a high fire it does
    Mixture m = pot({{"water", 2.0}, {"meat_raw", 1.0}});
    heat(D(), R(), m, 0.4, 20.0);
    CHECK(cookStage(R(), m.parts.back().cook) != "burnt");
    CHECK(m.liquidMass() > 1.9); // below boiling nothing boils away
    Mixture dryPot = pot({{"water", 0.5}, {"meat_raw", 1.0}});
    heat(D(), R(), dryPot, 0.9, 12.0);
    CHECK(dryPot.liquidMass() < 0.05);
    CHECK(cookStage(R(), dryPot.parts.back().cook) == "burnt");
}

TEST(lr_sim_mixture_reference_dishes) {
    const MixProfile s = prof("stew", stew());
    CHECK_EQ(s.archetype, std::string("stew"));
    CHECK_EQ(s.stage, std::string("done"));
    CHECK(s.tags.count("cooked") && s.tags.count("hot"));
    CHECK(tv(s, "umami") > 0.1);
    CHECK(s.toxic < 0.05); // cooking made the meat safe

    const MixProfile r = prof("roast", roast(2.0));
    CHECK_EQ(r.archetype, std::string("roast"));
    CHECK_EQ(r.texture, std::string("solid"));

    const MixProfile b = prof("burnt", roast(8.0));
    CHECK_EQ(b.archetype, std::string("burnt_mess"));
    CHECK(tv(b, "bitter") > tv(r, "bitter") + 0.2);
    CHECK(b.nutrition < r.nutrition);

    const MixProfile p = prof("porridge", porridge());
    CHECK_EQ(p.archetype, std::string("porridge"));
    CHECK_EQ(p.texture, std::string("thick"));
    CHECK(tv(p, "sweet") > 0.1);
    CHECK_EQ(p.name.taste, std::string("mixture.taste.sweet"));

    const MixProfile t = prof("tea", tea());
    CHECK_EQ(t.archetype, std::string("herbal_tea"));
    CHECK(tv(t, "fresh") > 0.0);
    CHECK(t.nutrition < 0.05);

    // the same tea boiled hard for long loses its freshness (aromas cook off)
    Mixture over = pot({{"water", 3.0}, {"mint", 0.2}});
    heat(D(), R(), over, 0.7, 2.0);
    const MixProfile o = prof("overboiled tea", strain(over));
    CHECK(tv(o, "fresh") < tv(t, "fresh"));

    const MixProfile a = prof("ale", aleBrew());
    CHECK_EQ(a.archetype, std::string("ale"));
    CHECK(a.alcohol > 0.04);
    CHECK(a.tags.count("alcohol"));
    CHECK(tv(a, "bitter") > 0.0);
}

TEST(lr_sim_mixture_reference_potions) {
    const MixProfile h = prof("healing", healing());
    CHECK_EQ(h.archetype, std::string("healing_potion"));
    CHECK(ev(h, "aspect.life") >= 0.15);
    CHECK(h.stability >= 0.5);
    CHECK_EQ(h.name.form, std::string("mixture.form.healing_potion.name"));

    // ground fine it gives more than whole leaves in the same time
    Mixture whole = pot({{"spirit", 1.0}, {"yarrow", 0.5}, {"silphium", 0.5}});
    soak(R(), whole, 24.0);
    CHECK(ev(profileOf(D(), R(), strain(whole)), "aspect.life") < ev(h, "aspect.life"));

    const MixProfile p = prof("poison", hemlockPoison());
    CHECK_EQ(p.archetype, std::string("poison"));
    CHECK(p.toxic > 0.2);

    const MixProfile d = prof("dye", madderDye());
    CHECK_EQ(d.archetype, std::string("dye_bath"));
    CHECK(d.tags.count("colour_red"));

    const MixProfile f = prof("perfume", perfume());
    CHECK_EQ(f.archetype, std::string("perfume"));
    CHECK(ev(f, "fresh") > 0.12);
}

TEST(lr_sim_mixture_distill_by_volatility) {
    // wine over a gentle fire gives spirit; the water and the sweetness stay behind
    Mixture wine = pot({{"fruit_wine", 2.0}, {"water", 1.0}});
    const double before = wine.mass();
    Mixture cond = distill(D(), R(), wine, 0.35, 0.9);
    const MixProfile c = prof("spirit", cond);
    CHECK_EQ(c.archetype, std::string("spirit"));
    CHECK(c.alcohol > 0.9);
    CHECK(ev(c, "sweet") < 1e-6); // sweetness does not boil
    bool water = false;
    for (const auto& in : cond.parts) water = water || in.material == "water";
    CHECK(!water); // not hot enough for water
    CHECK(std::abs(wine.mass() + cond.mass() - before) < 1e-9); // no mass made or lost
    // hotter, water comes over too
    Mixture wine2 = pot({{"fruit_wine", 2.0}, {"water", 1.0}});
    Mixture hot = distill(D(), R(), wine2, 0.8, 0.9);
    bool water2 = false;
    for (const auto& in : hot.parts) water2 = water2 || in.material == "water";
    CHECK(water2);
    CHECK(profileOf(D(), R(), hot).alcohol < c.alcohol);
    // aspects concentrate in a smaller flask
    Mixture herb = pot({{"water", 3.0}, {"silphium", 1.0}});
    grind(R(), herb, 1, 1.0);
    soak(R(), herb, 24.0, 0.3);
    Mixture liquor = strain(herb);
    const double weak = ev(profileOf(D(), R(), liquor), "aspect.life");
    Mixture essence = distill(D(), R(), liquor, 0.6, 0.5);
    CHECK(ev(prof("essence", essence), "aspect.life") > weak);
}

TEST(lr_sim_mixture_slop_and_order) {
    // raw salt, water and greens: no archetype holds - slop, with an honest profile
    const MixProfile s = prof("slop", pot({{"water", 1.0}, {"salt", 0.3}, {"greens", 0.2}}));
    CHECK_EQ(s.archetype, R().fallback);
    CHECK(tv(s, "salty") > 0.1);
    // pouring one pot into another keeps the order in the log
    Mixture a = pot({{"water", 1.0}});
    Mixture b = pot({{"honey", 0.2}});
    combine(a, b, 0.5);
    CHECK_EQ(a.log.back().op, std::string("combine"));
    CHECK(std::abs(a.mass() - 1.1) < 1e-9);
}

TEST(lr_sim_mixture_deterministic) {
    auto sig = [](const Mixture& m) {
        const MixProfile p = profileOf(D(), R(), m);
        std::string s = p.archetype + p.stage;
        for (const auto& [k, v] : p.effects) s += k + std::to_string(v);
        return s;
    };
    CHECK_EQ(sig(stew()), sig(stew()));
    CHECK_EQ(sig(healing()), sig(healing()));
    CHECK_EQ(sig(aleBrew()), sig(aleBrew()));
}

TEST(lr_sim_mixture_made_item_for_taste_and_drinking) {
    // the bridge: an ordinary craft::Item that eating, drinking and taste read
    const Item soup = mixtureToItem(D(), R(), stew());
    CHECK_EQ(soup.derivedStr.at("archetype"), std::string("stew"));
    CHECK_EQ(soup.derivedStr.at("item"), std::string("meal"));
    CHECK(soup.tags.count("food") && soup.tags.count("cooked") && soup.tags.count("hot"));
    CHECK(soup.effects.count("umami"));
    CHECK(soup.p.at("nutrition") > 0.1);
    CHECK(soup.form == "stew");

    const Item pot2 = mixtureToItem(D(), R(), healing());
    CHECK_EQ(pot2.shape, std::string("liquid"));
    CHECK(pot2.form == "healing_potion");
    CHECK(pot2.effects.at("aspect.life") >= 0.15);
    CHECK(!pot2.trace.empty());

    // taste reads the dish like any made thing: a sweet porridge is sweeter than a stew
    const Item por = mixtureToItem(D(), R(), porridge());
    const auto axS = itemAxes(mixContent(), "meal", &soup);
    const auto axP = itemAxes(mixContent(), "honey_porridge", &por);
    auto get = [](const std::map<std::string, double>& m, const char* k) {
        auto it = m.find(k);
        return it == m.end() ? 0.0 : it->second;
    };
    CHECK(get(axP, "sweet") > get(axS, "sweet"));
    CHECK(get(axS, "meaty") > get(axP, "meaty"));
}

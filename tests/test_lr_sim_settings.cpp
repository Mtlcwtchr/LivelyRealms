// LR-288: settings. A setting is a data layer content/settings/<id>/ over the base: it hides the
// base folders it replaces whole, its own files and "_merge" files go over the rest. The game picks
// one per world (new game, save). LR-366: the base (dark fantasy of men) must load, validate and run.

#include <filesystem>
#include <fstream>
#include <set>
#include <string>

#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/content.hpp"
#include "sim/data_fs.hpp"
#include "sim/content.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;
namespace fs = std::filesystem;

namespace {

void writeFile(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f << text;
}

// Plain files again when the test ends, and fresh caches (no rule of a setting stays cached).
struct Unmount {
    ~Unmount() {
        data::mount("");
        data::reload();
    }
};

const std::string kContent = std::string(LR_SIM_SOURCE_DIR) + "/content";

} // namespace

TEST(lr_data_setting_layer_hides_and_overlays) {
    Unmount um;
    const fs::path d = fs::temp_directory_path() / "lr_data_settings";
    std::error_code ec;
    fs::remove_all(d, ec);
    writeFile(d / "content/species/elf.json", R"J({"id":"elf"})J");
    writeFile(d / "content/species/README.md", "x");
    writeFile(d / "content/species/cultures/old.json", R"J({"id":"old"})J");
    writeFile(d / "content/ai/items.json", R"J({"items":[{"id":"a"}]})J");
    writeFile(d / "content/settings/base/setting.json", R"J({"name":"n","default":true,"order":1})J");
    writeFile(d / "content/settings/alt/setting.json",
              R"J({"name":"m","order":2,"tech_level":"steel","hide":["species/"],"keep":["species/README.md"]})J");
    writeFile(d / "content/settings/alt/species/gnome.json", R"J({"id":"gnome"})J");
    writeFile(d / "content/settings/alt/ai/items.json", R"J({"_merge":true,"items":[{"id":"b"}]})J");
    writeFile(d / "mods/m1/species/orc.json", R"J({"id":"orc"})J");
    data::mountDefault((d / "bin/game.exe").string(), (d / "content").string());
    // the default setting: the base as it is
    CHECK_EQ(data::setting(), std::string("base"));
    CHECK_EQ(data::listSettings().size(), size_t(2));
    CHECK_EQ(data::listSettings()[1].value("id", std::string()), std::string("alt"));
    const std::string sp = (d / "content/species").string();
    auto has = [](const std::vector<std::string>& v, const char* n) { return std::find(v.begin(), v.end(), n) != v.end(); };
    CHECK(has(data::listFiles(sp), "elf.json"));
    CHECK(!has(data::listFiles(sp), "gnome.json"));
    CHECK(has(data::listFiles(sp), "orc.json"));
    // the other setting: the base species are hidden, its own and the mod's are there, README kept
    CHECK(data::setSetting("alt"));
    data::reload();
    CHECK_EQ(data::setting(), std::string("alt"));
    CHECK(!has(data::listFiles(sp), "elf.json"));
    CHECK(has(data::listFiles(sp), "gnome.json"));
    CHECK(has(data::listFiles(sp), "orc.json"));                       // a mod sits over the setting
    CHECK(has(data::listFiles(sp, ".md"), "README.md"));               // keep
    CHECK(!data::exists((d / "content/species/elf.json").string()));
    CHECK(data::listDirs(sp).empty());                                 // cultures/ of the base hidden too
    CHECK(!data::isDir((d / "content/species/cultures").string()));
    const Json items = data::readJson((d / "content/ai/items.json").string());
    CHECK_EQ(items["items"].size(), size_t(2));                        // merged over the base
    // an unknown setting changes nothing
    CHECK(!data::setSetting("nope"));
    CHECK_EQ(data::setting(), std::string("alt"));
    CHECK(!data::setSetting("../alt"));
    // back
    CHECK(data::setSetting(""));
    CHECK_EQ(data::setting(), std::string("base"));
    CHECK(data::exists((d / "content/species/elf.json").string()));
}

// LR-366: the base world is the dark fantasy of men; the mythic antiquity is an archive setting (a mod
// folder the game never mounts), the fantasy of many kinds waits in archive/races_later.
TEST(lr_content_one_dark_base_setting) {
    Unmount um;
    data::mount(kContent);
    CHECK(data::setSetting(""));
    CHECK_EQ(data::setting(), std::string("dark"));
    std::set<std::string> ids;
    for (const Json& m : data::listSettings()) ids.insert(m.value("id", std::string()));
    CHECK(ids.count("dark") && !ids.count("mythic") && !ids.count("fantasy"));
}

TEST(lr_content_dark_base_validates_and_lives) {
    Unmount um;
    data::mount(kContent);
    CHECK(data::setSetting(""));
    data::reload();
    const Content c = Content::load(kContent + "/ai");
    const ValidationReport r = validate(c);
    for (const auto& e : r.errors) std::cerr << "    " << e << "\n";
    CHECK(r.ok());
    // men only: five cultures of five lands, two faiths
    CHECK_EQ(c.peoples.races.size(), size_t(1));
    CHECK(c.peoples.races.count("human"));
    for (const char* cul : {"court_vale", "gothic_burg", "sun_city", "fen_folk", "north_clan"}) CHECK(c.peoples.cultures.count(cul));
    CHECK_EQ(c.peoples.cultures.size(), size_t(5));
    CHECK(!c.peoples.cultures.count("polis_hellene"));
    CHECK_EQ(c.peoples.homeBelt, std::string("heartvale"));
    CHECK(c.items.count("longsword") && c.items.count("steel_bar"));
    // a world of it lives a few days: men of the crown's vale
    Json cfg = loadJsonFile(kContent + "/sim/test_world.json");
    cfg["village_plan"] = true;
    World w = makeTestWorld(c, cfg, 11);
    installAi(w);
    std::set<std::string> cultures, races;
    for (const auto& [id, s] : w.settlements()) cultures.insert(s.culture);
    for (const auto& [id, ch] : w.characters())
        if (!ch.isAnimal()) races.insert(ch.race.empty() ? c.peoples.defaultRace : ch.race);
    for (const auto& cul : cultures) CHECK(c.peoples.cultures.count(cul));
    CHECK(races.size() == 1 && races.count("human"));
    w.run(Tick(2 * kTicksPerDay));
    int alive = 0;
    for (const auto& [id, ch] : w.characters()) alive += !ch.isAnimal() && ch.body.alive;
    CHECK(alive > 0);
}

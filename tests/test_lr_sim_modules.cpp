// LR-296: world modules. A module is a folder modules/<id>/ (module.json + files that mirror
// content/): on, it is a data layer and its patches apply; off, its content does not exist.
// Requirements and conflicts resolve by order, options patch files with their value, the
// independence check finds modules that step on each other or on the base, and the real
// content (the fate's stories in both settings) is clean and reads as before at the defaults.

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>

#include "framework.hpp"
#include "sim/data_fs.hpp"
#include "sim/fate.hpp"
#include "sim/world_modules.hpp"

using namespace lr::sim;
namespace fs = std::filesystem;

namespace {

void writeFile(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f << text;
}

struct Reset {
    ~Reset() {
        modules::configure(Json::object());
        data::mount("");
        data::reload();
    }
};

const std::string kContent = std::string(LR_SIM_SOURCE_DIR) + "/content";

fs::path makeTree(const char* name) {
    const fs::path d = fs::temp_directory_path() / name;
    std::error_code ec;
    fs::remove_all(d, ec);
    writeFile(d / "content/ai/x.json", R"J({"list":[{"id":"a"}],"n":1,"k":{"p":1}})J");
    writeFile(d / "content/settings/base/setting.json", R"J({"name":"n","default":true,"order":1})J");
    writeFile(d / "content/settings/alt/setting.json", R"J({"name":"m","order":2})J");
    // m1 adds b, and a slider doubles n
    writeFile(d / "content/modules/m1/module.json",
              R"J({"name":"m1","order":10,"options":[{"id":"k","kind":"slider","min":0,"max":4,"step":0.5,"default":1,
                  "set":{"ai/x.json":{"n":"=value * 2"}}}]})J");
    writeFile(d / "content/modules/m1/ai/x.json", R"J({"_merge":true,"list":[{"id":"b"}]})J");
    // m2 needs m1, adds c
    writeFile(d / "content/modules/m2/module.json", R"J({"name":"m2","order":20,"requires":["m1"]})J");
    writeFile(d / "content/modules/m2/ai/x.json", R"J({"_merge":true,"list":[{"id":"c"}]})J");
    // m3 cannot be with m1 (later: it gives way)
    writeFile(d / "content/modules/m3/module.json", R"J({"name":"m3","order":30,"conflicts":["m1"]})J");
    // m4 only in the setting alt
    writeFile(d / "content/modules/m4/module.json", R"J({"name":"m4","order":40,"settings":["alt"]})J");
    // m5 off by default: off, it takes a out of the base; a choice sets k.p
    writeFile(d / "content/modules/m5/module.json",
              R"J({"name":"m5","order":50,"default":false,"patch_off":{"ai/x.json":{"list":[{"id":"a","_remove":true}]}},
                  "options":[{"id":"mode","kind":"choice","default":"lo","choices":[{"id":"lo","set":{"ai/x.json":{"k":{"p":2}}}},
                  {"id":"hi","set":{"ai/x.json":{"k":{"p":9}}}}]}]})J");
    // a setting's own module
    writeFile(d / "content/settings/alt/modules/m6/module.json", R"J({"name":"m6","order":60})J");
    return d;
}

std::set<std::string> ids(const Json& x) {
    std::set<std::string> out;
    for (const auto& e : x["list"]) out.insert(e["id"].get<std::string>());
    return out;
}

} // namespace

TEST(lr_modules_layers_requires_conflicts_options) {
    Reset reset;
    const fs::path d = makeTree("lr_modules_a");
    data::mountDefault((d / "bin/game.exe").string(), (d / "content").string());
    const std::string x = (d / "content/ai/x.json").string();
    // defaults: m1, m2 on; m3 gives way to m1; m4 not in this setting; m5 off (a removed)
    Json j = data::readJson(x);
    CHECK((ids(j) == std::set<std::string>{"b", "c"}));
    CHECK_EQ(j["n"].get<int>(), 2);
    const Json desc = modules::describe();
    std::set<std::string> listed;
    for (const auto& m : desc) listed.insert(m["id"].get<std::string>());
    CHECK((listed == std::set<std::string>{"m1", "m2", "m3", "m5"}));
    for (const auto& m : desc)
        if (m["id"] == "m3") {
            CHECK(!m["on"].get<bool>());
            CHECK_EQ(m["why"].get<std::string>(), std::string("conflicts:m1"));
        }
    // m1 off: m2 falls with it, m3 comes on, n as the base has it
    modules::configure({{"modules", {{"m1", false}}}});
    data::reload();
    j = data::readJson(x);
    CHECK((ids(j) == std::set<std::string>{}));
    CHECK_EQ(j["n"].get<int>(), 1);
    for (const auto& m : modules::describe())
        if (m["id"] == "m2") CHECK_EQ(m["why"].get<std::string>(), std::string("requires:m1"));
    // m5 on with its choice, the slider clamped and stepped
    modules::configure({{"modules", {{"m5", true}}}, {"options", {{"m1.k", 9.3}, {"m5.mode", "hi"}}}});
    data::reload();
    j = data::readJson(x);
    CHECK((ids(j) == std::set<std::string>{"a", "b", "c"}));
    CHECK_EQ(j["n"].get<int>(), 8);   // clamped to 4, x2
    CHECK_EQ(j["k"]["p"].get<int>(), 9);
    // only the changes from the defaults are kept
    const Json norm = modules::normalized({{"modules", {{"m1", true}, {"m5", true}}}, {"options", {{"m1.k", 1}, {"m5.mode", "hi"}}}});
    CHECK_EQ(norm["modules"].size(), size_t(1));
    CHECK_EQ(norm["options"].size(), size_t(1));
    // the setting alt: its own module and m4 join
    CHECK(data::setSetting("alt"));
    data::reload();
    listed.clear();
    for (const auto& m : modules::describe()) listed.insert(m["id"].get<std::string>());
    CHECK(listed.count("m4") && listed.count("m6"));
    // command line
    Json cli = Json::object();
    CHECK(modules::cliArg(cli, "--module", "m1=off"));
    CHECK(modules::cliArg(cli, "--option", "m1.k=2.5"));
    CHECK(!modules::cliArg(cli, "--module", "m1=maybe"));
    CHECK_EQ(cli["options"]["m1.k"].get<double>(), 2.5);
    CHECK(!cli["modules"]["m1"].get<bool>());
}

TEST(lr_modules_lint_finds_overlaps) {
    Reset reset;
    const fs::path d = makeTree("lr_modules_b");
    data::mountDefault((d / "bin/game.exe").string(), (d / "content").string());
    auto errs = modules::lint();
    for (const auto& e : errs) std::printf("  %s\n", e.c_str());
    CHECK(errs.empty());
    // m7 brings b too (m1 does), m8 changes a of the base, m9 replaces the base file, m10 a bad patch path
    writeFile(d / "content/modules/m7/module.json", R"J({"name":"m7"})J");
    writeFile(d / "content/modules/m7/ai/x.json", R"J({"_merge":true,"list":[{"id":"b","v":1}]})J");
    writeFile(d / "content/modules/m8/module.json", R"J({"name":"m8"})J");
    writeFile(d / "content/modules/m8/ai/x.json", R"J({"_merge":true,"list":[{"id":"a","v":2}]})J");
    writeFile(d / "content/modules/m9/module.json", R"J({"name":"m9","requires":["nope"]})J");
    writeFile(d / "content/modules/m9/ai/x.json", R"J({"list":[]})J");
    writeFile(d / "content/modules/m10/module.json", R"J({"name":"m10","patch_on":{"ai/missing.json":{"a":1}}})J");
    errs = modules::lint();
    auto has = [&](const std::string& mod, const std::string& what) {
        for (const auto& e : errs)
            if (e.find("modules/" + mod + ":") == 0 && e.find(what) != std::string::npos) return true;
        return false;
    };
    for (const auto& e : errs) std::printf("  %s\n", e.c_str());
    CHECK(has("m7", "also brought by modules/m1"));
    CHECK(has("m8", "already in the base"));
    CHECK(has("m9", "replaces ai/x.json"));
    CHECK(has("m9", "unknown module nope"));
    CHECK(has("m10", "missing file"));
}

// the real content: every setting's modules are independent, the fate of the default world has
// every story, and each story can be taken out alone
TEST(lr_modules_real_content_clean) {
    Reset reset;
    data::mount(kContent);
    for (const Json& s : data::listSettings()) {
        const std::string id = s["id"];
        modules::configure(Json::object());
        CHECK(data::setSetting(id));
        data::reload();
        const auto errs = modules::lint();
        for (const auto& e : errs) std::printf("  [%s] %s\n", id.c_str(), e.c_str());
        CHECK(errs.empty());
        const fate::Rules r = fate::parseRules(data::readJson(kContent + "/ai/fate.json"));
        for (const auto& e : r.errors) std::printf("  [%s] %s\n", id.c_str(), e.c_str());
        CHECK(r.errors.empty());
        CHECK(r.enabled);
        std::set<std::string> ph;
        for (const auto& p : r.phenomena) ph.insert(p.id);
        CHECK(ph.count("breach") && ph.count("earthquake") && ph.count("plague") && ph.count("comet"));
        CHECK(r.factions.count("cult") && r.factions.count("order"));
        CHECK_EQ(ph.count("wyrm_wakes") > 0, id == "fantasy");   // the setting's own stories stay in it
        // the quakes out, the plague twice as often, the fate in general half as strong
        modules::configure({{"modules", {{"fate_quakes", false}}}, {"options", {{"fate_plague.frequency", 2}, {"fate.intensity", 0.5}}}});
        data::reload();
        const fate::Rules q = fate::parseRules(data::readJson(kContent + "/ai/fate.json"));
        CHECK(q.errors.empty());
        bool quake = false;
        for (const auto& p : q.phenomena) {
            if (p.id == "earthquake") quake = true;
            if (p.id == "plague") CHECK_EQ(p.mult, 2.0);
            if (p.id == "breach") CHECK_EQ(p.mult, 1.0);
        }
        CHECK(!quake);
        CHECK_EQ(q.intensity, 0.5);
        CHECK_EQ(q.phenomena.size() + 1, r.phenomena.size());
        // no fate at all
        modules::configure({{"modules", {{"fate", false}}}});
        data::reload();
        const fate::Rules off = fate::parseRules(data::readJson(kContent + "/ai/fate.json"));
        CHECK(!off.enabled);
        // fate off takes its stories with it (they require it)
        for (const auto& m : modules::describe())
            if (m["category"] == "fate" && m["id"] != "fate") CHECK(!m["on"].get<bool>());
    }
}

// the world sliders at their defaults write exactly what the base has (a world made with the
// defaults is the world as before)
TEST(lr_modules_defaults_change_nothing) {
    Reset reset;
    data::mount(kContent);
    modules::configure(Json::object());
    data::setSetting("");
    data::reload();
    for (const char* rel : {"ai/realm.json", "history/world.json"}) {
        std::ifstream f(kContent + "/" + rel);
        const Json raw = Json::parse(f, nullptr, true, true);
        CHECK(raw == data::readJson(kContent + "/" + rel));
    }
    modules::configure({{"options", {{"world_tuning.raids", 2}, {"world_tuning.war", 0.5}, {"world_tuning.history_years", 300}}}});
    data::reload();
    const Json realm = data::readJson(kContent + "/ai/realm.json");
    CHECK_EQ(realm["war"]["raid_gap_days"].get<int>(), 45);
    CHECK_EQ(realm["bandits"]["raid_every_days"][1].get<int>(), 15);
    CHECK_EQ(realm["politics"]["war_threshold"].get<double>(), 1.7);
    CHECK_EQ(data::readJson(kContent + "/history/world.json")["history"]["years"].get<int>(), 300);
}

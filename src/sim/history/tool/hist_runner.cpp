// lr_hist_runner - the world's back-story without the game (LR-238, HISTORY_GEN_v0.1).
//   lr_hist_runner [--data DIR] [--ai DIR] [--content DIR|none] [--seed N] [--years N] [--preset NAME] [--orders canonical|emergent] [--out DIR]
//   lr_hist_runner --selftest
//   [--setting ID] [--module ID=on|off ...] [--option MODULE.OPTION=VALUE ...] (LR-296: world modules)
// --data: the history data (content/history: world.json, history_rules.json, presets.json,
// cultures.json); --ai: where traits.json and knowledge.json come from (content/ai).
// --out writes snapshot.json, chronicle.json and report.json (stats, errors, warnings, digest).
// --selftest runs the seeds 1..5 twice each and the presets: the checks must pass and the
// digests repeat. Exit 1 when the world has errors (V1..V6) or the self-test fails.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "sim/data_fs.hpp"
#include "sim/world_modules.hpp"
#include "sim/history/histgen.hpp"

using namespace lr::sim::history;

namespace {

void line(const HistResult& r, const char* preset) {
    const OJ& last = r.stats.back();
    std::printf("seed %llu %-8s pop %3d settl %d dyn %2d events %5zu conflicts %zu starts %zu errors %zu warns %zu digest %s\n",
                static_cast<unsigned long long>(r.seed), preset, last.at("pop").get<int>(), last.at("settlements").get<int>(),
                last.at("dynasties_alive").get<int>(), r.events.size(), r.snapshot.at("conflicts").size(),
                r.snapshot.at("starts").size(), r.errors.size(), r.warnings.size(), r.digest.c_str());
    for (const auto& e : r.errors) std::printf("  E %s\n", e.c_str());
}

// LR-288: the history of a setting: its layered view of the files the history reads (the setting's
// layer over content/, sim/data_fs.hpp) written to a folder, which the run then reads as plain files.
// Returns that folder's content/ ("" when the setting is unknown).
std::string settingView(const std::string& content, const std::string& id) {
    namespace fs = std::filesystem;
    namespace data = lr::sim::data;
    data::mount(content);
    if (!data::setSetting(id)) return {};
    data::reload();
    const fs::path out = fs::temp_directory_path() / ("lr_hist_setting_" + id) / "content";
    std::error_code ec;
    fs::remove_all(out, ec);
    auto copy = [&](const std::string& rel) {
        const lr::sim::Json j = data::readJson(content + "/" + rel);
        fs::create_directories((out / rel).parent_path());
        std::ofstream((out / rel).string()) << j.dump(1);
    };
    for (const char* dir : {"history", "species/cultures", "culture/religions", "culture/government"})
        for (const auto& n : data::listFiles(content + "/" + dir)) copy(std::string(dir) + "/" + n);
    for (const char* f : {"culture/values.json", "culture/traditions.json", "ai/traits.json", "ai/knowledge.json", "ai/fate.json",
                          "culture/orders.json", "culture/doctrines.json"})   // LR-297: doctrines too
        if (data::exists(content + "/" + f)) copy(f);
    return out.generic_string();
}

} // namespace

int main(int argc, char** argv) {
    std::string root = LR_SIM_SOURCE_DIR;
    std::string data = root + "/content/history", ai = root + "/content/ai", content = root + "/content", preset, out, orders;
    long long seed = -1;
    std::string settingId;   // LR-291: the fate reads it (fate.json "settings")
    lr::sim::Json modulesCfg = lr::sim::Json::object();   // LR-296: the world modules (--module, --option)
    bool dataGiven = false, aiGiven = false;
    int years = -1;
    bool selftest = false;
    for (int i = 1; i < argc; ++i) {
        auto arg = [&](const char* name) { return std::strcmp(argv[i], name) == 0 && i + 1 < argc; };
        if (arg("--data")) data = argv[++i], dataGiven = true;
        else if (arg("--ai")) ai = argv[++i], aiGiven = true;
        else if (arg("--content")) content = argv[++i];
        else if (arg("--seed")) seed = std::stoll(argv[++i]);
        else if (arg("--years")) years = std::stoi(argv[++i]);
        else if (arg("--preset")) preset = argv[++i];
        else if (arg("--orders")) orders = argv[++i];   // LR-287: the start of orders
        else if (arg("--out")) out = argv[++i];
        else if (arg("--setting")) settingId = argv[++i];   // LR-288: the setting's history (its cultures, faiths, kits)
        else if ((arg("--module") || arg("--option")) && lr::sim::modules::cliArg(modulesCfg, argv[i], argv[i + 1])) ++i;   // LR-296
        else if (std::strcmp(argv[i], "--selftest") == 0) selftest = true;
        else {
            std::fprintf(stderr, "usage: lr_hist_runner [--data DIR] [--ai DIR] [--content DIR|none] [--seed N] [--years N] [--preset NAME] [--out DIR] [--setting ID] [--module ID=on|off] [--option M.O=V] [--selftest]\n");
            return 2;
        }
    }
    // LR-288/296: the history reads the content as the game would: the setting's layer and the world
    // modules over content/ (the default setting and modules unless asked otherwise)
    if (content != "none") {
        lr::sim::modules::configure(modulesCfg);
        const std::string view = settingView(content, settingId);
        if (view.empty()) {
            std::fprintf(stderr, "unknown setting %s\n", settingId.c_str());
            return 2;
        }
        content = view;
        if (!dataGiven) data = view + "/history";
        if (!aiGiven) ai = view + "/ai";
    }
    HistInput base = loadHistInput(data, ai + "/traits.json", ai + "/knowledge.json");
    // LR-245: the game's cultures, faiths and values drive the drift ("none": the bare history)
    if (content != "none") {
        loadGameCultures(base, content);
        loadFate(base, content);   // LR-289
    }
    if (!orders.empty()) base.world["history"]["orders"] = orders;   // LR-287
    if (!settingId.empty()) base.world["history"]["setting"] = settingId;
    OJ presets = OJ::object();
    if (std::ifstream f(data + "/presets.json"); f) presets = OJ::parse(f);
    auto withPreset = [&](const std::string& name) {
        HistInput in = base;
        if (!name.empty() && !applyPreset(in, presets, name)) {
            std::fprintf(stderr, "no preset %s\n", name.c_str());
            std::exit(2);
        }
        return in;
    };
    if (selftest) {
        bool ok = true;
        const std::vector<const char*> all{"", "hungry", "border", "peaceful"}, plain{""};
        for (int s = 1; s <= 5; ++s)
            for (const char* p : s == 1 ? all : plain) {
                const HistInput in = withPreset(p);
                const auto t0 = std::chrono::steady_clock::now();
                const HistResult a = generateHistory(in, std::uint64_t(s), 200);
                const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                const HistResult b = generateHistory(in, std::uint64_t(s), 200);
                line(a, *p ? p : "-");
                std::printf("  %.0f ms, det %s\n", ms, a.digest == b.digest ? "ok" : "FAIL");
                ok = ok && a.digest == b.digest && a.errors.empty();
            }
        std::printf("SELFTEST %s\n", ok ? "OK" : "FAIL");
        return ok ? 0 : 1;
    }
    const HistInput in = withPreset(preset);
    const HistResult r = generateHistory(in, seed >= 0 ? std::optional<std::uint64_t>(std::uint64_t(seed)) : std::nullopt,
                                         years >= 0 ? std::optional<int>(years) : std::nullopt);
    line(r, preset.empty() ? "-" : preset.c_str());
    for (const auto& w : r.warnings) std::printf("  W %s\n", w.c_str());
    {
        std::map<std::string, int> n;
        for (const auto& e : r.events) n[e.at("type").get<std::string>()]++;
        std::printf("  drift:");
        for (const char* t : {"tradition_formed", "tradition_adopted", "tradition_lost", "culture_born", "culture_assimilated",
                              "heresy", "heresy_preached", "faith_converted", "syncretism", "exile", "raid", "order_changed",
                              "faith_born"})
            std::printf(" %s=%d", t, n[t]);
        std::printf("\n");
    }
    if (!out.empty()) {
        std::filesystem::create_directories(out);
        std::ofstream(out + "/snapshot.json") << r.snapshot.dump(1) << "\n";
        std::ofstream(out + "/chronicle.json") << r.events.dump(0) << "\n";
        OJ rep = {{"seed", r.seed}, {"years", r.years}, {"digest", r.digest}, {"stats", r.stats}, {"errors", r.errors}, {"warnings", r.warnings}};
        std::ofstream(out + "/report.json") << rep.dump(0) << "\n";
        std::printf("-> %s\n", out.c_str());
    }
    return r.errors.empty() ? 0 : 1;
}

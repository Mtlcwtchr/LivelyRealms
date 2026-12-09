// lr_hist_runner - the world's back-story without the game (LR-238, HISTORY_GEN_v0.1).
//   lr_hist_runner [--data DIR] [--ai DIR] [--content DIR|none] [--seed N] [--years N] [--preset NAME] [--out DIR]
//   lr_hist_runner --selftest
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

} // namespace

int main(int argc, char** argv) {
    std::string root = LR_SIM_SOURCE_DIR;
    std::string data = root + "/content/history", ai = root + "/content/ai", content = root + "/content", preset, out;
    long long seed = -1;
    int years = -1;
    bool selftest = false;
    for (int i = 1; i < argc; ++i) {
        auto arg = [&](const char* name) { return std::strcmp(argv[i], name) == 0 && i + 1 < argc; };
        if (arg("--data")) data = argv[++i];
        else if (arg("--ai")) ai = argv[++i];
        else if (arg("--content")) content = argv[++i];
        else if (arg("--seed")) seed = std::stoll(argv[++i]);
        else if (arg("--years")) years = std::stoi(argv[++i]);
        else if (arg("--preset")) preset = argv[++i];
        else if (arg("--out")) out = argv[++i];
        else if (std::strcmp(argv[i], "--selftest") == 0) selftest = true;
        else {
            std::fprintf(stderr, "usage: lr_hist_runner [--data DIR] [--ai DIR] [--content DIR|none] [--seed N] [--years N] [--preset NAME] [--out DIR] [--selftest]\n");
            return 2;
        }
    }
    HistInput base = loadHistInput(data, ai + "/traits.json", ai + "/knowledge.json");
    // LR-245: the game's cultures, faiths and values drive the drift ("none": the bare history)
    if (content != "none") {
        loadGameCultures(base, content);
        loadFate(base, content);   // LR-289
    }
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
                              "heresy", "heresy_preached", "faith_converted", "syncretism", "exile", "raid"})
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

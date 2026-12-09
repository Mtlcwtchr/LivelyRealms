// LR-298: the prompts for the talk model's fine-tuning (tools/llm/README.md). Runs a world
// headless and, day by day, writes every line one person said to another as the model would be
// asked to voice it: {id, lang, messages: [system, user(context)], draft, act}. The targets
// (the voiced lines and intents) are added later by tools/llm/teacher_label.py.
//
//   lr_llm_dataset --days 56 --seeds 1,2,3 --lang ru --out llm_prompts.jsonl [--max-per-day 400]
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "client2d/llm2d.hpp"
#include "client2d/view2d.hpp"
#include "sim/ai.hpp"
#include "sim/data_fs.hpp"
#include "sim/dialogue_say.hpp"
#include "sim/loc.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;
namespace c2 = lr::client2d;

int main(int argc, char** argv) {
    const std::string root = std::filesystem::path(data::mountDefault(argc > 0 ? argv[0] : "", std::string(LR_SIM_SOURCE_DIR) + "/content"))
                                 .parent_path()
                                 .generic_string();
    int days = 28, maxPerDay = 400;
    std::vector<std::uint64_t> seeds = {7};
    std::string lang = "ru", out = "llm_prompts.jsonl";
    for (int i = 1; i < argc; ++i) {
        auto next = [&] { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (!std::strcmp(argv[i], "--days")) days = std::stoi(next());
        else if (!std::strcmp(argv[i], "--lang")) lang = next();
        else if (!std::strcmp(argv[i], "--out")) out = next();
        else if (!std::strcmp(argv[i], "--max-per-day")) maxPerDay = std::stoi(next());
        else if (!std::strcmp(argv[i], "--seeds")) {
            seeds.clear();
            std::stringstream ss(next());
            for (std::string s; std::getline(ss, s, ',');) seeds.push_back(std::stoull(s));
        } else {
            std::cerr << "unknown argument " << argv[i] << "\n";
            return 2;
        }
    }
    const Content content = Content::load(root + "/content/ai");
    const Loc loc = Loc::load(root + "/content/loc");
    const llm::Rules& R = llm::rules(content);
    c2::ViewText t;
    t.loc = &loc;
    t.lang = lang;
    std::ofstream f(out, std::ios::binary);
    long rows = 0;
    for (const std::uint64_t seed : seeds) {
        Json cfg = loadJsonFile(root + "/content/sim/test_world.json");
        cfg["village_plan"] = true;
        World w = makeTestWorld(content, cfg, seed);
        installAi(w);
        for (int d = 0; d < days; ++d) {
            const Tick from = w.now();
            for (Tick k = 0; k < kTicksPerDay; ++k) w.step();
            int today = 0;
            for (auto& [id, c] : w.characters()) {
                if (c.isAnimal()) continue;
                std::vector<c2::TalkLine> talk;   // this person's lines with one listener, oldest first
                EntityId with = kNone;
                for (const auto& e : c.ai.trace) {
                    if (e.tick < from || e.code != "say.line") continue;
                    const EntityId sp = e.params.value("speaker", kNone), li = e.params.value("listener", kNone);
                    const Character* L = w.character(li);
                    if (!L || L->isAnimal()) continue;
                    if (sp != id && li != id) continue;
                    const EntityId other = sp == id ? li : sp;
                    if (other != with) talk.clear(), with = other;
                    Utterance u;
                    std::string line;
                    if (e.params.contains("utt") && fromJson(e.params["utt"], u))
                        line = utteranceText(loc, lang, w, u, e.params.value("key", std::string()));
                    if (line.empty()) line = lineText(loc, lang, w, e.params);
                    if (line.empty()) continue;
                    if (sp == id && today < maxPerDay) {   // the speaker's own copy: one row per line
                        const Json ctx = c2::llmContext(w, t, R, c, *L, talk, line);
                        Json row = {{"id", std::to_string(seed) + ":" + std::to_string(e.tick) + ":" + std::to_string(sp) + ":" + std::to_string(li)},
                                    {"lang", lang}, {"draft", line}, {"key", e.params.value("key", std::string())}};
                        Json ms = Json::array();
                        for (const auto& m : c2::llmMessages(R, lang, ctx)) ms.push_back({{"role", m.role}, {"content", m.content}});
                        row["messages"] = ms;
                        f << row.dump() << "\n";
                        ++rows, ++today;
                    }
                    talk.push_back({sp, line});
                }
            }
        }
        std::cerr << "seed " << seed << ": " << rows << " rows so far\n";
    }
    std::cout << rows << " prompts -> " << out << "\n";
    return 0;
}

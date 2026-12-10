// lr_sim_runner - headless runs of the LivelyRealms life-sim core.
//   lr_sim_runner [--content DIR] [--world FILE] [--seed N] [--days N]
//                     [--save FILE] [--report FILE] [--trace FILE] [--validate]
//                     [--loc DIR] [--lang ru|en]
//                     [--balance N [--targets FILE] [--balance-out FILE.json] [--balance-md FILE.md]]
//                     [--start-day DOY360]
//                     [--speech FILE] [--fate PRESSURE=VALUE ...]
//                     [--scenario FILE|DIR [--scenario-only ID] [--scenario-verbose] [--scenario-out FILE.json]]
//   --scenario: LR-330, the roleplay scenarios (content/scenarios, sim/scenario.hpp): PASS/FAIL/XFAIL/XPASS per
//   scenario, exit 1 on a FAIL, an XPASS (a known failure that passes: take the mark off) or a broken scenario.
//   --speech: LR-291, what the people said day by day (key and journal line), as the game shows it;
//   --module ID=on|off, --option MODULE.OPTION=VALUE: LR-296, the world modules (content/modules);
//   --modules: print the modules of the setting with the choice and the independence check (exit 1 on errors)
//   --fate: LR-291, set a fate pressure (content/ai/fate.json) once the fate is laid out (repeatable)
//   --balance: LR-237, N seeds from --seed on, --days each, metrics of a healthy colony
//   (sim/balance.hpp) checked against content/ai/balance_targets.json; exit 2 if a bound fails.
//   --start-day: the world's start, day of the 360-day year (content's own default otherwise).
//                     [--dialogue-corpus N [--corpus-out FILE(.txt|.json)] [--corpus-report FILE.json]
//                      [--corpus-game]]
//   --dialogue-corpus: N lines through rules + LOC v0.2 by --seed, quality checks
//   (AL-54, sim/dialogue_corpus.hpp); exit 1 when the checks find errors.
//   --corpus-game renders the lines as the game does now (utteranceText) instead of
//   with every argument the content may use.
// Trace and report carry codes + params; with a loc table their "text" fields
// are assembled in --lang (doc/design/LOC_FORMAT.md).

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <vector>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <string>

#include "sim/dialogue_corpus.hpp"
#include "sim/data_fs.hpp"
#include "sim/world_modules.hpp"
#include "sim/dialogue_gen.hpp"
#include "sim/dialogue_rules.hpp"
#include "sim/ai.hpp"
#include "sim/loc.hpp"
#include "sim/loc_gen.hpp"
#include "sim/realm.hpp"
#include "sim/speech_feed.hpp"
#include "sim/caravan.hpp"
#include "sim/balance.hpp"
#include "sim/scenario.hpp"
#include "sim/worldgen.hpp"
#include "sim/ways.hpp"

using namespace lr::sim;

namespace {
// AL-93: one line of the village's food - stores, sacks, fields, gardens, the
// hungry and the dead by cause - every N days of a run.
void writeLedger(std::ostream& out, const World& w, bool header) {
    const char* items[] = {"grain", "seed_grain", "sheaf", "vegetables", "seed_veg", "meal", "bread",
                           "smoked_fish", "dried_meat", "meat", "fish", "cheese", "dried_berries", "hazelnuts", "roots"};
    const char* fieldKeys[] = {"strips", "tilled", "sown", "ripe"};
    if (header) {
        out << "day,year,doy,alive,children,hungry,starving,families,food_days_store,food_days_carried";
        for (const char* i : items) out << ",st_" << i;
        for (const char* t : {"field", "garden"})
            for (const char* k : fieldKeys) out << "," << t << "_" << k;
        out << ",dead,acts\n";
    }
    const Content& ct = w.content();
    const NeedDef* hn = ct.need("hunger");
    const double perDay = hn ? hn->decayPerDay : 0.55;
    int alive = 0, children = 0, hungry = 0, starving = 0;
    double carried = 0.0;
    std::map<std::string, int> dead;
    for (const auto& [id, c] : w.characters()) {
        if (c.isAnimal()) continue;
        if (!c.body.alive) { ++dead[c.body.causeOfDeath.empty() ? "?" : c.body.causeOfDeath]; continue; }
        ++alive;
        if (c.body.stage() == "child" || c.body.stage() == "infant") ++children;
        if (c.need("hunger") < 0.3) ++hungry;
        if (c.need("hunger") < 0.1) ++starving;
        for (const auto& [item, n] : c.inventory) {
            auto d = ct.items.find(item);
            if (d != ct.items.end()) carried += d->second.nutrition * n;
        }
    }
    std::map<std::string, long> st;
    double store = 0.0;
    int families = 0;
    for (const auto& [fid, f] : w.families()) {
        const WorldObject* h = w.object(f.storage);
        if (!h) continue;
        bool any = false;
        for (EntityId m : f.members)
            if (const Character* c = w.character(m); c && c->body.alive) any = true;
        if (any) ++families;
        for (const auto& [item, n] : h->stock) {
            st[item] += n;
            auto d = ct.items.find(item);
            if (d != ct.items.end()) store += d->second.nutrition * n;
        }
    }
    std::map<std::string, long> fk;
    for (const auto& [oid, o] : w.objects()) {
        if (o.type != "field" && o.type != "garden") continue;
        for (const char* k : fieldKeys) {
            auto it = o.stock.find(k);
            if (it != o.stock.end()) fk[o.type + "_" + k] += it->second;
        }
    }
    const int day = w.day();
    const int doy = (w.startDay() + day) % kDaysPerYear;
    const double eaters = std::max(1, alive) * perDay;
    out << day << "," << day / kDaysPerYear + 1 << "," << doy << "," << alive << "," << children << "," << hungry << ","
        << starving << "," << families << "," << store / eaters << "," << carried / eaters;
    for (const char* i : items) out << "," << st[i];
    for (const char* t : {"field", "garden"})
        for (const char* k : fieldKeys) out << "," << fk[std::string(t) + "_" + k];
    out << ",";
    bool first = true;
    for (const auto& [cause, n] : dead) out << (first ? "" : ";") << cause << ":" << n, first = false;
    // What was done with food since the last line (interactions that move grain,
    // seed and food), as id:count.
    static std::map<std::string, long> last;
    out << ",";
    first = true;
    for (const auto& [id, n] : interactionTally()) {
        const long d = n - last[id];
        if (d <= 0) continue;
        out << (first ? "" : ";") << id << ":" << d, first = false;
    }
    last = interactionTally();
    out << "\n";
    out.flush();
}

// LR-236: the step's budget (gdd/PLAYABLE_ROADMAP.md E4): a tick's own work (substep 0) and the other substeps,
// in ms; 0 = no check. The window draws while the step runs, so these keep the world's pace, not the frame's
struct StepBudget {
    double p99 = 0, max = 0, subMax = 0;
    bool any() const { return p99 > 0 || max > 0 || subMax > 0; }
};
double quantile(std::vector<double> v, double f) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, std::size_t(f * double(v.size())))];
}
// true when the steps kept to the budget; prints one BUDGET line per check
bool checkBudget(const World& w, const StepBudget& b) {
    const auto& st = w.prof.steps;
    bool ok = true;
    auto line = [&](const char* what, double got, double limit) {
        if (limit <= 0) return;
        const bool in = got <= limit;
        ok = ok && in;
        std::printf("BUDGET %-8s %8.3f ms (limit %.1f) %s\n", what, got, limit, in ? "ok" : "OVER");
    };
    line("p99", quantile(st, 0.99), b.p99);
    line("max", st.empty() ? 0.0 : *std::max_element(st.begin(), st.end()), b.max);
    const auto it = w.prof.sections.find("substep");
    line("sub_max", it == w.prof.sections.end() ? 0.0 : it->second.max, b.subMax);
    return ok;
}

// LR-208: the steps' times (all, the day's first tick, the others) and the sections by total
void printProfile(const World& w, double wallS) {
    const auto& st = w.prof.steps;
    if (st.empty()) return;
    auto stats = [](std::vector<double> v, const char* name) {
        if (v.empty()) return;
        std::sort(v.begin(), v.end());
        double sum = 0;
        for (double x : v) sum += x;
        auto q = [&](double f) { return v[std::min(v.size() - 1, std::size_t(f * double(v.size())))]; };
        std::printf("%-10s n %7zu  avg %7.3f  p50 %7.3f  p95 %7.3f  p99 %7.3f  max %8.3f ms\n", name, v.size(), sum / double(v.size()),
                    q(0.5), q(0.95), q(0.99), v.back());
    };
    std::vector<double> dayStart, other;
    for (std::size_t i = 0; i < st.size(); ++i) (i > 0 && i % kTicksPerDay == 0 ? dayStart : other).push_back(st[i]);
    std::printf("profile: %.1f s wall, %zu steps\n", wallS, st.size());
    stats(st, "steps");
    stats(dayStart, "day_start");
    stats(other, "other");
    std::vector<std::pair<std::string, StepProf::Section>> secs(w.prof.sections.begin(), w.prof.sections.end());
    std::sort(secs.begin(), secs.end(), [](const auto& a, const auto& b) { return a.second.total > b.second.total; });
    for (const auto& [name, s] : secs)
        std::printf("  %-16s total %9.1f ms  avg %7.3f  max %8.3f  calls %lld\n", name.c_str(), s.total, s.total / double(std::max(1LL, s.calls)),
                    s.max, s.calls);
}
} // namespace

int main(int argc, char** argv) {
    // LR-142: content/ beside the exe or the source tree, with mods/ over it (sim/data_fs.hpp)
    std::string root = std::filesystem::path(lr::sim::data::mountDefault(argc > 0 ? argv[0] : "",
                                                                         std::string(LR_SIM_SOURCE_DIR) + "/content"))
                           .parent_path()
                           .generic_string();
    std::string contentDir = root + "/content/ai";
    std::string worldFile = root + "/content/sim/test_world.json";
    std::string historic;   // "", on, off
    Json modulesCfg = Json::object();   // LR-296: the world modules' choice
    bool modulesSet = false, modulesList = false;
    std::string locDir = root + "/content/loc";
    std::string lang = "ru";
    std::string saveFile, reportFile, traceFile, chronicleFile, chronicleFilter, ledgerFile;
    std::string speechFile;                       // LR-291: what the people said, day by day
    std::vector<std::pair<std::string, double>> fateSeed;   // LR-291: fate pressures to set once the fate is laid out
    int ledgerEvery = 5;
    bool realmOnly = false;
    std::uint64_t seed = 0;
    int days = 3;
    bool validateOnly = false;
    bool profile = false;
    StepBudget budget;
    int corpusCount = 0;
    std::string corpusOut, corpusReport;
    bool corpusGame = false;
    int balanceRuns = 0;
    int startDay = -1;
    std::string scenarioPath, scenarioOnly, scenarioOut;   // LR-330
    bool scenarioVerbose = false;
    std::string targetsFile = root + "/content/ai/balance_targets.json", balanceOut, balanceMd;
    for (int i = 1; i < argc; ++i) {
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) {
                std::cerr << "missing value for " << argv[i] << "\n";
                std::exit(2);
            }
            return argv[++i];
        };
        if (!std::strcmp(argv[i], "--content")) contentDir = next();
        else if (!std::strcmp(argv[i], "--world")) worldFile = next();
        else if (!std::strcmp(argv[i], "--setting")) {   // LR-288: the world's setting (content/settings/<id>)
            const std::string id = next();
            if (!lr::sim::data::setSetting(id)) {
                std::cerr << "unknown setting " << id << "\n";
                return 2;
            }
            lr::sim::data::reload();
        }
        else if (!std::strcmp(argv[i], "--module") || !std::strcmp(argv[i], "--option")) {   // LR-296
            const std::string flag = argv[i], val = next();
            if (!lr::sim::modules::cliArg(modulesCfg, flag, val)) {
                std::cerr << "bad " << flag << " " << val << "\n";
                return 2;
            }
            modulesSet = true;
        }
        else if (!std::strcmp(argv[i], "--modules")) modulesList = true;
        else if (!std::strcmp(argv[i], "--seed")) seed = std::stoull(next());
        else if (!std::strcmp(argv[i], "--days")) days = std::stoi(next());
        else if (!std::strcmp(argv[i], "--save")) saveFile = next();
        else if (!std::strcmp(argv[i], "--report")) reportFile = next();
        else if (!std::strcmp(argv[i], "--trace")) traceFile = next();
        else if (!std::strcmp(argv[i], "--realm-only")) realmOnly = true;          // AL-85: the region's history alone (the village fed, no minds)
        else if (!std::strcmp(argv[i], "--chronicle")) chronicleFile = next();       // AL-85: the chronicle as text
        else if (!std::strcmp(argv[i], "--chronicle-only")) chronicleFilter = next(); // a code prefix, e.g. chronicle.realm.
        else if (!std::strcmp(argv[i], "--speech")) speechFile = next();            // LR-291
        else if (!std::strcmp(argv[i], "--historic")) historic = next();            // LR-291: on|off, the start out of the back-story (LR-287)
        else if (!std::strcmp(argv[i], "--fate")) {                                 // LR-291: --fate veil=1.5
            const std::string kv = next();
            const auto eq = kv.find('=');
            if (eq != std::string::npos) fateSeed.push_back({kv.substr(0, eq), std::stod(kv.substr(eq + 1))});
        }
        else if (!std::strcmp(argv[i], "--validate")) validateOnly = true;
        else if (!std::strcmp(argv[i], "--profile")) profile = true;                 // LR-208: where the steps' time goes
        else if (!std::strcmp(argv[i], "--budget-p99")) budget.p99 = std::stod(next()), profile = true;      // LR-236: exit 3 when over
        else if (!std::strcmp(argv[i], "--budget-max")) budget.max = std::stod(next()), profile = true;
        else if (!std::strcmp(argv[i], "--budget-sub-max")) budget.subMax = std::stod(next()), profile = true;
        else if (!std::strcmp(argv[i], "--ledger")) ledgerFile = next();            // AL-93: the village's food, day by day (csv)
        else if (!std::strcmp(argv[i], "--ledger-every")) ledgerEvery = std::stoi(next());
        else if (!std::strcmp(argv[i], "--loc")) locDir = next();
        else if (!std::strcmp(argv[i], "--lang")) lang = next();
        else if (!std::strcmp(argv[i], "--dialogue-corpus")) corpusCount = std::stoi(next());
        else if (!std::strcmp(argv[i], "--corpus-out")) corpusOut = next();
        else if (!std::strcmp(argv[i], "--corpus-report")) corpusReport = next();
        else if (!std::strcmp(argv[i], "--corpus-game")) corpusGame = true;
        else if (!std::strcmp(argv[i], "--balance")) balanceRuns = std::stoi(next());   // LR-237
        else if (!std::strcmp(argv[i], "--targets")) targetsFile = next();
        else if (!std::strcmp(argv[i], "--balance-out")) balanceOut = next();
        else if (!std::strcmp(argv[i], "--balance-md")) balanceMd = next();
        else if (!std::strcmp(argv[i], "--start-day")) startDay = std::stoi(next());
        else if (!std::strcmp(argv[i], "--scenario")) scenarioPath = next();          // LR-330
        else if (!std::strcmp(argv[i], "--scenario-only")) scenarioOnly = next();
        else if (!std::strcmp(argv[i], "--scenario-out")) scenarioOut = next();
        else if (!std::strcmp(argv[i], "--scenario-verbose")) scenarioVerbose = true;
        else {
            std::cerr << "unknown argument " << argv[i] << "\n";
            return 2;
        }
    }
    if (modulesSet) {   // LR-296: the choice over the setting's modules, then everything reads fresh
        lr::sim::modules::configure(modulesCfg);
        lr::sim::data::reload();
    }
    if (modulesList) {
        std::cout << lr::sim::modules::describe().dump(1) << "\n";
        const auto errs = lr::sim::modules::lint();
        for (const auto& e : errs) std::cerr << "error: " << e << "\n";
        std::cerr << "modules: " << errs.size() << " error(s)\n";
        return errs.empty() ? 0 : 1;
    }
    try {
        const Content content = Content::load(contentDir);
        for (const auto& w : content.warnings) std::cerr << "warning: " << w << "\n";
        const Loc loc = Loc::load(locDir);
        const ValidationReport lv = validateLoc(content, loc);
        for (const auto& w : lv.warnings) std::cerr << "warning: " << w << "\n";
        for (const auto& e : lv.errors) std::cerr << "error: " << e << "\n";
        if (!lv.ok()) return 1;
        const ValidationReport dv = validateDialogueGen(dialogueGenData(content), &content, &loc);
        for (const auto& w : dv.warnings) std::cerr << "warning: " << w << "\n";
        for (const auto& e : dv.errors) std::cerr << "error: " << e << "\n";
        if (!dv.ok()) return 1;
        const ValidationReport rv = validateDialogueRules(dialogueGenData(content), &content);
        for (const auto& w : rv.warnings) std::cerr << "warning: " << w << "\n";
        for (const auto& e : rv.errors) std::cerr << "error: " << e << "\n";
        if (!rv.ok()) return 1;
        {   // LOC v0.2 (AL-47): a frame per predicate, frame roles known to the predicate
            std::vector<std::string> preds;
            std::map<std::string, std::vector<std::string>> roles;
            for (const auto& [id, pd] : dialogueGenData(content).predicates) {
                preds.push_back(id);
                for (const auto& [rn, kinds] : pd.roles) roles[id].push_back(rn);
            }
            const ValidationReport fv = validateLocGen(loc, preds, roles);
            const std::set<std::string> said(lv.warnings.begin(), lv.warnings.end()); // validateLoc ran the structure part
            for (const auto& w : fv.warnings)
                if (!said.count(w)) std::cerr << "warning: " << w << "\n";
            for (const auto& e : fv.errors) std::cerr << "error: " << e << "\n";
            if (!fv.ok()) return 1;
        }
        if (!loc.hasLanguage(lang))
            std::cerr << "warning: no loc table for '" << lang << "', using " << loc.fallback() << "\n";
        if (corpusCount > 0) { // AL-54: the corpus of lines and its quality checks
            CorpusOptions co;
            co.count = corpusCount;
            co.seed = seed ? seed : 1;
            co.lang = loc.hasLanguage(lang) ? lang : loc.fallback();
            co.game = corpusGame;
            const std::vector<CorpusLine> lines = generateDialogueCorpus(content, loc, co);
            const CorpusReport rep = checkDialogueCorpus(lines, content, loc, co.lang, co.run);
            if (!corpusOut.empty()) {
                const bool json = corpusOut.size() > 5 && corpusOut.compare(corpusOut.size() - 5, 5, ".json") == 0;
                std::ofstream(corpusOut, std::ios::binary) << (json ? corpusJson(lines).dump(1) : corpusText(lines));
            }
            if (!corpusReport.empty()) std::ofstream(corpusReport, std::ios::binary) << toJson(rep).dump(1);
            std::cout << reportText(rep);
            return rep.errors() ? 1 : 0;
        }
        if (validateOnly) {
            std::cout << "content ok: " << content.goals.size() << " goals, " << content.tasks.size() << " tasks, "
                      << content.interactions.size() << " interactions, " << content.dialogue.size()
                      << " dialogue templates; loc ok: " << requiredLocKeys(content).size() << " keys, base "
                      << loc.base() << "\n";
            if (content.expansion.loaded)
                std::cout << "expansion: +" << content.expansion.added << " entries, " << content.expansion.kept.size()
                          << " ids kept from the base, " << content.knowledge.size() << " skills, "
                          << content.traits.size() << " traits, " << content.expansion.interests.size()
                          << " interests, " << content.expansion.attributes.size() << " attributes, "
                          << content.expansion.temperaments.size() << " temperaments\n";
            return 0;
        }
        if (!scenarioPath.empty()) {   // LR-330: the roleplay scenarios
            const std::vector<Json> list = loadScenarios(scenarioPath, scenarioOnly);
            if (list.empty()) {
                std::cerr << "no scenarios in " << scenarioPath << "\n";
                return 1;
            }
            ScenarioOptions so;
            so.sourceDir = root;
            so.verbose = scenarioVerbose;
            std::map<std::string, int> count;
            Json out = Json::array();
            for (const Json& sc : list) {
                const ScenarioResult r = runScenario(content, sc, so);
                ++count[r.status];
                std::string tag = r.status;
                std::transform(tag.begin(), tag.end(), tag.begin(), [](unsigned char ch) { return char(std::toupper(ch)); });
                std::cout << tag << "  " << r.id << " (" << r.file << ", " << r.ticks << " ticks, " << int(r.seconds * 1000) << " ms)";
                if (!r.jira.empty()) std::cout << " [" << r.jira << "]";
                std::cout << "\n";
                if (!r.why.empty() && r.status != "pass") std::cout << "      " << r.why << "\n";
                if (r.status == "xpass") std::cout << "      passes now: take known_failure off the scenario\n";
                for (const auto& l : r.log) std::cout << "      . " << l << "\n";
                out.push_back({{"id", r.id}, {"file", r.file}, {"status", r.status}, {"why", r.why}, {"jira", r.jira},
                               {"ticks", r.ticks}, {"ms", int(r.seconds * 1000)}});
            }
            std::cout << "scenarios: " << list.size() << ", pass " << count["pass"] << ", xfail " << count["xfail"]
                      << ", fail " << count["fail"] << ", xpass " << count["xpass"] << ", error " << count["error"] << "\n";
            if (!scenarioOut.empty()) std::ofstream(scenarioOut) << out.dump(1);
            return count["fail"] + count["xpass"] + count["error"] ? 1 : 0;
        }
        Json worldCfg = loadJsonFile(worldFile);
        lr::sim::data::mergeJson(worldCfg, lr::sim::modules::worldCfg());   // LR-296: the modules' world options
        if (startDay >= 0) worldCfg["start_day"] = startDay;
        if (balanceRuns > 0) {
            // LR-237: the balance harness, one world per seed
            std::vector<BalanceRun> runs;
            for (int k = 0; k < balanceRuns; ++k) {
                const std::uint64_t s = seed + static_cast<std::uint64_t>(k);
                World bw = makeTestWorld(content, worldCfg, s);
                installAi(bw);
                BalanceProbe probe;
                probe.begin(bw);
                for (int d = 0; d < days; ++d) {
                    const auto t0 = std::chrono::steady_clock::now();
                    bw.run(kTicksPerDay);
                    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                    probe.day(bw, ms / double(kTicksPerDay));
                }
                runs.push_back(probe.finish(bw));
                std::cerr << "seed " << s << " done (" << k + 1 << "/" << balanceRuns << ")\n";
            }
            const std::vector<BalanceCheck> checks = checkBalance(runs, loadJsonFile(targetsFile));
            const std::string md = balanceMarkdown(runs, checks);
            std::cout << md;
            const Json j = balanceJson(runs, checks);
            if (!balanceOut.empty()) std::ofstream(balanceOut) << j.dump(1);
            if (!balanceMd.empty()) std::ofstream(balanceMd, std::ios::binary) << md;
            return j.value("ok", false) ? 0 : 2;
        }
        if (!historic.empty()) worldCfg["historic_orders"] = historic == "on";
        World world = makeTestWorld(content, worldCfg, seed);
        if (!historic.empty()) {
            const HistoryStart hs = applyHistoryStart(world, worldCfg);
            std::cerr << "history: " << hs.mode << " " << hs.years << "y " << (hs.error.empty() ? "ok" : hs.error) << "\n";
            if (const Json* ws = static_cast<const World&>(world).moduleState("ways")) std::cerr << "ways: " << ws->dump() << "\n";
        }
        if (realmOnly) {
            installRealm(world);
            installCaravans(world); // LR-154
            for (int d = 0; d < days; ++d) {
                for (auto& [id, c] : world.characters())
                    if (!c.isAnimal() && c.body.alive) c.needs["hunger"] = 1.0, c.needs["thirst"] = 1.0;
                world.run(kTicksPerDay);
                realmDaily(world);
            }
        } else if (!ledgerFile.empty()) {
            installAi(world);
            std::ofstream led(ledgerFile);
            for (int d = 0; d < days; ++d) {
                world.run(kTicksPerDay);
                if (d % std::max(1, ledgerEvery) == 0 || d + 1 == days) writeLedger(led, world, d == 0);
            }
        } else if (!speechFile.empty() || !fateSeed.empty()) {
            // LR-291: day by day - the people's lines (SpeechFeed, as the game shows them) and the
            // fate pressures set once the realm has laid the fate out
            installAi(world);
            std::ofstream sp(speechFile.empty() ? std::string("/dev/null") : speechFile);
            SpeechFeed feed;
            feed.poll(world, loc, lang);
            bool seeded = fateSeed.empty();
            for (int d = 0; d < days; ++d) {
                world.run(kTicksPerDay);
                if (!seeded && world.moduleState("fate").is_object() && world.moduleState("fate").value("inited", false)) {
                    for (const auto& [k, v] : fateSeed) world.moduleState("fate")["world"][k] = v;
                    seeded = true;
                }
                if (!speechFile.empty())
                    for (const auto& e : feed.poll(world, loc, lang)) {
                        const int day = static_cast<int>(e.tick / kTicksPerDay);
                        sp << "y" << (day / kDaysPerYear + 1) << " d" << (day % kDaysPerYear + 1) << "\t" << e.key << "\t"
                           << e.full << "\n";
                    }
            }
        } else {
            installAi(world);
            world.prof.on = profile;
            const auto t0 = std::chrono::steady_clock::now();
            world.run(static_cast<Tick>(days) * kTicksPerDay);
            if (profile) printProfile(world, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
            if (budget.any() && !checkBudget(world, budget)) return 3;
        }
        Json report = aiReport(world);
        localizeReport(report, loc, lang, world);
        std::cout << "alive " << report["alive"] << "/" << report["population"] << "\n"
                  << "why_hunger: " << report["summary"]["why_hunger"].dump() << "\n"
                  << "why_idle: " << report["summary"]["why_idle"].dump() << "\n"
                  << "plan_failures: " << report["summary"]["plan_failures"].dump() << "\n";
        if (!reportFile.empty()) std::ofstream(reportFile) << report.dump(1);
        if (!chronicleFile.empty()) {
            std::ofstream out(chronicleFile);
            for (const auto& e : world.chronicleLog()) {
                if (!chronicleFilter.empty() && e.code.rfind(chronicleFilter, 0) != 0) continue;
                const int d = static_cast<int>(e.tick / kTicksPerDay);
                out << "y" << (d / kDaysPerYear + 1) << " d" << (d % kDaysPerYear + 1) << "\t"
                    << loc.text(lang, e.code, locArgs(loc, lang, world, e.params)) << "\n";
            }
        }
        if (!traceFile.empty()) {
            Json t = Json::object();
            for (const auto& [id, c] : world.characters()) {
                Json lines = Json::array();
                for (const auto& e : c.ai.trace)
                    lines.push_back({{"tick", e.tick}, {"layer", std::string(1, e.layer)}, {"code", e.code},
                                     {"params", e.params}, {"text", traceText(loc, lang, world, c, e)}});
                t[std::to_string(id) + " " + c.name] = lines;
            }
            std::ofstream(traceFile) << t.dump(1);
        }
        std::cout << "seed " << world.seed() << ", day " << world.day() << ", " << world.characters().size()
                  << " characters, hash " << std::hex << world.stateHash() << std::dec << "\n";
        if (!saveFile.empty()) {
            std::ofstream(saveFile) << world.toJson().dump(1);
            std::cout << "saved " << saveFile << "\n";
        }
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
    return 0;
}

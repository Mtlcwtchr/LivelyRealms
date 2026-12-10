#pragma once
// LR-330: roleplay scenarios (content/scenarios/*.json). A scenario is a role the
// player takes on (a back-story or a person of the village), a few setup moves,
// then the player's moves as commands and what the world must answer as checks:
// a case opened, a rumor spread, a coin earned. They run headless in
// lr_sim_runner --scenario and in ctest (lr_scenarios, fast layer), so the
// roleplays of gdd "Свобода игрока" stay regression tests.
//
// A scenario that fails today is not deleted: it carries
//   "known_failure": {"jira": "LR-xxx", "why": "..."}
// and then its failure is expected (XFAIL). When it starts to pass (XPASS) the
// run fails too, so the mark is taken off in the same change that fixed it.
// The format: content/scenarios/README.md.

#include <string>
#include <vector>

#include "sim/content.hpp"
#include "sim/world.hpp"

namespace lr::sim {

struct ScenarioResult {
    std::string id;
    std::string file;
    std::string status;   // pass | fail | xfail | xpass | error
    std::string why;      // the first failed step or check, as text
    std::string jira;     // known_failure.jira
    std::vector<std::string> log;   // what each step did / each check read (verbose)
    double seconds = 0.0;
    Tick ticks = 0;       // game ticks the scenario ran
    bool ok() const { return status == "pass" || status == "xfail"; }
};

struct ScenarioOptions {
    std::string sourceDir;   // the repository root: world files are relative to it
    bool verbose = false;
};

// Runs one scenario on its own fresh world (content shared, read-only).
ScenarioResult runScenario(const Content& content, const Json& scenario, const ScenarioOptions& opt);

// The scenarios of a file or of every *.json in a directory (sorted by name);
// `only` (when not empty) keeps the scenario with that id.
std::vector<Json> loadScenarios(const std::string& path, const std::string& only = {});

} // namespace lr::sim

// LR-330: the roleplay scenario harness itself (sim/scenario.hpp): a check that does not hold fails, a known
// failure is expected (XFAIL) and an unexpected pass of it is reported (XPASS), a broken scenario is an error.
// The scenarios of content/scenarios run in ctest lr_scenarios.

#include "framework.hpp"
#include "sim/scenario.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;

namespace {

const Content& scContent() {
    static const Content c = Content::load(std::string(LR_SIM_SOURCE_DIR) + "/content/ai");
    return c;
}

ScenarioResult runIt(const char* text) {
    ScenarioOptions o;
    o.sourceDir = LR_SIM_SOURCE_DIR;
    return runScenario(scContent(), Json::parse(text), o);
}

} // namespace

TEST(lr_scenario_harness_pass_fail_xfail) {
    // giving bread to oneself: the count rises against the baseline, the command result is checked
    const char* pass = R"({"id": "p", "start": {"take": {"pick": "adult"}},
        "steps": [{"give": {"items": {"bread": 2}}}, {"expect": [{"inv": "bread", "delta>=": 2}]},
                  {"do": "set_need", "args": {"need": "hunger", "value": 0.5}, "result": "ok"},
                  {"expect": [{"need": "hunger", "==": 0.5}, {"cmd": "set_need"}]}]})";
    ScenarioResult r = runIt(pass);
    CHECK_EQ(r.status, std::string("pass"));
    // a check that does not hold: fail, with the step named
    const char* fail = R"({"id": "f", "start": {"take": {"pick": "adult"}},
        "steps": [{"expect": [{"inv": "moonstone", ">=": 1}]}]})";
    r = runIt(fail);
    CHECK_EQ(r.status, std::string("fail"));
    CHECK(r.why.find("step 1") != std::string::npos);
    // the same as a known failure: expected
    const char* xfail = R"({"id": "x", "start": {"take": {"pick": "adult"}},
        "steps": [{"expect": [{"inv": "moonstone", ">=": 1}]}], "known_failure": {"jira": "LR-1"}})";
    r = runIt(xfail);
    CHECK_EQ(r.status, std::string("xfail"));
    CHECK(r.ok());
    CHECK_EQ(r.jira, std::string("LR-1"));
    // a known failure that passes: reported, not ok
    const char* xpass = R"({"id": "y", "start": {"take": {"pick": "adult"}},
        "steps": [{"run_ticks": 1}], "known_failure": {"jira": "LR-1"}})";
    r = runIt(xpass);
    CHECK_EQ(r.status, std::string("xpass"));
    CHECK(!r.ok());
    // a wrong command result fails the step; an unknown step or name is a broken scenario
    r = runIt(R"({"id": "c", "start": {"take": {"pick": "adult"}},
        "steps": [{"do": "no_such_command", "result": "ok"}]})");
    CHECK_EQ(r.status, std::string("fail"));
    r = runIt(R"({"id": "e", "start": {"take": {"pick": "adult"}}, "bind": {"a": {"pick": "adult", "not": ["$nobody"]}},
        "steps": [{"run_ticks": 1}]})");
    CHECK_EQ(r.status, std::string("error"));
}

TEST(lr_scenario_harness_until_waits_for_the_world) {
    // until runs the world tick by tick and stops once the checks hold; it fails past its hours
    const char* text = R"({"id": "u", "start": {"take": {"pick": "adult"}},
        "steps": [{"until": [{"json": "/body/ageDays", "rise": true}], "within_hours": 30, "every": 6}]})";
    ScenarioResult r = runIt(text);
    CHECK_EQ(r.status, std::string("pass"));
    CHECK(r.ticks <= 30 * 6 + 6);
    r = runIt(R"({"id": "u2", "start": {"take": {"pick": "adult"}},
        "steps": [{"until": [{"inv": "moonstone"}], "within_hours": 1}]})");
    CHECK_EQ(r.status, std::string("fail"));
    CHECK(r.why.find("not within") != std::string::npos);
}

TEST(lr_scenario_files_parse) {
    // every file of content/scenarios has an id, a start and steps; known failures name a task
    const auto list = loadScenarios(std::string(LR_SIM_SOURCE_DIR) + "/content/scenarios");
    CHECK(list.size() >= 11);
    for (const Json& s : list) {
        CHECK(!s.value("id", std::string()).empty());
        CHECK(s.contains("start") && s.contains("steps"));
        if (s.contains("known_failure")) CHECK(s["known_failure"].value("jira", std::string()).rfind("LR-", 0) == 0);
    }
}

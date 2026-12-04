// Bindings (content/ai/bindings.json, sim/bindings.hpp): the ids code names by role are
// data, checked at load; and the code does not grow new id literals for them.

#include <filesystem>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <utility>

#include "framework.hpp"
#include "sim/bindings.hpp"
#include "sim/content.hpp"

using namespace lr::sim;
namespace fs = std::filesystem;

namespace {

const Content& realContent() {
    static const Content c = Content::load(std::string(LR_SIM_SOURCE_DIR) + "/content/ai");
    return c;
}

bool mentions(const ValidationReport& r, const std::string& what) {
    for (const auto& e : r.errors)
        if (e.find(what) != std::string::npos) return true;
    return false;
}

} // namespace

TEST(lr_sim_bindings_load_from_content) {
    const Bindings& b = realContent().bindings;
    CHECK(b.errors.empty());
    CHECK(b.currency == "coin");
    CHECK(b.hunger == "hunger");
    CHECK(b.grieving == "grieving");
    CHECK(b.undead == "undead");
    CHECK(!b.startKit.adult.empty());
    CHECK(b.startKit.byKnowledge.count("hunting") == 1);
    ValidationReport r;
    validateBindings(realContent(), r);
    CHECK(r.errors.empty());
}

TEST(lr_sim_bindings_override_and_reject) {
    using Json = nlohmann::json;
    const Bindings b = parseBindings(Json::parse(R"({
        "item": {"currency": "grain"},
        "moodlet": {"no_such_role": "x"},
        "need": {"hunger": 3},
        "start_kit": {"adult": ["spear"], "pockets": []}
    })"));
    CHECK(b.currency == "grain");
    CHECK(b.startKit.adult.size() == 1 && b.startKit.adult[0] == "spear");
    CHECK(b.hunger == "hunger"); // a bad value keeps the default and is reported
    CHECK(b.errors.size() == 3);

    Content c = realContent();
    c.bindings = Bindings();
    c.bindings.fromFile = true;
    c.bindings.currency = "cowrie_shell";
    c.bindings.grieving = "no_such_moodlet";
    c.bindings.foodTag = "no_such_tag";
    c.bindings.startKit.byKnowledge["no_such_knowledge"] = {"spear"};
    ValidationReport r;
    validateBindings(c, r);
    CHECK(mentions(r, "item.currency -> unknown item 'cowrie_shell'"));
    CHECK(mentions(r, "moodlet.grieving -> unknown moodlet 'no_such_moodlet'"));
    CHECK(mentions(r, "tag.food -> unknown tag 'no_such_tag'"));
    CHECK(mentions(r, "unknown knowledge 'no_such_knowledge'"));
}

// The lint: a bound id written as a string literal in src/sim is the code naming
// content again. The pairs below are known and judged fine (JSON keys, save fields,
// language keywords like the body key "pregnant", defaults a data file overrides,
// tools); anything new fails here - read the role from content().bindings instead.
TEST(lr_sim_bindings_no_new_id_literals) {
    static const std::set<std::pair<std::string, std::string>> known = {
        {"ai_eval.cpp", "pregnant"},       // body:pregnant, a condition key
        {"ai_htn.cpp", "rejected"},        // a log field
        {"ai_report.cpp", "hunger"},       // a report field
        {"bestiary.cpp", "undead"},        // a creature file key
        {"caravan.cpp", "food"},           // a caravans.json key
        {"combat/tool/combat_tables.cpp", "spear"}, // a balance tool's weapon list
        {"content.hpp", "grain"},          // CropDef default, crops override it
        {"content.hpp", "hunger"},         // CareDef default, care.json in_hand overrides it
        {"craft/craft.cpp", "food"},       // craft item tag set
        {"farming.cpp", "grain"},          // a crop default
        {"magic.cpp", "thirst"},           // a spell body key
        {"magic.cpp", "undead"},           // magic state and config keys
        {"magic.hpp", "undead"},           // MagicRules default, magic_config.json overrides it
        {"magic_society.cpp", "undead"},   // config key, cause of death
        {"realm.cpp", "dried_meat"},       // a figure's kit (TODO: realm.json)
        {"realm.cpp", "hunger"},           // cause of death
        {"realm.cpp", "spear"},            // a figure's kit (TODO: realm.json)
        {"runner/main.cpp", "dried_berries"}, {"runner/main.cpp", "dried_meat"},
        {"runner/main.cpp", "grain"}, {"runner/main.cpp", "smoked_fish"}, // a tool's report columns
        {"trade.cpp", "coin"},             // a refusal reason
        {"validate.cpp", "pregnant"},      // body:pregnant, a condition key
        {"village_life.hpp", "firewood"}, {"village_life.hpp", "grain"}, // defaults, village_life.json overrides
        {"world.cpp", "food"},             // a save field
        {"world_fields.cpp", "firewood"},  // a default, world_fields data overrides
        {"wounds.hpp", "hunger"},          // a default, wounds data overrides
    };
    std::set<std::string> ids;
    for (const auto& [role, id] : boundIds(realContent().bindings)) ids.insert(id);
    const fs::path root = fs::path(LR_SIM_SOURCE_DIR) / "src" / "sim";
    const std::regex lit("\"([a-z_]+)\"");
    std::set<std::string> found;
    for (const auto& e : fs::recursive_directory_iterator(root)) {
        const std::string ext = e.path().extension().string();
        if (ext != ".cpp" && ext != ".hpp") continue;
        const std::string rel = fs::relative(e.path(), root).generic_string();
        if (rel.rfind("bindings.", 0) == 0) continue;
        std::ifstream in(e.path());
        std::string line;
        int n = 0;
        while (std::getline(in, line)) {
            ++n;
            const auto cut = line.find("//");
            if (cut != std::string::npos) line.erase(cut);
            for (std::sregex_iterator m(line.begin(), line.end(), lit), end; m != end; ++m) {
                const std::string id = (*m)[1];
                if (!ids.count(id) || known.count({rel, id})) continue;
                found.insert(rel + ":" + std::to_string(n) + " \"" + id + "\"");
            }
        }
    }
    for (const auto& f : found) testing::fail(__FILE__, __LINE__, "bound id literal " + f);
    CHECK(found.empty());
}

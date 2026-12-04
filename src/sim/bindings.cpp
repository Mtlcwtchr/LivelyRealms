#include "sim/bindings.hpp"

#include <algorithm>

#include "sim/content.hpp"

namespace lr::sim {

namespace {

using Json = nlohmann::json;

enum class Kind { Item, Need, Tag, Moodlet, Trait };

struct Role {
    const char* kind;
    const char* name;
    Kind k;
    std::string Bindings::*field;
};

const std::vector<Role>& roles() {
    static const std::vector<Role> r = {
        {"item", "currency", Kind::Item, &Bindings::currency},
        {"item", "staple_grain", Kind::Item, &Bindings::stapleGrain},
        {"item", "firewood", Kind::Item, &Bindings::firewood},
        {"item", "provision_fish", Kind::Item, &Bindings::provisionFish},
        {"item", "provision_meat", Kind::Item, &Bindings::provisionMeat},
        {"item", "provision_berries", Kind::Item, &Bindings::provisionBerries},
        {"need", "hunger", Kind::Need, &Bindings::hunger},
        {"need", "thirst", Kind::Need, &Bindings::thirst},
        {"tag", "food", Kind::Tag, &Bindings::foodTag},
        {"tag", "drink", Kind::Tag, &Bindings::drinkTag},
        {"moodlet", "pregnant", Kind::Moodlet, &Bindings::pregnant},
        {"moodlet", "in_love", Kind::Moodlet, &Bindings::inLove},
        {"moodlet", "new_parent", Kind::Moodlet, &Bindings::newParent},
        {"moodlet", "grieving", Kind::Moodlet, &Bindings::grieving},
        {"moodlet", "alarmed", Kind::Moodlet, &Bindings::alarmed},
        {"moodlet", "rejected", Kind::Moodlet, &Bindings::rejected},
        {"trait", "undead", Kind::Trait, &Bindings::undead},
    };
    return r;
}

std::vector<std::string> strings(const Json& a, const std::string& at, std::vector<std::string>& err) {
    std::vector<std::string> out;
    if (!a.is_array()) {
        err.push_back(at + ": expected a list of ids");
        return out;
    }
    for (const auto& v : a) {
        if (v.is_string()) out.push_back(v.get<std::string>());
        else err.push_back(at + ": expected an id string");
    }
    return out;
}

bool hasNeed(const Content& c, const std::string& id) {
    return c.need(id) != nullptr || c.derivedNeed(id) != nullptr;
}

bool hasTag(const Content& c, const std::string& tag) {
    for (const auto& [id, it] : c.items)
        if (std::find(it.tags.begin(), it.tags.end(), tag) != it.tags.end()) return true;
    return false;
}

} // namespace

Bindings parseBindings(const Json& j) {
    Bindings b;
    if (!j.is_object() || j.empty()) return b;
    b.fromFile = true;
    for (const auto& [kind, group] : j.items()) {
        if (kind.empty() || kind[0] == '_') continue;
        if (kind == "drink_relief") {
            if (group.is_number()) b.drinkRelief = group.get<double>();
            else b.errors.push_back("drink_relief: expected a number");
            continue;
        }
        if (kind == "start_kit") {
            if (!group.is_object()) {
                b.errors.push_back("start_kit: expected an object");
                continue;
            }
            for (const auto& [k, v] : group.items()) {
                if (k.empty() || k[0] == '_') continue;
                if (k == "adult") b.startKit.adult = strings(v, "start_kit.adult", b.errors);
                else if (k == "household") b.startKit.household = strings(v, "start_kit.household", b.errors);
                else if (k == "by_knowledge" && v.is_object()) {
                    b.startKit.byKnowledge.clear();
                    for (const auto& [kn, items] : v.items())
                        b.startKit.byKnowledge[kn] = strings(items, "start_kit.by_knowledge." + kn, b.errors);
                } else b.errors.push_back("start_kit: unknown key '" + k + "'");
            }
            continue;
        }
        if (!group.is_object()) {
            b.errors.push_back(kind + ": expected an object of role -> id");
            continue;
        }
        for (const auto& [name, id] : group.items()) {
            if (name.empty() || name[0] == '_') continue;
            const Role* role = nullptr;
            for (const auto& r : roles())
                if (kind == r.kind && name == r.name) role = &r;
            if (!role) {
                b.errors.push_back("unknown role '" + kind + "." + name + "'");
                continue;
            }
            if (!id.is_string() || id.get<std::string>().empty()) {
                b.errors.push_back(kind + "." + name + ": expected an id string");
                continue;
            }
            b.*(role->field) = id.get<std::string>();
        }
    }
    return b;
}

void validateBindings(const Content& c, ValidationReport& r) {
    const Bindings& b = c.bindings;
    for (const auto& e : b.errors) r.errors.push_back("bindings: " + e);
    if (!b.fromFile) return;
    for (const auto& role : roles()) {
        const std::string& id = b.*(role.field);
        bool ok = false;
        switch (role.k) {
        case Kind::Item: ok = c.items.count(id) > 0; break;
        case Kind::Need: ok = hasNeed(c, id); break;
        case Kind::Tag: ok = hasTag(c, id); break;
        case Kind::Moodlet: ok = c.moodlets.count(id) > 0; break;
        case Kind::Trait: ok = c.traits.count(id) > 0; break;
        }
        if (!ok)
            r.errors.push_back(std::string("bindings: ") + role.kind + "." + role.name + " -> unknown " + role.kind +
                               " '" + id + "'");
    }
    auto item = [&](const std::string& id, const std::string& at) {
        if (!c.items.count(id)) r.errors.push_back("bindings: " + at + " -> unknown item '" + id + "'");
    };
    for (const auto& [need, id] : c.care.inHand) {   // care.json in_hand: need -> item
        if (!hasNeed(c, need)) r.errors.push_back("care: in_hand -> unknown need '" + need + "'");
        item(id, "care.in_hand." + need);
    }
    for (const auto& id : b.startKit.adult) item(id, "start_kit.adult");
    for (const auto& id : b.startKit.household) item(id, "start_kit.household");
    for (const auto& [kn, items] : b.startKit.byKnowledge) {
        if (!c.knowledge.count(kn))
            r.errors.push_back("bindings: start_kit.by_knowledge -> unknown knowledge '" + kn + "'");
        for (const auto& id : items) item(id, "start_kit.by_knowledge." + kn);
    }
}

std::vector<std::pair<std::string, std::string>> boundIds(const Bindings& b) {
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& role : roles()) out.emplace_back(std::string(role.kind) + "." + role.name, b.*(role.field));
    for (const auto& id : b.startKit.adult) out.emplace_back("start_kit.adult", id);
    for (const auto& id : b.startKit.household) out.emplace_back("start_kit.household", id);
    for (const auto& [kn, items] : b.startKit.byKnowledge)
        for (const auto& id : items) out.emplace_back("start_kit.by_knowledge." + kn, id);
    return out;
}

} // namespace lr::sim

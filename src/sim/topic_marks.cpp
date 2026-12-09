#include "sim/topic_marks.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>

#include "sim/character.hpp"
#include "sim/content.hpp"
#include "sim/data_fs.hpp"
#include "sim/world.hpp"

namespace lr::sim {

namespace {

struct MarkRules {
    std::string attr = "perception";
    double attrDefault = 0.5;
    std::string skill = "insight"; // optional skill of the same name, 0..1
    double skillWeight = 0.3;
    double baseDc = 0.5;
    std::map<std::string, double> kindDc = {{"char", -0.05}, {"place", 0.0}, {"object", 0.05}, {"item", 0.08}, {"family", 0.03}};
    std::map<std::string, double> traits = {{"curious", 0.12}, {"gifted", 0.05}};
    double noise = 0.25; // the roll's spread, +- uniform
    double known = 0.3;  // a topic the listener already knows (a person he has a bond with) eases by this
};

MarkRules parse(const Json& j) {
    MarkRules r;
    if (!j.is_object()) return r;
    r.attr = j.value("attr", r.attr);
    r.attrDefault = j.value("attr_default", r.attrDefault);
    r.skill = j.value("skill", r.skill);
    r.skillWeight = j.value("skill_weight", r.skillWeight);
    r.baseDc = j.value("base_dc", r.baseDc);
    r.noise = std::max(0.0, j.value("noise", r.noise));
    r.known = j.value("known_bonus", r.known);
    auto nums = [&](const char* k, std::map<std::string, double>& out) {
        if (!j.contains(k) || !j[k].is_object()) return;
        out.clear();
        for (const auto& [a, b] : j[k].items())
            if (b.is_number()) out[a] = b.get<double>();
    };
    nums("kind_dc", r.kindDc);
    nums("traits", r.traits);
    return r;
}

const MarkRules& rules(const Content& c) {
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<MarkRules>> cache;
    std::lock_guard<std::mutex> lock(mu);
    auto it = cache.find(data::cacheKey(c.dir));
    if (it != cache.end()) return *it->second;
    auto r = std::make_unique<MarkRules>();
    if (!c.dir.empty()) {
        data::InFile f(std::filesystem::path(c.dir) / "topic_marks.json");
        if (f) {
            try {
                *r = parse(Json::parse(f));
            } catch (const std::exception&) {
                // a broken file keeps the defaults; validate_content reports it
            }
        }
    }
    auto* out = r.get();
    cache[data::cacheKey(c.dir)] = std::move(r);
    return *out;
}

// splitmix64: the noise depends on the line's seed, the listener and the topic, never on the time
double unit(std::uint64_t seed, EntityId listener, size_t index) {
    std::uint64_t x = seed ^ (static_cast<std::uint64_t>(listener) * 0x9E3779B97F4A7C15ULL) ^ (index * 0xBF58476D1CE4E5B9ULL);
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    x ^= x >> 31;
    return static_cast<double>(x >> 11) * (1.0 / 9007199254740992.0);
}

} // namespace

std::vector<TopicMark> markTopics(const World& w, const Character& listener, const Utterance& u) {
    const MarkRules& R = rules(w.content());
    double attention = R.attrDefault;
    if (auto it = listener.attrsNow.find(R.attr); it != listener.attrsNow.end()) attention = it->second;
    else if (auto it2 = listener.attrs.find(R.attr); it2 != listener.attrs.end()) attention = it2->second;
    if (auto it = listener.skills.find(R.skill); it != listener.skills.end()) attention += R.skillWeight * it->second;
    for (const auto& [t, k] : R.traits)
        if (listener.hasTrait(t)) attention += k;

    std::vector<TopicMark> out;
    for (size_t i = 0; i < u.topics.size(); ++i) {
        TopicMark m;
        m.ref = u.topics[i];
        auto kd = R.kindDc.find(m.ref.kind);
        m.dc = R.baseDc + (kd == R.kindDc.end() ? 0.0 : kd->second);
        double bonus = 0.0;
        if (m.ref.kind == "char" && listener.relations.count(m.ref.id)) bonus = R.known; // a face he knows
        const double e = (unit(u.seed, listener.id, i) * 2.0 - 1.0) * R.noise;
        m.score = attention + bonus + e;
        m.noticed = m.score >= m.dc;
        m.chance = R.noise <= 0.0 ? (attention + bonus >= m.dc ? 1.0 : 0.0)
                                  : std::clamp((attention + bonus + R.noise - m.dc) / (2.0 * R.noise), 0.0, 1.0);
        out.push_back(std::move(m));
    }
    return out;
}

Json topicMarksJson(const std::vector<TopicMark>& marks) {
    Json a = Json::array();
    for (size_t i = 0; i < marks.size(); ++i) {
        const TopicMark& m = marks[i];
        Json j = {{"i", i}, {"kind", m.ref.kind}, {"noticed", m.noticed}, {"chance", m.chance}, {"dc", m.dc}};
        if (m.ref.id != kNone) j["id"] = m.ref.id;
        if (!m.ref.key.empty()) j["key"] = m.ref.key;
        a.push_back(j);
    }
    return a;
}

void validateTopicMarks(const Content& c, ValidationReport& r) {
    if (c.dir.empty()) return;
    data::InFile f(std::filesystem::path(c.dir) / "topic_marks.json");
    if (!f) return;
    try {
        const Json j = Json::parse(f);
        if (!j.is_object()) throw std::runtime_error("not an object");
        const MarkRules R = parse(j);
        if (R.noise > 1.0) r.errors.push_back("topic_marks.json: noise above 1");
        for (const auto& [k, v] : R.kindDc)
            if (v < -1.0 || v > 1.0) r.errors.push_back("topic_marks.json: kind_dc." + k + " out of range");
        if (R.baseDc < 0.0 || R.baseDc > 1.5) r.errors.push_back("topic_marks.json: base_dc out of range");
    } catch (const std::exception& e) {
        r.errors.push_back(std::string("topic_marks.json: ") + e.what());
    }
}

} // namespace lr::sim

#include "client2d/duties2d.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "sim/character.hpp"
#include "sim/duties.hpp"
#include "sim/loc.hpp"

namespace lr::client2d {

using namespace lr::sim;

namespace {

std::string nameOf(const World& w, EntityId id) {
    const Character* c = w.character(id);
    return c ? c->name : std::string();
}

std::string hhmm(Tick tick) {
    const int minutes = int((tick % kTicksPerDay) * (24 * 60) / kTicksPerDay);
    char b[16];
    std::snprintf(b, sizeof b, "%02d:%02d", minutes / 60, minutes % 60);
    return b;
}

} // namespace

Json dutiesJson(const World& w, const ViewText& t, EntityId who, bool dynasty) {
    Json out = sim::dutiesJson(w, who, dynasty);
    out["dynasty"] = dynasty;
    const std::vector<EntityId> people = journalPeople(w, who, dynasty);
    // the log: what the chronicle says of them (the sheet's "chronicle" in one list)
    Json log = Json::array();
    const auto& L = w.chronicleLog();
    const std::size_t cap = dynasty ? 160 : 80;
    for (std::size_t i = L.size(); i-- > 0 && log.size() < cap;) {
        const ChronicleEntry& e = L[i];
        EntityId whose = kNone;
        for (EntityId p : people)
            if (std::find(e.who.begin(), e.who.end(), p) != e.who.end()) {
                whose = p;
                break;
            }
        if (whose == kNone) continue;
        std::string text = e.code;
        if (t.loc && t.loc->has(t.lang, e.code)) text = t.loc->text(t.lang, e.code, locArgs(*t.loc, t.lang, w, e.params));
        log.push_back({{"day", e.tick / kTicksPerDay}, {"t", hhmm(e.tick)}, {"text", text}, {"whose", whose},
                       {"whose_name", nameOf(w, whose)}});
    }
    out["log"] = log;
    for (Json& d : out["duties"]) d["whose_name"] = nameOf(w, d.value("whose", kNone));
    if (!t.loc) return out;
    for (Json& d : out["duties"]) {
        Json p = {{"n", d.value("n", 0)}, {"coins", d.value("coins", 0)}};
        if (d.value("other", kNone) != kNone) p["who"] = d["other"];
        for (const char* k : {"item", "task"})
            if (!d.value(k, std::string()).empty()) p[k] = d[k];
        if (d.value("source", std::string()) == "quest") p["quest"] = d["kind"];
        if (d.contains("args") && d["args"].is_object())
            for (auto it = d["args"].begin(); it != d["args"].end(); ++it) p[it.key()] = it.value();
        Json a = locArgs(*t.loc, t.lang, w, p);
        for (const char* k : {"who", "item", "task", "quest", "god", "aim"}) // a pattern may name what this duty lacks
            if (!a.contains(k)) a[k] = "";
        d["text"] = t.loc->text(t.lang, d.value("key", std::string()), a);
        if (!d.contains("days_left")) {
            d["term"] = t.loc->text(t.lang, "ui2d.duties.no_term");
        } else {
            const double left = d["days_left"].get<double>();
            d["term"] = left < 0 ? t.loc->text(t.lang, "ui2d.duties.overdue")
                                 : t.loc->text(t.lang, "ui2d.duties.due", {{"days", static_cast<int>(std::ceil(left))}});
        }
    }
    out["title"] = t.loc->text(t.lang, "ui2d.duties.title");
    out["empty"] = t.loc->text(t.lang, "ui2d.duties.empty");
    return out;
}

} // namespace lr::client2d

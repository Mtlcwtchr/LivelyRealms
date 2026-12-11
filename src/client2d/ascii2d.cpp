// LR-362: the ASCII client's map and "why" panel (see ascii2d.hpp).
#include "client2d/ascii2d.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

#include "sim/loc.hpp"

namespace lr::client2d {

using sim::Character;
using sim::EntityId;
using sim::Json;
using sim::World;

namespace {

AsciiGlyph glyphOf(const Json& j, const AsciiGlyph& fallback) {
    AsciiGlyph g = fallback;
    if (j.is_array() && !j.empty()) {
        g.glyph = j[0].get<std::string>();
        if (j.size() > 1 && !j[1].get<std::string>().empty()) g.colour = j[1].get<std::string>()[0];
    } else if (j.is_object()) {
        g.glyph = j.value("glyph", g.glyph);
        const std::string c = j.value("colour", std::string());
        if (!c.empty()) g.colour = c[0];
    }
    return g;
}

// The first character of a UTF-8 string (one glyph per cell).
std::string firstGlyph(const std::string& s) {
    if (s.empty()) return "?";
    const unsigned char c = static_cast<unsigned char>(s[0]);
    const std::size_t n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    return s.substr(0, std::min(n, s.size()));
}

// The words the panel shows (the same lookups as view2d.cpp's local helpers).
std::string clockText(sim::Tick t) {
    const int m = static_cast<int>(t % sim::kTicksPerDay) * 10;
    char b[16];
    std::snprintf(b, sizeof b, "%02d:%02d", m / 60, m % 60);
    return b;
}

std::string personName(const ViewText& t, const Character& c) {
    if (c.isAnimal()) return t.name("species", c.species);
    if (!t.loc) return c.name;
    const Json n = t.loc->personNoun(t.lang, c);
    return n.is_object() ? n.value("nom", c.name) : c.name;
}

std::string actName(const ViewText& t, const Character& c) {
    const sim::FsmState& f = c.ai.fsm;
    if (!c.body.alive || f.interaction.empty() || f.interaction == "goto") return "";
    return t.name("interaction", f.interaction);
}

std::string goalName(const ViewText& t, const Character& c) {
    if (!c.ai.goal.valid()) return "";
    if (c.ai.goal.id == "player_action") return t.name("interaction", c.ai.goal.task);
    return t.name("goal", c.ai.goal.id);
}

struct Cell {
    AsciiGlyph g;
    int pri = -1;
    bool wall = false;
};

} // namespace

AsciiRules AsciiRules::fromJson(const Json& m) {
    AsciiRules r;
    // the values are kept: items() of a temporary would dangle
    const Json gg = m.value("glyph_ground", Json::object()), objs = m.value("objects", Json::object());
    for (const auto& [id, v] : gg.items()) r.ground[id] = glyphOf(v, {".", 'l'});
    for (const auto& [id, v] : objs.items()) {
        if (!v.is_object() || !v.contains("glyph")) continue;
        if (id == "_default") r.objectDefault = glyphOf(v, r.objectDefault);
        else r.objects[id] = glyphOf(v, r.objectDefault);
    }
    const Json hidden = m.value("hidden", Json::array()), a = m.value("ascii", Json::object());
    const Json edges = a.value("edges", Json::object()), beasts = a.value("beasts", Json::object());
    for (const auto& h : hidden) r.hidden.push_back(h.get<std::string>());
    for (const auto& [id, v] : edges.items()) r.edges[id] = glyphOf(v, {"#", 'w'});
    r.person = glyphOf(a.value("person", Json()), r.person);
    r.player = glyphOf(a.value("player", Json()), r.player);
    r.dead = glyphOf(a.value("dead", Json()), r.dead);
    r.beast = glyphOf(a.value("beast", Json()), r.beast);
    for (const auto& [id, v] : beasts.items()) r.beasts[id] = glyphOf(v, r.beast);
    const Json p = a.value("priority", Json::object());
    r.priGround = p.value("ground", r.priGround);
    r.priEdge = p.value("edge", r.priEdge);
    r.priThing = p.value("thing", r.priThing);
    r.priBeast = p.value("beast", r.priBeast);
    r.priPerson = p.value("person", r.priPerson);
    return r;
}

Json asciiJson(const World& w, const ViewText& t, const AsciiRules& rules, const GroundRules& groundRules, int x0, int y0,
               int wChars, int hChars, int scale) {
    scale = std::clamp(scale, 1, 16);
    wChars = std::clamp(wChars, 1, 400);
    hChars = std::clamp(hChars, 1, 200);
    const int size = int(std::floor(w.map().sizeM));
    // never wider than the map (the page centres its view on whom it follows)
    wChars = std::min(wChars, std::max(1, (size + scale - 1) / scale));
    hChars = std::min(hChars, std::max(1, (size + scale - 1) / scale));
    x0 = std::clamp(x0, 0, std::max(0, size - wChars * scale));
    y0 = std::clamp(y0, 0, std::max(0, size - hChars * scale));

    std::vector<Cell> cells(std::size_t(wChars) * std::size_t(hChars));
    auto at = [&](double mx, double my) -> Cell* {
        const int c = int(std::floor((mx - x0) / scale)), r = int(std::floor((my - y0) / scale));
        if (c < 0 || r < 0 || c >= wChars || r >= hChars) return nullptr;
        return &cells[std::size_t(r) * std::size_t(wChars) + std::size_t(c)];
    };
    auto put = [&](Cell* cell, const AsciiGlyph& g, int pri) {
        if (cell && pri > cell->pri) {
            cell->g = g;
            cell->pri = pri;
        }
    };

    // the ground: the cell in the middle of each square
    const Grid2d grid = buildGrid(w, groundRules, x0, y0, wChars * scale, hChars * scale);
    const auto& gnames = groundNames();
    for (int r = 0; r < hChars; ++r)
        for (int c = 0; c < wChars; ++c) {
            const int mx = std::min(grid.x0 + grid.w - 1, x0 + c * scale + scale / 2);
            const int my = std::min(grid.y0 + grid.h - 1, y0 + r * scale + scale / 2);
            if (grid.w <= 0 || grid.h <= 0) continue;
            const std::string& gn = gnames[std::size_t(grid.at(mx, my))];
            const auto it = rules.ground.find(gn);
            put(&cells[std::size_t(r) * std::size_t(wChars) + std::size_t(c)], it != rules.ground.end() ? it->second : AsciiGlyph{".", 'l'},
                rules.priGround);
        }

    // walls, doors and windows of the ground storey: drawn on the cell south / east of their line
    for (const Edge2d& e : grid.edges) {
        if (e.z != 0) continue;
        const auto it = rules.edges.find(e.kind);
        if (it == rules.edges.end()) continue;   // a kind without a glyph (gable) is not drawn
        AsciiGlyph g = it->second;
        if (!e.built) g.colour = 'M';
        for (int i = 0; i < e.len; ++i) {
            const double mx = e.axis == 'h' ? e.x + i + 0.5 : e.x + 0.5, my = e.axis == 'h' ? e.y + 0.5 : e.y + i + 0.5;
            Cell* cell = at(mx, my);
            if (!cell) continue;
            put(cell, g, rules.priEdge);
            if (e.kind == "wall" || e.kind == "window") cell->wall = cell->wall || e.built;
        }
    }

    Json marks = Json::array();
    std::set<std::string> seen;
    Json legend = Json::array();
    auto note = [&](const std::string& k, const std::string& type, const AsciiGlyph& g, const std::string& name) {
        if (!seen.insert(k + ":" + type).second) return;
        legend.push_back({{"g", g.glyph}, {"c", std::string(1, g.colour)}, {"k", k}, {"t", type}, {"n", name}});
    };

    for (const Thing2d& th : grid.things) {
        if (th.storey != 0 || std::find(rules.hidden.begin(), rules.hidden.end(), th.type) != rules.hidden.end()) continue;
        Cell* cell = at(th.x, th.y);
        if (!cell) continue;
        const auto it = rules.objects.find(th.type);
        const AsciiGlyph g = it != rules.objects.end() ? it->second : rules.objectDefault;
        put(cell, g, rules.priThing);
        const std::string n = t.name("object", th.type);
        const int c = int(std::floor((th.x - x0) / scale)), r = int(std::floor((th.y - y0) / scale));
        marks.push_back({{"c", c}, {"r", r}, {"id", th.id}, {"k", "thing"}, {"t", th.type}, {"n", n}});
        note("thing", th.type, g, n);
    }

    for (const auto& [id, ch] : w.characters()) {
        if (ch.under) continue;   // the dug underground is not on this map
        Cell* cell = at(ch.pos.x, ch.pos.y);
        if (!cell) continue;
        const bool beast = ch.isAnimal();
        AsciiGlyph g;
        if (!ch.body.alive) g = rules.dead;
        else if (beast) {
            const auto it = rules.beasts.find(ch.species);
            g = it != rules.beasts.end() ? it->second : AsciiGlyph{firstGlyph(ch.species), rules.beast.colour};
        } else if (ch.controller.isPlayer() && ch.controller.playerId == t.player) g = rules.player;
        else g = rules.person;
        put(cell, g, beast ? rules.priBeast : rules.priPerson);
        const std::string n = personName(t, ch);
        const int c = int(std::floor((ch.pos.x - x0) / scale)), r = int(std::floor((ch.pos.y - y0) / scale));
        marks.push_back({{"c", c}, {"r", r}, {"id", id}, {"k", beast ? "beast" : "person"}, {"t", beast ? ch.species : ch.race}, {"n", n}});
        if (beast) note("beast", ch.species, g, n);
    }

    Json rows = Json::array(), cols = Json::array(), pass = Json::array();
    for (int r = 0; r < hChars; ++r) {
        std::string row, col, ps;
        for (int c = 0; c < wChars; ++c) {
            const Cell& cell = cells[std::size_t(r) * std::size_t(wChars) + std::size_t(c)];
            row += cell.pri < 0 ? " " : cell.g.glyph;
            col += cell.pri < 0 ? 'k' : cell.g.colour;
            ps += cell.wall ? '0' : '1';
        }
        rows.push_back(row);
        cols.push_back(col);
        pass.push_back(ps);
    }
    return {{"x0", x0}, {"y0", y0}, {"w", wChars}, {"h", hChars}, {"s", scale}, {"size", size},
            {"rows", rows}, {"cols", cols}, {"pass", pass}, {"marks", marks}, {"legend", legend}};
}

Json mindJson(const World& w, const ViewText& t, EntityId id, int traceN) {
    const Character* cp = w.character(id);
    if (!cp) return nullptr;
    const Character& c = *cp;
    const sim::AiState& ai = c.ai;
    auto targetName = [&](EntityId tid) -> std::string {
        if (tid == sim::kNone) return "";
        if (const Character* o = w.character(tid)) return personName(t, *o);
        if (const sim::WorldObject* o = w.object(tid)) return t.name("object", o->type);
        return "#" + std::to_string(tid);
    };
    Json j = {{"id", id}, {"name", personName(t, c)}, {"alive", c.body.alive}};
    if (ai.goal.valid())
        j["goal"] = {{"id", ai.goal.id},
                     {"name", goalName(t, c)},
                     {"score", std::round(ai.goal.score * 1000) / 1000},
                     {"source", ai.goal.source},
                     {"started", clockText(ai.goal.started)},
                     {"target", targetName(ai.goal.target)}};
    Json plan = Json::array();
    for (std::size_t i = 0; i < ai.plan.actions.size(); ++i) {
        const sim::PlanAction& a = ai.plan.actions[i];
        const std::string what = a.interaction == "goto" ? t.name("ui2d", "ascii.goto") : t.name("interaction", a.interaction);
        plan.push_back({{"name", what}, {"id", a.interaction}, {"target", targetName(a.target)}, {"now", i == ai.plan.actionIndex}});
    }
    j["plan"] = plan;
    Json methods = Json::array();
    for (const auto& m : ai.plan.methods) methods.push_back(m);
    j["methods"] = methods;
    j["fsm"] = {{"state", ai.fsm.state}, {"act", actName(t, c)}, {"target", targetName(ai.fsm.target)}};
    Json queue = Json::array();
    for (const sim::QueuedTask& q : ai.queue)
        queue.push_back({{"task", q.task}, {"name", t.name("interaction", q.task)}, {"reason", q.reason}, {"source", q.source},
                         {"priority", std::round(q.priority * 100) / 100}, {"target", targetName(q.target)}});
    j["queue"] = queue;
    j["fail"] = ai.lastFailReason;
    j["suspended"] = ai.suspended;
    Json trace = Json::array();
    const int n = std::max(0, traceN);
    const std::size_t from = ai.trace.size() > std::size_t(n) ? ai.trace.size() - std::size_t(n) : 0;
    for (std::size_t i = ai.trace.size(); i-- > from;) {
        const sim::TraceEntry& e = ai.trace[i];
        trace.push_back({{"t", clockText(e.tick)}, {"layer", std::string(1, e.layer)},
                         {"text", t.loc ? sim::traceText(*t.loc, t.lang, w, c, e) : e.code}});
    }
    j["trace"] = trace;
    return j;
}

} // namespace lr::client2d

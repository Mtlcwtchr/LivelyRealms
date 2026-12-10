// LR-325: the journal (L, the rail's "duties"): tab "entries", what is between the led
// person and others as records (like a quest log: asks, orders and contracts, hire, debts,
// amends, apprenticeship, help promised, quests, the gods' promises), tab "log", what
// happened to the person; the "Dynasty" box widens both to the living house. From
// /api/duties (src/sim/duties.cpp, src/client2d/duties2d.cpp). An overview only: no goals,
// no hints, nothing that pushes the player (user, 09.12). Groups "waiting for an answer",
// "on me", "on them", "bonds"; a click on an entry looks at the other one and opens the talk.
#include <algorithm>
#include <cmath>
#include <memory>

#include "ctx2d.hpp"

namespace game2d {

namespace {

double now() { return double(SDL_GetTicks()); }
bool over(Ctx& c, const ui::Rect& r) { c.layoutHit(r); return r.contains(c.input().mouseX, c.input().mouseY); }
bool clicked(Ctx& c, const ui::Rect& r) { return c.input().pressed && over(c, r); }
float B(Ctx& c, float n) { return std::max(1.0f, std::round(n * c.u())); }

void fetch(Ctx& c, Win& w) {
    const long long me = c.meId();
    std::string q = "/api/duties?dynasty=" + std::string(w.data.value("dynasty", false) ? "1" : "0");
    if (me >= 0) q += "&id=" + std::to_string(me);
    w.data["d"] = c.get(q);
    w.data["at"] = now();
}

// The group an entry shows under (side): answer, mine, theirs, bond.
const char* kGroups[] = {"answer", "mine", "theirs", "bond"};
const char* kFilters[] = {"all", "mine", "theirs"};

bool shown(const std::string& filter, const std::string& side) {
    if (filter == "mine") return side == "mine" || side == "answer";
    if (filter == "theirs") return side == "theirs";
    return true;
}

// A chip button (the filters); true when clicked.
bool chip(Ctx& c, float x, float y, const std::string& t, bool on, float& w) {
    const float U = c.u(), bh = 32 * U;
    w = c.textW(t, 14 * U) + 24 * U;
    const ui::Rect r{x, y, w, bh};
    c.fill(r.x, r.y, r.w, r.h, pal::fd);
    c.fill(r.x + B(c, 1), r.y + B(c, 1), r.w - 2 * B(c, 1), r.h - 2 * B(c, 1), on ? pal::panel2 : pal::panel);
    c.textC(r.x + r.w / 2, r.y + (r.h - c.textH(14 * U)) / 2, t, on ? pal::text : pal::dim, 14 * U);
    return clicked(c, r);
}

// The "Dynasty" box at the right of the top row; the list asks again when it flips.
void dynastyBox(Ctx& c, Win& w, const ui::Rect& body) {
    const float U = c.u(), bx = 20 * U;
    const std::string t = c.L("ui2d.duties.dynasty");
    const float tw = c.textW(t, 14 * U);
    const ui::Rect r{body.right() - tw - bx - 10 * U, body.y, tw + bx + 10 * U, 32 * U};
    const bool on = w.data.value("dynasty", false);
    const float by = r.y + (r.h - bx) / 2;
    c.fill(r.x, by, bx, bx, pal::fd);
    c.fill(r.x + B(c, 2), by + B(c, 2), bx - 2 * B(c, 2), bx - 2 * B(c, 2), on ? pal::acc : pal::panel);
    c.text(r.x + bx + 10 * U, r.y + (r.h - c.textH(14 * U)) / 2, t, pal::text, 14 * U);
    if (clicked(c, r)) {
        w.data["dynasty"] = !on;
        w.data["scroll"] = 0;
        fetch(c, w);
    }
}

// The wheel scrolls a long list: `total` the list's height from `top`.
void scrollBy(Ctx& c, Win& w, const ui::Rect& area, float total) {
    const float U = c.u(), scroll = float(jnum(w.data, "scroll"));
    if (total > area.h && over(c, area))
        w.data["scroll"] = std::clamp(scroll - float(c.input().wheel) * 40 * U, 0.0f, total - area.h);
}

// The entries: like a quest log, each a record with its line, then whose it is, the term, the coins.
void entries(Ctx& c, Screens& s, Win& w, const Json& d, const ui::Rect& body) {
    const float U = c.u();
    const std::string filter = jstr(w.data, "filter").empty() ? "all" : jstr(w.data, "filter");
    float x = body.x, cw = 0;
    for (const char* f : kFilters) {
        if (chip(c, x, body.y, c.L(std::string("ui2d.duties.filter.") + f), filter == f, cw)) {
            w.data["filter"] = f;
            w.data["scroll"] = 0;
        }
        x += cw + 8 * U;
    }
    dynastyBox(c, w, body);
    const float y = body.y + 44 * U;
    if (!d.is_object() || jarr(d, "duties").empty()) {
        c.parchLines(body.x, y, body.w, {c.L("ui2d.duties.empty")}, 16 * U);
        return;
    }
    const bool dyn = d.value("dynasty", false);
    const float padX = 12 * U, padY = 8 * U, lineH = 20 * U, subH = 18 * U;
    const float textW = body.w - 2 * padX;
    float yy = y - float(jnum(w.data, "scroll"));
    for (const char* g : kGroups) {
        if (!shown(filter, g)) continue;
        std::vector<const Json*> rows;
        for (const Json& e : jarr(d, "duties"))
            if (jstr(e, "side") == g) rows.push_back(&e);
        if (rows.empty()) continue;
        if (yy >= y && yy < body.bottom()) c.text(body.x, yy, c.L(std::string("ui2d.duties.group.") + g), pal::acc, 18 * U);
        yy += 28 * U;
        for (const Json* e : rows) {
            const auto lines = c.wrap(jstr(*e, "text"), textW, 15 * U);
            const float h = 2 * padY + std::max(1.0f, float(lines.size())) * lineH + subH;
            const ui::Rect r{body.x, yy, body.w, h};
            if (r.y >= y && r.bottom() <= body.bottom()) {
                c.fill(r.x, r.y, r.w, r.h, pal::fd.withAlpha(0.6f));
                c.fill(r.x + B(c, 1), r.y + B(c, 1), r.w - 2 * B(c, 1), r.h - 2 * B(c, 1), pal::panel2);
                c.fill(r.x + B(c, 1), r.y + B(c, 1), B(c, 3), r.h - 2 * B(c, 1), pal::acc.withAlpha(0.7f));   // the record's mark
                if (over(c, r)) c.fill(r.x, r.y, r.w, r.h, ui::Colour(1, 1, 1, 0.06f));
                float ty = r.y + padY;
                for (const auto& l : lines) {
                    c.text(r.x + padX, ty, l, pal::text, 15 * U);
                    ty += lineH;
                }
                // whose (with the dynasty), the term, the coins
                std::string sub;
                if (dyn && !jstr(*e, "whose_name").empty()) sub = jstr(*e, "whose_name") + " · ";
                const bool urgent = e->contains("days_left") && jnum(*e, "days_left") < 1.0;
                const int coins = int(jnum(*e, "coins"));
                const std::string term = jstr(*e, "term");
                c.text(r.x + padX, ty, c.fit(sub, textW / 2, 13 * U), pal::dim, 13 * U);
                const float sx = r.x + padX + (sub.empty() ? 0 : c.textW(c.fit(sub, textW / 2, 13 * U), 13 * U));
                c.text(sx, ty, term, urgent ? pal::warn : pal::dim, 13 * U);
                if (coins > 0) {
                    const std::string cs = c.L("ui2d.duties.coins", {{"n", std::to_string(coins)}});
                    c.text(r.right() - padX - c.textW(cs, 13 * U), ty, cs, pal::gold, 13 * U);
                }
                const long long other = (*e).value("other", -1LL);
                if (clicked(c, r) && other > 0 && c.person(other)) {
                    const Json* p = c.person(other);
                    c.lookAt(jnum(*p, "x"), jnum(*p, "y"));
                    c.select(other);
                    s.open("talk", Json(other));
                }
            }
            yy += h + 6 * U;
        }
        yy += 8 * U;
    }
    scrollBy(c, w, {body.x, y, body.w, body.bottom() - y}, yy + float(jnum(w.data, "scroll")) - y);
}

// The log: what happened to the person (the dynasty with the box), by day, newest first.
void logPage(Ctx& c, Win& w, const Json& d, const ui::Rect& body) {
    const float U = c.u();
    dynastyBox(c, w, body);
    const float y = body.y + 44 * U;
    const Json& log = jarr(d, "log");
    if (log.empty()) {
        c.parchLines(body.x, y, body.w, {c.L("ui2d.duties.log_empty")}, 16 * U);
        return;
    }
    const bool dyn = d.value("dynasty", false);
    const float lineH = 20 * U;
    float yy = y - float(jnum(w.data, "scroll"));
    long long day = -1;
    for (const Json& e : log) {
        if ((long long)jnum(e, "day") != day) {
            day = (long long)jnum(e, "day");
            if (yy >= y && yy < body.bottom()) c.text(body.x, yy, c.L("ui2d.day", {{"n", std::to_string(day + 1)}}), pal::acc, 15 * U);
            yy += 24 * U;
        }
        std::string line = jstr(e, "t") + "  " + (dyn ? jstr(e, "whose_name") + ": " : std::string()) + jstr(e, "text");
        for (const auto& l : c.wrap(line, body.w - 12 * U, 14 * U)) {
            if (yy >= y && yy + lineH <= body.bottom()) c.text(body.x + 12 * U, yy, l, pal::text, 14 * U);
            yy += lineH;
        }
        yy += 4 * U;
    }
    scrollBy(c, w, {body.x, y, body.w, body.bottom() - y}, yy + float(jnum(w.data, "scroll")) - y);
}

void render(Ctx& c, Screens& s, Win& w, const ui::Rect& body) {
    if (w.data.value("was_tab", std::string()) != w.tab) {   // a new tab starts at its top
        w.data["was_tab"] = w.tab;
        w.data["scroll"] = 0;
    }
    const Json d = w.data.value("d", Json());
    if (w.tab == "log") logPage(c, w, d, body);
    else entries(c, s, w, d, body);
}

} // namespace

void openDuties(Ctx& c, Screens& s) {
    auto w = std::make_unique<Win>();
    w->id = "duties";
    w->title = c.L("ui2d.duties.title");
    w->place = {1336, 90, 560, 880};   // the mock-up: a column on the right over the world
    for (const char* t : {"entries", "log"}) w->tabs.push_back({t, c.L(std::string("ui2d.duties.tab.") + t)});
    w->tab = "entries";
    w->data = {{"dynasty", false}, {"filter", "all"}, {"scroll", 0}};
    fetch(c, *w);
    w->render = [&s](Ctx& c, Win& w, const ui::Rect& body) { render(c, s, w, body); };
    w->onPoll = [](Ctx& c, Win& w) {
        if (now() - jnum(w.data, "at") > 2000) fetch(c, w);
    };
    s.push(std::move(w));
}

} // namespace game2d

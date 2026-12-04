// LR-186 (LR-177 stage 2-bis): the settlement window (V on the rail) of the 2D window, after the
// design gdd/ui/client_2d/design_v2/Settlement.dc.html: the overview (power, people, stores,
// mood, what is going on), the rights (the ladder of will, offices to try on), the zones (the
// map, painting a draft, one's right on each), the orders and proposals (the chance, the
// voters, agitation and votes), the build by blueprints (a sketch the room rules read).
// Data: /api/settle (src/client2d/settle2d), /api/settle/room; acts: the gov_* commands
// (src/sim/governance). Shots: LR_2D_OPEN=settle, LR_2D_TAB=<tab>, LR_2D_GOV=<culture>.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include <SDL3/SDL.h>

#include "native/ctx2d.hpp"

namespace game2d {

namespace {

double now() { return double(SDL_GetTicks()); }
std::string S(Ctx& c, const std::string& k, const std::map<std::string, std::string>& a = {}) { return c.L("ui2d.st." + k, a); }

const char* kTabs[5][2] = {{"overview", "people"}, {"rights", "crown"}, {"zones", "map"}, {"orders", "talk"}, {"build", "hammer"}};

bool over(Ctx& c, const ui::Rect& r) { c.layoutHit(r); return r.contains(c.input().mouseX, c.input().mouseY); }
bool clicked(Ctx& c, const ui::Rect& r) { return c.input().pressed && over(c, r); }

ui::Colour hexC(const std::string& h, float a = 1.0f) { return pal::hex(h.c_str(), a); }

// the accent caps label of the design (Tiny5 in the theme's accent)
void label(Ctx& c, float x, float y, const std::string& s) { c.text(x, y, s, pal::acc, 13 * c.u()); }

// a box with a dark outline
void box(Ctx& c, const ui::Rect& r, const ui::Colour& fillC, const ui::Colour& line, float t) {
    c.fill(r.x, r.y, r.w, r.h, line);
    c.fill(r.x + t, r.y + t, r.w - 2 * t, r.h - 2 * t, fillC);
}

// a bar: dark well, outline of the theme's dark, filled to v
void bar(Ctx& c, const ui::Rect& r, double v, const ui::Colour& col) {
    const float b = std::max(1.0f, std::round(2 * c.u()));
    c.fill(r.x, r.y, r.w, r.h, pal::fd);
    c.fill(r.x + b, r.y + b, r.w - 2 * b, r.h - 2 * b, ui::Colour(0, 0, 0, 0.4f));
    c.fill(r.x + b, r.y + b, std::round((r.w - 2 * b) * float(std::clamp(v, 0.0, 1.0))), r.h - 2 * b, col);
}

float wrapText(Ctx& c, float x, float y, float w, const std::string& s, const ui::Colour& col, float px, float lineH) {
    for (const auto& row : c.wrap(s, w, px)) {
        c.text(x, y, row, col, px);
        y += lineH;
    }
    return y;
}

// a flat button of the design: accent when primary
bool flatButton(Ctx& c, const ui::Rect& r, const std::string& s, bool primary, float px = 15) {
    const float U = c.u();
    box(c, r, primary ? pal::acc : (over(c, r) ? pal::panel2 : pal::panel), pal::fd, std::round(2 * U));
    c.textC(r.x + r.w / 2, r.y + (r.h - c.textH(px * U)) / 2, c.fit(s, r.w - 8 * U, px * U), primary ? pal::onAcc : pal::ink, px * U);
    return clicked(c, r);
}

ui::Colour kindCol(const std::string& k) {
    if (k == "free") return pal::good;
    if (k == "order") return pal::acc;
    if (k == "decree") return pal::magic;
    if (k == "prop") return pal::acc2;
    return pal::bad;
}
ui::Colour namedCol(const std::string& k) {
    if (k == "bad") return pal::bad;
    if (k == "warn") return pal::warn;
    if (k == "good") return pal::good;
    return pal::magic;
}

std::string gov() {
    const char* g = SDL_getenv("LR_2D_GOV");
    return g ? g : "";
}

void fetch(Ctx& c, Win& w) {
    std::string q = "/api/settle?office=" + std::to_string(w.data.value("office", -1));
    if (!gov().empty()) q += "&gov=" + gov();
    w.data["d"] = c.get(q);
    w.data["at"] = now();
    const Json& d = w.data["d"];
    if (d.is_object()) w.title = jstr(d, "name");
}

void fetchRoom(Ctx& c, Win& w) {
    const Json& bps = w.data["d"]["build"]["bps"];
    const int bi = w.data.value("bp", 0);
    const std::string id = bps.is_array() && bi < int(bps.size()) ? jstr(bps[std::size_t(bi)], "id") : "";
    w.data["room"] = c.post("/api/settle/room", {{"bp", id}, {"placed", w.data.value("placed", Json::object())}});
}

void act(Ctx& c, Win& w, const std::string& type, Json args, const std::string& okNote = "") {
    args["id"] = c.meId();
    if (!gov().empty()) args["gov"] = gov();
    const Json r = c.cmd({{"op", "cmd"}, {"type", type}, {"args", args}});
    const std::string res = jstr(r, "result");
    if (!res.empty() && res != "ok") {
        const std::string t = jstr(r, "text").empty() ? res : jstr(r, "text");
        w.data["note"] = t;
        c.toast(t);
    } else if (!okNote.empty()) {
        w.data["note"] = okNote;
        c.toast(okNote);
    }
    fetch(c, w);
}

// --- the head row: subtitle, office, influence --------------------------------------------------
void headRow(Ctx& c, Win& w, const Json& d, const ui::Rect& r) {
    const float U = c.u();
    const std::string tab = w.tab;
    std::string tabName;
    for (auto& t : kTabs)
        if (tab == t[0]) tabName = S(c, std::string("tab.") + t[0]);
    c.text(r.x, r.y + 12 * U, c.fit(jstr(d, "gov_type") + " · " + tabName, r.w * 0.5f, 16 * U), pal::dim, 16 * U);
    // the influence, right
    const std::string infl = std::to_string(int(jnum(d, "influence")));
    const float iw = 22 * U + 16 * U + c.textW(infl, 20 * U) + 8 * U + c.textW(S(c, "influence"), 13 * U) + 8 * U;
    const ui::Rect ib{r.right() - iw, r.y, iw, 42 * U};
    box(c, ib, pal::panel2, pal::fd, std::round(2 * U));
    c.glyph("star", ib.x + 10 * U, ib.y + 10 * U, 22 * U, pal::acc, pal::acc);
    float x = ib.x + 40 * U;
    c.text(x, ib.y + 9 * U, infl, pal::ink, 20 * U);
    x += c.textW(infl, 20 * U) + 8 * U;
    c.text(x, ib.y + 15 * U, S(c, "influence"), pal::dim, 13 * U);
    // the office
    const std::string who = jstr(d, "hero").empty() ? S(c, "office_lbl") : jstr(d, "hero") + " · " + S(c, "office_lbl");
    const std::string on = jstr(d, "office_name");
    const float ow = 24 * U + 22 * U + std::max(c.textW(who, 13 * U), c.textW(on, 17 * U)) + 10 * U;
    const ui::Rect ob{ib.x - 10 * U - ow, r.y, ow, 42 * U};
    box(c, ob, pal::panel2, pal::fd, std::round(2 * U));
    c.glyph("crown", ob.x + 10 * U, ob.y + 9 * U, 24 * U, pal::ink, pal::acc);
    c.text(ob.x + 44 * U, ob.y + 3 * U, who, pal::dim, 13 * U);
    c.text(ob.x + 44 * U, ob.y + 19 * U, on, pal::ink, 17 * U);
}

// --- tab 0: the overview ------------------------------------------------------------------------
void overview(Ctx& c, Win& w, const Json& d, const ui::Rect& r) {
    const float U = c.u();
    const float c1 = 430 * U, gap = 26 * U, cw = (r.w - c1 - 2 * gap) / 2;
    // power
    float x = r.x, y = r.y;
    label(c, x, y, S(c, "h.power"));
    y = wrapText(c, x, y + 22 * U, c1, jstr(d, "about"), pal::ink, 17 * U, 23 * U) + 8 * U;
    for (const auto& p : jarr(d, "powers")) {
        const ui::Rect row{x, y, c1, 56 * U};
        c.fill(row.x, row.y, row.w, row.h, pal::panel2);
        c.fill(x + 10 * U, y + 8 * U, 40 * U, 40 * U, ui::Colour(0, 0, 0, 0.2f));
        c.glyph(jstr(p, "icon"), x + 16 * U, y + 14 * U, 28 * U, pal::ink, pal::fl);
        c.head(x + 62 * U, y + 6 * U, c.fitHead(jstr(p, "n"), c1 - 70 * U, 18 * U), pal::ink, 18 * U);
        c.text(x + 62 * U, y + 30 * U, c.fit(jstr(p, "d"), c1 - 70 * U, 14 * U), pal::dim, 14 * U);
        y += 56 * U + 10 * U;
    }
    {
        const std::string s = S(c, "you_are", {{"office", jstr(d, "office_name")}}) + " " + jstr(d, "office_note");
        const auto rows = c.wrap(s, c1 - 24 * U, 16 * U);
        const float h = float(rows.size()) * 21 * U + 20 * U;
        box(c, {x, y, c1, h}, pal::panel, pal::acc, std::round(2 * U));
        float yy = y + 10 * U;
        for (const auto& row : rows) {
            c.text(x + 12 * U, yy, row, pal::ink, 16 * U);
            yy += 21 * U;
        }
    }
    // people, stores, mood
    x = r.x + c1 + gap;
    y = r.y;
    const Json& pe = d["people"];
    label(c, x, y, S(c, "h.people"));
    const std::string n = std::to_string(int(jnum(pe, "n")));
    c.text(x, y + 22 * U, n, pal::ink, 44 * U);
    c.text(x + c.textW(n, 44 * U) + 12 * U, y + 44 * U, S(c, "souls", {{"n", std::to_string(int(jnum(pe, "families")))}}), pal::dim, 16 * U);
    y += 80 * U;
    {
        const double tot = std::max(1.0, jnum(pe, "n"));
        const ui::Rect b{x, y, cw, 14 * U};
        c.fill(b.x, b.y, b.w, b.h, pal::fd);
        float bx = b.x + 2 * U;
        const float iw = b.w - 4 * U;
        const std::pair<const char*, ui::Colour> parts[] = {{"free", pal::acc}, {"strangers", pal::magic}, {"deps", pal::dim}};
        for (const auto& [k, col] : parts) {
            const float pw = std::round(iw * float(jnum(pe, k) / tot));
            c.fill(bx, b.y + 2 * U, pw, b.h - 4 * U, col);
            bx += pw;
        }
        y += 22 * U;
        float lx = x;
        for (const auto& [k, col] : parts) {
            const std::string s = S(c, std::string("pp.") + k, {{"n", std::to_string(int(jnum(pe, k)))}});
            c.text(lx, y, s, pal::dim, 14 * U);
            lx += c.textW(s, 14 * U) + 16 * U;
        }
        y += 30 * U;
    }
    label(c, x, y, S(c, "h.stores"));
    y += 24 * U;
    for (const auto& s : jarr(d, "stores")) {
        const double p = jnum(s, "pct");
        c.glyph(jstr(s, "icon"), x, y, 22 * U, pal::ink, pal::fl);
        c.text(x + 32 * U, y + 2 * U, c.fit(jstr(s, "n"), 120 * U, 16 * U), pal::ink, 16 * U);
        bar(c, {x + 160 * U, y + 6 * U, cw - 160 * U - 100 * U, 10 * U}, p, p < 0.25 ? pal::bad : p < 0.5 ? pal::warn : pal::good);
        const std::string v = jstr(s, "v");
        c.text(r.x + c1 + gap + cw - c.textW(v, 14 * U), y + 3 * U, v, pal::dim, 14 * U);
        y += 30 * U;
    }
    y += 10 * U;
    const Json& mood = d["mood"];
    label(c, x, y, S(c, "h.mood") + " · " + jstr(mood, "word"));
    y += 22 * U;
    {
        const ui::Rect b{x, y, cw, 14 * U};
        const double v = jnum(mood, "v");
        bar(c, b, v, v < 0.35 ? pal::bad : v < 0.55 ? pal::warn : pal::good);
        c.fill(b.x + b.w / 2 - U, b.y - 4 * U, 2 * U, b.h + 8 * U, pal::dim);
        y += 26 * U;
    }
    for (const auto& m : jarr(mood, "items")) {
        const double v = jnum(m, "v");
        char buf[16];
        std::snprintf(buf, sizeof buf, "%s%d", v > 0 ? "+" : v < 0 ? "−" : "", int(std::abs(std::lround(v))));
        c.text(x, y, c.fit(jstr(m, "n"), cw - 60 * U, 15 * U), pal::ink, 15 * U);
        c.text(x + cw - c.textW(buf, 15 * U), y, buf, v >= 0 ? pal::good : pal::bad, 15 * U);
        y += 22 * U;
    }
    // what is going on
    x = r.x + c1 + gap + cw + gap;
    y = r.y;
    label(c, x, y, S(c, "h.happening"));
    y += 24 * U;
    int i = 0;
    for (const auto& e : jarr(d, "events")) {
        const auto rows = c.wrap(jstr(e, "d"), cw - 60 * U, 15 * U);
        const float h = 34 * U + std::min<std::size_t>(rows.size(), 3) * 19 * U + 24 * U;
        if (y + h > r.bottom()) break;
        const ui::Colour col = namedCol(jstr(e, "col"));
        c.fill(x, y, cw, h, pal::panel2);
        c.fill(x, y, 4 * U, h, col);
        c.glyph(jstr(e, "icon"), x + 14 * U, y + 10 * U, 26 * U, col, pal::panel2);
        c.head(x + 52 * U, y + 8 * U, c.fitHead(jstr(e, "n"), cw - 60 * U, 18 * U), pal::ink, 18 * U);
        float yy = y + 34 * U;
        for (std::size_t k = 0; k < rows.size() && k < 3; ++k, yy += 19 * U) c.text(x + 52 * U, yy, rows[k], pal::dim, 15 * U);
        const std::string a = jstr(e, "a") + " →";
        const ui::Rect link{x + 52 * U, yy + 2 * U, std::max(c.textW(a, 14 * U), c.minHit()), std::max(18 * U, c.minHit())};   // LR-199: a hit
        c.text(link.x, link.y + (link.h - c.textH(14 * U)) / 2, a, over(c, link) ? pal::ink : pal::acc, 14 * U);
        if (clicked(c, link)) {
            if (!jstr(e, "tab").empty()) w.tab = jstr(e, "tab");
            if (jid(e, "prop") > 0) w.data["psel"] = jid(e, "prop");
        }
        y += h + 10 * U;
        ++i;
    }
    if (i == 0) c.text(x, y, S(c, "quiet"), pal::dim, 15 * U);
}

// --- tab 1: the rights ----------------------------------------------------------------------------
void rights(Ctx& c, Win& w, const Json& d, const ui::Rect& r) {
    const float U = c.u();
    float x = r.x, y = r.y;
    const std::string lead = S(c, "try_office");
    c.text(x, y + 5 * U, lead, pal::dim, 15 * U);
    x += c.textW(lead, 15 * U) + 10 * U;
    const int office = int(jnum(d, "office")), real = int(jnum(d, "office_real"));
    int i = 0;
    for (const auto& o : jarr(d, "offices")) {
        std::string s = o.get<std::string>();
        if (i == real) s += " •";
        const float bw = c.textW(s, 15 * U) + 22 * U;
        const ui::Rect b{x, y, bw, 30 * U};
        box(c, b, i == office ? pal::acc : pal::panel2, pal::fd, std::round(2 * U));
        c.text(b.x + 11 * U, b.y + 6 * U, s, i == office ? pal::onAcc : pal::ink, 15 * U);
        if (clicked(c, b)) {
            w.data["office"] = i == real ? -1 : i;
            fetch(c, w);
        }
        x += bw + 6 * U;
        ++i;
    }
    y += 42 * U;
    const Json& lad = jarr(d, "ladder");
    const float gap = 12 * U, cw = (r.w - 3 * gap) / 4, ch = r.bottom() - y;
    for (std::size_t k = 0; k < lad.size() && k < 4; ++k) {
        const Json& col = lad[k];
        const ui::Colour cc = kindCol(jstr(col, "k"));
        const bool off = jflag(col, "off");
        const ui::Rect cr{r.x + float(k) * (cw + gap), y, cw, ch};
        box(c, cr, off ? ui::Colour(0, 0, 0, 0.2f) : pal::panel2, off ? pal::fd : cc, std::round(3 * U));
        float yy = cr.y + 10 * U;
        c.text(cr.x + 12 * U, yy + 6 * U, jstr(col, "step"), cc, 13 * U);
        c.head(cr.x + 12 * U + c.textW(jstr(col, "step"), 13 * U) + 8 * U, yy, jstr(col, "n"), cc, 24 * U);
        yy += 34 * U;
        yy = wrapText(c, cr.x + 12 * U, yy, cw - 24 * U, jstr(col, "d"), pal::dim, 14 * U, 18 * U) + 6 * U;
        const ui::Rect sc = c.gui().beginScroll(ui::widgetId("st.lad", int(k)), {cr.x + 8 * U, yy, cw - 16 * U, cr.bottom() - yy - 8 * U});
        float iy = sc.y;
        int idx = 0;
        for (const auto& a : jarr(col, "items")) {
            const bool lock = jstr(a, "k") == "lock";
            const ui::Rect ir{sc.x, iy, sc.w, 44 * U};
            box(c, ir, over(c, ir) && !lock ? pal::panel : ui::Colour(0, 0, 0, 0.18f), lock ? pal::bad : ui::Colour(0, 0, 0, 0), std::round(2 * U));
            c.glyph(jstr(a, "icon"), ir.x + 8 * U, ir.y + 11 * U, 22 * U, lock ? pal::dim : pal::ink, lock ? pal::panel2 : pal::fl);
            c.text(ir.x + 38 * U, ir.y + 4 * U, c.fit(jstr(a, "n"), ir.w - 44 * U, 15 * U), pal::ink, 15 * U);
            c.text(ir.x + 38 * U, ir.y + 25 * U, c.fit(jstr(a, "m"), ir.w - 44 * U, 12 * U), lock ? pal::bad : pal::dim, 12 * U);
            if (over(c, ir) && c.input().pressed && !jstr(a, "id").empty() && jnum(d, "office") == jnum(d, "office_real")) {
                const std::string k2 = jstr(a, "k"), id = jstr(a, "id");
                if (k2 == "order" || k2 == "decree") act(c, w, "gov_order", {{"action", id}}, S(c, "n.ordered"));
                else if (k2 == "prop") {
                    act(c, w, "gov_propose", {{"action", id}}, S(c, "n.proposed"));
                    w.tab = "orders";
                } else if (k2 == "free") c.toast(S(c, "n.free"));
                else c.toast(jstr(a, "m"));
            }
            iy += 48 * U;
            ++idx;
        }
        c.gui().endScroll(iy);
    }
}

// --- tab 2: the zones ---------------------------------------------------------------------------
struct MapFit {
    float sx = 0, sy = 0, k = 1;
    double x0 = 0, y0 = 0;
    void to(double wx, double wy, float& px, float& py) const {
        px = sx + float((wx - x0) * k);
        py = sy + float((wy - y0) * k);
    }
    void from(float px, float py, double& wx, double& wy) const {
        wx = x0 + (px - sx) / k;
        wy = y0 + (py - sy) / k;
    }
};

void zones(Ctx& c, Win& w, const Json& d, const ui::Rect& r) {
    const float U = c.u();
    ui::Input& in = c.input();
    // LR-199: the map leaves room for the zone types under it (44 + 12) in a short body
    const float mh = std::max(120 * U, std::min(540 * U, r.h - 60 * U));
    const ui::Rect mr{r.x, r.y, 960 * U * mh / (540 * U), mh};
    box(c, {mr.x - 3 * U, mr.y - 3 * U, mr.w + 6 * U, mr.h + 6 * U}, hexC("#3b4128"), pal::fd, std::round(3 * U));
    // the ground: a soft checker of the land
    for (float yy = mr.y; yy < mr.bottom(); yy += 24 * U)
        for (float xx = mr.x; xx < mr.right(); xx += 24 * U)
            if ((int((xx - mr.x) / (24 * U)) + int((yy - mr.y) / (24 * U))) % 2)
                c.fill(xx, yy, std::min(24 * U, mr.right() - xx), std::min(24 * U, mr.bottom() - yy), hexC("#434a2e"));
    const Json& area = d["area"];
    MapFit f;
    if (area.is_array() && area.size() == 4) {
        f.x0 = area[0].get<double>(), f.y0 = area[1].get<double>();
        const double aw = std::max(1.0, area[2].get<double>() - f.x0), ah = std::max(1.0, area[3].get<double>() - f.y0);
        f.k = float(std::min(mr.w / aw, mr.h / ah));
        f.sx = mr.x + (mr.w - float(aw) * f.k) / 2;
        f.sy = mr.y + (mr.h - float(ah) * f.k) / 2;
    }
    // roads and the square
    for (const auto& rd : jarr(d, "roads")) {
        const float rw = std::max(3 * U, float(jnum(rd, "w", 3)) * f.k);
        const Json& pts = jarr(rd, "pts");
        for (std::size_t i = 1; i < pts.size(); ++i) {
            float ax, ay, bx, by;
            f.to(pts[i - 1][0].get<double>(), pts[i - 1][1].get<double>(), ax, ay);
            f.to(pts[i][0].get<double>(), pts[i][1].get<double>(), bx, by);
            const float len = std::hypot(bx - ax, by - ay);
            for (float t = 0; t <= len; t += rw * 0.5f) {
                const float px = ax + (bx - ax) * (len > 0 ? t / len : 0), py = ay + (by - ay) * (len > 0 ? t / len : 0);
                if (mr.contains(px, py)) c.fill(px - rw / 2, py - rw / 2, rw, rw, hexC("#8a7a5a"));
            }
        }
    }
    if (const Json& sq = d["square"]; sq.is_array() && sq.size() == 3 && sq[2].get<double>() > 0) {
        float px, py;
        f.to(sq[0].get<double>(), sq[1].get<double>(), px, py);
        const float rr = float(sq[2].get<double>()) * f.k;
        c.fill(px - rr, py - rr, 2 * rr, 2 * rr, hexC("#9c8a66"));
    }
    // the zones
    const Json& zs = jarr(d, "zones");
    const int zsel = w.data.value("zsel", 0);
    int hit = -1;
    double hitA = 1e18;
    for (std::size_t i = 0; i < zs.size(); ++i) {
        const Json& z = zs[i];
        float px, py;
        f.to(jnum(z, "x") - jnum(z, "hw"), jnum(z, "y") - jnum(z, "hd"), px, py);
        const ui::Rect zr{px, py, float(2 * jnum(z, "hw")) * f.k, float(2 * jnum(z, "hd")) * f.k};
        const ui::Colour col = hexC(jstr(z, "colour"));
        c.fill(zr.x, zr.y, zr.w, zr.h, col.withAlpha(0.27f));
        const float t = int(i) == zsel ? std::round(3 * U) : std::round(2 * U);
        const ui::Colour line = int(i) == zsel ? ui::Colour(1, 1, 1, 1) : col;
        c.fill(zr.x, zr.y, zr.w, t, line);
        c.fill(zr.x, zr.bottom() - t, zr.w, t, line);
        c.fill(zr.x, zr.y, t, zr.h, line);
        c.fill(zr.right() - t, zr.y, t, zr.h, line);
        if (zr.w > 60 * U && zr.h > 22 * U) {
            const std::string lb = c.fit(jstr(z, "name"), zr.w - 12 * U, 12 * U);
            c.fill(zr.x + 4 * U, zr.y + 3 * U, c.textW(lb, 12 * U) + 10 * U, c.textH(12 * U) + 2 * U, ui::Colour(0, 0, 0, 0.65f));
            c.text(zr.x + 9 * U, zr.y + 4 * U, lb, hexC("#f3ead6"), 12 * U);
        }
        const double a = zr.w * zr.h;
        if (zr.contains(in.mouseX, in.mouseY) && mr.contains(in.mouseX, in.mouseY) && a < hitA) hit = int(i), hitA = a;   // a zone on the map: any size
    }
    // painting a draft: drag on the map
    const std::string paint = w.data.value("paint", std::string());
    if (!paint.empty()) {
        std::string pcol = "#ffffff";
        for (const auto& t : jarr(d, "ztypes"))
            if (jstr(t, "id") == paint) pcol = jstr(t, "colour");
        if (in.pressed && mr.contains(in.mouseX, in.mouseY)) w.data["drag"] = {in.mouseX, in.mouseY};
        if (w.data.contains("drag")) {
            const float ax = w.data["drag"][0].get<float>(), ay = w.data["drag"][1].get<float>();
            const float bx = std::clamp(in.mouseX, mr.x, mr.right()), by = std::clamp(in.mouseY, mr.y, mr.bottom());
            const ui::Rect dr{std::min(ax, bx), std::min(ay, by), std::abs(bx - ax), std::abs(by - ay)};
            const ui::Colour col = hexC(pcol);
            c.fill(dr.x, dr.y, dr.w, dr.h, col.withAlpha(0.2f));
            for (float t = 0; t < dr.w; t += 10 * U) {   // the dashed edge
                c.fill(dr.x + t, dr.y, std::min(6 * U, dr.w - t), 3 * U, col);
                c.fill(dr.x + t, dr.bottom() - 3 * U, std::min(6 * U, dr.w - t), 3 * U, col);
            }
            for (float t = 0; t < dr.h; t += 10 * U) {
                c.fill(dr.x, dr.y + t, 3 * U, std::min(6 * U, dr.h - t), col);
                c.fill(dr.right() - 3 * U, dr.y + t, 3 * U, std::min(6 * U, dr.h - t), col);
            }
            if (in.released) {
                w.data.erase("drag");
                if (dr.w > 6 * U && dr.h > 6 * U) {
                    double wx0, wy0, wx1, wy1;
                    f.from(dr.x, dr.y, wx0, wy0);
                    f.from(dr.right(), dr.bottom(), wx1, wy1);
                    const int target = w.data.value("paint_zone", -1);
                    Json args = {{"type", paint}, {"rect", {(wx0 + wx1) / 2, (wy0 + wy1) / 2, (wx1 - wx0) / 2, (wy1 - wy0) / 2}}};
                    if (target >= 0) args["op"] = "set", args["zone"] = target;
                    else args["op"] = "new";
                    act(c, w, "gov_zone", args, S(c, "n.zone_done"));
                    w.data["paint"] = "";
                    w.data["paint_zone"] = -1;
                }
            }
        }
    } else if (hit >= 0 && in.pressed) {
        w.data["zsel"] = hit;
        w.data["note"] = "";
    }
    // the zone types under the map
    const Json& zt = jarr(d, "ztypes");
    const float ty = mr.bottom() + 12 * U, tw = (mr.w - 6 * U * float(std::max<std::size_t>(1, zt.size()) - 1)) / float(std::max<std::size_t>(1, zt.size()));
    for (std::size_t i = 0; i < zt.size(); ++i) {
        const Json& t = zt[i];
        const ui::Rect tr{mr.x + float(i) * (tw + 6 * U), ty, tw, 44 * U};
        box(c, tr, paint == jstr(t, "id") ? pal::panel2 : (over(c, tr) ? pal::panel2 : pal::panel), pal::fd, std::round(2 * U));
        c.fill(tr.x + 8 * U, tr.y + 14 * U, 16 * U, 16 * U, hexC(jstr(t, "colour")));
        c.text(tr.x + 32 * U, tr.y + 4 * U, c.fit(jstr(t, "n"), tr.w - 38 * U, 15 * U), pal::ink, 15 * U);
        const std::string k = jstr(t, "k");
        c.text(tr.x + 32 * U, tr.y + 24 * U, c.fit(jstr(t, "mode"), tr.w - 38 * U, 11 * U), k == "lock" ? pal::bad : jflag(t, "draw") ? pal::good : pal::dim, 11 * U);
        if (clicked(c, tr)) {
            if (k == "lock") {
                w.data["note"] = jstr(t, "why");
            } else {
                w.data["paint"] = jstr(t, "id");
                w.data["paint_zone"] = -1;
                w.data["note"] = S(c, jflag(t, "draw") ? "n.paint" : "n.paint_prop", {{"type", jstr(t, "n")}});
            }
        }
    }
    // the zone picked, right
    const float x = mr.right() + 22 * U, pw = r.right() - x;
    float y = r.y;
    label(c, x, y, S(c, "h.zone"));
    y += 22 * U;
    if (zsel >= 0 && zsel < int(zs.size())) {
        const Json& z = zs[std::size_t(zsel)];
        c.fill(x, y + 6 * U, 18 * U, 18 * U, hexC(jstr(z, "colour")));
        y = [&] {
            float yy = y;
            for (const auto& row : c.wrap(jstr(z, "name"), pw - 30 * U, 26 * U)) {
                c.head(x + 28 * U, yy, row, pal::ink, 26 * U);
                yy += 30 * U;
            }
            return yy;
        }() + 6 * U;
        const std::pair<std::string, std::string> rows[] = {{S(c, "z.type"), jstr(z, "tname")}, {S(c, "z.owner"), jstr(z, "owner")},
                                                            {S(c, "z.area"), jstr(z, "area")}, {S(c, "z.now"), jstr(z, "use")}};
        for (const auto& [k, v] : rows) {
            c.text(x, y, k, pal::dim, 16 * U);
            c.text(x + 100 * U, y, c.fit(v, pw - 100 * U, 16 * U), pal::ink, 16 * U);
            y += 24 * U;
        }
        y += 8 * U;
        const std::string k = jstr(z, "k");
        const ui::Colour rc = kindCol(k);
        const auto why = c.wrap(jstr(z, "why"), pw - 30 * U, 14 * U);
        const float bh = 64 * U + float(why.size()) * 18 * U;
        c.fill(x, y, pw, bh, pal::panel2);
        c.fill(x, y, 4 * U, bh, rc);
        c.text(x + 14 * U, y + 8 * U, S(c, "z.your_right"), pal::dim, 15 * U);
        c.glyph(k == "lock" ? "lock" : k == "prop" ? "talk" : "check", x + 14 * U, y + 32 * U, 20 * U, rc, pal::panel2);
        c.text(x + 42 * U, y + 32 * U, c.fit(jstr(z, "right"), pw - 50 * U, 18 * U), rc, 18 * U);
        float yy = y + 58 * U;
        for (const auto& row : why) {
            c.text(x + 14 * U, yy, row, pal::dim, 14 * U);
            yy += 18 * U;
        }
        y += bh + 10 * U;
        const ui::Rect btn{x, y, pw, 44 * U};
        if (flatButton(c, btn, jstr(z, "btn"), k != "lock", 17)) {
            const int zi = int(jnum(z, "i"));
            if (k == "lock") act(c, w, "gov_propose", {{"action", "fields"}}, S(c, "n.suit"));
            else if (jflag(z, "building")) w.data["note"] = S(c, k == "free" ? "n.build_own" : "n.building");
            else {
                w.data["paint"] = jstr(z, "type");
                w.data["paint_zone"] = zi;
                w.data["note"] = S(c, k == "prop" ? "n.redraw_prop" : "n.redraw");
            }
        }
        y += 54 * U;
    }
    y = wrapText(c, x, y, pw, w.data.value("note", std::string()), pal::warn, 15 * U, 19 * U);
    // the legend, bottom
    float ly = r.bottom() - float(zt.size()) * 20 * U;
    for (const auto& t : zt) {
        c.fill(x, ly + 4 * U, 10 * U, 10 * U, hexC(jstr(t, "colour")));
        c.text(x + 18 * U, ly, jstr(t, "n") + " — " + S(c, "zones_n", {{"n", std::to_string(int(jnum(t, "count")))}}), pal::dim, 14 * U);
        ly += 20 * U;
    }
}

// --- tab 3: orders and proposals ----------------------------------------------------------------
void orders(Ctx& c, Win& w, const Json& d, const ui::Rect& r) {
    const float U = c.u();
    const float pw = 560 * U, gap = 24 * U, lw = r.w - pw - gap;
    float x = r.x, y = r.y;
    label(c, x, y, S(c, "h.orders"));
    y += 24 * U;
    for (const auto& o : jarr(d, "orders")) {
        if (y > r.y + 220 * U) break;
        c.fill(x, y, lw, 48 * U, pal::panel2);
        c.glyph(jstr(o, "icon"), x + 12 * U, y + 12 * U, 24 * U, pal::ink, pal::fl);
        c.text(x + 48 * U, y + 4 * U, c.fit(jstr(o, "n"), lw - 200 * U, 17 * U), pal::ink, 17 * U);
        c.text(x + 48 * U, y + 26 * U, c.fit(jstr(o, "by"), lw - 200 * U, 14 * U), pal::dim, 14 * U);
        const std::string due = jstr(o, "due");
        c.text(x + lw - 12 * U - c.textW(due, 12 * U), y + 8 * U, due, pal::dim, 12 * U);
        const ui::Rect pb{x + lw - 152 * U, y + 28 * U, 140 * U, 6 * U};
        c.fill(pb.x, pb.y, pb.w, pb.h, ui::Colour(0, 0, 0, 0.4f));
        c.fill(pb.x, pb.y, std::round(pb.w * float(jnum(o, "pct"))), pb.h, pal::good);
        y += 56 * U;
    }
    if (!jstr(d, "no_orders").empty()) {
        c.text(x + 12 * U, y, jstr(d, "no_orders"), pal::dim, 15 * U);
        y += 28 * U;
    }
    y += 10 * U;
    label(c, x, y, S(c, "h.props"));
    y += 24 * U;
    const Json& ps = jarr(d, "props");
    long long psel = w.data.value("psel", 0LL);
    const Json* sel = nullptr;
    for (const auto& p : ps)
        if (jid(p, "id") == psel) sel = &p;
    if (!sel && !ps.empty()) sel = &ps[0], psel = jid(ps[0], "id");
    const ui::Rect sc = c.gui().beginScroll(ui::widgetId("st.props"), {x, y, lw, r.bottom() - y});
    float yy = sc.y;
    for (const auto& p : ps) {
        const bool on = jid(p, "id") == psel;
        const ui::Rect pr{sc.x, yy, sc.w, 52 * U};
        if (on) c.fill(pr.x, pr.y, pr.w, pr.h, pal::panel2);
        if (on) c.fill(pr.x, pr.y, 4 * U, pr.h, pal::acc);
        const float tw = pr.w - 270 * U;
        c.text(pr.x + 14 * U, pr.y + 5 * U, c.fit(jstr(p, "n"), tw, 17 * U), pal::ink, 17 * U);
        c.text(pr.x + 14 * U, pr.y + 28 * U, c.fit(jstr(p, "by") + " → " + jstr(p, "to"), tw, 14 * U), pal::dim, 14 * U);
        const ui::Rect vb{pr.right() - 250 * U, pr.y + 12 * U, 160 * U, 10 * U};
        c.fill(vb.x, vb.y, vb.w, vb.h, pal::fd);
        const float iw = vb.w - 4 * U, yw = std::round(iw * float(jnum(p, "yes"))), uw = std::round(iw * float(jnum(p, "und")));
        c.fill(vb.x + 2 * U, vb.y + 2 * U, yw, vb.h - 4 * U, pal::good);
        c.fill(vb.x + 2 * U + yw, vb.y + 2 * U, uw, vb.h - 4 * U, pal::dim);
        c.fill(vb.x + 2 * U + yw + uw, vb.y + 2 * U, iw - yw - uw, vb.h - 4 * U, pal::bad);
        c.text(vb.x, vb.y + 14 * U, c.fit(jstr(p, "due"), 170 * U, 11 * U), pal::dim, 11 * U);
        const std::string st = jstr(p, "state");
        const std::string ch = st == "passed" ? "✓" : st == "open" ? std::to_string(int(jnum(p, "ch"))) + "%" : "✕";
        const ui::Colour cc = st == "passed" ? pal::good : st != "open" ? pal::bad : jnum(p, "ch") >= 50 ? pal::good : pal::warn;
        c.text(pr.right() - 12 * U - c.textW(ch, 18 * U), pr.y + 14 * U, ch, cc, 18 * U);
        if (c.gui().selectable(ui::widgetId("st.prop", int(jid(p, "id"))), pr, on)) w.data["psel"] = jid(p, "id");
        yy += 56 * U;
    }
    if (ps.empty()) {
        c.text(sc.x + 12 * U, yy, S(c, "no_props"), pal::dim, 15 * U);
        yy += 24 * U;
    }
    c.gui().endScroll(yy);
    // the one picked
    const ui::Rect pr{r.right() - pw, r.y, pw, r.h};
    box(c, pr, pal::panel2, pal::fd, std::round(3 * U));
    if (!sel) {
        wrapText(c, pr.x + 16 * U, pr.y + 16 * U, pw - 32 * U, S(c, "props_tip"), pal::dim, 15 * U, 20 * U);
        return;
    }
    const Json& p = *sel;
    x = pr.x + 16 * U;
    y = pr.y + 14 * U;
    const float iw = pw - 32 * U;
    for (const auto& row : c.wrap(jstr(p, "n"), iw, 24 * U)) {
        c.head(x, y, row, pal::ink, 24 * U);
        y += 28 * U;
    }
    c.text(x, y, c.fit(jstr(p, "by") + " → " + jstr(p, "to") + " · " + jstr(p, "due"), iw, 15 * U), pal::dim, 15 * U);
    y += 28 * U;
    const std::string st = jstr(p, "state");
    const std::string big = st == "open" ? std::to_string(int(jnum(p, "ch"))) + "%" : S(c, "state_short." + st);
    const ui::Colour bc = st == "passed" ? pal::good : st != "open" ? pal::bad : jnum(p, "ch") >= 50 ? pal::good : pal::warn;
    c.text(x, y, big, bc, 36 * U);
    if (st == "open") c.text(x + c.textW(big, 36 * U) + 10 * U, y + 18 * U, S(c, "chance"), pal::dim, 15 * U);
    y += 50 * U;
    for (const auto& f : jarr(p, "factors")) {
        c.text(x, y, c.fit(jstr(f, "n"), iw - 60 * U, 15 * U), pal::ink, 15 * U);
        const std::string v = jstr(f, "v");
        c.text(x + iw - c.textW(v, 15 * U), y, v, jflag(f, "good") ? pal::good : pal::bad, 15 * U);
        y += 21 * U;
        for (float dx = 0; dx < iw; dx += 6 * U) c.fill(x + dx, y - 2 * U, 3 * U, std::max(1.0f, U), pal::dim.withAlpha(0.3f));
    }
    y += 8 * U;
    label(c, x, y, S(c, "h.votes"));
    y += 22 * U;
    const float btnY = pr.bottom() - 14 * U - 38 * U;
    for (const auto& v : jarr(p, "votes")) {
        if (y + 22 * U > btnY - 6 * U) break;
        const int s = int(jnum(v, "s"));
        c.glyph(s > 0 ? "check" : s < 0 ? "cross" : "eye", x, y + 1 * U, 18 * U, s > 0 ? pal::good : s < 0 ? pal::bad : pal::dim,
                s > 0 ? pal::good : s < 0 ? pal::bad : pal::panel2);
        c.text(x + 28 * U, y, c.fit(jstr(v, "n"), 170 * U, 15 * U), pal::ink, 15 * U);
        c.text(x + 206 * U, y, c.fit(jstr(v, "why"), iw - 206 * U, 15 * U), pal::dim, 15 * U);
        y += 22 * U;
    }
    if (st != "open") return;
    std::vector<std::pair<std::string, int>> btns;   // label, what
    if (jflag(p, "mine")) {
        btns = {{S(c, "b.agitate", {{"n", std::to_string(int(jnum(d["cost"], "agitate")))}}), 1},
                {S(c, "b.gift", {{"n", std::to_string(int(jnum(d["cost"], "gift")))}}), 2},
                {S(c, "b.withdraw"), 3}};
    } else if (jflag(p, "can_vote")) {
        btns = {{S(c, "b.yes"), 4}, {S(c, "b.no"), 5}};
    } else c.text(x, btnY + 10 * U, S(c, "not_voter"), pal::dim, 14 * U);
    const float bw = (iw - 6 * U * float(btns.size() > 0 ? btns.size() - 1 : 0)) / float(std::max<std::size_t>(1, btns.size()));
    for (std::size_t i = 0; i < btns.size(); ++i) {
        const auto& [lb, k] = btns[i];
        const bool prim = k == 1 || (k == 4 && jnum(p, "my_vote") > 0) || (k == 5 && jnum(p, "my_vote") < 0);
        if (flatButton(c, {x + float(i) * (bw + 6 * U), btnY, bw, 38 * U}, lb, prim)) {
            const long long id = jid(p, "id");
            if (k == 1) act(c, w, "gov_agitate", {{"proposal", id}}, S(c, "n.agitated"));
            else if (k == 2) act(c, w, "gov_gift", {{"proposal", id}}, S(c, "n.gifted"));
            else if (k == 3) act(c, w, "gov_withdraw", {{"proposal", id}});
            else act(c, w, "gov_vote", {{"proposal", id}, {"yes", k == 4}}, S(c, "n.voted"));
        }
    }
}

// --- tab 4: the build by blueprints ---------------------------------------------------------------
void build(Ctx& c, Win& w, const Json& d, const ui::Rect& r) {
    const float U = c.u();
    const Json& B = d["build"];
    const Json& bps = jarr(B, "bps");
    float x = r.x, y = r.y;
    const float lw = 270 * U, gw = 504 * U, gap = 24 * U;
    label(c, x, y, S(c, "h.bp"));
    y += 22 * U;
    const int bi = w.data.value("bp", 0);
    for (std::size_t i = 0; i < bps.size(); ++i) {
        const Json& b = bps[i];
        const auto req = c.wrap(jstr(b, "req"), lw - 24 * U, 13 * U);
        const float h = 30 * U + float(std::min<std::size_t>(req.size(), 2)) * 16 * U;
        const ui::Rect br{x, y, lw, h};
        const bool on = int(i) == bi;
        if (on) c.fill(br.x, br.y, br.w, br.h, pal::panel2), c.fill(br.x, br.y, 4 * U, br.h, pal::acc);
        c.text(br.x + 12 * U, br.y + 5 * U, c.fit(jstr(b, "n"), lw - 20 * U, 17 * U), pal::ink, 17 * U);
        for (std::size_t k = 0; k < req.size() && k < 2; ++k) c.text(br.x + 12 * U, br.y + 28 * U + float(k) * 16 * U, req[k], pal::dim, 13 * U);
        if (clicked(c, br) && !on) {
            w.data["bp"] = int(i);
            w.data["placed"] = b.value("preset", Json::object());
            fetchRoom(c, w);
        }
        y += h + 6 * U;
    }
    wrapText(c, x, r.bottom() - 80 * U, lw, S(c, "no_buildings"), pal::dim, 14 * U, 19 * U);
    // the sketch
    const Json& grid = jarr(B, "grid");
    const int GW = grid.size() > 0 ? grid[0].get<int>() : 12, GH = grid.size() > 1 ? grid[1].get<int>() : 9;
    const float cs = std::floor(gw / float(GW));
    const ui::Rect gr{r.x + lw + gap, r.y, cs * float(GW), cs * float(GH)};
    box(c, {gr.x - 3 * U, gr.y - 3 * U, gr.w + 6 * U, gr.h + 6 * U}, hexC("#3b4128"), pal::fd, std::round(3 * U));
    const int door = int(jnum(B, "door", -1)), win = int(jnum(B, "window", -1));
    const Json& stg = jarr(B, "stages");   // mark, base, walls, roof, furnish: the walls of the household's plan
    const double wallPct = stg.size() > 2 ? jnum(stg[2], "pct") : 0.0;
    // the ring of walls in order round the room: how much of it stands
    std::vector<int> ring;
    for (int xx = 0; xx < GW; ++xx) ring.push_back(xx);
    for (int yy = 1; yy < GH; ++yy) ring.push_back(yy * GW + GW - 1);
    for (int xx = GW - 2; xx >= 0; --xx) ring.push_back((GH - 1) * GW + xx);
    for (int yy = GH - 2; yy > 0; --yy) ring.push_back(yy * GW);
    Json placed = w.data.value("placed", Json::object());
    const std::string tool = w.data.value("tool", std::string("bed"));
    std::map<std::string, std::string> icons;
    for (const auto& f : jarr(B, "furn")) icons[jstr(f, "id")] = jstr(f, "icon");
    const ui::Colour floor1 = pal::panel2.lerp(hexC("#8a6a48"), 0.35f), floor2 = pal::panel2.lerp(hexC("#8a6a48"), 0.22f);
    const ui::Colour wallC = pal::fl.lerp(pal::fd, 0.35f);
    bool changed = false;
    for (int i = 0; i < GW * GH; ++i) {
        const int cx = i % GW, cy = i / GW;
        const ui::Rect cr{gr.x + float(cx) * cs, gr.y + float(cy) * cs, cs, cs};
        const bool wall = cx == 0 || cy == 0 || cx == GW - 1 || cy == GH - 1;
        if (wall) {
            const auto at = std::find(ring.begin(), ring.end(), i) - ring.begin();
            const bool built = double(at) < double(ring.size()) * wallPct;
            if (i == door) c.fill(cr.x, cr.y, cr.w, cr.h, floor2);
            else if (built) {
                c.fill(cr.x, cr.y, cr.w, cr.h, wallC.lerp(pal::fd, 0.4f));
                c.fill(cr.x + U, cr.y + U, cr.w - 2 * U, cr.h - 2 * U, wallC);
            } else
                for (float t = 0; t < cs; t += 8 * U) {   // a dashed outline: not raised yet
                    c.fill(cr.x + t, cr.y, std::min(4 * U, cs - t), 2 * U, wallC);
                    c.fill(cr.x + t, cr.bottom() - 2 * U, std::min(4 * U, cs - t), 2 * U, wallC);
                }
            if (i == win) c.fill(cr.x + cs * 0.3f, cr.y + cs * 0.35f, cs * 0.4f, cs * 0.3f, pal::magic.withAlpha(0.7f));
            continue;
        }
        c.fill(cr.x, cr.y, cr.w, cr.h, (cx + cy) % 2 ? floor1 : floor2);
        const std::string key = std::to_string(i);
        if (placed.contains(key) && placed[key].is_string()) {
            const std::string ic = icons[placed[key].get<std::string>()];
            c.glyph(ic, cr.x + (cs - 30 * U) / 2, cr.y + (cs - 30 * U) / 2, 30 * U, hexC("#1a120d"), pal::acc);
        }
        if (over(c, cr)) c.fill(cr.x, cr.y, cr.w, cr.h, ui::Colour(1, 1, 1, 0.08f));
        if (clicked(c, cr)) {
            if (placed.contains(key) && placed[key] == tool) placed.erase(key);
            else placed[key] = tool;
            changed = true;
        }
    }
    if (changed) {
        w.data["placed"] = placed;
        fetchRoom(c, w);
    }
    // the furniture to put
    float fx = gr.x, fy = gr.bottom() + 12 * U;
    for (const auto& f : jarr(B, "furn")) {
        const std::string id = jstr(f, "id"), n = jstr(f, "n");
        const float bw = 20 * U + 22 * U + c.textW(n, 14 * U);
        if (fx + bw > gr.right()) fx = gr.x, fy += 34 * U;
        const ui::Rect fr{fx, fy, bw, 30 * U};
        const bool on = id == tool;
        box(c, fr, on ? pal::acc : pal::panel2, pal::fd, std::round(2 * U));
        c.glyph(jstr(f, "icon"), fr.x + 6 * U, fr.y + 5 * U, 20 * U, on ? pal::onAcc : pal::ink, on ? pal::fd : pal::fl);
        c.text(fr.x + 32 * U, fr.y + 6 * U, n, on ? pal::onAcc : pal::ink, 14 * U);
        if (clicked(c, fr)) w.data["tool"] = id;
        fx += bw + 4 * U;
    }
    wrapText(c, gr.x, fy + 40 * U, gr.w, S(c, "place_hint"), pal::dim, 13 * U, 17 * U);   // LR-197: within the plan's width
    // what it reads as, right
    x = gr.right() + gap;
    const float pw = r.right() - x;
    y = r.y;
    if (!w.data.contains("room")) fetchRoom(c, w);
    const Json& room = w.data["room"];
    const bool match = jflag(room, "match");
    {
        const auto drows = c.wrap(jstr(room, "d"), pw - 28 * U, 15 * U);
        const float h = 74 * U + float(drows.size()) * 19 * U;
        box(c, {x, y, pw, h}, pal::panel2, match ? pal::good : pal::fd, std::round(3 * U));
        c.text(x + 14 * U, y + 10 * U, S(c, "recognised"), pal::dim, 14 * U);
        c.head(x + 14 * U, y + 30 * U, c.fitHead(jstr(room, "name"), pw - 28 * U, 28 * U), match ? pal::good : jflag(room, "purpose") ? pal::ink : pal::warn, 28 * U);
        float yy = y + 66 * U;
        for (const auto& row : drows) c.text(x + 14 * U, yy, row, pal::dim, 15 * U), yy += 19 * U;
        y += h + 12 * U;
    }
    label(c, x, y, S(c, "h.reqs"));
    y += 22 * U;
    for (const auto& q : jarr(room, "reqs")) {
        const bool good = jflag(q, "good");
        const ui::Colour col = good ? pal::good : pal::bad;
        c.glyph(good ? "check" : "cross", x, y + 2 * U, 18 * U, col, col);
        c.text(x + 26 * U, y, c.fit(jstr(q, "n"), pw - 70 * U, 16 * U), col, 16 * U);
        const std::string v = std::to_string(int(jnum(q, "v")));
        c.text(x + pw - c.textW(v, 13 * U), y + 2 * U, v, col, 13 * U);
        y += 24 * U;
    }
    y += 8 * U;
    label(c, x, y, S(c, "h.quality"));
    y += 22 * U;
    for (const auto& q : jarr(room, "quality")) {
        const int g = int(jnum(q, "good"));
        c.text(x, y, jstr(q, "n"), pal::ink, 15 * U);
        const std::string v = jstr(q, "v");
        c.text(x + pw - c.textW(v, 15 * U), y, v, g > 0 ? pal::good : g < 0 ? pal::bad : pal::warn, 15 * U);
        y += 22 * U;
    }
    y += 8 * U;
    label(c, x, y, S(c, "h.raise"));
    y += 22 * U;
    for (const auto& s : jarr(B, "stages")) {
        c.text(x, y, c.fit(jstr(s, "n"), 100 * U, 15 * U), pal::ink, 15 * U);
        bar(c, {x + 108 * U, y + 4 * U, pw - 160 * U, 10 * U}, jnum(s, "pct"), pal::good);
        const std::string v = std::to_string(int(std::lround(jnum(s, "pct") * 100))) + "%";
        c.text(x + pw - c.textW(v, 12 * U), y + 2 * U, v, pal::ink, 12 * U);
        y += 22 * U;
    }
    y += 6 * U;
    wrapText(c, x, y, pw, jstr(B, "builders"), pal::dim, 14 * U, 18 * U);
}

void render(Ctx& c, Win& w, const ui::Rect& body) {
    const float U = c.u();
    const Json d = w.data.value("d", Json());
    if (!d.is_object()) {
        c.parchLines(body.x, body.y, body.w, {S(c, "none")}, 16 * U);
        return;
    }
    headRow(c, w, d, {body.x, body.y, body.w, 42 * U});
    const float top = body.y + 54 * U;
    c.fill(body.x, top - 6 * U, body.w, std::round(3 * U), pal::fd);
    // the tabs column
    const ui::Rect tc{body.x, top, 76 * U, body.bottom() - top};
    c.fill(tc.x, tc.y, tc.w, tc.h, ui::Colour(0, 0, 0, 0.14f));
    c.fill(tc.right(), tc.y, std::round(3 * U), tc.h, pal::fd);
    for (int i = 0; i < 5; ++i) {
        const bool on = w.tab == kTabs[i][0];
        const ui::Rect b{tc.x + 10 * U, tc.y + 16 * U + float(i) * 62 * U, 56 * U, 56 * U};
        box(c, b, on ? pal::acc : pal::panel, pal::fd, std::round(3 * U));
        c.fill(b.x + 3 * U, b.y + 3 * U, b.w - 6 * U, std::round(2 * U), on ? pal::acc : pal::fl);
        c.glyph(kTabs[i][1], b.x + 12 * U, b.y + 12 * U, 32 * U, on ? pal::onAcc : pal::ink, on ? pal::fd : pal::fl);
        if (over(c, b)) {
            c.fill(b.x, b.y, b.w, b.h, ui::Colour(1, 1, 1, 0.1f));
            const std::string tip = S(c, std::string("tab.") + kTabs[i][0]) + " [" + std::to_string(i + 1) + "]";
            const float tw = c.textW(tip, 14 * U) + 16 * U;
            c.fill(b.right() + 8 * U, b.y + 14 * U, tw, 26 * U, pal::fd);
            c.text(b.right() + 16 * U, b.y + 18 * U, tip, pal::ink, 14 * U);
        }
        if (clicked(c, b)) w.tab = kTabs[i][0], w.data["note"] = "";
    }
    const ui::Rect content{tc.right() + 22 * U, top + 14 * U, body.right() - tc.right() - 30 * U, body.bottom() - top - 22 * U};
    if (w.tab == "rights") rights(c, w, d, content);
    else if (w.tab == "zones") zones(c, w, d, content);
    else if (w.tab == "orders") orders(c, w, d, content);
    else if (w.tab == "build") build(c, w, d, content);
    else overview(c, w, d, content);
}

} // namespace

void openSettle(Ctx& c, Screens& s) {
    auto w = std::make_unique<Win>();
    w->id = "settle";
    w->title = c.L("ui2d.screen.settle");
    w->place = {210, 120, 1500, 840};
    w->tab = "overview";
    w->data = {{"office", -1}, {"zsel", 0}, {"bp", 0}, {"tool", "bed"}, {"note", ""}, {"paint", ""}, {"paint_zone", -1}};
    fetch(c, *w);
    const Json& bps = w->data["d"].is_object() ? w->data["d"]["build"]["bps"] : Json();
    w->data["placed"] = bps.is_array() && !bps.empty() ? bps[0].value("preset", Json::object()) : Json::object();
    w->render = [](Ctx& c, Win& w, const ui::Rect& body) { render(c, w, body); };
    w->onPoll = [](Ctx& c, Win& w) {
        if (now() - jnum(w.data, "at") > 3000 && !w.data.contains("drag")) fetch(c, w);
    };
    w->onKey = [](Ctx&, Win& w, SDL_Scancode sc) {
        if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_5) {
            w.tab = kTabs[sc - SDL_SCANCODE_1][0];
            return true;
        }
        return false;
    };
    (void)s;
    s.push(std::move(w));
}

} // namespace game2d

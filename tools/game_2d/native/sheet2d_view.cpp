// The character sheet (C) in the 2D window. LR-187 (LR-177 stage 2): the hero sheet of the
// design gdd/ui/client_2d/design_v2/Hero.dc.html: state (the body, the stamina and why its cap
// is lower, the qualities, the states, the gods), gear (the places round the figure, the bag,
// the chosen thing), skills and traits (and the blood), ties; and the chronicle. < > or , .
// page through the people, 1..5 the tabs.
// Data: /api/sheet?id= (src/client2d/sheet2d.cpp), refreshed while open.
#include <algorithm>
#include <cmath>
#include <regex>
#include <set>

#include "native/ctx2d.hpp"

namespace game2d {

namespace {

double now() { return double(SDL_GetTicks()); }
int pct(double v) { return int(std::lround(std::clamp(v, 0.0, 1.0) * 100)); }

// the people one pages through: the humans, by household then age
std::vector<long long> ring(Ctx& c) {
    std::vector<const Json*> hs;
    for (const Json& p : c.peopleList())
        if (jstr(p, "sp").empty()) hs.push_back(&p);
    std::stable_sort(hs.begin(), hs.end(), [](const Json* a, const Json* b) {
        const std::string fa = jstr(*a, "fam"), fb = jstr(*b, "fam");
        if (fa != fb) return fa < fb;
        return jnum(*a, "age") > jnum(*b, "age");
    });
    std::vector<long long> out;
    for (const Json* p : hs) out.push_back(jid(*p, "id"));
    return out;
}

void load(Ctx& c, Win& w) {
    const long long id = w.data["id"].get<long long>();
    w.data["at"] = now();
    const Json d = c.get("/api/sheet?id=" + std::to_string(id));
    if (!d.is_object()) return;
    // a need's trend: compared with the last read
    Json& prev = w.data["prevNeeds"];
    Json& trend = w.data["trend"];
    const Json ov = d.value("overview", Json::object());
    for (const auto& n : jarr(ov, "needs")) {
        const std::string nid = jstr(n, "id");
        const double v = jnum(n, "v");
        if (prev.contains(nid) && std::abs(v - prev[nid].get<double>()) >= 0.005) trend[nid] = v > prev[nid].get<double>() ? 1 : -1;
        prev[nid] = v;
    }
    w.data["d"] = d;
}

void setPerson(Ctx& c, Win& w, long long id) {
    if (w.data.value("id", -1LL) == id) return;
    w.data["id"] = id;
    w.data["d"] = Json();
    w.data["prevNeeds"] = Json::object();
    w.data["trend"] = Json::object();
    w.data["relSel"] = -1;
    w.data["thing"] = "";
    load(c, w);
}

void step(Ctx& c, Win& w, int dir) {
    const auto r = ring(c);
    if (r.empty()) return;
    const auto it = std::find(r.begin(), r.end(), w.data["id"].get<long long>());
    const int i = it == r.end() ? 0 : int(it - r.begin());
    setPerson(c, w, r[std::size_t((i + dir + int(r.size())) % int(r.size()))]);
}

// A column that flows down a scrolled box: headings, bars, lines, chips.
struct Flow {
    Ctx& c;
    float x, y, w;
    float U;
    void head(const std::string& h) {
        y += 4 * U;
        c.text(x, y, h, pal::gold, 16 * U, true);
        c.fill(x, y + 19 * U, w, c.pixel(), pal::bronze.withAlpha(0.6f));
        y += 26 * U;
    }
    // LR-137: an icon, the name, ten pips, the number on the right
    void stat(const std::string& icon, const std::string& name, double v, const ui::Colour& col, const std::string& right) {
        const float is = c.iconSize(), rowH = std::max(is, 20 * U), p = c.pixel();
        const float pw = 10 * 4 * p + 2 * p, nw = 34 * U;
        if (!icon.empty()) c.icon(icon, x, y + (rowH - is) / 2);
        const float tx = x + is + 6 * U;
        c.text(tx, y + (rowH - c.textH(16 * U)) / 2, c.fit(name, w - (tx - x) - pw - nw - 6 * U, 16 * U), pal::text, 16 * U);
        c.pips(x + w - nw - pw, y + (rowH - 5 * p) / 2, 10, v, col);
        c.text(x + w - c.textW(right, 16 * U), y + (rowH - c.textH(16 * U)) / 2, right, pal::dim, 16 * U);
        y += rowH + 4 * U;
    }
    void bar(const std::string& name, double v, const ui::Colour& col, const std::string& right, bool signedBar = false) {
        const float px = 13 * U, lw = std::min(140 * U, w * 0.42f);
        c.text(x, y, c.fit(name, lw - 4 * U, px), pal::text, px);
        const ui::Rect r{x + lw, y + 3 * U, w - lw - 46 * U, 10 * U};
        if (signedBar) {
            c.fill(r.x, r.y, r.w, r.h, pal::leatherD);
            const float mid = r.x + r.w / 2, len = float(std::min(1.0, std::abs(v))) * r.w / 2;
            c.fill(v >= 0 ? mid : mid - len, r.y, len, r.h, v >= 0 ? pal::good : pal::bad);
            c.frame(r.x, r.y, r.w, r.h, pal::out, 1);
        } else c.gauge(r, v, col);
        c.text(x + w - c.textW(right, px), y, right, pal::dim, px);
        y += 19 * U;
    }
    void lines(const std::vector<std::string>& ls, float px = 13) { y += c.parchLines(x, y, w, ls, px * U) + 6 * U; }
    void chips(const std::vector<std::string>& items) {
        if (!items.empty()) y += c.chips(x, y, w, items) + 6 * U;
    }
};

// an inset box with a scrolled flow inside; draw fills it
template <class F>
void box(Ctx& c, const ui::Rect& r, const char* id, int index, F&& draw) {
    const float U = c.u();
    c.well(r);
    ui::Ui& g = c.gui();
    const ui::Rect in = g.beginScroll(ui::widgetId(id, index), r.inset(8 * U));
    Flow f{c, in.x, in.y, in.w, U};
    draw(f);
    g.endScroll(f.y);
}

std::string S(Ctx& c, const std::string& k, const std::map<std::string, std::string>& a = {}) { return c.L("ui2d.sheet." + k, a); }

std::string memLine(Ctx& c, const Json& m) {
    std::vector<std::string> tail;
    if (jstr(m, "src") != "seen" && !jstr(m, "src").empty()) tail.push_back(S(c, "src." + jstr(m, "src")));
    if (jnum(m, "conf", 1) < 0.99) tail.push_back(S(c, "believes", {{"n", std::to_string(pct(jnum(m, "conf", 1)))}}));
    const double v = jnum(m, "v");
    std::string s = std::string(v > 0.05 ? "+ " : v < -0.05 ? "- " : "· ") + c.L("ui2d.day", {{"n", std::to_string(int(jnum(m, "day")) + 1)}}) + " " +
                    jstr(m, "t") + "  " + jstr(m, "text");
    if (!tail.empty()) {
        s += " (";
        for (std::size_t i = 0; i < tail.size(); ++i) s += (i ? ", " : "") + tail[i];
        s += ")";
    }
    return s;
}

// --- the pages ------------------------------------------------------------------------------
// LR-187 (LR-177 stage 2): the hero sheet of the design Hero.dc.html: four pages (state, gear,
// skills and traits, ties) and the chronicle; the theme's tokens (pal::panel..magic), the accent
// caps labels, dark wells and bars. The places and sets come from content/ui/hero.json through
// the "hero" block of /api/sheet.

bool over(Ctx& c, const ui::Rect& r) { c.layoutHit(r); return r.contains(c.input().mouseX, c.input().mouseY); }
bool clicked(Ctx& c, const ui::Rect& r) { return c.input().pressed && over(c, r); }
float B(Ctx& c, float n) { return std::max(1.0f, std::round(n * c.u())); }

// a box with an outline of `t`
void boxed(Ctx& c, const ui::Rect& r, const ui::Colour& fillC, const ui::Colour& line, float t) {
    if (fillC.a <= 0) {   // an outline only
        c.frame(r.x, r.y, r.w, r.h, line, t);
        return;
    }
    c.fill(r.x, r.y, r.w, r.h, line);
    c.fill(r.x + t, r.y + t, r.w - 2 * t, r.h - 2 * t, fillC);
}

// the design's section label: accent caps, a thin line, an optional right part in ink
void label(Ctx& c, float x, float y, float w, const std::string& s, const std::string& right = "") {
    const float U = c.u();
    c.text(x, y, s, pal::acc, 13 * U);
    const float lx = x + c.textW(s, 13 * U) + 8 * U;
    const float rw = right.empty() ? 0 : c.textW(right, 13 * U) + 8 * U;
    if (x + w - rw > lx) c.fill(lx, y + c.textH(13 * U) / 2, x + w - rw - lx, B(c, 2), pal::fl.withAlpha(0.5f));
    if (!right.empty()) c.text(x + w - rw + 8 * U, y, right, pal::text, 13 * U);
}

// a dark well bar with the theme's dark outline
void well(Ctx& c, const ui::Rect& r) {
    const float b = B(c, 2);
    c.fill(r.x, r.y, r.w, r.h, pal::fd);
    c.fill(r.x + b, r.y + b, r.w - 2 * b, r.h - 2 * b, ui::Colour(0, 0, 0, 0.4f));
}
void bar(Ctx& c, const ui::Rect& r, double v, const ui::Colour& col) {
    well(c, r);
    const float b = B(c, 2);
    c.fill(r.x + b, r.y + b, std::round((r.w - 2 * b) * float(std::clamp(v, 0.0, 1.0))), r.h - 2 * b, col);
}
// a bar from the middle: -1..1
void midBar(Ctx& c, const ui::Rect& r, double v, const ui::Colour& col) {
    well(c, r);
    const float b = B(c, 2), mid = r.x + r.w / 2, len = std::round(float(std::min(1.0, std::abs(v))) * (r.w / 2 - b));
    c.fill(v >= 0 ? mid : mid - len, r.y + b, len, r.h - 2 * b, col);
    c.fill(mid - B(c, 1), r.y - 4 * c.u(), B(c, 2), r.h + 8 * c.u(), pal::dim);
}

float wrapText(Ctx& c, float x, float y, float w, const std::string& s, const ui::Colour& col, float px, float lineH) {
    for (const auto& row : c.wrap(s, w, px)) {
        c.text(x, y, row, col, px);
        y += lineH;
    }
    return y;
}

bool flatButton(Ctx& c, const ui::Rect& r, const std::string& s, bool primary, float px = 15) {
    const float U = c.u();
    boxed(c, r, primary ? pal::acc : (over(c, r) ? pal::panel2 : ui::Colour(0, 0, 0, 0)), pal::fd, B(c, 2));
    c.textC(r.x + r.w / 2, r.y + (r.h - c.textH(px * U)) / 2, c.fit(s, r.w - 8 * U, px * U), primary ? pal::onAcc : pal::text, px * U);
    return clicked(c, r);
}

// the design's health tone: < 40 bad, < 60 warn, < 90 acc2, else good
ui::Colour hc(double v) { return v < 0.4 ? pal::bad : v < 0.6 ? pal::warn : v < 0.9 ? pal::acc2 : pal::good; }
ui::Colour toneOf(const std::string& t) {
    if (t == "bad") return pal::bad;
    if (t == "warn") return pal::warn;
    if (t == "good") return pal::good;
    if (t == "magic") return pal::magic;
    return pal::dim;
}
std::string signedN(double v) {
    const int n = int(std::lround(v));
    return (n > 0 ? "+" : n < 0 ? "-" : "") + std::to_string(std::abs(n));
}

// a thing's picture: craft2d.json items, resources.json items, else the first letter
void thingIcon(Ctx& c, const std::string& item, const std::string& name, float x, float y, float size) {
    for (const Json* look : {&c.craftLook(), &c.resources()})
        if (look->is_object() && look->contains("items") && (*look)["items"].contains(item)) {
            const Json& r = (*look)["items"][item];
            if (r.is_object() && c.spriteAt(jstr(r, "sprite"), r.value("recolour", Json()), x, y, size)) return;
        }
    if (name.empty()) return;
    std::size_t n = 1;
    while (n < name.size() && (static_cast<unsigned char>(name[n]) & 0xC0) == 0x80) ++n;
    c.textC(x + size / 2, y + (size - c.textH(18 * c.u())) / 2, name.substr(0, n), pal::acc2, 18 * c.u());
}

// --- Состояние: the body, the stamina, the qualities, the states, the gods ---------------------
void pageState(Ctx& c, const Json& d, const ui::Rect& r) {
    const float U = c.u();
    const Json& h = d.contains("hero") ? d["hero"] : Json::object();
    const Json o = d.value("overview", Json::object());
    const float c1 = 400 * U, c3 = 440 * U, gap = 28 * U, c2 = r.w - c1 - c3 - 2 * gap;
    // --- the body ---
    {
        float x = r.x, y = r.y;
        label(c, x, y, c1, S(c, "h.body"),
              S(c, "h.blood_pain", {{"b", std::to_string(int(std::lround(jnum(h, "blood", 1) * 100)))}, {"p", jstr(h, "pain")}}));
        y += 24 * U;
        const ui::Rect dl{x, y, c1, 330 * U};
        boxed(c, dl, ui::Colour(0, 0, 0, 0.18f), pal::fd, B(c, 2));
        for (const auto& z : jarr(h, "doll")) {
            const double hp = jnum(z, "hp", 1);
            const ui::Colour col = hc(hp);
            const ui::Rect zr{dl.x + float(jnum(z, "x")) * U, dl.y + float(jnum(z, "y")) * U, float(jnum(z, "w")) * U, float(jnum(z, "h")) * U};
            c.fill(zr.x, zr.y, zr.w, zr.h, ui::Colour(0, 0, 0, 0.35f));
            c.fill(zr.x + B(c, 3), zr.y + B(c, 3), zr.w - 2 * B(c, 3), zr.h - 2 * B(c, 3), col);
            if (jflag(z, "injured")) c.fill(zr.x + B(c, 3), zr.y + zr.h / 2, zr.w - 2 * B(c, 3), B(c, 3), pal::bad);
            const float lx = dl.x + float(jnum(z, "lx")) * U, ly = dl.y + float(jnum(z, "ly")) * U;
            c.text(lx, ly, jstr(z, "name"), pal::dim, 14 * U);
            c.text(lx + c.textW(jstr(z, "name"), 14 * U) + 6 * U, ly, std::to_string(int(std::lround(hp * 100))) + "%", col, 14 * U);
        }
        y = dl.bottom() + 12 * U;
        label(c, x, y, c1, S(c, "h.ills"));
        y += 24 * U;
        Json ills = jarr(h, "ills");
        if (ills.empty()) ills.push_back({{"name", S(c, "h.healthy")}, {"desc", S(c, "h.healthy_d")}, {"tone", "good"}});
        for (const auto& w : ills) {
            if (y > r.bottom() - 40 * U) break;
            const auto rows = c.wrap(jstr(w, "desc"), c1 - 24 * U, 14 * U);
            const float hh = 12 * U + 20 * U + float(std::min<std::size_t>(rows.size(), 2)) * 18 * U;
            c.fill(x, y, c1, hh, pal::panel2);
            c.fill(x, y, B(c, 4), hh, toneOf(jstr(w, "tone")));
            c.text(x + 14 * U, y + 6 * U, c.fit(jstr(w, "name"), c1 - 24 * U, 16 * U), pal::text, 16 * U);
            for (std::size_t k = 0; k < rows.size() && k < 2; ++k) c.text(x + 14 * U, y + 26 * U + float(k) * 18 * U, rows[k], pal::dim, 14 * U);
            y += hh + 8 * U;
        }
    }
    // --- the stamina and the qualities ---
    {
        const float x = r.x + c1 + gap;
        float y = r.y;
        const Json st = h.value("stamina", Json::object());
        const double cur = jnum(st, "cur"), mx = jnum(st, "max"), full = std::max(1.0, jnum(st, "full", 100));
        label(c, x, y, c2, S(c, "h.stamina"),
              std::to_string(int(cur)) + " / " + std::to_string(int(mx)) + " / " + std::to_string(int(full)));
        y += 24 * U;
        const ui::Rect sb{x, y, c2, 30 * U};
        const float b = B(c, 3);
        c.fill(sb.x, sb.y, sb.w, sb.h, pal::fd);
        const ui::Rect in{sb.x + b, sb.y + b, sb.w - 2 * b, sb.h - 2 * b};
        c.fill(in.x, in.y, in.w, in.h, ui::Colour(0, 0, 0, 0.4f));
        const float wMax = std::round(in.w * float(mx / full)), wCur = std::round(in.w * float(std::min(cur, mx) / full));
        c.fill(in.x, in.y, wMax, in.h, pal::panel2);
        c.fill(in.x, in.y, wCur, in.h, pal::good);
        // the lost cap: diagonal stripes of the bad tone
        for (float sx = in.x + wMax; sx < in.right(); sx += 9 * U)
            for (float k = 0; k < in.h; k += B(c, 1)) {
                const float px = sx + k;
                if (px + 4 * U > in.right()) break;
                c.fill(px, in.y + k, 4 * U, B(c, 1), pal::bad.withAlpha(0.8f));
            }
        for (int k = 1; k < 10; ++k) c.fill(in.x + in.w * float(k) / 10, in.y, B(c, 2), in.h, ui::Colour(0, 0, 0, 0.35f));
        y = sb.bottom() + 8 * U;
        {
            float lx = x;
            auto key = [&](const ui::Colour& col, const std::string& s) {
                c.fill(lx, y + 4 * U, 10 * U, 10 * U, col);
                c.text(lx + 16 * U, y, s, pal::dim, 15 * U);
                lx += 16 * U + c.textW(s, 15 * U) + 18 * U;
            };
            key(pal::good, S(c, "h.st_cur"));
            key(pal::panel2, S(c, "h.st_rest"));
            key(pal::bad, S(c, "h.st_lost"));
        }
        y += 28 * U;
        const float hw = (c2 - 18 * U) / 2;
        auto rows = [&](float rx, const std::string& title, const std::vector<std::tuple<std::string, std::string, ui::Colour>>& rs) {
            float ry = y;
            c.head(rx, ry, title, pal::text, 16 * U);
            ry += 24 * U;
            for (const auto& [n, v, col] : rs) {
                c.text(rx, ry, c.fit(n, hw - c.textW(v, 15 * U) - 10 * U, 15 * U), pal::text, 15 * U);
                c.text(rx + hw - c.textW(v, 15 * U), ry, v, col, 15 * U);
                for (float dx = 0; dx < hw; dx += 6 * U) c.fill(rx + dx, ry + 20 * U, 3 * U, B(c, 1), pal::dim.withAlpha(0.3f));
                ry += 24 * U;
            }
            return ry;
        };
        std::vector<std::tuple<std::string, std::string, ui::Colour>> why;
        why.emplace_back(S(c, "h.cap_base"), std::to_string(int(full)), pal::text);
        for (const auto& rr : jarr(st, "reasons")) why.emplace_back(jstr(rr, "name"), signedN(jnum(rr, "v")), pal::bad);
        why.emplace_back(S(c, "h.cap_total"), std::to_string(int(mx)), pal::acc);
        std::vector<std::tuple<std::string, std::string, ui::Colour>> cost;
        for (const auto& k : jarr(h, "costs")) {
            const double v = jnum(k, "v");
            char b2[32];
            std::snprintf(b2, sizeof b2, "%s%.1f", v > 0 ? "+" : v < 0 ? "-" : "", std::abs(v));
            cost.emplace_back(jstr(k, "name"), S(c, "h.per_s", {{"v", b2}}), v > 0 ? pal::good : pal::text);
        }
        const float y1 = rows(x, S(c, "h.why_cap"), why), y2 = rows(x + hw + 18 * U, S(c, "h.costs"), cost);
        y = std::max(y1, y2) + 10 * U;
        label(c, x, y, c2, S(c, "h.attrs"));
        y += 24 * U;
        const Json sk = d.value("skills", Json::object());
        const Json& attrs = jarr(sk, "attrs");
        const float aw = (c2 - 16 * U) / 3, ah = 60 * U;
        int i = 0;
        for (const auto& a : attrs) {
            const ui::Rect ar{x + float(i % 3) * (aw + 8 * U), y + float(i / 3) * (ah + 8 * U), aw, ah};
            if (ar.bottom() > r.bottom()) break;
            c.fill(ar.x, ar.y, ar.w, ar.h, pal::panel2);
            const std::string v = std::to_string(int(std::lround(jnum(a, "v") * 20)));
            // LR-205: the name beside the number, the description over two lines (both were cut to one)
            const float vw = c.textW(v, 20 * U);
            c.text(ar.right() - 10 * U - vw, ar.y + 5 * U, v, pal::acc2, 20 * U);
            c.text(ar.x + 10 * U, ar.y + 7 * U, c.fit(jstr(a, "name"), aw - 28 * U - vw, 15 * U), pal::text, 15 * U);
            const auto dl = c.wrap(jstr(a, "desc"), aw - 20 * U, 12 * U);
            const float lh = c.textH(12 * U) + 2 * U;
            for (std::size_t k = 0; k < dl.size() && k < 2; ++k)
                c.text(ar.x + 10 * U, ar.y + 27 * U + float(k) * lh,
                       k == 1 && dl.size() > 2 ? c.fit(dl[k] + " …", aw - 20 * U, 12 * U) : dl[k], pal::dim, 12 * U);
            ++i;
        }
    }
    // --- the states and the gods ---
    {
        const float x = r.right() - c3;
        float y = r.y;
        label(c, x, y, c3, S(c, "h.states"));
        y += 24 * U;
        std::vector<Json> states;
        for (const auto& m : jarr(o, "moodlets")) states.push_back(m);
        if (jnum(o, "fatigue") > 0.5) states.insert(states.begin(), Json{{"name", S(c, "h.tired")}, {"v", -jnum(o, "fatigue")}, {"h", -1}, {"d", S(c, "h.tired_d")}});
        if (states.empty()) states.push_back({{"name", S(c, "h.ordinary")}, {"v", 0}, {"h", -1}, {"d", S(c, "h.ordinary_d")}});
        for (const auto& m : states) {
            if (y > r.bottom() - 220 * U) break;
            const double v = jnum(m, "v");
            const ui::Colour col = v > 0.02 ? pal::good : v < -0.02 ? pal::bad : pal::dim;
            const std::string dur = jnum(m, "h", -1) < 0 ? "-" : S(c, "h.hours", {{"n", std::to_string(int(std::ceil(jnum(m, "h"))))}});
            const std::string e = jstr(m, "d").empty() ? S(c, "h.mood", {{"v", signedN(v * 100)}}) : jstr(m, "d");
            const float hh = 54 * U;
            boxed(c, {x, y, c3, hh}, ui::Colour(0, 0, 0, 0), col, B(c, 2));
            c.text(x + 10 * U, y + 6 * U, c.fit(jstr(m, "name"), c3 - 30 * U - c.textW(dur, 12 * U), 16 * U), col, 16 * U);
            c.text(x + c3 - 10 * U - c.textW(dur, 12 * U), y + 8 * U, dur, pal::dim, 12 * U);
            c.text(x + 10 * U, y + 30 * U, c.fit(e, c3 - 20 * U, 14 * U), pal::dim, 14 * U);
            y += hh + 8 * U;
        }
        y += 6 * U;
        label(c, x, y, c3, S(c, "h.gods"));
        y += 26 * U;
        const Json& gods = jarr(h, "gods");
        if (gods.empty()) c.text(x, y, S(c, "h.no_gods"), pal::dim, 15 * U);
        for (const auto& g : gods) {
            const double f = jnum(g, "favor");
            const ui::Colour col = f < 0 ? pal::bad : pal::good;
            c.text(x, y, c.fit(jstr(g, "name"), 100 * U, 16 * U), pal::text, 16 * U);
            midBar(c, {x + 110 * U, y + 4 * U, c3 - 160 * U, 10 * U}, f, col);
            const std::string v = signedN(f * 100);
            c.text(x + c3 - c.textW(v, 16 * U), y, v, col, 16 * U);
            y += 28 * U;
        }
    }
}

// --- Снаряжение: the places on both sides of the figure, the bag, the chosen thing -------------
void pageGear(Ctx& c, Win& w, const Json& d, const ui::Rect& r) {
    const float U = c.u();
    const Json& h = d.contains("hero") ? d["hero"] : Json::object();
    const Json t = d.value("things", Json::object());
    const std::string sel = w.data.value("thing", std::string());
    const float sq = 76 * U, figW = 270 * U, figH = 470 * U, g14 = 14 * U;
    const float lx = r.x, fx = lx + sq + g14, rx = fx + figW + g14;
    auto slotCol = [&](const Json& list, float x) {
        float y = r.y + 6 * U;
        for (const auto& e : list) {
            const std::string key = "e:" + jstr(e, "id");
            const bool on = sel == key, has = !jstr(e, "item").empty();
            const ui::Rect q{x, y, sq, sq};
            boxed(c, q, on ? pal::panel2 : ui::Colour(0, 0, 0, 0.22f), on ? pal::acc : pal::fd, B(c, 3));
            if (has) thingIcon(c, jstr(e, "item"), jstr(e, "name"), q.x + 16 * U, q.y + 14 * U, 44 * U);
            else c.glyph(jstr(e, "glyph"), q.x + 16 * U, q.y + 16 * U, 44 * U, pal::text, pal::panel2, 0.3f);
            c.text(q.x + 5 * U, q.y + 3 * U, c.fit(jstr(e, "layerName"), sq - 8 * U, 10 * U), pal::dim, 10 * U);
            // the thing's state: worn things keep no wear yet, so a full line when there is one
            c.fill(q.x + 4 * U, q.bottom() - 8 * U, sq - 8 * U, 4 * U, ui::Colour(0, 0, 0, 0.45f));
            if (has) c.fill(q.x + 4 * U, q.bottom() - 8 * U, sq - 8 * U, 4 * U, pal::good);
            if (over(c, q)) {
                const std::string tip = jstr(e, "slot") + ": " + (has ? jstr(e, "name") : S(c, "h.empty"));
                const float tw = c.textW(tip, 14 * U) + 16 * U;
                c.fill(q.right() + 4 * U, q.y + 24 * U, tw, 26 * U, pal::fd);
                c.text(q.right() + 12 * U, q.y + 28 * U, tip, pal::text, 14 * U);
            }
            if (clicked(c, q)) w.data["thing"] = key;
            y += sq + 10 * U;
        }
    };
    // the figure
    {
        const ui::Rect fr{fx, r.y, figW, figH};
        boxed(c, fr, ui::Colour(0, 0, 0, 0.2f), pal::fd, B(c, 3));
        c.fill(fr.x + B(c, 3), fr.bottom() - 40 * U, fr.w - 2 * B(c, 3), 40 * U - B(c, 3), ui::Colour(0, 0, 0, 0.18f));
        const float fs = 250 * U;
        c.face(jid(d, "id"), jstr(d, "name"), fr.x + (fr.w - fs) / 2, fr.bottom() - fs - 30 * U, fs);
    }
    slotCol(jarr(h, "equip_left"), lx);
    slotCol(jarr(h, "equip_right"), rx);
    {
        float x = lx;
        const float y = r.y + figH + 16 * U;
        auto stat = [&](const std::string& n, const std::string& v, const ui::Colour& col) {
            c.text(x, y, n, pal::dim, 15 * U);
            x += c.textW(n, 15 * U) + 6 * U;
            c.text(x, y, v, col, 15 * U);
            x += c.textW(v, 15 * U) + 18 * U;
        };
        char wb[16];
        std::snprintf(wb, sizeof wb, "%.1f", jnum(h, "warmth"));
        stat(S(c, "h.prot"), std::to_string(int(jnum(h, "prot"))), pal::text);
        stat(S(c, "h.warmth"), wb, pal::text);
        stat(S(c, "h.armor_pen"), signedN(jnum(h, "armorPen")), jnum(h, "armorPen") < 0 ? pal::bad : pal::text);
    }
    // --- the bag ---
    const float bx = rx + sq + 34 * U, bw = r.right() - bx;
    float y = r.y;
    {
        c.glyph("bag", bx, y, 24 * U, pal::text, pal::fl);
        c.head(bx + 34 * U, y - 2 * U, S(c, "h.bag"), pal::text, 22 * U);
        const double kg = jnum(t, "kg"), maxKg = std::max(1.0, jnum(t, "maxKg"));
        char kb[48];
        std::snprintf(kb, sizeof kb, "%.1f / %.0f", kg, maxKg);
        const std::string ks = S(c, "h.kg", {{"kg", kb}});
        const float x0 = bx + 34 * U + c.headW(S(c, "h.bag"), 22 * U) + 14 * U, x1 = bx + bw - c.textW(ks, 15 * U) - 12 * U;
        bar(c, {x0, y + 7 * U, x1 - x0, 10 * U}, kg / maxKg, kg / maxKg > 0.8 ? pal::bad : kg / maxKg > 0.5 ? pal::warn : pal::good);
        c.text(bx + bw - c.textW(ks, 15 * U), y + 3 * U, ks, pal::text, 15 * U);
        y += 36 * U;
    }
    const Json& carried = jarr(t, "carried");
    const int cols = 9, rows = 3;
    const float cell = std::min(72 * U, (bw - float(cols - 1) * 6 * U) / cols);
    for (int k = 0; k < cols * rows; ++k) {
        const ui::Rect q{bx + float(k % cols) * (cell + 6 * U), y + float(k / cols) * (cell + 6 * U), cell, cell};
        if (k >= int(carried.size())) {
            boxed(c, q, ui::Colour(0, 0, 0, 0.18f), pal::fd, B(c, 3));
            continue;
        }
        const Json& it = carried[std::size_t(k)];
        const std::string key = "i:" + jstr(it, "id");
        const bool on = sel == key;
        boxed(c, q, on ? pal::panel2 : ui::Colour(0, 0, 0, 0.25f), on ? pal::acc : pal::fd, B(c, 3));
        const std::string ico = jstr(it, "icon").empty() ? jstr(it, "id") : jstr(it, "icon");   // LR-216: made things
        thingIcon(c, ico, jstr(it, "name"), q.x + (cell - 42 * U) / 2, q.y + (cell - 42 * U) / 2, 42 * U);
        if (jnum(it, "n") > 1) {
            const std::string n = std::to_string(int(jnum(it, "n")));
            c.text(q.right() - 5 * U - c.textW(n, 12 * U), q.bottom() - 18 * U, n, pal::text, 12 * U, true);
        }
        if (over(c, q)) {
            const float tw = c.textW(jstr(it, "name"), 14 * U) + 16 * U;
            c.fill(q.x, q.bottom() + 2 * U, tw, 26 * U, pal::fd);
            c.text(q.x + 8 * U, q.bottom() + 6 * U, jstr(it, "name"), pal::text, 14 * U);
        }
        if (clicked(c, q)) w.data["thing"] = key;
    }
    if (int(carried.size()) > cols * rows)
        c.text(bx, y + rows * (cell + 6 * U), S(c, "more", {{"n", std::to_string(carried.size() - cols * rows)}}), pal::dim, 13 * U);
    y += rows * (cell + 6 * U) + 18 * U;
    // --- the chosen thing ---
    const Json* e = nullptr;
    bool worn = false;
    for (const char* side : {"equip_left", "equip_right"})
        for (const auto& x : jarr(h, side))
            if ("e:" + jstr(x, "id") == sel) e = &x, worn = true;
    if (!e)
        for (const auto& x : carried)
            if ("i:" + jstr(x, "id") == sel) e = &x;
    const ui::Rect pr{bx, y, bw, std::min(r.bottom() - y, 200 * U)};
    boxed(c, pr, pal::panel2, pal::fd, B(c, 3));
    if (!e) {
        c.text(pr.x + 16 * U, pr.y + 16 * U, S(c, "h.pick"), pal::dim, 16 * U);
        return;
    }
    const ui::Rect ic{pr.x + 16 * U, pr.y + 16 * U, 96 * U, 96 * U};
    boxed(c, ic, ui::Colour(0, 0, 0, 0.2f), pal::fd, B(c, 2));
    const std::string item = worn ? jstr(*e, "item") : jstr(*e, "id");
    const std::string icon = !worn && !jstr(*e, "icon").empty() ? jstr(*e, "icon") : item;   // LR-216: made things
    if (!item.empty()) thingIcon(c, icon, jstr(*e, "name"), ic.x + 12 * U, ic.y + 12 * U, 72 * U);
    else c.glyph(jstr(*e, "glyph"), ic.x + 12 * U, ic.y + 12 * U, 72 * U, pal::text, pal::panel2, 0.4f);
    const float tx = ic.right() + 18 * U, tw = pr.right() - 16 * U - tx;
    const std::string nm = item.empty() ? S(c, "h.empty") : jstr(*e, "name");
    c.head(tx, pr.y + 14 * U, c.fitHead(nm, tw * 0.6f, 26 * U), pal::text, 26 * U);
    std::string meta;
    char kb[24];
    std::snprintf(kb, sizeof kb, "%.1f", jnum(*e, "kg"));
    if (worn) meta = jstr(*e, "slot") + " · " + jstr(*e, "layerName");
    else meta = "x" + std::to_string(int(jnum(*e, "n", 1)));
    if (!item.empty()) meta += " · " + S(c, "kg", {{"kg", kb}});
    c.text(tx + std::min(c.headW(nm, 26 * U), tw * 0.6f) + 12 * U, pr.y + 22 * U, c.fit(meta, tw * 0.4f - 12 * U, 15 * U), pal::dim, 15 * U);
    std::string desc;
    if (worn && e->contains("prot")) {
        const Json& p = (*e)["prot"];
        desc = S(c, "h.prot_d", {{"s", std::to_string(p[0].get<int>())}, {"b", std::to_string(p[1].get<int>())}, {"t", std::to_string(p[2].get<int>())}});
    }
    if (worn && jnum(*e, "warmth") > 0) {
        char wb[16];
        std::snprintf(wb, sizeof wb, "%.2f", jnum(*e, "warmth"));
        desc += (desc.empty() ? "" : " ") + S(c, "h.warm_d", {{"v", wb}});
    }
    if (!worn && e->contains("worth") && (*e)["worth"].is_number()) desc = S(c, "worth", {{"n", jstr(*e, "worth")}});
    if (worn && item.empty()) desc = S(c, "h.nothing_on");
    wrapText(c, tx, pr.y + 52 * U, tw, desc, pal::text, 16 * U, 21 * U);
    // LR-216: the acts of the thing itself (acts2d itemUsesJson): use it up (eat, drink), put on /
    // take off, take in hand / put away - a row of buttons, each as wide as its word
    const long long id = jid(d, "id");
    if (!item.empty() && id == c.meId()) {
        float bx2 = tx;
        for (const auto& u : jarr(*e, "uses")) {
            const std::string label = jstr(u, "name");
            const float bw2 = std::max(110 * U, c.textW(label, 15 * U) + 28 * U);
            if (bx2 + bw2 > pr.right() - 12 * U) break;   // no room: the rest wait for a wider sheet
            const ui::Rect b1{bx2, pr.bottom() - 46 * U, bw2, 32 * U};
            const bool can = jflag(u, "can");
            if (flatButton(c, b1, label, can && bx2 == tx)) {
                if (!can) c.toast(jstr(u, "why"));
                else {
                    Json args = u.value("args", Json::object());
                    args["id"] = id;
                    c.cmdToast({{"op", "cmd"}, {"type", jstr(u, "cmd")}, {"args", args}});
                    load(c, w);
                }
            }
            if (!can && over(c, b1) && !jstr(u, "why").empty()) {
                const std::string why = jstr(u, "why");
                c.fill(b1.x, b1.y - 30 * U, c.textW(why, 14 * U) + 16 * U, 26 * U, pal::fd);
                c.text(b1.x + 8 * U, b1.y - 26 * U, why, pal::bad, 14 * U);
            }
            bx2 += bw2 + 10 * U;
        }
    }
}

// --- Умения и черты: the skills grow by the deed; traits; the blood ---------------------------
void pageSkills(Ctx& c, const Json& d, const ui::Rect& r) {
    const float U = c.u();
    const Json s = d.value("skills", Json::object());
    const Json& h = d.contains("hero") ? d["hero"] : Json::object();
    const float rw = 460 * U, lw = r.w - rw - 28 * U;
    {
        float y = r.y;
        label(c, r.x, y, lw, S(c, "h.skills"));
        y += 26 * U;
        const Json& skills = jarr(s, "skills");
        if (skills.empty()) c.text(r.x, y, S(c, "none"), pal::dim, 16 * U);
        const float cw = (lw - 24 * U) / 2;
        int i = 0;
        for (const auto& k : skills) {
            const float x = r.x + float(i % 2) * (cw + 24 * U), ky = y + float(i / 2) * 30 * U;
            if (ky > r.bottom() - 24 * U) break;
            const double v = jnum(k, "v") * 10;
            const int lvl = int(std::floor(v + 1e-6));
            c.text(x, ky, c.fit(jstr(k, "name"), 150 * U, 16 * U), pal::text, 16 * U);
            c.text(x + 160 * U, ky - 2 * U, std::to_string(lvl), pal::acc2, 18 * U);
            const bool magic = jstr(k, "cat") == "magic" || jstr(k, "cat") == "arcane";
            bar(c, {x + 204 * U, ky + 4 * U, cw - 204 * U, 8 * U}, v - lvl, magic ? pal::magic : pal::acc);
            ++i;
        }
    }
    {
        const float x = r.right() - rw;
        float y = r.y;
        label(c, x, y, rw, S(c, "h.traits"));
        y += 26 * U;
        const Json& traits = jarr(s, "traits");
        if (traits.empty()) c.text(x, y, S(c, "none"), pal::dim, 16 * U), y += 28 * U;
        for (const auto& t : traits) {
            const auto rows = c.wrap(jstr(t, "desc"), rw - 24 * U, 15 * U);
            const float hh = 16 * U + 22 * U + float(std::min<std::size_t>(rows.size(), 3)) * 19 * U;
            if (y + hh > r.bottom() - 90 * U) break;
            c.fill(x, y, rw, hh, pal::panel2);
            c.head(x + 12 * U, y + 8 * U, jstr(t, "name"), pal::text, 18 * U);
            for (std::size_t k = 0; k < rows.size() && k < 3; ++k) c.text(x + 12 * U, y + 32 * U + float(k) * 19 * U, rows[k], pal::dim, 15 * U);
            y += hh + 8 * U;
        }
        y += 8 * U;
        label(c, x, y, rw, S(c, "h.blood"));
        y += 26 * U;
        std::string lg;
        for (const auto& l : jarr(h, "legacy"))
            lg += (lg.empty() ? "" : "; ") + S(c, "h.from_" + jstr(l, "who"), {{"t", jstr(l, "name")}, {"n", jstr(l, "from")}});
        if (lg.empty()) lg = S(c, "h.no_blood");
        const auto rows = c.wrap(lg, rw - 24 * U, 16 * U);
        const float hh = 16 * U + float(rows.size()) * 21 * U;
        boxed(c, {x, y, rw, hh}, ui::Colour(0, 0, 0, 0), pal::magic, B(c, 2));
        for (std::size_t k = 0; k < rows.size(); ++k) c.text(x + 12 * U, y + 8 * U + float(k) * 21 * U, rows[k], pal::magic, 16 * U);
    }
}

// --- Связи: name, how kin, opinion, the bar, what one remembers --------------------------------
void pageTies(Ctx& c, Win& w, const Json& d, const ui::Rect& r) {
    const float U = c.u();
    ui::Ui& g = c.gui();
    const float cn = 200 * U, ck = 160 * U, co = 70 * U, cb = 260 * U, gp = 14 * U;
    const float xs[5] = {r.x + 12 * U, r.x + 12 * U + cn + gp, r.x + 12 * U + cn + ck + 2 * gp, r.x + 12 * U + cn + ck + co + 3 * gp,
                         r.x + 12 * U + cn + ck + co + cb + 4 * gp};
    c.text(xs[0], r.y + 4 * U, S(c, "h.col_name"), pal::dim, 12 * U);
    c.text(xs[1], r.y + 4 * U, S(c, "h.col_kin"), pal::dim, 12 * U);
    c.text(xs[2], r.y + 4 * U, S(c, "h.col_op"), pal::dim, 12 * U);
    c.text(xs[4], r.y + 4 * U, S(c, "h.col_mem"), pal::dim, 12 * U);
    const ui::Rect in = g.beginScroll(ui::widgetId("cs.ties"), {r.x, r.y + 26 * U, r.w, r.h - 26 * U});
    float y = in.y;
    const long long sel = w.data.value("relSel", -1LL);
    int i = 0;
    const Json& rels = jarr(d, "relations");
    if (rels.empty()) c.text(xs[0], y + 8 * U, S(c, "no_one"), pal::dim, 16 * U);
    for (const auto& rr : rels) {
        const long long id = jid(rr, "id");
        const ui::Rect row{in.x, y, in.w, 40 * U};
        if (i % 2 == 0) c.fill(row.x, row.y, row.w, row.h, ui::Colour(0, 0, 0, 0.12f));
        if (g.selectable(ui::widgetId("cs.tierow", i), row, id == sel)) {
            if (c.input().doubleClick) setPerson(c, w, id);
            else w.data["relSel"] = id;
        }
        if (id == sel) c.frame(row.x, row.y, row.w, row.h, pal::acc, B(c, 2));
        const float ty = y + (row.h - c.textH(16 * U)) / 2;
        const ui::Colour nc = jflag(rr, "alive") ? pal::text : pal::dim;
        c.head(xs[0], ty, c.fitHead(jstr(rr, "name"), cn, 16 * U), nc, 16 * U);
        std::string who;
        for (const auto& k : jarr(rr, "kin")) who += (who.empty() ? "" : ", ") + k.get<std::string>();
        for (const auto& k : jarr(rr, "pairs")) who += (who.empty() ? "" : ", ") + k.get<std::string>();
        if (who.empty()) who = S(c, "who." + jstr(rr, "group"));
        if (!jflag(rr, "alive")) who += " · " + c.L("ui2d.dead");
        c.text(xs[1], ty, c.fit(who, ck, 16 * U), pal::dim, 16 * U);
        const Json ax = rr.value("axes", Json::object());
        const double v = jnum(ax, "affinity");
        const ui::Colour col = v < -0.02 ? pal::bad : v > 0.4 ? pal::good : pal::acc2;
        c.text(xs[2], ty, signedN(v * 100), col, 17 * U);
        midBar(c, {xs[3], y + 15 * U, cb, 10 * U}, v, col);
        const Json& mem = jarr(rr, "mem");
        const std::string m = mem.empty() ? "" : jstr(mem[0], "text");
        c.text(xs[4], ty, c.fit(m, in.right() - xs[4] - 8 * U, 15 * U), pal::dim, 15 * U);
        y += 42 * U;
        ++i;
    }
    g.endScroll(y);
}

void pageChronicle(Ctx& c, const Json& d, const ui::Rect& r) {
    const float U = c.u();
    const Json ch = d.value("chronicle", Json::object());
    const float cw = (r.w - 10 * U) / 2;
    box(c, {r.x, r.y, cw, r.h}, "cs.ch", 0, [&](Flow& f) {
        f.head(S(c, "mem"));
        std::vector<std::string> ls;
        for (const auto& m : jarr(ch, "mem")) ls.push_back(memLine(c, m));
        if (ls.empty()) ls.push_back(S(c, "empty"));
        f.lines(ls, 12);
    });
    box(c, {r.x + cw + 10 * U, r.y, cw, r.h}, "cs.ch", 1, [&](Flow& f) {
        f.head(S(c, jstr(d, "sex") == "f" ? "log_f" : "log"));
        const Json& log = jarr(ch, "log");
        if (log.empty()) f.lines({S(c, "empty")});
        long long day = -1;
        std::vector<std::string> ls;
        for (const auto& e : log) {
            if ((long long)jnum(e, "day") != day) {
                if (!ls.empty()) f.lines(ls, 12), ls.clear();
                day = (long long)jnum(e, "day");
                c.text(f.x, f.y, c.L("ui2d.day", {{"n", std::to_string(day + 1)}}), pal::dim, 13 * U, true);
                f.y += 20 * U;
            }
            ls.push_back(jstr(e, "t") + "  " + jstr(e, "text"));
        }
        if (!ls.empty()) f.lines(ls, 12);
    });
}

const char* kTabs[5][2] = {{"overview", "heart"}, {"things", "bag"}, {"skills", "star"}, {"relations", "talk"}, {"chronicle", "scroll"}};

void render(Ctx& c, Screens& s, Win& w, const ui::Rect& body) {
    const float U = c.u();
    const Json d = w.data.value("d", Json());
    if (!d.is_object() || jid(d, "id") != w.data["id"].get<long long>()) {
        c.parchLines(body.x, body.y, body.w, {c.L("ui2d.loading")}, 14 * U);
        return;
    }
    w.title = jstr(d, "name");
    // the head: who the person is (kin of whom, age, role, culture and faith), the acts, the tabs
    std::string sub;
    for (const std::string& part : {jstr(d, "role"), c.L("ui2d.age", {{"n", jstr(d, "age")}}), jstr(d, "occ"), jstr(d, "fam")})
        if (!part.empty()) sub += (sub.empty() ? "" : " · ") + part;
    if (const Json& b = d.value("belief", Json::object()); b.is_object() && !jstr(b, "faithName").empty())   // LR-162
        sub += " · " + jstr(b, "cultureName") + ", " + jstr(b, "faithName");
    const bool alive = jflag(d, "alive");
    if (!alive) sub = c.L("ui2d.dead") + (jstr(d, "cause").empty() ? "" : ": " + jstr(d, "cause")) + " · " + sub;
    if (jflag(d.value("overview", Json::object()), "captive")) sub = S(c, "captive") + " · " + sub;
    // the tabs, right, their bottom on the line
    const float tabH = 44 * U, lineY = body.y + 62 * U;
    float tx = body.right();
    for (int i = 4; i >= 0; --i) {
        const std::string n = S(c, std::string("h.tab.") + kTabs[i][0]);
        const float tw = 16 * U + 22 * U + 8 * U + c.textW(n, 18 * U) + 16 * U;
        tx -= tw;
        const bool on = w.tab == kTabs[i][0];
        const ui::Rect tr{tx, lineY - tabH, tw, tabH};
        const float b = B(c, 3);
        c.fill(tr.x, tr.y, tr.w, tr.h, pal::fd);
        c.fill(tr.x + b, tr.y + b, tr.w - 2 * b, tr.h - b, on ? pal::panel2 : (over(c, tr) ? pal::panel2.withAlpha(0.6f) : pal::panel));
        if (!on) c.fill(tr.x + b, tr.y + b, tr.w - 2 * b, tr.h - b, ui::Colour(0, 0, 0, 0.2f));
        c.glyph(kTabs[i][1], tr.x + 16 * U, tr.y + 11 * U, 22 * U, on ? pal::acc : pal::dim, pal::fl);
        c.text(tr.x + 46 * U, tr.y + (tr.h - c.textH(18 * U)) / 2, n, on ? pal::acc : pal::dim, 18 * U);
        if (clicked(c, tr)) w.tab = kTabs[i][0];
        tx -= 4 * U;
    }
    c.text(body.x, body.y + 4 * U, c.fit(sub, tx - body.x - 20 * U, 17 * U), pal::dim, 17 * U);
    // < > through the people, then what one may do with this one
    {
        float bx = body.x;
        const float by = body.y + 28 * U, bh = 26 * U;
        auto btn = [&](const std::string& label, bool prim = false) {
            const float bw = c.textW(label, 14 * U) + 20 * U;
            const bool hit = flatButton(c, {bx, by, bw, bh}, label, prim, 14);
            bx += bw + 6 * U;
            return hit;
        };
        if (btn("<")) step(c, w, -1);
        if (btn(">")) step(c, w, 1);
        const long long id = jid(d, "id");
        const bool mine = id == c.meId();
        if (btn(S(c, "to_map"))) {
            c.select(id);
            if (const Json* p = c.person(id)) c.lookAt(jnum(*p, "x"), jnum(*p, "y"));
            w.closing = true;
        }
        // LR-138: one leads only one's own kin
        const bool canLead = mine || !d.contains("lead") || jflag(d, "lead");
        // LR-192: one never lets one's person go: only another kin is led ("play as")
        if (alive && canLead && !mine && btn(S(c, "lead"))) {
            c.cmdToast({{"op", "cmd"}, {"type", "take_control"}, {"args", {{"id", id}}}});
            c.refresh();
            load(c, w);
        }
        if (alive && c.meId() >= 0 && !mine && btn(S(c, "talk"))) {
            w.closing = true;
            openTalk(c, s, id, false);
            return;
        }
        if (btn(c.L("ui2d.screen.culture"))) {   // LR-162
            w.closing = true;
            s.open("culture", Json(id));
            return;
        }
    }
    c.fill(body.x, lineY, body.w, B(c, 3), pal::fd);
    const ui::Rect page{body.x + 16 * U, lineY + 22 * U, body.w - 32 * U, body.bottom() - lineY - 30 * U};
    if (w.tab == "relations") pageTies(c, w, d, page);
    else if (w.tab == "things") pageGear(c, w, d, page);
    else if (w.tab == "skills") pageSkills(c, d, page);
    else if (w.tab == "chronicle") pageChronicle(c, d, page);
    else pageState(c, d, page);
}

} // namespace

void openSheet(Ctx& c, Screens& s, long long id) {
    if (id < 0) {
        const Json* p = c.person(c.selected());
        id = p && jstr(*p, "sp").empty() ? c.selected() : c.meId();
    }
    if (id < 0) {
        const auto r = ring(c);
        if (r.empty()) return;
        id = r[0];
    }
    auto w = std::make_unique<Win>();
    w->id = "sheet";
    w->title = c.L("ui2d.screen.sheet");
    w->tab = "overview";
    w->place = {210, 120, 1500, 840};   // LR-187: the design's place (Hero.dc.html)
    w->data = {{"id", -1}, {"relFilter", "all"}};
    setPerson(c, *w, id);
    w->render = [&s](Ctx& c, Win& w, const ui::Rect& body) { render(c, s, w, body); };
    w->onPoll = [](Ctx& c, Win& w) {
        if (now() - jnum(w.data, "at") > 1500) load(c, w);
    };
    w->onKey = [](Ctx& c, Win& w, SDL_Scancode sc) {
        if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_5) w.tab = kTabs[sc - SDL_SCANCODE_1][0];
        else if (sc == SDL_SCANCODE_COMMA) step(c, w, -1);
        else if (sc == SDL_SCANCODE_PERIOD) step(c, w, 1);
        else return false;
        return true;
    };
    s.push(std::move(w));
}

} // namespace game2d

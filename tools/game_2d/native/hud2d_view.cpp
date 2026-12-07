// LR-177: the HUD v2 of the 2D window (design "Game v2", gdd/ui/client_2d/design_v2/Game v2.dc.html)
// in the culture theme (content/ui/themes, src/client2d/theme2d): the hero's plate top left
// (portrait, name and role, health, stamina against its limit, state icons), the kin column
// under it (a click: the person's context menu; one leads only one's own), the clock with the
// speeds and the gods' sign top right, the icon rail on the right (content/ui/hud_v2.json:
// screens and drawers by key), the news bottom left, the drawers "journal" (chronicle / fights /
// heard of) and "gods and spirits" (the faith's gods and their favour toward the person).
// Sizes are the design's pixels at 1920x1080 times the interface scale.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <regex>

#include "native/ctx2d.hpp"

namespace game2d {

namespace {

ui::Colour C(lr::client2d::Rgba32 v, float a = 1.0f) {
    return ui::Colour::rgb(int(v >> 24 & 0xff), int(v >> 16 & 0xff), int(v >> 8 & 0xff), float(v & 0xff) / 255.0f * a);
}

struct Hud {
    std::string drawer;   // "", "journal", "gods"
    int journalTab = 0;
    Json chron = Json::array();
    long long since = 0;
    double chronAt = -1e9;
    Json gods;   // /api/culture faith of the led person
    double godsAt = -1e9;
    long long godsFor = -1;
    std::string hoverRail;
};
Hud H;

ui::Colour tk(Ctx& c, const char* name) { return C(c.theme().colour(name)); }

bool clicked(Ctx& c, const ui::Rect& r) {
    c.layoutHit(r);
    const ui::Input& in = c.input();
    return in.pressed && r.contains(in.mouseX, in.mouseY);
}
bool over(Ctx& c, const ui::Rect& r) { c.layoutHit(r); return r.contains(c.input().mouseX, c.input().mouseY); }
// a hover only for a tip (a bar, a line): not a hit, any size
bool tipOver(Ctx& c, const ui::Rect& r) { return r.contains(c.input().mouseX, c.input().mouseY); }

// a bar of the plate: a dark well with an outline of the theme's dark, filled to `v`
void bar(Ctx& c, const ui::Rect& r, double v, const ui::Colour& fillC) {
    const float b = std::max(1.0f, std::round(2 * c.u()));
    c.fill(r.x, r.y, r.w, r.h, pal::fd);
    c.fill(r.x + b, r.y + b, r.w - 2 * b, r.h - 2 * b, ui::Colour(0, 0, 0, 0.45f));
    c.fill(r.x + b, r.y + b, std::round((r.w - 2 * b) * float(std::clamp(v, 0.0, 1.0))), r.h - 2 * b, fillC);
}

// a framed square (portraits): a ring of the frame line, the dark border, the inner well
ui::Rect portraitFrame(Ctx& c, const ui::Rect& r, const ui::Colour& border) {
    const float U = c.u(), ring = std::round(2 * U), bd = std::round(3 * U);
    c.fill(r.x - ring, r.y - ring, r.w + 2 * ring, r.h + 2 * ring, pal::fl);
    c.fill(r.x, r.y, r.w, r.h, border);
    const ui::Rect in{r.x + bd, r.y + bd, r.w - 2 * bd, r.h - 2 * bd};
    c.fill(in.x, in.y, in.w, in.h, pal::panel2);
    return in;
}

const Json* mePerson(Ctx& c) { return c.meId() >= 0 ? c.person(c.meId()) : nullptr; }

std::string jsx(const Json& j, const char* k) { return jstr(j, k); }

// --- the hero's plate --------------------------------------------------------------------------
void railGo(Ctx& c, Screens& s, const Json& r);
void plate(Ctx& c, Screens& s, HudFeed& f) {
    const Json& d = f.card;
    const long long id = jid(d, "id");
    if (!d.is_object() || id < 0) return;
    const float U = c.u();
    const float x = std::round(24 * U), y = std::round(24 * U), port = std::round(84 * U), colW = std::round(300 * U);
    float pl = 12 * U, pt = 12 * U, pr = 16 * U;
    const float gap = 14 * U;
    // LR-197: a drawn culture frame is thicker: the content keeps clear of it
    {
        const float fr = c.frameIn({x, y, std::round(pl + port + gap + colW + pr), std::round(pt * 2 + 112 * U)});
        const float extra = std::max(0.0f, fr + 6 * U - pl);
        pl += extra, pt += extra, pr += extra;
    }
    const float h = std::round(pt * 2 + 112 * U), w = std::round(pl + port + gap + colW + pr);
    const ui::Rect box{x, y, w, h};
    c.panel(box);
    // the portrait: the sheet's things (I)
    const ui::Rect pr0{x + pl, y + pt, port, port};
    const ui::Rect in = portraitFrame(c, pr0, pal::fd);
    c.face(id, jsx(d, "name"), in.x, in.y, in.w);
    if (over(c, pr0)) f.tip = c.L("ui2d.hv.rail.items") + " [I]";
    c.gui().claim(pr0);
    if (clicked(c, pr0))   // the sheet on the things, as the rail's "items"
        for (const auto& r : c.hudV2().value("rail", Json::array()))
            if (jstr(r, "id") == "items") railGo(c, s, r);
    float tx = pr0.right() + gap, ty = y + pt;
    const std::string name = jsx(d, "name");
    c.head(tx, ty, c.fitHead(name, colW * 0.6f, 26 * U), pal::text, 26 * U);
    std::string epithet = jsx(d, "roleName");
    if (epithet.empty()) epithet = jsx(d, "occ");
    if (!jsx(d, "famn").empty()) epithet += (epithet.empty() ? "" : " · ") + jsx(d, "famn");
    const float nw = std::min(colW * 0.6f, c.headW(name, 26 * U));
    c.text(tx + nw + 10 * U, ty + 8 * U, c.fit(epithet, colW - nw - 10 * U, 15 * U), pal::dim, 15 * U);
    ty += 26 * U + 6 * U;
    // health
    {
        const double hp = jnum(d, "hp", 1);
        c.glyph("heart", tx, ty, 20 * U, pal::bad, pal::bad);
        bar(c, {tx + 28 * U, ty + 4 * U, colW - 28 * U, 12 * U}, hp, pal::bad);
        if (tipOver(c, {tx, ty, colW, 20 * U})) f.tip = c.L("ui2d.hud.health") + ": " + std::to_string(int(std::lround(hp * 100)));
        ty += 20 * U + 6 * U;
    }
    // stamina against its limit (fatigue lowers the limit; past it the bar is hatched)
    {
        double lim = 1 - jnum(d, "fatigue"), cur = lim;
        if (jnum(d, "stamina_max") > 0) {
            lim = std::min(1.0, jnum(d, "stamina_max") / 100.0);
            cur = std::min(lim, jnum(d, "stamina") / 100.0);
        }
        lim = std::clamp(lim, 0.0, 1.0);
        cur = std::clamp(cur, 0.0, lim);
        c.glyph("bolt", tx, ty, 20 * U, pal::good, pal::good);
        const ui::Rect br{tx + 28 * U, ty + 4 * U, colW - 28 * U, 12 * U};
        const float b = std::max(1.0f, std::round(2 * U)), iw = br.w - 2 * b, ih = br.h - 2 * b;
        c.fill(br.x, br.y, br.w, br.h, pal::fd);
        c.fill(br.x + b, br.y + b, iw, ih, ui::Colour(0, 0, 0, 0.45f));
        c.fill(br.x + b, br.y + b, std::round(iw * float(lim)), ih, pal::panel2);
        c.fill(br.x + b, br.y + b, std::round(iw * float(cur)), ih, pal::good);
        // the hatch past the limit: stripes three pixels apart
        const float hx = br.x + b + std::round(iw * float(lim)), step = std::max(2.0f, std::round(3 * U));
        for (float sx = hx; sx < br.x + b + iw; sx += 2 * step) c.fill(sx, br.y + b, std::min(step, br.x + b + iw - sx), ih, pal::bad.withAlpha(0.8f));
        const std::string n = c.L("ui2d.hv.stamina", {{"cur", std::to_string(int(std::lround(cur * 100)))}, {"max", std::to_string(int(std::lround(lim * 100)))}});
        if (tipOver(c, {tx, ty, colW, 20 * U})) f.tip = n;
        ty += 20 * U + 8 * U;
    }
    // the state: wounds, bleeding, worn out, winded, the strongest thoughts
    {
        const Json& S = c.hudV2().value("status", Json::object());
        struct St {
            std::string icon, name;
            ui::Colour col;
        };
        std::vector<St> st;
        bool bleeding = false;
        for (const auto& wd : jarr(d, "wounds")) {
            std::string t = jsx(wd, "sev");
            if (!jsx(wd, "zone").empty()) t += (t.empty() ? "" : ": ") + jsx(wd, "zone");
            if (st.size() < 2) st.push_back({S.value("wound", "drop"), t, pal::bad});
            bleeding = bleeding || jflag(wd, "bleeding");
        }
        if (bleeding) st.push_back({S.value("bleeding", "drop"), c.L("ui2d.hud.bleeding"), pal::bad});
        if (jnum(d, "fatigue") > 0.7) st.push_back({S.value("tired", "zzz"), c.L("ui2d.hud.tired"), pal::bad});
        if (jflag(d, "winded")) st.push_back({S.value("winded", "bolt"), c.L("ui2d.hv.winded"), pal::warn});
        std::vector<const Json*> moods;
        for (const auto& m : jarr(d, "moodlets")) moods.push_back(&m);
        std::stable_sort(moods.begin(), moods.end(), [](const Json* a, const Json* b) { return std::abs(jnum(*a, "v")) > std::abs(jnum(*b, "v")); });
        for (const Json* m : moods) {
            if (st.size() >= 6) break;
            const bool good = jnum(*m, "v") >= 0;
            st.push_back({S.value(good ? "mood_good" : "mood_bad", good ? "sun" : "eye"), jsx(*m, "name"), good ? pal::good : pal::bad});
        }
        if (st.empty()) st.push_back({S.value("well", "sun"), c.L("ui2d.hv.well"), pal::good});
        float sx = tx;
        const float sz = 28 * U, b = std::round(2 * U);
        for (const auto& s : st) {
            const ui::Rect r{sx, ty, sz, sz};
            c.fill(r.x, r.y, r.w, r.h, s.col);
            c.fill(r.x + b, r.y + b, r.w - 2 * b, r.h - 2 * b, pal::panel);
            c.fill(r.x + b, r.y + b, r.w - 2 * b, r.h - 2 * b, ui::Colour(0, 0, 0, 0.25f));
            c.glyph(s.icon, r.x + (sz - 18 * U) / 2, r.y + (sz - 18 * U) / 2, 18 * U, s.col, pal::panel2);
            if (over(c, r)) f.tip = s.name;
            sx += sz + 4 * U;
        }
    }
    f.top = box.bottom();
}

// --- the kin column: one's own house; a click opens the person's menu ---------------------------
void kinColumn(Ctx& c, HudFeed& f) {
    const Json* mp = mePerson(c);
    if (!mp) return;
    const std::string fam = jstr(*mp, "fam");
    std::vector<const Json*> kin;
    for (const Json& p : c.peopleList())
        if (jid(p, "id") != c.meId() && jstr(p, "sp").empty() && jflag(p, "alive") && !fam.empty() && jstr(p, "fam") == fam) kin.push_back(&p);
    std::stable_sort(kin.begin(), kin.end(), [](const Json* a, const Json* b) { return jnum(*a, "age") > jnum(*b, "age"); });
    const float U = c.u(), sz = std::round(48 * U), bd = std::round(3 * U);
    const float x = std::round(30 * U);
    const float y0 = std::max(std::round(178 * U), f.top + 6 * U);
    // LR-192: the faces are drawn again only when who, the selection, the hover or a bar changes
    struct K {
        const Json* p;
        ui::Rect r;
        bool hot;
    };
    std::vector<K> shown;
    std::string key = std::to_string(c.selected());
    float y = y0;
    for (const Json* k : kin) {
        if (shown.size() >= 8 || y + sz > c.screenH() - 120 * U) break;
        const ui::Rect r{x, y, sz, sz};
        shown.push_back({k, r, over(c, r)});
        key += "|" + std::to_string(jid(*k, "id")) + (shown.back().hot ? "h" : "") + std::to_string(int(std::lround(jnum(*k, "sta", 1) * 20)));
        y += sz + 6 * U;
    }
    c.layer("kin", key, [&] {
        for (const auto& e : shown) {
            const long long id = jid(*e.p, "id");
            const ui::Rect& r = e.r;
            const float dx = e.hot ? std::round(3 * U) : 0;
            c.fill(r.x + dx, r.y, r.w, r.h, id == c.selected() ? pal::acc : pal::fd);
            c.fill(r.x + dx + bd, r.y + bd, r.w - 2 * bd, r.h - 2 * bd, pal::panel2);
            c.face(id, jstr(*e.p, "name"), r.x + dx + bd, r.y + bd, r.w - 2 * bd);
            const double sta = std::clamp(jnum(*e.p, "sta", 1), 0.0, 1.0);
            c.fill(r.x + dx, r.bottom() - 4 * U, std::round(r.w * float(sta)), 4 * U, sta < 0.4 ? pal::bad : pal::good);
        }
    });
    for (const auto& e : shown) {
        const long long id = jid(*e.p, "id");
        c.gui().claim(e.r);
        if (e.hot) {
            std::string t = jstr(*e.p, "name") + ", " + std::to_string(int(jnum(*e.p, "age")));
            if (!jstr(*e.p, "act").empty()) t += " · " + jstr(*e.p, "act");
            f.tip = t;
        }
        if (clicked(c, e.r) && f.personMenu) f.personMenu(id, e.r.right() + 8 * U, e.r.y);
    }
}

// --- the clock: the day, the time, the speeds, the gods' sign -----------------------------------
void loadGods(Ctx& c, HudFeed& f, bool force) {
    const long long me = c.meId() >= 0 ? c.meId() : jid(f.card, "id");
    if (me < 0) return;
    if (!force && me == H.godsFor && f.now - H.godsAt < 15000) return;
    H.godsAt = f.now;
    H.godsFor = me;
    c.getAsync("/api/culture?id=" + std::to_string(me), [](const Json& r) {   // LR-236: not on the frame's thread
        H.gods = r.is_object() ? r.value("faith", Json::object()) : Json::object();
    });
}

void clockTools(Ctx& c, HudFeed& f, const ui::Rect& clockBox);

void clock(Ctx& c, Screens&, HudFeed& f) {
    const float U = c.u();
    const Json& k = f.clock;
    std::string line1, line2;
    if (k.contains("day")) {
        line1 = c.L("ui2d.day", {{"n", std::to_string(int(jnum(k, "day")) + 1)}}) + " · " + c.L("ui2d.season." + jstr(k, "season"));
        line2 = jstr(k, "time");
        const Json w = k.value("weather", Json::object());
        if (w.is_object() && w.contains("t"))
            line2 += " · " + std::to_string(int(std::lround(jnum(w, "t")))) + "° " + (jnum(w, "rain") > 0.5 ? c.L("ui2d.rain") : c.L("ui2d.dry"));
    }
    const char* SP[] = {"II", ">", ">>"};
    const Json& speeds = c.hudV2().value("speeds", Json::array({0, 1, 4}));
    const float ic = 30 * U, padX = 14 * U, padY = 8 * U, gap = 12 * U;
    const float tw = std::max(c.textW(line1, 17 * U), c.textW(line2, 14 * U));
    float spW = 0;
    const float sh = std::max(20 * U, c.minHit());   // LR-199: a speed button's height, never below a hit
    auto spBw = [&](const char* s) { return std::max(c.textW(s, 11 * U) + 10 * U, c.minHit()); };
    for (const char* s : SP) spW += spBw(s) + 2 * U;
    const float w = std::round(padX * 2 + ic + gap + tw + gap + 4 * U + spW + gap + ic), h = std::round(padY * 2 + 34 * U);
    const ui::Rect box{std::round(c.screenW() - 24 * U - w), std::round(24 * U), w, h};
    c.panel(box);
    float x = box.x + padX;
    const float cy = box.y + h / 2;
    const bool night = jflag(k, "night");
    c.glyph(night ? "moon" : "sun", x, cy - ic / 2, ic, pal::warn, pal::warn);
    if (over(c, {x, cy - ic / 2, ic, ic})) f.tip = line2;
    x += ic + gap;
    c.text(x, cy - 17 * U, line1, pal::text, 17 * U);
    c.text(x, cy + 2 * U, line2, pal::dim, 14 * U);
    x += tw + gap + 4 * U;
    // which speed is on: paused, else the nearest of the buttons
    int on = 0;
    if (!f.paused) {
        double best = 1e9;
        for (int i = 1; i < int(speeds.size()) && i < 3; ++i)
            if (speeds[std::size_t(i)].is_number() && std::abs(speeds[std::size_t(i)].get<double>() - f.tps) < best)
                best = std::abs(speeds[std::size_t(i)].get<double>() - f.tps), on = i;
    }
    for (int i = 0; i < 3; ++i) {
        const float bw = spBw(SP[i]);
        const ui::Rect r{x, cy - sh / 2, bw, sh};
        c.fill(r.x, r.y, r.w, r.h, i == on ? pal::acc : pal::panel2);
        c.text(r.x + (bw - c.textW(SP[i], 11 * U)) / 2, r.y + (r.h - c.textH(11 * U)) / 2, SP[i], i == on ? pal::onAcc : pal::text, 11 * U);
        if (over(c, r)) f.tip = c.L(i == 0 ? "ui2d.paused" : "ui2d.hv.speed", {{"n", speeds.size() > std::size_t(i) ? speeds[std::size_t(i)].dump() : "1"}});
        if (clicked(c, r) && f.setTps && std::size_t(i) < speeds.size() && speeds[std::size_t(i)].is_number()) f.setTps(speeds[std::size_t(i)].get<double>());
        x += bw + 2 * U;
    }
    x += gap - 2 * U;
    // the gods' sign: the god most angry with the person, else the kindest
    loadGods(c, f, false);
    const Json* sign = nullptr;
    for (const auto& g : jarr(H.gods, "deities"))
        if (g.contains("favor") && (!sign || std::abs(jnum(g, "favor")) > std::abs(jnum(*sign, "favor")))) sign = &g;
    const bool wrath = sign && jnum(*sign, "favor") < 0;
    const ui::Colour sc = wrath ? pal::bad : pal::good;
    const ui::Rect om{x, cy - ic / 2, ic, ic};
    const float b = std::round(2 * U);
    c.fill(om.x, om.y, om.w, om.h, sc);
    c.fill(om.x + b, om.y + b, om.w - 2 * b, om.h - 2 * b, pal::panel);
    c.glyph(wrath ? "bolt" : "star", om.x + (ic - 20 * U) / 2, om.y + (ic - 20 * U) / 2, 20 * U, sc, sc);
    if (over(c, om))
        f.tip = sign ? c.L(wrath ? "ui2d.hv.omen.wrath" : "ui2d.hv.omen.favour", {{"god", jstr(*sign, "name")}}) : c.L("ui2d.hv.rail.gods");
    if (clicked(c, om)) H.drawer = H.drawer == "gods" ? "" : "gods";
    clockTools(c, f, box);
}

// LR-192: what v1's bottom bar had, under the clock: the camera follows (F), the roofs (Y), 3D (F4),
// slower / faster (- / =) with the speed now, the menu (Esc); then where the led one is and the
// selected other one (a click: their menu)
void clockTools(Ctx& c, HudFeed& f, const ui::Rect& clockBox) {
    const float U = c.u(), bh = std::round(28 * U), gap = std::round(4 * U), b = std::max(1.0f, std::round(2 * U));
    struct T {
        std::string label, tip;
        bool on;
        SDL_Scancode key;
        std::string screen;
    };
    char tps[32];
    std::snprintf(tps, sizeof tps, "x%g", f.paused ? 0.0 : f.tps);
    const std::vector<T> tools = {
        {c.L(f.follow ? "ui2d.hv.cam_locked" : "ui2d.hv.cam_free"), c.L("ui2d.hv.cam_tip") + " [F]", f.follow, SDL_SCANCODE_F, ""},
        {c.L("ui2d.hv.roofs." + (f.roofs.empty() ? std::string("auto") : f.roofs)), c.L("ui2d.hv.roofs_tip") + " [Y]", f.roofs != "auto", SDL_SCANCODE_Y, ""},
        {"3D", c.L("ui2d.hv.td_tip") + " [F4]", f.threeD, SDL_SCANCODE_F4, ""},
        {"-", c.L("ui2d.hv.slower") + " [-]", false, SDL_SCANCODE_MINUS, ""},
        {tps, c.L("ui2d.hv.speed_now"), false, SDL_SCANCODE_UNKNOWN, ""},
        {"+", c.L("ui2d.hv.faster") + " [=]", false, SDL_SCANCODE_EQUALS, ""},
        {c.L("ui2d.hv.menu"), c.L("ui2d.hv.menu") + " [Esc]", false, SDL_SCANCODE_UNKNOWN, "menu"},
    };
    float w = 0;
    auto toolW = [&](const std::string& l) { return std::max(c.textW(l, 13 * U) + 16 * U, c.minHit()); };   // LR-199
    for (const auto& t : tools) w += toolW(t.label) + gap;
    float x = clockBox.right() - w + gap;
    const float y = clockBox.bottom() + 6 * U;
    for (const auto& t : tools) {
        const ui::Rect r{x, y, toolW(t.label), bh};
        const bool live = t.key != SDL_SCANCODE_UNKNOWN || !t.screen.empty();
        c.fill(r.x, r.y, r.w, r.h, pal::fd);
        c.fill(r.x + b, r.y + b, r.w - 2 * b, r.h - 2 * b, t.on ? pal::acc : (live && over(c, r) ? pal::panel2 : pal::panel));
        c.text(r.x + (r.w - c.textW(t.label, 13 * U)) / 2, r.y + (bh - c.textH(13 * U)) / 2, t.label, t.on ? pal::onAcc : live ? pal::text : pal::dim, 13 * U);
        c.gui().claim(r);
        if (over(c, r)) f.tip = t.tip;
        if (clicked(c, r)) {
            if (!t.screen.empty() && f.openScreen) f.openScreen(t.screen);
            else if (t.key != SDL_SCANCODE_UNKNOWN && f.press) f.press(t.key);
        }
        x += r.w + gap;
    }
    float yy = y + bh + 6 * U;
    // where the led one is (v1's place plate)
    if (!f.place.empty()) {
        const float pw = c.textW(f.place, 13 * U) + 34 * U;
        const ui::Rect pr{clockBox.right() - pw, yy, pw, 24 * U};
        c.fill(pr.x, pr.y, pr.w, pr.h, pal::fd);
        c.fill(pr.x + b, pr.y + b, pr.w - 2 * b, pr.h - 2 * b, pal::panel);
        c.glyph("map", pr.x + 6 * U, pr.y + 4 * U, 16 * U, pal::acc, pal::fl);
        c.text(pr.x + 26 * U, pr.y + (pr.h - c.textH(13 * U)) / 2, f.place, pal::text, 13 * U);
        yy += pr.h + 6 * U;
    }
    // the selected other one (v1's target frame): name, health, what they do
    if (f.target.is_object()) {
        const float tw = 260 * U, th = 52 * U;
        const ui::Rect tr{clockBox.right() - tw, yy, tw, th};
        c.fill(tr.x, tr.y, tr.w, tr.h, pal::fd);
        c.fill(tr.x + b, tr.y + b, tr.w - 2 * b, tr.h - 2 * b, over(c, tr) ? pal::panel2 : pal::panel);
        c.face(f.targetId, jstr(f.target, "name"), tr.x + 6 * U, tr.y + 6 * U, 40 * U);
        const float tx = tr.x + 52 * U, w2 = tr.right() - 8 * U - tx;
        c.text(tx, tr.y + 6 * U, c.fit(jstr(f.target, "name"), w2 - 22 * U, 14 * U), pal::text, 14 * U);
        const float hp = float(std::clamp(jnum(f.target, "hp", 1), 0.0, 1.0));
        c.fill(tx, tr.y + 25 * U, w2, 6 * U, pal::fd);
        c.fill(tx, tr.y + 25 * U, w2 * hp, 6 * U, hp < 0.4f ? pal::bad : pal::good);
        std::string act = jstr(f.target, "act");
        c.text(tx, tr.y + 34 * U, c.fit(act.empty() ? c.L("ui2d.idle") : act, w2, 12 * U), pal::dim, 12 * U);
        // LR-205: let go of them (also Esc, a click on them again, a right click on bare ground)
        const float xs = std::round(18 * U);
        const ui::Rect xr{tr.right() - xs - 3 * U, tr.y + 3 * U, xs, xs};
        const bool xh = over(c, xr);
        c.fill(xr.x, xr.y, xr.w, xr.h, xh ? pal::bad : pal::panel2);
        c.glyph("cross", xr.x + 2 * U, xr.y + 2 * U, xr.w - 4 * U, pal::text, pal::text);
        if (xh) f.tip = c.L("ui2d.hv.unselect") + " [Esc]";
        c.gui().claim(tr);
        if (xh && c.input().pressed) c.select(-1);
        else if (clicked(c, tr) && f.personMenu) f.personMenu(f.targetId, tr.x - 340 * U, tr.y);
    }
}

// --- the rail of screens and drawers -------------------------------------------------------------
bool railOn(Screens& s, const Json& r) {
    if (!jstr(r, "drawer").empty()) return H.drawer == jstr(r, "drawer");
    const std::string scr = jstr(r, "screen");
    if (scr == "build") return buildActive(s);
    if (!s.isOpen(scr)) return false;
    if (!jstr(r, "tab").empty() && s.top() && s.top()->id == scr) return s.top()->tab == jstr(r, "tab");
    return true;
}

void railGo(Ctx& c, Screens& s, const Json& r) {
    const std::string dr = jstr(r, "drawer"), scr = jstr(r, "screen"), tab = jstr(r, "tab");
    if (!dr.empty()) {
        H.drawer = H.drawer == dr ? "" : dr;
        if (!H.drawer.empty() && buildActive(s)) s.open("build");   // the build panel stands where the drawers do
        return;
    }
    H.drawer.clear();
    if (scr == "sheet") {
        if (s.isOpen("sheet") && s.top() && s.top()->id == "sheet" && (tab.empty() || s.top()->tab == tab)) {
            s.close("sheet");
            return;
        }
        s.open("sheet", c.meId() >= 0 ? Json(c.meId()) : Json());
        if (!tab.empty() && s.top() && s.top()->id == "sheet") s.top()->tab = tab;
        return;
    }
    s.openScreen(scr);
}

void rail(Ctx& c, Screens& s, HudFeed&) {
    const Json railList = c.hudV2().value("rail", Json::array());
    // LR-192: the rail shrinks to the screen when it holds many (v1's screens are back on it)
    const float U = c.u(), top0 = std::round(260 * U), avail = c.screenH() - top0 - 110 * U;
    const float n = std::max(1.0f, float(railList.size()));
    const float sz = std::round(std::min(56 * U, avail / n - 6 * U)), bd = std::round(3 * U), ring = std::round(2 * U);
    const float x = std::round(c.screenW() - 24 * U - sz);
    // the state the icons show (which is on, which is under the pointer): drawn again only when it changes
    std::string key;
    std::vector<ui::Rect> boxes;
    std::vector<bool> ons, hots;
    float y = top0;
    for (const auto& r : railList) {
        const ui::Rect box{x, y, sz, sz};
        boxes.push_back(box);
        ons.push_back(railOn(s, r));
        hots.push_back(over(c, box));
        key += ons.back() ? '1' : '0';
        key += hots.back() ? 'h' : '.';
        y += sz + 6 * U;
    }
    c.layer("rail", key, [&] {
        std::size_t i = 0;
        for (const auto& r : railList) {
            const ui::Rect& box = boxes[i];
            const bool on = ons[i], hot = hots[i];
            ++i;
            const ui::Colour bg = on ? pal::acc : pal::panel;
            c.fill(box.x, box.y, box.w, box.h, pal::fd);
            c.fill(box.x + bd, box.y + bd, box.w - 2 * bd, box.h - 2 * bd, on ? pal::acc : pal::fl);
            c.fill(box.x + bd + ring, box.y + bd + ring, box.w - 2 * (bd + ring), box.h - 2 * (bd + ring), hot && !on ? bg.withAlpha(0.8f) : bg);
            const float gs = std::min(32 * U, sz - 16 * U);
            c.glyph(jstr(r, "icon"), box.x + (sz - gs) / 2, box.y + (sz - gs) / 2, gs, on ? pal::onAcc : pal::text, on ? pal::fd : pal::fl);
            const std::string k = jstr(r, "key");
            c.text(box.right() - 4 * U - c.textW(k, 10 * U), box.bottom() - c.textH(10 * U) - 2 * U, k, on ? pal::onAcc : pal::dim, 10 * U);
        }
    });
    std::size_t i = 0;
    for (const auto& r : railList) {
        const ui::Rect& box = boxes[i];
        const bool hot = hots[i];
        ++i;
        c.gui().claim(box);
        if (hot) {
            // the name and key beside the rail
            const std::string t = c.L(jstr(r, "name")) + "  [" + jstr(r, "key") + "]";
            const float tw = c.textW(t, 15 * U) + 20 * U, th = 30 * U;
            const ui::Rect tr{box.x - tw - 8 * U, box.y + (sz - th) / 2, tw, th};
            c.fill(tr.x, tr.y, tr.w, tr.h, pal::fd);
            c.fill(tr.x + U, tr.y + U, tr.w - 2 * U, tr.h - 2 * U, pal::panel);
            c.text(tr.x + 10 * U, tr.y + (th - c.textH(15 * U)) / 2, t, pal::text, 15 * U);
        }
        if (clicked(c, box)) railGo(c, s, r);
    }
}

// --- the news, bottom left: the last word said and the game's notes, newest on top ---------------
void news(Ctx& c, HudFeed& f) {
    const float U = c.u();
    struct Row {
        std::string text, icon;
    };
    std::vector<Row> rows;
    if (f.now < f.toastUntil && !f.toast.empty()) rows.push_back({f.toast, "scroll"});
    for (auto it = f.said.rbegin(); it != f.said.rend() && rows.size() < 3; ++it)
        if (f.now - it->second < 40000) rows.push_back({it->first, "talk"});
    const float w = 520 * U, px = 16 * U, lh = c.textH(px);
    float y = c.screenH() - 24 * U;
    const float alpha[] = {1.0f, 0.8f, 0.55f};
    // laid bottom up: the oldest lowest
    for (std::size_t i = rows.size(); i-- > 0;) {
        const auto lines = c.wrap(rows[i].text, w - 46 * U, px);
        const float h = float(std::min<std::size_t>(lines.size(), 3)) * (lh + 3 * U) + 10 * U;
        y -= h;
        const float a = alpha[std::min<std::size_t>(i, 2)];
        c.fill(24 * U, y, w, h, ui::Colour(8 / 255.0f, 6 / 255.0f, 5 / 255.0f, 0.66f * a));
        c.glyph(rows[i].icon, 34 * U, y + 7 * U, 18 * U, pal::hex("#efe6d4", a), pal::hex("#2a2018", a), a);
        float ty = y + 5 * U;
        for (std::size_t k = 0; k < lines.size() && k < 3; ++k) {
            c.text(60 * U, ty, lines[k], pal::hex("#efe6d4", a), px);
            ty += lh + 3 * U;
        }
        y -= 4 * U;
    }
}

// --- the drawers -------------------------------------------------------------------------------
ui::Rect drawerBox(Ctx& c, float h, const std::string& title, bool& close) {
    const float U = c.u(), w = std::round(440 * U);
    // LR-197: no taller than the screen leaves (its shadow included)
    const ui::Rect box{std::round(c.screenW() - 96 * U - w), std::round(120 * U), w, std::round(std::min(h, c.screenH() - 120 * U - 24 * U - 10 * U))};
    c.panel(box);
    // LR-197: inside the frame, however thick the culture's drawn one is
    const float inset = c.frameIn(box), thin = float(c.theme().border) * U;
    const float pad = std::max(18 * U, inset + 10 * U);
    float y = box.y + inset + 6 * U;
    if (inset <= thin + 0.5f) y += c.ornament(box.x + inset + 6 * U, y, box.w - 2 * (inset + 6 * U));   // the drawn frame is the ornament
    y += 12 * U;
    c.head(box.x + pad, y, title, pal::text, 28 * U);
    const ui::Rect x{box.right() - pad - 24 * U, y, 24 * U, 24 * U};
    c.text(x.x + 6 * U, x.y + 4 * U, "X", over(c, x) ? pal::text : pal::dim, 14 * U);
    close = clicked(c, x);
    c.gui().claim(box);
    return {box.x + pad, y + 40 * U, box.w - 2 * pad, box.bottom() - (y + 40 * U) - pad};
}

void journal(Ctx& c, HudFeed& f) {
    const float U = c.u();
    if (f.now - H.chronAt > 3000) {
        H.chronAt = f.now;
        const long long asked = H.since;
        c.getAsync("/api/chronicle?since=" + std::to_string(asked), [asked](const Json& r) {   // LR-236
            if (!r.is_object() || asked != H.since) return;   // an answer for an older ask: the next one comes
            for (const auto& e : jarr(r, "list")) H.chron.push_back(e);
            while (H.chron.size() > 400) H.chron.erase(0);
            H.since = (long long)jnum(r, "n", double(H.since));
        });
    }
    bool close = false;
    const ui::Rect body = drawerBox(c, 780 * U, c.L("ui2d.hv.rail.journal"), close);
    if (close) H.drawer.clear();
    // LR-192: the whole chronicle (v1's J screen), from the drawer
    if (f.openScreen) {
        const std::string all = c.L("ui2d.hv.chronicle_all");
        // LR-197: left of the drawer's X (that sits at the body's right, 40 above it)
        const float ah = std::max(22 * U, c.minHit());   // LR-199: never below a hit
        const ui::Rect ar{body.right() - 40 * U - c.textW(all, 13 * U) - 16 * U, body.y - 38 * U, c.textW(all, 13 * U) + 16 * U, ah};
        c.fill(ar.x, ar.y, ar.w, ar.h, pal::fd);
        c.fill(ar.x + U, ar.y + U, ar.w - 2 * U, ar.h - 2 * U, over(c, ar) ? pal::panel2 : pal::panel);
        c.text(ar.x + 8 * U, ar.y + (ah - c.textH(13 * U)) / 2, all, pal::text, 13 * U);
        c.gui().claim(ar);
        if (clicked(c, ar)) {
            H.drawer.clear();
            f.openScreen("chronicle");
            return;
        }
    }
    const Json& tabs = c.hudV2().value("journal", Json::object()).value("tabs", Json::array());
    const float tw = (body.w - 4 * U * float(std::max<std::size_t>(tabs.size(), 1) - 1)) / float(std::max<std::size_t>(tabs.size(), 1));
    for (std::size_t i = 0; i < tabs.size(); ++i) {
        const ui::Rect r{body.x + float(i) * (tw + 4 * U), body.y, tw, 28 * U};
        const bool on = int(i) == H.journalTab;
        c.fill(r.x, r.y, r.w, r.h, on ? pal::acc : pal::panel2);
        const std::string n = c.L(jstr(tabs[i], "name"));
        c.text(r.x + (r.w - c.textW(n, 16 * U)) / 2, r.y + (r.h - c.textH(16 * U)) / 2, n, on ? pal::onAcc : pal::text, 16 * U);
        if (clicked(c, r)) H.journalTab = int(i);
    }
    const Json tab = H.journalTab < int(tabs.size()) ? tabs[std::size_t(H.journalTab)] : Json::object();
    std::regex types;
    const bool byType = !jstr(tab, "types").empty();
    if (byType) try {
            types = std::regex(jstr(tab, "types"));
        } catch (...) {
        }
    const bool heard = jflag(tab, "heard");
    const ui::Rect list{body.x, body.y + 42 * U, body.w, body.h - 42 * U};
    ui::Ui& g = c.gui();
    const ui::Rect in = g.beginScroll(ui::widgetId("hv.journal", H.journalTab), list);
    float y = in.y;
    int shown = 0;
    for (std::size_t i = H.chron.size(); i-- > 0;) {
        const Json& e = H.chron[i];
        const std::string ty = jstr(e, "type");
        if (byType && !std::regex_search(ty, types)) continue;
        bool mine = false;
        for (const auto& w : jarr(e, "who"))
            if (w.is_number() && w.get<long long>() == c.meId()) mine = true;
        if (heard && mine) continue;
        const bool fight = std::regex_search(ty, std::regex("battle|raid|war|duel|fight|death|kill"));
        const ui::Colour ic = fight ? pal::bad : heard || !mine ? pal::acc : pal::text;
        c.glyph(fight ? "drop" : !mine ? "eye" : "scroll", in.x, y + 3 * U, 18 * U, ic, pal::panel2);
        c.text(in.x + 30 * U, y, c.L("ui2d.day", {{"n", std::to_string(int(jnum(e, "day")) + 1)}}) + " · " + jstr(e, "t"), pal::dim, 12 * U);
        y += c.textH(12 * U) + 2 * U;
        for (const auto& l : c.wrap(jstr(e, "text"), in.w - 34 * U, 16 * U)) {
            c.text(in.x + 30 * U, y, l, pal::text, 16 * U);
            y += c.textH(16 * U) + 2 * U;
        }
        y += 10 * U;
        if (++shown >= 120) break;
    }
    if (shown == 0) {
        c.text(in.x, y, c.L("ui2d.chronicle.empty"), pal::dim, 15 * U);
        y += 24 * U;
    }
    g.endScroll(y);
}

void gods(Ctx& c, HudFeed& f) {
    const float U = c.u();
    loadGods(c, f, false);
    const Json& ds = jarr(H.gods, "deities");
    const float rowH = 62 * U;
    bool close = false;
    const float h = 110 * U + 30 * U + float(std::max<std::size_t>(ds.size(), 1)) * rowH + 18 * U;
    const ui::Rect body = drawerBox(c, std::min(h, c.screenH() - 160 * U), c.L("ui2d.hv.rail.gods"), close);
    if (close) H.drawer.clear();
    float y = body.y;
    if (!jstr(H.gods, "name").empty()) {
        c.text(body.x, y, jstr(H.gods, "name"), pal::acc, 16 * U);
        y += 28 * U;
    }
    if (ds.empty()) c.text(body.x, y, c.L("ui2d.hv.gods.none"), pal::dim, 15 * U);
    for (const auto& g : ds) {
        if (y + rowH > body.bottom() + 10 * U) break;
        const double v = std::clamp(jnum(g, "favor"), -1.0, 1.0);
        const int pct = int(std::lround(v * 100));
        const std::string vs = (pct > 0 ? "+" : pct < 0 ? "-" : "") + std::to_string(std::abs(pct));
        const ui::Colour col = v < 0 ? pal::bad : pal::good;
        c.text(body.x, y, jstr(g, "name"), pal::text, 18 * U);
        c.text(body.right() - c.textW(vs, 14 * U), y + 2 * U, vs, col, 14 * U);
        y += 24 * U;
        const ui::Rect br{body.x, y, body.w, 10 * U};
        const float b = std::round(2 * U), iw = br.w - 2 * b, mid = br.x + b + iw / 2;
        c.fill(br.x, br.y, br.w, br.h, pal::fd);
        c.fill(br.x + b, br.y + b, iw, br.h - 2 * b, ui::Colour(0, 0, 0, 0.4f));
        const float fw = std::round(iw / 2 * float(std::abs(v)));
        c.fill(v < 0 ? mid - fw : mid, br.y + b, fw, br.h - 2 * b, col);
        c.fill(mid - U, br.y - 4 * U, 2 * U, br.h + 8 * U, pal::dim);
        y += 16 * U;
        std::string note = jstr(g, "domainName");
        if (!jstr(g, "beltName").empty()) note += (note.empty() ? "" : " · ") + jstr(g, "beltName");
        c.text(body.x, y, c.fit(note, body.w, 15 * U), pal::dim, 15 * U);
        y += rowH - 40 * U;
    }
}

} // namespace

void hudV2Reset() { H = Hud{}; }
void hudV2Drawer(const std::string& id) { H.drawer = id; }

void drawHudV2(Ctx& c, Screens& s, HudFeed& f) {
    f.top = 24 * c.u();
    // LR-192: LR_2D_PERF=1: where the HUD's time goes, every 60 frames
    static const bool perf = SDL_getenv("LR_2D_PERF") != nullptr;
    static double acc[5] = {0, 0, 0, 0, 0};
    static int frames = 0;
    Uint64 t0 = SDL_GetPerformanceCounter();
    auto lap = [&](int i) {
        const Uint64 t1 = SDL_GetPerformanceCounter();
        acc[i] += double(t1 - t0) * 1000.0 / double(SDL_GetPerformanceFrequency());
        t0 = t1;
    };
    plate(c, s, f);
    lap(0);
    kinColumn(c, f);
    lap(1);
    clock(c, s, f);
    lap(2);
    rail(c, s, f);
    lap(3);
    news(c, f);
    lap(4);
    if (perf && ++frames >= 60) {
        char buf[160];
        std::snprintf(buf, sizeof buf, "perf hud: plate %.2f kin %.2f clock %.2f rail %.2f news %.2f", acc[0] / frames, acc[1] / frames, acc[2] / frames,
                      acc[3] / frames, acc[4] / frames);
        std::cout << buf << std::endl;
        for (double& a : acc) a = 0;
        frames = 0;
    }
    if (s.any()) return;
    if (H.drawer == "journal") journal(c, f);
    else if (H.drawer == "gods") gods(c, f);
}

bool hudV2Key(Ctx& c, Screens& s, SDL_Scancode sc) {
    if (sc == SDL_SCANCODE_ESCAPE && !H.drawer.empty() && !s.any()) {
        H.drawer.clear();
        return true;
    }
    if (s.any()) return false;
    if (buildActive(s) && sc != SDL_SCANCODE_B) return false;   // LR-192: the build's own keys (R turns) come first
    for (const auto& r : c.hudV2().value("rail", Json::array())) {
        const std::string k = jstr(r, "key");
        if (k.size() == 1 && k[0] >= 'A' && k[0] <= 'Z' && sc == SDL_Scancode(SDL_SCANCODE_A + (k[0] - 'A'))) {
            railGo(c, s, r);
            return true;
        }
    }
    return false;
}

} // namespace game2d

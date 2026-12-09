// The main menu and what it leads to, in the window (port of web/menu.js):
// Continue, New game (seed, world size, season -> the world is made -> whom to
// be: a person of a family or a newcomer with a backstory, or only watch),
// Save, Load (slots 1-6 and the autosave 0), Quit. And the chronicle (J).
// Routes: /api/menu, /api/newgame, /api/dynasties, /api/begin, /api/save,
// /api/load, /api/delete, /api/quit, /api/chronicle.
#include <algorithm>
#include <ctime>
#include <random>
#include <set>
#include <cmath>
#include <cstdio>

#include "native/ctx2d.hpp"

namespace game2d {

namespace {

std::string randomSeed() {
    static std::mt19937 rng{std::random_device{}()};
    return std::to_string(rng() % 1000000000u);
}

std::string sizeName(const Json& M, const std::string& id) {
    const Json o = M.value("options", Json::object());   // kept: jarr of a temporary dangles
    for (const auto& s : jarr(o, "sizes"))
        if (jstr(s, "id") == id) return jstr(s, "name");
    return id;
}

std::string when(double sec) {
    if (sec <= 0) return "";
    const std::time_t t = std::time_t(sec);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char b[32];
    std::strftime(b, sizeof b, "%d.%m %H:%M", &tm);
    return b;
}

// a "working" body while a long call runs behind the next frame
bool busy(Ctx& c, Win& w, const ui::Rect& body) {
    const std::string b = jstr(w.data, "busy");
    if (b.empty()) return false;
    c.textC(body.x + body.w / 2, body.y + body.h / 2 - 20 * c.u(), b, pal::gold, 20 * c.u(), true);
    return true;
}

// a big menu button
bool big(Ctx& c, const char* id, int i, const ui::Rect& r, const std::string& label, bool on = true) {
    c.layoutHit(r);
    return c.gui().button(ui::widgetId(id, i), r, label, on);
}

void openMain(Ctx& c, Screens& s);
void openNew(Ctx& c, Screens& s);

void openLineage(Ctx& c, Screens& s, const std::string& belt = "");
void openPick(Ctx& c, Screens& s);
void openSaves(Ctx& c, Screens& s, const std::string& mode);
void openNet(Ctx& c, Screens& s);
void openWorldSet(Ctx& c, Screens& s);   // LR-301

// --- the main menu -------------------------------------------------------------
// LR-189 (LR-177): the main menu and the new lineage screen of the design Menu.dc.html: whole
// screens over the world, laid out on 1920x1080 and scaled to the screen (K).
float Kof(Ctx& c) { return std::min(c.screenW() / 1920.0f, c.screenH() / 1080.0f); }
bool overR(Ctx& c, const ui::Rect& r) { c.layoutHit(r); return r.contains(c.input().mouseX, c.input().mouseY); }
bool clickR(Ctx& c, const ui::Rect& r) { return c.input().pressed && overR(c, r); }
// LR-205: a tip by the pointer: lines ("\n") wrapped to a width, kept on the screen
void tipBox(Ctx& c, const std::string& t) {
    static const bool layoutRun = SDL_getenv("LR_2D_LAYOUT_CHECK") != nullptr;   // a tip over the texts is no layout fault
    if (layoutRun) return;
    const float U = c.u(), px = 13 * U, maxW = 420 * U;
    std::vector<std::string> rows;
    std::size_t a = 0;
    while (a <= t.size()) {
        const std::size_t b = std::min(t.find('\n', a), t.size());
        for (auto& r : c.wrap(t.substr(a, b - a), maxW, px)) rows.push_back(std::move(r));
        a = b + 1;
    }
    float tw = 0;
    for (const auto& r : rows) tw = std::max(tw, c.textW(r, px));
    const float lh = c.textH(px) + 3 * U, bw = tw + 16 * U, bh = float(rows.size()) * lh + 10 * U;
    const ui::Input& in = c.input();
    float x = in.mouseX + 18 * U, y = in.mouseY + 20 * U;
    if (x + bw > c.screenW() - 4 * U) x = in.mouseX - bw - 8 * U;
    if (y + bh > c.screenH() - 4 * U) y = in.mouseY - bh - 8 * U;
    x = std::max(4 * U, x), y = std::max(4 * U, y);
    c.fill(x, y, bw, bh, pal::fd);
    c.fill(x + U, y + U, bw - 2 * U, bh - 2 * U, pal::panel);
    for (std::size_t k = 0; k < rows.size(); ++k) c.text(x + 8 * U, y + 5 * U + float(k) * lh, rows[k], pal::text, px);
}

// LR-288: the setting the player picked last on a new-game screen ("": the one in play)
std::string gPickedSetting;
// LR-301: the world modules' choice for the next world (sim/world_modules.hpp: {modules, options},
// only the changes from the defaults); the world settings screen keeps it, /api/newgame takes it
Json gWorldModules = Json::object();

// LR-288: a row of chips, one per setting, in `r`; a click reads that setting's choices into the
// window (w.data M.options, setting) and starts its belt over. True when the choices changed.
// `tip`: the hovered setting's name, description and age (drawn last by the screen).
bool pickSetting(Ctx& c, Win& w, const ui::Rect& r, float K, std::string& tip) {
    const Json o = w.data["M"].value("options", Json::object());
    const Json& sets = jarr(o, "settings");
    if (sets.size() < 2) return false;
    const float gap = 6 * K, cw = (r.w - gap * float(sets.size() - 1)) / float(sets.size());
    int i = 0;
    for (const auto& st : sets) {
        const bool on = jstr(st, "id") == jstr(w.data, "setting");
        const ui::Rect b{r.x + float(i) * (cw + gap), r.y, cw, r.h};
        c.fill(b.x, b.y, b.w, b.h, on ? pal::acc : pal::fd);
        c.fill(b.x + 2 * K, b.y + 2 * K, b.w - 4 * K, b.h - 4 * K, on ? pal::acc : pal::panel);
        c.textC(b.x + b.w / 2, b.y + 4 * K, c.fit(jstr(st, "name"), b.w - 12 * K, 14 * K), on ? pal::onAcc : pal::text, 14 * K);
        if (overR(c, b)) tip = jstr(st, "name") + "\n" + jstr(st, "desc") + (jstr(st, "tech").empty() ? "" : "\n" + jstr(st, "tech"));
        if (clickR(c, b) && !on) {
            const Json res = c.post("/api/setting_options", {{"setting", jstr(st, "id")}});
            if (jstr(res, "result") != "ok") {
                c.toast(jstr(res, "result"));
                return false;
            }
            w.data["M"]["options"] = res["options"];
            w.data["setting"] = jstr(st, "id");
            gPickedSetting = jstr(st, "id");
            w.data["belt"] = "";
            for (const auto& bl : jarr(res["options"], "belts"))
                if (jflag(bl, "home") || jstr(w.data, "belt").empty()) w.data["belt"] = jstr(bl, "id");
            w.data["founder"] = 0;
            w.data["region"] = 0;
            return true;
        }
        ++i;
    }
    return false;
}
ui::Colour tcol(const lr::client2d::Theme2d* t, const char* k, const ui::Colour& d) {
    if (!t) return d;
    const lr::client2d::Rgba32 v = t->colour(k, 0);
    if (v == 0) return d;
    return ui::Colour::rgb(int(v >> 24 & 0xff), int(v >> 16 & 0xff), int(v >> 8 & 0xff), float(v & 0xff) / 255.0f);
}
// the dark from the left the menu stands on: .94 to .86 over a third, to nothing at 62%
void leftDark(Ctx& c, float W, float H, float a0) {
    const int n = 48;
    for (int i = 0; i < n; ++i) {
        const float f = (float(i) + 0.5f) / n;
        const float a = f < 0.34f ? a0 - (a0 - 0.86f) * f / 0.34f : f < 0.62f ? 0.86f - 0.66f * (f - 0.34f) / 0.28f : 0.2f * (1 - (f - 0.62f) / 0.38f);
        c.fill(W * float(i) / n, 0, W / n + 1, H, ui::Colour(6 / 255.0f, 5 / 255.0f, 4 / 255.0f, std::clamp(a, 0.0f, 1.0f)));
    }
}

void openMain(Ctx& c, Screens& s) {
    auto w = std::make_unique<Win>();
    w->id = "menu";
    w->title = c.L("ui2d.menu.title");
    w->bare = true;
    w->data = c.get("/api/menu");
    if (jid(w->data, "me") > 0) w->data["dyn"] = c.get("/api/dynasty");
    w->render = [&s](Ctx& c, Win& w, const ui::Rect& S) {
        const float K = Kof(c);
        const Json& M = w.data;
        const bool inGame = jid(M, "me") > 0;
        leftDark(c, S.w, S.h, 0.94f);
        const ui::Colour light = pal::hex("#f2e8d6"), soft = pal::hex("#cbbba0"), grey = pal::hex("#a89a86");
        // the crest: ornament, the title, the line under it, ornament
        const float x0 = 120 * K;
        float y = 150 * K;
        const lr::client2d::Theme2d& th = c.theme();
        const float oh = th.ornamentH() > 0 ? float(th.ornamentH()) * std::max(1.0f, std::round(float(th.ornamentScale) * c.u())) : 0;
        if (oh > 0) c.ornament(x0, y, 520 * K);
        y += oh + 18 * K;
        const std::string crest = c.L("ui2d.menu.crest");
        float csz = 168 * K;
        if (const float cw = c.headW(crest, csz); cw > 900 * K) csz *= 900 * K / cw;
        c.head(x0, y, crest, light, csz);
        y += csz + 6 * K;
        c.text(x0, y, c.L("ui2d.menu.tagline"), soft, 30 * K);
        y += 46 * K;
        if (oh > 0) c.ornament(x0, y, 520 * K);
        // the items, each with a line under its name
        y = std::max(y + oh + 40 * K, 520 * K);
        bool anySave = false;
        for (const auto& sv : jarr(M, "saves")) anySave = anySave || jflag(sv, "used");
        int idx = 0;
        auto item = [&](const char* key, const std::string& sub, bool on) {
            const ui::Rect r{x0, y, 560 * K, (sub.empty() ? 52 : 70) * K};
            const bool first = idx++ == 0;
            if (first) c.fill(r.x, r.y, r.w, r.h, ui::Colour(1, 1, 1, 0.04f));
            if (on && overR(c, r)) c.fill(r.x, r.y, r.w, r.h, ui::Colour(1, 1, 1, 0.07f));
            c.fill(r.x, r.y, 6 * K, r.h, on && overR(c, r) ? light : first ? pal::acc : ui::Colour(0, 0, 0, 0));
            c.head(r.x + 26 * K, r.y + 8 * K, c.L(std::string("ui2d.menu.") + key), on ? light : grey.withAlpha(0.5f), 36 * K);
            if (!sub.empty()) c.text(r.x + 26 * K, r.y + 48 * K, c.fit(sub, r.w - 40 * K, 17 * K), grey, 17 * K);
            y += r.h + 4 * K;
            return on && clickR(c, r);
        };
        std::string cont;
        if (inGame) {
            const Json& d = M.contains("dyn") ? M["dyn"] : Json();
            cont = jstr(d, "name");
            if (!jstr(d, "meName").empty()) cont += (cont.empty() ? "" : " · ") + jstr(d, "meName");
        }
        if (inGame && item("continue", cont, true)) w.closing = true;
        if (!inGame && jnum(M, "players_online", 0) > 1 && item("join", "", true)) {
            w.closing = true;
            openPick(c, s);
        }
        if (item("new_lineage", c.L("ui2d.menu.new_lineage.sub"), true)) {
            w.closing = true;
            s.open("lineage");
        }
        if (inGame && item("save", "", true)) {
            w.closing = true;
            openSaves(c, s, "save");
        }
        if (item("load", "", anySave)) {
            w.closing = true;
            openSaves(c, s, "load");
        }
        if (item("settings", "", true)) {   // LR-205
            w.closing = true;
            s.open("settings");
        }
        if (item("net", "", true)) {
            w.closing = true;
            openNet(c, s);
        }
        if (item("quit", "", true)) c.quitGame();
        const Json g = M.value("game", Json::object());
        c.text(x0, S.h - 44 * K, c.L("ui2d.menu.footer", {{"seed", jstr(g, "seed")}, {"size", sizeName(M, jstr(g, "size"))}}), pal::hex("#7a6e60"), 14 * K);
    };
    s.push(std::move(w));
}

// --- the new lineage ---------------------------------------------------------------
void openLineage(Ctx& c, Screens& s, const std::string& beltArg) {
    auto w = std::make_unique<Win>();
    w->id = "lineage";
    w->title = c.L("ui2d.nl.title");
    w->bare = true;
    w->data = {{"M", c.get("/api/menu")}, {"belt", ""}, {"name", ""}, {"founder", 0}, {"region", 0}, {"harsh", ""}, {"size", ""}, {"historic", true}};
    // LR-288: the setting picked last (here or on the fine screen): its choices, when it is not the one in play
    if (!gPickedSetting.empty() && gPickedSetting != jstr(w->data["M"].value("options", Json::object()), "setting")) {
        const Json r = c.post("/api/setting_options", {{"setting", gPickedSetting}});
        if (jstr(r, "result") == "ok") w->data["M"]["options"] = r["options"];
    }
    w->data["setting"] = jstr(w->data["M"].value("options", Json::object()), "setting");
    {
        const Json o = w->data["M"].value("options", Json::object());
        for (const auto& b : jarr(o, "belts"))
            if (jflag(b, "home") || jstr(w->data, "belt").empty()) w->data["belt"] = jstr(b, "id");
        for (const auto& b : jarr(o, "belts"))
            if (beltArg.empty() ? jflag(b, "home") : jstr(b, "id") == beltArg) w->data["belt"] = jstr(b, "id");   // shots: LR_2D_OPEN_ARG
        w->data["harsh"] = jstr(o.value("lineage", Json::object()), "default_harshness");
        w->data["size"] = jstr(o.value("defaults", Json::object()), "size");
    }
    w->onClose = [](Ctx& c, Win&) { c.previewTheme(""); };
    w->render = [&s](Ctx& c, Win& w, const ui::Rect& S) {
        const float K = Kof(c);
        ui::Ui& g = c.gui();
        const Json o = w.data["M"].value("options", Json::object());
        const Json lin = o.value("lineage", Json::object());
        const std::string belt = jstr(w.data, "belt");
        std::string culture;
        for (const auto& b : jarr(o, "belts"))
            if (jstr(b, "id") == belt) culture = jstr(b, "culture");
        c.previewTheme(culture);
        c.fill(S.x, S.y, S.w, S.h, ui::Colour(6 / 255.0f, 5 / 255.0f, 4 / 255.0f, 0.78f));
        const ui::Colour light = pal::hex("#f2e8d6"), grey = pal::hex("#a89a86");
        if (!jstr(w.data, "busy").empty()) {
            c.textC(S.w / 2, S.h / 2 - 20 * K, jstr(w.data, "busy"), light, 30 * K);
            return;
        }
        // the head
        {
            const std::string back = c.L("ui2d.nl.back");
            const ui::Rect br{40 * K, 44 * K, c.textW(back, 16 * K) + 10 * K, 30 * K};
            c.text(br.x, br.y + 4 * K, back, overR(c, br) ? light : grey, 16 * K);
            if (clickR(c, br)) {
                w.closing = true;
                openMain(c, s);
                return;
            }
            const float tx = br.right() + 22 * K;
            c.head(tx, 30 * K, c.L("ui2d.nl.title"), light, 52 * K);
            c.text(tx + c.headW(c.L("ui2d.nl.title"), 52 * K) + 22 * K, 50 * K, c.L("ui2d.nl.tagline"), grey, 20 * K);
        }
        // LR-288: the setting of the world: one chip each over the cultures (430 wide, 24 high, 92..116)
        std::string setTip;
        if (pickSetting(c, w, {40 * K, 92 * K, 430 * K, 24 * K}, K, setTip)) return;
        const Json B = lin.value("belts", Json::object()).value(belt, Json::object());
        // --- the cultures, each in its own colours ---
        {
            const Json& belts = jarr(o, "belts");
            const float cx = 40 * K, cw = 430 * K, gap = 10 * K;
            const float ch = std::min(166 * K, (900 * K - gap * float(std::max<std::size_t>(1, belts.size()) - 1)) / float(std::max<std::size_t>(1, belts.size())));
            float y = 124 * K;
            for (const auto& b : belts) {
                const std::string bid = jstr(b, "id");
                const lr::client2d::Theme2d* t = c.themeOf(jstr(b, "culture"));
                const ui::Colour panel = tcol(t, "panel", pal::panel), fd = tcol(t, "fd", pal::fd), fl = tcol(t, "fl", pal::fl), ink = tcol(t, "ink", pal::text),
                                 dim = tcol(t, "dim", pal::dim), acc = tcol(t, "acc", pal::acc);
                const bool on = bid == belt;
                const ui::Rect r{cx, y, cw, ch};
                if (on) c.fill(r.x - 4 * K, r.y - 4 * K, r.w + 8 * K, r.h + 8 * K, acc);
                c.fill(r.x, r.y, r.w, r.h, fd);
                c.fill(r.x + 4 * K, r.y + 4 * K, r.w - 8 * K, r.h - 8 * K, panel);
                if (!on) c.frame(r.x + 7 * K, r.y + 7 * K, r.w - 14 * K, r.h - 14 * K, fl, std::max(1.0f, 3 * K));
                c.fill(r.x + 10 * K, r.y + 12 * K, r.w - 20 * K, std::max(2.0f, 6 * K), acc.withAlpha(0.8f));
                const Json Bb = lin.value("belts", Json::object()).value(bid, Json::object());
                c.head(r.x + 16 * K, r.y + 26 * K, c.fitHead(jstr(b, "culture_name"), r.w * 0.6f, 28 * K), ink, 28 * K);
                const std::string faith = jstr(Bb, "faith");
                c.text(r.right() - 16 * K - c.textW(faith, 14 * K), r.y + 34 * K, c.fit(faith, r.w * 0.35f, 14 * K), dim, 14 * K);
                c.text(r.x + 16 * K, r.y + 60 * K, c.fit(jstr(b, "name"), r.w - 32 * K, 14 * K), acc, 14 * K);
                const auto rows = c.wrap(jstr(Bb, "blurb"), r.w - 32 * K, 15 * K);
                for (std::size_t k = 0; k < rows.size() && float(k) * 20 * K + 84 * K < ch - 14 * K; ++k)
                    c.text(r.x + 16 * K, r.y + 82 * K + float(k) * 20 * K, rows[k], dim, 15 * K);
                if (clickR(c, r) && !on) {
                    w.data["belt"] = bid;
                    w.data["founder"] = 0;
                }
                y += ch + gap;
            }
        }
        // --- the middle: the name, the founder, the place, the size, the harshness ---
        const ui::Rect P{500 * K, 124 * K, 880 * K, 900 * K};
        c.panel(P);
        const lr::client2d::Theme2d& th = c.theme();
        // LR-197: a drawn culture frame is the ornament and is thick: the content keeps inside it
        const float pin = c.frameIn(P);
        const bool drawn = pin > float(th.border) * c.u() + 0.5f;
        const float oh = drawn ? 0 : th.ornamentH() > 0 ? float(th.ornamentH()) * std::max(1.0f, std::round(float(th.ornamentScale) * c.u())) : 0;
        if (oh > 0) c.ornament(P.x + 10 * K, P.y + 10 * K, P.w - 20 * K);
        float x = P.x + std::max(28 * K, pin + 14 * K), y = P.y + std::max(20 * K + oh + 10 * K, pin + 12 * K);
        const float iw = P.w - 2 * (x - P.x);
        auto lab = [&](const std::string& k) {
            c.text(x, y, c.L("ui2d.nl." + k), pal::acc, 13 * K);
            y += 24 * K;
        };
        lab("house_name");
        {
            std::string name = jstr(w.data, "name");
            if (g.textField(ui::widgetId("nl.name"), {x, y, iw, 52 * K}, name, c.L("ui2d.nl.house_hint"), 40)) w.data["name"] = name;
            y += 70 * K;
        }
        std::string tip;   // LR-205: drawn last, over all
        lab("founder");
        {
            const Json& fs = jarr(B, "founders");
            const int n = std::max(1, int(fs.size()));
            const float fw = (iw - 8 * K * float(n - 1)) / float(n), fh = 150 * K;
            int i = 0;
            for (const auto& f : fs) {
                const bool on = i == w.data.value("founder", 0);
                const ui::Rect r{x + float(i) * (fw + 8 * K), y, fw, fh};
                c.fill(r.x, r.y, r.w, r.h, on ? pal::acc : pal::fd);
                c.fill(r.x + 3 * K, r.y + 3 * K, r.w - 6 * K, r.h - 6 * K, on ? pal::panel2 : pal::panel);
                c.head(r.x + 12 * K, r.y + 10 * K, c.fitHead(jstr(f, "name"), r.w - 24 * K, 17 * K), pal::text, 17 * K);
                // LR-205: the card shows what it can whole; a cut story or gift ends in "…" and the
                // whole founder is in the tip by the pointer
                float ty = r.y + 36 * K;
                const auto rows = c.wrap(jstr(f, "desc"), r.w - 24 * K, 14 * K);
                const std::size_t fitN = 3;
                for (std::size_t k = 0; k < rows.size() && k < fitN; ++k) {
                    const bool last = k + 1 == fitN && rows.size() > fitN;
                    c.text(r.x + 12 * K, ty, last ? c.fit(rows[k] + " …", r.w - 24 * K, 14 * K) : rows[k], on ? pal::text : pal::dim, 14 * K);
                    ty += 18 * K;
                }
                const std::string gift = "+ " + jstr(f, "gift"), curse = "- " + jstr(f, "curse");
                const float lh = c.textH(14 * K) + 3 * K, cy = r.bottom() - 8 * K - lh;   // by the font's own height: no overlap
                c.text(r.x + 12 * K, cy - lh, c.fit(gift, r.w - 24 * K, 14 * K), pal::good, 14 * K);
                c.text(r.x + 12 * K, cy, c.fit(curse, r.w - 24 * K, 14 * K), pal::bad, 14 * K);
                if (overR(c, r)) tip = jstr(f, "name") + "\n" + jstr(f, "desc") + "\n" + gift + "\n" + curse;
                if (clickR(c, r)) w.data["founder"] = i;
                ++i;
            }
            y += fh + 22 * K;
        }
        // two columns: the place of the hearth, the size of the world
        {
            const float hw = (iw - 18 * K) / 2;
            float y2 = y;
            auto list = [&](float lx, float& ly, const std::string& title, const Json& items, const std::string& cur, const char* key, bool byIndex) {
                c.text(lx, ly, title, pal::acc, 13 * K);
                ly += 24 * K;
                int i = 0;
                for (const auto& it : items) {
                    const bool on = byIndex ? i == w.data.value(key, 0) : jstr(it, "id") == cur;
                    const ui::Rect r{lx, ly, hw, 52 * K};
                    c.fill(r.x, r.y, r.w, r.h, on ? pal::panel2 : ui::Colour(0, 0, 0, 0));
                    c.fill(r.x, r.y, 5 * K, r.h, on ? pal::acc : pal::fd);
                    c.text(r.x + 14 * K, r.y + 6 * K, c.fit(jstr(it, "name"), r.w - 20 * K, 17 * K), pal::text, 17 * K);
                    c.text(r.x + 14 * K, r.y + 29 * K, c.fit(jstr(it, "desc"), r.w - 20 * K, 14 * K), pal::dim, 14 * K);
                    if (clickR(c, r)) {
                        if (byIndex) w.data[key] = i;
                        else w.data[key] = jstr(it, "id");
                    }
                    ly += 56 * K;
                    ++i;
                }
            };
            list(x, y, c.L("ui2d.nl.region"), jarr(lin, "regions"), "", "region", true);
            Json sizes = Json::array();
            for (const auto& sz : jarr(o, "sizes")) sizes.push_back({{"id", jstr(sz, "id")}, {"name", jstr(sz, "name")}, {"desc", jstr(sz, "desc")}});
            list(x + hw + 18 * K, y2, c.L("ui2d.nl.size"), sizes, jstr(w.data, "size"), "size", false);
            y = std::max(y, y2) + 16 * K;
        }
        lab("harsh");
        {
            const Json& hs = jarr(lin, "harshness");
            const int n = std::max(1, int(hs.size()));
            const float bw = (iw - 6 * K * float(n - 1)) / float(n);
            int i = 0;
            for (const auto& h : hs) {
                const bool on = jstr(h, "id") == jstr(w.data, "harsh");
                const ui::Rect r{x + float(i) * (bw + 6 * K), y, bw, 58 * K};
                c.fill(r.x, r.y, r.w, r.h, pal::fd);
                c.fill(r.x + 3 * K, r.y + 3 * K, r.w - 6 * K, r.h - 6 * K, on ? pal::acc : pal::panel);
                c.text(r.x + 12 * K, r.y + 8 * K, jstr(h, "name"), on ? pal::onAcc : pal::text, 17 * K);
                c.text(r.x + 12 * K, r.y + 32 * K, c.fit(jstr(h, "desc"), r.w - 24 * K, 13 * K), on ? pal::onAcc : pal::dim, 13 * K);
                if (clickR(c, r)) w.data["harsh"] = jstr(h, "id");
                ++i;
            }
        }
        // --- the right: the culture's card, the note, the fine settings, the start ---
        const float rx = 1410 * K, rw = 470 * K;
        float ry = 124 * K;
        {
            std::string cname;
            for (const auto& b : jarr(o, "belts"))
                if (jstr(b, "id") == belt) cname = jstr(b, "culture_name");
            std::vector<std::pair<std::string, std::string>> rows = {{c.L("ui2d.nl.i.gods"), ""}, {c.L("ui2d.nl.i.law"), jstr(B, "law")},
                                                                     {c.L("ui2d.nl.i.mat"), jstr(B, "mat")}, {c.L("ui2d.nl.i.funeral"), jstr(B, "funeral")}};
            for (const auto& gname : jarr(B, "gods")) rows[0].second += (rows[0].second.empty() ? "" : ", ") + gname.get<std::string>();
            // LR-197: the frame's band first, then the rows inside it
            const float in = std::max(20 * K, c.frameIn({rx, ry, rw, 300 * K}) + 10 * K);
            float h = 50 * K + 2 * in;
            for (const auto& [k, v] : rows) h += float(std::max<std::size_t>(1, c.wrap(v, rw - 2 * in - 120 * K, 15 * K).size())) * 20 * K + 6 * K;
            const ui::Rect r{rx, ry, rw, h};
            c.panel(r);
            c.head(r.x + in, r.y + in - 4 * K, c.fitHead(cname, rw - 2 * in, 28 * K), pal::text, 28 * K);
            float yy = r.y + in + 40 * K;
            for (const auto& [k, v] : rows) {
                c.text(r.x + in, yy, k, pal::dim, 15 * K);
                for (const auto& row : c.wrap(v, rw - 2 * in - 120 * K, 15 * K)) c.text(r.x + in + 120 * K, yy, row, pal::text, 15 * K), yy += 20 * K;
                yy += 6 * K;
            }
            ry = r.bottom() + 14 * K;
        }
        {
            const float in = std::max(20 * K, c.frameIn({rx, ry, rw, 300 * K}) + 10 * K);
            const auto rows = c.wrap(c.L("ui2d.nl.note"), rw - 2 * in, 15 * K);
            const ui::Rect r{rx, ry, rw, 2 * in + float(rows.size()) * 20 * K + 44 * K + 44 * K};
            c.panel(r);
            float yy = r.y + in;
            for (const auto& row : rows) c.text(r.x + in, yy, row, pal::text, 15 * K), yy += 20 * K;
            {   // LR-287: the historic orders (the canon) or the orders the back-story grows; the look comes later from Claude Design
                const bool on = w.data.value("historic", true);
                const std::string lab = c.L("ui2d.nl.historic");
                const ui::Rect hr{r.x + in, yy + 6 * K, std::min(rw - 2 * in, 30 * K + c.textW(lab, 15 * K) + 12 * K), 30 * K};
                c.frame(hr.x, hr.y, 30 * K, 30 * K, pal::fd, std::max(1.0f, 2 * K));
                if (on) c.fill(hr.x + 7 * K, hr.y + 7 * K, 16 * K, 16 * K, pal::acc);
                c.text(hr.x + 40 * K, hr.y + 6 * K, c.fit(lab, hr.w - 40 * K, 15 * K), overR(c, hr) ? pal::acc : pal::text, 15 * K);
                if (overR(c, hr)) tip = c.L("ui2d.nl.historic.desc");
                if (clickR(c, hr)) w.data["historic"] = !on;
            }
            const std::string fine = c.L("ui2d.nl.fine"), mods = c.L("ui2d.nl.world");
            const float half = (rw - 2 * in - 10 * K) / 2;
            const ui::Rect fr{r.x + in, r.bottom() - in - 34 * K, std::min(half, c.textW(fine, 15 * K) + 24 * K), 30 * K};
            c.frame(fr.x, fr.y, fr.w, fr.h, pal::fd, std::max(1.0f, 2 * K));
            c.text(fr.x + 12 * K, fr.y + 6 * K, c.fit(fine, fr.w - 24 * K, 15 * K), overR(c, fr) ? pal::acc : pal::text, 15 * K);
            if (clickR(c, fr)) {
                w.closing = true;
                openNew(c, s);
                return;
            }
            // LR-301: the world settings (the world modules: what the world is made with, how often fate strikes)
            const ui::Rect mr{fr.right() + 10 * K, fr.y, std::min(half, c.textW(mods, 15 * K) + 24 * K), 30 * K};
            c.frame(mr.x, mr.y, mr.w, mr.h, pal::fd, std::max(1.0f, 2 * K));
            c.text(mr.x + 12 * K, mr.y + 6 * K, c.fit(mods, mr.w - 24 * K, 15 * K), overR(c, mr) ? pal::acc : pal::text, 15 * K);
            if (overR(c, mr)) tip = c.L("ui2d.nl.world.desc");
            if (clickR(c, mr)) {
                gPickedSetting = jstr(w.data, "setting");
                w.closing = true;
                openWorldSet(c, s);
                return;
            }
        }
        // the start
        const ui::Rect sb{rx, 124 * K + 900 * K - 84 * K, rw, 80 * K};
        c.fill(sb.x, sb.y + 8 * K, sb.w, sb.h, ui::Colour(0, 0, 0, 0.45f));
        c.fill(sb.x, sb.y, sb.w, sb.h, pal::fd);
        c.fill(sb.x + 4 * K, sb.y + 4 * K, sb.w - 8 * K, sb.h - 8 * K, overR(c, sb) ? pal::acc2 : pal::acc);
        const std::string go = c.L("ui2d.nl.start");
        c.head(sb.x + (sb.w - c.headW(go, 36 * K)) / 2, sb.y + 18 * K, go, pal::onAcc, 36 * K);
        if (tip.empty()) tip = setTip;
        if (!tip.empty()) tipBox(c, tip);
        if (clickR(c, sb)) {
            w.data["busy"] = c.L("ui2d.ng.making");
            Win* wp = &w;
            s.later([&c, &s, wp] {
                const Json o2 = wp->data["M"].value("options", Json::object());
                const Json lin2 = o2.value("lineage", Json::object());
                const std::string bl = jstr(wp->data, "belt");
                const Json& regs = jarr(lin2, "regions");
                const int ri = wp->data.value("region", 0);
                const std::string region = ri < int(regs.size()) ? jstr(regs[std::size_t(ri)], "id") : "";
                const Json r = c.post("/api/newgame", {{"seed", randomSeed()}, {"size", jstr(wp->data, "size")}, {"season", ""}, {"belt", bl},
                                                       {"region", region}, {"harsh", jstr(wp->data, "harsh")}, {"setting", jstr(wp->data, "setting")},
                                                       {"historic", wp->data.value("historic", true)}, {"modules", gWorldModules}});
                if (jstr(r, "result") != "ok") {
                    c.toast(jstr(r, "text").empty() ? jstr(r, "result") : jstr(r, "text"));
                    if (s.isOpen("lineage")) wp->data.erase("busy");
                    return;
                }
                c.worldChanged(Json::object());
                // the head of the full village's chief house, as the pick screen offers first
                long long id = -1;
                const Json fams = c.get("/api/dynasties").value("families", Json::array());
                for (const auto& f : fams)
                    for (const auto& p : jarr(f, "people"))
                        if (id < 0 && jflag(f, "full") && jflag(p, "chief")) id = jid(p, "id");
                if (id < 0)
                    for (const auto& f : fams)
                        for (const auto& p : jarr(f, "people"))
                            if (id < 0 && jflag(p, "head")) id = jid(p, "id");
                const Json bj = lin2.value("belts", Json::object()).value(bl, Json::object());   // kept: jarr of a temporary dangles
                const Json& fs = jarr(bj, "founders");
                const int fi = wp->data.value("founder", 0);
                Json lineage = {{"name", jstr(wp->data, "name")}};
                if (fi < int(fs.size())) lineage["founder"] = jstr(fs[std::size_t(fi)], "id");
                const Json b = c.post("/api/begin", {{"id", id}, {"lineage", lineage}});
                if (jstr(b, "result") != "ok") {
                    c.toast(jstr(b, "text").empty() ? jstr(b, "result") : jstr(b, "text"));
                    wp->closing = true;
                    openPick(c, s);
                    return;
                }
                wp->closing = true;
                c.previewTheme("");
                c.select(id);
                c.setFollow(true);
                c.refresh();
            });
        }
    };
    s.push(std::move(w));
}

// --- LR-301: the world settings (the world modules, sim/world_modules.hpp) ---------------------------
// The approved mock-up (Claude Design canvas "Настройка мира"): the setting's chips in the head, the
// categories on the left, the modules of the category on the right (a switch, the name, what it is, why
// it is off, its options), "as designed" and "done" at the foot. Laid out on 1920x1080 like the lineage
// screen. The choice lives in gWorldModules until /api/newgame takes it; each change asks the game
// again (/api/world_modules) what is on, since a requirement or a conflict turns others off.
namespace {

// a slider's value on its step (what the game will clamp it to as well)
double stepOf(const Json& o, double v) {
    const double lo = jnum(o, "min", 0.0), hi = jnum(o, "max", 1.0), st = jnum(o, "step", 0.0);
    v = std::clamp(v, lo, hi);
    if (st > 0) v = lo + std::round((v - lo) / st) * st;
    return v;
}
std::string valueText(const Json& o, double v) {
    const double st = jnum(o, "step", 0.0);
    char b[32];
    if (st >= 1.0 && std::floor(st) == st) std::snprintf(b, sizeof b, "%d", int(std::lround(v)));
    else {
        std::snprintf(b, sizeof b, "%.2f", v);
        std::string t = b;
        while (!t.empty() && t.back() == '0') t.pop_back();
        if (!t.empty() && t.back() == '.') t.pop_back();
        return t + "×";
    }
    return b;
}

void wsAsk(Ctx& c, Win& w) {
    const Json r = c.post("/api/world_modules", {{"setting", jstr(w.data, "setting")}, {"modules", gWorldModules}});
    if (jstr(r, "result") != "ok") {
        c.toast(jstr(r, "result"));
        return;
    }
    w.data["mods"] = r.value("modules", Json::array());
    gWorldModules = r.value("choice", Json::object());
    // the categories in the order their first modules come
    Json cats = Json::array();
    std::set<std::string> seen;
    for (const auto& m : jarr(w.data, "mods"))
        if (seen.insert(jstr(m, "category")).second) cats.push_back({{"id", jstr(m, "category")}, {"name", jstr(m, "category_name")}});
    w.data["cats"] = cats;
    bool known = false;
    for (const auto& ct : cats) known = known || jstr(ct, "id") == jstr(w.data, "cat");
    if (!known && !cats.empty()) w.data["cat"] = jstr(cats[0], "id");
}

void wsSet(Ctx& c, Win& w, const std::string& kind, const std::string& key, const Json& v) {
    if (!gWorldModules.is_object()) gWorldModules = Json::object();
    gWorldModules[kind][key] = v;
    wsAsk(c, w);
}

} // namespace

void openWorldSet(Ctx& c, Screens& s) {
    auto w = std::make_unique<Win>();
    w->id = "worldset";
    w->title = c.L("ui2d.ws.title");
    w->bare = true;
    w->data = {{"M", c.get("/api/menu")}, {"cat", "fate"}, {"scroll", 0}};
    const Json o0 = w->data["M"].value("options", Json::object());
    w->data["setting"] = gPickedSetting.empty() ? jstr(o0, "setting") : gPickedSetting;
    wsAsk(c, *w);
    w->render = [&s](Ctx& c, Win& w, const ui::Rect& S) {
        const float K = Kof(c);
        ui::Ui& g = c.gui();
        const ui::Colour light = pal::hex("#f2e8d6"), grey = pal::hex("#a89a86");
        c.fill(S.x, S.y, S.w, S.h, ui::Colour(6 / 255.0f, 5 / 255.0f, 4 / 255.0f, 0.86f));
        std::string tip;
        auto back = [&] {
            w.closing = true;
            openLineage(c, s);
        };
        // the head: back, the title, the setting's chips (right)
        {
            const std::string bk = c.L("ui2d.nl.back.lineage");
            const ui::Rect br{40 * K, 44 * K, c.textW(bk, 16 * K) + 10 * K, 30 * K};
            c.text(br.x, br.y + 4 * K, bk, overR(c, br) ? light : grey, 16 * K);
            if (clickR(c, br)) return back();
            const float tx = br.right() + 22 * K;
            c.head(tx, 30 * K, c.L("ui2d.ws.title"), light, 52 * K);
            c.text(tx, 92 * K, c.fit(c.L("ui2d.ws.tagline"), 900 * K, 18 * K), grey, 18 * K);
            const Json o = w.data["M"].value("options", Json::object());
            const Json& sets = jarr(o, "settings");
            float x = 1880 * K;
            for (std::size_t k = sets.size(); k-- > 0;) {
                const Json& st = sets[k];
                const bool on = jstr(st, "id") == jstr(w.data, "setting");
                const float bw = std::min(300 * K, c.textW(jstr(st, "name"), 15 * K) + 32 * K);
                x -= bw;
                const ui::Rect b{x, 44 * K, bw, 36 * K};
                c.fill(b.x, b.y, b.w, b.h, on ? pal::acc : pal::fd);
                c.fill(b.x + 2 * K, b.y + 2 * K, b.w - 4 * K, b.h - 4 * K, on ? pal::acc : pal::panel);
                c.textC(b.x + b.w / 2, b.y + 9 * K, c.fit(jstr(st, "name"), b.w - 16 * K, 15 * K), on ? pal::onAcc : pal::text, 15 * K);
                if (overR(c, b)) tip = jstr(st, "name") + "\n" + jstr(st, "desc");
                if (clickR(c, b) && !on) {
                    w.data["setting"] = jstr(st, "id");
                    gPickedSetting = jstr(st, "id");
                    gWorldModules = Json::object();   // another setting, other modules: from its defaults
                    w.data["scroll"] = 0;
                    wsAsk(c, w);
                    return;
                }
                x -= 8 * K;
            }
            if (!sets.empty()) {
                const std::string lab = c.L("ui2d.ws.setting");
                c.text(x - c.textW(lab, 14 * K) - 6 * K, 53 * K, lab, grey, 14 * K);
            }
        }
        const Json mods = w.data.value("mods", Json::array());
        const std::string cat = jstr(w.data, "cat");
        // the categories (left, 300 wide from y 140)
        {
            float y = 140 * K;
            for (const auto& ct : jarr(w.data, "cats")) {
                int n = 0;
                for (const auto& m : mods) n += jstr(m, "category") == jstr(ct, "id");
                const bool on = jstr(ct, "id") == cat;
                const ui::Rect r{40 * K, y, 300 * K, 46 * K};
                if (on || overR(c, r)) c.fill(r.x, r.y, r.w, r.h, on ? pal::panel : pal::fd.withAlpha(0.5f));
                if (on) c.fill(r.x, r.y, 4 * K, r.h, pal::acc);
                const std::string num = std::to_string(n);
                c.text(r.x + 16 * K, r.y + 12 * K, c.fit(jstr(ct, "name"), r.w - 60 * K, 17 * K), on ? light : pal::text, 17 * K);
                c.text(r.right() - 14 * K - c.textW(num, 14 * K), r.y + 14 * K, num, grey, 14 * K);
                if (clickR(c, r) && !on) w.data["cat"] = jstr(ct, "id"), w.data["scroll"] = 0;
                y += 52 * K;
            }
            const auto rows = c.wrap(c.L("ui2d.ws.mods_hint"), 300 * K, 13 * K);
            float hy = 944 * K - float(rows.size()) * 18 * K;
            for (const auto& row : rows) c.text(40 * K, hy, row, grey, 13 * K), hy += 18 * K;
        }
        // the modules of the category (right: x 380..1880, y 140..944)
        const ui::Rect A{380 * K, 140 * K, 1500 * K, 804 * K};
        std::vector<const Json*> list;
        for (const auto& m : mods)
            if (jstr(m, "category") == cat) list.push_back(&m);
        const float optW = 420 * K, gap = 10 * K, optH = 50 * K;
        auto rowH = [&](const Json& m) {
            if (jflag(m, "always")) return 0.0f;   // drawn as cards
            const float textW = A.w - 2 * 20 * K - 76 * K - optW - 24 * K;
            const float desc = float(std::max<std::size_t>(1, c.wrap(jstr(m, "desc"), textW, 14 * K).size())) * 19 * K;
            const float left = 16 * K + 24 * K + desc + (jstr(m, "why_text").empty() ? 0.0f : 20 * K) + 14 * K;
            const float right = 16 * K + float(jarr(m, "options").size()) * optH + 8 * K;
            return std::max({76 * K, left, right});
        };
        // the "always" modules' options: cards, three to a row
        float y = A.y;
        auto drawOption = [&](const Json& m, const Json& op, const ui::Rect& r, bool enabled) {
            const std::string key = jstr(op, "key"), kind = jstr(op, "kind");
            if (overR(c, r) && !jstr(op, "desc").empty()) tip = jstr(op, "name") + "\n" + jstr(op, "desc");
            if (kind == "slider") {
                const double lo = jnum(op, "min", 0.0), hi = jnum(op, "max", 1.0);
                const Json drag = w.data.value("drag", Json::object());
                double v = drag.contains(key) ? drag[key].get<double>() : jnum(op, "value", lo);
                const std::string shown = valueText(op, stepOf(op, v));
                c.text(r.x, r.y, c.fit(jstr(op, "name"), r.w - c.textW(shown, 15 * K) - 12 * K, 14 * K), enabled ? grey : pal::dim, 14 * K);
                c.text(r.right() - c.textW(shown, 15 * K), r.y, shown, enabled ? pal::acc : pal::dim, 15 * K);
                float fv = float(v);
                // LR-314: the hit never below min_hit_px, its centre (the track) where it was, at 32 K
                const float sh = std::max(20 * K, c.minHit());
                const ui::Rect sr{r.x, r.y + 32 * K - sh / 2, r.w, sh};
                c.layoutHit(sr);
                if (enabled && g.slider(ui::widgetId("ws.sl", int(std::hash<std::string>()(key) & 0x7fffffff)), sr, fv, float(lo), float(hi)))
                    w.data["drag"][key] = stepOf(op, fv);
                else if (!enabled)
                    c.fill(sr.x, sr.y + sr.h / 2 - 2 * K, sr.w, 4 * K, pal::fd);
                // applied when it is let go
                if (w.data.value("drag", Json::object()).contains(key) && !c.input().down) {
                    const double nv = w.data["drag"][key].get<double>();
                    w.data["drag"].erase(key);
                    wsSet(c, w, "options", key, nv);
                }
            } else if (kind == "toggle") {
                const bool on = jflag(op, "value");
                const ui::Rect b{r.x, r.y + 6 * K, 28 * K, 28 * K};
                c.frame(b.x, b.y, b.w, b.h, pal::fd, std::max(1.0f, 2 * K));
                if (on) c.fill(b.x + 7 * K, b.y + 7 * K, 14 * K, 14 * K, enabled ? pal::acc : pal::dim);
                c.text(b.right() + 10 * K, b.y + 5 * K, c.fit(jstr(op, "name"), r.w - 40 * K, 14 * K), enabled ? pal::text : pal::dim, 14 * K);
                if (enabled && clickR(c, {r.x, r.y, r.w, 40 * K})) wsSet(c, w, "options", key, !on);
            } else {   // choice
                c.text(r.x, r.y, c.fit(jstr(op, "name"), r.w, 14 * K), enabled ? grey : pal::dim, 14 * K);
                const Json& ch = jarr(op, "choices");
                const float cw = (r.w - 6 * K * float(std::max<std::size_t>(1, ch.size()) - 1)) / float(std::max<std::size_t>(1, ch.size()));
                int k = 0;
                for (const auto& x : ch) {
                    const bool on = jstr(x, "id") == jstr(op, "value");
                    const ui::Rect b{r.x + float(k++) * (cw + 6 * K), r.y + 20 * K, cw, 24 * K};
                    c.fill(b.x, b.y, b.w, b.h, on ? pal::acc : pal::fd);
                    c.textC(b.x + b.w / 2, b.y + 4 * K, c.fit(jstr(x, "name"), b.w - 8 * K, 13 * K), on ? pal::onAcc : pal::text, 13 * K);
                    if (enabled && clickR(c, b) && !on) wsSet(c, w, "options", key, jstr(x, "id"));
                }
            }
            (void)m;
        };
        for (const Json* mp : list) {
            const Json& m = *mp;
            if (!jflag(m, "always")) continue;
            const Json& ops = jarr(m, "options");
            const float cw = (A.w - 2 * 16 * K) / 3, ch = 150 * K;
            int k = 0;
            for (const auto& op : ops) {
                const ui::Rect r{A.x + float(k % 3) * (cw + 16 * K), y + float(k / 3) * (ch + 16 * K), cw, ch};
                c.panel(r);
                const float in = std::max(20 * K, c.frameIn(r) + 10 * K);
                drawOption(m, op, {r.x + in, r.y + in, r.w - 2 * in, 46 * K}, true);
                float dy = r.y + in + 56 * K;
                for (const auto& row : c.wrap(jstr(op, "desc"), r.w - 2 * in, 13 * K)) {
                    if (dy + 18 * K > r.bottom() - in + 6 * K) break;
                    c.text(r.x + in, dy, row, grey, 13 * K), dy += 18 * K;
                }
                ++k;
            }
            y += float((ops.size() + 2) / 3) * (ch + 16 * K);
        }
        // the switchable modules: rows, scrolled by whole rows with the wheel
        std::vector<const Json*> rows;
        for (const Json* mp : list)
            if (!jflag(*mp, "always")) rows.push_back(mp);
        int scroll = std::clamp(w.data.value("scroll", 0), 0, std::max(0, int(rows.size()) - 1));
        if (A.contains(c.input().mouseX, c.input().mouseY) && c.input().wheel != 0) {
            scroll = std::clamp(scroll + (c.input().wheel > 0 ? -1 : 1), 0, std::max(0, int(rows.size()) - 1));
            w.data["scroll"] = scroll;
        }
        int shown = 0;
        for (std::size_t k = std::size_t(scroll); k < rows.size(); ++k) {
            const Json& m = *rows[k];
            const float h = rowH(m);
            if (y + h > A.bottom()) break;
            const bool on = jflag(m, "on");
            const ui::Rect r{A.x, y, A.w, h};
            c.fill(r.x, r.y, r.w, r.h, on ? pal::panel : pal::panel.withAlpha(0.55f));
            c.frame(r.x, r.y, r.w, r.h, pal::fd, std::max(1.0f, K));
            // the switch
            const ui::Rect sw{r.x + 20 * K, r.y + 22 * K, 56 * K, 30 * K};
            const bool want = jstr(m, "why").empty() ? on : true;   // turned on, but off for a reason
            c.fill(sw.x, sw.y, sw.w, sw.h, want ? pal::acc : pal::fd);
            c.fill(want ? sw.right() - 26 * K : sw.x + 4 * K, sw.y + 4 * K, 22 * K, 22 * K, light);
            if (clickR(c, sw)) {
                wsSet(c, w, "modules", jstr(m, "id"), !want);
                return;
            }
            // the name, the setting's tag, what it is, why it is off
            const float tx = sw.right() + 20 * K, textW = A.w - 2 * 20 * K - 76 * K - optW - 24 * K;
            const std::string name = jstr(m, "name");
            c.text(tx, r.y + 14 * K, c.fit(name, textW, 17 * K), on ? light : grey, 17 * K);
            if (jstr(m, "source") == "setting") {
                std::string sname = jstr(w.data, "setting");
                for (const auto& st : jarr(w.data["M"].value("options", Json::object()), "settings"))
                    if (jstr(st, "id") == sname) sname = jstr(st, "name");
                const std::string tag = c.L("ui2d.ws.only", {{"s", sname}});
                const float nx = tx + std::min(textW, c.textW(name, 17 * K)) + 12 * K, tw = c.textW(tag, 12 * K) + 16 * K;
                if (nx + tw <= tx + textW) {
                    c.fill(nx, r.y + 15 * K, tw, 20 * K, pal::fd);
                    c.text(nx + 8 * K, r.y + 17 * K, tag, pal::text, 12 * K);
                }
            }
            float dy = r.y + 40 * K;
            for (const auto& row : c.wrap(jstr(m, "desc"), textW, 14 * K)) c.text(tx, dy, row, grey, 14 * K), dy += 19 * K;
            if (!jstr(m, "why_text").empty()) c.text(tx, dy + 2 * K, c.fit(jstr(m, "why_text"), textW, 13 * K), pal::hex("#d98a5a"), 13 * K);
            // the options (right)
            float oy = r.y + 16 * K;
            for (const auto& op : jarr(m, "options")) {
                drawOption(m, op, {r.right() - 20 * K - optW, oy, optW, 46 * K}, on);
                oy += optH;
            }
            y += h + gap;
            ++shown;
        }
        if (int(rows.size()) > shown) {   // more below or above: where we are
            const std::string more = c.L("ui2d.ws.more", {{"a", std::to_string(scroll + 1)}, {"b", std::to_string(scroll + shown)}, {"n", std::to_string(rows.size())}});
            c.text(A.right() - c.textW(more, 13 * K), A.bottom() + 6 * K, more, grey, 13 * K);
        }
        // the foot: as designed, how many are off, done
        {
            const float fy = 990 * K;
            const std::string rs = c.L("ui2d.ws.reset");
            const ui::Rect rb{40 * K, fy, c.textW(rs, 16 * K) + 40 * K, 50 * K};
            c.frame(rb.x, rb.y, rb.w, rb.h, pal::fd, std::max(1.0f, 2 * K));
            c.text(rb.x + 20 * K, rb.y + 15 * K, rs, overR(c, rb) ? pal::acc : pal::text, 16 * K);
            if (clickR(c, rb)) {
                gWorldModules = Json::object();
                w.data["scroll"] = 0;
                wsAsk(c, w);
                return;
            }
            int off = 0;
            for (const auto& m : mods) off += !jflag(m, "on");
            const std::string sum = off ? c.L("ui2d.ws.off", {{"n", std::to_string(off)}}) : c.L("ui2d.ws.all_default");
            c.text(rb.right() + 30 * K, fy + 16 * K, c.fit(sum, 800 * K, 15 * K), grey, 15 * K);
            const std::string dn = c.L("ui2d.ws.done");
            const ui::Rect db{1880 * K - 300 * K, fy - 6 * K, 300 * K, 62 * K};
            c.fill(db.x, db.y, db.w, db.h, pal::fd);
            c.fill(db.x + 4 * K, db.y + 4 * K, db.w - 8 * K, db.h - 8 * K, overR(c, db) ? pal::acc2 : pal::acc);
            c.head(db.x + (db.w - c.headW(dn, 28 * K)) / 2, db.y + 14 * K, dn, pal::onAcc, 28 * K);
            if (clickR(c, db)) return back();
        }
        if (!tip.empty()) tipBox(c, tip);
    };
    s.push(std::move(w));
}

// --- new game ----------------------------------------------------------------------
void openNew(Ctx& c, Screens& s) {
    auto w = std::make_unique<Win>();
    w->id = "new";
    w->title = c.L("ui2d.ng.title");
    w->width = 0.56f;
    w->height = 0.72f;
    w->autoFit = true;   // LR-143
    w->data = {{"M", c.get("/api/menu")}, {"seed", randomSeed()}, {"season", ""}, {"belt", ""}};
    // LR-288: the world of the setting picked on the lineage screen
    if (!gPickedSetting.empty() && gPickedSetting != jstr(w->data["M"].value("options", Json::object()), "setting")) {
        const Json r = c.post("/api/setting_options", {{"setting", gPickedSetting}});
        if (jstr(r, "result") == "ok") w->data["M"]["options"] = r["options"];
    }
    w->data["setting"] = jstr(w->data["M"].value("options", Json::object()), "setting");
    w->data["size"] = jstr(w->data["M"].value("options", Json::object()).value("defaults", Json::object()), "size");
    w->render = [&s](Ctx& c, Win& w, const ui::Rect& body) {
        if (busy(c, w, body)) return;
        const float U = c.u();
        ui::Ui& g = c.gui();
        const Json o = w.data["M"].value("options", Json::object());
        float y = body.y;
        c.text(body.x, y, c.L("ui2d.ng.seed"), pal::gold, 16 * U, true);
        y += 26 * U;
        std::string seed = jstr(w.data, "seed");
        if (g.textField(ui::widgetId("ng.seed"), {body.x, y, std::min(360 * U, body.w - 60 * U), 30 * U}, seed, "", 40)) w.data["seed"] = seed;
        if (g.button(ui::widgetId("ng.dice"), {body.x + std::min(360 * U, body.w - 60 * U) + 8 * U, y, 44 * U, 30 * U}, "?")) w.data["seed"] = randomSeed();
        y += 36 * U;
        c.text(body.x, y, c.L("ui2d.ng.seed.hint"), pal::dim, 12 * U);
        y += 28 * U;
        c.text(body.x, y, c.L("ui2d.ng.size"), pal::gold, 16 * U, true);
        y += 26 * U;
        const Json& sizes = jarr(o, "sizes");
        const float cw = (body.w - 8 * U * (sizes.size() - 1)) / std::max<std::size_t>(1, sizes.size()), ch = 96 * U;
        int i = 0;
        for (const auto& sz : sizes) {
            const ui::Rect r{body.x + i * (cw + 8 * U), y, cw, ch};
            const bool on = jstr(sz, "id") == jstr(w.data, "size");
            if (g.selectable(ui::widgetId("ng.size", i), r, on)) w.data["size"] = jstr(sz, "id");
            c.fill(r.x, r.y, r.w, r.h, on ? pal::leather : pal::leatherD.withAlpha(0.8f));
            c.frame(r.x, r.y, r.w, r.h, on ? pal::gold : pal::bronze, on ? 2 * U : U);
            c.text(r.x + 10 * U, r.y + 8 * U, jstr(sz, "name"), on ? pal::gold : pal::text, 16 * U, true);
            c.text(r.x + 10 * U, r.y + 32 * U,
                   c.fit(c.L("ui2d.ng.size.km", {{"km", std::to_string(int(jnum(sz, "size_m") / 1000))}, {"f", std::to_string(int(jnum(sz, "families")))}}),
                         r.w - 20 * U, 13 * U),
                   pal::text, 13 * U);
            const auto rows = c.wrap(jstr(sz, "desc"), r.w - 20 * U, 12 * U);
            for (std::size_t k = 0; k < rows.size() && k < 2; ++k) c.text(r.x + 10 * U, r.y + 54 * U + k * 17 * U, rows[k], pal::dim, 12 * U);
            ++i;
        }
        y += ch + 16 * U;
        c.text(body.x, y, c.L("ui2d.ng.season"), pal::gold, 16 * U, true);
        y += 26 * U;
        Json seasons = Json::array({{{"id", ""}, {"name", c.L("ui2d.ng.season.any")}}});
        for (const auto& se : jarr(o, "seasons")) seasons.push_back(se);
        float x = body.x;
        i = 0;
        for (const auto& se : seasons) {
            const float bw = c.textW(jstr(se, "name"), 14 * U) + 28 * U;
            if (g.toggle(ui::widgetId("ng.season", i++), {x, y, bw, 30 * U}, jstr(se, "name"), jstr(se, "id") == jstr(w.data, "season")))
                w.data["season"] = jstr(se, "id");
            x += bw + 6 * U;
        }
        // LR-166: the belt of the world to start in (its village's culture under the name)
        if (!jarr(o, "belts").empty()) {
            y += 40 * U;
            c.text(body.x, y, c.L("ui2d.ng.belt"), pal::gold, 16 * U, true);
            y += 26 * U;
            x = body.x;
            i = 0;
            for (const auto& be : jarr(o, "belts")) {
                const bool on = jstr(be, "id") == jstr(w.data, "belt") || (jstr(w.data, "belt").empty() && be.value("home", false));
                const float bw = std::max(c.textW(jstr(be, "name"), 14 * U), c.textW(jstr(be, "culture_name"), 11 * U)) + 28 * U;
                if (x + bw > body.right()) x = body.x, y += 52 * U;
                if (g.toggle(ui::widgetId("ng.belt", i++), {x, y, bw, 30 * U}, jstr(be, "name"), on)) w.data["belt"] = jstr(be, "id");
                c.text(x + 6 * U, y + 33 * U, c.fit(jstr(be, "culture_name"), bw - 8 * U, 11 * U), pal::dim, 11 * U);
                x += bw + 6 * U;
            }
        }
        const float bw = 200 * U, bh = 42 * U, by = body.bottom() - bh;
        if (big(c, "ng.back", 0, {body.x, by, bw, bh}, c.L("ui2d.menu.back"))) {
            w.closing = true;
            openMain(c, s);
        }
        if (g.button(ui::widgetId("ng.make"), {body.right() - bw, by, bw, bh}, c.L("ui2d.ng.make"), pal::gold, pal::ink)) {
            w.data["busy"] = c.L("ui2d.ng.making");
            Win* wp = &w;
            s.later([&c, &s, wp] {
                std::string seed = jstr(wp->data, "seed");
                while (!seed.empty() && seed.back() == ' ') seed.pop_back();
                const Json r = c.post("/api/newgame", {{"seed", seed}, {"size", jstr(wp->data, "size")}, {"season", jstr(wp->data, "season")}, {"belt", jstr(wp->data, "belt")},
                                                       {"setting", jstr(wp->data, "setting")}, {"modules", gWorldModules}});   // LR-301
                if (jstr(r, "result") != "ok") {
                    c.toast(jstr(r, "text").empty() ? jstr(r, "result") : jstr(r, "text"));
                    if (s.isOpen("new")) wp->data.erase("busy");
                    return;
                }
                wp->closing = true;
                c.worldChanged(Json::object());
                openPick(c, s);
            });
        }
    };
    s.push(std::move(w));
}

// --- whom to be --------------------------------------------------------------------
void begin(Ctx& c, Win& w, const Json& args) {
    const Json r = c.post("/api/begin", args);
    if (jstr(r, "result") != "ok") {
        c.toast(jstr(r, "text").empty() ? jstr(r, "result") : jstr(r, "text"));
        return;
    }
    w.closing = true;
    if (args.contains("id")) c.select(args["id"].get<long long>());
    c.setFollow(!args.contains("watch"));
    c.refresh();
}

void openPick(Ctx& c, Screens& s) {
    auto w = std::make_unique<Win>();
    w->id = "pick";
    w->title = c.L("ui2d.pick.title");
    w->tabs = {{"kin", c.L("ui2d.pick.kin")}, {"newcomer", c.L("ui2d.pick.newcomer")}};
    w->tab = "kin";
    w->width = 0.80f;
    w->height = 0.84f;
    w->autoFit = true;   // LR-143
    w->data = {{"M", c.get("/api/menu")}, {"fams", c.get("/api/dynasties").value("families", Json::array())}, {"id", -1}, {"back", ""}};
    // the head of the full village is offered first, as the game would pick
    for (const auto& f : w->data["fams"])
        for (const auto& p : jarr(f, "people"))
            if (w->data["id"].get<long long>() < 0 && jflag(f, "full") && jflag(p, "chief")) w->data["id"] = jid(p, "id");
    w->render = [&s](Ctx& c, Win& w, const ui::Rect& body) {
        const float U = c.u();
        ui::Ui& g = c.gui();
        const float bh = 42 * U;
        const ui::Rect area{body.x, body.y, body.w, body.h - bh - 10 * U};
        std::string who;
        const long long pid = w.data["id"].get<long long>();
        if (w.tab == "kin") {
            c.text(area.x, area.y, c.L("ui2d.pick.kin.hint"), pal::dim, 13 * U);
            const ui::Rect sr{area.x, area.y + 24 * U, area.w, area.h - 24 * U};
            const ui::Rect in = g.beginScroll(ui::widgetId("pick.kin"), sr);
            // families in columns of cards
            const float colW = 300 * U, gap = 10 * U;
            const int cols = std::max(1, int((in.w + gap) / (colW + gap)));
            const float cw = (in.w - gap * (cols - 1)) / cols;
            std::vector<float> colY(std::size_t(cols), in.y);
            int i = 0;
            for (const auto& f : w.data["fams"]) {
                std::size_t col = std::size_t(std::min_element(colY.begin(), colY.end()) - colY.begin());
                const float x = in.x + col * (cw + gap);
                float y = colY[col];
                const Json& people = jarr(f, "people");
                const float h = 48 * U + people.size() * 44 * U;
                c.fill(x, y, cw, h, pal::leather);
                c.frame(x, y, cw, h, pal::bronze, U);
                std::string head = jstr(f, "dynasty");
                if (head.find(jstr(f, "name")) == std::string::npos) head += "  " + jstr(f, "name");
                c.text(x + 8 * U, y + 6 * U, c.fit(head, cw - 16 * U, 16 * U), pal::gold, 16 * U, true);
                std::string sub = jstr(f, "settlement");
                if (!jflag(f, "full")) sub += " · " + c.L("ui2d.pick.far");
                c.text(x + 8 * U, y + 26 * U, c.fit(sub, cw - 16 * U, 12 * U), pal::dim, 12 * U);
                float yy = y + 46 * U;
                for (const auto& p : people) {
                    const long long id = jid(p, "id");
                    const bool adult = jflag(p, "adult");
                    const ui::Rect r{x + 4 * U, yy, cw - 8 * U, 40 * U};
                    if (g.selectable(ui::widgetId("pick.who", i++), r, id == pid) && adult) {
                        w.data["id"] = id;
                        c.select(id);
                        if (const Json* pp = c.person(id)) c.lookAt(jnum(*pp, "x"), jnum(*pp, "y"));
                    }
                    if (id == pid) c.frame(r.x, r.y, r.w, r.h, pal::gold, std::max(1.0f, U));
                    c.face(id, jstr(p, "name"), r.x + 2 * U, r.y + 2 * U, 36 * U);
                    c.text(r.x + 44 * U, r.y + 3 * U, c.fit(jstr(p, "name"), r.w - 50 * U, 14 * U), adult ? pal::text : pal::dim, 14 * U);
                    std::string tags = c.L("ui2d.pick.age", {{"n", std::to_string(int(jnum(p, "age")))}});
                    if (jflag(p, "chief")) tags += " · " + c.L("ui2d.pick.chief");
                    if (jflag(p, "head")) tags += " · " + c.L("ui2d.pick.head");
                    if (!adult) tags += " · " + c.L("ui2d.pick.child");
                    c.text(r.x + 44 * U, r.y + 21 * U, c.fit(tags, r.w - 50 * U, 12 * U), pal::dim, 12 * U);
                    if (id == pid) who = jstr(p, "name");
                    yy += 44 * U;
                }
                colY[col] = y + h + gap;
            }
            g.endScroll(*std::max_element(colY.begin(), colY.end()));
        } else {
            c.text(area.x, area.y, c.L("ui2d.pick.newcomer.hint"), pal::dim, 13 * U);
            // LR-205: a short list on the left (the name and the gist: the first sentence, the best
            // skills), the whole of the chosen (or pointed at) one in a panel on the right
            const ui::Rect sr{area.x, area.y + 24 * U, area.w, area.h - 24 * U};
            const float gap = 12 * U, listW = std::round(std::max(260 * U, sr.w * 0.38f));
            const ui::Rect lr{sr.x, sr.y, listW, sr.h}, dr{sr.x + listW + gap, sr.y, sr.w - listW - gap, sr.h};
            const ui::Rect in = g.beginScroll(ui::widgetId("pick.backs"), lr);
            const Json opts = w.data["M"].value("options", Json::object());
            const Json& backs = jarr(opts, "backstories");
            if (jstr(w.data, "back").empty() && !backs.empty()) w.data["back"] = jstr(backs[0], "id");
            int i = 0;
            float y = in.y;
            const Json* shown = nullptr;
            const float rowH = std::round(44 * U);
            for (const auto& b : backs) {
                const ui::Rect r{in.x, y, in.w, rowH};
                const bool on = jstr(b, "id") == jstr(w.data, "back");
                if (g.selectable(ui::widgetId("pick.back", i), r, on)) w.data["back"] = jstr(b, "id");
                if (on) {
                    who = jstr(b, "name");
                    if (!shown) shown = &b;
                }
                if (overR(c, r) && in.contains(c.input().mouseX, c.input().mouseY)) shown = &b;   // a look before the pick
                c.fill(r.x, r.y, r.w, r.h, on ? pal::leather : pal::leatherD.withAlpha(0.85f));
                c.frame(r.x, r.y, r.w, r.h, on ? pal::gold : pal::bronze, on ? 2 * U : U);
                c.text(r.x + 8 * U, r.y + 4 * U, c.fit(jstr(b, "name"), r.w - 16 * U, 15 * U), on ? pal::gold : pal::text, 15 * U, true);
                // the gist: the two best skills and the first trait
                std::vector<std::pair<double, std::string>> sk;
                for (const auto& k : jarr(b, "skills")) sk.push_back({jnum(k, "v"), jstr(k, "name")});
                std::sort(sk.begin(), sk.end(), [](const auto& a, const auto& b2) { return a.first > b2.first; });
                std::string gist;
                for (std::size_t k = 0; k < sk.size() && k < 2; ++k) gist += (gist.empty() ? "" : ", ") + sk[k].second;
                for (const auto& t : jarr(b, "traits"))
                    if (t.is_string()) {
                        gist += (gist.empty() ? "" : " · ") + t.get<std::string>();
                        break;
                    }
                c.text(r.x + 8 * U, r.y + 25 * U, c.fit(gist, r.w - 16 * U, 12 * U), pal::dim, 12 * U);
                y += rowH + 4 * U;
                ++i;
            }
            g.endScroll(y);
            // the details: the whole story wrapped, the skills, the traits, the things one brings
            c.fill(dr.x, dr.y, dr.w, dr.h, pal::leatherD.withAlpha(0.6f));
            c.frame(dr.x, dr.y, dr.w, dr.h, pal::bronze, U);
            if (shown) {
                const Json& b = *shown;
                const ui::Rect di = g.beginScroll(ui::widgetId("pick.back.detail"), {dr.x + 10 * U, dr.y + 8 * U, dr.w - 20 * U, dr.h - 16 * U});
                float yy = di.y;
                c.text(di.x, yy, c.fit(jstr(b, "name"), di.w, 18 * U), pal::gold, 18 * U, true);
                yy += c.textH(18 * U) + 8 * U;
                for (const auto& row : c.wrap(jstr(b, "desc"), di.w, 13 * U)) {
                    c.text(di.x, yy, row, pal::text, 13 * U);
                    yy += c.textH(13 * U) + 3 * U;
                }
                auto block = [&](const std::string& head, const std::vector<std::string>& items) {
                    if (items.empty()) return;
                    yy += 8 * U;
                    c.text(di.x, yy, head, pal::acc, 12 * U);
                    yy += c.textH(12 * U) + 4 * U;
                    yy += c.chips(di.x, yy, di.w, items) + 2 * U;
                };
                std::vector<std::string> skills, traits, gear;
                for (const auto& sk : jarr(b, "skills")) skills.push_back(jstr(sk, "name") + " " + std::to_string(int(std::lround(jnum(sk, "v") * 100))));
                for (const auto& t : jarr(b, "traits"))
                    if (t.is_string()) traits.push_back(t.get<std::string>());
                for (const auto& gg : jarr(b, "gear")) gear.push_back(jstr(gg, "name") + (jnum(gg, "n") > 1 ? " ×" + std::to_string(int(jnum(gg, "n"))) : ""));
                if (jnum(b, "coins") > 0) gear.push_back(c.L("ui2d.pick.coins", {{"n", std::to_string(int(jnum(b, "coins")))}}));
                block(c.L("ui2d.pick.d.skills"), skills);
                block(c.L("ui2d.pick.d.traits"), traits);
                block(c.L("ui2d.pick.d.gear"), gear);
                g.endScroll(yy);
            }
        }
        const float bw = 260 * U, by = body.bottom() - bh;
        if (g.button(ui::widgetId("pick.watch"), {body.x, by, bw, bh}, c.L("ui2d.pick.watch"))) begin(c, w, {{"watch", true}});
        const std::string go = who.empty() ? c.L("ui2d.pick.none") : c.L(w.tab == "kin" ? "ui2d.pick.go" : "ui2d.pick.create", {{"who", who}});
        const float gw = std::max(bw, c.textW(go, 15 * U) + 40 * U);
        if (g.button(ui::widgetId("pick.go"), {body.right() - gw, by, gw, bh}, go, pal::gold, pal::ink, !who.empty())) {
            if (w.tab == "kin") begin(c, w, {{"id", pid}});
            else {
                // AL-136: a newcomer is made on the creation screen (race, look, talents, attributes)
                w.closing = true;
                openCreate(c, s, jstr(w.data, "back"));
            }
        }
    };
    s.push(std::move(w));
}

// --- save / load -------------------------------------------------------------------
void openSaves(Ctx& c, Screens& s, const std::string& mode) {
    auto w = std::make_unique<Win>();
    w->id = "saves";
    w->title = c.L(mode == "save" ? "ui2d.saves.save" : "ui2d.saves.load");
    w->tabs = {{"save", c.L("ui2d.menu.save")}, {"load", c.L("ui2d.menu.load")}};
    w->tab = mode;
    w->width = 0.56f;
    w->height = 0.74f;
    w->autoFit = true;   // LR-143
    w->data = {{"M", c.get("/api/menu")}, {"sure", ""}};
    w->render = [&s](Ctx& c, Win& w, const ui::Rect& body) {
        if (busy(c, w, body)) return;
        w.title = c.L(w.tab == "save" ? "ui2d.saves.save" : "ui2d.saves.load");
        const float U = c.u();
        ui::Ui& g = c.gui();
        Json& M = w.data["M"];
        const bool inGame = jid(M, "me") > 0;
        float y = body.y;
        const float rowH = 58 * U;
        int i = 0;
        std::string doWhat;
        int doSlot = -1;
        for (const auto& sv : jarr(M, "saves")) {
            const int slot = int(jnum(sv, "slot"));
            const bool used = jflag(sv, "used"), autoSlot = slot == 0;
            const ui::Rect r{body.x, y, body.w, rowH};
            c.parchBox(r);
            const std::string title = autoSlot ? c.L("ui2d.saves.auto") : c.L("ui2d.saves.slot", {{"n", std::to_string(slot)}});
            c.text(r.x + 10 * U, r.y + 6 * U, title, pal::ink, 15 * U, false);
            c.text(r.x + 10 * U, r.y + 30 * U, when(jnum(sv, "saved_at")), pal::ink.withAlpha(0.7f), 12 * U);
            const float wx = r.x + 150 * U, ww = r.w - 150 * U - 300 * U;
            if (used) {
                std::string head = jstr(sv, "person").empty() ? c.L("ui2d.saves.nobody") : jstr(sv, "person");
                if (!jstr(sv, "family").empty()) head += " · " + jstr(sv, "family");
                c.text(wx, r.y + 6 * U, c.fit(head, ww, 15 * U), pal::ink, 15 * U);
                const std::string sub = c.L("ui2d.saves.day", {{"n", jstr(sv, "day")}, {"season", c.L("ui2d.season." + jstr(sv, "season"))}}) + " · " +
                                        c.L("ui2d.saves.alive", {{"n", jstr(sv, "alive")}}) + " · " + sizeName(M, jstr(sv, "size")) + " · " +
                                        c.L("ui2d.saves.seed", {{"seed", jstr(sv, "seed")}});
                c.text(wx, r.y + 30 * U, c.fit(sub, ww, 12 * U), pal::ink.withAlpha(0.75f), 12 * U);
            } else c.text(wx, r.y + 18 * U, c.L("ui2d.saves.empty"), pal::ink.withAlpha(0.6f), 14 * U);
            float bx = r.right() - 10 * U;
            const std::string sure = jstr(w.data, "sure");
            const std::string tag = std::to_string(slot);
            if (used && !autoSlot) {
                const float bw = 90 * U;
                bx -= bw;
                if (g.button(ui::widgetId("saves.del", slot), {bx, r.y + 12 * U, bw, 34 * U}, sure == "del:" + tag ? c.L("ui2d.saves.sure") : c.L("ui2d.saves.delete")))
                    doWhat = "del", doSlot = slot;
                bx -= 6 * U;
            }
            if (w.tab == "save" && !autoSlot) {
                const float bw = 170 * U;
                bx -= bw;
                if (g.button(ui::widgetId("saves.save", slot), {bx, r.y + 12 * U, bw, 34 * U},
                             sure == "save:" + tag ? c.L("ui2d.saves.overwrite") : c.L("ui2d.saves.here"), inGame))
                    doWhat = "save", doSlot = slot;
            }
            if (w.tab == "load" && used) {
                const float bw = 170 * U;
                bx -= bw;
                if (g.button(ui::widgetId("saves.load", slot), {bx, r.y + 12 * U, bw, 34 * U}, c.L("ui2d.saves.open"))) doWhat = "load", doSlot = slot;
            }
            y += rowH + 8 * U;
            ++i;
        }
        const int amin = int(jnum(M, "autosave_min"));
        c.text(body.x, y + 6 * U, c.L(amin > 0 ? "ui2d.saves.autonote" : "ui2d.saves.autooff", {{"n", std::to_string(amin)}}), pal::dim, 13 * U);
        if (doWhat.empty()) return;
        // the second click does it (overwrite, delete)
        bool used = false;
        for (const auto& sv : jarr(M, "saves"))
            if (int(jnum(sv, "slot")) == doSlot) used = jflag(sv, "used");
        const std::string key = doWhat + ":" + std::to_string(doSlot);
        if ((doWhat == "del" || (doWhat == "save" && used)) && jstr(w.data, "sure") != key) {
            w.data["sure"] = key;
            return;
        }
        w.data["sure"] = "";
        if (doWhat == "save") {
            const Json r = c.post("/api/save", {{"slot", doSlot}, {"view", {{"x", std::lround(c.camAtX())}, {"y", std::lround(c.camAtY())}, {"zoom", c.zoomLevel()}}}});
            if (r.contains("saves")) M["saves"] = r["saves"];
            if (jstr(r, "result") == "ok") {
                c.toast(c.L("ui2d.saves.done", {{"n", std::to_string(doSlot)}}));
                w.closing = true;
            } else c.toast(c.L("ui2d.saves.failed", {{"why", jstr(r, "text").empty() ? jstr(r, "result") : jstr(r, "text")}}));
        } else if (doWhat == "del") {
            const Json r = c.post("/api/delete", {{"slot", doSlot}});
            if (r.contains("saves")) M["saves"] = r["saves"];
        } else if (doWhat == "load") {
            w.data["busy"] = c.L("ui2d.saves.loading");
            Win* wp = &w;
            s.later([&c, wp, doSlot] {
                const Json r = c.post("/api/load", {{"slot", doSlot}});
                if (jstr(r, "result") != "ok") {
                    c.toast(c.L("ui2d.saves.failed", {{"why", jstr(r, "text").empty() ? jstr(r, "result") : jstr(r, "text")}}));
                    wp->data.erase("busy");
                    return;
                }
                wp->closing = true;
                c.worldChanged(r.value("view", Json::object()));
                c.toast(c.L("ui2d.saves.loaded", {{"n", std::to_string(doSlot)}}));
            });
        }
    };
    s.push(std::move(w));
}

// --- LR-160: the network game -------------------------------------------------------
// Where the others join this game (the addresses), who is in, and going over to the game of
// another computer by its address (the window opens again as a client of it).
void openNet(Ctx& c, Screens& s) {
    auto w = std::make_unique<Win>();
    w->id = "net";
    w->title = c.L("ui2d.net.title");
    w->width = 0.46f;
    w->height = 0.70f;
    w->data = {{"N", c.get("/api/net")}, {"addr", ""}, {"at", 0}};
    w->render = [&s](Ctx& c, Win& w, const ui::Rect& body) {
        const float U = c.u();
        auto& g = c.gui();
        const int at = w.data.value("at", 0) + 1;
        w.data["at"] = at;
        if (at % 60 == 0) w.data["N"] = c.get("/api/net");   // the list now and then (once a second)
        const Json N = w.data["N"];
        const std::string remote = c.remoteAddr();
        float y = body.y + 6 * U;
        if (remote.empty()) {
            c.text(body.x, y, c.L("ui2d.net.host"), pal::gold, 16 * U, true);
            y += 24 * U;
            c.text(body.x, y, c.L("ui2d.net.host.hint"), pal::dim, 12 * U);
            y += 20 * U;
            const Json& addrs = jarr(N, "addrs");
            if (addrs.empty()) {
                c.text(body.x, y, c.L("ui2d.net.noaddr", {{"port", jstr(N, "port")}}), pal::text, 14 * U);
                y += 22 * U;
            }
            for (const auto& a : addrs) {
                const std::string ad = a.is_string() ? a.get<std::string>() : "";
                c.text(body.x + 10 * U, y, "http://" + ad + "/   ·   " + ad, pal::text, 15 * U, true);
                y += 22 * U;
            }
        } else {
            c.text(body.x, y, c.L("ui2d.net.joined", {{"addr", remote}}), pal::gold, 16 * U, true);
            y += 26 * U;
        }
        y += 8 * U;
        c.text(body.x, y, c.L("ui2d.net.players", {{"n", std::to_string(jarr(N, "players").size())}, {"max", jstr(N, "max")}}), pal::gold, 16 * U, true);
        y += 24 * U;
        for (const auto& p : jarr(N, "players")) {
            std::string line = jstr(p, "name");
            if (jflag(p, "you")) line += " (" + c.L("ui2d.net.you") + ")";
            line += "  ·  " + c.L("ui2d.net.kind." + jstr(p, "kind"));
            const std::string who = jstr(p, "person");
            line += "  ·  " + (who.empty() ? c.L("ui2d.net.watching") : who);
            if (!jflag(p, "online")) line += "  ·  " + c.L("ui2d.net.away");
            c.text(body.x + 10 * U, y, line, jflag(p, "online") ? pal::text : pal::dim, 14 * U);
            y += 20 * U;
        }
        y += 14 * U;
        c.text(body.x, y, c.L("ui2d.net.connect"), pal::gold, 16 * U, true);
        y += 24 * U;
        std::string addr = jstr(w.data, "addr");
        const float fw = std::min(300 * U, body.w - 190 * U);
        if (g.textField(ui::widgetId("net.addr"), {body.x, y, fw, 30 * U}, addr, c.L("ui2d.net.addr.ph"), 64)) w.data["addr"] = addr;
        if (g.button(ui::widgetId("net.go"), {body.x + fw + 8 * U, y, 170 * U, 30 * U}, c.L("ui2d.net.go"), !addr.empty())) {
            if (!c.connectTo(addr)) c.toast(c.L("ui2d.net.cannot"));
        }
        y += 40 * U;
        if (!remote.empty() && g.button(ui::widgetId("net.back"), {body.x, y, 300 * U, 30 * U}, c.L("ui2d.net.leave"))) {
            if (!c.connectTo("")) c.toast(c.L("ui2d.net.cannot"));
        }
        const float bw = 200 * U, bh = 42 * U;
        if (big(c, "net.close", 0, {body.x, body.bottom() - bh, bw, bh}, c.L("ui2d.menu.back"))) {
            w.closing = true;
            openMain(c, s);
        }
    };
    s.push(std::move(w));
}

} // namespace

void openMenu(Ctx& c, Screens& s, const std::string& which, const Json& args) {
    if (which == "new") openNew(c, s);
    else if (which == "lineage") openLineage(c, s, args.is_string() ? args.get<std::string>() : std::string());   // LR-189
    else if (which == "pick") openPick(c, s);
    else if (which == "worldset") openWorldSet(c, s);   // LR-301
    else if (which == "net") openNet(c, s);
    else if (which == "saves") openSaves(c, s, args.is_string() ? args.get<std::string>() : "load");
    else openMain(c, s);
}

// --- the chronicle (J): what happened in the village, newest first ---------------
void openChronicle(Ctx& c, Screens& s) {
    auto w = std::make_unique<Win>();
    w->id = "chronicle";
    w->title = c.L("ui2d.screen.chronicle");
    w->width = 0.5f;
    w->height = 0.8f;
    w->autoFit = true;   // LR-143
    w->data = {{"since", 0}, {"list", Json::array()}};
    auto load = [](Ctx& c, Win& w) {
        const Json r = c.get("/api/chronicle?since=" + std::to_string(w.data["since"].get<long long>()));
        for (const auto& e : jarr(r, "list")) w.data["list"].push_back(e);
        while (w.data["list"].size() > 600) w.data["list"].erase(0);
        w.data["since"] = (long long)jnum(r, "n", double(w.data["since"].get<long long>()));
    };
    load(c, *w);
    w->onPoll = [load](Ctx& c, Win& w) {
        if (SDL_GetTicks() - w.polledAt > 3000) {
            w.polledAt = double(SDL_GetTicks());
            load(c, w);
        }
    };
    w->render = [](Ctx& c, Win& w, const ui::Rect& body) {
        const float U = c.u();
        ui::Ui& g = c.gui();
        const Json& list = w.data["list"];
        if (list.empty()) {
            c.parchLines(body.x, body.y, body.w, {c.L("ui2d.chronicle.empty")}, 14 * U);
            return;
        }
        const ui::Rect in = g.beginScroll(ui::widgetId("chron"), body);
        float y = in.y;
        long long day = -1;
        int i = 0;
        for (auto it = list.rbegin(); it != list.rend(); ++it) {
            const Json& e = *it;
            if ((long long)jnum(e, "day") != day) {
                day = (long long)jnum(e, "day");
                y += 6 * U;
                c.text(in.x, y, c.L("ui2d.day", {{"n", std::to_string(day + 1)}}), pal::gold, 15 * U, true);
                y += 24 * U;
            }
            const std::string line = jstr(e, "t") + "  " + jstr(e, "text");
            const auto rows = c.wrap(line, in.w - 16 * U, 13 * U);
            const float h = rows.size() * (c.textH(13 * U) + 5 * U) + 8 * U;
            const ui::Rect r{in.x, y, in.w, h};
            const Json& who = jarr(e, "who");
            if (g.selectable(ui::widgetId("chron.row", i++), r, false) && !who.empty() && who[0].is_number()) c.select(who[0].get<long long>());
            c.parchLines(in.x, y, in.w, {line}, 13 * U);
            y += h + 4 * U;
        }
        g.endScroll(y);
    };
    s.push(std::move(w));
}

} // namespace game2d

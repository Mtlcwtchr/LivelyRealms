// The talk and trade windows in the 2D window (port of web/talk.js): a meeting
// of two, the player's person left, the other right.
//   talk  - how they feel about you (and how it moved in this talk), the lines
//           said and what they mutter aside, topics to bring up, the wheel's acts
//           by sphere with the chance in the tone (7 steps, mouse wheel), an ask
//           of theirs to answer.
//   trade - your pack and their goods with their own price and taste of each,
//           what you give / get, the scales, how they will take it, a counter
//           waiting, the last word of the deal.
// Data: /api/talk?target=&tone=, POST /api/trade {target, give, take}.
#include <functional>
#include <map>
#include <cmath>
#include <regex>

#include "engine/ui/font.hpp"
#include "native/ctx2d.hpp"

namespace game2d {

namespace {

double now() { return double(SDL_GetTicks()); }

std::string pct(double v) { return std::to_string(int(std::lround(v * 100))) + "%"; }
std::string signed100(double v) {
    const int n = int(std::lround(std::abs(v) * 100));
    return (v > 0 ? "+" : v < 0 ? "-" : "") + std::to_string(n);
}

std::string itemIcon(const std::string& item) {
    static const std::vector<std::pair<std::regex, std::string>> icons = {
        {std::regex("coin|silver"), "it_coin"},
        {std::regex("bread|loaf|pie|cake|meal|porridge|stew|pottage"), "it_bread"},
        {std::regex("ale|mead|cider|beer|wine"), "it_ale"},
        {std::regex("sword|knife|blade|dagger|spear"), "it_sword"},
        {std::regex("apple|fruit|berr|^pear"), "it_apple"},
        {std::regex("herb|leaf|greens|flower"), "it_herb"},
        {std::regex("ingot|iron|bronze|copper|metal"), "it_ingot"},
        {std::regex("ore"), "it_ore"},
        {std::regex("wheat|grain|flour|seed|barley|oat|rye"), "it_wheat"},
        {std::regex("hammer|axe|tool|pick|saw|sickle"), "it_hammer"}};
    for (const auto& [re, sp] : icons)
        if (std::regex_search(item, re)) return sp;
    return "";
}

bool isPerson(Ctx& c, long long id) {
    const Json* p = c.person(id);
    return p && jstr(*p, "sp").empty();
}

bool canTalk(Ctx& c, long long id) {
    if (c.meId() < 0) {
        c.toast(c.L("ui2d.lead_first"));
        return false;
    }
    if (id < 0 || id == c.meId() || !isPerson(c, id)) {
        c.toast(c.L("ui2d.talk.no_person"));
        return false;
    }
    return true;
}

// a slot of a thing: the icon (or the first letter), the count, a mark of taste; true when clicked (1) / right-clicked (-1)
int slot(Ctx& c, const ui::Rect& r, const Json& g, int n, bool dim, std::uint64_t id, bool* hover = nullptr) {
    const float U = c.u();
    ui::Input& in = c.input();
    const double taste = jnum(g, "taste");
    c.layoutHit(r);
    const bool over = r.contains(in.mouseX, in.mouseY);
    c.fill(r.x, r.y, r.w, r.h, over ? pal::leather : pal::leatherD);
    c.frame(r.x, r.y, r.w, r.h, taste > 0 ? pal::good : taste < 0 ? pal::bad : pal::bronze.withAlpha(0.7f), taste != 0 ? 2 * U : U);
    const float a = dim ? 0.35f : 1.0f;
    const float ic = r.w * 0.5f;
    // LR-161: the thing's own picture (craft2d.json / resources.json items, as the sheet and the
    // workshop draw it), else the coarse one by its name
    const std::string item = jstr(g, "item");
    std::string sp;
    Json rc;
    for (const Json* look : {&c.craftLook(), &c.resources()})
        if (sp.empty() && look->is_object() && look->contains("items") && (*look)["items"].contains(item)) {
            const Json& rec = (*look)["items"][item];
            if (!rec.is_object()) continue;
            sp = jstr(rec, "sprite");
            rc = rec.value("recolour", Json());
        }
    if (sp.empty()) sp = itemIcon(item);
    if (sp.empty() || !c.spriteAt(sp, rc, r.x + (r.w - ic) / 2, r.y + 4 * U, ic, a)) {
        const std::string name = jstr(g, "name").empty() ? jstr(g, "item") : jstr(g, "name");
        std::size_t at = 0;
        ui::nextCodepoint(name, at);
        c.textC(r.x + r.w / 2, r.y + 6 * U, name.substr(0, at), pal::gold.withAlpha(a), ic * 0.8f);
    }
    const std::string cnt = std::to_string(n);
    c.text(r.right() - c.textW(cnt, 12 * U) - 4 * U, r.y + 2 * U, cnt, pal::text.withAlpha(a), 12 * U, true);
    c.textC(r.x + r.w / 2, r.bottom() - 16 * U, c.fit(jstr(g, "name"), r.w - 4 * U, 11 * U), pal::text.withAlpha(a), 11 * U);
    c.gui().claim(r);
    if (hover) *hover = over;
    (void)id;
    if (over && in.pressed) return 1;
    if (over && in.rightPressed) return -1;
    return 0;
}

// --- the talk window ----------------------------------------------------------------------
// LR-247 (design "Game v2", the talk of 07.12): a panel down the right edge over the
// undarkened map (680 of 1920 design pixels): who it is and how they feel, the talk as lines
// (the newest of theirs the largest), the numbered answers under them; and "own word", a half
// wheel opening left of the panel: what sphere -> its section -> the act -> the tone, the sim's
// chance of each tone on the last ring.
void loadTalk(Ctx& c, Win& w) {
    const long long id = w.data["id"].get<long long>();
    std::string q = "/api/talk?target=" + std::to_string(id);
    if (!jstr(w.data, "tone").empty()) q += "&tone=" + jstr(w.data, "tone");
    const Json d = c.get(q);
    w.data["at"] = now();
    if (!d.is_object()) return;
    if (jflag(d, "ok")) {
        const Json them = d.value("them", Json::object());
        if (!w.data.contains("start") || jid(w.data["start"], "id") != jid(them, "id"))
            w.data["start"] = {{"id", jid(them, "id")}, {"rel", d.value("rel", Json::object())}};
        if (jstr(w.data, "tone").empty()) w.data["tone"] = jstr(d, "tone");
        if (!w.data.contains("d") || jarr(w.data["d"], "lines") != jarr(d, "lines")) w.data["scrollDown"] = true;
    }
    w.data["d"] = d;
}

void talkTitle(Ctx& c, Win& w) {
    const Json& d = w.data["d"];
    std::string who;
    if (jflag(d, "ok")) who = jstr(d["them"], "name_ins");
    else if (const Json* p = c.person(w.data["id"].get<long long>())) who = jstr(*p, "name");
    w.title = c.L("ui2d.talk.title", {{"who", who}});
}

constexpr double kPi = 3.14159265358979323846;
constexpr float kPanelW = 680, kR0 = 152, kHub = 150;

// the panel's box and the wheel's centre (its left edge, at the tab) on this screen
ui::Rect talkPanel(Ctx& c) {
    const float U = c.u(), W = c.screenW(), H = c.screenH();
    const float pw = std::round(std::min(kPanelW * U, W * 0.6f));
    return {W - pw, 0, pw, H};
}

// the wheel's outer radius for n segments and its centre; scaled down when the screen is short
struct WheelGeo {
    float cx = 0, cy = 0, r0 = 0, r1 = 0, hub = 0, k = 1;
};
WheelGeo wheelGeo(Ctx& c, int n) {
    const float U = c.u(), H = c.screenH();
    WheelGeo g;
    const float r1 = (n > 6 ? 470 : 410) * U;
    g.k = std::min(1.0f, (H / 2 - 8 * U) / r1);
    g.r1 = r1 * g.k, g.r0 = kR0 * U * g.k, g.hub = kHub * U * g.k;
    g.cx = talkPanel(c).x;
    g.cy = std::clamp(640 * U, g.r1 + 8 * U, H - g.r1 - 8 * U);
    return g;
}

// a band of a ring from angle a0 to a1 (radians, y down) between radii ra and rb
void ringBand(Ctx& c, float cx, float cy, float ra, float rb, double a0, double a1, const ui::Colour& col) {
    const int steps = std::max(2, int(std::ceil((a1 - a0) * rb / 6.0)));
    std::vector<SDL_Vertex> v;
    v.reserve(std::size_t(steps) * 6);
    const SDL_FColor fc{col.r, col.g, col.b, col.a};
    auto P = [&](float r, double a) { return SDL_Vertex{{float(cx + std::cos(a) * r), float(cy + std::sin(a) * r)}, fc, {0, 0}}; };
    for (int i = 0; i < steps; ++i) {
        const double b0 = a0 + (a1 - a0) * i / steps, b1 = a0 + (a1 - a0) * (i + 1) / steps;
        const SDL_Vertex p0 = P(ra, b0), p1 = P(rb, b0), p2 = P(rb, b1), p3 = P(ra, b1);
        v.insert(v.end(), {p0, p1, p2, p0, p2, p3});
    }
    c.tris(v);
}

const char* sphereGlyph(const std::string& id) {
    static const std::map<std::string, const char*> m = {{"social", "talk"},  {"family", "people"}, {"economy", "coin"},
                                                         {"politics", "crown"}, {"knowledge", "scroll"}, {"faith", "altar"},
                                                         {"violence", "sword"}, {"medicine", "herb"}};
    const auto it = m.find(id);
    return it == m.end() ? "star" : it->second;
}
const char* toneGlyph(const std::string& id) {
    static const std::map<std::string, const char*> m = {{"warm", "heart"},   {"polite", "hand"}, {"neutral", "talk"}, {"playful", "star"},
                                                         {"pleading", "drop"}, {"cold", "eye"},   {"hostile", "bolt"}};
    const auto it = m.find(id);
    return it == m.end() ? "talk" : it->second;
}

std::string chanceText(Ctx& c, const Json& a) {
    if (a.contains("can") && !jflag(a, "can")) return jstr(a, "why");
    if (jstr(a, "kind") == "certain" || !a.contains("chance") || !a["chance"].is_number()) return c.L("ui2d.talk.certain");
    if (jstr(a, "kind") == "win") return c.L("ui2d.talk.win", {{"p", std::to_string(int(std::lround(jnum(a, "chance") * 100)))}});
    return pct(jnum(a, "chance"));
}

// the wheel: {step 0 sphere | 1 section | 2 act | 3 tone, sphere, sub, act, actName, choose?, tones?, hover, skipSub}
struct WheelItem {
    std::string name, glyph, sub;
    ui::Colour subCol;
    bool dim = false;
    std::function<void()> go;
};

void wheelOpen(Win& w) { w.data["wheel"] = {{"step", 0}, {"hover", -1}}; }
void wheelBack(Win& w) {
    if (!w.data.contains("wheel")) return;
    Json& wh = w.data["wheel"];
    int st = int(jnum(wh, "step"));
    if (st == 2 && wh.contains("choose")) {   // a parametric act's choices: back to the acts
        wh.erase("choose");
    } else if (st <= 0) {
        w.data.erase("wheel");
        return;
    } else {
        --st;
        if (st == 1 && jflag(wh, "skipSub")) st = 0;
        wh["step"] = st;
    }
    wh["hover"] = -1;
}

// does the act with this id lie in the talk's data; the act's json
const Json* actOf(const Json& d, const std::string& id) {
    for (const auto& sp : jarr(d, "spheres"))
        for (const auto& a : jarr(sp, "acts"))
            if (jstr(a, "id") == id) return &a;
    return nullptr;
}

void perform(Ctx& c, Win& w, const std::string& act, const std::string& name, const std::string& tone) {
    const long long talkId = w.data["id"].get<long long>();
    const Json r2 = c.cmd({{"op", "cmd"}, {"type", "perform"}, {"args", {{"id", c.meId()}, {"interaction", act}, {"target", talkId}, {"tone", tone}}}});
    const std::string rr = jstr(r2, "result");
    c.toast(rr.empty() || rr == "ok" ? name : (jstr(r2, "text").empty() ? rr : jstr(r2, "text")));
    w.data["tone"] = tone;   // the tone chosen stays the talk's
    w.data["at"] = now() - 800;   // look again soon: the sim answers on its step
}

std::vector<WheelItem> wheelItems(Ctx& c, Screens& s, Win& w, const Json& d, std::string& q, std::vector<std::string>& crumb) {
    Json& wh = w.data["wheel"];
    const int step = int(jnum(wh, "step"));
    std::vector<WheelItem> out;
    const Json* sphere = nullptr;
    for (const auto& sp : jarr(d, "spheres"))
        if (jstr(sp, "id") == jstr(wh, "sphere")) sphere = &sp;
    crumb = {sphere ? jstr(*sphere, "name") : "", "", jstr(wh, "actName"), ""};
    if (sphere)
        for (const auto& sb : jarr(*sphere, "subs"))
            if (jstr(sb, "id") == jstr(wh, "sub")) crumb[1] = jstr(sb, "name");
    q = c.L("ui2d.talk.wheel.q" + std::to_string(step));
    auto set = [&w](Json p) {
        for (auto& [k, v] : p.items()) w.data["wheel"][k] = v;
        w.data["wheel"]["hover"] = -1;
    };
    if (step == 0) {
        for (const auto& sp : jarr(d, "spheres")) {
            int can = 0;
            for (const auto& a : jarr(sp, "acts")) can += jflag(a, "can") ? 1 : 0;
            const Json subs = sp.value("subs", Json::array());
            const std::string id = jstr(sp, "id");
            WheelItem it{jstr(sp, "name"), sphereGlyph(id), std::to_string(can), pal::dim, can == 0, {}};
            it.go = [set, id, subs]() {
                if (subs.size() == 1) set({{"step", 2}, {"sphere", id}, {"sub", jstr(subs[0], "id")}, {"skipSub", true}});
                else set({{"step", 1}, {"sphere", id}, {"skipSub", false}});
            };
            out.push_back(std::move(it));
        }
    } else if (step == 1 && sphere) {
        for (const auto& sb : jarr(*sphere, "subs")) {
            int can = 0;
            for (const auto& id : jarr(sb, "acts"))
                if (const Json* a = actOf(d, id.get<std::string>()); a && jflag(*a, "can")) ++can;
            const std::string id = jstr(sb, "id");
            WheelItem it{jstr(sb, "name"), sphereGlyph(jstr(*sphere, "id")), std::to_string(can), pal::dim, can == 0, {}};
            it.go = [set, id]() { set({{"step", 2}, {"sub", id}}); };
            out.push_back(std::move(it));
        }
    } else if (step == 2 && sphere) {
        Json acts = Json::array();
        if (wh.contains("choose") && wh["choose"].is_array()) acts = wh["choose"];
        else
            for (const auto& sb : jarr(*sphere, "subs"))
                if (jstr(sb, "id") == jstr(wh, "sub"))
                    for (const auto& id : jarr(sb, "acts"))
                        if (const Json* a = actOf(d, id.get<std::string>())) acts.push_back(*a);
        const long long talkId = w.data["id"].get<long long>();
        for (const auto& a : acts) {
            const bool can = !a.contains("can") || jflag(a, "can");
            WheelItem it{jstr(a, "name"), sphereGlyph(jstr(*sphere, "id")), chanceText(c, a), can ? pal::acc : pal::bad, !can, {}};
            const std::string id = jstr(a, "id"), name = jstr(a, "name"), why = jstr(a, "why");
            const bool trade = id.rfind("trade_", 0) == 0 && jflag(d, "trade");
            const Json choices = a.value("choices", Json());
            Ctx* cp = &c;
            Screens* sp = &s;
            Win* wp = &w;
            it.go = [cp, sp, wp, set, can, id, name, why, trade, choices, talkId]() {
                if (!can) {
                    cp->toast(why.empty() ? name : why);
                    return;
                }
                if (trade) {
                    wp->data.erase("wheel");
                    openTalk(*cp, *sp, talkId, true);
                    return;
                }
                if (choices.is_array() && !choices.empty()) {
                    set({{"choose", choices}});
                    return;
                }
                // the tone step: this act's chance in every tone
                std::string qs = "/api/talk?target=" + std::to_string(talkId) + "&act=" + id;
                if (!jstr(wp->data, "tone").empty()) qs += "&tone=" + jstr(wp->data, "tone");
                const Json r = cp->get(qs);
                Json tones = r.is_object() && r.contains("act_tones") ? r["act_tones"].value("tones", Json::array()) : Json::array();
                if (tones.empty()) {   // a world without tones: said as it is
                    perform(*cp, *wp, id, name, jstr(wp->data, "tone"));
                    wp->data.erase("wheel");
                    return;
                }
                set({{"step", 3}, {"act", id}, {"actName", name}, {"tones", tones}});
            };
            out.push_back(std::move(it));
        }
    } else if (step == 3) {
        const Json tones = wh.value("tones", Json::array());
        const std::string act = jstr(wh, "act"), name = jstr(wh, "actName");
        for (const auto& tn : tones) {
            const double ch = jnum(tn, "chance");
            const bool sure = jstr(tn, "kind") == "certain";
            const std::string id = jstr(tn, "id");
            WheelItem it{jstr(tn, "name"), toneGlyph(id), sure ? c.L("ui2d.talk.certain") : pct(ch), sure || ch >= 0.5 ? pal::good : pal::warn, false, {}};
            Ctx* cp = &c;
            Win* wp = &w;
            it.go = [cp, wp, act, name, id]() {
                wp->data.erase("wheel");
                perform(*cp, *wp, act, name, id);
            };
            out.push_back(std::move(it));
        }
    }
    return out;
}

// the wheel over the map left of the panel; true while it is open
void renderWheel(Ctx& c, Screens& s, Win& w, const Json& d) {
    if (!w.data.contains("wheel")) return;
    const float U = c.u();
    ui::Input& in = c.input();
    std::string q;
    std::vector<std::string> crumb;
    std::vector<WheelItem> items = wheelItems(c, s, w, d, q, crumb);
    if (!w.data.contains("wheel")) return;   // an item closed it while building (none do; safe)
    Json& wh = w.data["wheel"];
    const int step = int(jnum(wh, "step")), n = int(items.size());
    const WheelGeo g = wheelGeo(c, n);
    // the map darkens towards the panel
    {
        const float x0 = g.cx * 0.3f;
        const SDL_FColor a{0, 0, 0, 0}, b{0, 0, 0, 0.55f};
        auto V = [](float x, float y, SDL_FColor col) { return SDL_Vertex{{x, y}, col, {0, 0}}; };
        const float H = c.screenH();
        c.tris({V(x0, 0, a), V(g.cx, 0, b), V(g.cx, H, b), V(x0, 0, a), V(g.cx, H, b), V(x0, H, a)});
    }
    const double span = n > 0 ? kPi / n : kPi;
    // the pointer: which segment, the hub
    const float dx = in.mouseX - g.cx, dy = in.mouseY - g.cy, rr = std::sqrt(dx * dx + dy * dy);
    int over = -1;
    if (n > 0 && dx < 0 && rr >= g.r0 && rr <= g.r1) {
        double a = std::atan2(dy, dx);   // (pi/2 .. 3pi/2 on the left half)
        if (a < 0) a += 2 * kPi;
        over = std::clamp(int((a - kPi / 2) / span), 0, n - 1);
    }
    const bool onHub = dx < 0 && rr < g.hub;
    if (over >= 0 && int(jnum(wh, "hover")) != over) wh["hover"] = over;
    int hv = int(wh.value("hover", -1));
    if (step == 3 && hv < 0) {   // the tone step lights the talk's tone
        const Json& tones = wh["tones"];
        for (std::size_t k = 0; k < tones.size(); ++k)
            if (jstr(tones[k], "id") == jstr(w.data, "tone")) hv = int(k);
        if (hv < 0) hv = 0;
    }
    // the ring: a frame-coloured half under the segments shows as their 4 px seams
    ringBand(c, g.cx, g.cy, g.r0 - 2 * U, g.r1 + 2 * U, kPi / 2, 3 * kPi / 2, pal::fd);
    const float seam = 2 * U;
    for (int i = 0; i < n; ++i) {
        const double a0 = kPi / 2 + i * span, a1 = a0 + span;
        const bool on = i == hv;
        const double ga = seam / g.r0;
        ringBand(c, g.cx, g.cy, g.r0 + seam, g.r1 - seam, a0 + (i ? ga : 0), a1 - (i < n - 1 ? ga : 0),
                 on ? pal::acc : (i % 2 ? pal::panel : pal::panel2));
        ringBand(c, g.cx, g.cy, g.r1 - 8.5f * U * g.k, g.r1 - 5.5f * U * g.k, a0 + 0.02, a1 - 0.02, on ? pal::fd : pal::fl);
        // the label: key, glyph, name, the sub line
        const WheelItem& it = items[std::size_t(i)];
        const double am = a0 + span / 2;
        const float rm = (g.r0 + g.r1) / 2 + 8 * U * g.k, arc = float(rm * span);
        const float lw = std::min(170 * U, arc * 0.82f);
        const float fsz = (n > 6 ? 15 : 18) * U, isz = std::round((n > 6 ? 22 : 30) * U * g.k);
        const ui::Colour fg = on ? pal::onAcc : it.dim ? pal::dim : pal::text;
        auto rows = c.wrap(it.name, lw, fsz);
        if (rows.size() > 2) {
            rows.resize(2);
            rows[1] = c.fit(rows[1] + "…", lw, fsz);
        }
        const float kH = c.textH(10 * U), nH = c.textH(fsz) * 1.1f, sH = it.sub.empty() ? 0 : c.textH(11 * U);
        const float th = kH + 3 * U + isz + 3 * U + nH * rows.size() + (sH > 0 ? 3 * U + sH : 0);
        const float x = float(g.cx + std::cos(am) * rm), y0 = float(g.cy + std::sin(am) * rm) - th / 2;
        float y = y0;
        c.textC(x, y, std::to_string(i + 1), on ? pal::onAcc : pal::dim, 10 * U);
        y += kH + 3 * U;
        c.glyph(it.glyph, std::round(x - isz / 2), std::round(y), isz, on ? pal::onAcc : pal::text, on ? pal::fd : pal::fl, it.dim && !on ? 0.5f : 1.0f);
        y += isz + 3 * U;
        for (const auto& r : rows) {
            c.textC(x, y, r, fg, fsz);
            y += nH;
        }
        if (sH > 0) c.textC(x, y + 3 * U, c.fit(it.sub, lw, 11 * U), on ? pal::onAcc : it.subCol, 11 * U);
    }
    // the hub: where we are, the question, the chance, back
    ringBand(c, g.cx, g.cy, 0, g.hub, kPi / 2, 3 * kPi / 2, pal::fl);
    ringBand(c, g.cx, g.cy, 0, g.hub - 3 * U, kPi / 2, 3 * kPi / 2, pal::fd);
    ringBand(c, g.cx, g.cy, 0, g.hub - 7 * U, kPi / 2, 3 * kPi / 2, pal::panel);
    {
        const float right = g.cx - 14 * U;
        // the text column narrows with the half disc: keep it inside at its rows' heights
        auto room = [&](float y) {
            const float h = std::abs(y - g.cy) + 2 * U;
            const float r = g.hub - 10 * U;
            return h >= r ? 0.0f : std::sqrt(r * r - h * h) - 14 * U;
        };
        std::string chance;
        if (step == 3 && hv >= 0 && hv < n) chance = items[std::size_t(hv)].sub;
        const float chipH = c.textH(11 * U) + 2 * U, qH = c.textH(20 * U), cH = chance.empty() ? 0 : c.textH(20 * U), bH = c.textH(10 * U);
        const float total = 4 * (chipH + 2 * U) + 4 * U + qH + (cH > 0 ? 4 * U + cH : 0) + 4 * U + bH;
        float y = g.cy - total / 2;
        for (int k = 0; k < 4; ++k) {
            const bool cur = k == step, done = k < step;
            const std::string t = c.fit(done && !crumb[std::size_t(k)].empty() ? crumb[std::size_t(k)] : std::to_string(k + 1),
                                        std::min(100 * U, room(y)) - 12 * U, 11 * U);
            const float tw = c.textW(t, 11 * U) + 12 * U;
            if (cur || done) c.fill(right - tw, y, tw, chipH, cur ? pal::acc : pal::panel2);
            c.text(right - tw + 6 * U, y + U, t, cur ? pal::onAcc : pal::dim, 11 * U);
            y += chipH + 2 * U;
        }
        y += 4 * U;
        const std::string qq = c.fitHead(q, room(y + qH), 20 * U);
        c.head(right - c.headW(qq, 20 * U), y, qq, pal::text, 20 * U);
        y += qH + 4 * U;
        if (cH > 0) {
            c.text(right - c.textW(chance, 20 * U), y, chance, items[std::size_t(hv)].subCol, 20 * U);
            y += cH + 4 * U;
        }
        // the hint whole where the half disc has room for it, else just the key
        std::string back = c.L(step ? "ui2d.talk.wheel.back" : "ui2d.talk.wheel.close");
        if (c.textW(back, 10 * U) > room(y + bH)) back = c.fit("ESC", room(y + bH), 10 * U);
        c.text(right - c.textW(back, 10 * U), y, back, pal::dim, 10 * U);
    }
    // the preview of what is said: the act, the tone
    if (step == 3 && hv >= 0 && hv < n) {
        const float pw = 420 * U * g.k, px = g.cx - 10 * U - pw;
        const std::string t = "«" + jstr(wh, "actName") + "» — " + items[std::size_t(hv)].name;
        const auto rows = c.wrap(t, pw - 28 * U - 4 * U, 17 * U);
        const float lh = c.textH(17 * U) * 1.2f, ph = rows.size() * lh + 20 * U;
        const float py = std::max(8 * U, g.cy - g.r1 - ph - 8 * U);
        c.fill(px, py, pw, ph, pal::panel);
        c.frame(px, py, pw, ph, pal::fd, 3 * U);
        c.fill(px + pw - 4 * U, py, 4 * U, ph, pal::acc);
        float y = py + 10 * U;
        for (const auto& r : rows) {
            c.text(px + pw - 18 * U - c.textW(r, 17 * U), y, r, pal::text, 17 * U);
            y += lh;
        }
    }
    // the clicks: a segment, the hub (back), the map outside (closes)
    const ui::Rect panel = talkPanel(c);
    if (in.pressed && !panel.contains(in.mouseX, in.mouseY)) {
        in.pressed = false;
        if (over >= 0) items[std::size_t(over)].go();
        else if (onHub) wheelBack(w);
        else w.data.erase("wheel");
    }
    // a digit typed (onKey) picks a segment
    if (w.data.contains("wheel") && w.data.contains("key")) {
        const int k = int(jnum(w.data, "key"));
        w.data.erase("key");
        if (k >= 1 && k <= n) items[std::size_t(k - 1)].go();
    }
}

// the numbered answers under the talk: an ask of theirs, the topics, trade, leave
struct TalkOpt {
    std::string text, tag;
    ui::Colour tagCol;
    std::function<void()> go;
};

// LR-266 (the approved layout of 08.12, Game v2 for a group): the head of a talk circle - its
// members in a row (face, name, how they feel about you, their mood, how they took the last
// line, "waits for your answer"), "All" before them, one standing by to call in after them;
// a click (or Tab) on one is whom you speak to. Returns the y under it.
float circleHead(Ctx& c, Win& w, const Json& d, const ui::Rect& in4, float hy, const ui::Rect& closeR) {
    const float U = c.u();
    ui::Input& in = c.input();
    const Json& circ = d["circle"];
    const Json& ms = jarr(circ, "members");
    const long long cur = w.data["id"].get<long long>();
    const bool all = jflag(w.data, "all");
    // the title: "Talk · n people"
    const float x0 = in4.x + 24 * U;
    const std::string title = c.fitHead(c.L("ui2d.talk.circle.title"), (closeR.x - x0) * 0.6f, 28 * U);
    c.head(x0, hy, title, pal::text, 28 * U);
    const float tx = x0 + c.headW(title, 28 * U) + 12 * U;
    c.text(tx, hy + c.textH(28 * U) - c.textH(15 * U), c.fit(c.L("ui2d.talk.circle.count", {{"n", std::to_string(ms.size() + 1)}}), closeR.x - tx, 15 * U),
           pal::dim, 15 * U);
    // how each took the newest line
    std::map<long long, std::string> react;
    const Json& lines = jarr(d, "lines");
    if (!lines.empty())
        for (const auto& r : jarr(lines.back(), "reacts")) react[jid(r, "who")] = jstr(r, "kind");
    const float sy = hy + c.textH(28 * U) + 12 * U;
    const float allW = 76 * U, mW = 104 * U, nearW = 64 * U, gap = 10 * U, face = 56 * U;
    const float boxH = 6 * U + face + 4 * U + c.textH(17 * U) + 4 * U + 6 * U + 4 * U + c.textH(12 * U) + 6 * U;
    auto pickTo = [&w](long long id, bool toAll) {
        if (toAll) w.data["all"] = true;
        else {
            w.data.erase("all");
            w.data["id"] = id;
        }
        w.data["at"] = 0;   // look again at once
    };
    auto box = [&](const ui::Rect& r, bool on) {
        c.fill(r.x - 2 * U, r.y - 2 * U, r.w + 4 * U, r.h + 4 * U, on ? pal::acc : pal::fl.withAlpha(0.45f));
        c.fill(r.x, r.y, r.w, r.h, pal::fd);
        c.fill(r.x + 3 * U, r.y + 3 * U, r.w - 6 * U, r.h - 6 * U, on ? pal::panel2 : pal::panel);
    };
    float x = x0;
    {   // All
        const ui::Rect r{x, sy, allW, boxH};
        c.layoutHit(r);
        const bool ov = r.contains(in.mouseX, in.mouseY);
        box(r, all || ov);
        const std::string nm = c.fitHead(c.L("ui2d.talk.circle.all"), allW - 8 * U, 20 * U);
        c.head(r.x + (allW - c.headW(nm, 20 * U)) / 2, r.y + boxH / 2 - c.textH(20 * U), nm, all ? pal::acc : pal::acc2, 20 * U);
        c.textC(r.x + allW / 2, r.y + boxH / 2 + 4 * U, std::to_string(ms.size()), all ? pal::acc : pal::dim, 11 * U);
        if (ov && in.pressed) {
            in.pressed = false;
            pickTo(cur, true);
        }
        x += allW + gap;
    }
    const Json& near = jarr(circ, "near");
    const float room = in4.right() - 24 * U - x - (near.empty() ? 0 : nearW + gap);
    const int fit = std::max(1, int((room + gap) / (mW + gap)));
    int shown = 0;
    for (const auto& m : ms) {
        if (shown >= fit) break;
        ++shown;
        const long long id = jid(m, "id");
        const bool on = !all && id == cur;
        const ui::Rect r{x, sy, mW, boxH};
        c.layoutHit(r);
        const bool ov = r.contains(in.mouseX, in.mouseY);
        box(r, on || ov);
        const float fx = r.x + (mW - face) / 2, fy = r.y + 6 * U;
        c.fill(fx - 2 * U, fy - 2 * U, face + 4 * U, face + 4 * U, pal::fd);
        c.fill(fx, fy, face, face, pal::panel2);
        c.face(id, jstr(m, "name"), fx, fy, face);
        float yy = fy + face + 4 * U;
        const std::string nm = c.fitHead(jstr(m, "name"), mW - 8 * U, 17 * U);
        c.head(r.x + (mW - c.headW(nm, 17 * U)) / 2, yy, nm, on ? pal::acc : pal::text, 17 * U);
        yy += c.textH(17 * U) + 4 * U;
        // how they feel about you: a bar from the middle
        const double v = std::clamp(jnum(m, "affinity"), -1.0, 1.0);
        const float bw = 76 * U, bx = r.x + (mW - bw) / 2, mid = bx + bw / 2, len = float(std::abs(v)) * bw / 2;
        c.fill(bx - U, yy - U, bw + 2 * U, 6 * U + 2 * U, pal::fd);
        c.fill(bx, yy, bw, 6 * U, ui::Colour(0, 0, 0, 0.45f));
        c.fill(v >= 0 ? mid : mid - len, yy, len, 6 * U, v < 0 ? pal::bad : v > 0.3 ? pal::good : pal::acc2);
        c.fill(mid - U * 0.5f, yy - 2 * U, U, 10 * U, pal::dim);
        yy += 6 * U + 4 * U;
        const double mood = jnum(m, "mood");
        c.textC(r.x + mW / 2, yy, c.fit(jstr(m, "mood_word"), mW - 8 * U, 12 * U), mood > 0.3 ? pal::good : mood < -0.2 ? pal::bad : pal::dim, 12 * U);
        // the newest line: a nod or a frown, in the corner
        if (const auto it = react.find(id); it != react.end()) {
            const std::string mark = it->second == "agree" ? "+" : "-";
            const float cw = c.textW(mark, 12 * U) + 10 * U, ch = c.textH(12 * U) + 4 * U;
            const float cx = r.right() - cw + 8 * U, cy = r.y - 12 * U;
            c.fill(cx - 2 * U, cy - 2 * U, cw + 4 * U, ch + 4 * U, pal::fd);
            c.fill(cx, cy, cw, ch, it->second == "agree" ? pal::good : pal::warn);
            c.textC(cx + cw / 2, cy + 2 * U, mark, pal::onAcc, 12 * U);
        }
        if (jflag(m, "waits"))
            c.textC(r.x + mW / 2, r.bottom() + 6 * U, c.fit(c.L("ui2d.talk.circle.waits"), mW + gap, 10 * U), pal::warn, 10 * U);
        if (ov && in.pressed) {
            in.pressed = false;
            pickTo(id, false);
        }
        x += mW + gap;
    }
    if (!near.empty()) {   // one standing by: call them in
        const Json& n = near[0];
        const ui::Rect r{in4.right() - 24 * U - nearW, sy, nearW, boxH};
        c.layoutHit(r);
        const bool ov = r.contains(in.mouseX, in.mouseY);
        for (float k = 0; k < r.w; k += 8 * U) {   // a dashed frame
            c.fill(r.x + k, r.y, std::min(4 * U, r.w - k), 2 * U, ov ? pal::acc : pal::dim);
            c.fill(r.x + k, r.bottom() - 2 * U, std::min(4 * U, r.w - k), 2 * U, ov ? pal::acc : pal::dim);
        }
        for (float k = 0; k < r.h; k += 8 * U) {
            c.fill(r.x, r.y + k, 2 * U, std::min(4 * U, r.h - k), ov ? pal::acc : pal::dim);
            c.fill(r.right() - 2 * U, r.y + k, 2 * U, std::min(4 * U, r.h - k), ov ? pal::acc : pal::dim);
        }
        float yy = r.y + boxH / 2 - c.textH(22 * U);
        c.textC(r.x + nearW / 2, yy, "+", ov ? pal::acc : pal::dim, 22 * U);
        yy += c.textH(22 * U) + 2 * U;
        c.textC(r.x + nearW / 2, yy, c.fit(jstr(n, "name"), nearW - 6 * U, 10 * U), pal::dim, 10 * U);
        yy += c.textH(10 * U) + 2 * U;
        c.textC(r.x + nearW / 2, yy, std::to_string(int(jnum(n, "m"))) + " m", pal::dim, 10 * U);
        if (ov && in.pressed) {
            in.pressed = false;
            const Json res = c.cmd({{"op", "cmd"}, {"type", "circle_invite"}, {"args", {{"id", c.meId()}, {"who", jid(n, "id")}}}});
            if (jstr(res, "result") == "refused") c.toast(c.L("ui2d.talk.circle.refused", {{"who", jstr(n, "name")}}));
            w.data["at"] = 0;
        }
    }
    // to whom: the name, and how your words go down with the others
    float y = sy + boxH + 24 * U;
    const std::string to = c.L("ui2d.talk.circle.to");
    c.text(x0, y + c.textH(20 * U) - c.textH(12 * U), to, pal::dim, 12 * U);
    float nx = x0 + c.textW(to, 12 * U) + 10 * U;
    std::string who = c.L("ui2d.talk.circle.all");
    for (const auto& m : ms)
        if (!all && jid(m, "id") == cur) who = jstr(m, "name");
    who = c.fitHead(who, (in4.right() - 24 * U - nx) * 0.45f, 20 * U);
    c.head(nx, y, who, pal::acc, 20 * U);
    nx += c.headW(who, 20 * U) + 12 * U;
    std::string note;
    if (all) note = c.L("ui2d.talk.circle.all_note");
    else
        for (const auto& m : ms) {
            const std::string k = jstr(m, "react_me");
            if (k.empty() || jid(m, "id") == cur) continue;
            note += (note.empty() ? "" : " · ") + jstr(m, "name") + (k == "agree" ? " +" : " -");
        }
    c.text(nx, y + c.textH(20 * U) - c.textH(15 * U), c.fit(note, in4.right() - 24 * U - nx, 15 * U), pal::dim, 15 * U);
    y += c.textH(20 * U) + 8 * U;
    return y;
}

void renderTalk(Ctx& c, Screens& s, Win& w, const ui::Rect& screen) {
    const float U = c.u();
    ui::Ui& g = c.gui();
    ui::Input& in = c.input();
    const Json d = w.data.value("d", Json());
    talkTitle(c, w);
    const ui::Rect P = talkPanel(c);
    // the layout check's look at the wheel (LR_2D_LAYOUT_CHECK, its "tab")
    if (w.frames == 0 && w.tab.rfind("wheel", 0) == 0 && jflag(d, "ok") && !w.data.contains("wheel")) {
        wheelOpen(w);
        if (w.tab == "wheel_tone")   // the last ring: the first act that can be done, through its own click
            for (const auto& sp : jarr(d, "spheres"))
                for (const auto& sb : jarr(sp, "subs"))
                    for (const auto& id : jarr(sb, "acts"))
                        if (const Json* a = actOf(d, id.get<std::string>());
                            a && jflag(*a, "can") && !a->contains("choices") && jstr(*a, "id").rfind("trade_", 0) != 0 && w.data["wheel"].value("step", 0) == 0) {
                            w.data["wheel"] = {{"step", 2}, {"hover", -1}, {"sphere", jstr(sp, "id")}, {"sub", jstr(sb, "id")}};
                            std::string q;
                            std::vector<std::string> crumb;
                            for (auto& it : wheelItems(c, s, w, d, q, crumb))
                                if (!it.dim && w.data["wheel"].value("step", 0) == 2) it.go();
                        }
    }
    // the panel: a frame line on the left, a lighter one outside it, a shadow on the map
    for (int k = 0; k < 6; ++k) c.fill(P.x - 3 * U - (k + 1) * 3 * U, 0, 3 * U, P.h, ui::Colour(0, 0, 0, 0.08f * (6 - k) / 6));
    c.fill(P.x - 3 * U, 0, 3 * U, P.h, pal::fl);
    c.fill(P.x, 0, P.w, P.h, pal::panel);
    c.fill(P.x, 0, 4 * U, P.h, pal::fd);
    const ui::Rect in4{P.x + 4 * U, 0, P.w - 4 * U, P.h};
    g.claim(P);
    if (!d.is_object() || !jflag(d, "ok")) {
        c.parchLines(in4.x + 24 * U, 24 * U, in4.w - 48 * U, {c.L(d.is_object() ? "ui2d.talk.dead" : "ui2d.loading")}, 14 * U);
        if (in.pressed && !P.contains(in.mouseX, in.mouseY)) w.closing = true;
        return;
    }
    const long long talkId = w.data["id"].get<long long>();
    const Json me = d.value("me", Json::object()), them = d.value("them", Json::object());
    const std::string meName = jstr(me, "name"), themName = jstr(them, "name");
    // the head: portrait, name and role, how they feel, close (LR-266: in a circle, its members)
    const bool group = d.contains("circle") && d["circle"].is_object();
    const float hx = in4.x + 24 * U, hy = 18 * U, fsz = 76 * U;
    if (!group) {
        c.fill(hx - 5 * U, hy - 5 * U, fsz + 10 * U, fsz + 10 * U, pal::fl);
        c.fill(hx - 3 * U, hy - 3 * U, fsz + 6 * U, fsz + 6 * U, pal::fd);
        c.fill(hx, hy, fsz, fsz, pal::panel2);
        c.face(jid(them, "id"), themName, hx, hy, fsz);
    }
    const ui::Rect closeR{in4.right() - 24 * U - std::max(c.minHit(), c.textW("ESC ×", 13 * U) + 8 * U), hy - 4 * U,
                          std::max(c.minHit(), c.textW("ESC ×", 13 * U) + 8 * U), std::max(c.minHit(), c.textH(13 * U) + 8 * U)};
    {
        c.layoutHit(closeR);
        const bool ov = closeR.contains(in.mouseX, in.mouseY);
        c.text(closeR.x + 4 * U, closeR.y + 4 * U, "ESC ×", ov ? pal::acc : pal::dim, 13 * U);
        if (ov && in.pressed) w.closing = true;
    }
    if (!group) {
        const float tx = hx + fsz + 14 * U, tw = closeR.x - 8 * U - tx;
        const float nameH = c.textH(28 * U);
        const std::string nm = c.fitHead(themName, tw * 0.62f, 28 * U);
        const float ny = hy + (fsz - nameH - 4 * U - 16 * U) / 2;
        c.head(tx, ny, nm, pal::text, 28 * U);
        const float rx = tx + c.headW(nm, 28 * U) + 10 * U;
        const std::string role = c.fit(jstr(them, "role"), tx + tw - rx, 15 * U);
        c.text(rx, ny + nameH - c.textH(15 * U), role, pal::dim, 15 * U);
        // affinity as a bar from the middle; the strongest of the rest beside it
        const Json rel = d.value("rel", Json::object()), names = d.value("rel_names", Json::object());
        const double v = std::clamp(jnum(rel, "affinity"), -1.0, 1.0);
        const float by = ny + nameH + 8 * U, bw = 160 * U, bh = 8 * U;
        const ui::Colour rc = v < 0 ? pal::bad : v > 0.3 ? pal::good : pal::acc2;
        c.fill(tx, by, bw + 4 * U, bh + 4 * U, pal::fd);
        c.fill(tx + 2 * U, by + 2 * U, bw, bh, ui::Colour(0, 0, 0, 0.4f));
        const float mid = tx + 2 * U + bw / 2, len = float(std::abs(v)) * bw / 2;
        c.fill(v >= 0 ? mid : mid - len, by + 2 * U, len, bh, rc);
        c.fill(mid - U, by - 2 * U, 2 * U, bh + 8 * U, pal::dim);
        const std::string rv = signed100(v);
        float x = tx + bw + 14 * U;
        c.text(x, by + (bh + 4 * U - c.textH(13 * U)) / 2, rv, rc, 13 * U);
        x += c.textW(rv, 13 * U) + 10 * U;
        std::string mood;
        double best = 0.15;
        for (const char* a : {"fear", "trust", "respect", "enmity"})
            if (std::abs(jnum(rel, a)) > best) {
                best = std::abs(jnum(rel, a));
                mood = (jstr(names, a).empty() ? a : jstr(names, a)) + " " + signed100(jnum(rel, a));
            }
        if (!mood.empty()) c.text(x, by + (bh + 4 * U - c.textH(14 * U)) / 2, c.fit(mood, tx + tw - x, 14 * U), pal::warn, 14 * U);
    }
    // Tab: the next one to speak to (All, then each)
    if (group && jflag(w.data, "tabKey")) {
        w.data.erase("tabKey");
        const Json& ms = jarr(d["circle"], "members");
        std::vector<long long> order{-1};
        for (const auto& m : ms) order.push_back(jid(m, "id"));
        const long long at = jflag(w.data, "all") ? -1 : w.data["id"].get<long long>();
        size_t k = 0;
        while (k < order.size() && order[k] != at) ++k;
        const long long next = order[(k + 1) % order.size()];
        if (next < 0) w.data["all"] = true;
        else {
            w.data.erase("all");
            w.data["id"] = next;
        }
        w.data["at"] = 0;
    }
    float y = group ? circleHead(c, w, d, in4, hy, closeR) : hy + fsz + 12 * U;
    y += c.ornament(in4.x + 2 * U, y, in4.w - 8 * U);
    // the foot: how to answer; LR-316: with the language model on, a line for the player's own words
    // (Enter takes it, Enter says it as typed: the model only reads what it means)
    const bool llmOn = d.contains("llm") && d["llm"].is_object();
    const float fieldH = std::max(c.minHit(), c.textH(14 * U) + 12 * U);
    const float footH = 10 * U + c.textH(12 * U) + 14 * U + (llmOn ? fieldH + 8 * U : 0);
    const float footY = P.h - footH;
    c.fill(in4.x, footY, in4.w, 3 * U, pal::fd);
    float fy = footY + 10 * U;
    if (llmOn) {
        const ui::Rect fr{in4.x + 24 * U, fy, in4.w - 48 * U, fieldH};
        c.layoutHit(fr);
        const std::uint64_t fid = ui::widgetId("talk.free");
        if (jflag(w.data, "freeOpen") && !in.enter) {   // not on the Enter that asked for it (it would leave at once)
            g.focus(fid);
            w.data.erase("freeOpen");
        }
        const bool wasTyping = jflag(w.data, "freeTyping"), enter = in.enter, esc = in.escape;
        std::string v = jstr(w.data, "free");
        if (g.textField(fid, fr, v, c.L("ui2d.talk.free.hint"), 400)) w.data["free"] = v;
        const bool typing = g.typing();
        if (wasTyping && !typing) {
            if (enter && v.find_first_not_of(" \t") != std::string::npos) {
                c.cmdToast({{"op", "llm_free"}, {"target", talkId}, {"words", v}});
                w.data["free"] = "";
                w.data["at"] = 0;   // the talk again at once: the words are in it
            } else if (esc) w.data["free"] = "";
        }
        w.data["freeTyping"] = typing;
        fy += fieldH + 8 * U;
    }
    const char* hint = group ? (llmOn ? "ui2d.talk.circle.hint_llm" : "ui2d.talk.circle.hint") : (llmOn ? "ui2d.talk.hint_llm" : "ui2d.talk.hint");
    c.text(in4.x + 24 * U, fy, c.fit(c.L(hint), in4.w - 48 * U, 12 * U), pal::dim, 12 * U);
    // the answers
    std::vector<TalkOpt> opts;
    if (d.contains("ask") && d["ask"].is_object()) {
        for (int k = 0; k < 2; ++k) {
            Ctx* cp = &c;
            Win* wp = &w;
            Screens* sp = &s;
            opts.push_back({c.L(k == 0 ? "ui2d.talk.yes" : "ui2d.talk.no"), "", pal::dim, [cp, wp, sp, k]() {
                                cp->cmdToast({{"op", "cmd"}, {"type", "answer_social"}, {"args", {{"id", cp->meId()}, {"accept", k == 0}}}});
                                loadTalk(*cp, *wp);
                                if (k == 1 && jflag(wp->data, "invite")) sp->close("talk");   // LR-157: a refused invitation closes the window
                            }});
        }
    }
    // LR-274: what they ask of the player's person waits for the player's answer
    if (d.contains("pending") && d["pending"].is_object()) {
        const Json& pq = d["pending"];
        auto list = [&](const char* k) {
            std::string out;
            for (const auto& g : jarr(pq, k)) out += (out.empty() ? "" : ", ") + jstr(g, "name") + " x" + std::to_string((long long)jnum(g, "n"));
            return out;
        };
        std::string what = jstr(pq, "what");
        if (jstr(pq, "kind") == "trade") what = jarr(pq, "take").empty() ? list("give") : list("give") + " <-> " + list("take");
        std::string head = jstr(pq, "text") + (what.empty() ? "" : ": " + what);
        // LR-286: what an answer brought out: the real worth, a promised pay, more days
        if (pq.contains("worth") && pq["worth"].is_object())
            head += " | " + c.L("ui2d.talk.answer.worth") + " " + std::to_string((long long)jnum(pq["worth"], "give")) +
                    (jnum(pq["worth"], "take") > 0 ? " <-> " + std::to_string((long long)jnum(pq["worth"], "take")) : "");
        if (jnum(pq, "pay") > 0) head += " | " + c.L("ui2d.talk.answer.pay") + " " + std::to_string((long long)jnum(pq, "pay"));
        if (jnum(pq, "due_days") > 0) head += " | " + c.L("ui2d.talk.answer.days") + " " + std::to_string((long long)jnum(pq, "due_days"));
        // LR-323: what they give for it (coin, a thing, a service in return, a pledge, an oath)
        if (!jstr(pq, "offer").empty()) head += " | " + c.L("ui2d.talk.offer") + " " + jstr(pq, "offer");
        const long long from = w.data["id"].get<long long>();
        for (int k = 0; k < 2; ++k) {
            Ctx* cp = &c;
            Win* wp = &w;
            opts.push_back({c.L(k == 0 ? "ui2d.talk.ask.yes" : "ui2d.talk.ask.no"), k == 0 ? head : "", pal::dim, [cp, wp, k, from]() {
                                cp->cmdToast({{"op", "cmd"}, {"type", "answer_ask"}, {"args", {{"id", cp->meId()}, {"accept", k == 0}, {"from", from}}}});
                                loadTalk(*cp, *wp);
                            }});
        }
        // LR-286: the answers the player's person found (traits, hidden rolls), each with its chance
        for (const auto& a : jarr(pq, "answers")) {
            const std::string vid = jstr(a, "id"), res = jstr(a, "result");
            const std::string tag = res.empty() ? std::to_string((long long)std::lround(jnum(a, "chance") * 100.0)) + "%"
                                                : c.L(res == "ok" ? "ui2d.talk.answer.ok" : "ui2d.talk.answer.fail");
            Ctx* cp = &c;
            Win* wp = &w;
            opts.push_back({jstr(a, "text"), tag, pal::dim, [cp, wp, vid, from, res]() {
                                if (!res.empty()) return;   // one try for each
                                cp->cmdToast({{"op", "cmd"}, {"type", "answer_ask"}, {"args", {{"id", cp->meId()}, {"variant", vid}, {"from", from}}}});
                                loadTalk(*cp, *wp);
                            }});
        }
    }
    // LR-274: orders: hand over a made one; order what they make (the chance shown)
    for (const auto& o : jarr(d, "orders")) {
        if (!jflag(o, "can_deliver")) continue;
        const long long oid = (long long)jnum(o, "id");
        Ctx* cp = &c;
        Win* wp = &w;
        std::string wish; // LR-273: what the client asked of the thing
        for (const auto& x : jarr(o, "wish")) wish += (wish.empty() ? "" : ", ") + (x.is_string() ? x.get<std::string>() : std::string());
        opts.push_back({(jstr(o, "deliver").empty() ? c.L("ui2d.talk.order.deliver") : jstr(o, "deliver")) + ": " + jstr(o, "what") + (wish.empty() ? "" : " (" + wish + ")"), "", pal::dim, [cp, wp, oid]() {
                            cp->cmdToast({{"op", "cmd"}, {"type", "order_deliver"}, {"args", {{"id", cp->meId()}, {"order", oid}}}});
                            loadTalk(*cp, *wp);
                        }});
    }
    for (const auto& o : jarr(d, "orderable")) {
        const std::string item = jstr(o, "item");
        const long long maker = w.data["id"].get<long long>();
        Ctx* cp = &c;
        Win* wp = &w;
        const std::string tag = std::to_string((long long)jnum(o, "price")) + " / " +
                                std::to_string((long long)std::lround(jnum(o, "chance") * 100)) + "%";
        opts.push_back({c.L("ui2d.talk.order.place") + ": " + jstr(o, "name"), tag, pal::dim, [cp, wp, item, maker]() {
                            cp->cmdToast({{"op", "cmd"}, {"type", "order_place"}, {"args", {{"id", cp->meId()}, {"maker", maker}, {"item", item}}}});
                            loadTalk(*cp, *wp);
                        }});
    }
    // LR-286: hire them for the household's work (price / days / chance)
    for (const auto& o : jarr(d, "hireable")) {
        const std::string task = jstr(o, "task");
        const long long maker = w.data["id"].get<long long>(), price = (long long)jnum(o, "price"), days = (long long)jnum(o, "days");
        Ctx* cp = &c;
        Win* wp = &w;
        const std::string tag = std::to_string(price) + " / " + std::to_string(days) + " / " +
                                std::to_string((long long)std::lround(jnum(o, "chance") * 100)) + "%";
        opts.push_back({c.L("ui2d.talk.hire.place") + ": " + jstr(o, "name"), tag, pal::dim, [cp, wp, task, maker, price, days]() {
                            cp->cmdToast({{"op", "cmd"}, {"type", "order_place"},
                                          {"args", {{"id", cp->meId()}, {"maker", maker}, {"kind", "work"}, {"task", task}, {"price", price}, {"days", days}}}});
                            loadTalk(*cp, *wp);
                        }});
    }
    // LR-319: ask to learn, take a pupil, take into the house (the chance they agree)
    for (const auto& o : jarr(d, "bonds")) {
        const Json cmdArgs = o.contains("args") ? o["args"] : Json::object();
        const std::string type = jstr(o, "cmd");
        Ctx* cp = &c;
        Win* wp = &w;
        const std::string tag = std::to_string((long long)std::lround(jnum(o, "chance") * 100)) + "%";
        opts.push_back({jstr(o, "text"), tag, pal::dim, [cp, wp, type, cmdArgs]() {
                            cp->cmdToast({{"op", "cmd"}, {"type", type}, {"args", cmdArgs}});
                            loadTalk(*cp, *wp);
                        }});
    }
    // LR-323: ask them for a loan (the sum and what is given back in the text; the chance)
    for (const auto& o : jarr(d, "loanable")) {
        const long long maker = w.data["id"].get<long long>(), amount = (long long)jnum(o, "amount");
        Ctx* cp = &c;
        Win* wp = &w;
        const std::string tag = std::to_string((long long)jnum(o, "days")) + " / " +
                                std::to_string((long long)std::lround(jnum(o, "chance") * 100)) + "%";
        opts.push_back({jstr(o, "text"), tag, pal::dim, [cp, wp, maker, amount]() {
                            cp->cmdToast({{"op", "cmd"}, {"type", "order_place"},
                                          {"args", {{"id", cp->meId()}, {"maker", maker}, {"kind", "loan"}, {"price", amount}}}});
                            loadTalk(*cp, *wp);
                        }});
    }
    // LR-323: ask them to teach a skill (a teach contract: price / chance)
    for (const auto& o : jarr(d, "teachable")) {
        const std::string skill = jstr(o, "skill");
        const long long maker = w.data["id"].get<long long>(), price = (long long)jnum(o, "price");
        Ctx* cp = &c;
        Win* wp = &w;
        const std::string tag = std::to_string(price) + " / " + std::to_string((long long)std::lround(jnum(o, "chance") * 100)) + "%";
        opts.push_back({c.L("ui2d.talk.teach.place") + ": " + jstr(o, "name"), tag, pal::dim, [cp, wp, skill, maker, price]() {
                            cp->cmdToast({{"op", "cmd"}, {"type", "order_place"},
                                          {"args", {{"id", cp->meId()}, {"maker", maker}, {"kind", "teach"}, {"skill", skill}, {"price", price}}}});
                            loadTalk(*cp, *wp);
                        }});
    }
    std::map<long long, std::function<void()>> topicGo; // LR-260: an underlined word asks the same as the menu entry
    for (const auto& t : jarr(d, "topics")) {
        const std::string label = jstr(t, "verb") + " " + jstr(t, "label");
        const long long idx = (long long)jnum(t, "i");
        const std::string lab = jstr(t, "label");
        Ctx* cp = &c;
        Win* wp = &w;
        const bool toAll = group && jflag(w.data, "all");
        std::function<void()> go = [cp, wp, idx, lab, talkId, toAll]() {
            const Json res = cp->cmd({{"op", "say_topic"}, {"target", talkId}, {"index", idx}, {"all", toAll}});
            const std::string rr = jstr(res, "result");
            cp->toast(rr == "ok" || rr.empty() ? cp->L("ui2d.talk.said", {{"what", lab}}) : (jstr(res, "text").empty() ? rr : jstr(res, "text")));
            loadTalk(*cp, *wp);
        };
        topicGo[idx] = go;
        opts.push_back({label, jflag(t, "rumor") ? "[" + c.L("ui2d.talk.rumor") + "]" : "", pal::warn, go});
    }
    if (jflag(d, "trade") && !(group && jflag(w.data, "all"))) {
        Ctx* cp = &c;
        Screens* sp = &s;
        opts.push_back({c.L("ui2d.talk.trade"), "", pal::dim, [cp, sp, talkId]() { openTalk(*cp, *sp, talkId, true); }});
    }
    if (group) {   // LR-266: let them talk on, call one in, step aside with this one, leave the talk
        Ctx* cp = &c;
        Win* wp = &w;
        auto circleCmd = [cp, wp](const std::string& type, Json args) {
            args["id"] = cp->meId();
            const Json res = cp->cmd({{"op", "cmd"}, {"type", type}, {"args", args}});
            wp->data["at"] = 0;
            return res;
        };
        opts.push_back({c.L("ui2d.talk.circle.listen"), c.L("ui2d.talk.circle.listen_tag"), pal::dim,
                        [circleCmd]() { circleCmd("circle_listen", Json::object()); }});
        const Json& near = jarr(d["circle"], "near");
        if (!near.empty()) {
            const Json n = near[0];
            opts.push_back({c.L("ui2d.talk.circle.invite", {{"who", jstr(n, "name")}}),
                            c.L("ui2d.talk.circle.invite_tag", {{"p", std::to_string(int(std::lround(jnum(n, "chance") * 100)))}}), pal::acc,
                            [circleCmd, cp, n]() {
                                const Json res = circleCmd("circle_invite", {{"who", jid(n, "id")}});
                                if (jstr(res, "result") == "refused") cp->toast(cp->L("ui2d.talk.circle.refused", {{"who", jstr(n, "name")}}));
                            }});
        }
        if (!jflag(w.data, "all"))
            opts.push_back({c.L("ui2d.talk.circle.aside", {{"who", jstr(them, "name_ins")}}), c.L("ui2d.talk.circle.aside_tag"), pal::dim,
                            [circleCmd, talkId]() { circleCmd("circle_aside", {{"with", talkId}}); }});
        opts.push_back({c.L("ui2d.talk.circle.leave"), "", pal::dim, [wp]() { wp->closing = true; }});
    } else {
        Win* wp = &w;
        opts.push_back({"[" + c.L("ui2d.talk.leave") + "]", "", pal::dim, [wp]() { wp->closing = true; }});
    }
    // the talk and the answers in one scroll
    const ui::Rect sr{in4.x, y, in4.w, footY - y};
    const std::uint64_t lid = ui::widgetId("talk.log");
    const ui::Rect li = g.beginScroll(lid, sr.inset(30 * U, 20 * U, 30 * U, 16 * U));
    const bool overScroll = sr.contains(in.mouseX, in.mouseY);
    float ly = li.y;
    const Json& lines = jarr(d, "lines");
    struct Line {
        int who;   // 0 them, 1 me, 2 aside
        std::string text;
        std::string label;                                 // LR-266: "WHO → TO WHOM" in a circle
        std::vector<std::pair<std::string, bool>> reacts;  // how the others took it (true: agree)
        std::vector<std::pair<std::string, long long>> marks; // LR-260: noticed words and the topic they ask
    };
    std::vector<Line> all;
    for (const auto& l : lines) {
        if (jflag(l, "sys")) {
            all.push_back({2, jstr(l, "text"), "", {}});
            continue;
        }
        Line ln{jid(l, "who") == jid(me, "id") ? 1 : 0, jstr(l, "text"), "", {}};
        for (const auto& m : jarr(l, "marks"))
            if (jflag(m, "noticed") && jnum(m, "ask") >= 0 && !jstr(m, "word").empty())
                ln.marks.push_back({jstr(m, "word"), (long long)jnum(m, "ask")});
        if (group) {
            ln.label = jstr(l, "who_name") + " → " + jstr(l, "to_name");
            for (const auto& r : jarr(l, "reacts")) ln.reacts.push_back({jstr(r, "text"), jstr(r, "kind") == "agree"});
        }
        all.push_back(std::move(ln));
    }
    if (!jstr(d, "aside").empty()) all.push_back({2, themName + " " + c.L("ui2d.talk.aside") + ": " + jstr(d, "aside")});
    if (all.empty()) all.push_back({2, c.L("ui2d.talk.log_empty")});
    int lastThem = -1;
    for (int i = 0; i < int(all.size()); ++i)
        if (all[std::size_t(i)].who == 0) lastThem = i;
    for (int i = 0; i < int(all.size()); ++i) {
        const Line& l = all[std::size_t(i)];
        const bool cur = i == lastThem && lastThem >= int(all.size()) - 2;
        const float a = cur ? 1.0f : i >= int(all.size()) - 3 ? 0.85f : 0.55f;
        const float px = (l.who == 2 ? 14 : cur ? 22 : 18) * U;
        const float pad = l.who == 1 ? 60 * U : 0;
        const ui::Colour col = (l.who == 2 ? pal::acc : l.who == 1 ? pal::acc2 : pal::text).withAlpha(a);
        if (l.who != 2) {
            const std::string who = !l.label.empty() ? l.label : l.who == 1 ? meName : themName;
            c.text(li.x + pad, ly, c.fit(who, li.w - pad, 11 * U), (l.who == 1 ? pal::acc2 : pal::dim).withAlpha(a), 11 * U);
            ly += c.textH(11 * U) + 2 * U;
        }
        const std::string body = l.who == 1 ? "— " + l.text : l.text;
        for (const auto& r : c.wrap(body, li.w - pad, px)) {
            if (l.who == 2) c.textC(li.x + li.w / 2, ly, r, col, px);
            else c.text(li.x + pad, ly, r, col, px);
            for (const auto& [word, ask] : l.marks) { // LR-260: underlined, a click asks about it
                const auto at = r.find(word);
                const auto go = topicGo.find(ask);
                if (at == std::string::npos || go == topicGo.end()) continue;
                const float mx = li.x + pad + c.textW(r.substr(0, at), px), mw = c.textW(word, px);
                const float uy = ly + c.textH(px) * 1.02f;
                const ui::Rect hit{mx, ly, mw, c.textH(px) * 1.2f};
                const bool ov = overScroll && hit.contains(in.mouseX, in.mouseY) && !w.data.contains("wheel");
                c.fill(mx, uy, mw, (ov ? 2.5f : 1.5f) * U, (ov ? pal::acc : pal::warn).withAlpha(a));
                if (ov && in.pressed) {
                    in.pressed = false;
                    go->second();
                }
            }
            ly += c.textH(px) * 1.25f;
        }
        if (!l.reacts.empty()) {   // LR-266: the others' nods and frowns, a row of marks
            float rx = li.x + pad;
            const float rh = c.textH(13 * U) + 4 * U;
            ly += 3 * U;
            for (const auto& [txt, agree] : l.reacts) {
                const float rw = std::min(c.textW(txt, 13 * U) + 16 * U, li.right() - rx);
                if (rw < 40 * U) break;
                c.fill(rx, ly, rw, rh, ui::Colour(0, 0, 0, 0.3f * a));
                c.fill(rx, ly, 3 * U, rh, (agree ? pal::good : pal::bad).withAlpha(a));
                c.text(rx + 10 * U, ly + 2 * U, c.fit(txt, rw - 14 * U, 13 * U), pal::text.withAlpha(0.8f * a), 13 * U);
                rx += rw + 8 * U;
            }
            ly += rh;
        }
        ly += (group ? 11 : 14) * U;
    }
    // the answers, numbered
    ly += 6 * U - 14 * U;
    c.fill(li.x, ly, li.w, 2 * U, pal::fd);
    ly += 2 * U + 12 * U;
    const ui::Colour hoverBg(1, 1, 1, 0.07f);
    int pick = -1;
    if (w.data.contains("key") && !w.data.contains("wheel")) {
        pick = int(jnum(w.data, "key")) - 1;
        w.data.erase("key");
    }
    for (int i = 0; i < int(opts.size()); ++i) {
        const TalkOpt& o = opts[std::size_t(i)];
        const float numW = 28 * U, tx = li.x + 8 * U + numW + 10 * U, tw = li.right() - 8 * U - tx;
        const float lh = c.textH(19 * U) * 1.2f;
        auto rows = c.wrap(o.text, tw, 19 * U);
        if (rows.empty()) rows.push_back("");
        bool tagOwnRow = false;
        if (!o.tag.empty() && c.textW(rows.back(), 19 * U) + 6 * U + c.textW(o.tag, 14 * U) > tw) tagOwnRow = true;
        const float h = 12 * U + lh * float(rows.size() + (tagOwnRow ? 1 : 0));
        const ui::Rect r{li.x, ly, li.w, h};
        c.layoutHit(r);
        const bool ov = overScroll && r.contains(in.mouseX, in.mouseY) && !w.data.contains("wheel");
        if (ov) c.fill(r.x, r.y, r.w, r.h, hoverBg);
        const std::string num = i < 9 ? std::to_string(i + 1) + "." : "";
        c.text(li.x + 8 * U, ly + 6 * U + (lh - c.textH(15 * U)) / 2, num, pal::acc, 15 * U);
        float ry = ly + 6 * U;
        for (const auto& row : rows) {
            c.text(tx, ry, row, ov ? pal::acc : pal::text, 19 * U);
            ry += lh;
        }
        if (!o.tag.empty()) {
            const float tgx = tagOwnRow ? tx : tx + c.textW(rows.back(), 19 * U) + 6 * U;
            const float tgy = tagOwnRow ? ry : ry - lh;
            c.text(tgx, tgy + (lh - c.textH(14 * U)) / 2, c.fit(o.tag, tx + tw - tgx, 14 * U), o.tagCol, 14 * U);
        }
        if ((ov && in.pressed) || pick == i) {
            in.pressed = false;
            o.go();
        }
        ly += h + 2 * U;
    }
    g.endScroll(ly);
    if (jflag(w.data, "scrollDown")) {
        g.scrollTo(lid, 1e9f);
        w.data["scrollDown"] = false;
    }
    // the tab on the panel's edge: own word (the wheel)
    {
        const WheelGeo wg = wheelGeo(c, 6);
        const ui::Rect tab{P.x - 63 * U, std::round(wg.cy - 43 * U), 60 * U, 64 * U};
        const bool open = w.data.contains("wheel");
        const bool ov = tab.contains(in.mouseX, in.mouseY);
        c.layoutHit(tab);
        c.fill(tab.x - 3 * U, tab.y - 3 * U, tab.w + 3 * U, tab.h + 6 * U, pal::fl);
        c.fill(tab.x, tab.y, tab.w + 3 * U, tab.h, pal::fd);
        c.fill(tab.x + 4 * U, tab.y + 4 * U, tab.w - 4 * U + 3 * U, tab.h - 8 * U, open ? pal::acc : ov ? pal::panel2 : pal::panel);
        const float is = std::round(32 * U);
        c.glyph("talk", std::round(tab.x + 4 * U + (tab.w - 4 * U - is) / 2), std::round(tab.y + (tab.h - is) / 2), is, open ? pal::onAcc : pal::text,
                open ? pal::fd : pal::acc);
        if (ov && in.pressed && !open) {   // open, the hub lies over it
            in.pressed = false;
            wheelOpen(w);
        }
        g.claim(tab);
    }
    if (w.data.contains("wheelKey")) {   // Space
        w.data.erase("wheelKey");
        if (w.data.contains("wheel")) w.data.erase("wheel");
        else wheelOpen(w);
    }
    renderWheel(c, s, w, d);
    (void)screen;
}

// --- the trade window ---------------------------------------------------------------------
void loadTrade(Ctx& c, Win& w) {
    const Json d = c.post("/api/trade", {{"target", w.data["id"]}, {"give", w.data["give"]}, {"take", w.data["take"]}});
    w.data["at"] = now();
    if (!d.is_object()) return;
    // what left the packs leaves the draft
    if (jflag(d, "ok"))
        for (const auto& [side, list] : {std::pair<const char*, const char*>{"give", "mine"}, {"take", "theirs"}}) {
            Json keep = Json::object();
            for (const auto& [item, n] : w.data[side].items()) {
                double have = 0;
                for (const auto& g : jarr(d, list))
                    if (jstr(g, "item") == item) have = jnum(g, "n");
                const int k = std::min(n.get<int>(), int(have));
                if (k > 0) keep[item] = k;
            }
            w.data[side] = keep;
        }
    w.data["d"] = d;
}

const Json* goodOf(const Json& d, const std::string& side, const std::string& item) {
    for (const auto& g : jarr(d, side == "give" ? "mine" : "theirs"))
        if (jstr(g, "item") == item) return &g;
    return nullptr;
}

void addTo(Ctx& c, Win& w, const std::string& side, const std::string& item, int k) {
    const Json& d = w.data["d"];
    const Json* g = goodOf(d, side, item);
    if (!g) return;
    const int was = w.data[side].contains(item) ? w.data[side][item].get<int>() : 0;
    const int n = std::clamp(was + k, 0, int(jnum(*g, "n")));
    if (n) w.data[side][item] = n;
    else w.data[side].erase(item);
    loadTrade(c, w);
}

double sumOf(const Json& d, const Json& draft, const std::string& side) {
    double s = 0;
    for (const auto& [item, n] : draft.items())
        if (const Json* g = goodOf(d, side, item)) s += jnum(*g, "worth") * n.get<int>();
    return s;
}

void renderTrade(Ctx& c, Win& w, const ui::Rect& body) {
    const float U = c.u();
    ui::Ui& g = c.gui();
    ui::Input& in = c.input();
    const Json d = w.data.value("d", Json());
    {
        std::string who;
        if (jflag(d, "ok")) who = jstr(d["them"], "name_ins");
        else if (const Json* p = c.person(w.data["id"].get<long long>())) who = jstr(*p, "name");
        w.title = c.L("ui2d.trade.title", {{"who", who}});
    }
    if (!d.is_object()) {
        c.parchLines(body.x, body.y, body.w, {c.L("ui2d.loading")}, 14 * U);
        return;
    }
    if (!jflag(d, "ok")) {
        c.parchLines(body.x, body.y, body.w, {c.L("ui2d.trade.no_trade")}, 14 * U);
        return;
    }
    const Json me = d.value("me", Json::object()), them = d.value("them", Json::object());
    Json& give = w.data["give"];
    Json& take = w.data["take"];
    const float packW = std::round(body.w * 0.28f), gap = 10 * U;
    const float slotS = 64 * U;
    std::string hoverPrice;
    auto pack = [&](const ui::Rect& r, const std::string& side, const Json& list, const Json& draft, long long who, const std::string& title, bool right) {
        c.fill(r.x, r.y, r.w, r.h, pal::leather);
        c.frame(r.x, r.y, r.w, r.h, pal::bronze, U);
        const float pt = 48 * U;
        if (right) {
            c.face(who, "", r.right() - pt - 6 * U, r.y + 6 * U, pt);
            c.text(r.x + 8 * U, r.y + 18 * U, c.fit(title, r.w - pt - 24 * U, 15 * U), pal::gold, 15 * U, true);
        } else {
            c.face(who, "", r.x + 6 * U, r.y + 6 * U, pt);
            c.text(r.x + pt + 14 * U, r.y + 18 * U, c.fit(title, r.w - pt - 24 * U, 15 * U), pal::gold, 15 * U, true);
        }
        float y = r.y + pt + 14 * U;
        if (right && !jstr(d, "role").empty()) {
            c.text(r.x + 8 * U, y, c.fit(jstr(d, "role"), r.w - 16 * U, 12 * U), pal::dim, 12 * U);
            y += 18 * U;
        }
        const float footH = right ? 70 * U : 26 * U;
        const ui::Rect gi = g.beginScroll(ui::widgetId(right ? "trade.theirs" : "trade.mine"), {r.x + 6 * U, y, r.w - 12 * U, r.bottom() - y - footH});
        const int cols = std::max(1, int((gi.w + 4 * U) / (slotS + 4 * U)));
        int k = 0;
        for (const auto& gd : list) {
            const std::string item = jstr(gd, "item");
            const int inDraft = draft.contains(item) ? draft[item].get<int>() : 0;
            const int left = int(jnum(gd, "n")) - inDraft;
            const ui::Rect sr{gi.x + (k % cols) * (slotS + 4 * U), gi.y + (k / cols) * (slotS + 4 * U), slotS, slotS};
            bool over = false;
            const int hit = slot(c, sr, gd, left, left <= 0, 0, &over);
            if (over) {
                hoverPrice = jstr(gd, "name") + ": " + c.L("ui2d.trade.price", {{"who", jstr(them, "name")}, {"v", [&] {
                                                                                     char b[16];
                                                                                     std::snprintf(b, sizeof b, "%.1f", jnum(gd, "worth"));
                                                                                     return std::string(b);
                                                                                 }()}});
                if (jnum(gd, "taste") != 0) hoverPrice += " · " + c.L(jnum(gd, "taste") > 0 ? "ui2d.trade.likes_mark" : "ui2d.trade.dislikes_mark");
            }
            if (hit != 0) addTo(c, w, side, item, hit * (in.shift ? 5 : 1));
            ++k;
        }
        g.endScroll(gi.y + ((k + cols - 1) / cols) * (slotS + 4 * U));
        float fy = r.bottom() - footH + 4 * U;
        const std::string coin = right ? c.L("ui2d.trade.their_coin", {{"n", jstr(d, "their_coin")}}) : c.L("ui2d.trade.coin", {{"n", jstr(d, "coin")}});
        c.text(r.x + 8 * U, fy, c.fit(coin, r.w - 16 * U, 12 * U), pal::dim, 12 * U);
        if (right) {
            auto joined = [](const Json& a) {
                std::string s;
                for (const auto& x : a)
                    if (x.is_string()) s += (s.empty() ? "" : ", ") + x.get<std::string>();
                return s;
            };
            if (!jarr(d, "likes").empty()) c.text(r.x + 8 * U, fy + 20 * U, c.fit(c.L("ui2d.trade.likes", {{"list", joined(jarr(d, "likes"))}}), r.w - 16 * U, 12 * U), pal::good, 12 * U);
            if (!jarr(d, "dislikes").empty()) c.text(r.x + 8 * U, fy + 40 * U, c.fit(c.L("ui2d.trade.dislikes", {{"list", joined(jarr(d, "dislikes"))}}), r.w - 16 * U, 12 * U), pal::bad, 12 * U);
        }
    };
    pack({body.x, body.y, packW, body.h}, "give", jarr(d, "mine"), give, jid(me, "id"), c.L("ui2d.trade.mine"), false);
    pack({body.right() - packW, body.y, packW, body.h}, "take", jarr(d, "theirs"), take, jid(them, "id"), c.L("ui2d.trade.theirs", {{"who", jstr(them, "name_gen")}}), true);
    // the deal in the middle
    const ui::Rect m{body.x + packW + gap, body.y, body.w - 2 * (packW + gap), body.h};
    float y = m.y;
    const float bw2 = (m.w - gap) / 2;
    for (int side = 0; side < 2; ++side) {
        const std::string sd = side == 0 ? "give" : "take";
        Json& draft = side == 0 ? give : take;
        const ui::Rect br{m.x + side * (bw2 + gap), y + 22 * U, bw2, slotS * 2 + 14 * U};
        c.text(br.x, y, c.L(side == 0 ? "ui2d.trade.give" : "ui2d.trade.take"), pal::gold, 15 * U, true);
        c.fill(br.x, br.y, br.w, br.h, pal::leatherD);
        c.frame(br.x, br.y, br.w, br.h, pal::bronze, U);
        if (draft.empty()) c.textC(br.x + br.w / 2, br.y + br.h / 2 - 8 * U, c.L("ui2d.trade.empty"), pal::dim, 13 * U);
        const int cols = std::max(1, int((br.w - 8 * U) / (slotS + 4 * U)));
        int k = 0;
        std::vector<std::pair<std::string, int>> items;
        for (const auto& [item, n] : draft.items()) items.push_back({item, n.get<int>()});
        for (const auto& [item, n] : items) {
            const Json* gd = goodOf(d, sd, item);
            if (!gd) continue;
            const ui::Rect sr{br.x + 4 * U + (k % cols) * (slotS + 4 * U), br.y + 4 * U + (k / cols) * (slotS + 4 * U), slotS, slotS};
            if (sr.bottom() > br.bottom()) break;
            const int hit = slot(c, sr, *gd, n, false, 0);
            if (hit != 0) addTo(c, w, sd, item, -(in.shift ? 5 : 1));
            ++k;
        }
    }
    y += 22 * U + slotS * 2 + 24 * U;
    // the scales: a beam on a post, tilted toward the heavier side
    const double given = sumOf(d, give, "give"), got = sumOf(d, take, "take");
    const double keep = jnum(d, "keep", 1) > 0 ? jnum(d, "keep", 1) : 1;
    const bool verdict = !jstr(d, "verdict").empty();
    const double bal = verdict ? jnum(d, "gain") - jnum(d, "loss") * keep : given - got;
    const bool any = !give.empty() || !take.empty();
    {
        const double tilt = any ? (bal >= 0 ? -1 : 1) * std::min(1.0, std::abs(bal) / std::max(1.0, given + got) * 2) : 0;
        const float cx = m.x + m.w / 2, top = y + 6 * U, len = std::min(m.w * 0.8f, 260 * U);
        const double a = tilt * 8 * 3.14159265 / 180;
        c.fill(cx - 3 * U, top, 6 * U, 70 * U, pal::bronze);
        c.fill(cx - 24 * U, top + 70 * U, 48 * U, 6 * U, pal::bronze);
        for (float t = -len / 2; t <= len / 2; t += U) {
            const float px = cx + t * float(std::cos(a)), py = top + 4 * U + t * float(std::sin(a));
            c.fill(px, py, std::max(1.0f, U), 4 * U, pal::bronzeL);
        }
        for (int s2 = -1; s2 <= 1; s2 += 2) {
            const float t = s2 * len / 2;
            const float px = cx + t * float(std::cos(a)), py = top + 4 * U + t * float(std::sin(a));
            c.fill(px, py, std::max(1.0f, U), 22 * U, pal::bronze);
            c.fill(px - 22 * U, py + 22 * U, 44 * U, 4 * U, pal::bronze);
        }
        y += 90 * U;
    }
    std::string balText;
    char vb[32];
    std::snprintf(vb, sizeof vb, "%.1f", std::abs(bal));
    if (!any) balText = c.L("ui2d.trade.weigh");
    else if (std::abs(bal) < 0.5) balText = c.L("ui2d.trade.balance_even");
    else balText = c.L(bal > 0 ? "ui2d.trade.balance_theirs" : "ui2d.trade.balance_yours", {{"v", vb}});
    c.textC(m.x + m.w / 2, y, balText, pal::text, 15 * U, true);
    y += 26 * U;
    if (verdict) {
        const std::string v = jstr(d, "verdict");
        const double how = v == "accept" ? std::min(1.0, 0.6 + (jnum(d, "ratio") - 1) * 0.4) : v == "counter" ? 0.4 : 0.12;
        c.text(m.x, y, c.L("ui2d.trade.how"), pal::text, 13 * U);
        c.gauge({m.x + 100 * U, y + 3 * U, m.w - 260 * U, 10 * U}, how, pal::tone(how));
        c.text(m.right() - 150 * U, y, c.fit(c.L("ui2d.trade.verdict." + v), 150 * U, 13 * U), pal::gold, 13 * U);
        y += 22 * U;
        for (const auto& line : {jstr(d, "reason"), d.contains("their_counter") && d["their_counter"].is_object()
                                                         ? c.L("ui2d.trade.would_counter", {{"text", jstr(d["their_counter"], "text")}})
                                                         : std::string()}) {
            if (line.empty()) continue;
            for (const auto& r : c.wrap(line, m.w, 12 * U)) {
                c.text(m.x, y, r, pal::dim, 12 * U);
                y += 17 * U;
            }
        }
    }
    const bool counter = d.contains("counter") && d["counter"].is_object();
    if (counter) y += c.parchLines(m.x, y, m.w, {c.L("ui2d.trade.counter", {{"text", jstr(d["counter"], "text")}})}, 13 * U) + 6 * U;
    // buttons
    {
        const float bw = (m.w - 4 * 6 * U) / 5, bh = 32 * U, by = std::max(y + 4 * U, m.bottom() - 150 * U);
        const std::string mode = jstr(d, "mode");
        auto send = [&](const std::string& type, const Json& args, const std::string& ok) {
            Json a = args;
            a["id"] = c.meId();
            a["target"] = w.data["id"];
            const Json r = c.cmd({{"op", "cmd"}, {"type", type}, {"args", a}});
            const std::string rr = jstr(r, "result");
            if (rr.empty() || rr == "ok") {
                c.toast(ok);
                w.data["give"] = Json::object();
                w.data["take"] = Json::object();
            } else c.toast(jstr(r, "text").empty() ? rr : jstr(r, "text"));
            w.data["at"] = now() - 2100;
        };
        int k = 0;
        auto btn = [&](const char* key, bool on) {
            const bool hit = g.button(ui::widgetId("trade.btn", k), {m.x + k * (bw + 6 * U), by, bw, bh}, c.fit(c.L(key), bw - 8 * U, 13 * U), on);
            ++k;
            return hit;
        };
        if (btn("ui2d.trade.offer", any))
            send("trade", {{"mode", mode}, {"give", give}, {"take", take}}, c.L("ui2d.trade.sent", {{"mode", jstr(d, "mode_name").empty() ? mode : jstr(d, "mode_name")}}));
        if (btn("ui2d.trade.bargain", counter)) send("trade_accept", Json::object(), c.L("ui2d.trade.bargain"));
        if (btn("ui2d.trade.gift", !give.empty()))
            send("trade", {{"mode", "gift"}, {"give", give}, {"take", Json::object()}}, c.L("ui2d.trade.sent", {{"mode", c.L("ui2d.trade.gift")}}));
        if (btn("ui2d.trade.clear", true)) {
            w.data["give"] = Json::object();
            w.data["take"] = Json::object();
            loadTrade(c, w);
        }
        if (btn("ui2d.trade.cancel", true)) w.closing = true;
        y = by + bh + 8 * U;
    }
    const std::string info = hoverPrice.empty() ? c.L("ui2d.trade.hint") : hoverPrice;
    for (const auto& r : c.wrap(info, m.w, 12 * U)) {
        if (y > m.bottom() - 60 * U) break;
        c.text(m.x, y, r, hoverPrice.empty() ? pal::dim : pal::gold, 12 * U);
        y += 17 * U;
    }
    if (!jarr(d, "last").empty()) {
        std::vector<std::string> ls{c.L("ui2d.trade.last") + ":"};
        for (const auto& l : jarr(d, "last"))
            if (l.is_string()) ls.push_back(l.get<std::string>());
        if (y < m.bottom() - 40 * U) c.parchLines(m.x, y + 4 * U, m.w, ls, 12 * U);
    }
}

} // namespace

void openTalk(Ctx& c, Screens& s, long long target, bool trade) {
    if (target < 0) target = c.selected();
    if (!canTalk(c, target)) return;
    auto w = std::make_unique<Win>();
    w->width = 0.84f;
    w->height = 0.86f;
    w->autoFit = true;   // LR-143
    if (!trade) {
        w->id = "talk";
        // LR-247 (design "Game v2", 07.12): a panel down the right edge over the undarkened map,
        // the wheel opening left of it: the window draws it all itself
        w->bare = true;
        w->dim = false;
        w->data = {{"id", target}, {"tone", ""}};
        // LR-266: talking to one is standing in their talk (a circle of two, or theirs with others)
        c.cmd({{"op", "cmd"}, {"type", "circle_join"}, {"args", {{"id", c.meId()}, {"with", target}}}});
        loadTalk(c, *w);
        talkTitle(c, *w);
        w->render = [&s](Ctx& c, Win& w, const ui::Rect& body) { renderTalk(c, s, w, body); };
        w->onPoll = [](Ctx& c, Win& w) {
            if (now() - jnum(w.data, "at") > 1200) loadTalk(c, w);
        };
        // digits answer (or pick on the wheel), Space opens the wheel, Esc steps back on it
        w->onKey = [](Ctx&, Win& w, SDL_Scancode sc) {
            if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9) {
                w.data["key"] = int(sc - SDL_SCANCODE_1) + 1;
                return true;
            }
            if (sc == SDL_SCANCODE_SPACE) {
                w.data["wheelKey"] = true;
                return true;
            }
            // LR-316: Enter: the player's own words (with the language model on)
            if ((sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER) && w.data.contains("d") && w.data["d"].is_object() &&
                w.data["d"].contains("llm") && !w.data.contains("wheel")) {
                w.data["freeOpen"] = true;
                return true;
            }
            if (sc == SDL_SCANCODE_TAB) {   // LR-266: the next one in the circle to speak to
                w.data["tabKey"] = true;
                return true;
            }
            if (sc == SDL_SCANCODE_ESCAPE && w.data.contains("wheel")) {
                wheelBack(w);
                return true;
            }
            return false;
        };
        // LR-157: the window closed on a talk the player leads ends it (goodbyes), and an ask
        // left unanswered is a no
        w->onClose = [](Ctx& c, Win& w) {
            const Json& d = w.data.value("d", Json::object());
            // LR-266: the window closed is leaving the talk circle (a goodbye aloud)
            c.cmd({{"op", "cmd"}, {"type", "circle_leave"}, {"args", {{"id", c.meId()}}}});
            if (jflag(d, "led")) c.cmd({{"op", "cmd"}, {"type", "end_talk"}, {"args", {{"id", c.meId()}}}});
            else if (d.contains("ask") && d["ask"].is_object())
                c.cmd({{"op", "cmd"}, {"type", "answer_social"}, {"args", {{"id", c.meId()}, {"accept", false}}}});
        };
    } else {
        w->id = "trade";
        w->data = {{"id", target}, {"give", Json::object()}, {"take", Json::object()}};
        loadTrade(c, *w);
        w->render = [](Ctx& c, Win& w, const ui::Rect& body) { renderTrade(c, w, body); };
        w->onPoll = [](Ctx& c, Win& w) {
            if (now() - jnum(w.data, "at") > 2500) loadTrade(c, w);
        };
    }
    s.push(std::move(w));
}

} // namespace game2d

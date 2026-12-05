// The workshop (K) in the 2D window (port of web/craft.js): the crafting UI the
// user chose (gdd/ui/CRAFT_UI_VARIANTS.md: C + B with A, D as the helper).
//   C: the stations round the person, the heat cells (the wheel works the bellows)
//   B: the processes as a ring round the work piece, dim ones with the reason;
//      target shapes and ways as chips; the wheel over the piece sets the length
//   A: the bag's materials and made things go onto the piece's slots by a click
//      (a click on a token on the piece takes it off)
//   D: the helper - a wish, the designs that answer it, their chain, the step that
//      can start now laid on the bench.
// LR-190 (LR-177 stage 3): the bench after the design Workshop.dc.html - free craft, no recipes in
// the window: the stations near as tabs (and "by hand"), what is at hand, the piece with its heat
// and forecast bars, the acts of the tab, the shapes and ways, what comes out, what was done, the
// strength. The recipe book and the helper by wish are no longer shown (the sim keeps them).
// One main button: "Make" held (E or the mouse). Reads POST /api/workshop
// {draft, wish, texts}; acts with craft_attempt / craft_fast / craft_inspect / craft_repair, alchemy_drink / alchemy_use_rune.
#include <algorithm>
#include <cmath>

#include "engine/ui/font.hpp"
#include "native/ctx2d.hpp"

namespace game2d {

namespace {

double now() { return double(SDL_GetTicks()); }
int pct(double v) { return int(std::lround(std::clamp(v, 0.0, 1.0) * 100)); }
constexpr double kHoldMs = 700;

std::string firstLetters(const std::string& s, int n) {
    std::size_t at = 0;
    for (int i = 0; i < n && at < s.size(); ++i) ui::nextCodepoint(s, at);
    return s.substr(0, at);
}

struct Craft {
    Ctx& c;
    Win& w;
    std::string hover;   // AL-109: the name of the icon under the mouse, drawn last as a tooltip

    // AL-109: an action as a pixel icon (craft2d.json action_icons / process_icons), its name in
    // the tooltip; dim and dead when it cannot be done. A letter when there is no icon.
    bool iconButton(std::uint64_t id, const ui::Rect& b, const std::string& sprite, const std::string& tip, bool enabled = true,
                    bool on = false) {
        const float U = c.u();
        ui::Ui& g = c.gui();
        ui::Input& in = c.input();
        const bool click = g.selectable(id, b, on) && enabled;
        c.layoutHit(b);
        const bool over = b.contains(in.mouseX, in.mouseY);
        c.fill(b.x, b.y, b.w, b.h, on ? pal::leather : over && enabled ? pal::walnut : pal::walnutD);
        c.frame(b.x, b.y, b.w, b.h, on ? pal::gold : enabled ? (over ? pal::gold : pal::bronze) : pal::bronze.withAlpha(0.3f), on ? 2 * U : U);
        const float is = std::floor(std::min(b.w, b.h) * 0.8f / 16) * 16 > 0 ? std::floor(std::min(b.w, b.h) * 0.8f / 16) * 16
                                                                              : std::min(b.w, b.h) * 0.8f;
        if (sprite.empty() || !c.spriteAt(sprite, Json(), b.x + (b.w - is) / 2, b.y + (b.h - is) / 2, is, enabled ? 1.0f : 0.35f))
            c.textC(b.x + b.w / 2, b.y + (b.h - c.textH(15 * U)) / 2, firstLetters(tip, 2), enabled ? pal::text : pal::dim, 15 * U);
        if (over) hover = tip;
        return click;
    }
    std::string actionIcon(const std::string& id) const {
        const Json& look = c.craftLook();
        return look.contains("action_icons") ? look["action_icons"].value(id, std::string()) : std::string();
    }
    std::string processIcon(const std::string& id) const {
        const Json& look = c.craftLook();
        return look.contains("process_icons") ? look["process_icons"].value(id, std::string()) : std::string();
    }
    // the tooltip by the mouse, kept inside the window
    void drawTip(const ui::Rect& body) {
        static const bool layoutRun = SDL_getenv("LR_2D_LAYOUT_CHECK") != nullptr;   // LR-205: a tip over the texts is no layout fault
        if (hover.empty() || layoutRun) return;
        const float U = c.u();
        ui::Input& in = c.input();
        const float px = 13 * U, maxW = 360 * U;
        const auto rows = c.wrap(hover, maxW, px);
        float tw = 0;
        for (const auto& r : rows) tw = std::max(tw, c.textW(r, px));
        const float bw = tw + 16 * U, bh = rows.size() * (c.textH(px) + 3 * U) + 10 * U;
        float x = in.mouseX + 18 * U, y = in.mouseY + 20 * U;
        if (x + bw > body.right()) x = in.mouseX - bw - 8 * U;
        if (y + bh > body.bottom()) y = in.mouseY - bh - 8 * U;
        c.fill(x, y, bw, bh, pal::leatherD);
        c.frame(x, y, bw, bh, pal::gold, U);
        float yy = y + 5 * U;
        for (const auto& r : rows) {
            c.text(x + 8 * U, yy, r, pal::text, px);
            yy += c.textH(px) + 3 * U;
        }
    }
    const Json& ws() const { return w.data["ws"]; }
    Json& draft() { return w.data["draft"]; }
    std::string T(const std::string& k, const std::map<std::string, std::string>& a = {}) const {
        const Json& tx = w.data["tx"];
        std::string s = tx.contains(k) && tx[k].is_string() ? tx[k].get<std::string>() : k;
        for (const auto& [n, v] : a) {
            const std::string tag = "{" + n + "}";
            for (std::size_t p = s.find(tag); p != std::string::npos; p = s.find(tag, p + v.size())) s.replace(p, tag.size(), v);
        }
        return s;
    }
    std::string L(const std::string& k, const std::map<std::string, std::string>& a = {}) const { return c.L(k, a); }
    int heat() const { return w.data.value("heat", -1); }
    const Json* proc(const std::string& id) const {
        for (const auto& p : jarr(ws(), "processes"))
            if (jstr(p, "id") == id) return &p;
        return nullptr;
    }
    Json draftOut() {
        Json d = Json::object();
        const Json& dr = draft();
        if (jstr(dr, "process").empty()) return d;
        d["process"] = dr["process"];
        d["slots"] = dr.value("slots", Json::object());
        for (const char* k : {"shape", "mode"})
            if (!jstr(dr, k).empty()) d[k] = dr[k];
        if (jnum(dr, "len") > 0) d["len"] = dr["len"];
        const Json* p = proc(jstr(dr, "process"));
        if ((p && jnum(*p, "heat_min") > 0) || (heat() >= 0 && jnum(ws(), "heat_max") > 0)) d["heat"] = std::max(0, heat());
        return d;
    }
    void load(const Json& extra = Json::object()) {
        Json body = {{"draft", draftOut()}, {"wish", jstr(w.data, "wish")}, {"texts", w.data["tx"].empty()}};
        for (const auto& [k, v] : extra.items()) body[k] = v;
        const Json r = c.post("/api/workshop", body);
        w.data["at"] = now();
        if (!r.is_object()) return;
        if (r.contains("texts") && r["texts"].is_object()) w.data["tx"] = r["texts"];
        w.data["ws"] = r.value("ws", Json());
        const Json& s = ws();
        if (!s.is_object()) return;
        if (!w.data.contains("seq0")) w.data["seq0"] = s.contains("last") && s["last"].is_object() ? jnum(s["last"], "seq") : 0.0;
        const int hm = int(jnum(s, "heat_max"));
        if (heat() < 0 || heat() > hm) w.data["heat"] = hm;
        w.title = jarr(s, "stations").empty() ? L("ui2d.craft.at_none") : [&] {
            std::string list;
            for (const auto& st : jarr(s, "stations")) list += (list.empty() ? "" : " · ") + jstr(st, "name");
            return L("ui2d.craft.at", {{"list", list}});
        }();
    }
    void act(const std::string& type, Json args) {
        args["id"] = jid(ws(), "who");
        const Json r = c.cmd({{"op", "cmd"}, {"type", type}, {"args", args}});
        const std::string res = jstr(r, "result");
        if (!res.empty() && res != "ok" && res.rfind("ok", 0) != 0) c.toast(jstr(r, "text").empty() ? res : jstr(r, "text"));
        load();
    }
    const Json* thing(const std::string& ref) const {
        for (const char* k : {"materials", "made"})
            for (const auto& t : jarr(ws(), k))
                if (jstr(t, "ref") == ref) return &t;
        return nullptr;
    }
    // a thing's picture: its own sprite (craft2d.json forms / items, resources.json items), else a letter of its name
    void thingIcon(const Json& t, float x, float y, float size) {
        const Json& look = c.craftLook();
        const Json& res = c.resources();
        Json r;
        const std::string form = jstr(t, "form"), item = jstr(t, "item");
        if (look.contains("forms") && look["forms"].contains(form)) r = look["forms"][form];
        else if (look.contains("items") && look["items"].contains(item)) r = look["items"][item];
        else if (res.is_object() && res.contains("items") && res["items"].contains(item)) r = res["items"][item];
        else if (res.is_object() && res.contains("items") && res["items"].contains(form)) r = res["items"][form];
        if (r.is_object() && !jstr(r, "sprite").empty() && c.spriteAt(jstr(r, "sprite"), r.value("recolour", Json()), x, y, size)) return;
        std::string name = jstr(t, "name");
        if (name.empty()) name = !item.empty() ? item : (!form.empty() ? form : jstr(t, "shape"));
        c.fill(x, y, size, size, pal::walnutD);
        c.textC(x + size / 2, y + size * 0.12f, firstLetters(name, 1), pal::gold, size * 0.7f);
    }
    void stationIcon(const std::string& id, const std::string& name, float x, float y, float size) {
        const Json& look = c.craftLook();
        if (look.contains("stations") && look["stations"].contains(id) && c.spriteAt(look["stations"][id].get<std::string>(), Json(), x, y, size)) return;
        c.fill(x, y, size, size, pal::walnutD);
        c.textC(x + size / 2, y + size * 0.15f, firstLetters(name, 2), pal::gold, size * 0.5f);
    }
    ui::Colour procColour(const std::string& id) const {
        const Json& look = c.craftLook();
        if (look.contains("processes") && look["processes"].contains(id) && look["processes"][id].is_array() && look["processes"][id].size() >= 2) {
            const std::string l = look["processes"][id][1].get<std::string>();
            (void)l;
        }
        return pal::gold;
    }
    // a ref onto the piece: into `slot`, or the first free slot of the process (the first, when none)
    void putRef(const std::string& ref, const std::string& slot = "") {
        Json& dr = draft();
        if (jstr(dr, "process").empty()) {
            const Json* t = thing(ref);
            const Json* pick = nullptr;
            for (const auto& p : jarr(ws(), "processes"))
                if (!pick && jflag(p, "available") && t && p.value("targets", Json::object()).contains(jstr(*t, "shape"))) pick = &p;
            for (const auto& p : jarr(ws(), "processes"))
                if (!pick && jflag(p, "available")) pick = &p;
            if (!pick) return;
            dr = {{"process", jstr(*pick, "id")}, {"slots", Json::object()}};
        }
        const Json* p = proc(jstr(dr, "process"));
        std::vector<std::string> ids;
        if (p)
            for (const auto& s : jarr(*p, "slots")) ids.push_back(jstr(s, "id"));
        if (ids.empty()) ids.push_back("work");
        if (!dr.contains("slots") || !dr["slots"].is_object()) dr["slots"] = Json::object();
        std::string s = slot;
        if (s.empty())
            for (const auto& id : ids)
                if (s.empty() && (!dr["slots"].contains(id) || dr["slots"][id].empty())) s = id;
        if (s.empty()) s = ids[0];
        Json& list = dr["slots"][s];
        if (!list.is_array()) list = Json::array();
        int used = 0;
        for (const auto& [k, v] : dr["slots"].items())
            for (const auto& r : v) used += r == ref ? 1 : 0;
        const Json* t = thing(ref);
        if (ref.rfind("made:", 0) == 0 && std::find(list.begin(), list.end(), Json(ref)) != list.end()) return;
        if (t && jnum(*t, "n") > 0 && used >= int(jnum(*t, "n"))) return;
        list.push_back(ref);
        load();
    }
    void pickProcess(const std::string& id) {
        Json& dr = draft();
        if (jstr(dr, "process") == id) return;
        Json all = Json::array();
        for (const auto& [k, v] : dr.value("slots", Json::object()).items())
            for (const auto& r : v) all.push_back(r);
        dr = {{"process", id}, {"slots", Json::object()}};
        const Json* p = proc(id);
        if (p && !all.empty()) dr["slots"][jarr(*p, "slots").empty() ? "work" : jstr(jarr(*p, "slots")[0], "id")] = all;
        load();
    }
    void attempt() {
        const Json d = draftOut();
        if (jstr(d, "process").empty()) return;
        w.data["draft"] = Json::object();
        act("craft_attempt", d);
    }

    // --- the bench (LR-190, design Workshop.dc.html): no recipes, only material, fire and hands ---
    // the stations near as tabs ("" = by hand), then: what is at hand | the piece and the acts | what comes out
    float B(float n) const { return std::max(1.0f, std::round(n * c.u())); }
    bool overR(const ui::Rect& r) const { c.layoutHit(r); return r.contains(c.input().mouseX, c.input().mouseY); }
    bool clickR(const ui::Rect& r) const { return c.input().pressed && overR(r); }
    void boxed(const ui::Rect& r, const ui::Colour& fillC, const ui::Colour& line, float t) {
        if (fillC.a <= 0) {
            c.frame(r.x, r.y, r.w, r.h, line, t);
            return;
        }
        c.fill(r.x, r.y, r.w, r.h, line);
        c.fill(r.x + t, r.y + t, r.w - 2 * t, r.h - 2 * t, fillC);
    }
    void label(float x, float y, const std::string& s) { c.text(x, y, s, pal::acc, 13 * c.u()); }
    void well(const ui::Rect& r, double v, const ui::Colour& col) {
        const float b = B(2);
        c.fill(r.x, r.y, r.w, r.h, pal::fd);
        c.fill(r.x + b, r.y + b, r.w - 2 * b, r.h - 2 * b, ui::Colour(0, 0, 0, 0.4f));
        c.fill(r.x + b, r.y + b, std::round((r.w - 2 * b) * float(std::clamp(v, 0.0, 1.0))), r.h - 2 * b, col);
    }
    std::string station() const { return w.data.value("station", std::string()); }
    // a process belongs to the tab: by hand (no station), or to the tab's station
    bool inTab(const Json& p) const {
        const Json& st = jarr(p, "stations");
        if (station().empty()) return st.empty();
        for (const auto& s : st)
            if (s == station()) return true;
        return false;
    }

    void tabs(const ui::Rect& head) {
        const float U = c.u();
        std::vector<std::pair<std::string, std::string>> list = {{"", L("ui2d.craft.by_hand")}};
        for (const auto& st : jarr(ws(), "stations")) list.push_back({jstr(st, "id"), jstr(st, "name")});
        list.push_back({"#things", L("ui2d.craft.tab.things")});
        float x = head.right();
        const float th = 44 * U;
        for (auto it = list.rbegin(); it != list.rend(); ++it) {
            const auto& [id, name] = *it;
            const bool on = id == "#things" ? w.tab == "things" : (w.tab != "things" && id == station());
            const float tw = 16 * U + 24 * U + 8 * U + c.textW(name, 18 * U) + 16 * U;
            x -= tw;
            const ui::Rect r{x, head.bottom() - th, tw, th};
            const float b = B(3);
            c.fill(r.x, r.y, r.w, r.h, pal::fd);
            c.fill(r.x + b, r.y + b, r.w - 2 * b, r.h - b, on ? pal::panel2 : pal::panel);
            if (!on) c.fill(r.x + b, r.y + b, r.w - 2 * b, r.h - b, ui::Colour(0, 0, 0, overR(r) ? 0.1f : 0.2f));
            if (id.empty()) c.glyph("hand", r.x + 16 * U, r.y + 10 * U, 24 * U, on ? pal::acc : pal::dim, pal::fl);
            else if (id == "#things") c.glyph("bag", r.x + 16 * U, r.y + 10 * U, 24 * U, on ? pal::acc : pal::dim, pal::fl);
            else stationIcon(id, name, r.x + 16 * U, r.y + 10 * U, 24 * U);
            c.text(r.x + 48 * U, r.y + (r.h - c.textH(18 * U)) / 2, name, on ? pal::acc : pal::dim, 18 * U);
            if (clickR(r)) {
                if (id == "#things") w.tab = "things";
                else {
                    w.tab = "bench";
                    if (id != station()) {
                        w.data["station"] = id;
                        w.data["draft"] = Json::object();
                        load();
                    }
                }
            }
            x -= 4 * U;
        }
    }

    void bench(const ui::Rect& r) {
        const float U = c.u();
        const float lw = 330 * U, rw = 360 * U;
        // LR-197: the columns stay inside the body (the frame's band is the culture's)
        c.fill(r.x, r.y, lw, r.h, ui::Colour(0, 0, 0, 0.12f));
        c.fill(r.x + lw, r.y, B(3), r.h, pal::fd);
        c.fill(r.right() - rw, r.y, B(3), r.h, pal::fd);
        left({r.x + 10 * U, r.y + 16 * U, lw - 26 * U, r.h - 16 * U});
        middle({r.x + lw + 24 * U, r.y + 18 * U, r.w - lw - rw - 48 * U, r.h - 18 * U});
        right({r.right() - rw + 22 * U, r.y + 16 * U, rw - 34 * U, r.h - 16 * U});
    }

    // --- what is at hand: a click lays it on the piece -------------------------------------------
    void left(const ui::Rect& r) {
        const float U = c.u();
        ui::Ui& g = c.gui();
        label(r.x, r.y, L("ui2d.craft.at_hand"));
        std::map<std::string, int> used;
        for (const auto& [k, v] : draft().value("slots", Json::object()).items())
            for (const auto& rr : v) ++used[rr.get<std::string>()];
        Json all = Json::array();
        for (const char* k : {"materials", "made"})
            for (const auto& t : jarr(ws(), k)) all.push_back(t);
        if (all.empty()) c.text(r.x, r.y + 28 * U, L("ui2d.craft.bag_empty"), pal::dim, 14 * U);
        const ui::Rect in = g.beginScroll(ui::widgetId("ws.hand"), {r.x, r.y + 24 * U, r.w, r.h - 24 * U});
        float y = in.y;
        int k = 0;
        for (const auto& t : all) {
            const std::string ref = jstr(t, "ref");
            const int left = (jnum(t, "n") > 0 ? int(jnum(t, "n")) : 1) - used[ref];
            const ui::Rect row{in.x, y, in.w, 52 * U};
            const bool magic = ref.rfind("made:", 0) == 0 && t.contains("rune") && t["rune"].is_object();
            boxed(row, overR(row) && left > 0 ? ui::Colour(1, 1, 1, 0.06f) : ui::Colour(0, 0, 0, 0), magic ? pal::magic : pal::fd, B(2));
            c.fill(row.x + 6 * U, row.y + 6 * U, 40 * U, 40 * U, ui::Colour(0, 0, 0, 0.22f));
            thingIcon(t, row.x + 11 * U, row.y + 11 * U, 30 * U);
            c.text(row.x + 56 * U, row.y + 6 * U, c.fit(jstr(t, "name"), row.w - 110 * U, 16 * U), left > 0 ? pal::text : pal::dim, 16 * U);
            std::string kind = jstr(t, "tier");
            if (t.contains("know") && t["know"].is_number()) kind = L("ui2d.craft.know", {{"n", std::to_string(pct(jnum(t, "know")))}});
            if (kind.empty()) kind = ref.rfind("made:", 0) == 0 ? L("ui2d.craft.made_thing") : L("ui2d.craft.material");
            c.text(row.x + 56 * U, row.y + 28 * U, c.fit(kind, row.w - 110 * U, 13 * U), pal::dim, 13 * U);
            const std::string q = jnum(t, "n") > 0 ? std::to_string(left) : "1";
            c.text(row.right() - 8 * U - c.textW(q, 14 * U), row.y + 16 * U, q, pal::text, 14 * U);
            if (left <= 0) c.fill(row.x, row.y, row.w, row.h, ui::Colour(0, 0, 0, 0.35f));
            if (g.selectable(ui::widgetId("ws.handrow", k), row, false) && left > 0) {
                g.endScroll(row.bottom());
                putRef(ref);
                return;
            }
            y += 56 * U;
            ++k;
        }
        g.endScroll(y);
    }

    // --- the piece, its forecast, the acts, the shapes and ways --------------------------------
    void middle(const ui::Rect& r) {
        const float U = c.u();
        ui::Ui& g = c.gui();
        ui::Input& in = c.input();
        const std::string cur = jstr(draft(), "process");
        const Json* p = proc(cur);
        const Json f = ws().value("forecast", Json());
        // the piece: the first thing laid on it, glowing with the heat
        const ui::Rect vis{r.x, r.y, 220 * U, 220 * U};
        const int hm = int(jnum(ws(), "heat_max"));
        if (heat() > 0 && hm > 0) {
            const float k = float(heat()) / float(hm);
            for (int i = 3; i >= 1; --i)
                c.fill(vis.x - float(i) * 4 * U, vis.y - float(i) * 4 * U, vis.w + float(i) * 8 * U, vis.h + float(i) * 8 * U,
                       ui::Colour(1.0f, 0.5f, 0.15f, 0.08f * k));
        }
        boxed(vis, ui::Colour(0, 0, 0, 0.28f), pal::fd, B(3));
        std::string first;
        for (const auto& [k, v] : draft().value("slots", Json::object()).items())
            if (first.empty() && v.is_array() && !v.empty()) first = v[0].get<std::string>();
        if (const Json* t = first.empty() ? nullptr : thing(first)) thingIcon(*t, vis.x + 26 * U, vis.y + 26 * U, 168 * U);
        else c.glyph(station().empty() ? "hand" : "anvil", vis.x + 50 * U, vis.y + 50 * U, 120 * U, pal::dim, pal::panel2, 0.35f);
        c.text(vis.x + 8 * U, vis.bottom() - 20 * U, c.fit(p ? jstr(*p, "name") : L("ui2d.craft.pick_short"), vis.w - 16 * U, 12 * U), pal::dim, 12 * U);
        // the blank: the slots with their tokens (a click takes one off), then the forecast as bars
        const float bx = vis.right() + 22 * U, bw = r.right() - bx;
        float y = r.y;
        label(bx, y, L("ui2d.craft.blank"));
        y += 22 * U;
        c.head(bx, y, c.fitHead(p ? (f.is_object() && !jstr(f, "likely").empty() ? jstr(f, "likely") : jstr(*p, "name")) : L("ui2d.craft.pick_short"), bw, 30 * U),
               pal::text, 30 * U);
        y += 40 * U;
        if (p) {
            Json slots = jarr(*p, "slots");
            if (slots.empty()) slots = Json::array({{{"id", "work"}, {"name", T("hud.craft.slot.work")}}});
            int si = 0;
            for (const auto& sl : slots) {
                const std::string sid = jstr(sl, "id");
                Json& refs = draft()["slots"][sid];
                if (!refs.is_array()) refs = Json::array();
                c.text(bx, y + 6 * U, c.fit(jstr(sl, "name"), 110 * U, 14 * U), pal::dim, 14 * U);
                float tx = bx + 120 * U;
                int removeAt = -1;
                for (std::size_t k = 0; k < refs.size(); ++k) {
                    const ui::Rect tr{tx, y, 28 * U, 28 * U};
                    if (tr.right() > r.right()) break;
                    boxed(tr, ui::Colour(0, 0, 0, 0.25f), pal::fd, B(2));
                    const Json* t = thing(refs[k].get<std::string>());
                    thingIcon(t ? *t : Json{{"shape", "lump"}, {"name", "?"}}, tr.x + 2 * U, tr.y + 2 * U, tr.w - 4 * U);
                    if (g.selectable(ui::widgetId("ws.tok", si * 100 + int(k)), tr, false)) removeAt = int(k);
                    tx += tr.w + 4 * U;
                }
                if (refs.empty()) c.text(tx, y + 6 * U, L("ui2d.craft.piece_empty"), pal::dim.withAlpha(0.6f), 13 * U);
                if (removeAt >= 0) {
                    refs.erase(std::size_t(removeAt));
                    load();
                    return;
                }
                y += 34 * U;
                ++si;
            }
        }
        // the forecast as the design's bars: quality, ruin, a flaw, the heat
        auto barRow = [&](const std::string& n, double v, const ui::Colour& col, const std::string& val) {
            c.text(bx, y, c.fit(n, 116 * U, 15 * U), pal::dim, 15 * U);
            well({bx + 126 * U, y + 3 * U, bw - 226 * U, 12 * U}, v, col);
            c.text(r.right() - c.textW(val, 13 * U), y + 1 * U, val, col, 13 * U);
            y += 24 * U;
        };
        if (f.is_object() && jflag(f, "can")) {
            const bool sure = jnum(f, "certainty") >= 0.5;
            barRow(L("ui2d.craft.q"), jnum(f, "q"), pal::acc, jstr(f, "tier"));
            barRow(L("ui2d.craft.ruin"), jnum(f, "ruin"), pal::bad, sure ? std::to_string(pct(jnum(f, "ruin"))) + "%" : "~" + std::to_string(int(std::lround(pct(jnum(f, "ruin")) / 10.0) * 10)) + "%");
            barRow(L("ui2d.craft.flaw"), jnum(f, "flaw"), pal::warn, sure ? std::to_string(pct(jnum(f, "flaw"))) + "%" : "?");
        }
        // the heat: cells to click, the wheel over them
        if (hm > 0) {
            c.text(bx, y, L("ui2d.craft.heat"), pal::dim, 15 * U);
            const float hx = bx + 126 * U, cellW = std::min(24 * U, (bw - 226 * U) / float(hm));
            for (int k = 1; k <= hm; ++k) {
                const ui::Rect cr{hx + float(k - 1) * cellW, y + 1 * U, cellW - 2 * U, 16 * U};
                const double t = double(k) / hm;
                const ui::Colour on = t > 0.66 ? pal::hex("#f8e060") : t > 0.33 ? pal::hex("#f08020") : pal::hex("#a03a10");
                c.fill(cr.x, cr.y, cr.w, cr.h, k <= heat() ? on : ui::Colour(0, 0, 0, 0.4f));
                c.frame(cr.x, cr.y, cr.w, cr.h, pal::fd, 1);
                if (g.selectable(ui::widgetId("ws.heat", k), cr, false)) {
                    w.data["heat"] = heat() == k ? k - 1 : k;
                    load();
                }
            }
            const ui::Rect cells{hx, y, cellW * float(hm), 18 * U};
            if (cells.contains(in.mouseX, in.mouseY) && in.wheel != 0) {
                const int n = std::clamp(heat() + (in.wheel > 0 ? 1 : -1), 0, hm);
                in.wheel = 0;
                if (n != heat()) {
                    w.data["heat"] = n;
                    load();
                }
            }
            const std::string hv = std::to_string(heat()) + " / " + std::to_string(hm);
            c.text(r.right() - c.textW(hv, 13 * U), y + 1 * U, hv, pal::text, 13 * U);
            y += 24 * U;
        }
        // --- the acts of this tab: four a row; a dim one says why ---
        y = std::max(y, vis.bottom()) + 16 * U;
        label(r.x, y, L("ui2d.craft.acts"));
        y += 22 * U;
        const float aw = (r.w - 18 * U) / 4, ah = 46 * U;
        int i = 0;
        for (const auto& pr : jarr(ws(), "processes")) {
            if (!inTab(pr)) continue;
            const ui::Rect b{r.x + float(i % 4) * (aw + 6 * U), y + float(i / 4) * (ah + 6 * U), aw, ah};
            if (b.bottom() > r.bottom() - 70 * U) break;
            const bool avail = jflag(pr, "available"), on = jstr(pr, "id") == cur;
            boxed(b, on ? pal::acc : pal::panel2, pal::fd, B(2));
            if (overR(b)) c.fill(b.x, b.y, b.w, b.h, ui::Colour(1, 1, 1, 0.08f));
            const std::string ic = processIcon(jstr(pr, "id"));
            if (ic.empty() || !c.spriteAt(ic, Json(), b.x + 8 * U, b.y + 10 * U, 26 * U, avail ? 1.0f : 0.45f))
                c.glyph("hammer", b.x + 8 * U, b.y + 10 * U, 26 * U, on ? pal::onAcc : pal::text, pal::fl, avail ? 1.0f : 0.45f);
            c.text(b.x + 42 * U, b.y + 6 * U, c.fit(jstr(pr, "name"), b.w - 48 * U, 16 * U), on ? pal::onAcc : avail ? pal::text : pal::dim, 16 * U);
            const std::string sub = avail ? L("ui2d.craft.minutes", {{"n", std::to_string(int(jnum(pr, "time") * 10))}}) : jstr(pr, "need");
            c.text(b.x + 42 * U, b.y + 26 * U, c.fit(sub, b.w - 48 * U, 11 * U), on ? pal::onAcc : pal::dim, 11 * U);
            if (!avail) c.fill(b.x, b.y, b.w, b.h, ui::Colour(0, 0, 0, 0.3f));
            if (overR(b)) hover = T("hud.craft.proc_tip", {{"name", jstr(pr, "name")}, {"time", jstr(pr, "time")}}) + (avail ? "" : " · " + jstr(pr, "need"));
            if (clickR(b)) {
                if (avail) pickProcess(jstr(pr, "id"));
                else w.data["note"] = jstr(pr, "need");
                return;
            }
            ++i;
        }
        if (i == 0) c.text(r.x, y, L("ui2d.craft.no_acts"), pal::dim, 15 * U);
        y += float((i + 3) / 4) * (ah + 6 * U) + 8 * U;
        // the shapes and the ways of the chosen act
        if (p) {
            float x = r.x;
            auto chips = [&](const std::string& title, const Json& list, const char* key, int base) {
                if (list.empty()) return false;
                c.text(x, y + 4 * U, title, pal::dim, 15 * U);
                x += c.textW(title, 15 * U) + 8 * U;
                int k = 0;
                for (const auto& sh : list) {
                    const std::string nm = jstr(sh, "name");
                    const float cw = c.textW(nm, 15 * U) + 20 * U;
                    if (x + cw > r.right()) x = r.x, y += 30 * U;
                    const bool on = jstr(draft(), key) == jstr(sh, "id");
                    const ui::Rect cr{x, y, cw, 26 * U};
                    boxed(cr, on ? pal::acc : ui::Colour(0, 0, 0, 0), pal::fd, B(2));
                    c.text(cr.x + 10 * U, cr.y + 4 * U, nm, on ? pal::onAcc : pal::text, 15 * U);
                    if (g.selectable(ui::widgetId("ws.chip", base + k), cr, on)) {
                        draft()[key] = on ? "" : jstr(sh, "id");
                        load();
                        return true;
                    }
                    x += cw + 6 * U;
                    ++k;
                }
                x += 14 * U;
                return false;
            };
            const Json* t = first.empty() ? nullptr : thing(first);
            const Json shapes = t ? p->value("targets", Json::object()).value(jstr(*t, "shape"), Json::array()) : Json::array();
            if (chips(L("ui2d.craft.target"), shapes, "shape", 0)) return;
            if (chips(L("ui2d.craft.mode"), jarr(*p, "modes"), "mode", 100)) return;
            y += 34 * U;
        }
        // the note: why not, or what the last click could not do
        std::string note = jstr(w.data, "note");
        if (note.empty() && f.is_object() && !jflag(f, "can")) note = jstr(f, "why");
        c.text(r.x, r.bottom() - 24 * U, c.fit(note, r.w, 15 * U), pal::warn, 15 * U);
    }

    // --- what comes out, what was done, the strength, make and reset ----------------------------
    void right(const ui::Rect& r) {
        const float U = c.u();
        ui::Ui& g = c.gui();
        ui::Input& in = c.input();
        const Json f = ws().value("forecast", Json());
        bool can = false;
        float y = r.y;
        {
            std::vector<std::pair<std::string, ui::Colour>> fx;
            std::string out;
            if (!f.is_object()) out = L("ui2d.craft.pick_hint");
            else if (!jflag(f, "can")) out = jstr(f, "why").empty() ? "…" : jstr(f, "why");
            else {
                can = true;
                const bool sure = jnum(f, "certainty") >= 0.5;
                out = (jstr(f, "likely").empty() ? T("hud.craft.unknown_form") : jstr(f, "likely")) + ", " + jstr(f, "tier");
                fx.push_back({L("ui2d.craft.time") + ": " + L("ui2d.craft.minutes", {{"n", std::to_string(int(jnum(f, "time") * 10))}}), pal::text});
                if (jnum(f, "ruin") > 0.15) fx.push_back({L("ui2d.craft.risk_ruin"), pal::bad});
                fx.push_back({L(sure ? "ui2d.craft.sure" : "ui2d.craft.vague"), sure ? pal::good : pal::magic});
            }
            const auto rows = c.wrap(out, r.w - 28 * U, 19 * U);
            const float h = 14 * U + 22 * U + float(rows.size()) * 24 * U + float(fx.size()) * 21 * U + 12 * U;
            c.fill(r.x, y, r.w, h, pal::panel2);
            label(r.x + 14 * U, y + 12 * U, L("ui2d.craft.comes_out"));
            float yy = y + 36 * U;
            for (const auto& row : rows) c.text(r.x + 14 * U, yy, row, pal::text, 19 * U), yy += 24 * U;   // LR-197: wrapped by this face
            for (const auto& [n, col] : fx) c.text(r.x + 14 * U, yy, c.fit(n, r.w - 28 * U, 15 * U), col, 15 * U), yy += 21 * U;
            y += h + 14 * U;
        }
        // LR-191: the fast craft of what the hands have mastered (a recipe opens after enough
        // makes by hand); the ones on the way are dim, their tooltip says how many more
        {
            Json recipes = jarr(ws(), "recipes");
            std::stable_sort(recipes.begin(), recipes.end(), [](const Json& a, const Json& b) {
                if (jflag(a, "master") != jflag(b, "master")) return jflag(a, "master");
                return jnum(a, "by_hand") > jnum(b, "by_hand");
            });
            label(r.x, y, L("ui2d.craft.fast_title"));
            y += 22 * U;
            if (recipes.empty()) {
                for (const auto& row : c.wrap(L("ui2d.craft.fast_none"), r.w, 14 * U)) c.text(r.x, y, row, pal::dim, 14 * U), y += 19 * U;
                y += 6 * U;
            }
            int k = 0;
            for (const auto& rc : recipes) {
                if (k >= 5) break;
                const bool master = jflag(rc, "master"), go = master && jflag(rc, "can");
                const ui::Rect b{r.x, y, r.w, 34 * U};
                boxed(b, go ? pal::panel2 : ui::Colour(0, 0, 0, 0), master ? pal::acc : pal::fd, B(2));
                if (go && overR(b)) c.fill(b.x, b.y, b.w, b.h, ui::Colour(1, 1, 1, 0.08f));
                thingIcon({{"item", jstr(rc, "item")}, {"form", jstr(rc, "form")}, {"shape", "lump"}, {"name", jstr(rc, "name")}}, b.x + 5 * U, b.y + 5 * U, 24 * U);
                const std::string tag = master ? L("ui2d.craft.fast_go") : L("ui2d.craft.fast_left", {{"n", jstr(rc, "hand_left")}});
                c.text(b.x + 36 * U, b.y + 8 * U, c.fit(jstr(rc, "name"), b.w - 46 * U - c.textW(tag, 13 * U), 15 * U), master ? pal::text : pal::dim, 15 * U);
                c.text(b.right() - 8 * U - c.textW(tag, 13 * U), b.y + 10 * U, tag, master ? pal::acc : pal::dim, 13 * U);
                if (overR(b)) {
                    std::string miss;
                    for (const auto& m : jarr(rc, "missing"))
                        if (m.is_string()) miss += (miss.empty() ? "" : ", ") + m.get<std::string>();
                    hover = master ? (miss.empty() ? L("ui2d.craft.fast_tip", {{"n", jstr(rc, "by_hand")}}) : L("ui2d.craft.missing", {{"list", miss}}))
                                   : L("ui2d.craft.fast_left_tip", {{"n", jstr(rc, "hand_left")}, {"done", jstr(rc, "by_hand")}});
                }
                if (go && clickR(b)) {
                    act("craft_fast", {{"recipe", jstr(rc, "id")}, {"count", 1}});
                    return;
                }
                y += 38 * U;
                ++k;
            }
            y += 8 * U;
        }
        // done: the outcomes since the window opened, newest first
        label(r.x, y, L("ui2d.craft.done_log"));
        y += 22 * U;
        {
            const Json& s = ws();
            if (s.contains("last") && s["last"].is_object() && jnum(s["last"], "seq") > jnum(w.data, "seq0")) {
                const Json& l = s["last"];
                Json& log = w.data["log"];
                if (!log.is_array()) log = Json::array();
                const double seq = jnum(l, "seq");
                if (log.empty() || jnum(log.back(), "seq") != seq) {
                    std::string line = jstr(l, "head") + (jstr(l, "what").empty() ? "" : ": " + jstr(l, "what"));
                    if (!jstr(l, "tier").empty()) line += ", " + jstr(l, "tier");
                    const bool bad = !jarr(l, "flaws").empty() || jstr(l, "head").find('!') != std::string::npos;
                    log.push_back({{"seq", seq}, {"text", line}, {"bad", bad}});
                }
            }
            const Json& log = jarr(w.data, "log");
            if (log.empty()) c.text(r.x, y, L("ui2d.craft.nothing_yet"), pal::dim, 15 * U), y += 22 * U;
            int n = int(log.size());
            for (int k = n - 1; k >= 0 && y < r.bottom() - 110 * U; --k) {
                const Json& e = log[std::size_t(k)];
                c.text(r.x, y, c.fit(std::to_string(k + 1) + ". " + jstr(e, "text"), r.w, 15 * U), jflag(e, "bad") ? pal::bad : pal::text, 15 * U);
                y += 22 * U;
            }
        }
        // the strength: the led one's stamina against its cap
        {
            const float sy = r.bottom() - 98 * U;
            c.glyph("bolt", r.x, sy - 2 * U, 20 * U, pal::text, pal::acc);
            double cur = 1, cap = 1;
            if (const Json* me = c.person(c.meId())) {
                if (jnum(*me, "stamina_max") > 0) {
                    cap = std::min(1.0, jnum(*me, "stamina_max") / 100.0);
                    cur = std::min(cap, jnum(*me, "stamina") / 100.0);
                } else cap = cur = 1 - jnum(*me, "fatigue");
            }
            const ui::Rect sb{r.x + 28 * U, sy, r.w - 90 * U, 12 * U};
            c.fill(sb.x, sb.y, sb.w, sb.h, pal::fd);
            c.fill(sb.x + B(2), sb.y + B(2), sb.w - 2 * B(2), sb.h - 2 * B(2), ui::Colour(0, 0, 0, 0.45f));
            c.fill(sb.x + B(2), sb.y + B(2), (sb.w - 2 * B(2)) * float(cap), sb.h - 2 * B(2), pal::panel2);
            c.fill(sb.x + B(2), sb.y + B(2), (sb.w - 2 * B(2)) * float(cur), sb.h - 2 * B(2), pal::good);
            const std::string sv = std::to_string(int(std::lround(cur * 100))) + "/" + std::to_string(int(std::lround(cap * 100)));
            c.text(r.right() - c.textW(sv, 13 * U), sy - 1 * U, sv, pal::text, 13 * U);
        }
        // make (held, or E) and reset
        const float bh = 48 * U, by = r.bottom() - bh;
        const std::string rs = L("ui2d.craft.reset");
        const float rw2 = c.textW(rs, 16 * U) + 28 * U;
        const ui::Rect mk{r.x, by, r.w - rw2 - 6 * U, bh}, rb{r.right() - rw2, by, rw2, bh};
        boxed(rb, pal::panel2, pal::fd, B(3));
        c.textC(rb.x + rb.w / 2, rb.y + (rb.h - c.textH(16 * U)) / 2, rs, pal::text, 16 * U);
        if (clickR(rb)) {
            w.data["draft"] = Json::object();
            w.data["note"] = "";
            load();
        }
        const bool keyE = SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_E] && !g.typing();
        if (can && mk.contains(in.mouseX, in.mouseY) && in.pressed) w.data["holdAt"] = now();
        if (can && keyE && jnum(w.data, "holdAt") <= 0) w.data["holdAt"] = now();
        const bool holding = jnum(w.data, "holdAt") > 0 && (keyE || (in.down && mk.contains(in.mouseX, in.mouseY)));
        if (!holding) w.data["holdAt"] = 0.0;
        const double k = holding ? std::min(1.0, (now() - jnum(w.data, "holdAt")) / kHoldMs) : 0.0;
        boxed(mk, can ? pal::acc : pal::panel2, pal::fd, B(3));
        c.fill(mk.x + B(3), mk.y + B(3), (mk.w - 2 * B(3)) * float(k), mk.h - 2 * B(3), ui::Colour(1, 1, 1, 0.25f));
        const std::string mt = L("ui2d.craft.make_hold");
        c.textC(mk.x + mk.w / 2, mk.y + (mk.h - c.textH(18 * U)) / 2, c.fit(mt, mk.w - 12 * U, 18 * U), can ? pal::onAcc : pal::dim, 18 * U);
        if (mk.contains(in.mouseX, in.mouseY) && !can && f.is_object()) hover = jstr(f, "why");
        g.claim(mk);
        if (holding && k >= 1) {
            w.data["holdAt"] = -1.0;   // not again until let go
            w.data["note"] = "";
            attempt();
        }
        if (!keyE && !in.down && jnum(w.data, "holdAt") < 0) w.data["holdAt"] = 0.0;
    }

    // --- the book, things, the helper ---------------------------------------------------------
    void book(const ui::Rect& r) {
        const float U = c.u();
        ui::Ui& g = c.gui();
        const Json& recipes = jarr(ws(), "recipes");
        if (recipes.empty()) {
            c.parchLines(r.x, r.y, r.w, {T("hud.craft.book_empty")}, 14 * U);
            return;
        }
        const ui::Rect in = g.beginScroll(ui::widgetId("ws.book"), r);
        float y = in.y;
        int k = 0;
        for (const auto& rc : recipes) {
            const ui::Rect row{in.x, y, in.w, 64 * U};
            c.parchBox(row);
            thingIcon({{"item", jstr(rc, "item")}, {"form", jstr(rc, "form")}, {"shape", "lump"}, {"name", jstr(rc, "name")}}, row.x + 8 * U, row.y + 12 * U, 40 * U);
            const std::string tag = jflag(rc, "master") ? L("ui2d.craft.book_master")
                                                        : L("ui2d.craft.book_fragment", {{"known", jstr(rc, "known")}, {"total", jstr(rc, "total")}});
            c.text(row.x + 58 * U, row.y + 6 * U, jstr(rc, "name") + "  (" + tag + ")", pal::ink, 15 * U);
            std::string steps;
            int n = 1;
            for (const auto& st : jarr(rc, "steps")) steps += (steps.empty() ? "" : " > ") + std::to_string(n++) + ". " + (jflag(st, "known") ? jstr(st, "name") : "?");
            c.text(row.x + 58 * U, row.y + 26 * U, c.fit(steps, row.w - 130 * U, 12 * U), pal::ink.withAlpha(0.8f), 12 * U);
            std::string sub = L("ui2d.craft.mastery", {{"n", std::to_string(pct(jnum(rc, "mastery")))}}) + " · " + T("hud.craft.successes", {{"n", jstr(rc, "successes")}});
            std::string miss;
            for (const auto& m : jarr(rc, "missing"))
                if (m.is_string()) miss += (miss.empty() ? "" : ", ") + m.get<std::string>();
            if (!miss.empty()) sub += " · " + L("ui2d.craft.missing", {{"list", miss}});
            c.text(row.x + 58 * U, row.y + 44 * U, c.fit(sub, row.w - 130 * U, 12 * U), miss.empty() ? pal::ink.withAlpha(0.7f) : pal::bad, 12 * U);
            const bool go = jflag(rc, "master") && jflag(rc, "can");
            if (iconButton(ui::widgetId("ws.fast", k), {row.right() - 52 * U, row.y + 12 * U, 42 * U, 42 * U}, actionIcon("memory"),
                           L("ui2d.craft.from_memory"), go)) {
                act("craft_fast", {{"recipe", jstr(rc, "id")}, {"count", 1}});
                w.tab = "bench";
            }
            y += 70 * U;
            ++k;
        }
        g.endScroll(y);
    }
    void things(const ui::Rect& r) {
        const float U = c.u();
        ui::Ui& g = c.gui();
        const Json& made = jarr(ws(), "made");
        if (made.empty()) {
            c.parchLines(r.x, r.y, r.w, {T("hud.craft.things_empty")}, 14 * U);
            return;
        }
        const ui::Rect in = g.beginScroll(ui::widgetId("ws.things"), r);
        float y = in.y;
        int k = 0;
        for (const auto& t : made) {
            const ui::Rect row{in.x, y, in.w, 60 * U};
            c.parchBox(row);
            thingIcon(t, row.x + 8 * U, row.y + 10 * U, 40 * U);
            c.text(row.x + 58 * U, row.y + 6 * U, jstr(t, "name") + "  (" + jstr(t, "tier") + ")", pal::ink, 15 * U);
            std::vector<std::string> notes;
            if (jnum(t, "wear") > 0.05) notes.push_back(T("hud.craft.worn", {{"n", std::to_string(pct(jnum(t, "wear")))}}));
            std::string flaws;
            for (const auto& f : jarr(t, "flaws"))
                if (f.is_string()) flaws += (flaws.empty() ? "" : ", ") + f.get<std::string>();
            if (!flaws.empty()) notes.push_back(flaws);
            if (jflag(t, "hidden_flaws")) notes.push_back(L("ui2d.craft.hidden"));
            const bool rune = t.contains("rune") && t["rune"].is_object();
            if (rune)
                notes.push_back(L("ui2d.craft.rune", {{"trigger", jstr(t["rune"], "trigger_name")},
                                                       {"charge", std::to_string(pct(jnum(t["rune"], "charge")))}}));
            std::string nt;
            for (const auto& n : notes) nt += (nt.empty() ? "" : " · ") + n;
            c.text(row.x + 58 * U, row.y + 26 * U, c.fit(nt, row.w - 220 * U, 12 * U), flaws.empty() ? pal::ink.withAlpha(0.7f) : pal::bad, 12 * U);
            c.gauge({row.x + 58 * U, row.y + 44 * U, std::min(240 * U, row.w - 220 * U), 8 * U}, 1 - jnum(t, "wear"), pal::good);
            const float bw = 40 * U;   // AL-109: icons, the names in the tooltip
            const bool drink = jflag(t, "drinkable");
            float bx = row.right() - float(3 + (drink ? 1 : 0) + (rune ? 1 : 0)) * (bw + 6 * U);
            if (iconButton(ui::widgetId("ws.inspect", k), {bx, row.y + 12 * U, bw, bw}, actionIcon("inspect"), L("ui2d.craft.inspect")))
                act("craft_inspect", {{"item", t["i"]}});
            bx += bw + 6 * U;
            const bool rep = jnum(t, "wear") > 0.05 || !jarr(t, "flaws").empty();
            if (iconButton(ui::widgetId("ws.repair", k), {bx, row.y + 12 * U, bw, bw}, actionIcon("repair"), L("ui2d.craft.repair"), rep))
                act("craft_repair", {{"item", t["i"]}});
            bx += bw + 6 * U;
            // AL-117: a potion is drunk, a rune is used (on oneself; a scroll burns away)
            if (drink) {
                if (iconButton(ui::widgetId("ws.drink", k), {bx, row.y + 12 * U, bw, bw}, actionIcon("drink"), L("ui2d.craft.drink")))
                    act("alchemy_drink", {{"item", t["i"]}});
                bx += bw + 6 * U;
            }
            if (rune) {
                const bool live = jflag(t["rune"], "scroll") || jnum(t["rune"], "charge") > 0;
                if (iconButton(ui::widgetId("ws.rune", k), {bx, row.y + 12 * U, bw, bw}, actionIcon("rune"), L("ui2d.craft.use_rune"), live))
                    act("alchemy_use_rune", {{"item", t["i"]}});
                bx += bw + 6 * U;
            }
            if (iconButton(ui::widgetId("ws.tobench", k), {bx, row.y + 12 * U, bw, bw}, actionIcon("to_bench"), L("ui2d.craft.to_bench"))) {
                w.tab = "bench";
                g.endScroll(y + 66 * U);
                putRef(jstr(t, "ref"));
                return;
            }
            y += 66 * U;
            ++k;
        }
        g.endScroll(y);
    }
    void helper(const ui::Rect& r) {
        const float U = c.u();
        ui::Ui& g = c.gui();
        c.text(r.x, r.y, L("ui2d.craft.wish"), pal::gold, 16 * U, true);
        float x = r.x, y = r.y + 26 * U;
        int k = 0;
        for (const auto& wsh : jarr(ws(), "wishes")) {
            const float bw = c.textW(jstr(wsh, "name"), 13 * U) + 24 * U;
            if (g.toggle(ui::widgetId("ws.wish", k++), {x, y, bw, 30 * U}, jstr(wsh, "name"), jstr(w.data, "wish") == jstr(wsh, "id"))) {
                w.data["wish"] = jstr(w.data, "wish") == jstr(wsh, "id") ? "" : jstr(wsh, "id");
                load();
                return;
            }
            x += bw + 4 * U;
        }
        y += 40 * U;
        const ui::Rect in = g.beginScroll(ui::widgetId("ws.cands"), {r.x, y, r.w, r.bottom() - y});
        float yy = in.y;
        k = 0;
        for (const auto& cd : jarr(ws(), "candidates")) {
            const ui::Rect row{in.x, yy, in.w, 84 * U};
            c.parchBox(row);
            thingIcon(cd, row.x + 8 * U, row.y + 14 * U, 48 * U);
            const std::string tag = jflag(cd, "finished") ? L("ui2d.craft.done") : L("ui2d.craft.fit", {{"n", std::to_string(pct(jnum(cd, "fit")))}});
            c.text(row.x + 66 * U, row.y + 6 * U, jstr(cd, "name") + "  (" + tag + ")", pal::ink, 15 * U);
            c.gauge({row.x + 66 * U, row.y + 28 * U, std::min(220 * U, row.w - 140 * U), 8 * U}, jnum(cd, "fit"), pal::gold);
            // the chain along the stations
            float sx = row.x + 66 * U;
            int si = 0;
            const int next = int(jnum(cd, "next", -1));
            for (const auto& st : jarr(cd, "steps")) {
                std::string label = std::to_string(si + 1) + ". " + jstr(st, "name");
                if (!jstr(st, "station_name").empty()) label += " (" + jstr(st, "station_name") + ")";
                const float lw = c.textW(label, 12 * U) + 14 * U;
                if (sx + lw > row.right() - 270 * U) break;
                const ui::Rect sr{sx, row.y + 44 * U, lw, 24 * U};
                const bool here = jflag(st, "here");
                c.fill(sr.x, sr.y, sr.w, sr.h, si == next ? pal::gold.withAlpha(0.35f) : pal::parchD);
                c.frame(sr.x, sr.y, sr.w, sr.h, here ? pal::ink : pal::bad, 1);
                c.text(sr.x + 7 * U, sr.y + 4 * U, label, pal::ink, 12 * U);
                if (!here && st.contains("x") && st["x"].is_number() && g.selectable(ui::widgetId("ws.go", k * 100 + si), sr, false)) {
                    g.endScroll(yy + 90 * U);
                    w.closing = true;
                    c.walkTo(jnum(st, "x"), jnum(st, "y"));
                    return;
                }
                sx += lw + 4 * U;
                ++si;
            }
            std::string miss;
            for (const auto& m : jarr(cd, "missing"))
                if (m.is_string()) miss += (miss.empty() ? "" : ", ") + m.get<std::string>();
            if (!miss.empty()) c.text(row.x + 66 * U, row.y + 70 * U - 2 * U, c.fit(T("hud.craft.missing", {{"list", miss}}), row.w - 140 * U, 11 * U), pal::bad, 11 * U);
            const bool has = cd.contains("draft") && cd["draft"].is_object();
            if (iconButton(ui::widgetId("ws.lay", k), {row.right() - 52 * U, row.y + 20 * U, 42 * U, 42 * U}, actionIcon("lay"),
                           has ? L("ui2d.craft.lay") : L("ui2d.craft.no_next"), has)) {
                w.data["draft"] = cd["draft"];
                if (cd["draft"].contains("heat")) w.data["heat"] = std::min(int(jnum(ws(), "heat_max")), int(jnum(cd["draft"], "heat")));
                w.tab = "bench";
                g.endScroll(yy + 90 * U);
                load();
                return;
            }
            yy += 90 * U;
            ++k;
        }
        g.endScroll(yy);
    }
};

} // namespace

void openWorkshop(Ctx& c, Screens& s) {
    if (c.meId() < 0) {
        c.toast(c.L("ui2d.craft.nobody"));
        return;
    }
    auto w = std::make_unique<Win>();
    w->id = "workshop";
    w->title = c.L("ui2d.screen.workshop");
    w->tab = "bench";
    w->place = {210, 120, 1500, 840};   // LR-190: the design's place (Workshop.dc.html)
    w->data = {{"draft", Json::object()}, {"wish", ""}, {"heat", -1}, {"tx", Json::object()}, {"holdAt", 0.0}};
    Craft{c, *w}.load(SDL_getenv("LR_2D_KIT") ? Json{{"kit", true}} : Json::object());
    if (const Json& st = jarr(w->data["ws"], "stations"); !st.empty()) w->data["station"] = jstr(st[0], "id");   // LR-190: the first station near
    w->render = [](Ctx& c, Win& w, const ui::Rect& body) {
        Craft cr{c, w};
        if (!cr.ws().is_object()) {
            c.parchLines(body.x, body.y, body.w, {c.L("ui2d.craft.nobody")}, 14 * c.u());
            return;
        }
        const float U = c.u();
        // the head: what is made here, the stations' tabs, a 3px line under them
        const float lineY = body.y + 62 * U;
        c.text(body.x, body.y + 6 * U, c.fit(c.L("ui2d.craft.free_line"), body.w * 0.5f, 16 * U), pal::dim, 16 * U);
        cr.tabs({body.x + body.w * 0.4f, body.y, body.w * 0.6f, lineY - body.y});
        c.fill(body.x, lineY, body.w, std::max(1.0f, std::round(3 * U)), pal::fd);
        const ui::Rect page{body.x, lineY + std::round(3 * U), body.w, body.bottom() - lineY - std::round(3 * U)};
        if (w.tab == "things") cr.things({page.x + 16 * U, page.y + 16 * U, page.w - 32 * U, page.h - 16 * U});
        else cr.bench(page);
        cr.drawTip(body);
    };
    w->onPoll = [](Ctx& c, Win& w) {
        if (now() - jnum(w.data, "at") > 1500 && jnum(w.data, "holdAt") == 0) Craft{c, w}.load();
    };
    w->onKey = [](Ctx&, Win&, SDL_Scancode sc) { return sc == SDL_SCANCODE_E; };   // E is the held Make
    s.push(std::move(w));
}

} // namespace game2d

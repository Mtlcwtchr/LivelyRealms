// LR-145, LR-188 (LR-177 Dynasty): the dynasty window (Y / R on the rail) after the design
// gdd/ui/client_2d/design_v2/Dynasty.dc.html: the house's tree by generations (a click on a
// living kin leads them), the law of succession and who goes on if the led one dies (the regent
// while the heir is under age), naming another heir, the house's legacy (blood, seat, feuds,
// allies, burial). The death screen ("whose hearth burns on"): the dead one, the deeds of the
// life, the candidates by the law with their standing (law, kin council, against the custom).
// Data: /api/dynasty, /api/dynasty/death?dead= (src/client2d/sheet2d); acts: take_control,
// succession_name, succession_take (src/sim/succession). Shots: LR_2D_OPEN=dynasty | death,
// LR_2D_GOV=<culture> forces a law.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <vector>

#include <SDL3/SDL.h>

#include "native/ctx2d.hpp"

namespace game2d {

namespace {

double now() { return double(SDL_GetTicks()); }
std::string D(Ctx& c, const std::string& k, const std::map<std::string, std::string>& a = {}) { return c.L("ui2d.dyn." + k, a); }
bool over(Ctx& c, const ui::Rect& r) { c.layoutHit(r); return r.contains(c.input().mouseX, c.input().mouseY); }
bool clicked(Ctx& c, const ui::Rect& r) { return c.input().pressed && over(c, r); }
float B(Ctx& c, float n) { return std::max(1.0f, std::round(n * c.u())); }

std::string gov() {
    const char* g = SDL_getenv("LR_2D_GOV");
    return g ? g : "";
}
std::string withGov(std::string q) {
    if (gov().empty()) return q;
    return q + (q.find('?') == std::string::npos ? "?" : "&") + "gov=" + gov();
}

void boxed(Ctx& c, const ui::Rect& r, const ui::Colour& fillC, const ui::Colour& line, float t) {
    if (fillC.a <= 0) {
        c.frame(r.x, r.y, r.w, r.h, line, t);
        return;
    }
    c.fill(r.x, r.y, r.w, r.h, line);
    c.fill(r.x + t, r.y + t, r.w - 2 * t, r.h - 2 * t, fillC);
}

void label(Ctx& c, float x, float y, float w, const std::string& s) {
    const float U = c.u();
    c.text(x, y, s, pal::acc, 13 * U);
    const float lx = x + c.textW(s, 13 * U) + 8 * U;
    if (x + w > lx) c.fill(lx, y + c.textH(13 * U) / 2, x + w - lx, B(c, 2), pal::fl.withAlpha(0.5f));
}

float wrapText(Ctx& c, float x, float y, float w, const std::string& s, const ui::Colour& col, float px, float lineH) {
    for (const auto& row : c.wrap(s, w, px)) {
        c.text(x, y, row, col, px);
        y += lineH;
    }
    return y;
}

bool flatButton(Ctx& c, const ui::Rect& r, const std::string& s, const ui::Colour& bg, const ui::Colour& fg, float px = 14) {
    const float U = c.u();
    boxed(c, r, bg, pal::fd, B(c, 2));
    if (over(c, r)) c.fill(r.x, r.y, r.w, r.h, ui::Colour(1, 1, 1, 0.08f));
    c.textC(r.x + r.w / 2, r.y + (r.h - c.textH(px * U)) / 2, c.fit(s, r.w - 8 * U, px * U), fg, px * U);
    return clicked(c, r);
}

ui::Colour toneOf(const std::string& t) {
    if (t == "bad") return pal::bad;
    if (t == "good") return pal::good;
    if (t == "magic") return pal::magic;
    if (t == "warn") return pal::warn;
    return pal::acc;
}

std::string upper(const std::string& s) {   // ASCII and Cyrillic (UTF-8, two bytes) to capitals
    std::string o = s;
    for (std::size_t i = 0; i < o.size(); ++i) {
        unsigned char a = static_cast<unsigned char>(o[i]);
        if (a >= 'a' && a <= 'z') o[i] = char(a - 32);
        else if (a == 0xD0 && i + 1 < o.size()) {
            unsigned char b = static_cast<unsigned char>(o[i + 1]);
            if (b >= 0xB0 && b <= 0xBF) o[i + 1] = char(b - 0x20);   // а..п
            ++i;
        } else if (a == 0xD1 && i + 1 < o.size()) {
            unsigned char b = static_cast<unsigned char>(o[i + 1]);
            if (b >= 0x80 && b <= 0x8F) o[i] = char(0xD0), o[i + 1] = char(b + 0x20);   // р..я
            else if (b == 0x91) o[i] = char(0xD0), o[i + 1] = char(0x81);              // ё
            ++i;
        }
    }
    return o;
}

// --- the tree -----------------------------------------------------------------------------------
struct Card {
    const Json* m;
    int gen = 0;
    float x = 0, y = 0;
};

// the generations from the led one: parents up, children down, spouses alongside
std::vector<Card> layout(const Json& d, float W, float H, float cw, float ch) {
    std::map<long long, const Json*> by;
    for (const auto& m : jarr(d, "members")) by[jid(m, "id")] = &m;
    std::map<long long, int> gen;
    const long long me = jid(d, "me");
    std::vector<long long> q;
    if (by.count(me)) gen[me] = 0, q.push_back(me);
    for (std::size_t i = 0; i < q.size(); ++i) {
        const Json& m = *by[q[i]];
        const int g = gen[q[i]];
        auto visit = [&](long long id, int ng) {
            if (id > 0 && by.count(id) && !gen.count(id)) gen[id] = ng, q.push_back(id);
        };
        visit(jid(m, "mother"), g - 1);
        visit(jid(m, "father"), g - 1);
        visit(jid(m, "spouse"), g);
        for (const auto& [id, o] : by)
            if (jid(*o, "mother") == q[i] || jid(*o, "father") == q[i]) visit(id, g + 1);
    }
    // the rest of the house (kin by the household only): beside the led one's generation
    for (const auto& [id, m] : by)
        if (!gen.count(id)) gen[id] = jflag(*m, "child") ? 1 : 0;
    // four rows at most, the led one's generation kept in view
    int lo = 0, hi = 0;
    for (const auto& [id, g] : gen) lo = std::min(lo, g), hi = std::max(hi, g);
    lo = std::max(lo, -2);
    hi = std::min(hi, lo + 3);
    if (hi < 0) hi = 0;
    lo = std::max(lo, hi - 3);
    std::map<int, std::vector<const Json*>> rows;
    for (const auto& [id, g] : gen)
        if (g >= lo && g <= hi) rows[g].push_back(by[id]);
    std::vector<Card> out;
    std::map<long long, float> xOf;
    const int nRows = hi - lo + 1;
    const float rowGap = nRows > 1 ? (H - ch) / float(nRows - 1) : 0;
    for (int g = lo; g <= hi; ++g) {
        auto& r = rows[g];
        // under the parents, couples together, eldest first
        auto key = [&](const Json* m) {
            float px = -1;
            for (const char* k : {"father", "mother"})
                if (xOf.count(jid(*m, k))) px = xOf[jid(*m, k)];
            return px;
        };
        std::stable_sort(r.begin(), r.end(), [](const Json* a, const Json* b) { return jnum(*a, "age") > jnum(*b, "age"); });
        std::stable_sort(r.begin(), r.end(), [&](const Json* a, const Json* b) { return key(a) < key(b); });
        std::vector<const Json*> ordered;
        std::set<long long> placed;
        for (const Json* m : r) {
            if (placed.count(jid(*m, "id"))) continue;
            ordered.push_back(m);
            placed.insert(jid(*m, "id"));
            for (const Json* o : r)
                if (jid(*o, "id") == jid(*m, "spouse") && !placed.count(jid(*o, "id"))) ordered.push_back(o), placed.insert(jid(*o, "id"));
        }
        const int n = int(ordered.size());
        const float gap = n > 1 ? std::min(40.0f * (cw / 220), (W - float(n) * cw) / float(n - 1)) : 0;
        const float rowW = float(n) * cw + float(std::max(0, n - 1)) * gap;
        float x = std::max(0.0f, (W - rowW) / 2);
        for (const Json* m : ordered) {
            Card k{m, g, x, float(g - lo) * rowGap};
            xOf[jid(*m, "id")] = x + cw / 2;
            out.push_back(k);
            x += cw + gap;
        }
    }
    return out;
}

void drawTree(Ctx& c, Win& w, const Json& d, const ui::Rect& r) {
    const float U = c.u();
    // the cards shrink when a row holds many
    std::map<int, int> perRow;
    for (const auto& k : layout(d, r.w, r.h, 220 * U, 96 * U)) perRow[k.gen]++;
    int most = 1;
    for (const auto& [g, n] : perRow) most = std::max(most, n);
    const float cw = std::min(220 * U, (r.w - float(most - 1) * 12 * U) / float(most)), ch = 96 * U;
    const auto cards = layout(d, r.w, r.h - 30 * U, cw, ch);
    std::map<long long, const Card*> at;
    for (const auto& k : cards) at[jid(*k.m, "id")] = &k;
    // the lines: a child to its parents (an elbow), spouses side by side
    const float lt = B(c, 4);
    for (const auto& k : cards) {
        const float cx = r.x + k.x + cw / 2, top = r.y + k.y;
        for (const char* pk : {"father", "mother"}) {
            auto it = at.find(jid(*k.m, pk));
            if (it == at.end()) continue;
            const Card& p = *it->second;
            const float px = r.x + p.x + cw / 2, pb = r.y + p.y + ch, mid = (pb + top) / 2;
            c.fill(px - lt / 2, pb, lt, mid - pb, pal::fl);
            c.fill(std::min(px, cx) - lt / 2, mid - lt / 2, std::abs(px - cx) + lt, lt, pal::fl);
            c.fill(cx - lt / 2, mid, lt, top - mid, pal::fl);
            break;   // one line up is enough: the parents stand together
        }
        if (auto it = at.find(jid(*k.m, "spouse")); it != at.end() && it->second->x > k.x)
            c.fill(r.x + k.x + cw, r.y + k.y + ch / 2 - lt / 2, it->second->x - k.x - cw, lt, pal::fl);
    }
    const Json& cs = jarr(d, "candidates");
    const long long me = jid(d, "me"), heir = cs.empty() ? -1 : jid(cs[0], "id");
    const bool naming = w.data.value("naming", false);
    for (const auto& k : cards) {
        const Json& m = *k.m;
        const long long id = jid(m, "id");
        const bool alive = jflag(m, "alive"), isMe = id == me;
        const ui::Rect cr{r.x + k.x, r.y + k.y, cw, ch};
        const ui::Colour bc = isMe ? pal::acc : (naming && alive ? pal::magic : pal::fd);
        boxed(c, cr, pal::panel2, bc, B(c, 3));
        const float fs = std::min(72 * U, ch - 24 * U);
        c.fill(cr.x + 9 * U, cr.y + 9 * U, fs, fs, pal::panel);
        c.face(id, jstr(m, "name"), cr.x + 9 * U, cr.y + 9 * U, fs);
        if (!alive) c.fill(cr.x + B(c, 3), cr.y + B(c, 3), cr.w - 2 * B(c, 3), cr.h - 2 * B(c, 3), pal::panel.withAlpha(0.45f));
        const float tx = cr.x + 9 * U + fs + 10 * U, tw = cr.right() - 9 * U - tx;
        c.head(tx, cr.y + 8 * U, c.fitHead(jstr(m, "name"), tw, 18 * U), alive ? pal::text : pal::dim, 18 * U);
        std::string sub = alive ? c.L("ui2d.age", {{"n", std::to_string(int(jnum(m, "age")))}})
                                : D(c, "dead_at", {{"n", std::to_string(int(jnum(m, "age")))}});
        if (!alive && !jstr(m, "cause").empty()) sub += ", " + jstr(m, "cause");
        else if (!jstr(m, "occ").empty()) sub += " · " + jstr(m, "occ");
        const auto rows = c.wrap(sub, tw, 13 * U);
        for (std::size_t i = 0; i < rows.size() && i < 2; ++i) c.text(tx, cr.y + 32 * U + float(i) * 16 * U, rows[i], pal::dim, 13 * U);
        std::string tag;
        ui::Colour tbg = pal::fl, tfg = pal::onAcc;
        if (isMe) tag = D(c, "tag.you"), tbg = pal::acc;
        else if (id == heir && alive) tag = D(c, "tag.heir");
        else if (!alive) tag = D(c, "tag.dead"), tbg = ui::Colour(0, 0, 0, 0), tfg = pal::dim;
        if (!tag.empty()) {
            const float tgw = c.textW(tag, 11 * U) + 10 * U;
            if (tbg.a > 0) c.fill(tx, cr.bottom() - 24 * U, tgw, 17 * U, tbg);
            c.text(tx + 5 * U, cr.bottom() - 22 * U, tag, tfg, 11 * U);
        }
        if (over(c, cr) && alive && !isMe) c.fill(cr.x, cr.y, cr.w, cr.h, ui::Colour(1, 1, 1, 0.07f));
        if (clicked(c, cr) && alive && !isMe) {
            if (naming) {
                c.cmdToast({{"op", "cmd"}, {"type", "succession_name"}, {"args", {{"id", me}, {"heir", id}}}});
                w.data["naming"] = false;
                w.data["at"] = 0;
            } else if (jflag(m, "lead")) {   // LR-138: only one's own kin
                c.cmdToast({{"op", "cmd"}, {"type", "take_control"}, {"args", {{"id", id}}}});
                c.refresh();
                w.data["at"] = 0;
            } else c.toast(D(c, "not_yours"));
        }
    }
    c.text(r.x, r.bottom() - 18 * U, naming ? D(c, "naming_tip") : D(c, "tree_tip"), naming ? pal::magic : pal::dim, 14 * U);
}

void render(Ctx& c, Screens& s, Win& w, const ui::Rect& body) {
    const float U = c.u();
    const Json d = w.data.value("d", Json());
    if (!d.is_object()) {
        c.parchLines(body.x, body.y, body.w, {D(c, "none")}, 16 * U);
        return;
    }
    w.title = D(c, "house", {{"name", jstr(d, "name")}});
    // the sub line under the head: culture, faith, renown
    {
        char rn[32];
        std::snprintf(rn, sizeof rn, "%.0f", jnum(d, "renown") * 100);
        std::string sub = jstr(d, "cultureName");
        if (!jstr(d, "faithName").empty()) sub += " · " + jstr(d, "faithName");
        sub += " · " + D(c, "glory", {{"n", rn}});
        c.text(body.x, body.y + 2 * U, sub, pal::dim, 17 * U);
    }
    const float top = body.y + 30 * U;
    c.fill(body.x, top, body.w, B(c, 3), pal::fd);
    const float pw = 420 * U;
    const ui::Rect tree{body.x + 28 * U, top + 26 * U, body.w - pw - 56 * U, body.bottom() - top - 30 * U};
    drawTree(c, w, d, tree);
    // --- the right panel: the law, if the led one dies, the legacy ---
    const ui::Rect p{body.right() - pw, top + B(c, 3), pw, body.bottom() - top - B(c, 3)};
    c.fill(p.x, p.y, p.w, p.h, ui::Colour(0, 0, 0, 0.12f));
    c.fill(p.x - B(c, 3), p.y, B(c, 3), p.h, pal::fd);
    const float x = p.x + 24 * U, pw2 = pw - 40 * U;
    float y = p.y + 20 * U;
    label(c, x, y, pw2, D(c, "law_title"));
    y += 26 * U;
    const Json law = d.value("law", Json::object());
    y = wrapText(c, x, y, pw2, jstr(law, "text"), pal::text, 16 * U, 22 * U) + 10 * U;
    {
        const Json& cs = jarr(d, "candidates");
        const Json* h = cs.empty() ? nullptr : &cs[0];
        std::string line;
        if (!h) line = D(c, "no_heir");
        else {
            line = D(c, "go_on_as", {{"name", jstr(*h, "name")}, {"n", std::to_string(int(jnum(*h, "age")))}});
            if (jnum(*h, "regentYears") > 0)
                line += " " + (jstr(*h, "regentName").empty() ? D(c, "no_regent")
                                                              : D(c, "regent_line", {{"age", jstr(law, "majority")}, {"name", jstr(*h, "regentName")}}));
        }
        const auto rows = c.wrap(line, pw2 - 28 * U, 17 * U);
        const float bh = 12 * U + 22 * U + float(rows.size()) * 23 * U + 46 * U;
        boxed(c, {x, y, pw2, bh}, pal::panel2, pal::acc, B(c, 2));
        c.text(x + 14 * U, y + 12 * U, D(c, "if_dies", {{"name", upper(jstr(d, "meName"))}}), pal::acc, 12 * U);
        float ly = y + 34 * U;
        for (const auto& row : rows) c.text(x + 14 * U, ly, row, pal::text, 17 * U), ly += 23 * U;
        float bx = x + 14 * U;
        const float by = y + bh - 40 * U;
        const std::string b1 = w.data.value("naming", false) ? D(c, "naming_cancel") : D(c, "rename_heir");
        const float b1w = c.textW(b1, 14 * U) + 22 * U;
        if (flatButton(c, {bx, by, b1w, 28 * U}, b1, ui::Colour(0, 0, 0, 0), pal::text)) w.data["naming"] = !w.data.value("naming", false);
        bx += b1w + 6 * U;
        const std::string b2 = D(c, "preview");
        if (flatButton(c, {bx, by, c.textW(b2, 14 * U) + 22 * U, 28 * U}, b2, pal::bad, ui::Colour(1, 1, 1, 1))) {
            w.closing = true;
            s.open("death", Json(-1));
            return;
        }
        y += bh + 16 * U;
    }
    label(c, x, y, pw2, D(c, "legacy"));
    y += 26 * U;
    const Json lg = d.value("legacy", Json::object());
    auto row = [&](const std::string& k, const std::string& v, const ui::Colour& col) {
        c.text(x, y, k, pal::dim, 15 * U);
        const float ny = wrapText(c, x + 120 * U, y, pw2 - 120 * U, v, col, 15 * U, 20 * U);
        y = std::max(y + 22 * U, ny + 2 * U);
    };
    char pb[32];
    std::snprintf(pb, sizeof pb, "%.0f", jnum(d, "purse"));
    row(D(c, "lg.blood"), jstr(lg, "blood").empty() ? D(c, "lg.none") : jstr(lg, "blood"), pal::magic);
    row(D(c, "lg.holdings"), D(c, "lg.holdings_v", {{"seat", jstr(lg, "seat")}, {"purse", pb}, {"n", std::to_string(int(jnum(d, "alive")))}}), pal::text);
    row(D(c, "lg.feud"), jstr(lg, "feud").empty() ? D(c, "lg.none") : jstr(lg, "feud"), jstr(lg, "feud").empty() ? pal::dim : pal::bad);
    row(D(c, "lg.allies"), jstr(lg, "allies").empty() ? D(c, "lg.none") : jstr(lg, "allies"), pal::text);
    row(D(c, "lg.funeral"), jstr(lg, "funeral"), pal::text);
}

// --- the death screen ---------------------------------------------------------------------------
void fetchDeath(Ctx& c, Win& w) {
    const long long dead = w.data.value("dead", -1LL);
    if (dead >= 0) w.data["d"] = c.get(withGov("/api/dynasty/death?dead=" + std::to_string(dead)));
    else {   // a preview: were the led one to die now
        const Json y = c.get(withGov("/api/dynasty"));
        Json d;
        if (y.is_object()) {
            const long long me = jid(y, "me");
            Json m = Json::object();
            for (const auto& x : jarr(y, "members"))
                if (jid(x, "id") == me) m = x;
            d["dead"] = {{"id", me}, {"name", jstr(y, "meName")}, {"age", int(jnum(m, "age"))}, {"cause", ""}, {"role", jstr(m, "occ")}};
            d["law"] = y.value("law", Json::object());
            d["candidates"] = y.value("candidates", Json::array());
            d["deeds"] = Json::array();
            d["era"] = "";
            d["preview"] = true;
        }
        w.data["d"] = d;
    }
    w.data["at"] = now();
}

void renderDeath(Ctx& c, Win& w, const ui::Rect& S) {
    const float U = c.u();
    const Json d = w.data.value("d", Json());
    c.fill(S.x, S.y, S.w, S.h, pal::hex("#0b0908"));
    // a warm glow above the middle
    for (int k = 0; k < 6; ++k) {
        const float rw = S.w * (0.25f + 0.08f * float(k)), rh = S.h * (0.18f + 0.06f * float(k));
        c.fill(S.x + (S.w - rw) / 2, S.y + S.h * 0.3f - rh / 2, rw, rh, ui::Colour(1.0f, 0.55f, 0.24f, 0.018f));
    }
    const lr::client2d::Theme2d& th = c.theme();
    const float ornK = std::max(1.0f, std::round(float(th.ornamentScale) * U));
    const float oh = th.ornamentH() > 0 ? float(th.ornamentH()) * ornK : 0;
    if (oh > 0) {
        c.ornament(S.x, S.y, S.w);
        c.ornament(S.x, S.bottom() - oh, S.w);
    }
    const ui::Colour light = pal::hex("#efe6d4"), soft = pal::hex("#c8b89e"), grey = pal::hex("#a8998a");
    if (!d.is_object()) return;
    const bool preview = jflag(d, "preview");
    {
        const std::string cl = "X [ESC]";
        const ui::Rect cr{S.right() - 40 * U - c.textW(cl, 15 * U), S.y + oh + 20 * U, c.textW(cl, 15 * U) + 16 * U, 26 * U};
        c.text(cr.x + 8 * U, cr.y + 4 * U, cl, grey, 15 * U);
        if (clicked(c, cr)) w.closing = true;
    }
    const Json dead = d.value("dead", Json::object());
    float y = S.y + oh + 60 * U;
    const float cx = S.x + S.w / 2;
    const std::string era = preview ? D(c, "preview_era") : jstr(d, "era");
    c.textC(cx, y, upper(era), grey, 16 * U);
    y += 30 * U;
    const std::string nm = jstr(dead, "name");
    float nsz = 96 * U;
    if (const float nw = c.headW(nm, nsz); nw > S.w - 80 * U) nsz *= (S.w - 80 * U) / nw;
    c.head(cx - c.headW(nm, nsz) / 2, y, nm, light, nsz);
    y += nsz + 12 * U;
    std::string ep = jstr(dead, "role");
    ep += (ep.empty() ? "" : " · ") + c.L("ui2d.age", {{"n", std::to_string(int(jnum(dead, "age")))}});
    c.textC(cx, y, ep, soft, 26 * U);
    y += 44 * U;
    if (!jstr(dead, "cause").empty()) {
        c.textC(cx, y, D(c, "died_of", {{"cause", jstr(dead, "cause")}}), light, 30 * U);
        y += 46 * U;
    } else if (preview) {
        c.textC(cx, y, D(c, "preview_line"), light, 26 * U);
        y += 46 * U;
    }
    // the deeds of the life
    const Json& deeds = jarr(d, "deeds");
    if (!deeds.empty()) {
        const float dw = 180 * U, total = dw * float(deeds.size());
        float dx = cx - total / 2;
        for (const auto& e : deeds) {
            c.textC(dx + dw / 2, y, std::to_string(int(jnum(e, "v"))), pal::acc, 28 * U);
            c.textC(dx + dw / 2, y + 36 * U, jstr(e, "n"), soft, 20 * U);
            dx += dw;
        }
        y += 74 * U;
    }
    const Json law = d.value("law", Json::object());
    if (!jstr(law, "funeral").empty()) c.textC(cx, y, jstr(law, "funeral"), grey, 20 * U), y += 50 * U;
    c.textC(cx, y, D(c, "whose_hearth"), pal::acc, 16 * U);
    y += 40 * U;
    // the candidates: three at most, the law's first
    const Json& cs = jarr(d, "candidates");
    const int n = std::min<int>(3, int(cs.size()));
    if (n == 0) {
        c.textC(cx, y + 20 * U, D(c, "no_heir"), light, 24 * U);
        return;
    }
    const float kw = std::min(420 * U, (S.w - 80 * U - float(n - 1) * 24 * U) / float(n)), gap = 24 * U;
    const float kh = std::min(S.bottom() - oh - 30 * U - y, 380 * U);   // LR-197: room for a thick frame
    float kx = cx - (float(n) * kw + float(n - 1) * gap) / 2;
    const Json chosen = d.value("chosen", Json());
    for (int i = 0; i < n; ++i) {
        const Json& h = cs[std::size_t(i)];
        const std::string st = jstr(h, "standing");
        const bool law1 = st == "law", custom = st == "custom";
        const ui::Rect kr{kx, y, kw, kh};
        if (law1) c.fill(kr.x - 4 * U, kr.y - 4 * U, kr.w + 8 * U, kr.h + 8 * U, pal::acc);
        c.panel(kr);
        // LR-197: inside the culture's frame however thick it is drawn
        const float in = std::max(20 * U, c.frameIn(kr) + 8 * U);
        const float px = kr.x + in, py = kr.y + in;
        c.fill(px, py, 84 * U, 84 * U, pal::fd);
        c.fill(px + B(c, 3), py + B(c, 3), 84 * U - 2 * B(c, 3), 84 * U - 2 * B(c, 3), pal::panel2);
        c.face(jid(h, "id"), jstr(h, "name"), px + B(c, 3), py + B(c, 3), 84 * U - 2 * B(c, 3));
        const float tx = px + 98 * U, tw = kr.right() - in - tx;
        c.head(tx, py, c.fitHead(jstr(h, "name"), tw, 30 * U), pal::text, 30 * U);
        std::string sub = c.L("ui2d.age", {{"n", std::to_string(int(jnum(h, "age")))}});
        if (!jstr(h, "kin").empty()) sub += " · " + jstr(h, "kin");
        c.text(tx, py + 36 * U, c.fit(sub, tw, 16 * U), pal::dim, 16 * U);
        const std::string tag = upper(jstr(h, "standingName"));
        const float tgw = c.textW(tag, 12 * U) + 14 * U;
        c.fill(tx, py + 60 * U, tgw, 20 * U, law1 ? pal::acc : custom ? pal::bad : pal::panel2);
        c.text(tx + 7 * U, py + 63 * U, tag, law1 ? pal::onAcc : custom ? ui::Colour(1, 1, 1, 1) : pal::text, 12 * U);
        float ly = py + 100 * U;
        for (const auto& pt : jarr(h, "points")) {
            if (ly > kr.bottom() - in - 66 * U) break;
            const std::string m = jstr(pt, "m") == "*" ? "+" : jstr(pt, "m");
            c.text(px, ly, c.fit(m + " " + jstr(pt, "text"), kr.w - 2 * in, 16 * U), toneOf(jstr(pt, "tone")), 16 * U);
            ly += 22 * U;
        }
        // the act: go on as the heir, call the kin council, or go against the custom
        const bool led = jflag(h, "led");
        std::string bt = law1 || led ? D(c, "go_on", {{"name", jstr(h, "name")}}) : custom ? D(c, "against_custom") : D(c, "call_council");
        if (chosen.is_number()) bt = chosen.get<long long>() == jid(h, "id") ? D(c, "chosen") : "-";
        const ui::Rect br{kr.x + in, kr.bottom() - in - 46 * U, kr.w - 2 * in, 44 * U};
        if (flatButton(c, br, bt, law1 ? pal::acc : pal::panel2, law1 ? pal::onAcc : pal::text, 19)) {
            if (preview) c.toast(D(c, "preview_note"));
            else if (!chosen.is_number()) {
                const Json r = c.cmd({{"op", "cmd"},
                                      {"type", "succession_take"},
                                      {"args", {{"id", jid(h, "id")}, {"from", jid(dead, "id")}, {"gov", gov()}}}});
                const std::string res = jstr(r, "result");
                if (res.empty() || res == "ok") {
                    c.refresh();
                    w.closing = true;
                } else c.toast(jstr(r, "text").empty() ? res : jstr(r, "text"));
                fetchDeath(c, w);
                return;
            }
        }
        kx += kw + gap;
    }
}

} // namespace

void openDynasty(Ctx& c, Screens& s) {
    auto w = std::make_unique<Win>();
    w->id = "dynasty";
    w->title = c.L("ui2d.screen.dynasty");
    w->place = {210, 120, 1500, 840};   // LR-188: the design's place (Dynasty.dc.html)
    w->data = {{"d", c.get(withGov("/api/dynasty"))}, {"at", now()}, {"naming", false}};
    w->render = [&s](Ctx& c, Win& w, const ui::Rect& body) { render(c, s, w, body); };
    w->onPoll = [](Ctx& c, Win& w) {
        if (now() - jnum(w.data, "at") > 2500) {
            w.data["d"] = c.get(withGov("/api/dynasty"));
            w.data["at"] = now();
        }
    };
    s.push(std::move(w));
}

void openDeath(Ctx& c, Screens& s, long long dead) {
    auto w = std::make_unique<Win>();
    w->id = "death";
    w->title = D(c, "whose_hearth");
    w->bare = true;
    w->data = {{"dead", dead}};
    fetchDeath(c, *w);
    w->render = [](Ctx& c, Win& w, const ui::Rect& body) { renderDeath(c, w, body); };
    w->onPoll = [](Ctx& c, Win& w) {
        if (now() - jnum(w.data, "at") > 3000) fetchDeath(c, w);
    };
    s.push(std::move(w));
}

} // namespace game2d

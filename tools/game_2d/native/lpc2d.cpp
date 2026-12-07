// LR-175: LPC people restyled into the pilot sheet's look. See lpc2d.hpp; the reference in
// Python is tools/game_2d/lpc_sheet.py and both must stay pixel-equal (lpc2d_check).
#include "native/lpc2d.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <set>

namespace game2d {
namespace {

using Json = nlohmann::json;

struct Rgb { int r = 0, g = 0, b = 0; };
int cl(double v) { return std::clamp(int(std::floor(v + 0.5)), 0, 255); }
Rgb rgbOf(Rgba c) { return {int((c >> 16) & 255), int((c >> 8) & 255), int(c & 255)}; }
Rgba packA(Rgb c, int a) { return (Rgba(a) << 24) | (Rgba(c.r) << 16) | (Rgba(c.g) << 8) | Rgba(c.b); }
Rgb sh(Rgb c, double f) {
    auto o = [f](int v) { return f < 1 ? cl(v * f) : cl(v + (255 - v) * (f - 1)); };
    return {o(c.r), o(c.g), o(c.b)};
}
Rgb cool(Rgb c) { return {cl(c.r * 0.95), cl(c.g * 0.97), cl(c.b * 1.07)}; }
Rgb warm(Rgb c) { return {cl(c.r * 1.04), cl(c.g * 1.0), cl(c.b * 0.94)}; }
double lum(Rgb c) { return 0.299 * c.r + 0.587 * c.g + 0.114 * c.b; }
Rgba rgbKey(Rgba c) { return c & 0xffffffu; }

Json& store() { static Json d = Json::object(); return d; }
const Json& D() { return store(); }
const Json& sub(const Json& j, const char* k) {
    static const Json none = Json::object();
    return j.is_object() && j.contains(k) ? j[k] : none;
}
LpcLoader& loader() { static LpcLoader l; return l; }

struct Caches {
    std::map<std::string, std::shared_ptr<LpcImage>> raw;      // file -> image (null: none)
    std::map<std::string, std::shared_ptr<LpcSheet>> styled;   // file|base|iris|skin -> sheet
    std::map<std::string, bool> covers;
    std::map<std::string, bool> plays;   // LR-233: spec key | move -> every layer has the move's sheet
};
Caches& caches() { static Caches c; return c; }

const LpcImage* rawImage(const std::string& file) {
    auto& raw = caches().raw;
    auto it = raw.find(file);
    if (it == raw.end()) {
        auto img = std::make_shared<LpcImage>();
        if (!loader() || !loader()(file, *img) || img->w <= 0 || img->h <= 0 || img->px.size() != std::size_t(img->w * img->h)) img.reset();
        it = raw.emplace(file, img).first;
    }
    return it->second.get();
}

double tone(const char* k, double def) { return sub(D(), "tones").value(k, def); }

// The person's colours: lpc2d.json colours, figures2d.json colours, the people's skin, hair and
// eyes, then the people's, the outfit's and the culture's tables and the dye (as figure2d.cpp).
using Colours = std::map<std::string, Rgb>;
const Json* pick(const Json& list, long long k) {
    if (!list.is_array() || list.empty()) return nullptr;
    const long long n = (long long)list.size();
    return &list[std::size_t(((k % n) + n) % n)];
}
std::string pickStr(const Json& list, long long k) {
    const Json* p = pick(list, k);
    return p && p->is_string() ? p->get<std::string>() : std::string();
}
Rgb hexRgb(const std::string& s) { return rgbOf(parseHex(s)); }
Colours coloursOf(const FigureSpec& spec, const Json& P) {
    const Json& F = figureData();
    Colours C;
    const int v = spec.v;
    auto table = [&](const Json& t) {
        for (const auto& [k, c] : t.items()) {
            if (c.is_array()) { const std::string s = pickStr(c, v); if (!s.empty()) C[k] = hexRgb(s); }
            else if (c.is_string()) C[k] = hexRgb(c.get<std::string>());
        }
    };
    table(sub(F, "colours"));
    table(sub(D(), "colours"));
    auto fromList = [&](const Json& list, long long k, const char* def) { const std::string c = pickStr(list, k); return hexRgb(c.empty() ? def : c); };
    C["skin"] = !spec.skin.empty() ? hexRgb(spec.skin) : fromList(sub(P, "skins"), v, "#d09a70");
    C["hair"] = !spec.hairColour.empty() ? hexRgb(spec.hairColour) : fromList(sub(P, "hairs"), v + 1, "#3a2418");
    C["iris"] = fromList(sub(P, "irises"), v, "#4a3a2a");
    // LR-176: the fur of a satyr, the coat of a centaur (figures2d.json fur, coats)
    if (const std::string fur = pickStr(sub(P, "fur"), v); !fur.empty()) C["fur"] = hexRgb(fur);
    if (const Json* co = pick(sub(P, "coats"), v); co && co->is_array() && co->size() >= 2 && (*co)[0].is_string() && (*co)[1].is_string())
        C["coat"] = hexRgb((*co)[0].get<std::string>()), C["coat_d"] = hexRgb((*co)[1].get<std::string>());
    table(sub(P, "colours"));
    const Json& outfits = sub(F, "outfits");
    const Json* Op = !spec.outfit.empty() && outfits.contains(spec.outfit) ? &outfits[spec.outfit] : nullptr;
    if (Op) table(sub(*Op, "colours"));
    const Json& cultures = sub(F, "cultures");
    if (!spec.culture.empty() && cultures.contains(spec.culture)) table(sub(cultures[spec.culture], "colours"));
    if (!spec.dye.empty() && Op && sub(*Op, "dye").is_string() && !(*Op)["dye"].get<std::string>().empty()) C[(*Op)["dye"].get<std::string>()] = hexRgb(spec.dye);
    return C;
}
// "#hex" | name | "name*k"; an unknown name: colours.fallback
Rgb colourRef(const std::string& ref, const Colours& C) {
    if (!ref.empty() && ref[0] == '#') return hexRgb(ref);
    std::string name = ref;
    double k = 1;
    if (const auto star = ref.find('*'); star != std::string::npos) {
        name = ref.substr(0, star);
        k = std::atof(ref.c_str() + star + 1);
    }
    Rgb c;
    if (const auto it = C.find(name); it != C.end()) c = it->second;
    else if (const auto fb = C.find("fallback"); fb != C.end()) c = fb->second;
    else c = {230, 220, 196};
    return k == 1 ? c : sh(c, k);
}

// What a person is made of: layers in draw order with their colours.
struct Part {
    std::string layer;
    Rgb colour;
    int z = 0;
    std::size_t order = 0;
};
struct Plan {
    bool ok = false;
    std::string body;   // m | f | c
    std::vector<Part> parts;
    Rgb iris;
    std::set<std::string> free;   // LR-176: layers the people's clip mask leaves whole (wear, the tool)
    const Json* people = nullptr; // lpc2d.json peoples[..] of an adult (a child: none of its extras)
};
const LpcImage* rawImage(const std::string& file);
std::string fileOf(const std::string& layer, const std::string& body, const std::string& anim);
std::string aliasOf(const char* table, const std::string& s) {
    const Json& v = sub(sub(figureData(), table), s.c_str());
    return v.is_string() ? v.get<std::string>() : s;
}
// LR-183: lpc2d.json gen[kind][name][body] ([[layer, colour]]) when its first layer's walk sheet loads.
const Json* genList(const char* kind, const std::string& name, const std::string& body) {
    const Json& g = sub(sub(sub(sub(D(), "gen"), kind), name.c_str()), body.c_str());
    if (!g.is_array() || g.empty() || !g[0].is_array() || g[0].empty() || !g[0][0].is_string()) return nullptr;
    const std::string f = fileOf(g[0][0].get<std::string>(), body, "walk");
    return !f.empty() && rawImage(f) ? &g : nullptr;
}
Plan planOf(const FigureSpec& spec) {
    Plan pl;
    if (!lpcOn() || !figuresOn()) return pl;
    const Json& lp = sub(D(), "peoples");
    if (!lp.contains(spec.people)) return pl;
    const Json& F = figureData();
    const Json& P = sub(sub(F, "peoples"), spec.people.c_str());
    const std::string psex = P.value("sex", std::string());
    const bool fem = psex == "f" ? true : psex == "m" ? false : spec.fem;
    const std::string mf = fem ? "f" : "m";
    pl.body = spec.child ? "c" : mf;
    const Json& pp = lp[spec.people];
    if (spec.child && pp.value("adult_only", false)) return pl;   // LR-176: the child keeps the old figure
    if (!spec.child) pl.people = &pp;
    std::set<std::string> drop;
    if (!spec.child) for (const auto& d : sub(pp, "drop")) if (d.is_string()) drop.insert(d.get<std::string>());
    const std::string head = spec.child ? std::string() : pp.value("head", std::string());
    const Colours C = coloursOf(spec, P);
    pl.iris = C.count("iris") ? C.at("iris") : Rgb{74, 58, 42};
    const Json& layers = sub(D(), "layers");
    std::size_t order = 0;
    auto add = [&](const std::string& layerIn, const std::string& colour) {
        const std::string layer = layerIn == "head" && !head.empty() ? head : layerIn;
        if (drop.count(layer) || !layers.contains(layer)) return;
        const Json& L = layers[layer];
        if (!sub(L, "paths").contains(pl.body)) return;   // no such part for this body: left out
        pl.parts.push_back({layer, colourRef(colour, C), L.value("z", 50), order++});
    };
    auto addList = [&](const Json& list) {
        if (!list.is_array()) return;
        for (const auto& e : list)
            if (e.is_array() && e.size() >= 2 && e[0].is_string() && e[1].is_string() && (e.size() < 3 || spec.hide))   // a third "hide": worn only with nudity hidden
                add(e[0].get<std::string>(), e[1].get<std::string>());
    };
    for (const auto& b : sub(D(), "base")) if (b.is_string()) add(b.get<std::string>(), "skin");
    for (const auto& b : sub(lp[spec.people], "add")) if (b.is_string()) add(b.get<std::string>(), "skin");
    // the hair (the style as figure2d picks it) and the beard
    if (spec.child) {
        for (const auto& h : sub(sub(D(), "child_hairs"), mf.c_str())) if (h.is_string()) add(h.get<std::string>(), "hair");
    } else {
        std::string hair = spec.hair;
        if (hair.empty()) hair = pickStr(sub(P, fem ? "hair_f" : "hair_m"), spec.v);
        if (hair.empty()) hair = fem ? "long" : "short";
        hair = aliasOf("hair_alias", hair);
        const Json& hairs = sub(D(), "hairs");
        const Json& hl = hairs.contains(hair) ? hairs[hair] : sub(hairs, fem ? "long" : "short");
        for (const auto& h : hl) if (h.is_string()) add(h.get<std::string>(), "hair");
        if (!fem) {
            std::string beard = spec.beard;
            if (beard.empty()) beard = pickStr(sub(P, "beards"), (long long)spec.v * 7 + 3);
            if (beard.empty()) beard = "none";
            beard = aliasOf("beard_alias", beard);
            for (const auto& b : sub(sub(D(), "beards"), beard.c_str())) if (b.is_string()) add(b.get<std::string>(), "hair");
        }
    }
    // the clothes: a child's, nothing on (bare), or the outfit's
    if (spec.child) addList(sub(sub(D(), "child_outfit"), mf.c_str()));
    else if (spec.outfit.empty()) addList(sub(sub(D(), "bare"), mf.c_str()));
    else {
        const Json& outfits = sub(D(), "outfits");
        if (!outfits.contains(spec.outfit)) return pl;   // an outfit LPC can't dress: the old figure
        if (const Json* g = genList("outfits", spec.outfit, mf)) {   // LR-183: codex's outfit over the underwear
            addList(sub(sub(D(), "bare"), mf.c_str()));
            addList(*g);
        } else addList(sub(outfits[spec.outfit], mf.c_str()));
    }
    if (!spec.child) {   // LR-176: what the people always wears, and the tool in the hand when its sheets are there
        drop.clear();
        for (const auto& e : sub(pp, "wear"))
            if (e.is_array() && e.size() >= 2 && e[0].is_string() && e[1].is_string()) add(e[0].get<std::string>(), e[1].get<std::string>()), pl.free.insert(e[0].get<std::string>());
        if (!spec.tool.empty())
            for (const auto& e : [&]() -> const Json& {
                     const Json* g = genList("tools", spec.tool, pl.body);
                     return g ? *g : sub(sub(D(), "tools"), spec.tool.c_str());
                 }()) {
                if (!(e.is_array() && e.size() >= 2 && e[0].is_string() && e[1].is_string())) continue;
                const std::string l = e[0].get<std::string>(), f = fileOf(l, pl.body, "walk");
                if (!f.empty() && rawImage(f)) add(l, e[1].get<std::string>()), pl.free.insert(l);
            }
    }
    std::stable_sort(pl.parts.begin(), pl.parts.end(), [](const Part& a, const Part& b) { return a.z != b.z ? a.z < b.z : a.order < b.order; });
    pl.ok = true;
    return pl;
}

std::string fileOf(const std::string& layer, const std::string& body, const std::string& anim) {
    const Json& p = sub(sub(sub(sub(D(), "layers"), layer.c_str()), "paths"), body.c_str());
    return p.is_object() && p.contains(anim) && p[anim].is_string() ? p[anim].get<std::string>() : std::string();
}
std::string hexKey(Rgb c) {
    char b[8];
    std::snprintf(b, sizeof b, "%02x%02x%02x", c.r, c.g, c.b);
    return b;
}
std::vector<Rgba> paletteOf(const LpcImage& img) {
    std::set<Rgba> s;
    for (Rgba p : img.px) if ((p >> 24) != 0) s.insert(rgbKey(p));
    return {s.begin(), s.end()};
}
const LpcSheet* styled(const Part& part, const std::string& body, const std::string& anim, Rgb iris) {
    const std::string file = fileOf(part.layer, body, anim);
    if (file.empty()) return nullptr;
    const LpcImage* img = rawImage(file);
    if (!img) return nullptr;
    const bool eyes = sub(sub(D(), "layers"), part.layer.c_str()).value("eyes", false);
    std::string skinFile;
    if (eyes) skinFile = fileOf("body", body, anim);
    const std::string key = file + '|' + hexKey(part.colour) + '|' + (eyes ? hexKey(iris) + skinFile : std::string());
    auto& st = caches().styled;
    if (const auto it = st.find(key); it != st.end()) return it->second.get();
    std::vector<Rgba> skin;
    if (eyes) if (const LpcImage* b = rawImage(skinFile)) skin = paletteOf(*b);
    auto s = std::make_shared<LpcSheet>(lpcRestyle(*img, packA(part.colour, 255), eyes ? &skin : nullptr, packA(iris, 255)));
    return st.emplace(key, s).first->second.get();
}

} // namespace

LpcSheet lpcRestyle(const LpcImage& src, Rgba baseC, const std::vector<Rgba>* skin, Rgba irisC) {
    LpcSheet out;
    out.w = src.w, out.h = src.h;
    out.px.assign(src.px.size(), 0);
    out.outline.assign(src.px.size(), 0);
    std::set<Rgba> all;
    for (Rgba p : src.px) if ((p >> 24) != 0) all.insert(rgbKey(p));
    std::vector<Rgba> cols(all.begin(), all.end());
    auto byLum = [](Rgba a, Rgba b) { const double la = lum(rgbOf(a)), lb = lum(rgbOf(b)); return la != lb ? la < lb : a < b; };
    std::sort(cols.begin(), cols.end(), byLum);
    std::map<Rgba, Rgb> map;
    std::set<Rgba> outline;
    if (skin) {   // the head: what isn't skin is the eyes
        const Rgb ir = rgbOf(irisC);
        std::vector<Rgba> rest;
        for (Rgba c : cols) {
            if (std::binary_search(skin->begin(), skin->end(), c)) { rest.push_back(c); continue; }
            const double l = lum(rgbOf(c));
            map[c] = l > 200 ? Rgb{244, 239, 230} : l > 90 ? ir : sh(ir, 0.55);
        }
        cols = rest;
    }
    const Rgb B = rgbOf(baseC);
    const Rgb R[4] = {cool(sh(B, tone("dark", 0.5))), cool(sh(B, tone("shade", 0.76))), B, warm(sh(B, tone("light", 1.32)))};
    const double lim = D().value("outline_luma", 48.0);
    std::vector<Rgba> inner;
    for (Rgba c : cols) if (lum(rgbOf(c)) >= lim) inner.push_back(c);
    if (inner.empty()) inner = cols;
    const int nt = inner.size() >= 4 ? 4 : 3;
    const Rgb* tones = nt == 4 ? R : R + 1;
    const int n = int(inner.size());
    for (int i = 0; i < n; ++i) {
        const int k = n > 1 ? std::min(nt - 1, i * nt / n) : nt - 2;
        map[inner[std::size_t(i)]] = tones[k];
    }
    for (Rgba c : cols) if (!map.count(c)) outline.insert(c);
    for (std::size_t i = 0; i < src.px.size(); ++i) {
        const Rgba p = src.px[i];
        const int a = int(p >> 24);
        if (a == 0) continue;
        const Rgba k = rgbKey(p);
        if (outline.count(k)) out.outline[i] = 1, out.px[i] = packA({0, 0, 0}, a);
        else out.px[i] = packA(map[k], a);
    }
    return out;
}

void setLpcData(const nlohmann::json& d) {
    store() = d.is_object() && d.contains("layers") ? d : Json::object();
    caches() = Caches{};
}
const nlohmann::json& lpcData() { return D(); }
void setLpcLoader(LpcLoader l) {
    loader() = std::move(l);
    caches() = Caches{};
}
bool lpcOn() { return D().contains("layers") && D().value("enabled", true) && bool(loader()); }

LpcPlace lpcPlace(const FigureSpec& spec) {
    LpcPlace p = lpcPlace();
    const Json& lp = sub(D(), "peoples");
    if (spec.child || !lp.contains(spec.people)) return p;
    const Json& pp = lp[spec.people];
    const Json& t = sub(pp, "t");
    p.sx = float(t.value("sx", 1.0)), p.sy = float(t.value("sy", 1.0));
    if (const int ff = pp.value("frame", p.frame); ff != p.frame) {
        p.frame = ff;
        if (const Json& at = sub(sub(pp, "at"), "S"); at.is_array() && at.size() >= 2) p.portX += at[0].get<int>(), p.portY += at[1].get<int>();
        if (const Json& a = sub(pp, "anchor"); a.is_array() && a.size() >= 2) p.ax = a[0].get<float>(), p.ay = a[1].get<float>();
    } else if (const double ks = t.value("body_sy", 1.0); ks != 1)
        p.portY += int(std::floor((p.ay + 1 - 33) * (1 - ks) + 0.5));
    return p;
}

LpcPlace lpcPlace() {
    LpcPlace p;
    p.frame = D().value("frame", 64);
    if (const Json& a = sub(D(), "anchor"); a.is_array() && a.size() >= 2) p.ax = a[0].get<float>(), p.ay = a[1].get<float>();
    p.worldPx = D().value("world_px_per_art_px", 1.0 / 3.0);
    if (const Json& q = sub(D(), "portrait"); q.is_array() && q.size() >= 3) p.portX = q[0].get<int>(), p.portY = q[1].get<int>(), p.portSize = q[2].get<int>();
    return p;
}

bool lpcCovers(const FigureSpec& spec) {
    if (!lpcOn()) return false;
    const std::string key = spec.key();
    auto& cv = caches().covers;
    if (const auto it = cv.find(key); it != cv.end()) return it->second;
    const Plan pl = planOf(spec);
    bool ok = pl.ok && !pl.parts.empty();
    const std::string anim = sub(sub(sub(D(), "poses"), "stand"), "anim").is_string() ? D()["poses"]["stand"]["anim"].get<std::string>() : "walk";
    for (const Part& p : pl.parts)
        if (ok && !styled(p, pl.body, anim, pl.iris)) {
            ok = false;
            // LR-203: a missing sheet (own/ of lpc_own.py, gen/ of char_art/build.py) silently gave the old figure:
            // say it once per layer, so a copy whose assets_local/lpc was never rebuilt is seen at once
            static std::set<std::string> told;
            if (told.insert(p.layer + "/" + pl.body).second)
                std::fprintf(stderr, "lpc2d: '%s' (%s) not loaded, %s keeps the old figure: run python tools/game_2d/lpc_fetch.py\n",
                             p.layer.c_str(), pl.body.c_str(), spec.people.c_str());
        }
    return cv.emplace(key, ok).first->second;
}

bool lpcPlays(const FigureSpec& spec, const std::string& act) {
    if (!lpcCovers(spec)) return false;
    const std::string key = spec.key() + '|' + act;
    auto& pc = caches().plays;
    if (const auto it = pc.find(key); it != pc.end()) return it->second;
    const Json& ps = sub(sub(D(), "poses"), act.c_str());
    bool ok = ps.is_object();
    if (ok) {
        const std::string anim = ps.value("anim", std::string("walk"));
        const Plan pl = planOf(spec);
        for (const Part& p : pl.parts)
            if (!styled(p, pl.body, anim, pl.iris)) { ok = false; break; }
    }
    return pc.emplace(key, ok).first->second;
}

int lpcMoveFrame(const std::string& act, double u, double strikeU) {
    const Json& ps = sub(sub(D(), "poses"), act.c_str());
    const Json& fr = sub(ps, "frames");
    const int n = fr.is_array() ? int(fr.size()) : 0;
    if (n <= 1) return 0;
    const int h = std::clamp(ps.value("hit", n - 1), 0, n - 1);
    u = std::clamp(u, 0.0, 1.0);
    strikeU = std::clamp(strikeU, 0.01, 0.99);
    if (u < strikeU) return std::min(h, int(std::floor(u / strikeU * h)));
    return std::min(n - 1, h + int(std::floor((u - strikeU) / (1 - strikeU) * (n - h))));
}

std::string lpcWorkMove(const std::string& actId) {
    if (actId.empty()) return {};
    for (const Json& m : sub(D(), "work_moves"))
        if (m.is_array() && m.size() >= 2 && m[0].is_string() && m[1].is_string() &&
            actId.find(m[0].get<std::string>()) != std::string::npos)
            return m[1].get<std::string>();
    return {};
}

Pixels lpcPixels(const FigureSpec& spec, char side, const PawnPose& pose) {
    Pixels out;
    if (!lpcCovers(spec)) return out;
    const Plan pl = planOf(spec);
    int F = D().value("frame", 64);
    // the pose: a named move (LR-233: fights, work by its act), walking by the step, at work the blow by the swing,
    // else standing. A layer without the move's sheet draws the pose's "standin" (a still frame) if it has one, else
    // the whole figure takes the pose's "fallback" move (at last: stand).
    const Json& poses = sub(D(), "poses");
    const Json& rows = sub(D(), "rows");
    const int sideRow = rows.value(std::string(1, side), side == 'N' ? 0 : side == 'W' ? 1 : side == 'E' ? 3 : 2);
    std::string name;
    int idx = 0;
    if (!pose.act.empty() && poses.contains(pose.act)) name = pose.act, idx = pose.frame;
    else if (pose.step >= 0) name = "walk", idx = pose.step;
    else if (pose.work) name = "work", idx = pose.swing;
    else name = "stand";
    std::string anim;
    int frame = 0, row = sideRow;
    std::vector<const LpcSheet*> sheets;
    std::vector<int> pFrame, pRow;
    for (int hop = 0; hop < 6; ++hop) {
        const Json& ps = sub(poses, name.c_str());
        anim = ps.value("anim", std::string("walk"));
        const Json& fr = sub(ps, "frames");
        frame = fr.is_array() && !fr.empty() ? fr[std::size_t(std::max(0, idx) % int(fr.size()))].get<int>() : 0;
        row = ps.contains("row") && ps["row"].is_number_integer() ? ps["row"].get<int>() : sideRow;
        const Json& si = sub(ps, "standin");
        const std::string sAnim = si.value("anim", std::string());
        const int sFrame = si.value("frame", 0);
        sheets.clear(), pFrame.clear(), pRow.clear();
        bool ok = true;
        for (const Part& p : pl.parts) {
            const LpcSheet* sh = styled(p, pl.body, anim, pl.iris);
            int f = frame, r = row;
            if (!sh && !sAnim.empty()) sh = styled(p, pl.body, sAnim, pl.iris), f = sFrame, r = sideRow;
            if (!sh) { ok = false; break; }
            sheets.push_back(sh), pFrame.push_back(f), pRow.push_back(r);
        }
        if (ok) break;
        sheets.clear();
        if (name == "stand") return out;
        const std::string fb = ps.value("fallback", std::string("stand"));
        name = poses.contains(fb) ? fb : "stand";
    }
    if (sheets.empty()) return out;
    // LR-176: a people with a bigger picture (a centaur: 96) puts the human frame into it at `at` (+ the gait's bob)
    static const Json noPeople = Json::object();
    const Json& pp = pl.people ? *pl.people : noPeople;
    const int HF = F;
    const int FF = pp.value("frame", HF);
    int atX = 0, atY = 0;
    if (FF != HF) {
        const Json& at = sub(sub(pp, "at"), std::string(1, side).c_str());
        if (at.is_array() && at.size() >= 2) atX = at[0].get<int>(), atY = at[1].get<int>();
        const Json& bl = sub(sub(sub(pp, "bob"), anim.c_str()), std::string(1, side).c_str());
        if (bl.is_array() && std::size_t(frame) < bl.size()) atY += bl[std::size_t(frame)].get<int>();
    }
    std::vector<std::uint8_t> clip;   // the people's mask: what is wiped from the human layers
    if (const std::string cl_ = pp.value("clip", std::string()); !cl_.empty())
        if (const std::string cf = fileOf(cl_, pl.body, anim); !cf.empty())
            if (const LpcImage* ci = rawImage(cf); ci && frame * HF + HF <= ci->w && row * HF + HF <= ci->h) {
                clip.assign(std::size_t(HF * HF), 0);
                for (int y = 0; y < HF; ++y)
                    for (int x = 0; x < HF; ++x) clip[std::size_t(y * HF + x)] = (ci->px[std::size_t((row * HF + y) * ci->w + frame * HF + x)] >> 24) != 0;
            }
    F = FF;
    out.size = F;
    out.px.assign(std::size_t(F * F), 0);
    std::vector<std::uint8_t> line(std::size_t(F * F), 0);
    for (std::size_t pi = 0; pi < sheets.size(); ++pi) {
        const LpcSheet* s = sheets[pi];
        const std::string& layer = pl.parts[pi].layer;
        const int lf = sub(sub(D(), "layers"), layer.c_str()).value("frame", HF);
        const int x0 = pFrame[pi] * lf, y0 = pRow[pi] * lf;
        if (x0 + lf > s->w || y0 + lf > s->h) continue;   // the sheet is shorter: the part is left out
        const int ox = lf == F ? 0 : atX, oy = lf == F ? 0 : atY;
        const bool cut = !clip.empty() && lf == HF && !pl.free.count(layer);
        for (int y = 0; y < lf; ++y) {
            const int ty = y + oy;
            if (ty < 0 || ty >= F) continue;
            for (int x = 0; x < lf; ++x) {
                const int tx = x + ox;
                if (tx < 0 || tx >= F) continue;
                if (cut && clip[std::size_t(y * lf + x)]) continue;
                const std::size_t si = std::size_t((y0 + y) * s->w + x0 + x), di = std::size_t(ty * F + tx);
                const Rgba p = s->px[si];
                const int sa = int(p >> 24);
                if (sa == 0) continue;
                line[di] = s->outline[si];
                const Rgba d = out.px[di];
                const int da = int(d >> 24);
                if (sa == 255 || da == 0) { out.px[di] = p; continue; }
                // "over" for the few half-clear pixels
                const double a = sa + da * (255 - sa) / 255.0;
                const Rgb sc = rgbOf(p), dc = rgbOf(d);
                auto mix = [&](int s1, int d1) { return cl((s1 * sa + d1 * da * (255 - sa) / 255.0) / a); };
                out.px[di] = packA({mix(sc.r, dc.r), mix(sc.g, dc.g), mix(sc.b, dc.b)}, cl(a));
            }
        }
    }
    // the outline takes the darkened colour of the part next to it (most often seen, first by order)
    const double k = D().value("outline_k", 0.36);
    const std::vector<Rgba> before = out.px;
    static const int nb[8][2] = {{0, -1}, {-1, 0}, {1, 0}, {0, 1}, {-1, -1}, {1, -1}, {-1, 1}, {1, 1}};
    for (int y = 0; y < F; ++y)
        for (int x = 0; x < F; ++x) {
            const std::size_t i = std::size_t(y * F + x);
            if (!line[i] || (before[i] >> 24) == 0) continue;
            Rgba seen[8];
            int cnt[8], n = 0;
            for (const auto& o : nb) {
                const int qx = x + o[0], qy = y + o[1];
                if (qx < 0 || qy < 0 || qx >= F || qy >= F) continue;
                const std::size_t q = std::size_t(qy * F + qx);
                if (line[q] || (before[q] >> 24) == 0) continue;
                const Rgba c = rgbKey(before[q]);
                int j = 0;
                while (j < n && seen[j] != c) ++j;
                if (j == n) seen[n] = c, cnt[n++] = 0;
                ++cnt[j];
            }
            Rgb c{40, 28, 24};
            int best = 0;
            for (int j = 0; j < n; ++j) if (cnt[j] > best) best = cnt[j], c = rgbOf(seen[j]);
            out.px[i] = packA(cool(sh(c, k)), int(before[i] >> 24));
        }
    // LR-176: the body below the neck squeezed toward the feet (dwarf, goblin); the head stays whole
    const double ks = sub(pp, "t").value("body_sy", 1.0);
    if (ks != 1 && F == HF) {
        int ny = -1;
        if (const std::string bf = fileOf("body", pl.body, anim); !bf.empty())
            if (const LpcImage* bi = rawImage(bf); bi && frame * F + F <= bi->w && row * F + F <= bi->h)
                for (int y = 0; y < F && ny < 0; ++y)
                    for (int x = 0; x < F; ++x)
                        if ((bi->px[std::size_t((row * F + y) * bi->w + frame * F + x)] >> 24) != 0) { ny = y + 1; break; }
        if (ny >= 0) {
            int ay = 61;
            if (const Json& a = sub(D(), "anchor"); a.is_array() && a.size() >= 2) ay = a[1].get<int>();
            const int base = ay + 1;
            const double lim = (base - ny) * ks;
            std::vector<Rgba> sq(out.px.size(), 0);
            for (int y = 0; y < F; ++y) {
                int sy = y;
                if (y < base) {
                    const int d = base - y;
                    sy = int(std::floor((d <= lim ? base - d / ks : ny - (d - lim)) + 0.5));
                }
                if (sy >= 0 && sy < F) std::copy(out.px.begin() + sy * F, out.px.begin() + sy * F + F, sq.begin() + y * F);
            }
            out.px = std::move(sq);
        }
    }
    return out;
}

} // namespace game2d

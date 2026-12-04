#include "client2d/theme2d.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>

namespace lr::client2d {

using Json = nlohmann::json;

namespace {

int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    c = char(std::tolower(static_cast<unsigned char>(c)));
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

Rgba32 pack(double r, double g, double b, double a) {
    auto c = [](double v) { return Rgba32(std::clamp(int(std::lround(v)), 0, 255)); };
    return c(r) << 24 | c(g) << 16 | c(b) << 8 | c(a);
}

bool parseString(const std::string& s0, Rgba32& out) {
    std::string s;
    for (char ch : s0)
        if (!std::isspace(static_cast<unsigned char>(ch))) s += ch;
    if (!s.empty() && s[0] == '#') {
        std::vector<int> d;
        for (std::size_t i = 1; i < s.size(); ++i) {
            const int v = hexDigit(s[i]);
            if (v < 0) return false;
            d.push_back(v);
        }
        if (d.size() == 3) return out = pack(d[0] * 17, d[1] * 17, d[2] * 17, 255), true;
        if (d.size() == 6) return out = pack(d[0] * 16 + d[1], d[2] * 16 + d[3], d[4] * 16 + d[5], 255), true;
        if (d.size() == 8) return out = pack(d[0] * 16 + d[1], d[2] * 16 + d[3], d[4] * 16 + d[5], d[6] * 16 + d[7]), true;
        return false;
    }
    const bool rgba = s.rfind("rgba(", 0) == 0, rgb = s.rfind("rgb(", 0) == 0;
    if ((rgba || rgb) && s.back() == ')') {
        double v[4] = {0, 0, 0, 1};
        std::size_t at = s.find('(') + 1;
        int n = 0;
        while (at < s.size() - 1 && n < 4) {
            const std::size_t end = std::min(s.find(',', at), s.size() - 1);
            try {
                v[n++] = std::stod(s.substr(at, end - at));
            } catch (...) {
                return false;
            }
            at = end + 1;
        }
        if (n < 3) return false;
        return out = pack(v[0], v[1], v[2], v[3] * 255), true;
    }
    return false;
}

std::vector<std::string> strings(const Json& j, const char* k) {
    std::vector<std::string> out;
    if (j.contains(k) && j[k].is_array())
        for (const auto& s : j[k])
            if (s.is_string()) out.push_back(s.get<std::string>());
    return out;
}

Theme2d defaults() {
    Theme2d t;
    t.id = "_wood";
    const std::pair<const char*, Rgba32> tok[] = {
        {"panel", 0x3a2416ff}, {"panel2", 0x4a2e1cff}, {"ink", 0xefe2c4ff}, {"dim", 0xb8a07aff}, {"fd", 0x1a1410ff},
        {"fl", 0xb08a4aff},    {"acc", 0xe8c060ff},    {"acc2", 0xe0c080ff}, {"on_acc", 0x3a2414ff}, {"good", 0x5a9a3aff},
        {"bad", 0xb83a28ff},   {"warn", 0xc89a30ff},   {"magic", 0x9fc7e8ff}};
    for (const auto& [k, v] : tok) t.colours[k] = v;
    return t;
}

} // namespace

bool parseColour(const Json& v, Rgba32& out) {
    if (v.is_string()) return parseString(v.get<std::string>(), out);
    if (v.is_array() && (v.size() == 3 || v.size() == 4)) {
        double c[4] = {0, 0, 0, 1};
        for (std::size_t i = 0; i < v.size(); ++i) {
            if (!v[i].is_number()) return false;
            c[i] = v[i].get<double>();
        }
        const double a = v.size() == 4 ? (c[3] > 1 ? c[3] : c[3] * 255) : 255;
        out = pack(c[0], c[1], c[2], a);
        return true;
    }
    return false;
}

Rgba32 Theme2d::colour(const std::string& token, Rgba32 fallback) const {
    const auto it = colours.find(token);
    return it == colours.end() ? fallback : it->second;
}

Theme2d themeFromJson(const Json& j, const Theme2d* base) {
    Theme2d t = base ? *base : defaults();
    if (!j.is_object()) return t;
    t.id = j.value("id", t.id);
    t.name = j.value("name", t.name);
    if (j.contains("belts")) t.belts = strings(j, "belts");
    if (j.contains("cultures")) t.cultures = strings(j, "cultures");
    if (j.contains("colours") && j["colours"].is_object())
        for (const auto& [k, v] : j["colours"].items()) {
            Rgba32 c;
            if (parseColour(v, c)) t.colours[k] = c;
        }
    if (const Json& f = j.value("frame", Json::object()); f.is_object()) {
        t.border = f.value("border", t.border);
        t.inner = f.value("inner", t.inner);
        t.seam = f.value("seam", t.seam);
        t.shadow = f.value("shadow", t.shadow);
        t.shadowAlpha = f.value("shadow_alpha", t.shadowAlpha);
    }
    if (const Json& f = j.value("fonts", Json::object()); f.is_object()) {
        t.headFont = f.value("head", t.headFont);
        t.labelFont = f.value("label", t.labelFont);
        t.headSpacing = f.value("head_spacing", t.headSpacing);
    }
    if (const Json& o = j.value("ornament", Json::object()); o.is_object() && o.contains("rows")) {
        t.ornament = strings(o, "rows");
        t.ornamentColours.clear();
        t.ornamentScale = std::max(1, o.value("scale", t.ornamentScale));
        if (o.contains("colours") && o["colours"].is_object())
            for (const auto& [k, v] : o["colours"].items()) {
                Rgba32 c;
                if (!k.empty() && parseColour(v, c)) t.ornamentColours[k[0]] = c;
            }
        // ragged rows are cut to the shortest: the strip repeats by its width
        std::size_t w = t.ornament.empty() ? 0 : t.ornament.front().size();
        for (const auto& r : t.ornament) w = std::min(w, r.size());
        for (auto& r : t.ornament) r.resize(w);
    }
    if (j.contains("texture")) {
        const Json& x = j["texture"];
        t.texture.clear();
        t.texW = t.texH = 0;
        if (x.is_object()) {
            t.texW = x.value("w", 0);
            t.texH = x.value("h", 0);
            t.texScale = std::max(1, x.value("scale", t.texScale));
            for (const auto& r : x.value("rects", Json::array())) {
                if (!r.is_array() || r.size() < 5) continue;
                Theme2d::TexRect q;
                q.x = r[0].get<int>(), q.y = r[1].get<int>(), q.w = r[2].get<int>(), q.h = r[3].get<int>();
                if (parseColour(r[4], q.c) && q.w > 0 && q.h > 0) t.texture.push_back(q);
            }
            if (t.texW <= 0 || t.texH <= 0) t.texture.clear();
        }
    }
    if (j.contains("art") && j["art"].is_string()) t.art = j["art"].get<std::string>();
    if (j.contains("words") && j["words"].is_object())
        for (const auto& [k, v] : j["words"].items())
            if (v.is_string()) t.words[k] = v.get<std::string>();
    return t;
}

ThemeBook ThemeBook::make(const std::vector<Json>& files, const Json& regions, const std::string& fallback) {
    ThemeBook b;
    b.fallback_ = fallback;
    std::vector<const Json*> todo;
    for (const auto& f : files)
        if (f.is_object() && f.value("kind", "") == "culture_theme" && !f.value("id", "").empty()) todo.push_back(&f);
    // a theme after its base: passes until nothing more resolves (a missing or circular base: the defaults)
    std::set<std::string> done;
    for (bool progress = true; progress && !todo.empty();) {
        progress = false;
        for (auto it = todo.begin(); it != todo.end();) {
            const std::string baseId = (*it)->value("base", "");
            const Theme2d* base = baseId.empty() ? nullptr : b.find(baseId);
            if (!baseId.empty() && !base) {
                ++it;
                continue;
            }
            Theme2d t = themeFromJson(**it, base);
            if (base) {   // a derived theme does not take its base's cultures and belts
                t.belts = strings(**it, "belts");
                t.cultures = strings(**it, "cultures");
                t.name = (*it)->value("name", std::string());
            }
            b.themes_.push_back(std::move(t));
            it = todo.erase(it);
            progress = true;
        }
    }
    for (const Json* f : todo) b.themes_.push_back(themeFromJson(*f, nullptr));
    if (regions.is_object() && regions.contains("cultures") && regions["cultures"].is_object())
        for (const auto& [k, v] : regions["cultures"].items())
            if (v.is_object() && v.contains("belt") && v["belt"].is_string()) b.beltOfCulture_[k] = v["belt"].get<std::string>();
    return b;
}

const Theme2d* ThemeBook::find(const std::string& id) const {
    for (const auto& t : themes_)
        if (t.id == id) return &t;
    return nullptr;
}

std::string ThemeBook::beltOf(const std::string& culture) const {
    const auto it = beltOfCulture_.find(culture);
    return it == beltOfCulture_.end() ? std::string() : it->second;
}

const Theme2d* ThemeBook::forCulture(const std::string& culture) const {
    if (themes_.empty()) return nullptr;
    if (!culture.empty())
        for (const auto& t : themes_)
            if (std::find(t.cultures.begin(), t.cultures.end(), culture) != t.cultures.end()) return &t;
    const std::string belt = beltOf(culture);
    if (!belt.empty())
        for (const auto& t : themes_)
            if (std::find(t.belts.begin(), t.belts.end(), belt) != t.belts.end()) return &t;
    if (const Theme2d* f = find(fallback_)) return f;
    return &themes_.front();
}

std::vector<std::string> ThemeBook::ids() const {
    std::vector<std::string> out;
    for (const auto& t : themes_) out.push_back(t.id);
    return out;
}

// --- LR-193: the drawn art -----------------------------------------------------------------------

bool ThemeArt::hasFrame() const {
    for (const char* n : {"frame_tl", "frame_t", "frame_tr", "frame_l", "frame_fill", "frame_r", "frame_bl", "frame_b", "frame_br"})
        if (!has(n)) return false;
    return corner > 0;
}

int ThemeArt::end(const std::string& part) const {
    const auto e = ends.find(part);
    if (e != ends.end()) return e->second;
    const auto p = parts.find(part);
    return p == parts.end() ? 0 : p->second.w * 3 / 10;
}

ThemeArt themeArtFromJson(const Json& j) {
    ThemeArt a;
    if (!j.is_object()) return a;
    a.image = j.value("image", std::string());
    a.scale = std::max(1, j.value("scale", 1));
    if (const Json& f = j.value("frame", Json::object()); f.is_object()) {
        a.corner = std::max(0, f.value("corner", 0));
        a.top = std::max(0, f.value("top", 0));
        a.bottom = std::max(0, f.value("bottom", 0));
        a.left = std::max(0, f.value("left", 0));
        a.right = std::max(0, f.value("right", 0));
        if (f.contains("panel")) parseColour(f["panel"], a.panel);
    }
    if (const Json& ps = j.value("parts", Json::object()); ps.is_object())
        for (const auto& [k, v] : ps.items()) {
            if (!v.is_array() || v.size() != 4) continue;
            bool ok = true;
            for (const auto& n : v) ok = ok && n.is_number_integer();
            if (!ok) continue;
            ThemeArt::Box b{v[0].get<int>(), v[1].get<int>(), v[2].get<int>(), v[3].get<int>()};
            if (b.x >= 0 && b.y >= 0 && b.w > 0 && b.h > 0) a.parts[k] = b;
        }
    if (const Json& es = j.value("ends", Json::object()); es.is_object())
        for (const auto& [k, v] : es.items())
            if (v.is_number_integer() && v.get<int>() > 0) a.ends[k] = v.get<int>();
    if (const Json& ms = j.value("mids", Json::object()); ms.is_object())
        for (const auto& [k, v] : ms.items())
            if (v.is_number_integer() && v.get<int>() > 0) a.mids[k] = v.get<int>();
    if (const Json& is = j.value("inks", Json::object()); is.is_object())
        for (const auto& [k, v] : is.items()) {
            Rgba32 c = 0;
            if (parseColour(v, c)) a.inks[k] = c;
        }
    return a;
}

} // namespace lr::client2d

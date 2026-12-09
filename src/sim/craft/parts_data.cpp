#include "sim/craft/parts_data.hpp"

#include <algorithm>
#include <regex>
#include <set>

namespace lr::sim::craft {

namespace {

std::vector<std::string> strList(const Json& j, const char* key) {
    std::vector<std::string> out;
    if (!j.is_object() || !j.contains(key)) return out;
    const Json& v = j.at(key);
    if (v.is_string()) out.push_back(v.get<std::string>());
    else if (v.is_array())
        for (const auto& x : v)
            if (x.is_string()) out.push_back(x.get<std::string>());
    return out;
}

std::string str(const Json& j, const char* key, const std::string& dflt = "") {
    if (!j.is_object() || !j.contains(key) || !j.at(key).is_string()) return dflt;
    return j.at(key).get<std::string>();
}

double num(const Json& j, const char* key, double dflt) {
    if (!j.is_object() || !j.contains(key) || !j.at(key).is_number()) return dflt;
    return j.at(key).get<double>();
}

bool flag(const Json& j, const char* key) {
    return j.is_object() && j.contains(key) && j.at(key).is_boolean() && j.at(key).get<bool>();
}

void countRange(const Json& j, int& lo, int& hi) {
    if (!j.is_object() || !j.contains("count")) return;
    const Json& c = j.at("count");
    if (c.is_array() && c.size() == 2 && c[0].is_number() && c[1].is_number()) {
        lo = c[0].get<int>();
        hi = c[1].get<int>();
    } else if (c.is_number()) {
        lo = hi = c.get<int>();
    }
}

// parts.json speaks of layers as layer(<kind>); the expression language has a fixed set
// of symbolic calls, so it is read as the variable layer.<kind>.
std::string rewrite(const std::string& src) {
    static const std::regex re(R"(layer\(\s*([a-z_]+)\s*\))");
    return std::regex_replace(src, re, "layer.$1");
}

Expr compileOr(const std::string& src, const std::string& where, std::vector<std::string>& errors) {
    std::string err;
    Expr e = Expr::compile(rewrite(src), &err);
    if (!err.empty()) errors.push_back("parts.json " + where + ": " + err);
    return e;
}

template <class T>
const T* findIn(const std::map<std::string, T>& m, const std::string& id) {
    auto it = m.find(id);
    return it == m.end() ? nullptr : &it->second;
}

bool has(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }

} // namespace

bool PartKindDef::hasSurface(const std::string& s) const { return has(surfaces, s); }
bool PartKindDef::hasPoint(const std::string& p) const { return has(points, p); }
bool PartKindDef::allowsRole(const std::string& r) const { return roles.empty() || has(roles, r); }

const OpInputDef* PartsOpDef::input(const std::string& slot) const {
    for (const auto& i : inputs)
        if (i.slot == slot) return &i;
    return nullptr;
}

const PartKindDef* PartsData::kind(const std::string& id) const { return findIn(kinds, id); }
const LayerKindDef* PartsData::layer(const std::string& id) const { return findIn(layers, id); }
const PatternDef* PartsData::pattern(const std::string& id) const { return findIn(patterns, id); }
const PartsOpDef* PartsData::op(const std::string& id) const { return findIn(ops, id); }
const SurfaceDef* PartsData::surface(const std::string& id) const {
    for (const auto& s : surfaces)
        if (s.id == id) return &s;
    return nullptr;
}
const RoleDef* PartsData::role(const std::string& id) const {
    for (const auto& r : roles)
        if (r.id == id) return &r;
    return nullptr;
}
const PartFormDef* PartsData::form(const std::string& id) const {
    for (const auto& f : forms)
        if (f.id == id) return &f;
    return nullptr;
}
bool PartsData::isZone(const std::string& id) const {
    for (const auto& z : zones)
        if (z.id == id) return true;
    return false;
}
bool PartsData::isReason(const std::string& id) const { return has(reasons, id); }
double PartsData::param(const std::string& k, double dflt) const {
    auto it = params.find(k);
    return it == params.end() ? dflt : it->second;
}

const std::vector<std::string>& codeMetrics() {
    static const std::vector<std::string> v{
        "mass",     "length",        "width",    "thick", "com",       "area",      "flatness",
        "curvature", "edge_sharp",   "point",    "hollow_volume", "coverage", "gap", "wrap",
        "graspable", "strap_fit",    "layer_strength", "joint", "trophy", "tip_point", "head_mass",
        "head_ratio", "grip_pos",    "value"};
    return v;
}

PartsData PartsData::fromJson(const Json& j) {
    PartsData d;
    if (!j.is_object()) {
        d.errors.push_back("parts.json: not an object");
        return d;
    }
    auto& E = d.errors;
    if (j.contains("limits")) {
        const Json& l = j["limits"];
        d.limits.maxParts = static_cast<int>(num(l, "max_parts", 24));
        d.limits.maxDepth = static_cast<int>(num(l, "max_depth", 3));
        d.limits.maxLayersPerSurface = static_cast<int>(num(l, "max_layers_per_surface", 4));
        d.limits.maxPatternCount = static_cast<int>(num(l, "max_pattern_count", 32));
        d.limits.maxSurfaces = static_cast<int>(num(l, "max_surfaces", 6));
    }
    for (const auto& s : j.value("surfaces", Json::array())) d.surfaces.push_back({str(s, "id"), str(s, "facing")});
    for (const auto& s : j.value("attach_points", Json::array())) d.attachPoints.push_back(str(s, "id"));
    for (const auto& s : j.value("body_zones", Json::array())) d.zones.push_back({str(s, "id"), str(s, "combat")});
    for (const auto& s : j.value("roles", Json::array())) d.roles.push_back({str(s, "id"), str(s, "group")});
    for (const auto& k : j.value("part_kinds", Json::array())) {
        PartKindDef p;
        p.id = str(k, "id");
        p.shape = str(k, "shape");
        p.mesh = str(k, "mesh");
        p.fit = str(k, "fit");
        p.surfaces = strList(k, "surfaces");
        p.points = strList(k, "points");
        p.roles = strList(k, "roles");
        p.flexible = flag(k, "flexible");
        p.hollow = flag(k, "hollow");
        if (k.contains("size") && k["size"].is_object())
            for (auto it = k["size"].begin(); it != k["size"].end(); ++it)
                if (it.value().is_array() && it.value().size() == 3)
                    p.size[it.key()] = {it.value()[0].get<double>(), it.value()[1].get<double>(),
                                        it.value()[2].get<double>()};
        for (const auto& s : p.surfaces)
            if (!d.surface(s)) E.push_back("parts.json part_kinds." + p.id + ": unknown surface " + s);
        d.kinds[p.id] = p;
    }
    for (const auto& l : j.value("layer_kinds", Json::array())) {
        LayerKindDef x;
        x.id = str(l, "id");
        x.role = str(l, "role");
        x.tags = strList(l, "tags");
        x.shrinksOn = strList(l, "shrinks_on");
        if (l.contains("thick") && l["thick"].is_array() && l["thick"].size() == 2) {
            x.thickLo = l["thick"][0].get<double>();
            x.thickHi = l["thick"][1].get<double>();
        }
        x.gaps = flag(l, "gaps");
        x.cosmetic = flag(l, "cosmetic");
        x.needsHollow = flag(l, "needs_hollow");
        d.layers[x.id] = x;
    }
    for (const auto& p : j.value("patterns", Json::array())) {
        PatternDef x;
        x.id = str(p, "id");
        countRange(p, x.countLo, x.countHi);
        x.on = strList(p, "on");
        d.patterns[x.id] = x;
    }
    for (const auto& m : j.value("metrics", Json::array())) {
        MetricDef x{str(m, "id"), str(m, "scope"), str(m, "unit")};
        if (!has(codeMetrics(), x.id)) E.push_back("parts.json metrics: no code computes metric " + x.id);
        d.metrics.push_back(x);
    }
    for (const auto& o : j.value("operations", Json::array())) {
        PartsOpDef x;
        x.id = str(o, "id");
        x.cls = str(o, "class");
        x.target = str(o, "target");
        x.layer = str(o, "layer");
        x.skill = str(o, "skill");
        x.process = str(o, "process");
        for (const auto& sb : o.value("skill_by", Json::array())) x.skillBy.emplace_back(str(sb, "tag"), str(sb, "skill"));
        for (const auto& in : o.value("inputs", Json::array())) {
            OpInputDef i;
            i.slot = str(in, "slot");
            i.kinds = strList(in, "kinds");
            i.tags = strList(in, "tags");
            countRange(in, i.countLo, i.countHi);
            i.optional = flag(in, "optional");
            x.inputs.push_back(i);
        }
        x.tools = strList(o, "tools");
        x.flaws = strList(o, "flaws");
        x.time = static_cast<int>(num(o, "time", 1));
        x.timePer = static_cast<int>(num(o, "time_per", 0));
        x.diff = num(o, "diff", 0.3);
        x.child = flag(o, "child");
        x.joins = flag(o, "joins");
        x.cosmetic = flag(o, "cosmetic");
        x.needsHollow = flag(o, "needs_hollow");
        if (!x.layer.empty() && !d.layers.count(x.layer))
            E.push_back("parts.json operations." + x.id + ": unknown layer " + x.layer);
        d.ops[x.id] = x;
    }
    for (const auto& t : j.value("transforms", Json::array())) d.transforms.push_back({str(t, "id"), str(t, "class"), t});
    d.conditionEvents = j.value("condition_events", std::vector<std::string>{});
    for (const auto& c : j.value("cut_patterns", Json::array())) {
        CutPatternDef x;
        x.id = str(c, "id");
        for (const auto& p : c.value("pieces", Json::array()))
            x.pieces.push_back({str(p, "role"), str(p, "zone"), num(p, "share", 0.0)});
        d.cutPatterns[x.id] = x;
    }
    for (const auto& a : j.value("assembly_patterns", Json::array())) {
        AssemblyPatternDef x;
        x.id = str(a, "id");
        for (const auto& s : a.value("slots", Json::array())) {
            AsmSlotDef sl;
            sl.id = str(s, "id");
            sl.role = str(s, "role");
            sl.op = str(s, "op");
            sl.from = str(s, "from");
            sl.kinds = strList(s, "kinds");
            sl.tags = strList(s, "tags");
            sl.on = strList(s, "on");
            sl.optional = flag(s, "optional");
            countRange(s, sl.countLo, sl.countHi);
            if (s.contains("metric") && s["metric"].is_object())
                for (auto it = s["metric"].begin(); it != s["metric"].end(); ++it) {
                    Constraint c;
                    std::string err;
                    if (!it.value().is_string() || !Constraint::parse(it.value().get<std::string>(), c, &err))
                        E.push_back("parts.json assembly_patterns." + x.id + "." + sl.id + ": bad metric " + it.key());
                    else
                        sl.metric[it.key()] = c;
                }
            x.slots.push_back(sl);
        }
        d.assemblyPatterns.push_back(x);
    }
    for (const auto& n : j.value("name_mods", Json::array())) {
        NameModDef x;
        x.id = str(n, "id");
        x.when = compileOr(str(n, "when"), "name_mods." + x.id, E);
        static const std::regex re(R"(^\s*layer_mat\(\s*([a-z_]+)\s*\)\s*$)");
        std::smatch m;
        const std::string w = str(n, "with");
        if (!w.empty()) {
            if (std::regex_match(w, m, re)) x.withLayer = m[1];
            else E.push_back("parts.json name_mods." + x.id + ": with must be layer_mat(<kind>)");
        }
        x.order = static_cast<int>(num(n, "order", 0));
        d.nameMods.push_back(x);
    }
    std::stable_sort(d.nameMods.begin(), d.nameMods.end(),
                     [](const NameModDef& a, const NameModDef& b) { return a.order < b.order; });
    for (const auto& f : j.value("part_functions", Json::array())) {
        PartFunctionDef x;
        x.id = str(f, "id");
        x.f = compileOr(str(f, "f"), "part_functions." + x.id, E);
        d.functions.push_back(x);
    }
    for (const auto& f : j.value("part_forms", Json::array())) {
        PartFormDef x;
        x.id = str(f, "id");
        x.category = str(f, "category");
        x.form = str(f, "form");
        if (f.contains("needs") && f["needs"].is_object())
            for (auto it = f["needs"].begin(); it != f["needs"].end(); ++it) {
                PartFormNeed n;
                n.key = it.key();
                n.expr = compileOr(it.key(), "part_forms." + x.id + ".needs", E);
                std::string err;
                if (!it.value().is_string() || !Constraint::parse(it.value().get<std::string>(), n.c, &err))
                    E.push_back("parts.json part_forms." + x.id + ": bad constraint for " + it.key());
                x.needs.push_back(n);
            }
        d.forms.push_back(x);
    }
    for (const auto& f : j.value("part_improvised", Json::array())) d.improvised.push_back({str(f, "id"), str(f, "fn")});
    if (j.contains("metric_params") && j["metric_params"].is_object()) {
        const Json& mp = j["metric_params"];
        for (auto it = mp.begin(); it != mp.end(); ++it) {
            if (it.value().is_number()) {
                d.params[it.key()] = it.value().get<double>();
            } else if (it.key() == "density_by_tag" && it.value().is_array()) {
                for (const auto& e : it.value())
                    if (e.is_array() && e.size() == 2 && e[0].is_string() && e[1].is_number())
                        d.densityByTag.emplace_back(e[0].get<std::string>(), e[1].get<double>());
            } else if (it.key() == "zone_size" && it.value().is_object()) {
                for (auto z = it.value().begin(); z != it.value().end(); ++z)
                    if (z.value().is_object())
                        for (auto v = z.value().begin(); v != z.value().end(); ++v)
                            if (v.value().is_number()) d.zoneSize[z.key()][v.key()] = v.value().get<double>();
            }
        }
    }
    d.reasons = j.value("reasons", std::vector<std::string>{});
    if (j.contains("legacy_shapes") && j["legacy_shapes"].is_object())
        for (auto it = j["legacy_shapes"].begin(); it != j["legacy_shapes"].end(); ++it)
            if (it.key() != "_doc" && it.value().is_string()) {
                d.legacy[it.key()] = it.value().get<std::string>();
                if (!d.kinds.count(it.value().get<std::string>()))
                    E.push_back("parts.json legacy_shapes." + it.key() + ": unknown part kind");
            }
    // references the code relies on
    std::set<std::string> fnIds;
    for (const auto& f : d.functions) fnIds.insert(f.id);
    for (const auto& im : d.improvised)
        if (im.fn != "any" && !fnIds.count(im.fn))
            E.push_back("parts.json part_improvised." + im.id + ": unknown function " + im.fn);
    d.loaded = true;
    return d;
}

std::vector<std::string> partsLocKeys(const PartsData& p) {
    std::vector<std::string> k;
    for (const auto& [id, x] : p.kinds) k.push_back("part_kind." + id + ".name");
    for (const auto& r : p.roles) k.push_back("part_role." + r.id + ".name");
    for (const auto& s : p.surfaces) k.push_back("surface." + s.id + ".name");
    for (const auto& s : p.attachPoints) k.push_back("attach_point." + s + ".name");
    for (const auto& z : p.zones) k.push_back("zone." + z.id + ".name");
    for (const auto& [id, x] : p.layers) k.push_back("layer." + id + ".name");
    for (const auto& [id, x] : p.patterns) k.push_back("pattern." + id + ".name");
    for (const auto& m : p.metrics) k.push_back("metric." + m.id + ".name");
    for (const auto& [id, x] : p.ops) {
        k.push_back("craft_op." + id + ".name");
        k.push_back("craft_op." + id + ".hint");
    }
    for (const auto& t : p.transforms) {
        k.push_back("transform." + t.id + ".name");
        k.push_back("transform." + t.id + ".done");
    }
    for (const auto& [id, x] : p.cutPatterns) k.push_back("cut_pattern." + id + ".name");
    for (const auto& a : p.assemblyPatterns) k.push_back("assembly_pattern." + a.id + ".name");
    for (const auto& n : p.nameMods) k.push_back("name_mod." + n.id);
    for (const auto& f : p.forms) k.push_back("part_form." + f.id + ".name");
    for (const auto& f : p.improvised) k.push_back("part_form." + f.id + ".name");
    for (const auto& r : p.reasons) k.push_back("craft.parts.reason." + r);
    return k;
}

} // namespace lr::sim::craft

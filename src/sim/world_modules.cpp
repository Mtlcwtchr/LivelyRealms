#include "sim/world_modules.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>

#include "sim/data_fs.hpp"
#include "sim/expr.hpp"

namespace lr::sim::modules {

namespace fs = std::filesystem;

namespace {

struct St {
    std::mutex mu;
    Json cfg = Json::object();
    Resolved last;
};
St& st() {
    static St s;
    return s;
}

std::vector<std::string> strs(const Json& j, const char* k) {
    std::vector<std::string> out;
    if (j.is_object() && j.contains(k) && j[k].is_array())
        for (const auto& v : j[k])
            if (v.is_string()) out.push_back(v.get<std::string>());
    return out;
}
std::string str(const Json& j, const char* k, const std::string& d = {}) {
    return j.is_object() && j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : d;
}
double num(const Json& j, const char* k, double d) {
    return j.is_object() && j.contains(k) && j[k].is_number() ? j[k].get<double>() : d;
}
bool flag(const Json& j, const char* k, bool d) {
    return j.is_object() && j.contains(k) && j[k].is_boolean() ? j[k].get<bool>() : d;
}

Json parseReal(const std::string& real) {
    std::ifstream f(real, std::ios::binary);
    if (!f) throw std::runtime_error("cannot open " + real);
    return Json::parse(f, nullptr, true, true);
}

bool under(const std::string& p, const std::string& dir) {
    return !dir.empty() && p.size() > dir.size() && p.compare(0, dir.size(), dir) == 0 && p[dir.size()] == '/';
}

struct ValCtx : ExprCtx {
    double v = 0.0;
    double var(const std::string& n) const override { return n == "value" ? v : 0.0; }
    double sym(const std::string&, const std::string&) const override { return 0.0; }
};

// a whole number stays whole (days, years), so a patch at the default writes what the base has
Json numJson(double v) {
    if (std::isfinite(v) && std::fabs(v) < 1e15 && std::floor(v) == v) return Json(static_cast<long long>(v));
    return Json(v);
}

double asNum(const Json& v) {
    if (v.is_boolean()) return v.get<bool>() ? 1.0 : 0.0;
    if (v.is_number()) return v.get<double>();
    return 0.0;
}

// "$value" -> the value, "=<expr>" -> the expression of it; everything else as written
Json subst(const Json& j, const Json& value, std::vector<std::string>& errors, const std::string& at) {
    if (j.is_string()) {
        const std::string s = j.get<std::string>();
        if (s == "$value") return value;
        if (!s.empty() && s[0] == '=') {
            std::string err;
            const Expr e = Expr::compile(s.substr(1), &err);
            if (!err.empty()) {
                errors.push_back(at + ": " + err);
                return Json();
            }
            ValCtx c;
            c.v = asNum(value);
            const double r = e.eval(c);
            return std::isfinite(r) ? numJson(r) : Json();
        }
        return j;
    }
    if (j.is_object()) {
        Json o = Json::object();
        for (auto it = j.begin(); it != j.end(); ++it) o[it.key()] = subst(it.value(), value, errors, at);
        return o;
    }
    if (j.is_array()) {
        Json a = Json::array();
        for (const auto& e : j) a.push_back(subst(e, value, errors, at));
        return a;
    }
    return j;
}

std::string cleanPath(std::string p) {
    while (!p.empty() && (p[0] == '/' || p[0] == '\\')) p.erase(0, 1);
    std::replace(p.begin(), p.end(), '\\', '/');
    return p;
}

void addPatches(Resolved& r, const Json& patches, const Json& value, const std::string& at) {
    if (!patches.is_object()) return;
    for (auto it = patches.begin(); it != patches.end(); ++it) {
        Json p = subst(it.value(), value, r.errors, at);
        if (it.key() == "@world") data::mergeJson(r.world, p);
        else r.patches[cleanPath(it.key())].push_back(std::move(p));
    }
}

// the option's value from the choice: its kind's sense, else the default
Json optionValue(const Option& o, const Json& want) {
    const Json& s = o.spec;
    if (o.kind == "toggle") return want.is_boolean() ? want : o.def;
    if (o.kind == "slider") {
        if (!want.is_number()) return o.def;
        double v = want.get<double>();
        v = std::clamp(v, num(s, "min", v), num(s, "max", v));
        if (const double step = num(s, "step", 0.0); step > 0.0) {
            const double lo = num(s, "min", 0.0);
            v = lo + std::round((v - lo) / step) * step;
        }
        return numJson(v);
    }
    if (o.kind == "choice" && want.is_string())
        for (const auto& c : s.value("choices", Json::array()))
            if (str(c, "id") == want.get<std::string>()) return want;
    return o.def;
}

} // namespace

std::vector<Module> catalog(std::vector<std::string>* errors) {
    std::vector<Module> out;
    const std::string root = data::contentRoot();
    if (root.empty()) return out;
    const std::string setting = data::setting(), settingDir = data::settingFolderOf(setting);
    for (const auto& id : data::listDirs(root + "/modules")) {
        if (id.empty() || id[0] == '.' || id[0] == '_') continue;   // _disabled, .git
        const auto stack = data::stack(root + "/modules/" + id + "/module.json");
        if (stack.empty()) continue;
        Module m;
        m.id = id;
        try {
            for (const auto& real : stack) {
                Json j = parseReal(real);
                if (!m.manifest.is_object() || !(j.is_object() && j.value("_merge", false))) m.manifest = std::move(j);
                else data::mergeJson(m.manifest, j);
                const std::string dir = fs::path(real).parent_path().generic_string();
                m.dirs.push_back(dir);
                m.source = under(dir, root) && !under(dir, settingDir) ? "base"
                           : under(dir, settingDir)                     ? "setting"
                                                                        : "mod:" + fs::path(dir).parent_path().parent_path().filename().generic_string();
            }
        } catch (const std::exception& e) {
            if (errors) errors->push_back("modules/" + id + "/module.json: " + e.what());
            continue;
        }
        const Json& j = m.manifest;
        if (!j.is_object()) {
            if (errors) errors->push_back("modules/" + id + "/module.json: not an object");
            continue;
        }
        m.order = int(num(j, "order", 100));
        m.def = flag(j, "default", true);
        m.always = flag(j, "always", false);
        m.settings = strs(j, "settings");
        m.needs = strs(j, "requires");
        m.conflicts = strs(j, "conflicts");
        if (!m.settings.empty() && std::find(m.settings.begin(), m.settings.end(), setting) == m.settings.end()) continue;
        for (const auto& o : j.value("options", Json::array())) {
            Option op;
            op.id = str(o, "id");
            op.kind = str(o, "kind", "toggle");
            op.spec = o;
            op.def = o.contains("default") ? o["default"] : Json();
            if (op.kind == "toggle" && !op.def.is_boolean()) op.def = true;
            if (op.kind == "slider" && !op.def.is_number()) op.def = num(o, "min", 0.0);
            if (op.kind == "choice" && !op.def.is_string()) {
                const Json ch = o.value("choices", Json::array());
                op.def = ch.empty() ? Json("") : Json(str(ch[0], "id"));
            }
            if (op.id.empty() || (op.kind != "toggle" && op.kind != "slider" && op.kind != "choice")) {
                if (errors) errors->push_back("modules/" + id + ": option '" + op.id + "' kind " + op.kind);
                continue;
            }
            m.options.push_back(std::move(op));
        }
        out.push_back(std::move(m));
    }
    std::stable_sort(out.begin(), out.end(), [](const Module& a, const Module& b) { return std::tie(a.order, a.id) < std::tie(b.order, b.id); });
    return out;
}

Resolved resolve(const std::vector<Module>& cat, const Json& cfg) {
    Resolved r;
    const Json want = cfg.is_object() ? cfg.value("modules", Json::object()) : Json::object();
    const Json vals = cfg.is_object() ? cfg.value("options", Json::object()) : Json::object();
    std::map<std::string, size_t> idx;
    for (size_t i = 0; i < cat.size(); ++i) idx[cat[i].id] = i;
    for (const auto& m : cat) {
        bool on = m.def;
        if (want.is_object() && want.contains(m.id) && want[m.id].is_boolean()) on = want[m.id].get<bool>();
        r.on[m.id] = on || m.always;
    }
    // requires and conflicts, until nothing changes (a chain of requirements falls together)
    for (size_t pass = 0; pass <= cat.size(); ++pass) {
        bool changed = false;
        for (size_t i = 0; i < cat.size(); ++i) {
            const Module& m = cat[i];
            if (!r.on[m.id]) continue;
            for (const auto& q : m.needs)
                if (!idx.count(q) || !r.on[q]) {
                    r.on[m.id] = false;
                    r.why[m.id] = "requires:" + q;
                    changed = true;
                    break;
                }
            if (!r.on[m.id]) continue;
            for (const auto& c : m.conflicts)
                if (idx.count(c) && r.on[c] && idx[c] < i) {
                    r.on[m.id] = false;
                    r.why[m.id] = "conflicts:" + c;
                    changed = true;
                    break;
                }
        }
        if (!changed) break;
    }
    for (const auto& m : cat) {
        const bool on = r.on[m.id];
        const std::string at = "modules/" + m.id;
        if (on) {
            r.layers.insert(r.layers.end(), m.dirs.begin(), m.dirs.end());
            addPatches(r, m.manifest.value("patch_on", Json::object()), Json(), at);
            for (const auto& o : m.options) {
                const std::string key = m.id + "." + o.id;
                const Json v = optionValue(o, vals.is_object() && vals.contains(key) ? vals[key] : Json());
                r.values[key] = v;
                addPatches(r, o.spec.value("set", Json::object()), v, at + " option " + o.id);
                if (o.kind == "toggle") addPatches(r, o.spec.value(v.get<bool>() ? "set_on" : "set_off", Json::object()), v, at + " option " + o.id);
                if (o.kind == "choice")
                    for (const auto& c : o.spec.value("choices", Json::array()))
                        if (str(c, "id") == v.get<std::string>()) addPatches(r, c.value("set", Json::object()), v, at + " option " + o.id);
            }
        } else
            addPatches(r, m.manifest.value("patch_off", Json::object()), Json(), at);
    }
    return r;
}

void configure(const Json& cfg) {
    {
        St& s = st();
        std::lock_guard<std::mutex> lk(s.mu);
        s.cfg = cfg.is_object() ? cfg : Json::object();
    }
    refresh();
}

Json config() {
    St& s = st();
    std::lock_guard<std::mutex> lk(s.mu);
    return s.cfg;
}

void refresh() {
    const Json cfg = config();
    std::vector<std::string> errors;
    const auto cat = catalog(&errors);
    Resolved r = resolve(cat, cfg);
    r.errors.insert(r.errors.begin(), errors.begin(), errors.end());
    data::setModuleLayers(r.layers, r.patches);
    St& s = st();
    std::lock_guard<std::mutex> lk(s.mu);
    s.last = std::move(r);
}

Json normalized(const Json& cfg) {
    const auto cat = catalog();
    const Resolved r = resolve(cat, cfg);
    const Resolved d = resolve(cat, Json::object());
    Json out = {{"modules", Json::object()}, {"options", Json::object()}};
    const Json want = cfg.is_object() ? cfg.value("modules", Json::object()) : Json::object();
    for (const auto& m : cat)
        if (want.is_object() && want.contains(m.id) && want[m.id].is_boolean() && want[m.id].get<bool>() != m.def && !m.always)
            out["modules"][m.id] = want[m.id];
    const Json vals = cfg.is_object() ? cfg.value("options", Json::object()) : Json::object();
    for (const auto& m : cat)
        for (const auto& o : m.options) {
            const std::string key = m.id + "." + o.id;
            if (!vals.is_object() || !vals.contains(key)) continue;
            const Json v = optionValue(o, vals[key]);
            if (v != o.def) out["options"][key] = v;
        }
    (void)r;
    (void)d;
    return out;
}

Json describe(const Json& cfgIn) {
    const Json cfg = cfgIn.is_null() ? config() : cfgIn;
    const auto cat = catalog();
    const Resolved r = resolve(cat, cfg);
    Json out = Json::array();
    for (const auto& m : cat) {
        const Json& j = m.manifest;
        Json e = {{"id", m.id},
                  {"name", str(j, "name", "world_modules." + m.id + ".name")},
                  {"desc", str(j, "desc", "world_modules." + m.id + ".desc")},
                  {"category", str(j, "category", "other")},
                  {"order", m.order},
                  {"default", m.def},
                  {"always", m.always},
                  {"on", r.on.at(m.id)},
                  {"why", r.why.count(m.id) ? r.why.at(m.id) : std::string()},
                  {"source", m.source},
                  {"requires", m.needs},
                  {"conflicts", m.conflicts},
                  {"options", Json::array()}};
        for (const auto& o : m.options) {
            const std::string key = m.id + "." + o.id;
            Json oj = {{"key", key},
                       {"id", o.id},
                       {"kind", o.kind},
                       {"name", str(o.spec, "name", "world_modules." + key + ".name")},
                       {"desc", str(o.spec, "desc", "")},
                       {"default", o.def},
                       {"value", r.values.count(key) ? r.values.at(key) : optionValue(o, Json())}};
            if (o.kind == "slider")
                for (const char* k : {"min", "max", "step"})
                    if (o.spec.contains(k)) oj[k] = o.spec[k];
            if (o.kind == "choice") {
                oj["choices"] = Json::array();
                for (const auto& c : o.spec.value("choices", Json::array()))
                    oj["choices"].push_back({{"id", str(c, "id")}, {"name", str(c, "name")}});
            }
            e["options"].push_back(std::move(oj));
        }
        out.push_back(std::move(e));
    }
    return out;
}

Json worldCfg() {
    St& s = st();
    std::lock_guard<std::mutex> lk(s.mu);
    return s.last.world;
}

bool cliArg(Json& cfg, const std::string& flag, const std::string& val) {
    const auto eq = val.find('=');
    if (eq == std::string::npos || eq == 0) return false;
    const std::string k = val.substr(0, eq), v = val.substr(eq + 1);
    if (!cfg.is_object()) cfg = Json::object();
    if (flag == "--module") {
        if (v != "on" && v != "off") return false;
        cfg["modules"][k] = v == "on";
        return true;
    }
    if (flag == "--option") {
        Json j = Json::parse(v, nullptr, false);
        cfg["options"][k] = j.is_discarded() ? Json(v) : j;
        return true;
    }
    return false;
}

namespace {

// what a module's file brings: the whole file, or (with "_merge") its top keys and the ids of its id-arrays
void claimsOf(const Json& j, const std::string& rel, std::vector<std::pair<std::string, std::string>>& out) {
    // pair: claim, the key path inside the file ("" = the whole file)
    if (!(j.is_object() && j.value("_merge", false))) {
        out.push_back({rel, ""});
        return;
    }
    for (auto it = j.begin(); it != j.end(); ++it) {
        const std::string& k = it.key();
        if (k == "_merge" || (!k.empty() && k[0] == '_')) continue;   // _doc
        const Json& v = it.value();
        if (v.is_array()) {
            bool ids = !v.empty();
            for (const auto& e : v)
                if (!e.is_object() || !e.contains("id")) ids = false;
            if (ids) {
                for (const auto& e : v) out.push_back({rel + "#" + k + "/" + e["id"].dump(), k + "/" + e["id"].dump()});
                continue;
            }
        }
        if (v.is_object()) {
            for (auto s = v.begin(); s != v.end(); ++s)
                if (s.key().empty() || s.key()[0] != '_') out.push_back({rel + "#" + k + "." + s.key(), k + "." + s.key()});
            continue;
        }
        out.push_back({rel + "#" + k, k});
    }
}

// is the key path ("phenomena/\"breach\"", "threats.horde", "intensity") already in `j`?
bool hasClaim(const Json& j, const std::string& path) {
    if (!j.is_object()) return false;
    if (auto sl = path.find('/'); sl != std::string::npos) {
        const std::string k = path.substr(0, sl), id = path.substr(sl + 1);
        if (!j.contains(k) || !j[k].is_array()) return false;
        for (const auto& e : j[k])
            if (e.is_object() && e.contains("id") && e["id"].dump() == id) return true;
        return false;
    }
    if (auto dot = path.find('.'); dot != std::string::npos) {
        const std::string k = path.substr(0, dot), sub = path.substr(dot + 1);
        return j.contains(k) && j[k].is_object() && j[k].contains(sub);
    }
    return j.contains(path);
}

} // namespace

std::vector<std::string> lint() {
    std::vector<std::string> errs;
    const auto cat = catalog(&errs);
    const std::string root = data::contentRoot();
    std::set<std::string> all;
    for (const auto& m : cat) all.insert(m.id);
    std::set<std::string> moduleDirs;
    for (const auto& m : cat) moduleDirs.insert(m.dirs.begin(), m.dirs.end());
    auto conflicting = [&](const Module& a, const Module& b) {
        return std::find(a.conflicts.begin(), a.conflicts.end(), b.id) != a.conflicts.end() ||
               std::find(b.conflicts.begin(), b.conflicts.end(), a.id) != b.conflicts.end();
    };
    // the file as the base, the setting and the mods have it (no module layers)
    std::map<std::string, Json> underCache;
    auto underneath = [&](const std::string& rel) -> const Json& {
        auto it = underCache.find(rel);
        if (it != underCache.end()) return it->second;
        Json out;
        for (const auto& real : data::stack(root + "/" + rel)) {
            bool mod = false;
            for (const auto& d : moduleDirs)
                if (under(real, d)) mod = true;
            if (mod) continue;
            try {
                Json j = parseReal(real);
                if (!out.is_object() || !(j.is_object() && j.value("_merge", false))) out = std::move(j);
                else data::mergeJson(out, j);
            } catch (...) {
            }
        }
        return underCache[rel] = std::move(out);
    };
    std::map<std::string, const Module*> owner;
    for (const auto& m : cat) {
        const std::string at = "modules/" + m.id;
        if (m.manifest.value("name", std::string()).empty()) errs.push_back(at + ": no name");
        for (const auto& q : m.needs)
            if (!all.count(q)) errs.push_back(at + ": requires unknown module " + q);
        for (const auto& c : m.conflicts)
            if (!all.count(c)) errs.push_back(at + ": conflicts with unknown module " + c);
        std::set<std::string> optIds;
        for (const auto& o : m.options) {
            if (!optIds.insert(o.id).second) errs.push_back(at + ": option " + o.id + " twice");
            if (o.kind == "slider" && !(o.spec.contains("min") && o.spec.contains("max")))
                errs.push_back(at + ": slider " + o.id + " needs min and max");
            if (o.kind == "slider" && o.def.is_number() && (o.def.get<double>() < num(o.spec, "min", -1e300) || o.def.get<double>() > num(o.spec, "max", 1e300)))
                errs.push_back(at + ": slider " + o.id + " default out of range");
            if (o.kind == "choice" && o.spec.value("choices", Json::array()).empty()) errs.push_back(at + ": choice " + o.id + " has no choices");
        }
        // patches name files that exist
        Resolved probe;
        auto checkPaths = [&](const Json& p, const std::string& what) {
            if (!p.is_object()) return;
            for (auto it = p.begin(); it != p.end(); ++it)
                if (it.key() != "@world" && !data::exists(root + "/" + cleanPath(it.key())))
                    errs.push_back(at + ": " + what + " patches a missing file " + it.key());
        };
        checkPaths(m.manifest.value("patch_on", Json::object()), "patch_on");
        checkPaths(m.manifest.value("patch_off", Json::object()), "patch_off");
        for (const auto& o : m.options) {
            for (const char* k : {"set", "set_on", "set_off"}) checkPaths(o.spec.value(k, Json::object()), "option " + o.id);
            for (const auto& c : o.spec.value("choices", Json::array())) checkPaths(c.value("set", Json::object()), "option " + o.id);
            // every value of it substitutes cleanly
            for (const Json& v : {o.def, o.spec.value("min", Json()), o.spec.value("max", Json())}) {
                if (v.is_null()) continue;
                addPatches(probe, o.spec.value("set", Json::object()), v, at + " option " + o.id);
            }
        }
        errs.insert(errs.end(), probe.errors.begin(), probe.errors.end());
        // what its folders bring
        for (const auto& dir : m.dirs) {
            std::error_code ec;
            for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                if (!it->is_regular_file(ec)) continue;
                const std::string rel = fs::relative(it->path(), dir, ec).generic_string();
                if (rel == "module.json" || it->path().extension() != ".json") continue;
                Json j;
                try {
                    j = parseReal(it->path().generic_string());
                } catch (const std::exception& e) {
                    errs.push_back(at + "/" + rel + ": " + e.what());
                    continue;
                }
                std::vector<std::pair<std::string, std::string>> claims;
                claimsOf(j, rel, claims);
                for (const auto& [c, path] : claims) {
                    auto [ow, fresh] = owner.emplace(c, &m);
                    if (!fresh && ow->second != &m && !conflicting(*ow->second, m))
                        errs.push_back(at + ": " + c + " is also brought by modules/" + ow->second->id);
                    if (path.empty()) {
                        if (!underneath(rel).is_null())
                            errs.push_back(at + ": replaces " + rel + " of the base (bring it with \"_merge\": true, or a new file)");
                    } else if (hasClaim(underneath(rel), path))
                        errs.push_back(at + ": " + c + " is already in the base or the setting (a module adds, it does not change)");
                }
            }
        }
    }
    return errs;
}

} // namespace lr::sim::modules

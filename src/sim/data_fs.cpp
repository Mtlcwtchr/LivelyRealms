#include "sim/data_fs.hpp"

#include "sim/world_modules.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>

namespace lr::sim::data {

namespace fs = std::filesystem;

namespace {

struct State {
    std::mutex mu;
    std::string root;                 // absolute, normalised, no trailing slash
    std::vector<std::string> layers;  // lowest first
    std::uint64_t gen = 0;
    // watched: real path -> stamp (mtime ticks; -1 = absent). Dirs: a hash of their listing.
    std::map<std::string, long long> files;
    std::map<std::string, std::string> dirs;
    std::vector<std::pair<int, std::function<void()>>> listeners;
    int nextId = 1;
    // mountDefault's mod folders: watched too, so a mod dropped in while the game runs joins
    std::vector<std::string> modRoots, extraLayers;
    // LR-288: the world's setting - a layer content/settings/<id>/ right over the base (under the
    // mods), and the base paths its setting.json hides ("species/cultures/" = a folder)
    std::string setting, settingDir;
    std::vector<std::string> modLayers;          // the layers mount() was given (mods)
    std::vector<std::string> hide, keep;         // relative to the base
    // LR-296: the world modules' layers (over the setting, under the mods) and patches by base path
    std::vector<std::string> moduleLayers;
    std::map<std::string, std::vector<Json>> patches;
};

// the layers in order: the setting, the world modules, the mods
void rebuildLayers(State& s) {
    std::vector<std::string> l;
    if (!s.settingDir.empty()) l.push_back(s.settingDir);
    for (const auto& m : s.moduleLayers)
        if (std::find(l.begin(), l.end(), m) == l.end()) l.push_back(m);
    for (const auto& m : s.modLayers)
        if (std::find(l.begin(), l.end(), m) == l.end()) l.push_back(m);
    s.layers = std::move(l);
}

State& st() {
    static State s;
    return s;
}

std::string norm(const std::string& p) {
    if (p.empty()) return p;
    std::error_code ec;
    fs::path a = fs::absolute(fs::path(p), ec);
    if (ec) a = fs::path(p);
    std::string s = a.lexically_normal().generic_string();
    while (s.size() > 1 && s.back() == '/') s.pop_back();
    return s;
}

long long stampOf(const std::string& p) {
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) return -1;
    auto t = fs::last_write_time(p, ec);
    if (ec) return -1;
    return static_cast<long long>(t.time_since_epoch().count()) ^ static_cast<long long>(fs::file_size(p, ec));
}

// The part of `p` under the root ("ai/items.json"), or false when p is not under it.
bool relOf(const State& s, const std::string& p, std::string& rel) {
    if (s.root.empty()) return false;
    const std::string n = norm(p);
    if (n == s.root) {
        rel.clear();
        return true;
    }
    if (n.size() > s.root.size() && n.compare(0, s.root.size(), s.root) == 0 && n[s.root.size()] == '/') {
        rel = n.substr(s.root.size() + 1);
        return true;
    }
    return false;
}

// LR-288: does the setting hide this base path (a file, or anything under a hidden folder)?
bool underAny(const std::vector<std::string>& list, const std::string& rel) {
    for (const auto& h : list) {
        if (h.empty()) continue;
        if (h.back() == '/') {
            if (rel.compare(0, h.size(), h) == 0 || rel + "/" == h) return true;
        } else if (rel == h)
            return true;
    }
    return false;
}
bool hiddenRel(const State& s, const std::string& rel) {
    return !s.hide.empty() && !rel.empty() && underAny(s.hide, rel) && !underAny(s.keep, rel);
}
// a whole base folder hidden (listings skip the base's copy of it)
bool hiddenDir(const State& s, const std::string& rel) { return hiddenRel(s, rel.empty() ? rel : rel + "/"); }

// Every real file a content path stands for, lowest layer first (only existing ones).
std::vector<std::string> stackOf(State& s, const std::string& p, bool watch) {
    std::vector<std::string> out;
    std::string rel;
    if (!relOf(s, p, rel)) {
        const std::string n = norm(p);
        if (watch) s.files[n] = stampOf(n);
        std::error_code ec;
        if (fs::is_regular_file(n, ec)) out.push_back(n);
        return out;
    }
    auto consider = [&](const std::string& dir) {
        const std::string real = rel.empty() ? dir : dir + "/" + rel;
        const long long stamp = stampOf(real);
        if (watch) s.files[real] = stamp;
        if (stamp != -1) out.push_back(real);
    };
    if (!hiddenRel(s, rel)) consider(s.root); // LR-288: a path the setting hides is not read from the base
    for (const auto& l : s.layers) consider(l);
    return out;
}

std::string slurp(const std::string& real) {
    std::ifstream f(real, std::ios::binary);
    std::ostringstream os;
    os << f.rdbuf();
    return os.str();
}

Json parseFile(const std::string& real) {
    std::ifstream f(real, std::ios::binary);
    if (!f) throw std::runtime_error("cannot open " + real);
    try {
        return Json::parse(f, nullptr, true, true); // comments allowed
    } catch (const std::exception& e) {
        throw std::runtime_error(real + ": " + e.what());
    }
}

bool isIdArray(const Json& a) {
    if (!a.is_array() || a.empty()) return false;
    for (const auto& e : a)
        if (!e.is_object() || !e.contains("id")) return false;
    return true;
}

std::string listingHash(const std::string& real) {
    std::error_code ec;
    if (!fs::is_directory(real, ec)) return "-";
    std::vector<std::string> names;
    for (const auto& e : fs::directory_iterator(real, ec)) names.push_back(e.path().filename().generic_string());
    std::sort(names.begin(), names.end());
    std::string h;
    for (const auto& n : names) h += n + "\n";
    return h;
}

std::vector<std::string> splitList(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    for (char ch : s) {
        if (ch == ';') {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else
            cur += ch;
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

} // namespace

void mergeJson(Json& base, const Json& over) {
    if (base.is_object() && over.is_object()) {
        for (const auto& [k, v] : over.items()) {
            if (k == "_merge") continue;
            auto it = base.find(k);
            if (it == base.end()) base[k] = v;
            else mergeJson(*it, v);
        }
        return;
    }
    if (isIdArray(base) && over.is_array()) {
        bool allId = true;
        for (const auto& e : over)
            if (!e.is_object() || !e.contains("id")) allId = false;
        if (allId) {
            for (const auto& e : over) {
                auto same = std::find_if(base.begin(), base.end(), [&](const Json& b) { return b["id"] == e["id"]; });
                if (e.value("_remove", false)) {
                    if (same != base.end()) base.erase(same);
                } else if (same != base.end())
                    mergeJson(*same, e);
                else
                    base.push_back(e);
            }
            return;
        }
    }
    base = over;
}

std::string findContentRoot(const std::string& exePath, const std::string& fallback) {
    auto ok = [](const fs::path& p) {
        std::error_code ec;
        return fs::is_directory(p / "ai", ec);
    };
    if (const char* env = std::getenv("LR_DATA"); env && *env) {
        fs::path p(env);
        if (ok(p / "content")) return norm((p / "content").string());
        if (ok(p)) return norm(p.string());
    }
    if (!exePath.empty()) {
        std::error_code ec;
        fs::path dir = fs::absolute(fs::path(exePath), ec).parent_path();
        if (ok(dir / "data" / "content")) return norm((dir / "data" / "content").string());
        if (ok(dir / "content")) return norm((dir / "content").string());
        // a build tree inside the repo (cmake-build-*/, build/...): content/ a few levels up
        fs::path up = dir;
        for (int i = 0; i < 4 && up.has_parent_path() && up.parent_path() != up; ++i) {
            up = up.parent_path();
            if (ok(up / "content")) return norm((up / "content").string());
        }
    }
    return norm(fallback);
}

std::vector<std::string> discoverMods(const std::vector<std::string>& modRoots) {
    std::vector<std::string> out;
    std::set<std::string> seen;
    for (const auto& r : modRoots) {
        std::error_code ec;
        if (!fs::is_directory(r, ec)) continue;
        std::vector<std::string> names;
        for (const auto& e : fs::directory_iterator(r, ec))
            if (e.is_directory(ec)) names.push_back(e.path().filename().generic_string());
        std::sort(names.begin(), names.end());
        std::vector<std::string> order;
        const fs::path lo = fs::path(r) / "load_order.json";
        if (fs::is_regular_file(lo, ec)) {
            try {
                const Json j = parseFile(lo.string());
                const Json list = j.is_array() ? j : j.value("mods", Json::array());
                for (const auto& n : list)
                    if (n.is_string() && std::find(names.begin(), names.end(), n.get<std::string>()) != names.end())
                        order.push_back(n.get<std::string>());
                // a mod listed as {"off": [...]} stays out; the unlisted follow by name
                const Json off = j.is_object() ? j.value("off", Json::array()) : Json::array();
                for (const auto& n : names)
                    if (std::find(order.begin(), order.end(), n) == order.end() &&
                        std::find(off.begin(), off.end(), Json(n)) == off.end())
                        order.push_back(n);
            } catch (...) {
                order = names;
            }
        } else
            order = names;
        for (const auto& n : order) {
            if (!n.empty() && (n[0] == '.' || n[0] == '_')) continue; // _disabled, .git
            const std::string p = norm((fs::path(r) / n).string());
            if (seen.insert(p).second) out.push_back(p);
        }
    }
    return out;
}

void mount(const std::string& contentRoot, const std::vector<std::string>& layers) {
    State& s = st();
    std::lock_guard<std::mutex> lk(s.mu);
    s.root = norm(contentRoot);
    s.modLayers.clear();
    for (const auto& l : layers) {
        const std::string n = norm(l);
        if (n != s.root && n != s.settingDir) s.modLayers.push_back(n);
    }
    s.setting.clear();   // a new base: the setting is chosen again (setSetting)
    s.settingDir.clear();
    s.hide.clear();
    s.keep.clear();
    s.moduleLayers.clear();
    s.patches.clear();
    s.layers = s.modLayers;
    s.files.clear();
    s.dirs.clear();
}

std::string mountDefault(const std::string& exePath, const std::string& fallback) {
    const std::string root = findContentRoot(exePath, fallback);
    std::vector<std::string> modRoots = {norm((fs::path(root).parent_path() / "mods").string())};
    if (!exePath.empty()) {
        std::error_code ec;
        modRoots.push_back(norm((fs::absolute(fs::path(exePath), ec).parent_path() / "mods").string()));
    }
    std::vector<std::string> layers = discoverMods(modRoots), extra;
    if (const char* env = std::getenv("LR_MODS"); env && *env)
        for (const auto& p : splitList(env)) extra.push_back(norm(p));
    layers.insert(layers.end(), extra.begin(), extra.end());
    mount(root, layers);
    {
        State& s = st();
        std::lock_guard<std::mutex> lk(s.mu);
        s.modRoots = modRoots;
        s.extraLayers = extra;
        for (const auto& r : modRoots) {
            s.dirs[r] = listingHash(r);
            s.files[r + "/load_order.json"] = stampOf(r + "/load_order.json");
        }
    }
    // LR-288: the setting - LR_SETTING, else the default one (an unknown id keeps the default)
    const char* env = std::getenv("LR_SETTING");
    if (!(env && *env && setSetting(env))) setSetting("");
    return root;
}

namespace {

// LR-288: the folder of setting `id`: content/settings/<id>, or the same folder in a mod (the top one)
std::string settingFolder(const State& s, const std::string& id) {
    std::string found;
    std::error_code ec;
    if (id.empty() || id.find('/') != std::string::npos || id.find('\\') != std::string::npos || id[0] == '.') return found;
    const std::string base = s.root + "/settings/" + id;
    if (fs::is_regular_file(base + "/setting.json", ec)) found = base;
    for (const auto& l : s.modLayers)
        if (fs::is_regular_file(l + "/settings/" + id + "/setting.json", ec)) found = l + "/settings/" + id;
    return found;
}

std::vector<std::string> strList(const Json& j, const char* key) {
    std::vector<std::string> out;
    if (j.contains(key) && j[key].is_array())
        for (const auto& v : j[key])
            if (v.is_string()) out.push_back(v.get<std::string>());
    return out;
}

} // namespace

std::vector<Json> listSettings() {
    std::vector<std::string> ids;
    {
        State& s = st();
        std::lock_guard<std::mutex> lk(s.mu);
        std::set<std::string> seen;
        std::vector<std::string> roots = {s.root};
        roots.insert(roots.end(), s.modLayers.begin(), s.modLayers.end());
        for (const auto& r : roots) {
            std::error_code ec;
            const std::string d = r + "/settings";
            s.dirs[d] = listingHash(d);
            if (!fs::is_directory(d, ec)) continue;
            for (const auto& e : fs::directory_iterator(d, ec))
                if (e.is_directory(ec) && seen.insert(e.path().filename().generic_string()).second)
                    ids.push_back(e.path().filename().generic_string());
        }
    }
    std::vector<Json> out;
    for (const auto& id : ids) {
        Json m = settingManifest(id);
        if (m.is_object()) out.push_back(std::move(m));
    }
    std::stable_sort(out.begin(), out.end(), [](const Json& a, const Json& b) {
        return std::make_pair(a.value("order", 100), a.value("id", std::string())) <
               std::make_pair(b.value("order", 100), b.value("id", std::string()));
    });
    return out;
}

Json settingManifest(const std::string& id) {
    std::string dir;
    {
        State& s = st();
        std::lock_guard<std::mutex> lk(s.mu);
        dir = settingFolder(s, id);
        if (!dir.empty()) s.files[dir + "/setting.json"] = stampOf(dir + "/setting.json");
    }
    if (dir.empty()) return Json();
    Json m = parseFile(dir + "/setting.json");
    if (!m.is_object()) return Json();
    m["id"] = id;
    return m;
}

std::string defaultSetting() {
    std::string first;
    for (const Json& m : listSettings()) {
        if (m.value("default", false)) return m.value("id", std::string());
        if (first.empty()) first = m.value("id", std::string());
    }
    return first;
}

bool setSetting(const std::string& id) {
    const std::string want = id.empty() ? defaultSetting() : id;
    Json m = want.empty() ? Json() : settingManifest(want);
    {
        State& s = st();
        std::lock_guard<std::mutex> lk(s.mu);
        const std::string dir = want.empty() ? std::string() : settingFolder(s, want);
        if (!want.empty() && dir.empty()) return false;   // unknown setting: nothing changes
        s.setting = want;
        s.settingDir = norm(dir);
        s.hide = m.is_object() ? strList(m, "hide") : std::vector<std::string>{};
        s.keep = m.is_object() ? strList(m, "keep") : std::vector<std::string>{};
        rebuildLayers(s);
    }
    modules::refresh();   // LR-296: the modules of this setting, by the world's choice
    return true;
}

std::string settingFolderOf(const std::string& id) {
    State& s = st();
    std::lock_guard<std::mutex> lk(s.mu);
    return norm(settingFolder(s, id));
}

std::vector<std::string> modLayers() {
    State& s = st();
    std::lock_guard<std::mutex> lk(s.mu);
    return s.modLayers;
}

void setModuleLayers(const std::vector<std::string>& layers, const std::map<std::string, std::vector<Json>>& patches) {
    State& s = st();
    std::lock_guard<std::mutex> lk(s.mu);
    s.moduleLayers.clear();
    for (const auto& l : layers) s.moduleLayers.push_back(norm(l));
    s.patches = patches;
    rebuildLayers(s);
}

std::vector<std::string> moduleLayers() {
    State& s = st();
    std::lock_guard<std::mutex> lk(s.mu);
    return s.moduleLayers;
}

const std::string& setting() { return st().setting; }

const std::string& contentRoot() { return st().root; }
const std::vector<std::string>& layers() { return st().layers; }

std::vector<std::string> stack(const std::string& path) {
    State& s = st();
    std::lock_guard<std::mutex> lk(s.mu);
    return stackOf(s, path, true);
}

std::string resolve(const std::string& path) {
    State& s = st();
    std::lock_guard<std::mutex> lk(s.mu);
    auto stack = stackOf(s, path, false);
    return stack.empty() ? path : stack.back();
}

bool exists(const std::string& path) {
    State& s = st();
    std::lock_guard<std::mutex> lk(s.mu);
    return !stackOf(s, path, true).empty();
}

bool isDir(const std::string& path) {
    State& s = st();
    std::lock_guard<std::mutex> lk(s.mu);
    std::string rel;
    std::error_code ec;
    if (!relOf(s, path, rel)) return fs::is_directory(path, ec);
    if (!hiddenDir(s, rel) && fs::is_directory(rel.empty() ? s.root : s.root + "/" + rel, ec)) return true;
    for (const auto& l : s.layers)
        if (fs::is_directory(rel.empty() ? l : l + "/" + rel, ec)) return true;
    return false;
}

std::vector<Json> modulePatchesOf(const std::string& path) {
    State& s = st();
    std::lock_guard<std::mutex> lk(s.mu);
    std::string rel;
    if (!s.patches.empty() && relOf(s, path, rel))
        if (auto it = s.patches.find(rel); it != s.patches.end()) return it->second;
    return {};
}

bool readText(const std::string& path, std::string& out) {
    std::vector<std::string> stack;
    {
        State& s = st();
        std::lock_guard<std::mutex> lk(s.mu);
        stack = stackOf(s, path, true);
    }
    if (stack.empty()) return false;
    out = slurp(stack.back());
    return true;
}

Json readJson(const std::string& path) {
    std::vector<std::string> stack;
    std::vector<Json> patches;   // LR-296: the world modules' patches of this file
    {
        State& s = st();
        std::lock_guard<std::mutex> lk(s.mu);
        stack = stackOf(s, path, true);
        std::string rel;
        if (!s.patches.empty() && relOf(s, path, rel))
            if (auto it = s.patches.find(rel); it != s.patches.end()) patches = it->second;
    }
    if (stack.empty()) throw std::runtime_error("cannot open " + path);
    // from the top down to the last layer that replaces; then merge upwards
    size_t from = stack.size() - 1;
    std::vector<Json> parsed(stack.size());
    for (size_t k = stack.size(); k-- > 0;) {
        parsed[k] = parseFile(stack[k]);
        from = k;
        if (!(parsed[k].is_object() && parsed[k].value("_merge", false))) break;
    }
    Json out = parsed[from];
    if (out.is_object()) out.erase("_merge");
    for (size_t k = from + 1; k < stack.size(); ++k) mergeJson(out, parsed[k]);
    for (const Json& p : patches) mergeJson(out, p);
    return out;
}

Json readJsonOr(const std::string& path, Json dflt) {
    if (!exists(path)) return dflt;
    return readJson(path);
}

std::vector<std::string> listFiles(const std::string& dir, const std::string& ext) {
    State& s = st();
    std::lock_guard<std::mutex> lk(s.mu);
    std::vector<std::string> reals;
    std::string rel;
    if (relOf(s, dir, rel)) {
        reals.push_back(rel.empty() ? s.root : s.root + "/" + rel);
        for (const auto& l : s.layers) reals.push_back(rel.empty() ? l : l + "/" + rel);
    } else
        reals.push_back(norm(dir));
    std::set<std::string> names;
    const bool inBase = relOf(s, dir, rel);
    for (size_t ri = 0; ri < reals.size(); ++ri) {
        const std::string& r = reals[ri];
        s.dirs[r] = listingHash(r);
        std::error_code ec;
        if (!fs::is_directory(r, ec)) continue;
        for (const auto& e : fs::directory_iterator(r, ec)) {
            if (!e.is_regular_file(ec)) continue;
            const std::string n = e.path().filename().generic_string();
            if (inBase && ri == 0 && hiddenRel(s, rel.empty() ? n : rel + "/" + n)) continue; // LR-288: hidden by the setting
            if (!ext.empty() && (n.size() < ext.size() || n.compare(n.size() - ext.size(), ext.size(), ext) != 0)) continue;
            names.insert(n);
        }
    }
    return {names.begin(), names.end()};
}

std::vector<std::string> listDirs(const std::string& dir) {
    State& s = st();
    std::lock_guard<std::mutex> lk(s.mu);
    std::vector<std::string> reals;
    std::string rel;
    if (relOf(s, dir, rel)) {
        reals.push_back(rel.empty() ? s.root : s.root + "/" + rel);
        for (const auto& l : s.layers) reals.push_back(rel.empty() ? l : l + "/" + rel);
    } else
        reals.push_back(norm(dir));
    std::set<std::string> names;
    const bool inBase = relOf(s, dir, rel);
    for (size_t ri = 0; ri < reals.size(); ++ri) {
        const std::string& r = reals[ri];
        s.dirs[r] = listingHash(r);
        std::error_code ec;
        if (!fs::is_directory(r, ec)) continue;
        for (const auto& e : fs::directory_iterator(r, ec))
            if (e.is_directory(ec)) {
                const std::string n = e.path().filename().generic_string();
                if (inBase && ri == 0 && hiddenDir(s, rel.empty() ? n : rel + "/" + n)) continue;
                names.insert(n);
            }
    }
    return {names.begin(), names.end()};
}

std::vector<std::string> changed() {
    State& s = st();
    std::lock_guard<std::mutex> lk(s.mu);
    std::vector<std::string> out;
    for (auto& [p, stamp] : s.files) {
        const long long now = stampOf(p);
        if (now != stamp) {
            out.push_back(p);
            stamp = now;
        }
    }
    for (auto& [p, h] : s.dirs) {
        const std::string now = listingHash(p);
        if (now != h) {
            out.push_back(p + "/");
            h = now;
        }
    }
    // a mod folder added, removed or reordered: the layers are found again
    if (!out.empty() && !s.modRoots.empty()) {
        std::vector<std::string> layers = discoverMods(s.modRoots);
        layers.insert(layers.end(), s.extraLayers.begin(), s.extraLayers.end());
        std::vector<std::string> kept;
        for (const auto& l : layers)
            if (l != s.root) kept.push_back(l);
        s.modLayers = kept;
        rebuildLayers(s);   // the setting, the world modules, the mods
    }
    return out;
}

std::uint64_t generation() { return st().gen; }

void reload() {
    if (const std::string cur = setting(); !cur.empty()) setSetting(cur); // LR-288: its setting.json may have changed
    else modules::refresh();   // LR-296: a module.json may have changed
    std::vector<std::function<void()>> calls;
    {
        State& s = st();
        std::lock_guard<std::mutex> lk(s.mu);
        ++s.gen;
        for (const auto& [id, fn] : s.listeners) calls.push_back(fn);
    }
    for (auto& fn : calls) fn();
}

void restoreGeneration(std::uint64_t gen) {
    State& s = st();
    std::lock_guard<std::mutex> lk(s.mu);
    s.gen = gen;
}

std::string cacheKey(const std::string& dir) { return dir + "#" + std::to_string(st().gen); }

int onReload(std::function<void()> fn) {
    State& s = st();
    std::lock_guard<std::mutex> lk(s.mu);
    const int id = s.nextId++;
    s.listeners.emplace_back(id, std::move(fn));
    return id;
}

InFile::InFile(const std::filesystem::path& p, std::ios::openmode) {
    const std::string s = p.string();
    if (!exists(s)) {
        setstate(std::ios::failbit);
        return;
    }
    try {
        str(readJson(s).dump());
    } catch (const std::exception& e) {
        error_ = e.what();
        std::fprintf(stderr, "data: %s\n", error_.c_str());
        setstate(std::ios::failbit);
    }
}

} // namespace lr::sim::data

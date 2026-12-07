// LR-238: the history generator, a line-by-line port of gdd/history/proto/histgen.py.
// The order of every float operation follows the reference (Python evaluates left to
// right; sum() over floats is Neumaier-compensated since Python 3.12 - PySum below), so
// one seed gives the same chronicle and snapshot digest in both. Keep it so: change the
// reference and this file together, and re-run tests/data/history/make_expected.py.
#include "sim/history/histgen.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <stdexcept>
#include <tuple>
#include <string_view>
#include <type_traits>
#include <utility>

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace lr::sim::history {

std::uint64_t splitmix64(std::uint64_t x) {
    x += 0x9E3779B97F4A7C15ull;
    std::uint64_t z = x;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

namespace {

const char* const kSeasons[4] = {"spring", "summer", "autumn", "winter"};
const char* const kVersion = "altera.hist/0.1";

// --- shash(*parts) / unit(*parts): str() of each part, its UTF-8 bytes, then 0xFF
struct Hasher {
    std::uint64_t h = 0;
    void part(std::string_view s) {
        for (unsigned char b : s) h = splitmix64(h ^ b);
        h = splitmix64(h ^ 0xFFull);
    }
};
template <class T> void hpart(Hasher& H, const T& v) {
    if constexpr (std::is_integral_v<T>) H.part(std::to_string(v));
    else H.part(std::string_view(v));
}
template <class... A> std::uint64_t shash(const A&... a) {
    Hasher H;
    (hpart(H, a), ...);
    return H.h;
}
template <class... A> double unit(const A&... a) {
    return static_cast<double>(shash(a...) >> 11) / 9007199254740992.0;
}

// Python's sum() of floats (3.12+): the first float joins the int start by a plain
// add, the rest by Neumaier's compensated summation.
struct PySum {
    bool isFloat = false;
    long long i = 0;
    double f = 0.0, c = 0.0;
    void add(double x) {
        if (!isFloat) {
            isFloat = true;
            f = static_cast<double>(i) + x;
            return;
        }
        const double t = f + x;
        if (std::fabs(f) >= std::fabs(x)) c += (f - t) + x;
        else c += (x - t) + f;
        f = t;
    }
    double value() const {
        if (!isFloat) return static_cast<double>(i);
        return (c != 0.0 && std::isfinite(c)) ? f + c : f;
    }
};

// Python's round(x, n): correctly rounded to n decimals (half-even on exact ties)
double pyRound(double x, int n) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", n, x);
    return std::strtod(buf, nullptr);
}

std::string fmtId(const std::string& kind, int n, int width = 4) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%0*d", width, n);
    return kind + buf;
}

OJ refOr(const char* k, const std::string& id) {
    OJ o = OJ::object();
    o[k] = id.empty() ? OJ(nullptr) : OJ(id);
    return o;
}
OJ P(const std::string& id) { return refOr("p", id); }
OJ S(const std::string& id) { return refOr("s", id); }
OJ D(const std::string& id) { return refOr("d", id); }
OJ T(const char* t, const std::string& id) { return OJ{{"t", t}, {"id", id}}; }
OJ nullable(const std::string& s) { return s.empty() ? OJ(nullptr) : OJ(s); }
template <class X> OJ nullable(const std::optional<X>& v) { return v ? OJ(*v) : OJ(nullptr); }

double num(const OJ& j, const char* k, double def) {
    auto it = j.find(k);
    return it == j.end() || it->is_null() ? def : it->get<double>();
}
bool truthy(const OJ& j, const char* k) {
    auto it = j.find(k);
    if (it == j.end() || it->is_null()) return false;
    if (it->is_boolean()) return it->get<bool>();
    if (it->is_number()) return it->get<double>() != 0.0;
    if (it->is_string()) return !it->get<std::string>().empty();
    return !it->empty();
}
std::string str(const OJ& j, const char* k) {
    auto it = j.find(k);
    return it == j.end() || !it->is_string() ? std::string() : it->get<std::string>();
}

// ---------------------------------------------------------------- data

struct Name {
    std::string c;
    std::vector<std::string> s;
    bool operator==(const Name& o) const { return c == o.c && s == o.s; }
    OJ json() const { return OJ{{"c", c}, {"s", s}}; }
};

struct Culture {
    std::string id, scheme;
    std::map<std::string, double> biomePref, traitWeights, knowledgeBias;
    std::string lineage, residence, succession, punishTheft, punishMurder;
    int marriageMinAge = 16, kinBanDegree = 2;
    double feudTolerance = 0.5;
    std::size_t nOnset = 1, nMid = 1, nEndM = 1, nEndF = 1, nHouse = 1, nPlace = 1;
    double midChance = 0.0;
};

struct TraitDef { double inherit = 0.2, weight = 1.0; };
struct KnowDef {
    std::vector<std::string> requires_;
    std::string start;
    double startChance = 0.0;
    bool family = false, selfTicks = false;
};

struct Rel {
    enum { AFF, ENM, TRUST, FEAR, FRIEND, N };
    double v[N] = {0, 0, 0, 0, 0};
    unsigned has = 0;
};
const char* const kRelKeys[Rel::N] = {"aff", "enm", "trust", "fear", "friend"};

struct Mem {
    std::string ev, type, role;
    double sig = 0.0;
    std::string src;
    double cert = 0.0;
};

struct Person {
    std::string id;
    Name name;
    std::string cul;
    char sex = 'm';
    int born = 0;
    std::optional<int> died;
    std::string cause, father, mother, spouse;
    std::vector<std::string> children;
    std::string dyn, settle, hh;
    std::vector<std::string> traits;   // sorted
    std::set<std::string> knows;        // the reference keeps it sorted
    std::string status;                 // "" (None) | chief | exile | gone
    std::vector<Mem> mem;
    std::map<std::string, Rel> rel;
    std::optional<int> widowed;
    std::string exiledFrom, exiledBy;
    bool has(const std::string& t) const { return std::find(traits.begin(), traits.end(), t) != traits.end(); }
};

struct Relic { std::string id, kind, madeBy, holder; int year = 0; };
struct Dynasty {
    std::string id;
    Name name;
    std::string cul, founder, head, branchOf;
    int created = 0;
    std::optional<int> extinct;
    std::vector<std::string> members;
    std::vector<Relic> relics;
};
struct Household {
    std::string id, settle, head;
    std::vector<std::string> members;
    std::string house, dyn;
    int since = 0;
    std::optional<int> ended;
};
struct Settlement {
    std::string id;
    Name name;
    std::string cul;
    int cx = 0, cy = 0, founded = 0;
    std::string stage, scheme, status;
    std::vector<std::string> households;
    double stock = 0.0, cap = 0.0;
    std::string chief, mandate;
    std::vector<std::string> legends;
    std::vector<int> famines;
    std::optional<int> ended;
    std::optional<double> lastProd;
};
struct MandHist { std::string holder; int from = 0, to = 0; std::string how; };
struct Deposed { std::string dyn; int year = 0; std::string holder; };
struct Mandate {
    std::string id, settle, office;
    OJ powers, keep, contest;
    std::vector<MandHist> history;
    std::string heir, rival;
    std::vector<Deposed> deposed;
    std::string holder, dyn, grantedBy;
    int since = 0;
    std::optional<int> ended;
};
struct Building {
    std::string id, settle, plotId, program, sizeClass;
    int tier = 0, built = 0;
    std::vector<std::pair<int, std::string>> ext;
    double condition = 1.0;
    std::string owner, state;
};
struct Feud { int since = 0; std::string ev, cause; };
struct Event {
    std::string id;
    int y = 0;
    std::string season, type, key;
    OJ args;
    double sig = 0.0;
    std::optional<std::string> place;
    std::vector<std::pair<std::string, std::string>> who;
    bool known = true;
    int pk = 0;   // public_key: 0 absent, 1 null, 2 the key below
    std::string publicKey;
    OJ json() const {
        OJ e = OJ::object();
        e["id"] = id;
        e["y"] = y;
        e["season"] = season;
        e["type"] = type;
        e["key"] = key;
        e["args"] = args;
        e["sig"] = sig;
        e["place"] = place ? OJ(*place) : OJ(nullptr);
        OJ w = OJ::array();
        for (const auto& [p, r] : who) w.push_back(OJ::array({p, r}));
        e["who"] = w;
        e["known"] = known;
        if (pk) e["public_key"] = pk == 1 ? OJ(nullptr) : OJ(publicKey);
        return e;
    }
};

using Key2 = std::pair<std::string, std::string>;
Key2 key2(const std::string& a, const std::string& b) { return a < b ? Key2{a, b} : Key2{b, a}; }

// ---------------------------------------------------------------- map

struct BiomeDef { double fertility = 1.0, wood = 0.0; };

class Map {
public:
    int n = 0, cellM = 250;
    std::map<std::string, BiomeDef> biomes;
    std::vector<double> h, f;
    std::set<std::pair<int, int>> river;   // (x, y)
    std::vector<int> wdist;
    std::vector<std::string> biome;
    std::vector<double> fert, wood, stone;

    Map(const OJ& tw, std::uint64_t seed) {
        cellM = tw.at("cell_m").get<int>();
        n = tw.at("size_m").get<int>() / cellM;
        for (const auto& b : tw.at("biomes"))
            biomes[b.at("id").get<std::string>()] = {b.at("fertility").get<double>(), b.at("wood").get<double>()};
        h.resize(std::size_t(n * n));
        f.resize(std::size_t(n * n));
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) h[at(x, y)] = noise(seed, "h", x, y);
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) f[at(x, y)] = noise(seed, "f", x, y);
        if (truthy(tw, "river")) {
            int x = n / 4 + static_cast<int>(unit(seed, "river0") * n / 2);
            for (int y = 0; y < n; ++y) {
                river.insert({x, y});
                const int step = static_cast<int>(unit(seed, "river", y) * 3) - 1;
                if (step) {
                    const int nx = std::max(1, std::min(n - 2, x + step));
                    river.insert({nx, y});
                    x = nx;
                }
            }
        }
        // _dist: breadth-first from the river cells
        const int INF = 1000000;
        wdist.assign(std::size_t(n * n), INF);
        std::vector<std::pair<int, int>> q(river.begin(), river.end());
        for (auto [x, y] : q) wdist[at(x, y)] = 0;
        for (std::size_t i = 0; i < q.size(); ++i) {
            const auto [x, y] = q[i];
            static const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
            for (int k = 0; k < 4; ++k) {
                const int nx = x + dx[k], ny = y + dy[k];
                if (0 <= nx && nx < n && 0 <= ny && ny < n && wdist[at(nx, ny)] > wdist[at(x, y)] + 1) {
                    wdist[at(nx, ny)] = wdist[at(x, y)] + 1;
                    q.push_back({nx, ny});
                }
            }
        }
        biome.resize(std::size_t(n * n));
        fert.resize(std::size_t(n * n));
        wood.resize(std::size_t(n * n));
        stone.resize(std::size_t(n * n));
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const std::size_t i = at(x, y);
                biome[i] = wdist[i] <= 2 && h[i] < 0.5 ? "marsh" : f[i] > 0.55 ? "forest" : "meadow";
            }
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const std::size_t i = at(x, y);
                const BiomeDef& b = biomes.at(biome[i]);
                double fe = b.fertility + (wdist[i] <= 3 ? 0.2 : 0.0);
                if (river.count({x, y})) fe = 0.0;
                fert[i] = fe;
                wood[i] = b.wood;
                stone[i] = h[i] > 0.68 ? 1.0 : 0.0;
            }
    }

    std::size_t at(int x, int y) const { return static_cast<std::size_t>(y * n + x); }

    double noise(std::uint64_t seed, const char* tag, int x, int y) const {
        double v = 0.0, amp = 1.0, tot = 0.0;
        const int steps[3] = {16, 8, 4};
        for (int o = 0; o < 3; ++o) {
            const int step = steps[o];
            const int gx = x / step, gy = y / step;
            const double tx = static_cast<double>(x % step) / step, ty = static_cast<double>(y % step) / step;
            double c[2][2];
            for (int j = 0; j < 2; ++j)
                for (int i = 0; i < 2; ++i) c[j][i] = unit(seed, tag, o, gx + i, gy + j);
            const double top = c[0][0] * (1 - tx) + c[0][1] * tx;
            const double bot = c[1][0] * (1 - tx) + c[1][1] * tx;
            v += amp * (top * (1 - ty) + bot * ty);
            tot += amp;
            amp *= 0.5;
        }
        return v / tot;
    }

    template <class F> void around(int cx, int cy, int r, F&& fn) const {
        for (int y = std::max(0, cy - r); y < std::min(n, cy + r + 1); ++y)
            for (int x = std::max(0, cx - r); x < std::min(n, cx + r + 1); ++x)
                if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r) fn(x, y);
    }

    OJ rows() const {
        OJ out = OJ::array();
        for (int y = 0; y < n; ++y) {
            std::string row;
            for (int x = 0; x < n; ++x) {
                const std::string& b = biome[at(x, y)];
                row += river.count({x, y}) ? '~' : b == "meadow" ? 'm' : b == "forest" ? 'f' : 'w';
            }
            out.push_back(row);
        }
        return out;
    }
};

double pyDist(int ax, int ay, int bx, int by) {
    // ((dx ** 2 + dy ** 2) ** 0.5): an integer's root, the same in every libm
    return std::sqrt(static_cast<double>((ax - bx) * (ax - bx) + (ay - by) * (ay - by)));
}

// ---------------------------------------------------------------- history

class History {
public:
    const OJ& tw;
    const OJ& Hc;   // tw.history
    const OJ& R;
    std::uint64_t seed;
    int years;
    double vol;
    std::map<std::string, Culture> C;
    std::map<std::string, TraitDef> Tr;
    std::vector<std::set<std::string>> Texcl;
    std::map<std::string, KnowDef> K;
    std::vector<std::string> Khouse, Ksettle;
    Map map;
    std::map<std::string, Person> people;
    std::map<std::string, Household> hh;
    std::map<std::string, Dynasty> dyn;
    std::map<std::string, Settlement> st;
    std::map<std::string, Mandate> mand;
    std::map<std::string, Building> bld;
    std::vector<Event> events;
    std::map<Key2, Feud> feuds;
    std::map<Key2, double> srel;
    OJ repairs = OJ::array();
    std::vector<OJ> stats;
    std::map<std::string, int> ctr;
    int y = 0;
    std::vector<std::pair<std::string, int>> yearStat;
    std::map<std::string, double> famine;

    History(const HistInput& in, std::uint64_t seed_, int years_)
        : tw(in.world), Hc(in.world.at("history")), R(in.rules), seed(seed_), years(years_),
          vol(in.world.at("history").at("volatility").get<double>()), map(in.world, seed_) {
        for (const auto& c : in.cultures.at("cultures")) {
            Culture cu;
            cu.id = c.at("id").get<std::string>();
            cu.scheme = str(c, "settlement_scheme");
            if (c.contains("biome_pref"))
                for (const auto& [k, v] : c.at("biome_pref").items()) cu.biomePref[k] = v.get<double>();
            if (c.contains("trait_weights"))
                for (const auto& [k, v] : c.at("trait_weights").items()) cu.traitWeights[k] = v.get<double>();
            if (c.contains("knowledge_bias"))
                for (const auto& [k, v] : c.at("knowledge_bias").items()) cu.knowledgeBias[k] = v.get<double>();
            const OJ& no = c.at("norms");
            cu.lineage = str(no, "lineage");
            cu.residence = str(no, "residence");
            cu.succession = str(no, "succession");
            cu.punishTheft = str(no, "punish_theft");
            cu.punishMurder = str(no, "punish_murder");
            cu.marriageMinAge = no.value("marriage_min_age", 16);
            cu.kinBanDegree = no.value("kin_ban_degree", 2);
            cu.feudTolerance = num(no, "feud_tolerance", 0.5);
            const OJ& nm = c.at("names");
            cu.nOnset = nm.at("onset").size();
            cu.nMid = nm.at("mid").size();
            cu.nEndM = nm.at("end_m").size();
            cu.nEndF = nm.at("end_f").size();
            cu.nHouse = nm.at("house").size();
            cu.nPlace = nm.at("place").size();
            cu.midChance = num(nm, "mid_chance", 0.0);
            C[cu.id] = std::move(cu);
        }
        for (const auto& t : in.traits.at("traits"))
            Tr[t.at("id").get<std::string>()] = {num(t, "inherit", 0.2), num(t, "weight_in_pool", 1.0)};
        const OJ excl = in.traits.value("exclusive", OJ::array());
        for (const auto& e : excl) {
            std::set<std::string> s;
            for (const auto& x : e) s.insert(x.get<std::string>());
            Texcl.push_back(s);
        }
        for (const auto& k : in.knowledge.at("knowledge")) {
            KnowDef d;
            if (k.contains("requires"))
                for (const auto& r : k.at("requires")) d.requires_.push_back(r.get<std::string>());
            d.start = str(k, "start");
            d.startChance = num(k, "start_chance_adult", 0.0);
            d.family = truthy(k, "family_knowledge");
            d.selfTicks = truthy(k, "self_ticks");
            K[k.at("id").get<std::string>()] = d;
        }
        for (const auto& k : in.knowledge.at("household_must")) Khouse.push_back(k.get<std::string>());
        for (const auto& k : in.knowledge.at("settlement_must")) Ksettle.push_back(k.get<std::string>());
    }

    // --- service
    template <class... A> double r(const A&... tags) const { return unit(seed, y, tags...); }

    std::string nid(const std::string& kind) { return fmtId(kind, ++ctr[kind]); }

    void stat(const std::string& k, int d = 1) {
        for (auto& [kk, v] : yearStat)
            if (kk == k) {
                v += d;
                return;
            }
        yearStat.push_back({k, d});
    }

    int age(const Person& p) const { return y - p.born; }
    std::string stage(const Person& p) const {
        const int a = age(p);
        const OJ& A = R.at("ages");
        return a >= A.at("elder").get<int>() ? "elder" : a >= A.at("adult").get<int>() ? "adult"
                                                       : a >= A.at("youth").get<int>() ? "youth" : "child";
    }
    bool grown(const Person& p) const {
        const std::string s = stage(p);
        return s == "adult" || s == "elder";
    }
    Person& pp(const std::string& id) { return people.at(id); }

    bool alive(const std::string& pid) const {
        auto it = people.find(pid);
        return it != people.end() && !it->second.died && it->second.status != "gone";
    }

    std::vector<std::string> residents(const std::string& sid) const {
        std::vector<std::string> out;
        for (const auto& h : st.at(sid).households) {
            const auto& m = hh.at(h).members;
            out.insert(out.end(), m.begin(), m.end());
        }
        std::sort(out.begin(), out.end());
        return out;
    }
    std::vector<std::string> adults(const std::string& sid) const {
        std::vector<std::string> out;
        for (const auto& p : residents(sid))
            if (grown(people.at(p))) out.push_back(p);
        return out;
    }
    std::set<std::string> knownIn(const std::string& sid) const {
        std::set<std::string> k;
        for (const auto& p : adults(sid)) k.insert(people.at(p).knows.begin(), people.at(p).knows.end());
        return k;
    }
    std::vector<std::string> aliveSt() const {
        std::vector<std::string> out;
        for (const auto& [id, s] : st)
            if (s.status == "alive") out.push_back(id);
        return out;
    }
    double distM(const std::string& a, const std::string& b) const {
        const Settlement &A = st.at(a), &B = st.at(b);
        return pyDist(A.cx, A.cy, B.cx, B.cy) * map.cellM;
    }

    Rel& rel(const std::string& a, const std::string& b) { return pp(a).rel[b]; }
    void radd(const std::string& a, const std::string& b, int key, double v) {
        if (a == b || !alive(a) || !alive(b)) return;
        Rel& r = rel(a, b);
        r.v[key] = std::max(-1.0, std::min(1.0, ((r.has >> key) & 1u ? r.v[key] : 0.0) + v));
        r.has |= 1u << key;
    }
    double rget(const std::string& a, const std::string& b, int key) const {
        auto pi = people.find(a);
        if (pi == people.end()) return 0.0;
        auto it = pi->second.rel.find(b);
        if (it == pi->second.rel.end() || !((it->second.has >> key) & 1u)) return 0.0;
        return it->second.v[key];
    }

    bool kin(const std::string& a, const std::string& b, int degree) const {
        const Person &A = people.at(a), &B = people.at(b);
        auto parents = [&](const Person& p) {
            std::set<std::string> s;
            if (!p.father.empty()) s.insert(p.father);
            if (!p.mother.empty()) s.insert(p.mother);
            return s;
        };
        auto meets = [](const std::set<std::string>& x, const std::set<std::string>& y) {
            for (const auto& v : x)
                if (y.count(v)) return true;
            return false;
        };
        const auto pa = parents(A), pb = parents(B);
        if (pb.count(a) || pa.count(b) || meets(pa, pb)) return true;
        if (degree >= 2) {
            auto ga = pa, gb = pb;
            for (const auto& x : pa) {
                const auto g = parents(people.at(x));
                ga.insert(g.begin(), g.end());
            }
            for (const auto& x : pb) {
                const auto g = parents(people.at(x));
                gb.insert(g.begin(), g.end());
            }
            if (gb.count(a) || ga.count(b) || meets(ga, gb)) return true;
        }
        return false;
    }

    bool exclConflict(const std::string& t, const std::vector<std::string>& out) const {
        for (const auto& e : Texcl) {
            if (!e.count(t)) continue;
            for (const auto& x : e)
                if (x != t && std::find(out.begin(), out.end(), x) != out.end()) return true;
        }
        return false;
    }

    // --- names
    Name nameParts(const std::string& cul, char sex, const std::string& tag) const {
        const Culture& N = C.at(cul);
        Name nm{cul, {}};
        nm.s.push_back("o" + std::to_string(shash(seed, tag, "o") % N.nOnset));
        if (unit(seed, tag, "mc") < N.midChance) nm.s.push_back("i" + std::to_string(shash(seed, tag, "i") % N.nMid));
        nm.s.push_back(sex == 'm' ? "m" + std::to_string(shash(seed, tag, "e") % N.nEndM)
                                  : "f" + std::to_string(shash(seed, tag, "e") % N.nEndF));
        return nm;
    }

    // --- events and memory
    Event& emit(const std::string& etype, OJ args, const std::optional<std::string>& place,
                std::vector<std::pair<std::string, std::string>> who = {}, const std::string& key = {},
                bool known = true, int pk = 0, const std::string& publicKey = {}) {
        const OJ& spec = R.at("events").at(etype);
        Event ev;
        ev.id = fmtId("e", int(events.size()) + 1, 5);
        ev.y = y;
        ev.season = kSeasons[shash(seed, y, events.size()) % 4];
        ev.type = etype;
        ev.key = key.empty() ? "hist.ev." + etype : key;
        ev.args = std::move(args);
        ev.sig = spec.at("sig").get<double>();
        ev.place = place;
        ev.who = std::move(who);
        ev.known = known;
        ev.pk = pk;
        ev.publicKey = publicKey;
        events.push_back(std::move(ev));
        stat(etype);
        const std::string mem = str(spec, "mem");
        if (!mem.empty()) remember(events.back(), mem);
        Event& e = events.back();
        if (truthy(spec, "legend") && e.place && !e.place->empty() && st.count(*e.place))
            st.at(*e.place).legends.push_back(e.id);
        return e;
    }

    void remember(const Event& ev, const std::string& mtype) {
        const OJ& M = R.at("memory");
        std::map<std::string, Mem> got;
        for (const auto& [pid, role] : ev.who)
            if (alive(pid)) got[pid] = Mem{ev.id, mtype, role, ev.sig, "saw", 1.0};
        if (ev.known) {
            const double heard = M.at("heard").get<double>();
            for (const auto& [pid, role] : ev.who) {
                auto pi = people.find(pid);
                if (pi == people.end()) continue;
                const Person& p = pi->second;
                std::set<std::string> near;
                if (hh.count(p.hh)) near.insert(hh.at(p.hh).members.begin(), hh.at(p.hh).members.end());
                near.insert(p.father);
                near.insert(p.mother);
                near.insert(p.spouse);
                near.insert(p.children.begin(), p.children.end());
                near.erase(std::string());
                for (const auto& q : near)
                    if (!got.count(q) && alive(q))
                        got[q] = Mem{ev.id, ev.type == "death" ? "death_kin" : mtype, "kin", ev.sig * heard, "heard", heard};
            }
            if (ev.sig >= M.at("rumor_sig").get<double>() && ev.place && st.count(*ev.place))
                for (const auto& q : residents(*ev.place))
                    if (!got.count(q))
                        got[q] = Mem{ev.id, mtype, "witness", ev.sig * 0.5, "rumor", M.at("rumor").get<double>()};
        }
        for (auto& [q, m] : got) pp(q).mem.push_back(m);
    }

    // --- people
    std::vector<std::string> rollTraits(const std::string& cul, const std::string& tag,
                                        const std::vector<std::string>& parents) const {
        const auto& w = C.at(cul).traitWeights;
        auto wt = [&](const std::string& t) {
            auto it = w.find(t);
            return Tr.at(t).weight * (it == w.end() ? 1.0 : it->second);
        };
        std::vector<std::string> out;
        for (const auto& par : parents)
            for (const auto& t : people.at(par).traits) {
                const double inh = Tr.count(t) ? Tr.at(t).inherit : 0.2;
                if (std::find(out.begin(), out.end(), t) == out.end() && unit(seed, tag, "inh", par, t) < inh &&
                    !exclConflict(t, out))
                    out.push_back(t);
            }
        const std::size_t want = 2 + (unit(seed, tag, "n3") < 0.4 ? 1 : 0);
        int i = 0;
        while (out.size() < want && i < 12) {
            PySum tot;
            for (const auto& [t, d] : Tr) tot.add(wt(t));
            double x = unit(seed, tag, "tr", i) * tot.value();
            std::string pick;
            for (const auto& [t, d] : Tr) {
                pick = t;
                x -= wt(t);
                if (x <= 0) break;
            }
            if (std::find(out.begin(), out.end(), pick) == out.end() && !exclConflict(pick, out)) out.push_back(pick);
            ++i;
        }
        std::sort(out.begin(), out.end());
        return out;
    }

    std::string newPerson(const std::string& cul, char sex, int born, const std::string& d,
                          const std::string& father = {}, const std::string& mother = {}) {
        const std::string pid = nid("p");
        Person p;
        p.id = pid;
        p.name = nameParts(cul, sex, pid);
        p.cul = cul;
        p.sex = sex;
        p.born = born;
        p.father = father;
        p.mother = mother;
        p.dyn = d;
        std::vector<std::string> par;
        if (!father.empty()) par.push_back(father);
        if (!mother.empty()) par.push_back(mother);
        p.traits = rollTraits(cul, pid, par);
        people[pid] = std::move(p);
        dyn.at(d).members.push_back(pid);
        for (const auto& x : par) pp(x).children.push_back(pid);
        return pid;
    }

    bool requiresMet(const Person& p, const KnowDef& k) const {
        for (const auto& r : k.requires_)
            if (!p.knows.count(r)) return false;
        return true;
    }

    void startKnowledge(const std::string& pid) {
        Person& p = pp(pid);
        const int a = age(p);
        const auto& bias = C.at(p.cul).knowledgeBias;
        for (const auto& [k, Kd] : K) {
            const std::string& s = Kd.start;
            bool ok = (s == "all_from_child" && a >= 6) || (s == "all_from_youth" && a >= 12) || (s == "all_adults" && a >= 16);
            if (s.empty() && a >= 16) {
                auto b = bias.find(k);
                ok = unit(seed, "sk", pid, k) < Kd.startChance * (b == bias.end() ? 1.0 : b->second);
            }
            if (ok && requiresMet(p, Kd)) p.knows.insert(k);
        }
    }

    std::string newDynasty(const std::string& cul, const Name& founderName, const std::string& branchOf = {}) {
        const std::string did = nid("d");
        Dynasty d;
        d.id = did;
        d.name = Name{cul, {founderName.s[0], "h" + std::to_string(shash(seed, did) % C.at(cul).nHouse)}};
        d.cul = cul;
        d.branchOf = branchOf;
        d.created = y;
        dyn[did] = std::move(d);
        return did;
    }

    std::string newHousehold(const std::string& sid, const std::string& head, const std::string& d) {
        const std::string hid = nid("h");
        Household h;
        h.id = hid;
        h.settle = sid;
        h.head = head;
        h.dyn = d;
        h.since = y;
        hh[hid] = std::move(h);
        st.at(sid).households.push_back(hid);
        return hid;
    }

    static void eraseOne(std::vector<std::string>& v, const std::string& x) {
        auto it = std::find(v.begin(), v.end(), x);
        if (it != v.end()) v.erase(it);
    }
    static bool contains(const std::vector<std::string>& v, const std::string& x) {
        return std::find(v.begin(), v.end(), x) != v.end();
    }

    void move(const std::string& pid, const std::string& hid) {
        Person& p = pp(pid);
        if (hh.count(p.hh) && contains(hh.at(p.hh).members, pid)) eraseOne(hh.at(p.hh).members, pid);
        auto& m = hh.at(hid).members;
        m.push_back(pid);
        std::sort(m.begin(), m.end());
        p.hh = hid;
        p.settle = hh.at(hid).settle;
    }

    std::string founderFamily(const std::string& cul, const std::string& sid, const std::string& tag) {
        const std::string& lin = C.at(cul).lineage;
        const char hsex = lin == "patrilineal" ? 'm' : 'f';
        const Name tmp = nameParts(cul, hsex, tag + "h");
        const std::string did = newDynasty(cul, tmp);
        const int ha = 20 + static_cast<int>(unit(seed, tag, "ha") * 20);
        const std::string head = newPerson(cul, hsex, y - ha, did);
        pp(head).name = tmp;
        dyn.at(did).founder = dyn.at(did).head = head;
        const std::string hid = newHousehold(sid, head, did);
        move(head, hid);
        const OJ& ppf = Hc.at("people_per_founder");
        const int lo = ppf.at(0).get<int>(), hi = ppf.at(1).get<int>();
        const int size = lo + static_cast<int>(unit(seed, tag, "sz") * (hi - lo + 1));
        if (size >= 2) {
            const char ssex = hsex == 'm' ? 'f' : 'm';
            const int sa = std::max(16, ha + static_cast<int>(unit(seed, tag, "sa") * 9) - 4);
            const std::string sp = newPerson(cul, ssex, y - sa, did);
            pp(sp).spouse = head;
            pp(head).spouse = sp;
            move(sp, hid);
            const std::string fa = hsex == 'm' ? head : sp, mo = hsex == 'm' ? sp : head;
            const int young = std::min(age(pp(mo)), age(pp(fa)));
            for (int i = 0; i < size - 2; ++i) {
                const int ca = static_cast<int>(unit(seed, tag, "ca", i) * std::max(1, std::min(15, young - 16)));
                const std::string c = newPerson(cul, unit(seed, tag, "cs", i) < 0.5 ? 'm' : 'f', y - ca, did, fa, mo);
                move(c, hid);
            }
        }
        for (const auto& q : std::vector<std::string>(hh.at(hid).members)) startKnowledge(q);
        return hid;
    }

    // --- settlements
    std::optional<double> siteScore(const std::string& cul, int x, int y_) const {
        const Map& m = map;
        if (m.river.count({x, y_})) return std::nullopt;
        const double spacing = R.at("politics").at("spacing_m").get<double>();
        for (const auto& [id, s] : st)
            if (pyDist(s.cx, s.cy, x, y_) * m.cellM < spacing) return std::nullopt;
        const std::string& b = m.biome[m.at(x, y_)];
        PySum fert, wood;
        m.around(x, y_, R.at("economy").at("radius_cells").get<int>(), [&](int a, int bb) { fert.add(m.fert[m.at(a, bb)]); });
        m.around(x, y_, 4, [&](int a, int bb) { wood.add(m.wood[m.at(a, bb)]); });
        const int wd = m.wdist[m.at(x, y_)];
        const double water = wd <= 2 ? 3.0 : wd <= 4 ? 1.5 : 0.0;
        const double edge = 3 <= x && x < m.n - 3 && 3 <= y_ && y_ < m.n - 3 ? 1.0 : -3.0;
        const auto& pref = C.at(cul).biomePref;
        auto pi = pref.find(b);
        const double pv = pi == pref.end() ? 0.0 : pi->second;
        return water + fert.value() * 0.12 + wood.value() * 0.04 + pv * 1.5 + edge + unit(seed, "site", cul, x, y_) * 0.6;
    }

    std::optional<std::pair<int, int>> bestSite(const std::string& cul, const std::string& near = {}) const {
        std::optional<std::pair<int, int>> best;
        double bestS = 0.0;
        for (int yy = 0; yy < map.n; ++yy)
            for (int x = 0; x < map.n; ++x) {
                const auto s = siteScore(cul, x, yy);
                if (!s) continue;
                if (!near.empty()) {
                    const Settlement& N = st.at(near);
                    const double d = pyDist(N.cx, N.cy, x, yy) * map.cellM;
                    if (d > R.at("politics").at("raid_range_m").get<double>() * 1.3) continue;
                }
                if (!best || *s > bestS) {
                    best = std::pair<int, int>{x, yy};
                    bestS = *s;
                }
            }
        return best;
    }

    PySum fertAround(int cx, int cy) const {
        PySum cap;
        map.around(cx, cy, R.at("economy").at("radius_cells").get<int>(), [&](int a, int b) { cap.add(map.fert[map.at(a, b)]); });
        return cap;
    }

    std::string newSettlement(const std::string& cul, std::pair<int, int> cell) {
        const std::string sid = nid("s");
        const Culture& N = C.at(cul);
        std::vector<Name> used;
        for (const auto& [id, s] : st) used.push_back(s.name);
        Name nm;
        for (int att = 0; att < 20; ++att) {
            nm = Name{cul, {"o" + std::to_string(shash(seed, sid, att, "o") % N.nOnset),
                            "p" + std::to_string(shash(seed, sid, att, "p") % N.nPlace)}};
            if (std::find(used.begin(), used.end(), nm) == used.end()) break;
        }
        const double cap = fertAround(cell.first, cell.second).value();
        Settlement s;
        s.id = sid;
        s.name = nm;
        s.cul = cul;
        s.cx = cell.first;
        s.cy = cell.second;
        s.founded = y;
        s.stage = "hamlet";
        s.scheme = N.scheme;
        s.status = "alive";
        s.stock = 0.0;
        const OJ& E = R.at("economy");
        s.cap = cap * E.at("cell_cap").get<double>() * E.at("fert_mult").get<double>();
        st[sid] = std::move(s);
        return sid;
    }

    void grant(const std::string& sid, const std::string& pid, const std::string& how) {
        const OJ& M = R.at("mandate").at("chief");
        Settlement& s = st.at(sid);
        std::string mid;
        if (!s.mandate.empty() && mand.count(s.mandate)) {
            Mandate& old = mand.at(s.mandate);
            old.history.push_back({old.holder, old.since, y, old.grantedBy});
            mid = old.id;
        } else {
            mid = nid("m");
            Mandate m;
            m.id = mid;
            m.settle = sid;
            m.office = "chief";
            m.powers = M.at("powers");
            m.keep = M.at("keep");
            m.contest = M.at("contest");
            mand[mid] = std::move(m);
        }
        Mandate& m = mand.at(mid);
        if (!s.chief.empty() && people.count(s.chief))
            if (pp(s.chief).status == "chief") pp(s.chief).status.clear();
        m.holder = pid;
        m.dyn = pp(pid).dyn;
        m.grantedBy = how;
        m.since = y;
        m.heir.clear();
        s.chief = pid;
        s.mandate = mid;
        pp(pid).status = "chief";
        stat("mandate_change");
    }

    // --- the world's beginning
    void begin() {
        yearStat.clear();
        int g = 0;
        for (const auto& grp : Hc.at("start_settlements")) {
            const std::string cul = grp.at("culture").get<std::string>();
            const auto cell = bestSite(cul);
            if (!cell) throw std::runtime_error("history: no site for " + cul);
            const std::string sid = newSettlement(cul, *cell);
            std::vector<std::string> heads;
            for (int i = 0; i < grp.at("founders").get<int>(); ++i) {
                const std::string hid = founderFamily(cul, sid, "f" + std::to_string(g) + "_" + std::to_string(i));
                heads.push_back(hh.at(hid).head);
            }
            ensureCoverage(sid, true);
            const std::string chief = heads[0];
            grant(sid, chief, "founding");
            for (const auto& h : std::vector<std::string>(st.at(sid).households)) buildHouse(h, true);
            emit("founding", OJ{{"a", P(chief)}, {"house", D(pp(chief).dyn)}, {"place", S(sid)}, {"stage", T("stage", "hamlet")}},
                 sid, {{chief, "founder"}}, "hist.ev.founding_first");
            st.at(sid).stock = need(sid) * 0.8;
            ++g;
        }
        stats.push_back(collect());
    }

    void teach(const std::string& pid, const std::string& k) {
        for (const auto& req : K.at(k).requires_) teach(pid, req);
        pp(pid).knows.insert(k);
    }

    std::pair<std::string, std::string> lonePerson(const std::string& cul, const std::string& sid, const std::string& tag) {
        const char sex = unit(seed, tag, "sex") < 0.5 ? 'm' : 'f';
        const Name nm = nameParts(cul, sex, tag);
        const std::string did = newDynasty(cul, nm);
        const std::string pid = newPerson(cul, sex, y - 25 - static_cast<int>(unit(seed, tag, "age") * 15), did);
        pp(pid).name = nm;
        dyn.at(did).founder = dyn.at(did).head = pid;
        const std::string hid = newHousehold(sid, pid, did);
        move(pid, hid);
        startKnowledge(pid);
        return {pid, hid};
    }

    std::vector<std::string> ensureCoverage(const std::string& sid, bool silent) {
        const auto known = knownIn(sid);
        std::vector<std::string> missing;
        for (const auto& k : Ksettle)
            if (!known.count(k)) missing.push_back(k);
        const auto ad = adults(sid);
        for (const auto& k : missing)
            if (silent && !ad.empty()) teach(ad[shash(seed, sid, k) % ad.size()], k);
        for (const auto& h : std::vector<std::string>(st.at(sid).households)) {
            std::vector<std::string> adH;
            for (const auto& p : hh.at(h).members)
                if (grown(pp(p))) adH.push_back(p);
            for (const auto& k : Khouse) {
                if (adH.empty()) continue;
                bool any = false;
                for (const auto& p : adH) any = any || pp(p).knows.count(k);
                if (!any) {
                    teach(adH[0], k);
                    if (!silent) repairs.push_back(OJ{{"kind", "household_learned"}, {"household", h}, {"person", adH[0]}, {"know", k}});
                }
            }
        }
        return missing;
    }

    // --- the year
    double need(const std::string& sid) const {
        const OJ& N = R.at("economy").at("need");
        PySum s;
        for (const auto& p : residents(sid)) s.add(N.at(stage(people.at(p))).get<double>());
        return s.value();
    }

    void economy() {
        const OJ& E = R.at("economy");
        const double hv = E.at("harvest_var").get<double>();
        double wv = (r("weather") - 0.5) * 2 * hv;
        if (years - y < E.value("final_poor_years", 0)) wv = -hv * 1.5;
        famine.clear();
        for (const auto& sid : aliveSt()) {
            Settlement& s = st.at(sid);
            PySum work;
            for (const auto& p : residents(sid)) work.add(E.at("yield").at(stage(pp(p))).get<double>());
            const auto known = knownIn(sid);
            const double tools = known.count("toolmaking") ? 1.0 : E.at("no_tools_mult").get<double>();
            const double local = (r("harvest", sid) - 0.5) * hv;
            double prod = std::min(work.value() * tools, s.cap) * (1 + wv + local);
            prod = std::max(prod, need(sid) * E.at("forage_floor").get<double>());
            bool gran = false;
            for (const auto& [bid, b] : bld)
                if (b.program == "granary" && b.settle == sid && b.state == "standing") gran = true;
            const double spoil = gran ? E.at("granary_spoil").get<double>() : E.at("spoil").get<double>();
            const double nd = need(sid);
            s.lastProd = prod;
            s.stock = s.stock * (1 - spoil) + prod - nd;
            if (s.stock < 0) {
                famine[sid] = std::min(1.0, -s.stock / std::max(nd, 1.0));
                s.stock = 0.0;
                s.famines.push_back(y);
            }
            s.stock = std::min(s.stock, nd * E.at("stock_cap_years").get<double>());
            if (1 + wv + local > 1.22 && !famine.count(sid)) emit("good_harvest", OJ{{"place", S(sid)}}, sid);
        }
    }

    void mortality() {
        const OJ& M = R.at("mortality");
        std::vector<std::pair<std::string, std::string>> dead;
        const double acc = M.at("accident").get<double>();
        for (const auto& sid : aliveSt()) {
            const bool med = knownIn(sid).count("medicine") > 0;
            for (const auto& pid : residents(sid)) {
                const Person& p = pp(pid);
                const int a = age(p);
                double q = 0.0;
                for (const auto& band : M.at("bands"))
                    if (a >= band.at(0).get<int>()) q = band.at(1).get<double>();
                if (a >= R.at("ages").at("max").get<int>()) q = 1.0;
                for (const auto& [t, mult] : M.at("trait_mult").items())
                    if (p.has(t)) q *= mult.get<double>();
                if (hh.at(p.hh).house.empty()) q *= M.at("homeless_mult").get<double>();
                if (med) q *= M.at("medicine_mult").get<double>();
                auto fi = famine.find(sid);
                const double f = fi == famine.end() ? 0.0 : fi->second;
                const std::string sg = stage(p);
                const double fam = f * M.at("famine_add").at(sg == "child" ? "child" : sg == "elder" ? "elder" : "adult").get<double>();
                q += fam + acc;
                if (r("die", pid) < q) {
                    std::string cause;
                    if (fam > 0 && r("cause", pid) < fam / q) cause = "famine";
                    else if (a < 5) cause = "infant";
                    else if (a >= 60 && r("cause2", pid) < 0.75) cause = "age";
                    else if (r("cause3", pid) < acc / q) cause = "accident";
                    else cause = "illness";
                    dead.push_back({pid, cause});
                }
            }
        }
        std::map<std::string, int> deathsBySt;
        for (const auto& [pid, cause] : dead) {
            deathsBySt[pp(pid).settle] += cause == "famine" ? 1 : 0;
            kill(pid, cause);
        }
        for (const auto& [sid, f] : std::map<std::string, double>(famine)) {
            const int n = deathsBySt.count(sid) ? deathsBySt.at(sid) : 0;
            emit("famine", OJ{{"place", S(sid)}, {"n", n}}, sid, {}, n ? std::string() : "hist.ev.famine_nodeaths");
        }
    }

    void kill(const std::string& pid, const std::string& cause, bool placeEv = true) {
        Person& p = pp(pid);
        if (p.died) return;
        const std::string sid = p.settle;
        const auto before = st.count(sid) ? knownIn(sid) : std::set<std::string>();
        p.died = y;
        p.cause = cause;
        stat("deaths");
        stat("death_" + cause);
        if (placeEv)
            emit("death", OJ{{"a", P(pid)}, {"n", age(p)}, {"house", D(p.dyn)}}, sid, {{pid, "deceased"}}, "hist.ev.death." + cause);
        if (!p.spouse.empty() && people.count(p.spouse)) {
            pp(p.spouse).spouse.clear();
            pp(p.spouse).widowed = y;
        }
        if (hh.count(p.hh)) {
            Household& h = hh.at(p.hh);
            if (contains(h.members, pid)) {
                eraseOne(h.members, pid);
                if (h.head == pid) newHead(h.id);
            }
        }
        if (dyn.at(p.dyn).head == pid) dynSuccession(p.dyn, pid);
        if (st.count(sid) && st.at(sid).chief == pid) chiefSuccession(sid, pid);
        if (st.count(sid) && st.at(sid).status == "alive") {
            const auto after = knownIn(sid);
            for (const auto& k : before)
                if (!after.count(k) && (contains(Ksettle, k) || K.at(k).family))
                    emit("knowledge_lost", OJ{{"a", P(pid)}, {"place", S(sid)}, {"know", T("knowledge", k)}}, sid);
        }
    }

    void newHead(const std::string& hid) {
        Household& h = hh.at(hid);
        std::vector<std::string> ad;
        for (const auto& p : h.members)
            if (grown(pp(p))) ad.push_back(p);
        if (!ad.empty()) {
            std::sort(ad.begin(), ad.end(), [&](const std::string& a, const std::string& b) {
                const Person &A = pp(a), &B = pp(b);
                const bool xa = A.dyn != h.dyn, xb = B.dyn != h.dyn;
                if (xa != xb) return xa < xb;
                if (A.born != B.born) return A.born < B.born;
                return a < b;
            });
            h.head = ad[0];
            h.dyn = pp(ad[0]).dyn;
            return;
        }
        const std::string sid = h.settle;
        for (const auto& c : std::vector<std::string>(h.members)) foster(c, sid);
        dissolve(hid);
    }

    void foster(const std::string& pid, const std::string& sid) {
        const Person& p = pp(pid);
        std::optional<std::pair<int, std::string>> best;
        for (const auto& h : st.at(sid).households) {
            const Household& H = hh.at(h);
            if (H.members.empty() || contains(H.members, pid)) continue;
            std::vector<std::string> ad;
            for (const auto& q : H.members)
                if (grown(pp(q))) ad.push_back(q);
            if (ad.empty()) continue;
            bool k = false;
            for (const auto& q : ad) k = k || kin(pid, q, 2);
            const int score = k ? 3 : H.dyn == p.dyn ? 2 : 1;
            if (!best || score > best->first) best = std::pair<int, std::string>{score, h};
        }
        if (best) move(pid, best->second);
    }

    void dissolve(const std::string& hid) {
        Household& h = hh.at(hid);
        if (!h.members.empty()) return;
        eraseOne(st.at(h.settle).households, hid);
        h.ended = y;
        if (!h.house.empty()) bld.at(h.house).owner.clear();
    }

    void dynSuccession(const std::string& did, const std::string& old) {
        Dynasty& d = dyn.at(did);
        std::vector<std::string> live;
        for (const auto& q : d.members)
            if (alive(q) && q != old) live.push_back(q);
        if (live.empty()) {
            d.head.clear();
            d.extinct = y;
            return;
        }
        const Person& op = pp(old);
        std::vector<std::string> kids;
        for (const auto& q : op.children)
            if (contains(live, q)) kids.push_back(q);
        std::vector<std::string> pool = kids.empty() ? live : kids;
        std::sort(pool.begin(), pool.end(), [&](const std::string& a, const std::string& b) {
            const bool xa = !grown(pp(a)), xb = !grown(pp(b));
            if (xa != xb) return xa < xb;
            if (pp(a).born != pp(b).born) return pp(a).born < pp(b).born;
            return a < b;
        });
        d.head = pool[0];
        for (auto& rl : d.relics)
            if (rl.holder == old) {
                rl.holder = pool[0];
                const std::string kind = rl.kind;
                emit("relic_inherited", OJ{{"a", P(pool[0])}, {"house", D(did)}, {"relic", T("relic", kind)}}, pp(pool[0]).settle,
                     {{pool[0], "heir"}});
            }
        Dynasty& d2 = dyn.at(did);
        if (op.died && (d2.founder == old || op.status == "chief") && d2.relics.empty()) {
            if (r("relic", did) < 0.35) {
                static const char* kinds[3] = {"axe", "idol", "cloak"};
                const std::string kind = kinds[shash(seed, did, "relic") % 3];
                d2.relics.push_back(Relic{nid("r"), kind, old, pool[0], y});
                emit("relic_made", OJ{{"a", P(old)}, {"relic", T("relic", kind)}}, op.settle, {{pool[0], "heir"}});
            }
        }
    }

    std::vector<std::string> candidatesRule(const std::string& sid, const std::string& old) {
        const Settlement& s = st.at(sid);
        const std::string& rule = C.at(s.cul).succession;
        const Person& op = pp(old);
        std::vector<std::string> ad;
        for (const auto& q : adults(sid))
            if (q != old && pp(q).status != "exile") ad.push_back(q);
        auto byBorn = [&](const std::string& a, const std::string& b) { return pp(a).born < pp(b).born; };
        if (rule == "eldest_son") {
            std::vector<std::string> sons, kinv;
            for (const auto& q : op.children)
                if (contains(ad, q) && pp(q).sex == 'm') sons.push_back(q);
            std::stable_sort(sons.begin(), sons.end(), byBorn);
            for (const auto& q : ad)
                if (pp(q).dyn == op.dyn) kinv.push_back(q);
            std::stable_sort(kinv.begin(), kinv.end(), byBorn);
            std::vector<std::string> out = sons;
            for (const auto& q : kinv)
                if (!contains(sons, q)) out.push_back(q);
            return out;
        }
        std::vector<std::string> kinv;
        for (const auto& q : ad)
            if (pp(q).dyn == op.dyn || kin(q, old, 1)) kinv.push_back(q);
        return byRespect(kinv, sid);
    }

    std::vector<std::string> byRespect(std::vector<std::string> v, const std::string& sid) {
        std::map<std::string, double> rs;
        for (const auto& q : v) rs[q] = respect(q, sid);
        std::sort(v.begin(), v.end(), [&](const std::string& a, const std::string& b) {
            const double ka = -rs[a], kb = -rs[b];
            if (ka != kb) return ka < kb;
            return a < b;
        });
        return v;
    }

    double respect(const std::string& pid, const std::string& sid) {
        const Person& p = pp(pid);
        const int a = age(p);
        double v = 0.3 + (30 <= a && a <= 60 ? 0.2 : 0.0) + 0.05 * static_cast<double>(p.knows.size()) / 4;
        static const std::pair<const char*, double> tr[6] = {{"proud", 0.05}, {"diligent", 0.1}, {"generous", 0.1},
                                                            {"honest", 0.05}, {"lazy", -0.1}, {"unscrupulous", -0.1}};
        for (const auto& [t, d] : tr)
            if (p.has(t)) v += d;
        for (const auto& q : adults(sid)) v += (rget(q, pid, Rel::AFF) - rget(q, pid, Rel::ENM)) * 0.05;
        return v;
    }

    void chiefSuccession(const std::string& sid, const std::string& old) {
        const std::string mid = st.at(sid).mandate;
        const std::string heir = mand.at(mid).heir;
        const auto cands = candidatesRule(sid, old);
        std::string nw;
        if (!heir.empty() && alive(heir) && pp(heir).settle == sid && grown(pp(heir))) nw = heir;
        else if (!cands.empty()) nw = cands[0];
        else {
            std::vector<std::string> ad;
            for (const auto& q : adults(sid))
                if (q != old) ad.push_back(q);
            if (ad.empty()) {
                st.at(sid).chief.clear();
                return;
            }
            nw = byRespect(ad, sid)[0];
            grant(sid, nw, "acclamation");
            emit("succession", OJ{{"a", P(nw)}, {"b", P(old)}, {"place", S(sid)}}, sid, {{nw, "chief"}}, "hist.ev.succession_acclaimed");
            return;
        }
        std::string rival = mand.at(mid).rival;
        if (!heir.empty() && nw == heir && !cands.empty() && cands[0] != heir) rival = cands[0];
        else if (rival == nw || !(!rival.empty() && alive(rival))) rival.clear();
        grant(sid, nw, "succession");
        mand.at(mid).rival = rival;
        if (!rival.empty()) {
            emit("succession_contested", OJ{{"a", P(nw)}, {"b", P(old)}, {"c", P(rival)}, {"place", S(sid)}}, sid,
                 {{nw, "chief"}, {rival, "rival"}});
            radd(rival, nw, Rel::ENM, 0.4);
        } else {
            emit("succession", OJ{{"a", P(nw)}, {"b", P(old)}, {"place", S(sid)}}, sid, {{nw, "chief"}});
        }
    }

    void births() {
        const OJ& F = R.at("fertility");
        for (const auto& sid : aliveSt()) {
            auto fi = famine.find(sid);
            const double fam = fi == famine.end() ? 0.0 : fi->second;
            for (const auto& pid : residents(sid)) {
                const Person& p = pp(pid);
                if (p.sex != 'f' || !(F.at("min_age").get<int>() <= age(p) && age(p) <= F.at("max_age").get<int>()) || p.spouse.empty())
                    continue;
                const Person& hus = pp(p.spouse);
                if (hus.hh != p.hh) continue;
                int kids = 0;
                for (const auto& c : p.children)
                    if (alive(c)) ++kids;
                double q = std::max(F.at("floor").get<double>(), F.at("base").get<double>() - F.at("per_child").get<double>() * kids) *
                           (fam > 0.2 ? F.at("famine_mult").get<double>() : 1.0);
                q *= std::max(F.at("crowd_floor").get<double>(),
                              F.at("crowd_k").get<double>() - need(sid) / std::max(1.0, st.at(sid).cap));
                if (r("birth", pid) >= q) continue;
                const std::string cul = st.at(sid).cul;
                const std::string d = C.at(cul).lineage == "patrilineal" ? hus.dyn : p.dyn;
                const char sex = r("sex", pid) < 0.51 ? 'm' : 'f';
                const std::string husId = hus.id, hhId = p.hh;
                const std::string c = newPerson(cul, sex, y, d, husId, pid);
                move(c, hhId);
                stat("births");
                emit("birth", OJ{{"child", P(c)}, {"mother", P(pid)}, {"father", P(husId)}}, sid, {{pid, "mother"}, {husId, "father"}});
                if (r("maternal", pid) <
                    R.at("mortality").at("maternal").get<double>() * (knownIn(sid).count("medicine") ? 0.5 : 1.0))
                    kill(pid, "childbirth");
            }
        }
    }

    bool hasOffice(const std::string& pid) { return pp(pid).status == "chief"; }
    bool chiefIn(const std::string& hid) {
        for (const auto& q : hh.at(hid).members)
            if (pp(q).status == "chief") return true;
        return false;
    }
    const Feud* feudOf(const std::string& a, const std::string& b) const {
        auto it = feuds.find(key2(a, b));
        return it == feuds.end() ? nullptr : &it->second;
    }

    void marriages() {
        const OJ& Mr = R.at("marriage");
        std::vector<std::string> single;
        for (const auto& sid : aliveSt())
            for (const auto& pid : residents(sid)) {
                const Person& p = pp(pid);
                const int mn = C.at(p.cul).marriageMinAge;
                if (p.spouse.empty() && age(p) >= mn && age(p) <= 55 && p.status != "exile") single.push_back(pid);
            }
        std::set<std::string> taken;
        for (const auto& pid : single) {
            if (taken.count(pid)) continue;
            const Person& p = pp(pid);
            double seek = Mr.at("seek").get<double>();
            for (const auto& [t, m] : Mr.at("trait_mult").items())
                if (p.has(t)) seek *= m.get<double>();
            if (p.widowed && *p.widowed != 0 && y - *p.widowed < 2) continue;
            if (r("seek", pid) >= seek) continue;
            std::vector<std::pair<double, std::string>> opts;
            for (const auto& q : single) {
                if (taken.count(q) || q == pid) continue;
                const Person& Q = pp(q);
                if (Q.sex == p.sex || std::abs(Q.born - p.born) > Mr.at("max_age_gap").get<int>()) continue;
                if (kin(pid, q, C.at(p.cul).kinBanDegree) || (hasOffice(pid) && hasOffice(q))) continue;
                double w = 1.0 + rget(pid, q, Rel::AFF) - rget(pid, q, Rel::ENM);
                if (Q.settle != p.settle) {
                    if (distM(Q.settle, p.settle) > Mr.at("neighbor_m").get<double>()) continue;
                    w *= Mr.at("other_settlement_w").get<double>();
                }
                if (Q.cul != p.cul) w *= Mr.at("other_culture_w").get<double>();
                if (feudOf(p.dyn, Q.dyn)) w *= 0.3;
                if (w > 0) opts.push_back({w, q});
            }
            if (opts.empty()) continue;
            PySum tot;
            for (const auto& [w, q] : opts) tot.add(w);
            double x = r("match", pid) * tot.value();
            std::string pick;
            for (const auto& [w, q] : opts) {
                pick = q;
                x -= w;
                if (x <= 0) break;
            }
            marry(pid, pick);
            taken.insert(pid);
            taken.insert(pick);
        }
    }

    void marry(const std::string& a, const std::string& b) {
        const std::string hus = pp(a).sex == 'm' ? a : b, wife = pp(a).sex == 'm' ? b : a;
        const std::string& rg = C.at(pp(hus).cul).residence;
        const std::string& rb = C.at(pp(wife).cul).residence;
        const std::string res = rg == rb ? rg : (r("res", hus, wife) < 0.5 ? "patrilocal" : "matrilocal");
        std::string stay = res == "patrilocal" ? hus : wife, mover = res == "patrilocal" ? wife : hus;
        if (hasOffice(mover)) std::swap(stay, mover);
        pp(a).spouse = b;
        pp(b).spouse = a;
        radd(a, b, Rel::AFF, 0.3);
        radd(b, a, Rel::AFF, 0.3);
        const std::string sHh = pp(stay).hh, sSettle = pp(stay).settle, sDyn = pp(stay).dyn;
        const Household& H = hh.at(sHh);
        const std::string oldSettle = pp(mover).settle;
        if (H.head != stay && (int(H.members.size()) >= R.at("housing").at("max_household").get<int>() - 2 || r("split_hh", stay) < 0.5)) {
            const std::string nh = newHousehold(sSettle, stay, sDyn);
            move(stay, nh);
            move(mover, nh);
            buildHouse(nh);
        } else {
            move(mover, sHh);
        }
        for (const auto& h : std::vector<std::string>(st.at(oldSettle).households)) {
            if (hh.at(h).members.empty()) dissolve(h);
            else if (!contains(hh.at(h).members, hh.at(h).head)) newHead(h);
        }
        const std::string sid = pp(stay).settle;
        stat("marriages");
        emit("marriage", OJ{{"a", P(hus)}, {"b", P(wife)}, {"place", S(sid)}}, sid, {{hus, "groom"}, {wife, "bride"}});
        const std::string da = pp(a).dyn, db = pp(b).dyn;
        std::set<std::string> chiefs;
        bool chiefsNone = false;
        for (const auto& s : aliveSt()) {
            if (st.at(s).mandate.empty()) chiefsNone = true;
            else chiefs.insert(mand.at(st.at(s).mandate).dyn);
        }
        (void)chiefsNone;
        if (feudOf(da, db)) {
            feuds.erase(key2(da, db));
            emit("feud_end", OJ{{"a", P(hus)}, {"b", P(wife)}, {"house", D(da)}, {"house2", D(db)}}, sid,
                 {{hus, "groom"}, {wife, "bride"}}, "hist.ev.feud_end.marriage");
        } else if (chiefs.count(da) && chiefs.count(db) && da != db) {
            emit("alliance", OJ{{"a", P(hus)}, {"b", P(wife)}, {"house", D(da)}, {"house2", D(db)}}, sid, {{hus, "groom"}, {wife, "bride"}});
            const auto al = aliveSt();
            for (const auto& s1 : al)
                for (const auto& s2 : al) {
                    if (!(s1 < s2)) continue;
                    const std::set<std::string> pair{mand.at(st.at(s1).mandate).dyn, mand.at(st.at(s2).mandate).dyn};
                    if (pair == std::set<std::string>{da, db}) {
                        auto it = srel.find({s1, s2});
                        srel[{s1, s2}] = (it == srel.end() ? 0.0 : it->second) - 0.4;
                    }
                }
        }
    }

    void learning() {
        const OJ& L = R.at("learning");
        for (const auto& sid : aliveSt()) {
            const auto res = residents(sid);
            for (const auto& pid : res) {
                Person& p = pp(pid);
                const int a = age(p);
                if (a < 6) continue;
                const auto& bias = C.at(p.cul).knowledgeBias;
                std::vector<std::string> hhm;
                for (const auto& q : hh.at(p.hh).members)
                    if (q != pid) hhm.push_back(q);
                int learned = 0;
                for (const auto& [k, Kd] : K) {
                    if (p.knows.count(k)) continue;
                    if (!requiresMet(p, Kd)) continue;
                    const std::string& s = Kd.start;
                    if (s == "all_from_child" || (s == "all_from_youth" && a >= 12) || (s == "all_adults" && a >= 16)) {
                        p.knows.insert(k);
                        continue;
                    }
                    if (a < 12 || learned >= L.at("per_year").get<int>()) continue;
                    const bool fam = Kd.family;
                    std::vector<std::string> teachH, teachS;
                    for (const auto& q : hhm)
                        if (pp(q).knows.count(k)) teachH.push_back(q);
                    for (const auto& q : res)
                        if (q != pid && pp(q).knows.count(k) &&
                            (!fam || L.at("family_knowledge_outside_kin").get<bool>() || pp(q).dyn == p.dyn))
                            teachS.push_back(q);
                    double q = !teachH.empty() ? L.at("household").get<double>()
                               : !teachS.empty() ? L.at("settlement").get<double>()
                                                 : (Kd.selfTicks ? L.at("self").get<double>() : 0.0);
                    auto bi = bias.find(k);
                    q *= (bi == bias.end() ? 1.0 : bi->second) *
                         (p.has("curious") && teachS.empty() ? L.at("curious_mult").get<double>() : 1.0);
                    q *= a >= 30 ? L.at("adult_mult").get<double>() : 1.0;
                    if (r("learn", pid, k) < q) {
                        p.knows.insert(k);
                        ++learned;
                        if (!teachH.empty() && fam) {
                            const std::string t = teachH[0];
                            emit("learned_family", OJ{{"a", P(t)}, {"b", P(pid)}, {"know", T("knowledge", k)}}, sid,
                                 {{t, "teacher"}, {pid, "learner"}});
                        } else if (teachH.empty() && teachS.empty()) {
                            emit("discovered", OJ{{"a", P(pid)}, {"know", T("knowledge", k)}}, sid, {{pid, "discoverer"}});
                        }
                    }
                }
            }
        }
    }

    // --- buildings (BLUEPRINTS §5.4 stubs)
    void buildHouse(const std::string& hid, bool silent = false) {
        const std::string sid = hh.at(hid).settle;
        const auto k = knownIn(sid);
        const std::string prog = k.count("building") && k.count("woodcutting") && k.count("toolmaking") ? "cottage" : "hut";
        const std::string bid = addBuilding(sid, prog, hid);
        Household& h = hh.at(hid);
        h.house = bid;
        if (!silent && !h.head.empty()) {
            const std::string head = h.head;
            emit("house_built", OJ{{"a", P(head)}, {"prog", T("program", prog)}, {"place", S(sid)}}, sid, {{head, "builder"}});
        }
    }

    std::string addBuilding(const std::string& sid, const std::string& prog, const std::string& owner) {
        const std::string bid = nid("b");
        int n = 0;
        for (const auto& [id, b] : bld)
            if (b.settle == sid) ++n;
        Building b;
        b.id = bid;
        b.settle = sid;
        b.plotId = sid + ".plot" + fmtId("", n, 2);
        b.program = prog;
        b.sizeClass = prog == "hut" ? "s" : prog == "cottage" ? "m" : prog == "longhouse" ? "l" : "m";
        b.tier = prog == "hut" ? 0 : 1;
        b.built = y;
        b.condition = 1.0;
        b.owner = owner;
        b.state = "standing";
        bld[bid] = std::move(b);
        return bid;
    }

    static bool isHome(const std::string& prog) { return prog == "hut" || prog == "cottage" || prog == "longhouse"; }

    void housing() {
        const OJ& Hs = R.at("housing");
        const double d0 = Hs.at("decay").at(0).get<double>(), d1 = Hs.at("decay").at(1).get<double>();
        const double abandonedDecay = Hs.at("abandoned_decay").get<double>();
        for (auto& [bid, b] : bld) {
            if (b.state != "standing") continue;
            double d = b.owner.empty() && isHome(b.program) ? abandonedDecay : d0 + (d1 - d0) * r("decay", bid);
            if (st.at(b.settle).status != "alive") d = abandonedDecay;
            b.condition -= d;
            if (!b.owner.empty() && hh.count(b.owner) && !hh.at(b.owner).head.empty() && pp(hh.at(b.owner).head).has("diligent"))
                b.condition = std::min(1.0, b.condition + Hs.at("repair_diligent").get<double>());
            if (b.condition < Hs.at("ruin_below").get<double>()) {
                b.state = "ruin";
                if (!b.owner.empty() && hh.count(b.owner)) hh.at(b.owner).house.clear();
                b.owner.clear();
                if (st.at(b.settle).status == "alive") {
                    const std::string s = b.settle;
                    emit("house_ruined", OJ{{"place", S(s)}}, s);
                }
            }
        }
        for (const auto& sid : aliveSt()) {
            std::vector<std::string> hs = st.at(sid).households;
            std::sort(hs.begin(), hs.end());
            for (const auto& hid : hs) {
                Household& h = hh.at(hid);
                if (h.house.empty()) {
                    std::string free;
                    for (const auto& [id, b] : bld)
                        if (b.settle == sid && b.owner.empty() && b.state == "standing" && isHome(b.program)) {
                            free = id;
                            break;
                        }
                    if (!free.empty()) {
                        h.house = free;
                        bld.at(free).owner = hid;
                    } else if (r("build", hid) < 0.6) {
                        buildHouse(hid);
                    }
                } else if (h.members.size() > 6 && bld.at(h.house).program == "cottage" && r("extend", hid) < 0.15) {
                    bld.at(h.house).ext.push_back({y, "bedroom"});
                }
            }
            const int pop = int(residents(sid).size());
            const auto k = knownIn(sid);
            std::set<std::string> have;
            for (const auto& [id, b] : bld)
                if (b.settle == sid && b.state == "standing") have.insert(b.program);
            for (const auto& pub : Hs.at("public")) {
                const std::string prog = pub.at("program").get<std::string>();
                if (!have.count(prog) && pop >= pub.at("pop").get<int>() && k.count(pub.at("knows").get<std::string>()) &&
                    r("pub", sid, prog) < 0.3) {
                    addBuilding(sid, prog, "settlement");
                    emit("public_built", OJ{{"prog", T("program", prog)}, {"place", S(sid)}}, sid);
                    have.insert(prog);
                }
            }
            const OJ& up = Hs.at("stage_up").at("village");
            bool needsOk = true;
            for (const auto& n : up.at("needs")) needsOk = needsOk && have.count(n.get<std::string>());
            if (st.at(sid).stage == "hamlet" && pop >= up.at("pop").get<int>() && needsOk) {
                st.at(sid).stage = "village";
                emit("stage_up", OJ{{"place", S(sid)}}, sid);
            }
        }
    }

    // --- society
    double compat(const std::string& a, const std::string& b) const {
        const Person &A = people.at(a), &B = people.at(b);
        double c = 0.0;
        for (const Person* Pp : {&A, &B}) {
            c += Pp->has("sociable") ? 0.25 : 0.0;
            c -= Pp->has("loner") ? 0.2 : 0.0;
            c += Pp->has("generous") ? 0.15 : 0.0;
        }
        if (A.dyn == B.dyn) c += 0.3;
        if (A.has("proud") && B.has("proud")) c -= 0.4;
        if ((A.has("honest") && B.has("unscrupulous")) || (B.has("honest") && A.has("unscrupulous"))) c -= 0.4;
        if (feudOf(A.dyn, B.dyn)) c -= 0.8;
        if (A.cul != B.cul) c -= 0.2;
        return c;
    }

    void social() {
        const OJ& S_ = R.at("social");
        const double step = S_.at("affinity_step").get<double>();
        for (const auto& sid : aliveSt()) {
            const auto ad = adults(sid);
            if (ad.size() < 2) continue;
            const int pairs = static_cast<int>(static_cast<double>(ad.size()) * S_.at("pairs_per_person").get<double>());
            for (int i = 0; i < pairs; ++i) {
                const std::string a = ad[shash(seed, y, sid, i, "a") % ad.size()];
                const std::string b = ad[shash(seed, y, sid, i, "b") % ad.size()];
                if (a == b || !alive(a) || !alive(b)) continue;
                const double c = compat(a, b) + (r("mood", sid, i) - 0.5) * 0.8;
                if (c >= 0) {
                    radd(a, b, Rel::AFF, step * c * 2);
                    radd(b, a, Rel::AFF, step * c * 2);
                } else {
                    radd(a, b, Rel::ENM, -step * c * 2);
                    radd(b, a, Rel::ENM, -step * c * 2);
                }
                const double friendAt = S_.at("friend_at").get<double>();
                if (rget(a, b, Rel::AFF) > friendAt && rget(b, a, Rel::AFF) > friendAt && !rget(a, b, Rel::FRIEND)) {
                    Rel& ra = rel(a, b);
                    ra.v[Rel::FRIEND] = 1.0;
                    ra.has |= 1u << Rel::FRIEND;
                    Rel& rb = rel(b, a);
                    rb.v[Rel::FRIEND] = 1.0;
                    rb.has |= 1u << Rel::FRIEND;
                    emit("friendship", OJ{{"a", P(a)}, {"b", P(b)}}, sid, {{a, "friend"}, {b, "friend"}});
                }
                const double e = rget(a, b, Rel::ENM);
                if (e > S_.at("brawl_at").get<double>() && r("brawl", a, b) < 0.25) {
                    emit("brawl", OJ{{"a", P(a)}, {"b", P(b)}}, sid, {{a, "fighter"}, {b, "fighter"}});
                    radd(b, a, Rel::ENM, 0.1);
                }
                const Person& A = pp(a);
                if (e > S_.at("murder_at").get<double>() && (A.has("proud") || A.has("stubborn") || A.has("unscrupulous")) &&
                    r("murder", a, b) < S_.at("murder_base").get<double>() * vol * 2)
                    murder(sid, a, b);
            }
            thefts(sid);
        }
    }

    void murder(const std::string& sid, const std::string& a, const std::string& b) {
        const OJ& S_ = R.at("social");
        const bool known = r("witness", a, b) < S_.at("witness").get<double>();
        emit("murder", OJ{{"a", P(a)}, {"b", P(b)}, {"place", S(sid)}}, sid, {{a, "killer"}, {b, "victim"}}, {}, known,
             known ? 1 : 2, "hist.ev.murder.secret");
        std::vector<std::string> vk;
        {
            const Person& B = pp(b);
            for (const auto& q : {B.spouse, B.father, B.mother})
                if (!q.empty()) vk.push_back(q);
            for (const auto& q : B.children)
                if (!q.empty()) vk.push_back(q);
        }
        kill(b, "murder", false);
        for (const auto& q : vk) radd(q, a, Rel::ENM, known ? 0.8 : 0.0);
        if (!known) return;
        const std::string chief = st.at(sid).chief;
        const Culture& norms = C.at(st.at(sid).cul);
        const std::string da = pp(a).dyn, db = pp(b).dyn;
        if (norms.punishMurder == "exile" && !chief.empty() && chief != a) exile(sid, chief, a);
        if (da != db && (norms.punishMurder == "feud" || r("feud", a, b) < norms.feudTolerance) && !feudOf(da, db)) {
            std::vector<std::pair<std::string, std::string>> who;
            for (const auto& q : vk)
                if (alive(q)) who.push_back({q, "kin"});
            const std::string evId = emit("feud_start", OJ{{"house", D(db)}, {"house2", D(da)}}, sid, who).id;
            feuds[key2(da, db)] = Feud{y, evId, "murder"};
        }
    }

    void exile(const std::string& sid, const std::string& judge, const std::string& pid) {
        emit("exile", OJ{{"a", P(judge)}, {"b", P(pid)}, {"place", S(sid)}}, sid, {{judge, "judge"}, {pid, "exiled"}});
        Person& p = pp(pid);
        std::vector<std::string> others;
        for (const auto& s : aliveSt())
            if (s != sid) others.push_back(s);
        sortByCultureDist(others, p.cul, sid);
        if (!p.spouse.empty() && alive(p.spouse)) {
            pp(p.spouse).spouse.clear();
            p.spouse.clear();
        }
        const std::string oldh = p.hh;
        if (!others.empty()) {
            const std::string nh = newHousehold(others[0], pid, p.dyn);
            move(pid, nh);
            buildHouse(nh, true);
            p.status = "exile";
            p.exiledFrom = sid;
            p.exiledBy = judge;
            radd(pid, judge, Rel::ENM, 0.7);
        } else {
            eraseOne(hh.at(oldh).members, pid);
            p.status = "gone";
        }
        if (hh.count(oldh)) {
            if (hh.at(oldh).members.empty()) dissolve(oldh);
            else if (hh.at(oldh).head == pid) newHead(oldh);
        }
        if (st.at(sid).chief == pid) chiefSuccession(sid, pid);
        if (dyn.at(p.dyn).head == pid && p.status == "gone") dynSuccession(p.dyn, pid);
    }

    void sortByCultureDist(std::vector<std::string>& v, const std::string& cul, const std::string& from) const {
        std::sort(v.begin(), v.end(), [&](const std::string& a, const std::string& b) {
            const bool xa = st.at(a).cul != cul, xb = st.at(b).cul != cul;
            if (xa != xb) return xa < xb;
            const double da = distM(a, from), db = distM(b, from);
            if (da != db) return da < db;
            return a < b;
        });
    }

    void thefts(const std::string& sid) {
        const OJ& S_ = R.at("social");
        auto fi = famine.find(sid);
        const bool hungry = (fi == famine.end() ? 0.0 : fi->second) > 0 || st.at(sid).stock < need(sid) * 0.15;
        for (const auto& pid : adults(sid)) {
            if (!alive(pid) || !pp(pid).has("unscrupulous")) continue;
            const double q = S_.at("theft_base").get<double>() * vol * (hungry ? 2.0 : 0.3);
            if (r("theft", pid) >= q) continue;
            std::vector<std::string> vict;
            for (const auto& h : st.at(sid).households) {
                const Household& H = hh.at(h);
                if (H.dyn != pp(pid).dyn && !H.head.empty() && H.head != pid) vict.push_back(H.head);
            }
            if (vict.empty()) continue;
            const std::string v = vict[shash(seed, y, pid, "v") % vict.size()];
            const bool known = r("thw", pid) < S_.at("witness").get<double>();
            emit("theft", OJ{{"a", P(pid)}, {"b", P(v)}}, sid, {{pid, "thief"}, {v, "victim"}}, {}, known, known ? 1 : 2,
                 "hist.ev.theft.secret");
            if (!known) continue;
            radd(v, pid, Rel::ENM, 0.4);
            const std::string chief = st.at(sid).chief;
            const std::string& how = C.at(st.at(sid).cul).punishTheft;
            if (how == "blood_price") {
                emit("blood_price", OJ{{"a", chief.empty() ? P(v) : P(chief)}, {"b", P(pid)}, {"house", D(pp(v).dyn)}}, sid,
                     {{pid, "culprit"}, {v, "victim"}});
                radd(v, pid, Rel::ENM, -0.2);
            } else if (!chief.empty() && chief != pid) {
                emit("punished", OJ{{"a", P(chief)}, {"b", P(pid)}}, sid, {{chief, "judge"}, {pid, "culprit"}});
                radd(pid, chief, Rel::ENM, 0.2);
            }
        }
    }

    bool anyAlive(const std::string& did) const {
        for (const auto& q : dyn.at(did).members)
            if (alive(q)) return true;
        return false;
    }

    void feudDecay() {
        const OJ& S_ = R.at("social");
        std::vector<Key2> keys;
        for (const auto& [k, f] : feuds) keys.push_back(k);
        for (const auto& k : keys) {
            const Feud f = feuds.at(k);
            const auto& [a, b] = k;
            const bool dead = !anyAlive(a) || !anyAlive(b);
            if (dead || (y - f.since > S_.at("feud_end_years").get<int>() && r("feud_end", a, b) < S_.at("feud_end_chance").get<double>())) {
                const Key2 kk = k;
                feuds.erase(kk);
                if (!dead)
                    emit("feud_end", OJ{{"house", D(kk.first)}, {"house2", D(kk.second)}}, std::nullopt, {}, "hist.ev.feud_end.time");
            }
        }
    }

    // --- power, settling, raids
    double legitimacy(const std::string& sid) {
        const Settlement& s = st.at(sid);
        const std::string c = s.chief;
        if (c.empty()) return 0.0;
        const Person& p = pp(c);
        const Mandate& m = mand.at(s.mandate);
        const int a = age(p);
        int kinN = 0;
        for (const auto& q : adults(sid))
            if (pp(q).dyn == p.dyn) ++kinN;
        double v = 0.35 + 0.06 * std::min(5, kinN) + (30 <= a && a <= 60 ? 0.1 : a < 25 ? -0.1 : a > 70 ? -0.15 : 0.0);
        int fam = 0;
        for (int fy : s.famines)
            if (fy > y - 5 && fy >= m.since) ++fam;
        v -= 0.1 * fam;
        v += m.grantedBy == "founding" ? 0.1 : m.grantedBy == "seizure" ? -0.05 : 0.0;
        v += respect(c, sid) * 0.2;
        return std::max(0.0, std::min(1.0, v));
    }

    void politics() {
        const OJ& Pp = R.at("politics");
        for (const auto& sid : aliveSt()) {
            std::string c = st.at(sid).chief;
            if (!c.empty() && !alive(c)) {
                chiefSuccession(sid, c);
                c = st.at(sid).chief;
            }
            if (c.empty()) {
                const auto ad = adults(sid);
                if (!ad.empty()) grant(sid, byRespect(ad, sid)[0], "acclamation");
                continue;
            }
            const std::string mid = st.at(sid).mandate;
            if (age(pp(c)) >= Pp.at("heir_name_age").get<int>() && mand.at(mid).heir.empty()) {
                const auto cands = candidatesRule(sid, c);
                if (!cands.empty()) {
                    std::string heir = cands[0];
                    std::vector<std::string> kids;
                    for (const auto& q : pp(c).children)
                        if (contains(cands, q)) kids.push_back(q);
                    if ((pp(c).has("proud") || pp(c).has("fickle")) && kids.size() > 1 && r("fav", c) < 0.3) {
                        heir = kids[shash(seed, c, "fav") % kids.size()];
                        mand.at(mid).rival = cands[0] != heir ? cands[0] : std::string();
                    }
                    mand.at(mid).heir = heir;
                    emit("heir_named", OJ{{"a", P(c)}, {"b", P(heir)}}, sid, {{c, "chief"}, {heir, "heir"}});
                }
            }
            tryCoup(sid);
            trySplit(sid);
        }
        raids();
        for (const auto& sid : aliveSt())
            if (int(residents(sid).size()) < Pp.at("abandon_below").get<int>()) abandon(sid);
        if (y % Pp.at("newcomer_every").get<int>() == 0) newcomers();
    }

    void tryCoup(const std::string& sid) {
        const OJ& Pp = R.at("politics");
        const std::string c = st.at(sid).chief;
        if (legitimacy(sid) >= Pp.at("legit_low").get<double>()) return;
        std::optional<std::pair<double, std::string>> best;
        const auto ad = adults(sid);
        for (const auto& q : ad) {
            const Person& Q = pp(q);
            if (q == c || Q.dyn == pp(c).dyn || Q.status == "exile" || age(Q) > 65) continue;
            static const std::pair<const char*, double> tr[4] = {{"proud", 0.25}, {"stubborn", 0.15}, {"diligent", 0.1}, {"honest", -0.1}};
            PySum s;
            for (const auto& [t, d] : tr)
                if (Q.has(t)) s.add(d);
            double sc = 0.3 + s.value();
            int same = 0;
            for (const auto& x : ad)
                if (pp(x).dyn == Q.dyn) ++same;
            sc += 0.05 * same + rget(q, c, Rel::ENM) * 0.5;
            if (!best || sc > best->first) best = std::pair<double, std::string>{sc, q};
        }
        if (!best || best->first < Pp.at("challenger_min").get<double>() ||
            r("coup", sid) >= Pp.at("coup_base").get<double>() * vol * 2)
            return;
        const std::string ch = best->second;
        double supCh = 0.0, supC = 0.0;
        for (const auto& q : ad) {
            if (q == ch || q == c) continue;
            supCh += std::max(0.0, rget(q, ch, Rel::AFF)) + (pp(q).dyn == pp(ch).dyn ? 0.3 : 0) + std::max(0.0, rget(q, c, Rel::ENM));
            supC += std::max(0.0, rget(q, c, Rel::AFF)) + (pp(q).dyn == pp(c).dyn ? 0.3 : 0) + std::max(0.0, rget(q, ch, Rel::ENM));
        }
        if (supCh > supC) {
            mand.at(st.at(sid).mandate).deposed.push_back({pp(c).dyn, y, c});
            emit("coup", OJ{{"a", P(ch)}, {"b", P(c)}, {"place", S(sid)}}, sid, {{ch, "usurper"}, {c, "deposed"}});
            grant(sid, ch, "seizure");
            radd(c, ch, Rel::ENM, 0.9);
            for (const auto& q : std::vector<std::string>(dyn.at(pp(c).dyn).members)) radd(q, ch, Rel::ENM, 0.5);
        } else {
            emit("coup_failed", OJ{{"a", P(ch)}, {"b", P(c)}, {"place", S(sid)}}, sid, {{ch, "usurper"}, {c, "chief"}});
            exile(sid, c, ch);
        }
    }

    void trySplit(const std::string& sid) {
        const OJ& Pp = R.at("politics");
        const int pop = int(residents(sid).size());
        if (pop < Pp.at("split_min_pop").get<int>() || int(aliveSt().size()) >= Hc.at("settlement_count_max").get<int>()) return;
        Settlement* s = &st.at(sid);
        const bool crowded = need(sid) > s->cap * Pp.at("split_pop_frac").get<double>();
        bool tension = false;
        for (const auto& h : s->households)
            if (!hh.at(h).head.empty() && rget(hh.at(h).head, s->chief, Rel::ENM) > 0.4) tension = true;
        if (!(crowded || tension) || r("split", sid) >= Pp.at("split_base").get<double>() * (0.5 + vol)) return;
        std::vector<std::string> heads;
        for (const auto& h : s->households) {
            const std::string& hd = hh.at(h).head;
            if (!hd.empty() && hd != s->chief && stage(pp(hd)) == "adult") heads.push_back(hd);
        }
        if (heads.empty()) return;
        std::map<std::string, double> key;
        for (const auto& q : heads) key[q] = -(respect(q, sid) + rget(q, s->chief, Rel::ENM) + (pp(q).has("proud") ? 0.2 : 0));
        std::sort(heads.begin(), heads.end(), [&](const std::string& a, const std::string& b) {
            if (key[a] != key[b]) return key[a] < key[b];
            return a < b;
        });
        const std::string leader = heads[0];
        const auto cell = bestSite(s->cul, sid);
        if (!cell) return;
        const std::string Lhh = pp(leader).hh;
        if (chiefIn(Lhh)) return;
        std::vector<std::string> fol;
        for (const auto& h : s->households) {
            const std::string& hd = hh.at(h).head;
            if (!hd.empty() && hd != leader && hd != s->chief && !chiefIn(h) &&
                (rget(hd, leader, Rel::AFF) > 0.1 || hh.at(h).dyn == pp(leader).dyn))
                fol.push_back(h);
        }
        std::map<std::string, double> fk;
        for (const auto& h : fol) fk[h] = -rget(hh.at(h).head, leader, Rel::AFF);
        std::sort(fol.begin(), fol.end(), [&](const std::string& a, const std::string& b) {
            if (fk[a] != fk[b]) return fk[a] < fk[b];
            return a < b;
        });
        if (int(fol.size()) > Pp.at("followers_max").get<int>()) fol.resize(std::size_t(Pp.at("followers_max").get<int>()));
        const std::string cul = s->cul;
        const std::string nsid = newSettlement(cul, *cell);
        s = &st.at(sid);
        const std::string oldD = pp(leader).dyn;
        if (dyn.at(oldD).head != leader) {
            const std::string nd = newDynasty(cul, pp(leader).name, oldD);
            dyn.at(nd).founder = dyn.at(nd).head = leader;
            std::vector<std::string> mv{leader};
            for (const auto& x : hh.at(Lhh).members)
                if (pp(x).dyn == oldD && x != leader && (pp(x).father == leader || pp(x).mother == leader)) mv.push_back(x);
            for (const auto& q : mv) {
                eraseOne(dyn.at(oldD).members, q);
                dyn.at(nd).members.push_back(q);
                pp(q).dyn = nd;
            }
            hh.at(Lhh).dyn = nd;
        }
        std::vector<std::string> moving{Lhh};
        moving.insert(moving.end(), fol.begin(), fol.end());
        for (const auto& h : moving) {
            eraseOne(st.at(sid).households, h);
            st.at(nsid).households.push_back(h);
            hh.at(h).settle = nsid;
            for (const auto& q : hh.at(h).members) pp(q).settle = nsid;
            if (!hh.at(h).house.empty()) bld.at(hh.at(h).house).owner.clear();
            hh.at(h).house.clear();
            buildHouse(h, true);
        }
        grant(nsid, leader, "founding");
        st.at(nsid).stock = std::min(st.at(sid).stock * 0.3, need(nsid));
        st.at(sid).stock -= st.at(nsid).stock;
        emit("founding",
             OJ{{"a", P(leader)}, {"place", S(nsid)}, {"place2", S(sid)}, {"n", int(fol.size())}, {"stage", T("stage", "hamlet")}},
             nsid, {{leader, "founder"}});
    }

    void raids() {
        const OJ& Pp = R.at("politics");
        const auto al = aliveSt();
        for (const auto& a : al)
            for (const auto& b : al) {
                if (a == b || st.at(a).status != "alive" || st.at(b).status != "alive") continue;
                if (distM(a, b) > Pp.at("raid_range_m").get<double>() || st.at(a).chief.empty() || st.at(b).chief.empty()) continue;
                const Key2 key = key2(a, b);
                auto si = srel.find(key);
                const double sr = si == srel.end() ? 0.0 : si->second;
                double motive = (famine.count(a) ? 0.6 : 0.0) + sr + Pp.at("raid_rival").get<double>() +
                                (st.at(a).cul != st.at(b).cul ? Pp.at("raid_other_culture").get<double>() : 0.0);
                motive += feudOf(pp(st.at(a).chief).dyn, pp(st.at(b).chief).dyn) ? 0.5 : 0.0;
                motive += pp(st.at(a).chief).has("proud") ? 0.2 : 0.0;
                if (motive <= 0 || r("raid", a, b) >= Pp.at("raid_base").get<double>() * vol * 2 * motive) continue;
                const auto aa = adults(a), ab = adults(b);
                if (aa.size() < 4 || ab.empty()) continue;
                std::vector<std::string> deaths;
                const std::pair<const char*, const std::vector<std::string>*> sides[2] = {{"a", &aa}, {"b", &ab}};
                for (const auto& [side, pool] : sides) {
                    const int k = static_cast<int>(r("rd", a, b, side) * (Pp.at("raid_deaths_max").get<int>() + 1));
                    for (int i = 0; i < k; ++i) {
                        const std::string& v = (*pool)[shash(seed, y, a, b, side, i) % pool->size()];
                        if (alive(v) && !contains(deaths, v) && v != st.at(a).chief) deaths.push_back(v);
                    }
                }
                const double loot = st.at(b).stock * Pp.at("raid_steal").get<double>();
                st.at(b).stock -= loot;
                st.at(a).stock += loot;
                {
                    auto it = srel.find(key);
                    srel[key] = std::min(1.0, (it == srel.end() ? 0.0 : it->second) + 0.3);
                }
                const std::string lead = st.at(a).chief;
                std::vector<std::pair<std::string, std::string>> who{{lead, "raider"}};
                for (std::size_t i = 0; i < ab.size() && i < 3; ++i) who.push_back({ab[i], "defender"});
                emit("raid", OJ{{"a", P(lead)}, {"place", S(a)}, {"place2", S(b)}, {"n", int(deaths.size())}}, b, who);
                for (const auto& v : deaths) {
                    kill(v, "raid");
                    const std::string dv = pp(v).dyn, dl = pp(lead).dyn;
                    const double tol = C.at(st.at(b).cul).feudTolerance;
                    if (dv != dl && !feudOf(dv, dl) && r("rfeud", v) < tol) {
                        std::vector<std::pair<std::string, std::string>> kw;
                        for (const auto& q : dyn.at(dv).members)
                            if (alive(q)) kw.push_back({q, "kin"});
                        if (kw.size() > 6) kw.resize(6);
                        const std::string evId = emit("feud_start", OJ{{"house", D(dv)}, {"house2", D(dl)}}, b, kw).id;
                        feuds[key2(dv, dl)] = Feud{y, evId, "raid"};
                    }
                }
                for (const auto& q : adults(b)) radd(q, lead, Rel::ENM, 0.3);
                break;
            }
    }

    void abandon(const std::string& sid) {
        std::vector<std::string> others;
        for (const auto& x : aliveSt())
            if (x != sid) others.push_back(x);
        sortByCultureDist(others, st.at(sid).cul, sid);
        Settlement& s = st.at(sid);
        s.status = "abandoned";
        s.ended = y;
        if (!s.mandate.empty()) {
            Mandate& m = mand.at(s.mandate);
            m.history.push_back({m.holder, m.since, y, m.grantedBy});
            m.holder.clear();
            m.ended = y;
        }
        if (!s.chief.empty() && pp(s.chief).status == "chief") pp(s.chief).status.clear();
        s.chief.clear();
        if (!others.empty()) {
            const std::string dst = others[0];
            emit("abandoned", OJ{{"place", S(sid)}, {"place2", S(dst)}}, sid);
            for (const auto& h : std::vector<std::string>(st.at(sid).households)) {
                eraseOne(st.at(sid).households, h);
                st.at(dst).households.push_back(h);
                hh.at(h).settle = dst;
                for (const auto& q : hh.at(h).members) pp(q).settle = dst;
                if (!hh.at(h).house.empty()) bld.at(hh.at(h).house).owner.clear();
                hh.at(h).house.clear();
                st.at(dst).stock += st.at(sid).stock / std::max<std::size_t>(1, st.at(sid).households.size() + 1);
            }
        } else {
            emit("abandoned", OJ{{"place", S(sid)}}, sid, {}, "hist.ev.abandoned.none");
            for (const auto& h : std::vector<std::string>(st.at(sid).households)) {
                for (const auto& q : std::vector<std::string>(hh.at(h).members)) {
                    pp(q).status = "gone";
                    eraseOne(hh.at(h).members, q);
                }
                dissolve(h);
            }
        }
    }

    void newcomers() {
        const OJ& Pp = R.at("politics");
        int total = 0;
        for (const auto& s : aliveSt()) total += int(residents(s).size());
        if (total >= Pp.at("newcomer_target_pop").get<int>() || r("newcomers") >= Pp.at("newcomer_chance").get<double>()) return;
        const OJ& cults = Hc.at("cultures");
        const std::string cul = cults.at(shash(seed, y, "nc") % cults.size()).get<std::string>();
        std::vector<std::string> dst;
        for (const auto& s : aliveSt())
            if (st.at(s).cul == cul) dst.push_back(s);
        std::string sid;
        if (!dst.empty()) {
            std::map<std::string, std::size_t> n;
            for (const auto& s : dst) n[s] = residents(s).size();
            std::sort(dst.begin(), dst.end(), [&](const std::string& a, const std::string& b) {
                if (n[a] != n[b]) return n[a] < n[b];
                return a < b;
            });
            sid = dst[0];
        } else {
            const auto cell = bestSite(cul);
            if (!cell) return;
            sid = newSettlement(cul, *cell);
        }
        const std::string hid = founderFamily(cul, sid, "nc" + std::to_string(y));
        buildHouse(hid, true);
        const std::string head = hh.at(hid).head;
        if (st.at(sid).chief.empty()) {
            grant(sid, head, "founding");
            st.at(sid).stock = need(sid) * 0.5;
            emit("founding", OJ{{"a", P(head)}, {"house", D(pp(head).dyn)}, {"place", S(sid)}, {"stage", T("stage", "hamlet")}}, sid,
                 {{head, "founder"}}, "hist.ev.founding_first");
        } else {
            emit("newcomers", OJ{{"a", P(head)}, {"place", S(sid)}}, sid, {{head, "settler"}});
        }
    }

    void migration() {
        for (const auto& sid : aliveSt()) {
            auto fi = famine.find(sid);
            if ((fi == famine.end() ? 0.0 : fi->second) < 0.3) continue;
            std::vector<std::string> hs = st.at(sid).households;
            std::sort(hs.begin(), hs.end());
            for (const auto& hid : hs) {
                Household& h = hh.at(hid);
                if (h.head.empty() || chiefIn(hid) || r("migr", hid) >= 0.25) continue;
                std::vector<std::string> dst;
                for (const auto& x : aliveSt())
                    if (x != sid && st.at(x).cul == st.at(sid).cul && need(x) < st.at(x).cap * 0.7 && !famine.count(x)) dst.push_back(x);
                if (dst.empty()) continue;
                std::sort(dst.begin(), dst.end(), [&](const std::string& a, const std::string& b) {
                    const double da = distM(a, sid), db = distM(b, sid);
                    if (da != db) return da < db;
                    return a < b;
                });
                const std::string d = dst[0];
                eraseOne(st.at(sid).households, hid);
                st.at(d).households.push_back(hid);
                h.settle = d;
                for (const auto& q : h.members) pp(q).settle = d;
                if (!h.house.empty()) bld.at(h.house).owner.clear();
                h.house.clear();
                const std::string head = h.head;
                emit("migrated", OJ{{"a", P(head)}, {"place", S(sid)}, {"place2", S(d)}}, d, {{head, "head"}});
            }
        }
    }

    void decay() {
        const OJ& S_ = R.at("social");
        const OJ& M = R.at("memory");
        std::set<std::string> lasting;
        for (const auto& t : M.at("lasting")) lasting.insert(t.get<std::string>());
        const double enmD = S_.at("enmity_decay").get<double>(), relD = S_.at("relation_decay").get<double>();
        const double prune = S_.at("prune").get<double>();
        const double lastD = M.at("lasting_decay").get<double>(), memD = M.at("decay").get<double>();
        const double keepMin = M.at("keep_min").get<double>();
        const std::size_t perPerson = M.at("per_person").get<std::size_t>();
        for (const auto& sid : aliveSt())
            for (const auto& pid : residents(sid)) {
                Person& p = pp(pid);
                for (auto it = p.rel.begin(); it != p.rel.end();) {
                    Rel& rr = it->second;
                    for (int k = 0; k < 4; ++k)
                        if ((rr.has >> k) & 1u) rr.v[k] *= k == Rel::ENM ? enmD : relD;
                    bool small = true;
                    for (int k = 0; k < 4; ++k) small = small && std::fabs((rr.has >> k) & 1u ? rr.v[k] : 0.0) < prune;
                    const bool fr = ((rr.has >> Rel::FRIEND) & 1u) && rr.v[Rel::FRIEND] != 0.0;
                    if (!alive(it->first) || (small && !fr)) it = p.rel.erase(it);
                    else ++it;
                }
                std::vector<Mem> keep;
                for (auto& m : p.mem) {
                    const std::string& et = events[std::size_t(std::stoi(m.ev.substr(1)) - 1)].type;
                    m.sig *= lasting.count(et) ? lastD : memD;
                    if (m.sig >= keepMin) keep.push_back(m);
                }
                std::sort(keep.begin(), keep.end(), [](const Mem& a, const Mem& b) {
                    if (-a.sig != -b.sig) return -a.sig < -b.sig;
                    return a.ev < b.ev;
                });
                if (keep.size() > perPerson) keep.resize(perPerson);
                p.mem = std::move(keep);
            }
    }

    OJ collect() {
        const auto al = aliveSt();
        int pop = 0;
        for (const auto& s : al) pop += int(residents(s).size());
        int dynAlive = 0;
        for (const auto& [id, d] : dyn)
            if (!d.extinct && anyAlive(id)) ++dynAlive;
        OJ out = OJ::object();
        out["y"] = y;
        out["pop"] = pop;
        out["settlements"] = int(al.size());
        out["dynasties_alive"] = dynAlive;
        out["feuds"] = int(feuds.size());
        for (const auto& [k, v] : yearStat) out[k] = v;
        return out;
    }

    void run() {
        begin();
        for (int yy = 1; yy <= years; ++yy) {
            y = yy;
            yearStat.clear();
            economy();
            mortality();
            births();
            marriages();
            learning();
            housing();
            social();
            feudDecay();
            politics();
            migration();
            decay();
            stats.push_back(collect());
        }
    }

    // ---------------------------------------------------------------- the snapshot
    OJ snapshot() {
        yearStat.clear();
        for (const auto& sid : aliveSt()) {
            const auto known = knownIn(sid);
            std::vector<std::string> miss;
            for (const auto& k : Ksettle)
                if (!known.count(k)) miss.push_back(k);
            if (!miss.empty()) {
                const auto [head, hid] = lonePerson(st.at(sid).cul, sid, "w" + sid);
                for (const auto& k : miss) teach(head, k);
                buildHouse(hid, true);
                emit("wanderer", OJ{{"a", P(head)}, {"place", S(sid)}, {"know", T("knowledge", miss[0])}}, sid, {{head, "wanderer"}});
                repairs.push_back(OJ{{"kind", "wanderer"}, {"settlement", sid}, {"person", head}, {"knows", miss}});
            }
            std::vector<std::string> hs = st.at(sid).households;
            std::sort(hs.begin(), hs.end());
            for (const auto& hid : hs) {
                bool any = false;
                for (const auto& q : hh.at(hid).members) any = any || grown(pp(q));
                if (!any) {
                    for (const auto& c : std::vector<std::string>(hh.at(hid).members)) foster(c, sid);
                    repairs.push_back(OJ{{"kind", "orphans_fostered"}, {"household", hid}});
                    dissolve(hid);
                }
            }
            ensureCoverage(sid, false);
            const std::string ch = st.at(sid).chief;
            if (ch.empty() || !alive(ch) || pp(ch).settle != sid || !grown(pp(ch))) {
                const auto ad = adults(sid);
                if (!ad.empty()) {
                    grant(sid, byRespect(ad, sid)[0], "acclamation");
                    repairs.push_back(OJ{{"kind", "chief_acclaimed"}, {"settlement", sid}});
                }
            }
        }
        for (const auto& [did, d] : dyn)
            if (!d.head.empty() && !alive(d.head)) dynSuccession(did, std::string(d.head));

        OJ peopleJ = OJ::object(), households = OJ::object();
        std::vector<std::string> aliveIds;
        for (const auto& s : aliveSt())
            for (const auto& q : residents(s)) aliveIds.push_back(q);
        std::sort(aliveIds.begin(), aliveIds.end());
        std::set<std::string> inSnap(aliveIds.begin(), aliveIds.end());
        for (const auto& pid : aliveIds) {
            const Person& p = pp(pid);
            OJ o = OJ::object();
            o["id"] = pid;
            o["name"] = p.name.json();
            o["sex"] = std::string(1, p.sex);
            o["born"] = p.born;
            o["age_years"] = age(p);
            o["age"] = stage(p);
            o["culture"] = p.cul;
            o["dynasty"] = p.dyn;
            o["settlement"] = p.settle;
            o["household"] = p.hh;
            o["father"] = nullable(p.father);
            o["mother"] = nullable(p.mother);
            o["spouse"] = nullable(p.spouse);
            o["children"] = p.children;
            o["traits"] = p.traits;
            o["knows"] = std::vector<std::string>(p.knows.begin(), p.knows.end());
            o["status"] = nullable(p.status);
            o["office"] = p.status == "chief" ? OJ("chief") : OJ(nullptr);
            OJ needs = OJ::object();
            for (const char* n : {"hunger", "energy", "warmth", "social"}) needs[n] = pyRound(0.45 + 0.5 * unit(seed, pid, n), 3);
            o["needs"] = needs;
            OJ mem = OJ::array();
            for (const auto& m : p.mem)
                mem.push_back(OJ{{"ev", m.ev}, {"type", m.type}, {"role", m.role}, {"sig", pyRound(m.sig, 4)}, {"src", m.src}, {"cert", m.cert}});
            o["memory"] = mem;
            OJ rels = OJ::object();
            for (const auto& [q, rr] : p.rel) {
                if (!alive(q)) continue;
                OJ ro = OJ::object();
                // sorted(r.items()): aff, enm, fear, friend, trust
                for (int k : {Rel::AFF, Rel::ENM, Rel::FEAR, Rel::FRIEND, Rel::TRUST})
                    if ((rr.has >> k) & 1u) ro[kRelKeys[k]] = pyRound(rr.v[k], 4);
                rels[q] = ro;
            }
            o["relations"] = rels;
            peopleJ[pid] = o;
        }
        for (const auto& sid : aliveSt()) {
            const Settlement& s = st.at(sid);
            const double nd = need(sid);
            const double days = (s.stock + s.lastProd.value_or(0.0) * 0.5) * 365.0 / std::max(nd, 1.0);
            std::vector<std::string> hs = s.households;
            std::sort(hs.begin(), hs.end());
            for (const auto& hid : hs) {
                const Household& h = hh.at(hid);
                const double n = static_cast<double>(h.members.size());
                OJ o = OJ::object();
                o["id"] = hid;
                o["settlement"] = sid;
                o["head"] = nullable(h.head);
                o["members"] = h.members;
                o["dynasty"] = h.dyn;
                o["house"] = !h.house.empty();
                o["building"] = nullable(h.house);
                o["storage"] = OJ{{"meal", std::min(static_cast<int>(days * n * 0.3), 12)},
                                  {"roots", std::min(static_cast<int>(days * n * 0.7), 30)},
                                  {"firewood", 3 + static_cast<int>(unit(seed, hid, "fw") * 6)}};
                o["food_days"] = pyRound(days, 1);
                households[hid] = o;
            }
        }
        OJ dyns = OJ::object();
        for (const auto& [did, d] : dyn) {
            std::vector<std::string> aliveM;
            for (const auto& q : d.members)
                if (inSnap.count(q)) aliveM.push_back(q);
            std::set<std::string> fk;
            for (const auto& q : aliveM)
                for (const auto& k : pp(q).knows)
                    if (K.at(k).family) fk.insert(k);
            OJ rel = OJ::array();
            for (const auto& rl : d.relics)
                rel.push_back(OJ{{"id", rl.id}, {"kind", rl.kind}, {"made_by", rl.madeBy}, {"holder", rl.holder}, {"year", rl.year}});
            std::vector<std::string> holdings;
            for (const auto& [mid, m] : mand)
                if (inSnap.count(m.holder) && m.dyn == did) holdings.push_back(mid);
            OJ o = OJ::object();
            o["id"] = did;
            o["name"] = d.name.json();
            o["culture"] = d.cul;
            o["founder"] = nullable(d.founder);
            o["head"] = inSnap.count(d.head) ? OJ(d.head) : OJ(nullptr);
            o["created"] = d.created;
            o["extinct"] = aliveM.empty() ? nullable(d.extinct) : OJ(nullptr);
            o["branch_of"] = nullable(d.branchOf);
            o["alive"] = int(aliveM.size());
            o["members_total"] = int(d.members.size());
            o["family_knowledge"] = std::vector<std::string>(fk.begin(), fk.end());
            o["relics"] = rel;
            o["holdings"] = holdings;
            dyns[did] = o;
        }
        OJ setts = OJ::object();
        for (const auto& [sid, s] : st) {
            const bool al = s.status == "alive";
            OJ o = OJ::object();
            o["id"] = sid;
            o["name"] = s.name.json();
            o["culture"] = s.cul;
            o["cell"] = OJ::array({s.cx, s.cy});
            o["pos_m"] = OJ::array({(s.cx + 0.5) * map.cellM, (s.cy + 0.5) * map.cellM});
            o["founded"] = s.founded;
            o["ended"] = nullable(s.ended);
            o["status"] = s.status;
            o["stage"] = s.stage;
            o["scheme"] = s.scheme;
            o["institution"] = OJ{{"type", "chief"}, {"holder", nullable(s.chief)}, {"mandate", nullable(s.mandate)},
                                  {"legitimacy", al ? OJ(pyRound(legitimacy(sid), 3)) : OJ(nullptr)}};
            std::vector<std::string> hs = s.households;
            std::sort(hs.begin(), hs.end());
            o["households"] = al ? OJ(hs) : OJ::array();
            o["population"] = al ? int(residents(sid).size()) : 0;
            o["stock_food_years"] = pyRound(s.stock, 2);
            o["capacity"] = pyRound(s.cap, 1);
            if (al) {
                const auto k = knownIn(sid);
                o["known"] = std::vector<std::string>(k.begin(), k.end());
            } else {
                o["known"] = OJ::array();
            }
            o["legends"] = std::vector<std::string>(s.legends.size() > 8 ? s.legends.end() - 8 : s.legends.begin(), s.legends.end());
            o["famines"] = std::vector<int>(s.famines.size() > 10 ? s.famines.end() - 10 : s.famines.begin(), s.famines.end());
            setts[sid] = o;
        }
        OJ mands = OJ::object();
        for (const auto& [mid, m] : mand) {
            OJ o = OJ::object();
            o["id"] = m.id;
            o["settle"] = m.settle;
            o["office"] = m.office;
            o["holder"] = nullable(m.holder);
            o["dyn"] = nullable(m.dyn);
            o["granted_by"] = m.grantedBy;
            o["since"] = m.since;
            o["powers"] = m.powers;
            o["keep"] = m.keep;
            o["contest"] = m.contest;
            o["heir"] = nullable(m.heir);
            o["rival"] = nullable(m.rival);
            OJ dep = OJ::array();
            for (const auto& d : m.deposed) dep.push_back(OJ{{"dyn", d.dyn}, {"year", d.year}, {"holder", d.holder}});
            o["deposed"] = dep;
            OJ hist = OJ::array();
            for (const auto& h : m.history) hist.push_back(OJ{{"holder", nullable(h.holder)}, {"from", h.from}, {"to", h.to}, {"how", h.how}});
            o["history"] = hist;
            o["ended"] = nullable(m.ended);
            mands[mid] = o;
        }
        OJ conf = conflicts(peopleJ, setts);
        OJ starts_ = starts(peopleJ, dyns);
        OJ snap = OJ::object();
        snap["schema"] = "altera.hist.snapshot/1";
        snap["version"] = kVersion;
        snap["seed"] = seed;
        snap["years"] = years;
        snap["now"] = y;
        snap["season"] = Hc.contains("start_season") ? Hc.at("start_season") : OJ("autumn");
        snap["preset"] = Hc.contains("preset") ? Hc.at("preset") : OJ(nullptr);
        snap["world"] = OJ{{"size_m", tw.at("size_m")}, {"cell_m", map.cellM}, {"rows", map.rows()},
                           {"legend", OJ{{"m", "meadow"}, {"f", "forest"}, {"w", "marsh"}, {"~", "river"}}}};
        snap["cultures"] = Hc.at("cultures");
        snap["settlements"] = setts;
        snap["dynasties"] = dyns;
        snap["mandates"] = mands;
        snap["households"] = households;
        snap["people"] = peopleJ;
        OJ blds = OJ::object();
        for (const auto& [bid, b] : bld) {
            if (!setts.contains(b.settle)) continue;
            OJ ext = OJ::array();
            for (const auto& [yy, req] : b.ext) ext.push_back(OJ{{"year", yy}, {"request", req}});
            blds[bid] = OJ{{"id", b.id}, {"settle", b.settle}, {"plot_id", b.plotId}, {"program", b.program}, {"size_class", b.sizeClass},
                           {"material_tier", b.tier}, {"built_year", b.built}, {"extensions", ext}, {"condition", b.condition},
                           {"owner", nullable(b.owner)}, {"state", b.state}};
        }
        snap["buildings"] = blds;
        OJ fe = OJ::array();
        for (const auto& [k, f] : feuds) fe.push_back(OJ{{"a", k.first}, {"b", k.second}, {"since", f.since}, {"ev", f.ev}, {"cause", f.cause}});
        snap["feuds"] = fe;
        OJ sr = OJ::array();
        for (const auto& [k, v] : srel) sr.push_back(OJ{{"a", k.first}, {"b", k.second}, {"enmity", pyRound(v, 3)}});
        snap["settlement_relations"] = sr;
        snap["conflicts"] = conf;
        snap["starts"] = starts_;
        snap["repairs"] = repairs;
        OJ gen = OJ::object();
        for (const auto& [pid, p] : people) {
            if (inSnap.count(pid)) continue;
            gen[pid] = OJ{{"name", p.name.json()}, {"sex", std::string(1, p.sex)}, {"born", p.born}, {"died", nullable(p.died)},
                          {"cause", nullable(p.cause)}, {"father", nullable(p.father)}, {"mother", nullable(p.mother)}, {"dynasty", p.dyn}};
        }
        snap["genealogy"] = gen;
        return snap;
    }

    OJ conflicts(const OJ& peopleJ, const OJ& setts) {
        const OJ& Rs = R.at("snapshot");
        OJ out = OJ::array();
        for (const auto& [k, f] : feuds)
            out.push_back(OJ{{"kind", "feud"}, {"parties", OJ::array({k.first, k.second})}, {"since", f.since}, {"key", "conflict.feud"},
                             {"args", OJ{{"house", D(k.first)}, {"house2", D(k.second)}, {"y", f.since}}}});
        auto inP = [&](const std::string& id) { return !id.empty() && peopleJ.contains(id); };
        for (const auto& [sid, s] : setts.items()) {
            if (s.at("status") != "alive") continue;
            const OJ& mj = s.at("institution").at("mandate");
            const Mandate* m = mj.is_string() && mand.count(mj.get<std::string>()) ? &mand.at(mj.get<std::string>()) : nullptr;
            if (m && inP(m->rival) && inP(m->holder))
                out.push_back(OJ{{"kind", "contested"}, {"settlement", sid}, {"parties", OJ::array({m->holder, m->rival})},
                                 {"key", "conflict.contested"}, {"args", OJ{{"a", P(m->holder)}, {"c", P(m->rival)}, {"place", S(sid)}}}});
            if (m)
                for (const auto& d : m->deposed) {
                    bool any = false;
                    for (const auto& q : dyn.at(d.dyn).members) any = any || peopleJ.contains(q);
                    if (y - d.year <= Rs.at("recent_years").get<int>() * 2 && any && d.dyn != m->dyn)
                        out.push_back(OJ{{"kind", "deposed"}, {"settlement", sid}, {"parties", OJ::array({d.dyn, m->dyn})}, {"since", d.year},
                                         {"key", "conflict.deposed"}, {"args", OJ{{"house", D(d.dyn)}, {"place", S(sid)}, {"y", d.year}}}});
                }
            const Settlement& S0 = st.at(sid);
            const double days = (S0.stock + S0.lastProd.value_or(0.0) * 0.5) * 365.0 / std::max(1.0, need(sid));
            if (days < 60)
                out.push_back(OJ{{"kind", "hunger"}, {"settlement", sid}, {"key", "conflict.hunger"},
                                 {"args", OJ{{"place", S(sid)}, {"n", std::max(1, static_cast<int>(days) + 1)}}}});
        }
        for (const auto& [k, v] : srel)
            if (v > 0.5 && setts.at(k.first).at("status") == "alive" && setts.at(k.second).at("status") == "alive")
                out.push_back(OJ{{"kind", "raid_threat"}, {"parties", OJ::array({k.first, k.second})}, {"key", "conflict.raid_threat"},
                                 {"args", OJ{{"place", S(k.first)}, {"place2", S(k.second)}}}});
        struct G { double e; std::string a, b; };
        std::vector<G> grudges;
        const double grudgeAt = Rs.at("grudge_at").get<double>();
        for (const auto& [pid, pj] : peopleJ.items())
            for (const auto& [q, rr] : pp(pid).rel) {
                const double enm = (rr.has >> Rel::ENM) & 1u ? rr.v[Rel::ENM] : 0.0;
                if (peopleJ.contains(q) && enm >= grudgeAt && peopleJ.at(q).at("settlement") == pj.at("settlement"))
                    grudges.push_back({-enm, pid, q});
            }
        std::sort(grudges.begin(), grudges.end(), [](const G& a, const G& b) {
            if (a.e != b.e) return a.e < b.e;
            if (a.a != b.a) return a.a < b.a;
            return a.b < b.b;
        });
        for (std::size_t i = 0; i < grudges.size() && i < Rs.at("grudges_max").get<std::size_t>(); ++i) {
            const auto& g = grudges[i];
            out.push_back(OJ{{"kind", "grudge"}, {"parties", OJ::array({g.a, g.b})}, {"settlement", peopleJ.at(g.a).at("settlement")},
                             {"key", "conflict.grudge"}, {"args", OJ{{"a", P(g.a)}, {"b", P(g.b)}}}});
        }
        for (const auto& [sid, s] : setts.items()) {
            const OJ& hold = s.at("institution").at("holder");
            if (s.at("status") != "alive" || !hold.is_string() || !peopleJ.contains(hold.get<std::string>())) continue;
            const std::string ch = hold.get<std::string>();
            const Mandate& m = mand.at(s.at("institution").at("mandate").get<std::string>());
            std::vector<std::string> kids;
            for (const auto& c : pp(ch).children)
                if (peopleJ.contains(c) && peopleJ.at(c).at("age") == "adult" && peopleJ.at(c).at("settlement") == sid) kids.push_back(c);
            bool proud = false;
            for (const auto& c : kids)
                if (c != m.heir) {
                    const auto& tr = peopleJ.at(c).at("traits");
                    proud = proud || std::find(tr.begin(), tr.end(), "proud") != tr.end();
                }
            if (kids.size() >= 2 && m.rival.empty() && (m.heir.empty() || proud)) {
                std::sort(kids.begin(), kids.end(), [&](const std::string& a, const std::string& b) {
                    if (pp(a).born != pp(b).born) return pp(a).born < pp(b).born;
                    return a < b;
                });
                out.push_back(OJ{{"kind", "rival_heirs"}, {"settlement", sid}, {"parties", OJ::array({kids[0], kids[1]})},
                                 {"key", "conflict.rival_heirs"},
                                 {"args", OJ{{"a", P(kids[0])}, {"b", P(kids[1])}, {"c", P(ch)}, {"place", S(sid)}}}});
            }
        }
        for (const auto& [pid, pj] : peopleJ.items()) {
            const Person& p = pp(pid);
            if (p.status == "exile" && inP(p.exiledBy))
                out.push_back(OJ{{"kind", "exile"}, {"parties", OJ::array({pid, p.exiledBy})}, {"key", "conflict.exile"},
                                 {"args", OJ{{"a", P(pid)}, {"b", P(p.exiledBy)}, {"place", S(p.settle)}}}});
        }
        return out;
    }

    OJ starts(const OJ& peopleJ, const OJ& dyns) {
        OJ out = OJ::array();
        for (const auto& [did, d] : dyns.items()) {
            if (d.at("alive").get<int>() < 2) continue;
            std::vector<std::string> ad;
            for (const auto& q : dyn.at(did).members)
                if (peopleJ.contains(q)) {
                    const std::string a = peopleJ.at(q).at("age").get<std::string>();
                    if (a == "adult" || a == "elder") ad.push_back(q);
                }
            std::sort(ad.begin(), ad.end(), [&](const std::string& a, const std::string& b) {
                if (pp(a).born != pp(b).born) return pp(a).born < pp(b).born;
                return a < b;
            });
            if (ad.empty()) continue;
            if (!d.at("holdings").empty()) {
                const Mandate& m = mand.at(d.at("holdings").at(0).get<std::string>());
                out.push_back(OJ{{"kind", "dynasty_with_mandate"}, {"dynasty", did}, {"person", m.holder}, {"settlement", m.settle},
                                 {"mandate", m.id}, {"key", "start.with_mandate"},
                                 {"args", OJ{{"house", D(did)}, {"a", P(m.holder)}, {"place", S(m.settle)}}}});
            } else {
                const std::string sid = peopleJ.at(ad[0]).at("settlement").get<std::string>();
                const OJ& head = d.at("head");
                out.push_back(OJ{{"kind", "dynasty_landless"}, {"dynasty", did}, {"person", head.is_string() ? head : OJ(ad[0])},
                                 {"settlement", sid}, {"key", "start.landless"}, {"args", OJ{{"house", D(did)}, {"place", S(sid)}}}});
                std::vector<std::string> young;
                for (const auto& q : ad) {
                    const int a = peopleJ.at(q).at("age_years").get<int>();
                    if (18 <= a && a <= 40) young.push_back(q);
                }
                if (!young.empty() && int(aliveSt().size()) < Hc.at("settlement_count_max").get<int>() + 2) {
                    const auto site = bestSite(dyn.at(did).cul);
                    if (site)
                        out.push_back(OJ{{"kind", "found_colony"}, {"dynasty", did}, {"person", young[0]}, {"settlement", sid},
                                         {"site_cell", OJ::array({site->first, site->second})}, {"key", "start.found_colony"},
                                         {"args", OJ{{"house", D(did)}, {"a", P(young[0])}}}});
                }
            }
        }
        return out;
    }
};

// ---------------------------------------------------------------- checks (HISTORY_GEN §8)

void validate(const OJ& snap, const OJ& rules, const OJ& knowledge, const OJ& traits, std::vector<std::string>& E,
              std::vector<std::string>& W) {
    const OJ &Pj = snap.at("people"), &HH = snap.at("households"), &ST = snap.at("settlements"), &M = snap.at("mandates");
    const OJ& G = snap.at("genealogy");
    auto allp = [&](const std::string& id) -> const OJ* {
        if (Pj.contains(id)) return &Pj.at(id);
        if (G.contains(id)) return &G.at(id);
        return nullptr;
    };
    std::vector<std::set<std::string>> excl;
    const OJ exclJ = traits.value("exclusive", OJ::array());
    for (const auto& e : exclJ) {
        std::set<std::string> s;
        for (const auto& x : e) s.insert(x.get<std::string>());
        excl.push_back(s);
    }
    for (const auto& [pid, p] : Pj.items()) {
        const std::string hhId = p.at("household").get<std::string>();
        bool in = false;
        if (HH.contains(hhId))
            for (const auto& m : HH.at(hhId).at("members")) in = in || m == pid;
        if (!in) E.push_back("V2 " + pid + " не в своём домохозяйстве");
        if (ST.at(p.at("settlement").get<std::string>()).at("status") != "alive") E.push_back("V2 " + pid + " живёт в покинутом поселении");
        static const std::tuple<const char*, int, int> kPar[2] = {{"mother", 14, 50}, {"father", 14, 75}};
        for (const auto& [par, lo, hi] : kPar) {
            const OJ& q = p.at(par);
            if (!q.is_string()) continue;
            const OJ* pq = allp(q.get<std::string>());
            if (!pq) {
                E.push_back("V1 " + pid + ": нет " + par + " " + q.get<std::string>());
                continue;
            }
            const int gap = p.at("born").get<int>() - pq->at("born").get<int>();
            if (!(lo <= gap && gap <= hi)) E.push_back("V2 " + pid + ": возраст " + par + " при рождении " + std::to_string(gap));
            const OJ died = pq->value("died", OJ(nullptr));
            if (!died.is_null() && died.get<int>() < p.at("born").get<int>() - (std::string(par) == "father" ? 1 : 0))
                E.push_back("V2 " + pid + " родился после смерти " + par);
        }
        if (p.at("spouse").is_string()) {
            const std::string sp = p.at("spouse").get<std::string>();
            if (!Pj.contains(sp) || Pj.at(sp).at("spouse") != pid) E.push_back("V2 " + pid + ": супруг " + sp + " несимметричен");
        }
        std::set<std::string> tr;
        for (const auto& t : p.at("traits")) tr.insert(t.get<std::string>());
        for (const auto& e : excl)
            if (std::includes(tr.begin(), tr.end(), e.begin(), e.end())) E.push_back("V2 " + pid + ": несовместимые черты");
    }
    for (const auto& [sid, s] : ST.items()) {
        if (s.at("status") != "alive") continue;
        if (s.at("population").get<int>() < rules.at("politics").at("abandon_below").get<int>())
            E.push_back("V1 " + sid + ": население " + std::to_string(s.at("population").get<int>()));
        for (const auto& k : knowledge.at("settlement_must")) {
            const auto& kn = s.at("known");
            if (std::find(kn.begin(), kn.end(), k) == kn.end()) E.push_back("V3 " + sid + ": нет знаний " + k.get<std::string>());
        }
        const OJ& hold = s.at("institution").at("holder");
        const bool holdOk = hold.is_string() && Pj.contains(hold.get<std::string>()) &&
                            Pj.at(hold.get<std::string>()).at("settlement") == sid &&
                            (Pj.at(hold.get<std::string>()).at("age") == "adult" || Pj.at(hold.get<std::string>()).at("age") == "elder");
        if (!holdOk) E.push_back("V4 " + sid + ": глава не живой взрослый житель");
        const OJ& mid = s.at("institution").at("mandate");
        const OJ* m = mid.is_string() && M.contains(mid.get<std::string>()) ? &M.at(mid.get<std::string>()) : nullptr;
        if (!m || m->at("holder") != hold ||
            (hold.is_string() && Pj.contains(hold.get<std::string>()) && m->at("dyn") != Pj.at(hold.get<std::string>()).at("dynasty")))
            E.push_back("V4 " + sid + ": мандат не совпадает с главой");
        int homeless = 0;
        for (const auto& h : s.at("households"))
            if (!HH.at(h.get<std::string>()).at("house").get<bool>()) ++homeless;
        if (homeless > 1) W.push_back("W " + sid + ": без крова " + std::to_string(homeless) + " домохозяйств");
    }
    for (const auto& [hid, h] : HH.items()) {
        std::vector<std::string> ad;
        for (const auto& q : h.at("members")) {
            const std::string a = Pj.at(q.get<std::string>()).at("age").get<std::string>();
            if (a == "adult" || a == "elder") ad.push_back(q.get<std::string>());
        }
        if (ad.empty()) E.push_back("V2 " + hid + ": нет взрослых");
        for (const auto& k : knowledge.at("household_must")) {
            bool any = false;
            for (const auto& q : ad) {
                const auto& kn = Pj.at(q).at("knows");
                any = any || std::find(kn.begin(), kn.end(), k) != kn.end();
            }
            if (!ad.empty() && !any) E.push_back("V3 " + hid + ": нет " + k.get<std::string>());
        }
        if (h.at("food_days").get<double>() < rules.at("snapshot").at("min_food_days").get<double>())
            W.push_back("W " + hid + ": мало еды");
    }
    for (const auto& [pid, p] : Pj.items()) {
        if (!p.at("spouse").is_string() || !Pj.contains(p.at("spouse").get<std::string>())) continue;
        const std::string sp = p.at("spouse").get<std::string>();
        auto parents = [&](const std::string& id) {
            std::set<std::string> s;
            const OJ* x = allp(id);
            for (const char* k : {"father", "mother"})
                if (x && x->at(k).is_string()) s.insert(x->at(k).get<std::string>());
            return s;
        };
        const auto pa = parents(pid), pb = parents(sp);
        bool bad = pa.count(sp) || pb.count(pid);
        for (const auto& x : pa) bad = bad || pb.count(x);
        if (bad) E.push_back("V2 брак близких родичей " + pid + "-" + sp);
    }
    if (snap.at("conflicts").size() < rules.at("snapshot").at("min_conflicts").get<std::size_t>())
        W.push_back("W5 конфликтов " + std::to_string(snap.at("conflicts").size()));
    int dynAlive = 0;
    for (const auto& [did, d] : snap.at("dynasties").items())
        if (d.at("alive").get<int>()) ++dynAlive;
    if (dynAlive < 3) W.push_back("W домов в живых меньше 3");
    if (snap.at("starts").empty()) E.push_back("V6 нет вариантов старта");
}

// Python's repr(float): the shortest digits that read back to x, fixed notation for
// -4 < decpt <= 16, else d.ddde+XX; integral values keep ".0".
std::string pyRepr(double x) {
    if (x == 0.0) return std::signbit(x) ? "-0.0" : "0.0";
    if (!std::isfinite(x)) return std::isnan(x) ? "NaN" : (x > 0 ? "Infinity" : "-Infinity");
    char buf[64];
    int prec = 0;
    for (prec = 0; prec < 17; ++prec) {
        std::snprintf(buf, sizeof buf, "%.*e", prec, x);
        if (std::strtod(buf, nullptr) == x) break;
    }
    std::string s(buf);
    std::string sign;
    if (s[0] == '-') {
        sign = "-";
        s = s.substr(1);
    }
    const std::size_t e = s.find('e');
    std::string digits = s.substr(0, e);
    digits.erase(std::remove(digits.begin(), digits.end(), '.'), digits.end());
    while (digits.size() > 1 && digits.back() == '0') digits.pop_back();
    const int exp10 = std::atoi(s.c_str() + e + 1);
    const int decpt = exp10 + 1;
    const int nd = int(digits.size());
    std::string out;
    if (-4 < decpt && decpt <= 16) {
        if (decpt <= 0) out = "0." + std::string(std::size_t(-decpt), '0') + digits;
        else if (decpt >= nd) out = digits + std::string(std::size_t(decpt - nd), '0') + ".0";
        else out = digits.substr(0, std::size_t(decpt)) + "." + digits.substr(std::size_t(decpt));
    } else {
        out = digits.substr(0, 1);
        if (nd > 1) out += "." + digits.substr(1);
        char eb[16];
        std::snprintf(eb, sizeof eb, "e%c%02d", exp10 < 0 ? '-' : '+', std::abs(exp10));
        out += eb;
    }
    return sign + out;
}

void canonInto(const OJ& o, std::string& out) {
    switch (o.type()) {
    case OJ::value_t::object: {
        std::vector<std::string> keys;
        for (const auto& [k, v] : o.items()) keys.push_back(k);
        std::sort(keys.begin(), keys.end());
        out += '{';
        for (std::size_t i = 0; i < keys.size(); ++i) {
            if (i) out += ',';
            out += OJ(keys[i]).dump();
            out += ':';
            canonInto(o.at(keys[i]), out);
        }
        out += '}';
        break;
    }
    case OJ::value_t::array:
        out += '[';
        for (std::size_t i = 0; i < o.size(); ++i) {
            if (i) out += ',';
            canonInto(o[i], out);
        }
        out += ']';
        break;
    case OJ::value_t::number_float: out += pyRepr(pyRound(o.get<double>(), 6)); break;
    default: out += o.dump(-1, ' ', false); break;
    }
}

// canon(): json.dumps(rnd(obj), ensure_ascii=False, sort_keys=True, separators=(",", ":"))
std::string canon(const OJ& o) {
    std::string out;
    canonInto(o, out);
    return out;
}

void setPath(OJ& root, const std::string& path, const OJ& value) {
    OJ* d = &root;
    std::size_t pos = 0;
    for (;;) {
        const std::size_t dot = path.find('.', pos);
        const std::string k = path.substr(pos, dot == std::string::npos ? std::string::npos : dot - pos);
        if (dot == std::string::npos) {
            (*d)[k] = value;
            return;
        }
        d = &(*d)[k];
        pos = dot + 1;
    }
}

OJ readJson(const std::string& path) {
    std::ifstream f(path);
    if (!f) throw std::runtime_error("history: cannot read " + path);
    return OJ::parse(f);
}

} // namespace

HistInput loadHistInput(const std::string& dir, const std::string& traitsPath, const std::string& knowledgePath) {
    HistInput in;
    {
        std::ifstream f(dir + "/world.json");
        in.world = f ? OJ::parse(f) : readJson(dir + "/test_world.json");
    }
    in.rules = readJson(dir + "/" + in.world.at("history").value("rules", std::string("history_rules.json")));
    in.cultures = readJson(dir + "/cultures.json");
    in.traits = readJson(traitsPath.empty() ? dir + "/traits.json" : traitsPath);
    in.knowledge = readJson(knowledgePath.empty() ? dir + "/knowledge.json" : knowledgePath);
    return in;
}

bool applyPreset(HistInput& in, const OJ& presets, const std::string& name) {
    const OJ& all = presets.contains("presets") ? presets.at("presets") : presets;
    if (!all.contains(name)) return false;
    OJ root = OJ::object();
    root["history"] = in.world.at("history");
    root["rules"] = in.rules;
    for (const auto& [k, v] : all.at(name).items()) setPath(root, k, v);
    in.world["history"] = root["history"];
    in.rules = root["rules"];
    in.world["history"]["preset"] = name;
    return true;
}

HistResult generateHistory(const HistInput& in, std::optional<std::uint64_t> seed, std::optional<int> years) {
    HistResult res;
    res.seed = seed ? *seed : in.world.at("seed").get<std::uint64_t>();
    res.years = years ? *years : in.world.at("history").at("years").get<int>();
    History h(in, res.seed, res.years);
    h.run();
    res.snapshot = h.snapshot();
    res.events = OJ::array();
    for (const auto& e : h.events) res.events.push_back(e.json());
    res.stats = OJ::array();
    for (const auto& s : h.stats) res.stats.push_back(s);
    validate(res.snapshot, in.rules, in.knowledge, in.traits, res.errors, res.warnings);
    char buf[20];
    std::snprintf(buf, sizeof buf, "%016llx",
                  static_cast<unsigned long long>(shash(canon(res.snapshot), canon(res.events))));
    res.digest = buf;
    res.snapshot["digest"] = res.digest;
    return res;
}

} // namespace lr::sim::history

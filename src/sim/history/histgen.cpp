// LR-238: the history generator, a line-by-line port of gdd/history/proto/histgen.py.
// The order of every float operation follows the reference (Python evaluates left to
// right; sum() over floats is Neumaier-compensated since Python 3.12 - PySum below), so
// one seed gives the same chronicle and snapshot digest in both. Keep it so: change the
// reference and this file together, and re-run tests/data/history/make_expected.py.
#include "sim/history/histgen.hpp"
#include "sim/fate.hpp"
#include "sim/data_fs.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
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
    // LR-245: a game culture (values, customs, faith) and, for a culture the history made,
    // where it came from
    std::string belt, faith, base, root, from, nameSrc;
    OJ nameTab;   // LR-293: the name lists (onset, mid, end_m, end_f, house, place), to spell names
    std::map<std::string, double> values;
    std::vector<std::string> traditions;
    bool derived = false;
    int born = 0;
    Name cname;
    // LR-287: the components of its order (content/culture/orders.json): slot -> option;
    // proto: the culture began without its canon (no historic orders), the history built it
    std::map<std::string, std::string> orders;
    bool proto = false;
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
    // LR-245: the state of its culture and faith (only with the drift)
    std::map<std::string, double> trad, vals;
    std::set<std::string> est;   // its customs: the traditions it keeps
    std::string faith;
    double piety = 0.5;
    int culSince = 0, faithSince = 0;
    // LR-287: its order: slot -> the option it keeps, and the strength of every option ("slot.option")
    std::map<std::string, std::string> ord;
    std::map<std::string, double> ordS;
    int ordSince = 0;
    std::string polity;   // LR-299: the state it belongs to (empty: on its own)
    int polSince = 0;     // LR-302: the year it came under that state, and whether by the sword
    bool polConquered = false;
};
// LR-299: a state: settlements under the chief of the capital
struct Polity {
    std::string id, capital, ruler;
    int founded = 0;
    std::optional<int> ended;
    std::vector<std::string> members;   // the capital first
    int peak = 0;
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

// LR-245: a faith of the game (content/culture/religions) or one the history made (a heresy,
// a syncretic faith)
struct FaithDef {
    std::string id, base, root, kind = "game", power, founder, from;
    int year = 0;
    double zeal = 0.2, tolerance = 0.5;
    std::map<std::string, double> rites, sins, values;
    OJ liks = OJ::object();
    std::vector<std::string> parents;
    OJ changes = OJ::array();
    Name cname;            // LR-287: a faith born in the history has a name of its own
    bool named = false;
    std::string worship;   // LR-287: born: the kind of worship (genesis.kinds)
    std::map<std::string, std::string> doc;   // LR-297: its doctrines: slot -> option (content/culture/doctrines.json)
};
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
    // LR-245: the drift of cultures and faiths
    bool drift = false;
    const OJ* Dr = nullptr;
    std::map<std::string, FaithDef> F;
    std::vector<std::string> valueIds, derivedCultures, derivedFaiths;
    std::map<std::string, std::map<std::string, double>> tradValues;
    std::map<Key2, int> contactYears;
    std::map<std::string, std::string> prophets;   // person -> the sect they preach
    std::size_t yearFirstEvent = 0;
    // LR-289: the fateful events (fate.hpp); off for the reference world
    bool fateOn = false;
    // LR-299: states (rules.polities, on when the world asks: history.polities)
    bool polOn = false;
    const OJ* Po = nullptr;
    std::map<std::string, Polity> pol;
    std::map<Key2, int> wars;   // polity pair -> the year the war began
    fate::Rules FR;
    fate::State FS;
    std::size_t fateFromEv = 0;
    std::map<std::string, std::map<std::string, double>> valTraitK, valKnowK;
    // LR-287: the components of orders (content/culture/orders.json) and the mode of the start:
    // canonical (the historic orders: every culture starts with its canon and keeps it) or
    // emergent (the peoples start with the proto kit of their belt; customs, orders and faiths
    // grow out of what happens). What a mode lets change: rules.drift.modes.<mode>.
    struct OrderOpt {
        std::string slot, id;
        std::map<std::string, double> values;
        OJ norms = OJ::object();
    };
    std::map<std::string, OrderOpt> Ord;   // "slot.option"
    std::vector<std::string> ordSlots;
    std::map<std::string, std::vector<std::string>> slotOpts;
    std::string mode = "canonical";
    OJ modeFlags = OJ::object();
    // LR-297: the doctrines of faiths (content/culture/doctrines.json; CK3 doctrines, RimWorld
    // precepts) and what customs think of traits (traditions.json trait_views). A faith keeps one
    // option a slot; the options say what traits are virtues or sins, which deeds please or
    // shame, and how often the people of a settlement kill, raid, feud, steal (norms).
    struct DocOpt {
        std::string slot, id;
        std::map<std::string, double> values, views, rites, sins;
        OJ norms = OJ::object();
        double zeal = 0.0, tol = 0.0;
    };
    std::map<std::string, DocOpt> Doc;   // "slot.option"
    std::vector<std::string> docSlots;
    std::map<std::string, std::vector<std::string>> docOpts;
    std::map<std::string, std::map<std::string, double>> tradViews;
    std::map<std::string, std::map<std::string, double>> reformP;   // faith -> slot -> pressure of the reform
    std::map<std::string, int> reformedAt;
    bool allow(const char* k) const { return modeFlags.value(k, true); }

    History(const HistInput& in, std::uint64_t seed_, int years_)
        : tw(in.world), Hc(in.world.at("history")), R(in.rules), seed(seed_), years(years_),
          vol(in.world.at("history").at("volatility").get<double>()), map(in.world, seed_) {
        for (const auto& c : in.cultures.at("cultures")) {
            Culture cu = parseCulture(c);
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
        // LR-245: the game's cultures the history names without an entry of their own, its
        // faiths and values; the drift runs when the rules carry it
        if (!in.game.is_null()) {
            if (in.game.contains("orders"))   // LR-287
                for (const auto& sl : in.game.at("orders").value("slots", OJ::array())) {
                    const std::string slot = sl.at("id").get<std::string>();
                    ordSlots.push_back(slot);
                    for (const auto& o : sl.at("options")) {
                        OrderOpt d;
                        d.slot = slot;
                        d.id = o.at("id").get<std::string>();
                        if (o.contains("values"))
                            for (const auto& [v, w] : o.at("values").items()) d.values[v] = w.get<double>();
                        if (o.contains("norms")) d.norms = o.at("norms");
                        slotOpts[slot].push_back(d.id);
                        Ord[slot + "." + d.id] = std::move(d);
                    }
                }
            std::set<std::string> want;
            for (const auto& c : Hc.at("cultures")) want.insert(c.get<std::string>());
            for (const auto& g : Hc.at("start_settlements")) want.insert(g.at("culture").get<std::string>());
            for (const auto& id : want)
                if (!C.count(id)) buildGameCulture(in, id);
            if (in.game.contains("doctrines"))   // LR-297
                for (const auto& sl : in.game.at("doctrines").value("slots", OJ::array())) {
                    const std::string slot = sl.at("id").get<std::string>();
                    docSlots.push_back(slot);
                    for (const auto& o : sl.at("options")) {
                        DocOpt d;
                        d.slot = slot;
                        d.id = o.at("id").get<std::string>();
                        auto mp = [&](const char* k, std::map<std::string, double>& m) {
                            if (o.contains(k) && o.at(k).is_object())
                                for (const auto& [x, w] : o.at(k).items()) m[x] = w.get<double>();
                        };
                        mp("values", d.values);
                        mp("trait_views", d.views);
                        mp("rites", d.rites);
                        mp("sins", d.sins);
                        if (o.contains("norms")) d.norms = o.at("norms");
                        if (o.contains("faith")) {
                            d.zeal = o.at("faith").value("zeal", 0.0);
                            d.tol = o.at("faith").value("tolerance", 0.0);
                        }
                        docOpts[slot].push_back(d.id);
                        Doc[slot + "." + d.id] = std::move(d);
                    }
                }
            if (in.game.contains("trad_views"))
                for (const auto& [id, j] : in.game.at("trad_views").items())
                    for (const auto& [t, w] : j.items()) tradViews[id][t] = w.get<double>();
            if (in.game.contains("religions"))
                for (const auto& [id, j] : in.game.at("religions").items()) {
                    F[id] = faithFrom(id, j);
                    if (j.contains("doctrines") && j.at("doctrines").is_object())   // LR-297
                        for (const auto& [slot, o] : j.at("doctrines").items())
                            if (o.is_string() && Doc.count(slot + "." + o.get<std::string>())) F[id].doc[slot] = o.get<std::string>();
                    completeDoc(F[id]);
                }
            if (in.game.contains("values"))
                for (const auto& v : in.game.at("values")) valueIds.push_back(v.get<std::string>());
            if (in.game.contains("traditions"))
                for (const auto& [id, j] : in.game.at("traditions").items())
                    for (const auto& [v, w] : j.items()) tradValues[id][v] = w.get<double>();
        }
        drift = R.contains("drift") && !in.game.is_null();
        if (!in.fate.is_null()) {
            FR = fate::parseRules(fate::J::parse(in.fate.dump()));
            fateOn = FR.loaded && FR.enabled;
            if (Hc.contains("fate_intensity") && Hc.at("fate_intensity").is_number()) FR.intensity = Hc.at("fate_intensity").get<double>();
        }
        if (drift) Dr = &R.at("drift");
        if (R.contains("polities") && !in.game.is_null() && Hc.contains("polities") && Hc.at("polities").is_boolean() &&
            Hc.at("polities").get<bool>()) {
            polOn = true;
            Po = &R.at("polities");
        }
        if (drift) {   // LR-287: the mode of the start and what it lets change
            mode = Hc.value("orders", std::string("canonical"));
            if (Dr->contains("modes") && Dr->at("modes").contains(mode)) modeFlags = Dr->at("modes").at(mode);
            if (mode == "emergent")
                for (auto& [id, cu] : C)
                    if (!cu.belt.empty()) protoize(in, cu);
        }
    }

    // LR-287: the option of a slot whose norms say `key` = `val` ("" when none)
    std::string optionByNorm(const std::string& slot, const std::string& key, const std::string& val) const {
        auto it = slotOpts.find(slot);
        if (it == slotOpts.end() || val.empty()) return {};
        for (const auto& o : it->second) {
            const OJ& n = Ord.at(slot + "." + o).norms;
            if (n.contains(key) && n.at(key).is_string() && n.at(key).get<std::string>() == val) return o;
        }
        return {};
    }

    // the norms of a culture follow its orders
    void normsFromOrders(Culture& cu) const {
        for (const auto& [slot, o] : cu.orders) {
            auto it = Ord.find(slot + "." + o);
            if (it == Ord.end()) continue;
            for (const auto& [k, v] : it->second.norms.items()) {
                if (k == "succession") cu.succession = v.get<std::string>();
                else if (k == "punish_theft") cu.punishTheft = v.get<std::string>();
                else if (k == "punish_murder") cu.punishMurder = v.get<std::string>();
                else if (k == "lineage") cu.lineage = v.get<std::string>();
                else if (k == "residence") cu.residence = v.get<std::string>();
                else if (k == "feud_tolerance") cu.feudTolerance = v.get<double>();
            }
        }
    }

    // the canon of a game culture: its government's orders (by culture, else by belt, else the
    // default government), its own "orders" over them; a slot neither names follows the norms
    // of its kit
    void canonOrders(const HistInput& in, Culture& cu, const OJ& g) {
        if (Ord.empty()) return;
        const OJ* gov = nullptr;
        const OJ* dflt = nullptr;
        if (in.game.contains("governments"))
            for (const auto& [gid, gj] : in.game.at("governments").items()) {
                const OJ cl = gj.value("cultures", OJ::array()), bl = gj.value("belts", OJ::array());
                if (std::find(cl.begin(), cl.end(), OJ(cu.id)) != cl.end()) gov = &gj;
                else if (!gov && std::find(bl.begin(), bl.end(), OJ(cu.belt)) != bl.end()) gov = &gj;
                if (gj.value("default", false)) dflt = &gj;
            }
        if (!gov) gov = dflt;
        auto take = [&](const OJ& o) {
            for (const auto& [slot, v] : o.items())
                if (v.is_string() && Ord.count(slot + "." + v.get<std::string>())) cu.orders[slot] = v.get<std::string>();
        };
        if (gov && gov->contains("orders")) take(gov->at("orders"));
        if (g.contains("orders") && g.at("orders").is_object()) take(g.at("orders"));
        const std::pair<const char*, const std::string*> byNorm[] = {
            {"succession", &cu.succession}, {"punish_theft", &cu.punishTheft}, {"punish_murder", &cu.punishMurder},
            {"lineage", &cu.lineage}, {"residence", &cu.residence}};
        for (const auto& slot : ordSlots) {
            if (cu.orders.count(slot)) continue;
            for (const auto& [key, val] : byNorm) {
                const std::string o = optionByNorm(slot, key, *val);
                if (!o.empty()) {
                    cu.orders[slot] = o;
                    break;
                }
            }
            if (!cu.orders.count(slot) && !slotOpts.at(slot).empty()) cu.orders[slot] = slotOpts.at(slot).front();
        }
        normsFromOrders(cu);
    }

    // no historic orders: the people of a culture start with the proto kit of its belt (a few
    // values, customs and orders); the history builds the rest. The culture gets a name of its own.
    void protoize(const HistInput& in, Culture& cu) {
        const OJ& kits = in.cultures.at("kits");
        const OJ& kit = kits.contains(cu.belt) ? kits.at(cu.belt) : kits.begin().value();
        const OJ proto = kit.value("proto", OJ::object());
        const OJ& Em = Dr->contains("emergent") ? Dr->at("emergent") : OJ::object();
        const double keep = Em.value("values_keep", 0.0);
        std::map<std::string, double> vals;
        for (const auto& [v, w] : cu.values) vals[v] = pyRound(w * keep, 3);
        if (proto.contains("values"))
            for (const auto& [v, w] : proto.at("values").items()) vals[v] = pyRound(vals[v] + w.get<double>(), 3);
        cu.values = vals;
        cu.traditions.clear();
        for (const auto& t : proto.value("traditions", OJ::array())) cu.traditions.push_back(t.get<std::string>());
        cu.faith.clear();
        cu.orders.clear();
        if (proto.contains("orders"))
            for (const auto& [slot, v] : proto.at("orders").items())
                if (Ord.count(slot + "." + v.get<std::string>())) cu.orders[slot] = v.get<std::string>();
        normsFromOrders(cu);
        valueWeights(cu);
        cu.proto = true;
        cu.derived = true;
        cu.nameSrc = cu.id;
        cu.cname = Name{cu.id, {"o" + std::to_string(shash(seed, cu.id, "proto", "o") % cu.nOnset),
                                "p" + std::to_string(shash(seed, cu.id, "proto", "p") % cu.nPlace)}};
        derivedCultures.push_back(cu.id);
    }

    static Culture parseCulture(const OJ& c) {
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
        cu.nameTab = nm;
        cu.nOnset = nm.at("onset").size();
        cu.nMid = nm.at("mid").size();
        cu.nEndM = nm.at("end_m").size();
        cu.nEndF = nm.at("end_f").size();
        cu.nHouse = nm.at("house").size();
        cu.nPlace = nm.at("place").size();
        cu.midChance = num(nm, "mid_chance", 0.0);
        return cu;
    }

    // LR-245: a game culture in the history: the kit of its belt (names, norms, biomes),
    // the overrides of cultures.json, its values turned into trait weights and knowledge bias
    void buildGameCulture(const HistInput& in, const std::string& id) {
        const OJ& games = in.game.at("cultures");
        if (!games.contains(id)) throw std::runtime_error("history: no culture " + id);
        const OJ& g = games.at(id);
        const std::string belt = str(g, "belt");
        const OJ& kits = in.cultures.at("kits");
        const OJ& kit = kits.contains(belt) ? kits.at(belt) : kits.begin().value();
        OJ def = OJ::object();
        def["id"] = id;
        def["settlement_scheme"] = kit.value("settlement_scheme", std::string("hamlet"));
        def["biome_pref"] = kit.at("biome_pref");
        def["norms"] = kit.at("norms");
        def["names"] = kit.at("names");
        if (in.cultures.contains("overrides") && in.cultures.at("overrides").contains(id))
            for (const auto& [k, v] : in.cultures.at("overrides").at(id).items()) {
                if (v.is_object() && def.contains(k) && def[k].is_object())
                    for (const auto& [k2, v2] : v.items()) def[k][k2] = v2;
                else def[k] = v;
            }
        for (const char* key : {"value_traits", "value_knowledge"}) {
            if (!in.cultures.contains(key)) continue;
            auto& out = std::string(key) == "value_traits" ? valTraitK : valKnowK;
            for (const auto& [v, m] : in.cultures.at(key).items())
                for (const auto& [t, k] : m.items()) out[v][t] = k.get<double>();
        }
        Culture cu = parseCulture(def);
        cu.belt = belt;
        cu.faith = str(g, "faith");
        cu.root = id;
        if (g.contains("values") && g.at("values").is_object())
            for (const auto& [v, w] : g.at("values").items()) cu.values[v] = w.get<double>();
        if (g.contains("traditions"))
            for (const auto& t : g.at("traditions")) cu.traditions.push_back(t.get<std::string>());
        valueWeights(cu);
        canonOrders(in, cu, g);   // LR-287
        C[id] = std::move(cu);
    }

    // values -> trait weights and knowledge bias: 1 + sum of value x k, never below 0.2
    void valueWeights(Culture& cu) const {
        cu.traitWeights.clear();
        cu.knowledgeBias.clear();
        for (int pass = 0; pass < 2; ++pass) {
            const auto& K_ = pass == 0 ? valTraitK : valKnowK;
            auto& out = pass == 0 ? cu.traitWeights : cu.knowledgeBias;
            for (const auto& [v, w] : cu.values) {
                auto it = K_.find(v);
                if (it == K_.end()) continue;
                for (const auto& [t, k] : it->second) {
                    auto o = out.find(t);
                    out[t] = (o == out.end() ? 1.0 : o->second) + w * k;
                }
            }
            for (auto& [t, w] : out) w = std::max(0.2, w);
        }
    }

    static FaithDef faithFrom(const std::string& id, const OJ& j) {
        FaithDef f;
        f.id = id;
        f.root = id;
        f.power = str(j, "power");
        f.zeal = num(j, "zeal", 0.2);
        f.tolerance = num(j, "tolerance", 0.5);
        for (const char* k : {"rites", "sins", "values"}) {
            if (!j.contains(k) || !j.at(k).is_object()) continue;
            auto& m = std::string(k) == "rites" ? f.rites : std::string(k) == "sins" ? f.sins : f.values;
            for (const auto& [x, w] : j.at(k).items()) m[x] = w.get<double>();
        }
        if (j.contains("liks")) f.liks = j.at("liks");
        return f;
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
    const Person& pp(const std::string& id) const { return people.at(id); }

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
    // a culture the history split off still counts as kin of its root (LR-245)
    const std::string& cultureRoot(const std::string& cul) const {
        const Culture& c = C.at(cul);
        return c.root.empty() ? c.id : c.root;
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
        Name nm = namePartsOnce(N, cul, sex, tag);
        // LR-302: syllables can spell a famous name of another world (rules.names.banned):
        // draw again under a tag of its own
        for (int k = 1; k <= 8 && bannedName(N, nm); ++k) nm = namePartsOnce(N, cul, sex, tag + "#" + std::to_string(k));
        return nm;
    }
    Name namePartsOnce(const Culture& N, const std::string& cul, char sex, const std::string& tag) const {
        Name nm{N.nameSrc.empty() ? cul : N.nameSrc, {}};
        nm.s.push_back("o" + std::to_string(shash(seed, tag, "o") % N.nOnset));
        if (unit(seed, tag, "mc") < N.midChance) nm.s.push_back("i" + std::to_string(shash(seed, tag, "i") % N.nMid));
        nm.s.push_back(sex == 'm' ? "m" + std::to_string(shash(seed, tag, "e") % N.nEndM)
                                  : "f" + std::to_string(shash(seed, tag, "e") % N.nEndF));
        return nm;
    }
    bool bannedName(const Culture& N, const Name& nm) const {
        if (!R.contains("names") || !R.at("names").contains("banned") || !N.nameTab.is_object()) return false;
        static const std::map<char, const char*> tab{{'o', "onset"}, {'i', "mid"}, {'m', "end_m"}, {'f', "end_f"}, {'h', "house"}, {'p', "place"}};
        for (int col = 0; col < 2; ++col) {
            std::string w;
            for (const auto& x : nm.s) {
                const OJ& t = N.nameTab.at(tab.at(x[0]));
                const OJ& e = t.at(std::size_t(std::stoi(x.substr(1))));
                if (e.is_array() && e.size() > std::size_t(col)) w += e.at(std::size_t(col)).get<std::string>();
                else if (e.is_string()) w += e.get<std::string>();
            }
            for (auto& ch : w) ch = char(std::tolower(static_cast<unsigned char>(ch)));
            for (const auto& b : R.at("names").at("banned"))
                if (b.is_string() && b.get<std::string>() == w) return true;
        }
        return false;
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
        // LR-297: what the faith and the customs of the parents' settlement honour, children grow into
        std::map<std::string, double> views;
        if (docOn() && !parents.empty() && people.count(parents[0])) views = viewsOf(people.at(parents[0]).settle);
        const double vk = views.empty() ? 0.0 : dr("traits").value("view_k", 0.0);
        auto vm = [&](const std::string& t) { return vk == 0.0 ? 1.0 : std::max(0.1, 1.0 + vk * getv(views, t)); };
        auto wt = [&](const std::string& t) {
            auto it = w.find(t);
            return Tr.at(t).weight * (it == w.end() ? 1.0 : it->second) * vm(t);
        };
        std::vector<std::string> out;
        for (const auto& par : parents)
            for (const auto& t : people.at(par).traits) {
                const double inh = (Tr.count(t) ? Tr.at(t).inherit : 0.2) * vm(t);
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
            nm = Name{N.nameSrc.empty() ? cul : N.nameSrc, {"o" + std::to_string(shash(seed, sid, att, "o") % N.nOnset),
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
        if (drift) initCultureState(st.at(sid), cul);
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
            if (fateOn) prod *= fate::harvestMult(FR, FS, sid, s.cx * map.cellM / 1000.0, s.cy * map.cellM / 1000.0, y);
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
        const std::string rule = normOf(sid, "succession", C.at(s.cul).succession);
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
        // LR-287: the eldest of the house first; or the whole village chooses
        if (rule == "seniority") {
            std::vector<std::string> kinv;
            for (const auto& q : ad)
                if (pp(q).dyn == op.dyn || kin(q, old, 1)) kinv.push_back(q);
            std::stable_sort(kinv.begin(), kinv.end(), byBorn);
            return kinv;
        }
        if (rule == "elective") return byRespect(ad, sid);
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
        if (docOn()) v += dr("traits").value("respect_k", 0.0) * viewOfPerson(pid, sid);   // LR-297: virtues by the faith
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
                bool killer = A.has("proud") || A.has("stubborn") || A.has("unscrupulous");
                if (!killer && docOn()) killer = traitActMult(a, "murder") > 1.0;   // LR-297: the cruel, the wrathful
                if (e > S_.at("murder_at").get<double>() && killer &&
                    r("murder", a, b) < S_.at("murder_base").get<double>() * vol * 2 * actMult(sid, a, "murder"))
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
        const std::string murderLaw = normOf(sid, "punish_murder", norms.punishMurder);   // LR-287
        if (murderLaw == "exile" && !chief.empty() && chief != a) exile(sid, chief, a);
        if (da != db && (murderLaw == "feud" || r("feud", a, b) < feudTolOf(sid)) && !feudOf(da, db)) {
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
            if (!alive(pid) || !(pp(pid).has("unscrupulous") || (docOn() && traitActMult(pid, "theft") > 1.0))) continue;
            const double q = S_.at("theft_base").get<double>() * vol * (hungry ? 2.0 : 0.3) * actMult(sid, pid, "theft");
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
            const std::string how = normOf(sid, "punish_theft", C.at(st.at(sid).cul).punishTheft);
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
        if (drift) {   // LR-245: the people who leave take their ways with them
            Settlement& N = st.at(nsid);
            N.trad = s->trad;
            N.vals = s->vals;
            N.est = s->est;
            N.faith = s->faith;
            N.piety = s->piety;
            N.culSince = s->culSince;
            N.faithSince = s->faithSince;
        }
        if (polOn && !s->polity.empty() && pol.count(s->polity) && !tension) polJoin(s->polity, nsid);   // LR-299: a colony stays in the state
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
                                (cultureRoot(st.at(a).cul) != cultureRoot(st.at(b).cul) ? Pp.at("raid_other_culture").get<double>() : 0.0);
                motive += feudOf(pp(st.at(a).chief).dyn, pp(st.at(b).chief).dyn) ? 0.5 : 0.0;
                motive += pp(st.at(a).chief).has("proud") ? 0.2 : 0.0;
                if (motive <= 0 || r("raid", a, b) >= Pp.at("raid_base").get<double>() * vol * 2 * motive * actMult(a, st.at(a).chief, "raid") * polRaidMult(a, b))
                    continue;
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
                    const double tol = feudTolOf(b);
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
        if (drift) {
            std::set<std::string> cs, fs;
            for (const auto& s : al) {
                cs.insert(st.at(s).cul);
                if (!st.at(s).faith.empty()) fs.insert(st.at(s).faith);
            }
            out["cultures"] = int(cs.size());
            out["faiths"] = int(fs.size());
        }
        if (polOn) {
            int n = 0, big = 0;
            for (const auto& [pid, P] : pol)
                if (!P.ended) ++n, big = std::max(big, int(P.members.size()));
            out["polities"] = n;
            out["polity_max"] = big;
            out["wars"] = int(wars.size());
        }
        return out;
    }

    // ---------------------------------------------------------------- LR-245: culture and faith drift
    // CK3-like: a culture is a set of customs (traditions) and values, a faith is rites, sins,
    // values, zeal and tolerance; Azgaar-like contact by distance. Every number is in rules.drift.
    const OJ& dr(const char* k) const { return Dr->at(k); }
    static double dn(const OJ& j, const char* k) { return j.at(k).get<double>(); }
    static double getv(const std::map<std::string, double>& m, const std::string& k) {
        auto it = m.find(k);
        return it == m.end() ? 0.0 : it->second;
    }
    static double clampd(double v, double lo, double hi) { return std::max(lo, std::min(hi, v)); }

    OJ cultureState(const Settlement& s) const {
        OJ tr = OJ::object(), vals = OJ::object();
        for (const auto& [t, v] : s.trad) tr[t] = pyRound(v, 3);
        for (const auto& [v, w] : s.vals) vals[v] = pyRound(w, 3);
        return OJ{{"customs", std::vector<std::string>(s.est.begin(), s.est.end())}, {"traditions", tr}, {"values", vals},
                  {"faith", nullable(s.faith)}, {"piety", pyRound(s.piety, 3)}, {"culture_since", s.culSince},
                  {"faith_since", s.faithSince}, {"orders", ordJ(s.ord)}, {"order_strength", ordStrength(s)}, {"orders_since", s.ordSince},
                  {"trait_views", viewsJ(s)}};
    }
    // LR-297: what the settlement thinks of traits (its faith's doctrines and its customs)
    OJ viewsJ(const Settlement& s) const {
        OJ o = OJ::object();
        for (const auto& [sid, x] : st)
            if (&x == &s)
                for (const auto& [t, v] : viewsOf(sid))
                    if (std::fabs(v) >= 0.05) o[t] = pyRound(v, 2);
        return o;
    }
    static OJ ordJ(const std::map<std::string, std::string>& m) {
        OJ o = OJ::object();
        for (const auto& [k, v] : m) o[k] = v;
        return o;
    }
    OJ ordStrength(const Settlement& s) const {
        OJ o = OJ::object();
        for (const auto& [k, v] : s.ordS) o[k] = pyRound(v, 3);
        return o;
    }

    void initCultureState(Settlement& s, const std::string& cul) {
        const Culture& cu = C.at(cul);
        const double start = dn(dr("tradition"), "start");
        s.trad.clear();
        s.est.clear();
        for (const auto& t : cu.traditions) {
            s.trad[t] = start;
            s.est.insert(t);
        }
        s.vals = cu.values;
        s.faith = F.count(cu.faith) ? cu.faith : std::string();
        const double zeal = s.faith.empty() ? 0.0 : F.at(s.faith).zeal;
        const OJ& Fa = dr("faith");
        s.piety = clampd(dn(Fa, "piety_start") + zeal * dn(Fa, "piety_zeal"), 0.0, 1.0);
        if (s.faith.empty() && Dr->contains("emergent")) s.piety = Dr->at("emergent").value("piety_start", s.piety);
        s.culSince = s.faithSince = s.ordSince = y;
        // LR-287: the orders of the culture, each at the start strength
        s.ord = cu.orders;
        s.ordS.clear();
        if (Dr->contains("orders"))
            for (const auto& [slot, o] : s.ord) s.ordS[slot + "." + o] = dn(dr("orders"), "start");
    }

    // LR-287: a norm of the settlement: what the option it keeps says, else its culture's
    std::string normOf(const std::string& sid, const char* key, const std::string& dflt) const {
        if (!drift) return dflt;
        const Settlement& s = st.at(sid);
        for (const auto& [slot, o] : s.ord) {
            auto it = Ord.find(slot + "." + o);
            if (it != Ord.end() && it->second.norms.contains(key) && it->second.norms.at(key).is_string())
                return it->second.norms.at(key).get<std::string>();
        }
        return dflt;
    }
    double feudTolOf(const std::string& sid) const {
        const double t = feudTolBase(sid);
        return docOn() ? clampd(t * normMult(sid, "feud"), 0.0, 1.0) : t;   // LR-297
    }
    double feudTolBase(const std::string& sid) const {
        const double dflt = C.at(st.at(sid).cul).feudTolerance;
        if (!drift) return dflt;
        for (const auto& [slot, o] : st.at(sid).ord) {
            auto it = Ord.find(slot + "." + o);
            if (it != Ord.end() && it->second.norms.contains("feud_tolerance")) return it->second.norms.at("feud_tolerance").get<double>();
        }
        return dflt;
    }

    void applyEffect(Settlement& s, const OJ& eff) {
        const double mx = dn(dr("tradition"), "max");
        if (eff.contains("values"))
            for (const auto& [v, d] : eff.at("values").items()) s.vals[v] = clampd(getv(s.vals, v) + d.get<double>(), -1.0, 1.0);
        if (eff.contains("traditions"))
            for (const auto& [t, d] : eff.at("traditions").items()) s.trad[t] = clampd(getv(s.trad, t) + d.get<double>(), 0.0, mx);
        if (eff.contains("piety")) s.piety = clampd(s.piety + dn(eff, "piety"), 0.0, 1.0);
        if (eff.contains("orders") && allow("orders"))   // LR-287: a push to an option of a slot
            for (const auto& [o, d] : eff.at("orders").items())
                if (Ord.count(o)) s.ordS[o] = clampd(getv(s.ordS, o) + d.get<double>(), 0.0, 1.0);
    }

    // how far the state of a settlement is from a culture
    double cultureDist(const Settlement& s, const Culture& c) const {
        const OJ& Cu = dr("culture");
        const double fixed = dn(dr("tradition"), "fixed");
        double dv = 0.0;
        for (const auto& v : valueIds) dv += std::fabs(getv(s.vals, v) - getv(c.values, v));
        dv /= std::max<std::size_t>(1, valueIds.size());
        std::set<std::string> mine, theirs(c.traditions.begin(), c.traditions.end()), all;
        for (const auto& t : s.est)
            if (getv(s.trad, t) >= fixed) mine.insert(t);
        all = mine;
        all.insert(theirs.begin(), theirs.end());
        std::size_t diff = 0;
        for (const auto& t : all) diff += mine.count(t) != theirs.count(t);
        double dord = 0.0;   // LR-287: the share of the slots where the orders differ
        if (!c.orders.empty()) {
            std::size_t od = 0;
            for (const auto& [slot, o] : c.orders) {
                auto it = s.ord.find(slot);
                od += it == s.ord.end() || it->second != o;
            }
            dord = double(od) / double(c.orders.size());
        }
        return dn(Cu, "values_w") * dv + dn(Cu, "traditions_w") * double(diff) / double(std::max<std::size_t>(1, all.size())) +
               Cu.value("orders_w", 0.0) * dord;
    }

    double zealOf(const std::string& f) const { return F.count(f) ? F.at(f).zeal : 0.0; }
    double tolOf(const std::string& f) const { return F.count(f) ? F.at(f).tolerance : 1.0; }
    std::string rootOf(const std::string& f) const { return F.count(f) ? F.at(f).root : f; }

    // ---------------------------------------------------------------- LR-297: doctrines and traits
    bool docOn() const { return drift && !Doc.empty(); }
    const DocOpt* docOf(const FaithDef& f, const std::string& slot) const {
        auto it = f.doc.find(slot);
        if (it == f.doc.end()) return nullptr;
        auto d = Doc.find(slot + "." + it->second);
        return d == Doc.end() ? nullptr : &d->second;
    }
    static double dot(const std::map<std::string, double>& a, const std::map<std::string, double>& b) {
        double v = 0.0;
        for (const auto& [k, x] : a) v += x * getv(b, k);
        return v;
    }
    // LR-302: how well an option fits a people's values. The values are centred (what they care
    // about MORE than about the rest) and scaled, the option's weights normalised: a raw dot made
    // the options with the biggest positive weights (glory of war, pride of blood) win everywhere.
    double fit(const std::map<std::string, double>& opt, const std::map<std::string, double>& vals) const {
        if (opt.empty()) return 0.0;
        double mean = 0.0;
        int n = 0;
        for (const auto& v : valueIds) mean += getv(vals, v), ++n;
        for (const auto& [k, x] : vals)
            if (std::find(valueIds.begin(), valueIds.end(), k) == valueIds.end()) mean += x, ++n;
        mean = n ? mean / n : 0.0;
        double big = 0.0, l1 = 0.0;
        for (const auto& v : valueIds) big = std::max(big, std::fabs(getv(vals, v) - mean));
        for (const auto& [k, x] : vals) big = std::max(big, std::fabs(x - mean));
        for (const auto& [k, x] : opt) l1 += std::fabs(x);
        if (big < 1e-9 || l1 < 1e-9) return 0.0;
        double v = 0.0;
        for (const auto& [k, x] : opt) v += x * (getv(vals, k) - mean) / big;
        return v / l1;
    }
    // a slot the faith's file does not name: the option that fits its values, rites and sins best
    void completeDoc(FaithDef& f) const {
        for (const auto& slot : docSlots) {
            if (docOf(f, slot)) continue;
            std::string best;
            double bv = -1e9;
            for (const auto& o : docOpts.at(slot)) {
                const DocOpt& d = Doc.at(slot + "." + o);
                double v = fit(d.values, f.values);
                for (const auto& [m, w] : d.rites) v += f.rites.count(m) ? 0.3 : 0.0;
                for (const auto& [m, w] : d.sins) v += f.sins.count(m) ? 0.3 : 0.0;
                if (v > bv) {
                    bv = v;
                    best = o;
                }
            }
            if (!best.empty()) f.doc[slot] = best;
        }
    }
    // the doctrines' rites and sins join the faith's; its zeal and tolerance move
    void applyDoc(FaithDef& f) const {
        for (const auto& slot : docSlots)
            if (const DocOpt* d = docOf(f, slot)) {
                for (const auto& [m, w] : d->rites) f.rites[m] = std::max(getv(f.rites, m), w);
                for (const auto& [m, w] : d->sins) f.sins[m] = std::max(getv(f.sins, m), w);
                f.zeal = pyRound(clampd(f.zeal + d->zeal, 0.0, 1.0), 3);
                f.tolerance = pyRound(clampd(f.tolerance + d->tol, 0.0, 1.0), 3);
            }
    }
    OJ docJ(const FaithDef& f) const {
        OJ o = OJ::object();
        for (const auto& [k, v] : f.doc) o[k] = v;
        return o;
    }
    // what a settlement thinks of traits: its faith's doctrines and its customs
    std::map<std::string, double> viewsOf(const std::string& sid) const {
        std::map<std::string, double> v;
        if (!docOn() || !st.count(sid)) return v;
        const Settlement& s = st.at(sid);
        if (F.count(s.faith))
            for (const auto& slot : docSlots)
                if (const DocOpt* d = docOf(F.at(s.faith), slot))
                    for (const auto& [t, w] : d->views) v[t] += w;
        for (const auto& t : s.est)
            if (auto it = tradViews.find(t); it != tradViews.end())
                for (const auto& [tr, w] : it->second) v[tr] += w;
        for (auto& [t, w] : v) w = clampd(w, -1.0, 1.0);
        return v;
    }
    // the faith of the settlement bends how often its people do `act` (norms of the doctrines)
    double normMult(const std::string& sid, const char* act) const {
        if (!docOn() || !st.count(sid) || !F.count(st.at(sid).faith)) return 1.0;
        double m = 1.0;
        for (const auto& slot : docSlots)
            if (const DocOpt* d = docOf(F.at(st.at(sid).faith), slot))
                if (d->norms.contains(act)) m *= d->norms.at(act).get<double>();
        return m;
    }
    // a person's traits bend how often they do `act` (rules.drift.traits.acts.<act>.<trait>)
    double traitActMult(const std::string& pid, const char* act) const {
        if (!docOn() || !Dr->contains("traits")) return 1.0;
        const OJ& A = dr("traits").value("acts", OJ::object());
        if (!A.contains(act)) return 1.0;
        double m = 1.0;
        for (const auto& t : pp(pid).traits)
            if (A.at(act).contains(t)) m *= A.at(act).at(t).get<double>();
        return m;
    }
    double actMult(const std::string& sid, const std::string& pid, const char* act) const {
        return normMult(sid, act) * traitActMult(pid, act);
    }
    // the faith (piety) and the customs of a settlement say what a person is worth by their traits
    double viewOfPerson(const std::string& pid, const std::string& sid) const {
        if (!docOn() || !st.count(sid)) return 0.0;
        const auto v = viewsOf(sid);
        double x = 0.0;
        for (const auto& t : pp(pid).traits) x += getv(v, t);
        return x;
    }

    // a doctrine of every slot for a faith that is born: the option that fits the values of the
    // people, and the traits of the founder (a cruel prophet hears a cruel god), with a little chance
    void bornDoc(FaithDef& f, const std::string& sid, const std::string& founder) {
        const OJ& G = dr("doctrines");
        const Settlement& s = st.at(sid);
        for (const auto& slot : docSlots) {
            std::string best;
            double bv = -1e9;
            for (const auto& o : docOpts.at(slot)) {
                const DocOpt& d = Doc.at(slot + "." + o);
                double v = fit(d.values, s.vals);
                if (!founder.empty())
                    for (const auto& t : pp(founder).traits) v += dn(G, "founder_k") * getv(d.views, t);
                v += dn(G, "noise") * unit(seed, f.id, "doc", slot, o);
                if (v > bv) {
                    bv = v;
                    best = o;
                }
            }
            if (!best.empty()) f.doc[slot] = best;
        }
        applyDoc(f);
    }

    // the share of the adults of a settlement with each trait
    std::map<std::string, double> traitShares(const std::string& sid) const {
        std::map<std::string, double> m;
        const auto ad = adults(sid);
        if (ad.empty()) return m;
        for (const auto& q : ad)
            for (const auto& t : pp(q).traits) m[t] += 1.0;
        for (auto& [t, v] : m) v /= double(ad.size());
        return m;
    }

    // the people make the ways: the traits of the many push the values and customs of their
    // settlement (rules.drift.traits.push), the faith's doctrines pull its values a little
    void traitsPushYear() {
        if (!docOn()) return;
        const OJ Tt = Dr->value("traits", OJ::object());
        const OJ push = Tt.value("push", OJ::object());
        const double k = Tt.value("push_k", 1.0);
        const double pull = Dr->contains("doctrines") ? dr("doctrines").value("values_pull", 0.0) : 0.0;
        for (const auto& sid : aliveSt()) {
            Settlement& s = st.at(sid);
            for (const auto& [t, share] : traitShares(sid)) {
                if (!push.contains(t)) continue;
                OJ eff = OJ::object();
                for (const char* part : {"values", "traditions"})
                    if (push.at(t).contains(part))
                        for (const auto& [x, d] : push.at(t).at(part).items()) eff[part][x] = d.get<double>() * share * k;
                applyEffect(s, eff);
            }
            if (pull > 0.0 && F.count(s.faith))
                for (const auto& slot : docSlots)
                    if (const DocOpt* d = docOf(F.at(s.faith), slot))
                        for (const auto& [v, w] : d->values) s.vals[v] = clampd(getv(s.vals, v) + pull * s.piety * w, -1.0, 1.0);
        }
    }

    // a vice the faith and the customs abhor: the chief may cast out who bears it
    void vicesYear() {
        if (!docOn() || !Dr->contains("traits")) return;
        const OJ& Tt = dr("traits");
        const double at = Tt.value("shun_at", -0.6), base = Tt.value("shun_base", 0.0);
        if (base <= 0.0) return;
        for (const auto& sid : aliveSt()) {
            Settlement& s = st.at(sid);
            if (s.chief.empty() || !alive(s.chief) || s.faith.empty()) continue;
            const auto v = viewsOf(sid);
            const double z = zealOf(s.faith);
            for (const auto& q : adults(sid)) {
                if (q == s.chief || !alive(q) || pp(q).status == "exile") continue;
                std::string worst;
                double wv = at;
                for (const auto& t : pp(q).traits)
                    if (getv(v, t) <= wv) {
                        wv = getv(v, t);
                        worst = t;
                    }
                if (worst.empty() || pp(s.chief).has(worst)) continue;   // a chief does not cast out his own vice
                if (r("shun", q) >= base * z * s.piety * -wv * normMult(sid, "exile")) continue;
                emit("vice_condemned", OJ{{"a", P(s.chief)}, {"b", P(q)}, {"place", S(sid)}, {"trait", T("trait", worst)},
                                          {"faith", T("faith", s.faith)}},
                     sid, {{s.chief, "judge"}, {q, "condemned"}});
                exile(sid, s.chief, q);
                break;
            }
        }
    }

    // CK3 reformation: the doctrines a faith keeps drift to what its people are. Every year the
    // option of a slot that fits the values and the traits of its faithful best gathers pressure
    // over the kept one; at reform.at it replaces it (not sooner than min_years after the last)
    void reformYear() {
        if (!docOn() || !allow("reform") || !Dr->contains("doctrines")) return;
        const OJ& G = dr("doctrines");
        const OJ Rf = G.value("reform", OJ::object());
        if (Rf.empty()) return;
        const double tk = Rf.value("trait_k", 1.0), margin = Rf.value("margin", 0.2), atP = Rf.value("at", 1.0),
                     decay = Rf.value("decay", 0.5), chance = Rf.value("chance", 1.0);
        const int minYears = Rf.value("min_years", 20), minPop = Rf.value("min_people", 8);
        std::map<std::string, std::vector<std::string>> held;
        for (const auto& sid : aliveSt())
            if (!st.at(sid).faith.empty()) held[st.at(sid).faith].push_back(sid);
        for (auto& [fid, sids] : held) {
            if (!F.count(fid)) continue;
            FaithDef& f = F.at(fid);
            std::map<std::string, double> vals, shares;
            double n = 0.0;
            std::string big;
            std::size_t bigN = 0;
            for (const auto& sid : sids) {
                const double k = double(residents(sid).size());
                for (const auto& [v, w] : st.at(sid).vals) vals[v] += w * k;
                for (const auto& [t, x] : traitShares(sid)) shares[t] += x * k;
                n += k;
                if (residents(sid).size() > bigN || big.empty()) {
                    bigN = residents(sid).size();
                    big = sid;
                }
            }
            if (n < minPop) continue;
            for (auto& [v, w] : vals) w /= n;
            for (auto& [t, w] : shares) w /= n;
            for (const auto& slot : docSlots) {
                const std::string cur = f.doc.count(slot) ? f.doc.at(slot) : std::string();
                auto score = [&](const std::string& o) {
                    const DocOpt& d = Doc.at(slot + "." + o);
                    return fit(d.values, vals) + tk * dot(d.views, shares);
                };
                const double cs = cur.empty() ? -1e9 : score(cur);
                std::string best;
                double bv = -1e9;
                for (const auto& o : docOpts.at(slot))
                    if (o != cur && score(o) > bv) {
                        bv = score(o);
                        best = o;
                    }
                double& pr = reformP[fid][slot];
                if (best.empty() || bv < cs + margin) {
                    pr *= decay;
                    continue;
                }
                pr += bv - cs;
                if (pr < atP || y - std::max(reformedAt[fid], f.year) < minYears || r("reform", fid, slot) >= chance) continue;
                f.doc[slot] = best;
                pr = 0.0;
                reformedAt[fid] = y;
                for (const auto& [m, w] : Doc.at(slot + "." + best).rites) f.rites[m] = std::max(getv(f.rites, m), w);
                for (const auto& [m, w] : Doc.at(slot + "." + best).sins) f.sins[m] = std::max(getv(f.sins, m), w);
                if (!cur.empty()) {   // what the old doctrine forbade or asked goes with it
                    for (const auto& [m, w] : Doc.at(slot + "." + cur).sins)
                        if (!Doc.at(slot + "." + best).sins.count(m)) f.sins.erase(m);
                    for (const auto& [m, w] : Doc.at(slot + "." + cur).rites)
                        if (!Doc.at(slot + "." + best).rites.count(m)) f.rites.erase(m);
                }
                OJ ch{{"kind", "reform"}, {"slot", slot}, {"id", best}, {"y", y}};
                if (!cur.empty()) ch["from"] = cur;
                f.changes.push_back(ch);
                OJ args{{"place", S(big)}, {"faith", T("faith", fid)}, {"doctrine", T("doctrine", slot + "." + best)}};
                if (!cur.empty()) args["doctrine2"] = T("doctrine", slot + "." + cur);
                emit("faith_reformed", args, big);
                break;   // one slot a year
            }
        }
    }

    void setCulture(const std::string& sid, const std::string& cul) {
        Settlement& s = st.at(sid);
        s.cul = cul;
        s.culSince = y;
        for (const auto& q : residents(sid)) pp(q).cul = cul;
    }

    // a new culture out of the state of a settlement
    std::string deriveCulture(const std::string& sid) {
        Settlement& s = st.at(sid);
        const Culture& parent = C.at(s.cul);
        const double fixed = dn(dr("tradition"), "fixed");
        Culture nc = parent;
        const std::string root = parent.root.empty() ? parent.id : parent.root;
        nc.id = root + "~" + sid + "." + std::to_string(y);
        nc.derived = true;
        nc.born = y;
        nc.from = sid;
        nc.base = parent.id;
        nc.root = root;
        nc.nameSrc = parent.nameSrc.empty() ? parent.id : parent.nameSrc;
        nc.faith = s.faith;
        nc.values.clear();
        for (const auto& [v, w] : s.vals) nc.values[v] = pyRound(w, 2);
        nc.traditions.clear();
        for (const auto& t : s.est)
            if (getv(s.trad, t) >= fixed) nc.traditions.push_back(t);
        nc.orders = s.ord;   // LR-287: and the orders it lives by
        nc.proto = false;
        normsFromOrders(nc);
        valueWeights(nc);
        nc.cname = Name{nc.nameSrc, {"o" + std::to_string(shash(seed, nc.id, "o") % nc.nOnset),
                                     "p" + std::to_string(shash(seed, nc.id, "p") % nc.nPlace)}};
        const std::string id = nc.id;
        C[id] = std::move(nc);
        derivedCultures.push_back(id);
        return id;
    }

    // a sect of a faith: the faith with `count` mutations
    std::string deriveFaith(const std::string& base, const std::string& founder, const std::string& sid) {
        const OJ& Fa = dr("faith");
        FaithDef f = F.at(base);
        f.id = f.root + "~" + founder;
        f.base = base;
        f.kind = "sect";
        f.founder = founder;
        f.from = sid;
        f.year = y;
        f.parents = {base};
        f.changes = OJ::array();
        const OJ& M = Fa.at("mutations");
        const int count = Fa.at("count").get<int>();
        std::set<std::size_t> used;
        for (int i = 0, tries = 0; i < count && tries < 12; ++tries) {
            const std::size_t k = shash(seed, f.id, "mut", tries) % M.size();
            if (used.count(k)) continue;
            const OJ& m = M.at(k);
            const std::string kind = m.at("kind").get<std::string>();
            OJ ch = OJ{{"kind", kind}};
            auto pickNew = [&](const std::map<std::string, double>& have) -> std::string {
                std::vector<std::string> pool;
                for (const auto& x : m.at("pool"))
                    if (!have.count(x.get<std::string>())) pool.push_back(x.get<std::string>());
                return pool.empty() ? std::string() : pool[shash(seed, f.id, "pick", tries) % pool.size()];
            };
            auto pickOld = [&](const std::map<std::string, double>& have) -> std::string {
                if (have.empty()) return {};
                auto it = have.begin();
                std::advance(it, shash(seed, f.id, "drop", tries) % have.size());
                return it->first;
            };
            bool ok = true;
            if (kind == "add_rite" || kind == "add_sin") {
                auto& mm = kind == "add_rite" ? f.rites : f.sins;
                const std::string x = pickNew(mm);
                ok = !x.empty();
                if (ok) { mm[x] = dn(m, "w"); ch["id"] = x; }
            } else if (kind == "drop_rite" || kind == "drop_sin") {
                auto& mm = kind == "drop_rite" ? f.rites : f.sins;
                ok = mm.size() > 1;
                if (ok) { const std::string x = pickOld(mm); mm.erase(x); ch["id"] = x; }
            } else if (kind == "value") {
                ok = !valueIds.empty();
                if (ok) {
                    const std::string v = valueIds[shash(seed, f.id, "val", tries) % valueIds.size()];
                    const double d = (shash(seed, f.id, "sgn", tries) & 1u ? 1.0 : -1.0) * dn(m, "amount");
                    f.values[v] = pyRound(clampd(getv(f.values, v) + d, -1.0, 1.0), 3);
                    ch["id"] = v;
                    ch["amount"] = d;
                }
            } else if (kind == "doctrine") {   // LR-297: the prophet hears another doctrine of one slot
                ok = docOn() && !docSlots.empty();
                if (ok) {
                    const std::string slot = docSlots[shash(seed, f.id, "dslot", tries) % docSlots.size()];
                    const std::string cur = f.doc.count(slot) ? f.doc.at(slot) : std::string();
                    std::string best;
                    double bv = -1e9;
                    for (const auto& o : docOpts.at(slot)) {
                        if (o == cur) continue;
                        const DocOpt& d = Doc.at(slot + "." + o);
                        double v = unit(seed, f.id, "dopt", o);
                        for (const auto& t : pp(founder).traits) v += getv(d.views, t);
                        if (v > bv) {
                            bv = v;
                            best = o;
                        }
                    }
                    ok = !best.empty();
                    if (ok) {
                        f.doc[slot] = best;
                        for (const auto& [m, w] : Doc.at(slot + "." + best).rites) f.rites[m] = std::max(getv(f.rites, m), w);
                        for (const auto& [m, w] : Doc.at(slot + "." + best).sins) f.sins[m] = std::max(getv(f.sins, m), w);
                        ch["slot"] = slot;
                        ch["id"] = best;
                        if (!cur.empty()) ch["from"] = cur;
                    }
                }
            } else if (kind == "zeal" || kind == "tolerance") {
                double& x = kind == "zeal" ? f.zeal : f.tolerance;
                x = pyRound(clampd(x + dn(m, "amount"), 0.0, 1.0), 3);
                ch["amount"] = dn(m, "amount");
            } else {
                ok = false;
            }
            used.insert(k);
            if (!ok) continue;
            f.changes.push_back(ch);
            ++i;
        }
        const std::string id = f.id;
        F[id] = std::move(f);
        derivedFaiths.push_back(id);
        return id;
    }

    // a faith blended from two
    std::string synthFaith(const std::string& a, const std::string& b) {
        std::string id = "syn:" + std::min(a, b) + "+" + std::max(a, b);
        if (id.size() > 64) {   // LR-302: a blend of blends got ids of kilobytes; a long one goes by its hash
            char hex[17];
            std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(shash(id)));
            id = std::string("syn~") + hex;
        }
        if (F.count(id)) return id;
        const FaithDef &A = F.at(std::min(a, b)), &B = F.at(std::max(a, b));
        FaithDef f = A;
        f.id = id;
        f.root = id;
        f.base = A.id;
        f.kind = "syncretic";
        f.founder.clear();
        f.year = y;
        f.parents = {A.id, B.id};
        f.changes = OJ::array();
        for (const auto& [x, w] : B.rites) f.rites[x] = std::max(getv(f.rites, x), w);
        std::map<std::string, double> sins;
        for (const auto& [x, w] : A.sins)
            if (B.sins.count(x)) sins[x] = std::max(w, B.sins.at(x));
        f.sins = sins;
        std::set<std::string> vs;
        for (const auto& [v, w] : A.values) vs.insert(v);
        for (const auto& [v, w] : B.values) vs.insert(v);
        f.values.clear();
        for (const auto& v : vs) f.values[v] = pyRound((getv(A.values, v) + getv(B.values, v)) / 2, 3);
        f.zeal = std::min(A.zeal, B.zeal);
        f.tolerance = std::max(A.tolerance, B.tolerance);
        for (const auto& slot : docSlots)   // LR-297: a doctrine the two differ on goes to one of them
            if (B.doc.count(slot) && (!A.doc.count(slot) || (A.doc.at(slot) != B.doc.at(slot) && unit(seed, id, "sdoc", slot) < 0.5)))
                f.doc[slot] = B.doc.at(slot);
        F[id] = std::move(f);
        derivedFaiths.push_back(id);
        return id;
    }

    void setFaith(const std::string& sid, const std::string& f) {
        Settlement& s = st.at(sid);
        s.faith = f;
        s.faithSince = y;
    }

    // a village keeps at most max_customs customs: a new one pushes out the weakest, if it is stronger
    bool makeRoom(const std::string& sid, double strength) {
        Settlement& s = st.at(sid);
        const int mxc = dr("tradition").value("max_customs", 0);
        if (mxc <= 0 || int(s.est.size()) < mxc) return true;
        std::string weak;
        double wv = 1e9;
        for (const auto& t : s.est)
            if (getv(s.trad, t) < wv) {
                wv = getv(s.trad, t);
                weak = t;
            }
        if (weak.empty() || strength <= wv) return false;
        s.est.erase(weak);
        emit("tradition_lost", OJ{{"place", S(sid)}, {"trad", T("trad", weak)}}, sid);
        return true;
    }

    void cultureYear() {
        const OJ &Td = dr("tradition"), &V = dr("values"), &E = dr("events"), &Ct = dr("contact"), &Cu = dr("culture"),
                 &Fa = dr("faith");
        const double fixed = dn(Td, "fixed"), forming = dn(Td, "forming"), lost = dn(Td, "lost"), start = dn(Td, "start"),
                     mx = dn(Td, "max");
        // (a) what happened this year
        std::set<std::string> crisisTypes;
        for (const auto& c : Fa.at("crisis")) crisisTypes.insert(c.get<std::string>());
        std::map<std::string, int> crisis;
        auto liveSid = [&](const std::string& sid) { return st.count(sid) && st.at(sid).status == "alive"; };
        for (std::size_t i = yearFirstEvent, n = events.size(); i < n; ++i) {
            const Event& ev = events[i];
            const std::string place = ev.place ? *ev.place : std::string();
            if (E.contains(ev.type)) {
                const OJ& ef = E.at(ev.type);
                if (ef.contains("at") && liveSid(place)) applyEffect(st.at(place), ef.at("at"));
                if (ef.contains("args"))
                    for (const auto& [slot, eff] : ef.at("args").items()) {
                        if (!ev.args.contains(slot) || !ev.args.at(slot).is_object()) continue;
                        const OJ& ref = ev.args.at(slot);
                        if (!ref.contains("s") || !ref.at("s").is_string()) continue;
                        const std::string sid = ref.at("s").get<std::string>();
                        if (liveSid(sid)) applyEffect(st.at(sid), eff);
                    }
            }
            if (crisisTypes.count(ev.type) && liveSid(place)) ++crisis[place];
        }
        traitsPushYear();   // LR-297
        const auto al = aliveSt();
        // (b) contact: customs and values pass between neighbours
        const double range = dn(Ct, "range_m");
        std::map<std::string, std::map<std::string, double>> vals0, trad0;
        std::map<std::string, std::set<std::string>> est0;
        std::map<std::string, std::string> faith0;
        for (const auto& s : al) {
            vals0[s] = st.at(s).vals;
            trad0[s] = st.at(s).trad;
            est0[s] = st.at(s).est;
            faith0[s] = st.at(s).faith;
        }
        std::vector<std::tuple<std::string, std::string, double>> near;   // a < b, weight
        for (std::size_t i = 0; i < al.size(); ++i)
            for (std::size_t j = i + 1; j < al.size(); ++j) {
                const double d = distM(al[i], al[j]);
                if (d >= range) continue;
                near.emplace_back(al[i], al[j], 1.0 - d / range);
                ++contactYears[key2(al[i], al[j])];
            }
        for (const auto& [a, b, w] : near)
            for (int side = 0; side < 2; ++side) {
                const std::string& x = side ? b : a;
                const std::string& o = side ? a : b;
                Settlement& X = st.at(x);
                const double cons = std::max(0.0, getv(vals0[x], "tradition")) * dn(Ct, "conservatism");
                for (const auto& t : est0[o]) {
                    if (getv(trad0[o], t) < fixed || X.est.count(t) || getv(X.trad, t) >= forming) continue;
                    if (r("adopt", x, o, t) >= dn(Ct, "diffuse") * w * (1.0 - cons)) continue;
                    if (!makeRoom(x, getv(trad0[o], t) * w)) continue;
                    X.trad[t] = std::max(getv(X.trad, t), dn(Ct, "adopt_start"));
                    X.est.insert(t);
                    emit("tradition_adopted", OJ{{"place", S(x)}, {"place2", S(o)}, {"trad", T("trad", t)}}, x);
                }
                for (const auto& v : valueIds)
                    X.vals[v] = clampd(getv(X.vals, v) + dn(Ct, "blend") * w * (getv(vals0[o], v) - getv(vals0[x], v)), -1.0, 1.0);
            }
        // (c) customs settle: those kept tend to their strength, the rest fade; values tend to the culture
        const double fit = Td.value("fit", 0.0);
        for (const auto& sid : al) {
            Settlement& s = st.at(sid);
            const Culture& cu = C.at(s.cul);
            std::vector<std::string> keys;
            for (const auto& [t, v] : s.trad) keys.push_back(t);
            for (const auto& t : keys) {
                double& v = s.trad[t];
                const bool kept = s.est.count(t) > 0;
                double target = 0.0;
                if (kept) {
                    double f = 0.0;
                    auto tv = tradValues.find(t);
                    if (tv != tradValues.end())
                        for (const auto& [val, k] : tv->second) f += k * getv(s.vals, val);
                    target = clampd(start * (1.0 + fit * f), 0.0, mx);
                }
                v += dn(Td, "relax") * (target - v);
                if (!kept && v >= fixed) {
                    if (!makeRoom(sid, v)) continue;
                    s.est.insert(t);
                    emit("tradition_formed", OJ{{"place", S(sid)}, {"trad", T("trad", t)}}, sid);
                } else if (kept && v < forming) {
                    s.est.erase(t);
                    emit("tradition_lost", OJ{{"place", S(sid)}, {"trad", T("trad", t)}}, sid);
                }
            }
            for (auto it = s.trad.begin(); it != s.trad.end();)
                if (!s.est.count(it->first) && it->second < lost) it = s.trad.erase(it);
                else ++it;
            for (const auto& v : valueIds) s.vals[v] = getv(s.vals, v) + dn(V, "relax") * (getv(cu.values, v) - getv(s.vals, v));
        }
        ordersYear(near);   // LR-287
        // (d) a culture splits off, or a small village takes the culture of a big neighbour
        for (const auto& sid : al) {
            if (st.at(sid).status != "alive" || y - st.at(sid).culSince < Cu.at("min_years").get<int>()) continue;
            const std::string old = st.at(sid).cul;
            const double own = cultureDist(st.at(sid), C.at(old));
            bool sibling = false;
            for (const auto& o : aliveSt())
                if (o != sid && st.at(o).cul == old) sibling = true;
            const double splitK = polOn && !st.at(sid).polity.empty() ? Po->value("culture_split_mult", 1.0) : 1.0;   // LR-302
            if (allow("split") && own >= dn(Cu, "split") && sibling && r("csplit", sid) < dn(Cu, "split_chance") * splitK) {
                const std::string nc = deriveCulture(sid);
                setCulture(sid, nc);
                emit("culture_born", OJ{{"place", S(sid)}, {"culture", T("culture", nc)}, {"culture2", T("culture", old)}}, sid);
                continue;
            }
            const std::size_t mine = residents(sid).size();
            std::string best;
            double bestD = 1e9;
            for (const auto& [a, b, w] : near) {
                if (a != sid && b != sid) continue;
                const std::string& o = a == sid ? b : a;
                if (st.at(o).cul == old || residents(o).size() < mine * std::size_t(Cu.value("size_ratio", 2))) continue;
                const double d = cultureDist(st.at(sid), C.at(st.at(o).cul));
                if (d <= own - dn(Cu, "assimilate") && d < bestD) {
                    bestD = d;
                    best = o;
                }
            }
            if (!best.empty() && allow("assimilate") && r("cassim", sid) < dn(Cu, "assimilate_chance")) {
                const std::string nc = st.at(best).cul;
                setCulture(sid, nc);
                emit("culture_assimilated", OJ{{"place", S(sid)}, {"place2", S(best)}, {"culture", T("culture", nc)},
                                               {"culture2", T("culture", old)}}, sid);
            }
        }
        faithYear(crisis, near, faith0);
        reformYear();   // LR-297
        vicesYear();
    }

    // LR-287: the orders of a settlement drift. Every option of a slot has a strength: the kept
    // one tends to start x (1 + fit x how it suits the values), the others to pull x that (only a
    // good fit pulls); events push (drift.events.*.orders), neighbours lend theirs (diffuse x w).
    // An option that grew to switch_at and beats the kept one by margin takes its place (not
    // sooner than min_years after the last change).
    void ordersYear(const std::vector<std::tuple<std::string, std::string, double>>& near) {
        if (!Dr->contains("orders") || !allow("orders") || Ord.empty()) return;
        const OJ& O = dr("orders");
        const double start = dn(O, "start"), relax = dn(O, "relax"), fit = dn(O, "fit"), pull = dn(O, "pull"),
                     sw = dn(O, "switch_at"), margin = dn(O, "margin"), diffuse = dn(O, "diffuse");
        const int minYears = O.value("min_years", 10);
        std::map<std::string, std::map<std::string, std::string>> ord0;
        for (const auto& sid : aliveSt()) ord0[sid] = st.at(sid).ord;
        for (const auto& [a, b, w] : near)
            for (int side = 0; side < 2; ++side) {
                const std::string& x = side ? b : a;
                const std::string& o = side ? a : b;
                Settlement& X = st.at(x);
                for (const auto& [slot, opt] : ord0[o]) {
                    auto it = X.ord.find(slot);
                    if (it != X.ord.end() && it->second == opt) continue;
                    const std::string k = slot + "." + opt;
                    X.ordS[k] = clampd(getv(X.ordS, k) + diffuse * w, 0.0, 1.0);
                }
            }
        // a village that grew needs more than its elders: the size pushes (orders.pop: option -> [from, push])
        const OJ popPush = O.value("pop", OJ::object());
        for (const auto& sid : aliveSt()) {
            Settlement& s = st.at(sid);
            const double n = double(residents(sid).size());
            for (const auto& [o, fp] : popPush.items())
                if (Ord.count(o) && n >= fp.at(0).get<double>()) s.ordS[o] = clampd(getv(s.ordS, o) + fp.at(1).get<double>(), 0.0, 1.0);
        }
        for (const auto& sid : aliveSt()) {
            Settlement& s = st.at(sid);
            for (const auto& slot : ordSlots) {
                const std::string cur = s.ord.count(slot) ? s.ord.at(slot) : std::string();
                std::string best;
                double bestV = -1.0;
                for (const auto& opt : slotOpts.at(slot)) {
                    const std::string k = slot + "." + opt;
                    double f = 0.0;
                    for (const auto& [v, kk] : Ord.at(k).values) f += kk * getv(s.vals, v);
                    const bool kept = opt == cur;
                    const double target = kept ? clampd(start * (1.0 + fit * f), 0.0, 1.0) : clampd(pull * f, 0.0, 1.0);
                    double v = getv(s.ordS, k);
                    v += relax * (target - v);
                    if (!kept && v < 0.005) {
                        s.ordS.erase(k);
                        continue;
                    }
                    s.ordS[k] = v;
                    if (!kept && (v > bestV || (v == bestV && opt < best))) {
                        bestV = v;
                        best = opt;
                    }
                }
                if (best.empty() || y - s.ordSince < minYears || bestV < sw) continue;
                const double curV = cur.empty() ? 0.0 : getv(s.ordS, slot + "." + cur);
                if (bestV < curV + margin) continue;
                s.ord[slot] = best;
                s.ordSince = y;
                OJ args{{"place", S(sid)}, {"slot", T("order_slot", slot)}, {"order", T("order", slot + "." + best)}};
                if (!cur.empty()) args["order2"] = T("order", slot + "." + cur);
                emit("order_changed", args, sid, {}, cur.empty() ? "hist.ev.order_formed" : std::string());
            }
        }
    }

    // LR-287: a faith born of a people that had none (no historic orders): when piety has grown
    // (crises raise it), a seer or the chief gives it shape out of components: the Power and liks
    // of the belt (the template faith that best fits the values), rites and sins that fit the
    // settlement's values (genesis pools), its strongest values, zeal from piety, tolerance from
    // hospitality. Neighbours then take it, split it, blend it like any faith.
    void faithBirth(const std::map<std::string, int>& crisis) {
        if (!allow("faith_birth") || !Dr->contains("genesis")) return;
        const OJ& G = dr("genesis");
        const OJ& Fa = dr("faith");
        std::set<std::string> ptraits;
        for (const auto& t : Fa.at("prophet_traits")) ptraits.insert(t.get<std::string>());
        for (const auto& sid : aliveSt()) {
            Settlement& s = st.at(sid);
            if (!s.faith.empty()) continue;
            auto ci = crisis.find(sid);
            const int nc = ci == crisis.end() ? 0 : ci->second;
            s.piety = clampd(s.piety + dn(G, "crisis_piety") * nc, 0.0, 1.0);
            if (s.piety < dn(G, "piety") || r("fborn", sid) >= dn(G, "chance") * (1 + nc)) continue;
            std::string founder;
            for (const auto& q : adults(sid)) {
                if (!alive(q) || pp(q).status == "exile") continue;
                bool seer = false;
                for (const auto& t : pp(q).traits) seer = seer || ptraits.count(t) > 0;
                if (seer) {
                    founder = q;
                    break;
                }
            }
            if (founder.empty()) founder = s.chief;
            const Culture& cu = C.at(s.cul);
            auto fitOf = [&](const OJ& m) {
                double f = 0.0;
                for (const auto& [v, k] : m.items()) f += k.get<double>() * getv(s.vals, v);
                return f;
            };
            FaithDef f;
            f.id = "faith~" + sid + "." + std::to_string(y);
            f.root = f.id;
            f.kind = "born";
            f.founder = founder;
            f.from = sid;
            f.year = y;
            // the kind of worship that fits the values best
            std::string kind;
            double kv = -1e9;
            for (const auto& [k, m] : G.at("kinds").items()) {
                const double v = fitOf(m) + G.value("kind_noise", 0.0) * unit(seed, y, sid, "fkind", k);
                if (v > kv) {
                    kv = v;
                    kind = k;
                }
            }
            // the Power and its liks: the faith of the setting whose liks know the belt and whose values fit best
            std::string tmpl;
            double tv = -1e9;
            for (const auto& [fid, fd] : F) {
                if (fd.kind != "game" || !fd.liks.is_object()) continue;
                if (!fd.liks.contains(cu.belt) && !fd.liks.contains("*")) continue;
                double v = fd.liks.contains(cu.belt) ? 0.5 : 0.0;
                for (const auto& [val, w] : fd.values) v += w * getv(s.vals, val);
                v += G.value("power_noise", 0.0) * unit(seed, y, sid, "ftmpl", fid);
                if (v > tv) {
                    tv = v;
                    tmpl = fid;
                }
            }
            if (!tmpl.empty()) {
                f.power = F.at(tmpl).power;
                OJ lk = OJ::object();
                const OJ& L = F.at(tmpl).liks;
                if (L.contains(cu.belt)) lk[cu.belt] = L.at(cu.belt);
                else lk["*"] = L.at("*");
                f.liks = lk;
            }
            auto pickTop = [&](const OJ& pool, int n, const char* tag) {
                std::vector<std::pair<double, std::string>> sc;
                for (const auto& [id, m] : pool.items()) sc.push_back({-(fitOf(m) + 0.3 * unit(seed, y, sid, tag, id)), id});
                std::sort(sc.begin(), sc.end());
                std::vector<std::string> out;
                for (int i = 0; i < n && i < int(sc.size()); ++i) out.push_back(sc[i].second);
                return out;
            };
            for (const auto& x : pickTop(G.at("rites"), G.value("rites_n", 4), "frite")) f.rites[x] = dn(G, "rite_w");
            for (const auto& x : pickTop(G.at("sins"), G.value("sins_n", 3), "fsin")) f.sins[x] = dn(G, "sin_w");
            std::vector<std::pair<double, std::string>> vs;
            for (const auto& [v, w] : s.vals) vs.push_back({-std::fabs(w), v});
            std::sort(vs.begin(), vs.end());
            for (int i = 0; i < G.value("values_n", 3) && i < int(vs.size()); ++i)
                f.values[vs[i].second] = pyRound(clampd(getv(s.vals, vs[i].second) + dn(G, "values_lift"), -1.0, 1.0), 2);
            f.zeal = pyRound(clampd(dn(G, "zeal_base") + dn(G, "zeal_piety") * s.piety, 0.0, 1.0), 3);
            f.tolerance = pyRound(clampd(dn(G, "tolerance_base") + dn(G, "tolerance_k") * (getv(s.vals, "hospitality") -
                                                                                              0.5 * getv(s.vals, "tradition")), 0.0, 1.0), 3);
            f.changes = OJ::array({OJ{{"kind", "born"}, {"id", kind}}});
            f.named = true;
            const std::string src = cu.nameSrc.empty() ? cu.id : cu.nameSrc;
            f.cname = Name{src, {"o" + std::to_string(shash(seed, f.id, "o") % std::max<std::size_t>(1, cu.nOnset)),
                                 "p" + std::to_string(shash(seed, f.id, "p") % std::max<std::size_t>(1, cu.nPlace))}};
            f.worship = kind;
            if (docOn() && Dr->contains("doctrines")) bornDoc(f, sid, founder);   // LR-297
            const std::string id = f.id;
            F[id] = std::move(f);
            derivedFaiths.push_back(id);
            setFaith(sid, id);
            s.piety = clampd(s.piety + dn(G, "take_piety"), 0.0, 1.0);
            if (C.at(s.cul).faith.empty()) C.at(s.cul).faith = id;
            OJ args{{"place", S(sid)}, {"faith", T("faith", id)}};
            if (!founder.empty()) args["a"] = P(founder);
            emit("faith_born", args, sid, founder.empty() ? std::vector<std::pair<std::string, std::string>>{}
                                                          : std::vector<std::pair<std::string, std::string>>{{founder, "prophet"}});
        }
    }

    void faithYear(const std::map<std::string, int>& crisis,
                   const std::vector<std::tuple<std::string, std::string, double>>& near,
                   const std::map<std::string, std::string>& faith0) {
        const OJ& Fa = dr("faith");
        // piety tends to what the faith asks
        for (const auto& sid : aliveSt()) {
            Settlement& s = st.at(sid);
            const double target = dn(Fa, "piety_start") + zealOf(s.faith) * dn(Fa, "piety_zeal");
            s.piety = clampd(s.piety + dn(Fa, "relax") * (target - s.piety), 0.0, 1.0);
        }
        faithBirth(crisis);   // LR-287
        // heresy: a prophet rises in a year of crisis
        std::set<std::string> ptraits;
        for (const auto& t : Fa.at("prophet_traits")) ptraits.insert(t.get<std::string>());
        for (const auto& [sid, n] : crisis) {
            if (!allow("heresy") || st.at(sid).status != "alive" || st.at(sid).faith.empty()) continue;
            Settlement& s = st.at(sid);
            if (r("heresy", sid) >= dn(Fa, "heresy_base") * n * (dn(Fa, "heresy_k") - s.piety)) continue;
            std::vector<std::string> cands;
            for (const auto& q : adults(sid)) {
                if (q == s.chief || !alive(q) || pp(q).status == "exile" || prophets.count(q)) continue;
                for (const auto& t : pp(q).traits)
                    if (ptraits.count(t)) {
                        cands.push_back(q);
                        break;
                    }
            }
            if (cands.empty()) continue;
            const std::string pid = cands[shash(seed, y, sid, "prophet") % cands.size()];
            const std::string old = s.faith;
            const std::string sect = deriveFaith(old, pid, sid);
            const bool take = respect(pid, sid) >= dn(Fa, "take_respect") || r("take", sid) < dn(Fa, "take_chance");
            const OJ args{{"a", P(pid)}, {"place", S(sid)}, {"faith", T("faith", sect)}, {"faith2", T("faith", old)}};
            if (take) {
                emit("heresy", args, sid, {{pid, "prophet"}}, "hist.ev.heresy_taken");
                setFaith(sid, sect);
                s.piety = clampd(s.piety + dn(Fa, "take_piety"), 0.0, 1.0);
                continue;
            }
            emit("heresy", args, sid, {{pid, "prophet"}});
            prophets[pid] = sect;
            if (tolOf(old) < dn(Fa, "exile_below") && !s.chief.empty() && s.chief != pid) exile(sid, s.chief, pid);
        }
        // prophets preach where they live
        for (auto it = prophets.begin(); it != prophets.end();) {
            const std::string pid = it->first, sect = it->second;
            if (!alive(pid) || !st.count(pp(pid).settle)) {
                it = prophets.erase(it);
                continue;
            }
            const std::string sid = pp(pid).settle;
            Settlement& s = st.at(sid);
            if (s.status == "alive" && s.faith != sect && r("preach", pid) < dn(Fa, "preach_chance") * (1.0 - s.piety)) {
                const std::string old = s.faith;
                setFaith(sid, sect);
                emit("heresy_preached", OJ{{"a", P(pid)}, {"place", S(sid)}, {"faith", T("faith", sect)}, {"faith2", T("faith", old)}},
                     sid, {{pid, "prophet"}});
                it = prophets.erase(it);
                continue;
            }
            ++it;
        }
        // neighbours: conversion, syncretism, enmity of faiths
        std::set<std::string> changed;
        for (const auto& [a, b, w] : near) {
            if (st.at(a).status != "alive" || st.at(b).status != "alive") continue;
            const std::string fa = faith0.at(a), fb = faith0.at(b);
            if (allow("convert") && fa.empty() != fb.empty() && !changed.count(a) && !changed.count(b)) {
                // LR-287: a people without a faith takes the faith of a neighbour
                const std::string& x = fa.empty() ? a : b;
                const std::string& o = fa.empty() ? b : a;
                const Settlement& O = st.at(o);
                if (st.at(x).faith.empty() && O.faith == faith0.at(o) &&
                    r("convert0", x, o) < dn(Fa, "convert_base") * w * (0.5 + zealOf(O.faith)) * O.piety) {
                    setFaith(x, O.faith);
                    changed.insert(x);
                    emit("faith_converted", OJ{{"place", S(x)}, {"place2", S(o)}, {"faith", T("faith", O.faith)}}, x, {}, "hist.ev.faith_adopted");
                }
                continue;
            }
            if (fa.empty() || fb.empty() || fa == fb) continue;
            for (int side = 0; side < 2 && allow("convert") && !changed.count(a) && !changed.count(b); ++side) {
                const std::string& x = side ? b : a;
                const std::string& o = side ? a : b;
                const Settlement &X = st.at(x), &O = st.at(o);
                if (X.faith != faith0.at(x) || O.faith != faith0.at(o)) continue;
                double p = dn(Fa, "convert_base") * w * zealOf(O.faith) * O.piety * (1.0 - X.piety) * (1.0 - zealOf(X.faith));
                if (polOn && X.polity != O.polity) p *= Po->value("convert_foreign_mult", 1.0);   // LR-302: a state keeps its faith
                if (r("convert", x, o) >= p) continue;
                const std::string old = X.faith;
                setFaith(x, O.faith);
                changed.insert(x);
                emit("faith_converted", OJ{{"place", S(x)}, {"place2", S(o)}, {"faith", T("faith", O.faith)}, {"faith2", T("faith", old)}}, x);
            }
            if (changed.count(a) || changed.count(b)) continue;
            const double tolMin = dn(Fa, "syncretism_tolerance");
            if (allow("syncretism") && tolOf(fa) >= tolMin && tolOf(fb) >= tolMin && contactYears[key2(a, b)] >= Fa.at("syncretism_years").get<int>() &&
                r("syncr", a, b) < dn(Fa, "syncretism_chance")) {
                const std::string sf = synthFaith(fa, fb);
                const std::string& small = residents(a).size() <= residents(b).size() ? a : b;
                const std::string& big = small == a ? b : a;
                const std::string old = st.at(small).faith;
                setFaith(small, sf);
                changed.insert(small);
                emit("syncretism", OJ{{"place", S(small)}, {"place2", S(big)}, {"faith", T("faith", sf)}, {"faith2", T("faith", old)}}, small);
            }
        }
        for (const auto& [a, b, w] : near) {
            const std::string fa = st.at(a).faith, fb = st.at(b).faith;
            if (fa.empty() || fb.empty() || fa == fb) continue;
            double e = dn(Fa, "enmity") * std::max(zealOf(fa), zealOf(fb));
            if (rootOf(fa) == rootOf(fb)) e *= dn(Fa, "schism_mult");
            auto it = srel.find(key2(a, b));
            if (it == srel.end() || it->second < e) srel[key2(a, b)] = std::min(1.0, e);
        }
    }

    void run() {
        begin();
        for (int yy = 1; yy <= years; ++yy) {
            y = yy;
            yearStat.clear();
            yearFirstEvent = events.size();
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
            if (polOn) polityYear();
            if (fateOn) fateYear();
            if (drift) cultureYear();
            decay();
            stats.push_back(collect());
        }
    }

    // ---------------------------------------------------------------- LR-299: states
    // A state is a set of settlements under the chief of its capital. They grow by peaceful
    // joining (kin by culture or faith) and by conquest, fight wars over the border, lose
    // members to revolts and to splits after a ruler dies, and pull members to the state faith.
    // Every number is in rules.polities; off for the reference world.
    double pn(const char* k) const { return Po->at(k).get<double>(); }
    bool live(const std::string& sid) const { return st.count(sid) && st.at(sid).status == "alive"; }
    double rulerK(const std::string& pid) const {
        if (pid.empty() || !people.count(pid)) return 1.0;
        double k = 1.0;
        const OJ& T = Po->at("ruler_traits");
        for (const auto& t : people.at(pid).traits)
            if (T.contains(t)) k *= T.at(t).get<double>();
        return k;
    }
    std::vector<std::string> realmOf(const std::string& sid) const {
        const std::string& p = st.at(sid).polity;
        if (p.empty() || !pol.count(p)) return {sid};
        return pol.at(p).members;
    }
    int powerOf(const std::vector<std::string>& ms) const {
        int n = 0;
        for (const auto& m : ms)
            if (live(m)) n += int(adults(m).size());
        return n;
    }
    double gapM(const std::vector<std::string>& A, const std::vector<std::string>& B) const {
        double best = 1e18;
        for (const auto& a : A)
            for (const auto& b : B)
                if (live(a) && live(b)) best = std::min(best, distM(a, b));
        return best;
    }
    bool kinSt(const std::string& a, const std::string& b) const {
        const Settlement &A = st.at(a), &B = st.at(b);
        return cultureRoot(A.cul) == cultureRoot(B.cul) || (!A.faith.empty() && rootOf(A.faith) == rootOf(B.faith));
    }
    std::string polTitle(const Polity& Q) const {
        std::string t;
        for (const auto& row : Po->at("titles"))
            if (int(Q.members.size()) >= row.at(0).get<int>()) t = row.at(1).get<std::string>();
        return t;
    }
    void polJoin(const std::string& pid, const std::string& sid, bool conquered = false) {
        Polity& Q = pol.at(pid);
        if (!contains(Q.members, sid)) Q.members.push_back(sid);
        st.at(sid).polity = pid;
        st.at(sid).polSince = y;
        st.at(sid).polConquered = conquered;
        Q.peak = std::max(Q.peak, int(Q.members.size()));
    }
    void polLeave(const std::string& sid) {
        std::string& p = st.at(sid).polity;
        if (!p.empty() && pol.count(p)) eraseOne(pol.at(p).members, sid);
        p.clear();
    }
    std::string polNew(const std::string& cap) {
        const std::string id = fmtId("pol", int(pol.size()) + 1, 3);
        Polity Q;
        Q.id = id;
        Q.capital = cap;
        Q.ruler = st.at(cap).chief;
        Q.founded = y;
        pol[id] = Q;
        polLeave(cap);
        polJoin(id, cap);
        return id;
    }
    void polEnd(const std::string& pid) {
        Polity& Q = pol.at(pid);
        for (const auto& m : Q.members)
            if (st.count(m)) st.at(m).polity.clear();
        Q.members.clear();
        Q.ended = y;
        for (auto it = wars.begin(); it != wars.end();)
            if (it->first.first == pid || it->first.second == pid) it = wars.erase(it);
            else ++it;
    }
    // a few deaths among the adults of `sid` (not its chief)
    int battleDeaths(const std::string& sid, const std::string& tag, int max, int min = 0) {
        if (!live(sid)) return 0;
        const auto ad = adults(sid);
        if (ad.empty()) return 0;
        const int k = min + int(r("bd", sid, tag) * (max - min + 1));
        int n = 0;
        for (int i = 0; i < k; ++i) {
            const std::string& v = ad[shash(seed, y, sid, tag, i) % ad.size()];
            if (alive(v) && v != st.at(sid).chief) {
                kill(v, "war");
                ++n;
            }
        }
        return n;
    }
    // the member of `from` nearest to the realm `to` (never its capital)
    std::string borderOf(const std::string& from, const std::string& to) const {
        std::string best;
        double bd = 1e18;
        for (const auto& m : pol.at(from).members) {
            if (m == pol.at(from).capital || !live(m)) continue;
            const double d = gapM({m}, pol.at(to).members);
            if (d < bd) bd = d, best = m;
        }
        return best;
    }

    void polityYear() {
        // 1) the dead and the abandoned leave; a lost capital moves or the state falls
        for (auto& [pid, Q] : pol) {
            if (Q.ended) continue;
            std::vector<std::string> keep;
            for (const auto& m : Q.members)
                if (live(m)) keep.push_back(m);
                else if (st.count(m)) st.at(m).polity.clear();
            Q.members = keep;
            if (!live(Q.capital) || !contains(Q.members, Q.capital)) {
                std::string nc;
                int best = -1;
                for (const auto& m : Q.members)
                    if (int(residents(m).size()) > best) best = int(residents(m).size()), nc = m;
                if (nc.empty()) {
                    emit("polity_fell", OJ{{"place", S(Q.capital)}}, Q.capital);
                    polEnd(pid);
                    continue;
                }
                Q.capital = nc;
                eraseOne(Q.members, nc);
                Q.members.insert(Q.members.begin(), nc);
            }
            if (Q.members.size() < 2) {
                emit("polity_fell", OJ{{"place", S(Q.capital)}}, Q.capital);
                polEnd(pid);
            }
        }
        // 2) a new ruler: the far members may break away
        for (auto& [pid, Q] : pol) {
            if (Q.ended) continue;
            const std::string ruler = st.at(Q.capital).chief;
            if (ruler == Q.ruler || ruler.empty()) continue;
            Q.ruler = ruler;
            if (int(Q.members.size()) < Po->at("split_min").get<int>() || r("psplit", pid, ruler) >= pn("split_on_succession")) continue;
            std::vector<std::pair<double, std::string>> far;
            for (const auto& m : Q.members)
                if (m != Q.capital) far.push_back({-distM(m, Q.capital), m});
            std::sort(far.begin(), far.end());
            far.resize(far.size() / 2);
            if (far.size() < 2) continue;
            std::string nc;
            int best = -1;
            for (const auto& [d, m] : far)
                if (int(residents(m).size()) > best) best = int(residents(m).size()), nc = m;
            const std::string old = Q.capital;
            const std::string nid = polNew(nc);
            for (const auto& [d, m] : far)
                if (m != nc) {
                    polLeave(m);
                    polJoin(nid, m);
                }
            emit("polity_split", OJ{{"a", P(st.at(nc).chief)}, {"place", S(nc)}, {"place2", S(old)}}, nc, {{st.at(nc).chief, "ruler"}});
            break;   // pol changed
        }
        // 3) growth: join the kin, conquer the weak
        const double reach = pn("reach_m");
        std::set<std::string> moved;
        for (const auto& a : aliveSt()) {
            const Settlement& A = st.at(a);
            if (A.chief.empty() || moved.count(a)) continue;
            if (!A.polity.empty() && pol.at(A.polity).capital != a) continue;   // only capitals and the free act
            const auto realm = realmOf(a);
            const int pa = powerOf(realm);
            const double amb = rulerK(A.chief);
            for (const auto& b : aliveSt()) {
                if (b == a || moved.count(b) || !st.at(b).polity.empty() || st.at(b).chief.empty()) continue;
                if (gapM(realm, {b}) > reach) continue;
                const int pb = std::max(1, int(adults(b).size()));
                const double ratio = double(pa) / pb;
                const bool kin = kinSt(a, b);
                auto si = srel.find(key2(a, b));
                const double enm = si == srel.end() ? 0.0 : si->second;
                std::string how;
                if (kin && ratio >= pn("join_ratio") && r("pjoin", a, b) < pn("join_base") * amb * (1.0 - enm))
                    how = "polity_joined";
                else if (ratio >= pn("conquer_ratio") &&
                         r("pconq", a, b) < pn("conquer_base") * amb * normMult(a, "raid") * (kin ? 1.0 : pn("conquer_other")) * (1.0 + enm))
                    how = "polity_conquered";
                if (how.empty()) continue;
                std::string pid = st.at(a).polity;
                const bool fresh = pid.empty();
                if (fresh) pid = polNew(a);
                polJoin(pid, b, how == "polity_conquered");
                moved.insert(a);
                moved.insert(b);
                const std::string lead = st.at(a).chief;
                if (fresh) emit("polity_founded", OJ{{"a", P(lead)}, {"place", S(a)}}, a, {{lead, "ruler"}});
                if (how == "polity_conquered") {
                    const int n = battleDeaths(b, "conq", Po->at("battle_deaths_max").get<int>());
                    for (const auto& q : adults(b)) radd(q, lead, Rel::ENM, 0.3);
                    emit(how, OJ{{"a", P(lead)}, {"place", S(a)}, {"place2", S(b)}, {"n", n}}, b, {{lead, "conqueror"}, {st.at(b).chief, "vassal"}});
                } else {
                    for (const auto& q : adults(b)) radd(q, lead, Rel::TRUST, 0.1);
                    emit(how, OJ{{"a", P(st.at(b).chief)}, {"b", P(lead)}, {"place", S(b)}, {"place2", S(a)}}, b, {{st.at(b).chief, "vassal"}, {lead, "ruler"}});
                }
                break;
            }
        }
        // 4) wars between bordering states
        std::vector<std::string> live_;
        for (const auto& [pid, Q] : pol)
            if (!Q.ended) live_.push_back(pid);
        for (std::size_t i = 0; i < live_.size(); ++i)
            for (std::size_t j = i + 1; j < live_.size(); ++j) {
                const std::string &pa = live_[i], &pb = live_[j];
                if (pol.at(pa).ended || pol.at(pb).ended) continue;
                const Key2 k = key2(pa, pb);
                const std::string ca = pol.at(pa).capital, cb = pol.at(pb).capital;
                if (!wars.count(k)) {
                    if (gapM(pol.at(pa).members, pol.at(pb).members) > reach) continue;
                    const double amb = std::max(rulerK(st.at(ca).chief) * normMult(ca, "raid"), rulerK(st.at(cb).chief) * normMult(cb, "raid"));
                    if (r("pwar", pa, pb) >= pn("war_base") * amb * (kinSt(ca, cb) ? pn("war_kin") : 1.0)) continue;
                    wars[k] = y;
                    emit("war_declared", OJ{{"a", P(st.at(ca).chief)}, {"b", P(st.at(cb).chief)}, {"place", S(ca)}, {"place2", S(cb)}}, ca,
                         {{st.at(ca).chief, "ruler"}, {st.at(cb).chief, "enemy"}});
                    continue;
                }
                // a year of war: a battle on the border, the loser may cede a settlement
                const int wa = powerOf(pol.at(pa).members), wb = powerOf(pol.at(pb).members);
                const bool aWins = r("pbat", pa, pb) * (wa + wb) < wa;
                const std::string& win = aWins ? pa : pb;
                const std::string& lose = aWins ? pb : pa;
                const int dmax = Po->at("battle_deaths_max").get<int>();
                const std::string bl = borderOf(lose, win);
                const int dmin = Po->value("battle_deaths_min", 0);
                const int n = battleDeaths(bl.empty() ? pol.at(lose).capital : bl, "bl", dmax, dmin) + battleDeaths(pol.at(win).capital, "bw", dmax / 2);
                if (!bl.empty() && r("pcede", pa, pb) < pn("cede_chance")) {
                    polLeave(bl);
                    polJoin(win, bl, true);
                    emit("polity_ceded", OJ{{"a", P(st.at(pol.at(win).capital).chief)}, {"place", S(bl)}, {"place2", S(pol.at(win).capital)}, {"n", n}}, bl,
                         {{st.at(pol.at(win).capital).chief, "conqueror"}});
                }
                if (r("ppeace", pa, pb) < pn("peace_chance") || y - wars.at(k) >= Po->at("war_years_max").get<int>()) {
                    wars.erase(k);
                    emit("peace_made", OJ{{"a", P(st.at(pol.at(pa).capital).chief)}, {"b", P(st.at(pol.at(pb).capital).chief)},
                                          {"place", S(pol.at(pa).capital)}, {"place2", S(pol.at(pb).capital)}}, pol.at(pa).capital);
                }
            }
        // 5) revolts: a member of another people or faith may break away
        for (auto& [pid, Q] : pol) {
            if (Q.ended) continue;
            for (const auto& m : std::vector<std::string>(Q.members)) {
                if (m == Q.capital || !live(m) || st.at(m).chief.empty()) continue;
                const Settlement &M = st.at(m), &Cp = st.at(Q.capital);
                double p = pn("revolt_base");
                // LR-302: no revolt in the first years under a new lord (grace), then the realm
                // settles in: the chance falls to settled x over integrate years; those who came
                // in peace rise less
                const int held = y - M.polSince, grace = Po->value("revolt_grace", 0);
                if (held < grace) continue;
                const double integ = Po->value("integrate_years", 0.0);
                if (integ > 0) p *= std::max(Po->value("revolt_settled", 1.0), 1.0 - double(held - grace) / integ);
                if (!M.polConquered) p *= Po->value("revolt_joined", 1.0);
                if (cultureRoot(M.cul) != cultureRoot(Cp.cul)) p *= pn("revolt_other_culture");
                if (M.faith != Cp.faith) p *= pn("revolt_other_faith");
                p *= 1.0 + std::max(0.0, rget(M.chief, Cp.chief, Rel::ENM)) * 2.0;
                if (r("prev", m, pid) >= p) continue;
                polLeave(m);
                emit("polity_revolt", OJ{{"a", P(M.chief)}, {"place", S(m)}, {"place2", S(Q.capital)}}, m, {{M.chief, "rebel"}});
            }
        }
        // 6) the state faith pulls its members
        if (drift)
            for (auto& [pid, Q] : pol) {
                if (Q.ended) continue;
                const std::string f = st.at(Q.capital).faith;
                if (f.empty()) continue;
                for (const auto& m : Q.members) {
                    if (m == Q.capital || st.at(m).faith == f) continue;
                    if (r("pfaith", m, f) >= pn("impose_faith") * (0.5 + zealOf(f)) * (1.0 - st.at(m).piety * 0.5)) continue;
                    setFaith(m, f);
                    emit("faith_imposed", OJ{{"place", S(m)}, {"place2", S(Q.capital)}, {"faith", T("faith", f)}}, m);
                }
            }
        // 7) LR-302: a member of the capital's own people takes the capital's ways (one state,
        // one people) instead of drifting into a people of its own
        if (drift && Po->contains("impose_culture"))
            for (auto& [pid, Q] : pol) {
                if (Q.ended) continue;
                const std::string cc = st.at(Q.capital).cul;
                for (const auto& m : Q.members) {
                    const std::string old = st.at(m).cul;
                    if (m == Q.capital || old == cc || cultureRoot(old) != cultureRoot(cc)) continue;
                    if (r("pcul", m, cc) >= pn("impose_culture")) continue;
                    setCulture(m, cc);
                    emit("culture_assimilated", OJ{{"place", S(m)}, {"place2", S(Q.capital)}, {"culture", T("culture", cc)},
                                                   {"culture2", T("culture", old)}}, m);
                }
            }
        for (auto& [pid, Q] : pol)
            if (!Q.ended) Q.peak = std::max(Q.peak, int(Q.members.size()));
    }
    // raids inside a state stop; at war they grow; across a border they ease
    double polRaidMult(const std::string& a, const std::string& b) const {
        if (!polOn) return 1.0;
        const std::string &pa = st.at(a).polity, &pb = st.at(b).polity;
        if (!pa.empty() && pa == pb) return 0.0;
        if (!pa.empty() && !pb.empty()) return wars.count(key2(pa, pb)) ? pn("raid_war") : pn("raid_border");
        return 1.0;
    }
    OJ politiesJ() const {
        OJ o = OJ::object();
        for (const auto& [pid, Q] : pol) {
            OJ j = OJ::object();
            j["capital"] = Q.capital;
            j["ruler"] = Q.ended ? OJ(nullptr) : nullable(st.at(Q.capital).chief);
            j["members"] = Q.members;
            j["founded"] = Q.founded;
            j["ended"] = nullable(Q.ended);
            j["peak"] = Q.peak;
            j["title"] = Q.ended ? OJ(nullptr) : OJ(polTitle(Q));
            j["culture"] = st.at(Q.capital).cul;
            j["faith"] = nullable(st.at(Q.capital).faith);
            OJ w = OJ::array();
            for (const auto& [k, since] : wars)
                if (k.first == pid || k.second == pid) w.push_back(OJ{{"with", k.first == pid ? k.second : k.first}, {"since", since}});
            j["wars"] = w;
            o[pid] = j;
        }
        return o;
    }

    // ---------------------------------------------------------------- LR-289: fate
    // The year as the fate core sees it: the settlements, what befell them since the last
    // step (deaths, raids, sacrilege, famine), their piety and people.
    void fateYear() {
        fate::View v;
        v.seed = seed;
        v.now = y;
        v.dt = 1.0;
        v.setting = Hc.value("setting", std::string());
        std::map<std::string, int> deaths, raided, sacr;
        for (std::size_t i = fateFromEv; i < events.size(); ++i) {
            const Event& e = events[i];
            const std::string at = e.place ? *e.place : std::string();
            if (e.type == "death") ++deaths[at];
            else if (e.type == "raid" && e.args.contains("place2") && e.args.at("place2").contains("id"))
                ++raided[e.args.at("place2").at("id").get<std::string>()];
            else if (e.type == "murder" || e.type == "heresy" || e.type == "coup" || e.type == "faith_converted") ++sacr[at];
        }
        for (const auto& sid : aliveSt()) {
            const Settlement& s = st.at(sid);
            fate::Site x;
            x.id = sid;
            x.x = s.cx * map.cellM / 1000.0;
            x.y = s.cy * map.cellM / 1000.0;
            for (const auto& q : residents(sid)) {
                const Person& p = pp(q);
                x.people.push_back({q, p.traits, grown(p)});
                ++x.pop;
                x.adults += grown(p) ? 1 : 0;
            }
            std::sort(x.people.begin(), x.people.end(), [](const fate::Person& a, const fate::Person& b) { return a.id < b.id; });
            x.deaths = deaths[sid];
            x.raided = raided[sid];
            x.sacrilege = sacr[sid];
            auto fi = famine.find(sid);
            x.famine = fi == famine.end() ? 0.0 : fi->second;
            x.piety = drift ? s.piety : 0.5;
            v.sites.push_back(std::move(x));
        }
        fate::Out out = fate::step(FR, FS, v);
        for (const auto& c : out.chron) fateEmit(c);
        for (const auto& e : out.eff) fateApply(e);
        fateFromEv = events.size();
    }

    void fateEmit(const fate::Chron& c) {
        OJ args = OJ::object();
        for (const auto& [k, val] : c.args.items()) {
            if ((k == "a" || k == "b") && val.is_string()) {
                if (!people.count(val.get<std::string>())) continue;
                args[k] = P(val.get<std::string>());
            } else if ((k == "place" || k == "place2") && val.is_string()) {
                if (!st.count(val.get<std::string>())) continue;
                args[k] = S(val.get<std::string>());
            } else if (k == "threat" || k == "faction" || k == "anchor") {
                args[k] = T(k.c_str(), val.get<std::string>());
            } else {
                args[k] = OJ::parse(val.dump());
            }
        }
        Event ev;
        ev.id = fmtId("e", int(events.size()) + 1, 5);
        ev.y = y;
        ev.season = kSeasons[shash(seed, y, events.size()) % 4];
        ev.type = c.type;
        ev.key = "hist.ev." + c.type;
        if (c.type == "fate_strike" && c.args.value("how", "") == "held") ev.key += ".held";
        // LR-293: a blow with no dead is told without "погибло 0"
        else if (c.args.contains("n") && c.args.at("n").is_number() && c.args.at("n").get<double>() <= 0.0) ev.key += ".nodeaths";
        ev.args = std::move(args);
        ev.sig = pyRound(c.sig, 4);
        if (!c.site.empty() && st.count(c.site)) ev.place = c.site;
        for (const auto& [pid, role] : c.who)
            if (alive(pid)) ev.who.push_back({pid, role});
        ev.known = c.known;
        events.push_back(std::move(ev));
        stat(c.type);
        Event& e = events.back();
        if (!c.mem.empty()) remember(e, c.mem);
        if (c.legend && e.place && st.count(*e.place)) st.at(*e.place).legends.push_back(e.id);
    }

    void fateApply(const fate::Effect& e) {
        if (!st.count(e.site) || st.at(e.site).status != "alive") return;
        Settlement& s = st.at(e.site);
        const std::string tag = e.kind + e.cause + std::to_string(events.size());
        if (e.kind == "deaths") {
            auto pool = residents(e.site);
            const double want = e.v * double(pool.size());
            int n = int(want) + (r("fd", e.site, tag) < want - int(want) ? 1 : 0);
            std::sort(pool.begin(), pool.end(), [&](const std::string& a, const std::string& b) {
                return shash(seed, y, tag, a) < shash(seed, y, tag, b);
            });
            const std::string cause = e.cause.empty() ? std::string("calamity") : e.cause;
            for (const auto& q : pool) {
                if (n <= 0) break;
                if (!alive(q)) continue;
                kill(q, cause);
                --n;
            }
        } else if (e.kind == "kill") {
            if (people.count(e.person) && alive(e.person)) kill(e.person, e.cause.empty() ? std::string("calamity") : e.cause);
        } else if (e.kind == "exile") {
            if (!people.count(e.person) || !alive(e.person) || pp(e.person).settle != e.site) return;
            const std::string judge = s.chief;
            if (judge.empty() || judge == e.person) kill(e.person, e.cause);
            else exile(e.site, judge, e.person);
        } else if (e.kind == "food") {
            s.stock *= std::max(0.0, 1.0 - e.v);
        } else if (e.kind == "ruin") {
            for (auto& [bid, b] : bld)
                if (b.settle == e.site && b.state == "standing") b.condition = std::max(0.0, b.condition - e.v);
        } else if (e.kind == "flee") {
            std::vector<std::string> dst;
            for (const auto& x : aliveSt())
                if (x != e.site) dst.push_back(x);
            if (dst.empty()) return;
            std::sort(dst.begin(), dst.end(), [&](const std::string& a, const std::string& b) {
                const double da = distM(a, e.site), db = distM(b, e.site);
                if (da != db) return da > db;
                return a < b;
            });
            const std::string d = dst[0];
            std::vector<std::string> hs = s.households;
            std::sort(hs.begin(), hs.end());
            for (const auto& hid : hs) {
                Household& h = hh.at(hid);
                if (h.head.empty() || chiefIn(hid) || r("fflee", hid, tag) >= e.v) continue;
                eraseOne(st.at(e.site).households, hid);
                st.at(d).households.push_back(hid);
                h.settle = d;
                for (const auto& q : h.members) pp(q).settle = d;
                if (!h.house.empty()) bld.at(h.house).owner.clear();
                h.house.clear();
                emit("migrated", OJ{{"a", P(h.head)}, {"place", S(e.site)}, {"place2", S(d)}}, d, {{h.head, "head"}},
                     "hist.ev.migrated.fate");
            }
        } else if (e.kind == "piety") {
            if (drift) s.piety = clampd(s.piety + e.v, 0.0, 1.0);
        } else if (e.kind == "drift") {
            if (drift && e.drift.is_object()) applyEffect(s, OJ::parse(e.drift.dump()));
        } else if (e.kind == "ally") {
            if (!st.count(e.site2)) return;
            auto it = srel.find(key2(e.site, e.site2));
            if (it != srel.end()) it->second = std::max(0.0, it->second - e.v);
        }
    }

    OJ fateSnapshot() const {
        OJ o = OJ::parse(fate::toJson(FS).dump());
        return o;
    }

    // ---------------------------------------------------------------- the snapshot
    // LR-293: every person, house and settlement the history ever had, spelled out
    // ({"p": {id: {"en", "ru", "sex"}}, "d": {id: {"en", "ru"}}, "s": ...}); not in the digest
    OJ spell(const Name& nm) const {
        auto it = C.find(nm.c);
        if (it == C.end() || !it->second.nameTab.is_object()) return OJ{{"en", "?"}, {"ru", "?"}};
        const OJ& N = it->second.nameTab;
        static const std::map<char, const char*> tab = {{'o', "onset"}, {'i', "mid"}, {'m', "end_m"},
                                                        {'f', "end_f"}, {'h', "house"}, {'p', "place"}};
        std::string lat, cyr;
        for (const auto& part : nm.s) {
            if (part.size() < 2) continue;
            auto t = tab.find(part[0]);
            if (t == tab.end() || !N.contains(t->second)) continue;
            const std::size_t i = std::stoul(part.substr(1));
            const OJ& list = N.at(t->second);
            if (i >= list.size()) continue;
            lat += list.at(i).at(0).get<std::string>();
            cyr += list.at(i).at(1).get<std::string>();
        }
        auto up = [](std::string x, bool c) {
            if (x.empty()) return x;
            if (!c) {
                x[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(x[0])));
                return x;
            }
            const unsigned char c0 = static_cast<unsigned char>(x[0]), c1 = x.size() > 1 ? static_cast<unsigned char>(x[1]) : 0;
            if (c0 == 0xD0 && c1 >= 0xB0 && c1 <= 0xBF) x[1] = static_cast<char>(c1 - 0x20);
            else if (c0 == 0xD1 && c1 >= 0x80 && c1 <= 0x8F) {
                x[0] = static_cast<char>(0xD0);
                x[1] = static_cast<char>(c1 + 0x20);
            } else if (c0 == 0xD1 && c1 == 0x91) {
                x[0] = static_cast<char>(0xD0);
                x[1] = static_cast<char>(0x81);
            }
            return x;
        };
        return OJ{{"en", up(lat, false)}, {"ru", up(cyr, true)}};
    }
    OJ names() const {
        OJ out = OJ{{"p", OJ::object()}, {"d", OJ::object()}, {"s", OJ::object()}};
        for (const auto& [id, p] : people) {
            OJ o = spell(p.name);
            o["sex"] = std::string(1, p.sex);
            out["p"][id] = o;
        }
        for (const auto& [id, d] : dyn) out["d"][id] = spell(d.name);
        for (const auto& [id, x] : st) out["s"][id] = spell(x.name);
        return out;
    }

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
            if (drift) o["faith"] = nullable(st.count(p.settle) ? st.at(p.settle).faith : std::string());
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
            if (drift) o["culture_state"] = cultureState(s);
            if (polOn) o["polity"] = nullable(s.polity);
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
        if (drift) {
            OJ dc = OJ::object();
            for (const auto& id : derivedCultures) {
                const Culture& c = C.at(id);
                OJ vals = OJ::object();
                for (const auto& [v, w] : c.values) vals[v] = pyRound(w, 3);
                dc[id] = OJ{{"id", id}, {"name", c.cname.json()}, {"names_from", c.nameSrc}, {"base", c.base}, {"root", c.root},
                            {"from", c.from}, {"born", c.born}, {"faith", nullable(c.faith)}, {"values", vals},
                            {"traditions", c.traditions}, {"orders", ordJ(c.orders)}, {"proto", c.proto}};
                OJ tv = OJ::object();   // LR-297: what its customs think of traits
                std::map<std::string, double> vv;
                for (const auto& t : c.traditions)
                    if (auto it = tradViews.find(t); it != tradViews.end())
                        for (const auto& [tr, w] : it->second) vv[tr] += w;
                for (const auto& [tr, w] : vv)
                    if (std::fabs(w) >= 0.05) tv[tr] = pyRound(clampd(w, -1.0, 1.0), 2);
                dc[id]["trait_views"] = tv;
            }
            snap["derived_cultures"] = dc;
            std::set<std::string> held(derivedFaiths.begin(), derivedFaiths.end());
            for (const auto& [sid, s] : st)
                if (s.status == "alive" && !s.faith.empty()) held.insert(s.faith);
            OJ fj = OJ::object();
            for (const auto& id : held) {
                if (!F.count(id)) continue;
                const FaithDef& f = F.at(id);
                auto m = [](const std::map<std::string, double>& x) {
                    OJ o = OJ::object();
                    for (const auto& [k, v] : x) o[k] = pyRound(v, 3);
                    return o;
                };
                OJ o{{"id", id}, {"kind", f.kind}, {"base", nullable(f.base)}, {"root", f.root}, {"power", nullable(f.power)},
                     {"founder", nullable(f.founder)}, {"from", nullable(f.from)}, {"year", f.year}, {"zeal", pyRound(f.zeal, 3)},
                     {"tolerance", pyRound(f.tolerance, 3)}, {"rites", m(f.rites)}, {"sins", m(f.sins)}, {"values", m(f.values)},
                     {"parents", f.parents}, {"changes", f.changes}};
                if (f.kind != "game") o["liks"] = f.liks;
                if (f.named) o["name"] = f.cname.json();        // LR-287: a faith born in the history
                if (!f.worship.empty()) o["worship"] = f.worship;
                if (!f.doc.empty()) {   // LR-297: its doctrines and what they think of traits
                    o["doctrines"] = docJ(f);
                    std::map<std::string, double> vv;
                    for (const auto& slot : docSlots)
                        if (const DocOpt* d = docOf(f, slot))
                            for (const auto& [t, w] : d->views) vv[t] += w;
                    OJ tv = OJ::object();
                    for (const auto& [t, w] : vv) tv[t] = pyRound(clampd(w, -1.0, 1.0), 2);
                    o["trait_views"] = tv;
                }
                fj[id] = o;
            }
            snap["faiths"] = fj;
        }
        if (fateOn) snap["fate"] = fateSnapshot();
        if (polOn) snap["polities"] = politiesJ();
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
    for (const auto& [k, v] : all.at(name).items()) {
        if (k.rfind("world.", 0) == 0) {   // LR-299: "world.size_m" and the like: the map itself
            OJ wr = OJ{{"world", in.world}};
            setPath(wr, k, v);
            in.world = wr["world"];
            continue;
        }
        if (!k.empty() && k[0] == '_') continue;
        setPath(root, k, v);
    }
    in.world["history"] = root["history"];
    in.rules = root["rules"];
    in.world["history"]["preset"] = name;
    return true;
}

void loadGameCultures(HistInput& in, const std::string& contentDir) {
    namespace fs = std::filesystem;
    OJ g = OJ::object();
    g["cultures"] = OJ::object();
    g["religions"] = OJ::object();
    g["values"] = OJ::array();
    g["traditions"] = OJ::object();
    auto readDir = [&](const std::string& dir, const char* key) {
        if (!fs::is_directory(dir)) return;
        std::vector<fs::path> files;
        for (const auto& e : fs::directory_iterator(dir))
            if (e.path().extension() == ".json") files.push_back(e.path());
        std::sort(files.begin(), files.end());
        for (const auto& f : files) {
            OJ j = readJson(f.string());
            const std::string id = j.contains("id") && j.at("id").is_string() ? j.at("id").get<std::string>() : f.stem().string();
            g[key][id] = std::move(j);
        }
    };
    readDir(contentDir + "/species/cultures", "cultures");
    readDir(contentDir + "/culture/religions", "religions");
    g["governments"] = OJ::object();   // LR-287: the canon of orders and their components
    readDir(contentDir + "/culture/government", "governments");
    g["governments"].erase("_rules");
    if (fs::exists(contentDir + "/culture/orders.json")) g["orders"] = readJson(contentDir + "/culture/orders.json");
    if (fs::exists(contentDir + "/culture/doctrines.json")) g["doctrines"] = readJson(contentDir + "/culture/doctrines.json");   // LR-297
    if (fs::exists(contentDir + "/culture/values.json"))
        g["values"] = readJson(contentDir + "/culture/values.json").at("values");
    if (fs::exists(contentDir + "/culture/traditions.json")) {
        const OJ tj = readJson(contentDir + "/culture/traditions.json");   // kept alive for the loop
        for (const auto& t : tj.at("traditions")) {
            g["traditions"][t.at("id").get<std::string>()] = t.value("values", OJ::object());
            if (t.contains("trait_views")) g["trad_views"][t.at("id").get<std::string>()] = t.at("trait_views");   // LR-297
        }
    }
    in.game = std::move(g);
}

void loadFate(HistInput& in, const std::string& contentDir) {
    // LR-296: through the data layers (the world modules bring the fate's stories); plain when unmounted
    const std::string p = contentDir + "/ai/fate.json";
    if (lr::sim::data::exists(p)) in.fate = OJ::parse(lr::sim::data::readJson(p).dump());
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
    res.names = h.names();
    return res;
}

} // namespace lr::sim::history

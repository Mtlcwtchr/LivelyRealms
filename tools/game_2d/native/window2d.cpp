// AL-94: the 2D client in its own window (see window2d.hpp). A port of the
// page's map and play (tools/game_2d/web/game2d.js, play.js): ground chunks of
// 64x64 cells painted once into textures, things and pawns sorted by their
// foot, roofs lifted over the house one looks at, the walk's dots, names and
// what people say over their heads, night and rain; a side column of the
// households and the chosen one's card, a bar of the clock and the speeds; the
// player's person led by WASD / a click on the ground (A* over the cells),
// the act menu on RMB and the quick bar 1-8.
#include "native/window2d.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#undef near
#undef far
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <future>
#include <limits>
#include <cstdio>
#include <cstring>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <map>
#include <thread>
#include <queue>
#include <regex>
#include <set>
#include <sstream>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <SDL3/SDL.h>
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>
#include <SDL3_image/SDL_image.h>
#include <nlohmann/json.hpp>

#include "client2d/build3d.hpp"
#include "client2d/control2d.hpp"
#include "client2d/nature_place.hpp"
#include "client2d/impostor2d.hpp"
#include "client2d/tight2d.hpp"
#include "engine/ui/font.hpp"
#include "engine/ui/ui.hpp"
#include "native/atmos2d.hpp"
#include "native/ctx2d.hpp"
#include "native/fight2d.hpp"
#include "native/figure2d.hpp"
#include "native/lpc2d.hpp"
#include "client2d/pawn3d.hpp"
#include "client2d/decor3d.hpp"
#include "client2d/interior2d.hpp"
#include "client2d/under3d.hpp"
#include "native/pixels2d.hpp"
#include "native/view3d.hpp"
#include "native/gpu2d_shaders.h"   // LR-194: the GPU programs of the map (the grass)
#include "sim/data_fs.hpp"

namespace game2d {

using Json = nlohmann::json;

void attachConsole(bool need) {
#ifdef _WIN32
    if (GetConsoleWindow()) return;
    // stdout already goes somewhere (a file, a pipe): keep it
    const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out != nullptr && out != INVALID_HANDLE_VALUE && GetFileType(out) != FILE_TYPE_UNKNOWN) return;
    if (AttachConsole(ATTACH_PARENT_PROCESS) || (need && AllocConsole())) {
        FILE* f = nullptr;
        freopen_s(&f, "CONOUT$", "w", stdout);
        freopen_s(&f, "CONOUT$", "w", stderr);
        std::ios::sync_with_stdio();
    }
#else
    (void)need;
#endif
}

namespace {

constexpr int T = 16, CH = 64;
constexpr int kPage = 1024, kCell = 34;   // atlas pages, one picture a cell with a gap round it (LR-159: up to 32 px)

double nowMs() { return double(SDL_GetTicks()); }
double preciseMs() { return double(SDL_GetTicksNS()) / 1e6; }   // LR-185: the profile's clock

// LR-142: through the data layers (mods, the data folder beside the exe): a JSON file is the
// layered JSON, anything else the top layer's file.
std::string readText(const std::filesystem::path& p) {
    const std::string s = p.string();
    if (p.extension() == ".json" && lr::sim::data::exists(s)) {
        try {
            return lr::sim::data::readJson(s).dump();
        } catch (const std::exception& e) {
            std::cerr << "data: " << e.what() << "\n";
            return {};
        }
    }
    std::string out;
    lr::sim::data::readText(s, out);
    return out;
}

Json parseOr(const std::string& s, Json fallback) {
    try {
        return Json::parse(s);
    } catch (...) {
        return fallback;
    }
}

std::string str(const Json& j, const char* k) {
    const auto it = j.find(k);
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}
double num(const Json& j, const char* k, double d = 0) {
    const auto it = j.find(k);
    return it != j.end() && it->is_number() ? it->get<double>() : d;
}
// A list in `j` by reference (pointers into it stay good while `j` does); an empty one when there is none.
const Json& arr(const Json& j, const char* k) {
    static const Json empty = Json::array();
    const auto it = j.find(k);
    return it != j.end() && it->is_array() ? *it : empty;
}
bool flag(const Json& j, const char* k) {
    const auto it = j.find(k);
    return it != j.end() && it->is_boolean() && it->get<bool>();
}
long long ident(const Json& j, const char* k) {
    const auto it = j.find(k);
    return it != j.end() && it->is_number() ? it->get<long long>() : -1;
}

ui::Colour col(Rgba c, float a = 1.0f) { return ui::Colour::rgb(int(c >> 16 & 0xff), int(c >> 8 & 0xff), int(c & 0xff), a); }
ui::Colour hexc(const char* h, float a = 1.0f) { return col(parseHex(h), a); }

// The frame's colours (tools/game_2d/web/style.css: "Резной рубеж"); LR-177: the palette of
// ctx2d.hpp, which the culture theme sets (applyTheme)
const ui::Colour &kWalnut = pal::walnut, &kWalnutD = pal::walnutD, &kBronze = pal::bronze, &kBronzeL = pal::bronzeL,
                 &kLeather = pal::leather, &kLeatherD = pal::leatherD, &kParch = pal::parch, &kInk = pal::ink, &kGold = pal::gold,
                 &kText = pal::text, &kDim = pal::dim, &kBad = pal::bad, &kMid = pal::mid, &kGood = pal::good,
                 &kPlayer = pal::player, &kOut = pal::out;

ui::Colour tone(double v) { return v < 0.3 ? kBad : v < 0.6 ? kMid : kGood; }

// --- the atlas: every small picture once on the card --------------------------
struct Sprite {
    SDL_Texture* tex = nullptr;
    SDL_FRect src{};
    lr::tight2d::Rows tight;   // LR-358: its solid outline (an atlas picture); drawn tight by tree.vert
    explicit operator bool() const { return tex != nullptr; }
};

class Atlas {
public:
    explicit Atlas(int cell = kCell) : cell_(cell) {}
    void attach(SDL_Renderer* r) { ren_ = r; }
    void clear() {
        for (SDL_Texture* t : pages_) SDL_DestroyTexture(t);
        pages_.clear();
        map_.clear();
        next_ = 0;
    }
    bool owns(const SDL_Texture* t) const { return t && std::find(pages_.begin(), pages_.end(), t) != pages_.end(); }
    std::size_t count() const { return map_.size(); }
    const Sprite* find(const std::string& key) const {
        const auto it = map_.find(key);
        return it == map_.end() ? nullptr : &it->second;
    }
    Sprite put(const std::string& key, const Pixels& p) {
        Sprite s;
        if (p.size <= 0 || p.size > cell_ - 2) {
            map_[key] = s;
            return s;
        }
        const int perRow = kPage / cell_, perPage = perRow * perRow;
        if (pages_.empty() || next_ >= perPage) {
            SDL_Texture* t = SDL_CreateTexture(ren_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, kPage, kPage);
            if (!t) return s;
            SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(t, SDL_SCALEMODE_NEAREST);
            std::vector<Rgba> zero(std::size_t(kPage) * kPage, 0);
            SDL_UpdateTexture(t, nullptr, zero.data(), kPage * 4);
            pages_.push_back(t);
            next_ = 0;
        }
        const int cx = (next_ % perRow) * cell_ + 1, cy = (next_ / perRow) * cell_ + 1;
        ++next_;
        const SDL_Rect r{cx, cy, p.size, p.size};
        SDL_UpdateTexture(pages_.back(), &r, p.px.data(), p.size * 4);
        s.tex = pages_.back();
        s.src = {float(cx), float(cy), float(p.size), float(p.size)};
        s.tight = lr::tight2d::rowsOfPixels(p.size, p.px);
        map_[key] = s;
        return s;
    }

private:
    int cell_ = kCell;
    SDL_Renderer* ren_ = nullptr;
    std::vector<SDL_Texture*> pages_;
    std::unordered_map<std::string, Sprite> map_;
    int next_ = 0;
};

struct Chunk {
    Json j;
    std::string body;
    SDL_Texture* tex = nullptr;
    bool painted = false, glyph = false, as3d = false;
    std::uint64_t paintGen = 0;   // LR-196: the paint asked of it (a terrain painted for an older one is dropped)
    double at = 0;
    // LR-179: what the scatter rules grew on this chunk (nature2d.json)
    struct Decor {
        float x = 0, y = 0;
        const std::string* sprite = nullptr;   // a name kept by the rules
        bool shadow = false;
        bool snow = false, flip = false;       // LR-185: in the snows (the snowy pictures); mirrored
        float scale = 1.0f;                    // LR-185: its own size, so the same picture does not repeat
    };
    std::vector<Decor> decor;
    // LR-185: the woods' small life: an animal of animals2d.json wandering round its home
    struct Critter {
        float hx = 0, hy = 0, range = 6;
        const std::string* kind = nullptr;
        std::uint32_t seed = 0;
    };
    std::vector<Critter> critters;
    std::unordered_set<long long> natShown;   // LR-200: claimed things drawn as their pictures of the scatter (not as things)
    bool scattered = false;
    std::uint32_t decorGen = 0;   // LR-200: bumped by every scatter (the GPU batches rebuild; a vector refilled keeps its address)
    // LR-184: the thick grass: a tuft's foot, its picture, its colour and its own beat in the wind
    struct Tuft {
        float x = 0, y = 0, r = 1, g = 1, b = 1, ph = 0;
        std::uint8_t spr = 0, flower = 0;
    };
    std::vector<Tuft> grass;
};

// LR-178: a chunk's corner heights (metres), (w+1) x (h+1) from (x0, y0)
struct HeightPatch {
    int x0 = 0, y0 = 0, w = 0, h = 0;
    std::vector<float> v;
    unsigned ver = 0;   // LR-185: bumped on each new set of heights (the cached ground mesh follows)
    float at(int x, int y) const { return v[std::size_t(y) * std::size_t(w + 1) + std::size_t(x)]; }
};

struct Vis {
    double x = 0, y = 0;
    char face = 'S';
    int bob = 0;
    bool moving = false, driven = false;
    double walked = 0;   // LR-139: metres walked, the step of the walk cycle
    double hx = 0, hy = 1;   // LR-250: where one faces in the world (x east, y south), for the 3D pawns' turn
};

struct Bubble {
    std::string line;
    double until = 0;
    bool bark = false;
};

struct Slot {
    std::string kind, id;   // kind "act" | "goal"; empty: an empty slot
    bool target = false;
};

std::string utf8Cut(const std::string& s, std::size_t maxCodepoints) {
    std::size_t at = 0, n = 0;
    while (at < s.size() && n < maxCodepoints) {
        ui::nextCodepoint(s, at);
        ++n;
    }
    return at >= s.size() ? s : s.substr(0, at) + "…";
}

// LR-265: the land's stones, scatters, bushes and trees are built in code and baked to pixels here, each place its
// own variant (decor3d.json); on a thread like the pawns (LR_2D_SYNC_DECOR3D=1: in the frame).
class Decor3dWorker {
public:
    struct Job {
        std::string name, kind;
        int gen = 0;
        std::uint32_t seed = 0;
        std::shared_ptr<const lr::decor3d::Kit> kit;
        lr::pawn3d::Camera cam;
        bool snow = false;   // LR-268: the snowy picture
    };
    struct Done {
        std::string name;
        int gen = 0;
        lr::decor3d::Picture pic;
    };
    ~Decor3dWorker() {
        {
            std::lock_guard<std::mutex> l(mu_);
            stop_ = true;
        }
        cv_.notify_all();
        if (th_.joinable()) th_.join();
    }
    void post(Job j) {
        if (SDL_getenv("LR_2D_SYNC_DECOR3D")) {
            Done d{j.name, j.gen, lr::decor3d::bake(*j.kit, j.kind, j.seed, j.cam, j.snow)};
            std::lock_guard<std::mutex> l(mu_);
            done_.push_back(std::move(d));
            return;
        }
        std::lock_guard<std::mutex> l(mu_);
        jobs_.push_back(std::move(j));
        if (!th_.joinable()) th_ = std::thread([this] { run(); });
        cv_.notify_one();
    }
    std::vector<Done> take() {
        std::lock_guard<std::mutex> l(mu_);
        std::vector<Done> out = std::move(done_);
        done_.clear();
        return out;
    }

private:
    void run() {
        for (;;) {
            Job j;
            {
                std::unique_lock<std::mutex> l(mu_);
                cv_.wait(l, [this] { return stop_ || !jobs_.empty(); });
                if (stop_) return;
                j = std::move(jobs_.front());
                jobs_.pop_front();
            }
            Done d{j.name, j.gen, lr::decor3d::bake(*j.kit, j.kind, j.seed, j.cam, j.snow)};
            std::lock_guard<std::mutex> l(mu_);
            done_.push_back(std::move(d));
        }
    }
    std::mutex mu_;
    std::condition_variable cv_;
    std::deque<Job> jobs_;
    std::vector<Done> done_;
    std::thread th_;
    bool stop_ = false;
};

// LR-250: the 3D pawns are baked to pixels on a thread of their own (a few ms a picture): the frame posts what
// it wants and takes the finished pictures. LR_2D_SYNC_PAWN3D=1: baked in the frame itself.
class Pawn3dWorker {
public:
    struct Look {
        lr::pawn3d::Style style;
        lr::pawn3d::FaceKit faces;
    };
    struct Job {
        std::string key;
        int gen = 0;
        std::shared_ptr<const lr::pawn3d::Model> model;
        std::shared_ptr<const Look> look;
        lr::pawn3d::Pose pose;
        lr::pawn3d::Camera cam;
        int maxSize = 128;
    };
    struct Done {
        std::string key;
        int gen = 0;
        lr::pawn3d::Image image;
        double ppm = 0, ms = 0;
    };
    ~Pawn3dWorker() {
        {
            std::lock_guard<std::mutex> l(mu_);
            stop_ = true;
        }
        cv_.notify_all();
        if (th_.joinable()) th_.join();
    }
    void post(Job j) {
        if (SDL_getenv("LR_2D_SYNC_PAWN3D")) {
            Done d = bake(j);
            std::lock_guard<std::mutex> l(mu_);
            done_.push_back(std::move(d));
            return;
        }
        std::lock_guard<std::mutex> l(mu_);
        jobs_.push_back(std::move(j));
        if (!th_.joinable()) th_ = std::thread([this] { run(); });
        cv_.notify_one();
    }
    std::size_t waiting() {
        std::lock_guard<std::mutex> l(mu_);
        return jobs_.size();
    }
    std::vector<Done> take() {
        std::lock_guard<std::mutex> l(mu_);
        std::vector<Done> out = std::move(done_);
        done_.clear();
        return out;
    }

private:
    static Done bake(const Job& j) {
        const auto t0 = std::chrono::steady_clock::now();
        Done d{j.key, j.gen, {}, 0, 0};
        d.image = lr::pawn3d::bakeFit(*j.model, j.pose, j.cam, j.look->style, &j.look->faces, j.maxSize, d.ppm);
        d.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        return d;
    }
    void run() {
        for (;;) {
            Job j;
            {
                std::unique_lock<std::mutex> l(mu_);
                cv_.wait(l, [this] { return stop_ || !jobs_.empty(); });
                if (stop_) return;
                j = std::move(jobs_.front());
                jobs_.pop_front();
            }
            Done d = bake(j);
            std::lock_guard<std::mutex> l(mu_);
            done_.push_back(std::move(d));
        }
    }
    std::mutex mu_;
    std::condition_variable cv_;
    std::deque<Job> jobs_;
    std::vector<Done> done_;
    std::thread th_;
    bool stop_ = false;
};

// LR-242: the procedural 3D houses are made on a thread of their own (a house paints its pictures on the CPU,
// tens of milliseconds): the frame posts a plan and takes the finished house when it is there.
// LR_2D_SYNC_HOUSES=1: made in the frame itself.
class HouseWorker {
public:
    struct Done {
        long long building = -1;
        std::uint64_t key = 0;
        lr::build3d::House house;
    };
    ~HouseWorker() {
        {
            std::lock_guard<std::mutex> l(mu_);
            stop_ = true;
        }
        cv_.notify_all();
        if (th_.joinable()) th_.join();
    }
    void post(long long building, std::uint64_t key, lr::build3d::Plan plan, std::shared_ptr<const lr::build3d::Config> cfg) {
        if (SDL_getenv("LR_2D_SYNC_HOUSES")) {
            Done d{building, key, lr::build3d::generate(plan, *cfg)};
            std::lock_guard<std::mutex> l(mu_);
            done_.push_back(std::move(d));
            return;
        }
        std::lock_guard<std::mutex> l(mu_);
        for (Job& j : jobs_)   // a newer plan of the same house replaces the waiting one
            if (j.building == building) {
                j = Job{building, key, std::move(plan), std::move(cfg)};
                return;
            }
        jobs_.push_back(Job{building, key, std::move(plan), std::move(cfg)});
        if (!th_.joinable()) th_ = std::thread([this] { run(); });
        cv_.notify_one();
    }
    std::vector<Done> take() {
        std::lock_guard<std::mutex> l(mu_);
        std::vector<Done> out = std::move(done_);
        done_.clear();
        return out;
    }

private:
    struct Job {
        long long building;
        std::uint64_t key;
        lr::build3d::Plan plan;
        std::shared_ptr<const lr::build3d::Config> cfg;
    };
    void run() {
        for (;;) {
            Job j;
            {
                std::unique_lock<std::mutex> l(mu_);
                cv_.wait(l, [this] { return stop_ || !jobs_.empty(); });
                if (stop_) return;
                j = std::move(jobs_.front());
                jobs_.pop_front();
            }
            Done d{j.building, j.key, lr::build3d::generate(j.plan, *j.cfg)};
            std::lock_guard<std::mutex> l(mu_);
            done_.push_back(std::move(d));
        }
    }
    std::mutex mu_;
    std::condition_variable cv_;
    std::deque<Job> jobs_;
    std::vector<Done> done_;
    std::thread th_;
    bool stop_ = false;
};

} // namespace

struct Window::Impl : Ctx {
    std::filesystem::path root;
    std::string err;
    SDL_Window* win = nullptr;
    SDL_Renderer* ren = nullptr;
    ui::Ui ui;
    std::shared_ptr<ui::FontFace> fontFace, fontBold;
    bool pixelFont = false;
    Atlas atlas;
    Atlas bigAtlas{102};   // LR-165: the 96x96 figures
    Atlas p3Atlas{130};    // LR-250: the 3D pawns baked to pixels (up to 128 px)
    Atlas d3Atlas{130}, d3BigAtlas{258};   // LR-265: the land's stones, bushes, trees built in code (decor3d.json)
    Atlas d3HugeAtlas{512};                 // LR-335: a ship (up to 510 px a side)
    Atmos atmos;             // AL-110: light, shadows, weather
    Host* host = nullptr;
    float U = 1.0f;          // the interface's scale (the display's)
    // LR-199: the dense UI (content/ui/hud_v2.json "ui"): the body face and its pixel grid (0: an
    // outline face), the body's size and the smallest text in px at U = 1 / on the screen, the
    // density (the interface's sizes against the display's scale), the smallest hit in px
    std::string bodyFontFile = "NotoSans-Regular.ttf";
    int bodyGrid = 0;
    float bodyPx = 13.0f, minTextPx = 11.0f, density = 0.85f, minHitPx = 16.0f, minTextH = 9.0f;
    int W = 1280, H = 720;   // the output in pixels
    float mouseK = 1.0f;     // window coordinates -> output pixels

    // --- the game as the routes tell it ---------------------------------------
    Json ST, MAP, RES, LOOK;
    Json CLIFFS = Json::object();   // LR-156: cliffs2d.json (rules + tiles)
    View3d v3;                      // LR-178: the 3D view (view3d.json)
    Json PAINT = Json::object();    // LR-179: terrain_paint.json (the ground painted as one terrain)
    // LR-180: build_mats.json + its atlas: pixel materials laid on the procedural walls and roofs
    struct BuildMat {
        std::string name, roof;
        std::vector<SDL_FRect> faces;
        std::vector<SDL_FRect> aged, agedShade;   // LR-185: the wall time has worked on: the sunny and the shaded sides
        SDL_FRect gable{0, 0, 0, 0};   // the gable end's panel (w 0 = the wall's own)
        SDL_FRect post{0, 0, 0, 0};    // LR-181: the corner post / quoins at a wall's ends
        SDL_FRect chimney{0, 0, 0, 0}; // the chimney's masonry
        SDL_FRect door{0, 0, 0, 0}, window{0, 0, 0, 0};   // LR-182: the set's own door and window (sized by the picture)
        ui::Colour top{0.4f, 0.3f, 0.2f, 1.0f};
    };
    struct BuildOpening {
        SDL_FRect src{};
        double w = 1.0, h = 2.0, sill = 0.0;
        bool ok = false;
    };
    std::vector<BuildMat> buildMats;
    std::vector<std::pair<std::string, int>> buildPieces;   // a substring of the piece's name -> material
    int buildDefaultMat = -1;
    std::map<std::string, SDL_FRect> buildSprites;
    BuildOpening buildDoor, buildWindow, buildWindowPlain;
    double buildPlainShare = 0.0;
    struct BuildCover {
        ui::Colour ridge{0.8f, 0.6f, 0.4f, 1.0f}, valley{0.2f, 0.12f, 0.08f, 1.0f}, fascia{0.3f, 0.18f, 0.1f, 1.0f};
        std::vector<std::string> aged;   // LR-185: the covering time has worked on (sprites)
        std::string finial;   // LR-185: what crowns the ridge's ends: knob, cross or nothing
    };
    std::map<std::string, BuildCover> buildCovers;   // LR-181: a covering's ridge, valley and fascia colours
    Json buildDetails = Json::object();
    // LR-182: the belts' sets: a culture's build_style -> the set; the set: a base material -> its own, the floor
    double buildPpm = 16.0;
    struct BuildSet {
        std::map<int, int> of;         // base material -> the set's material
        SDL_FRect floor{0, 0, 0, 0};
        ui::Colour column = hexc("#74502e");   // LR-184: the posts of a porch
        ui::Colour curb = hexc("#8a8478");     // LR-185: the stone border round the floors
        SDL_FRect curbPic{0, 0, 0, 0};         // its picture: 2 m long, the top's rows over the face's
        struct Ring {                          // LR-185: a ring of a column's base or capital
            double r0 = 1, r1 = 1, h = 0.1, k = 1;
            int sides = 0, mat = 1;            // 0 its faces as the shaft's; mat 0 shaft, 1 trim, 2 stone, 3 col
        };
        struct Column {
            bool on = false;
            int sides = 8;
            double r0 = 1, r1 = 1;
            std::vector<Ring> base, cap;
            SDL_FRect pic{0, 0, 0, 0}, trim{0, 0, 0, 0};
            ui::Colour tops[4];
        } col;
    };
    std::map<std::string, BuildSet> buildSets;
    std::map<std::string, std::string> buildStyleSets;
    // furniture2d.json + its atlas: a thing's picture by the set
    SDL_Texture* furnTex = nullptr;
    struct FurnPic {   // LR-185: a thing from the front, from behind, from the side (its front to the east)
        SDL_FRect front{0, 0, 0, 0}, back{0, 0, 0, 0}, side{0, 0, 0, 0};
    };
    std::map<std::string, std::map<std::string, FurnPic>> furnThings;   // object type -> set -> pictures
    double furnPpm = 32.0, furnFoot = 0.4;
    SDL_Texture* buildTex = nullptr;
    // LR-185: the atlas lit by its normal map (build_mats_n.png), a copy for each side a face may turn to:
    // south, east, north, west. The relief of a wall or of a covering catches the sun by its own side.
    SDL_Texture* buildLit[8] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};   // 0..3 walls, 4..7 the roof's slopes falling to the same sides
    SDL_Texture* litTex(int side) const { return side >= 0 && side < 8 && buildLit[side] ? buildLit[side] : buildTex; }
    // the picture's pixels lit by its normal map in a frame of the world: along (a), up the picture (u), out of it (o)
    static void relight(SDL_Surface* base, SDL_Surface* nrm, const double a[3], const double u[3], const double o[3], const double L[3], double strength, std::vector<std::uint32_t>& out) {
        out.resize(std::size_t(base->w) * std::size_t(base->h));
        const double flat = o[0] * L[0] + o[1] * L[1] + o[2] * L[2];
        for (int y = 0; y < base->h; ++y) {
            const std::uint32_t* bp = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(base->pixels) + std::size_t(y) * std::size_t(base->pitch));
            const std::uint32_t* np = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(nrm->pixels) + std::size_t(y) * std::size_t(nrm->pitch));
            std::uint32_t* op = &out[std::size_t(y) * std::size_t(base->w)];
            for (int x = 0; x < base->w; ++x) {
                const std::uint32_t c = bp[x], n = np[x];
                if ((c >> 24) == 0 || (n >> 24) == 0) {
                    op[x] = c;
                    continue;
                }
                const double nx = (double((n >> 16) & 0xff) - 127.5) / 127.5, ny = (double((n >> 8) & 0xff) - 127.5) / 127.5, nz = (double(n & 0xff) - 127.5) / 127.5;
                const double d = (nx * a[0] + ny * u[0] + nz * o[0]) * L[0] + (nx * a[1] + ny * u[1] + nz * o[1]) * L[1] + (nx * a[2] + ny * u[2] + nz * o[2]) * L[2];
                // by steps, so the lit relief stays a few flat tones and not a gradient
                double k = 1.0 + strength * (d - flat * nz);
                k = std::clamp(std::round(k * 14.0) / 14.0, 0.6, 1.36);
                const auto ch = [&](int sh) { return std::uint32_t(std::clamp(double((c >> sh) & 0xff) * k, 0.0, 255.0)); };
                op[x] = (c & 0xff000000u) | (ch(16) << 16) | (ch(8) << 8) | ch(0);
            }
        }
    }
    // LR-185: the upright pictures (nature, furniture) lit by their normal maps. They face the camera, so their
    // frame turns with it: the pixels are lit again when the camera comes to another eighth of the turn.
    struct PropLit {
        SDL_Surface* base = nullptr;
        SDL_Surface* nrm = nullptr;
        double strength = 0;
        void drop() {
            if (base) SDL_DestroySurface(base), base = nullptr;
            if (nrm) SDL_DestroySurface(nrm), nrm = nullptr;
            strength = 0;
        }
        bool on() const { return base && nrm && strength > 0 && base->w == nrm->w && base->h == nrm->h; }
    };
    PropLit artLit, furnLit, snowLit;
    // LR-185: the nature atlas again with snow on everything that faces the sky (caps on crowns, tiers, rocks),
    // the rest a little frosted; things standing in the snows are drawn from it
    SDL_Texture* artSnowTex = nullptr;
    SDL_Texture* treeSnowTex = nullptr;
    static void snowify(SDL_Surface* s) {
        if (!s) return;
        auto at = [&](int x, int y) -> std::uint32_t& { return reinterpret_cast<std::uint32_t*>(static_cast<std::uint8_t*>(s->pixels) + std::size_t(y) * std::size_t(s->pitch))[x]; };
        const std::uint32_t tones[4] = {0xfff6f9fcu, 0xffdde6efu, 0xffbcc8d6u, 0xff98a6b8u};   // lit top .. the cap's shaded edge
        std::vector<std::uint8_t> was(std::size_t(s->w) * std::size_t(s->h));
        for (int y = 0; y < s->h; ++y)
            for (int x = 0; x < s->w; ++x) was[std::size_t(y) * s->w + x] = (at(x, y) >> 24) > 0;
        auto op = [&](int x, int y) { return x >= 0 && y >= 0 && x < s->w && y < s->h && was[std::size_t(y) * s->w + x]; };
        for (int y = 0; y < s->h; ++y)
            for (int x = 0; x < s->w; ++x) {
                if (!op(x, y)) continue;
                std::uint32_t& c = at(x, y);
                // frost: a little toward a cold grey
                const auto ch = [&](int sh, double cold) { return std::uint32_t(std::clamp(double((c >> sh) & 0xff) * 0.82 + cold * 0.18, 0.0, 255.0)); };
                std::uint32_t outc = (c & 0xff000000u) | (ch(16, 196) << 16) | (ch(8, 206) << 8) | ch(0, 220);
                // snow lies where the sky is above: the depth below the nearest open pixel up the column
                int d = 0;
                while (d < 8 && op(x, y - d - 1)) ++d;
                const std::uint32_t hh = (std::uint32_t(x) * 73856093u) ^ (std::uint32_t(y) * 19349663u);
                const int depth = 5 + int(hh % 3u) - (op(x - 1, y - 1) && op(x + 1, y - 1) ? 0 : 1);   // thinner on steep sides
                if (d < depth && !(d == 0 && !op(x - 1, y) && !op(x + 1, y))) {   // not on a lone pixel's tip
                    int k = d == 0 ? 0 : d == depth - 1 ? 3 : d == depth - 2 ? 2 : int(hh % 2u);
                    if (!op(x - 1, y) || x % 7 == 0) k = std::min(3, k + 1);   // the left side catches the sun, the rest a shade down
                    outc = (c & 0xff000000u) | (tones[std::clamp(k - (op(x + 1, y) ? 0 : 0), 0, 3)] & 0x00ffffffu);
                }
                c = outc;
            }
    }
    int propLitStep = -1000;
    // the picture as a texture the lit pixels can be written to; its normal map beside it ("<image>_n.png")
    SDL_Texture* propTexture(const std::filesystem::path& dir, const Json& j, const char* defImage, SDL_Surface* s, PropLit& pl) {
        pl.drop();
        propLitStep = -1000;
        SDL_Surface* b32 = SDL_ConvertSurface(s, SDL_PIXELFORMAT_ARGB8888);
        if (!b32) return SDL_CreateTextureFromSurface(ren, s);
        SDL_Texture* t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, b32->w, b32->h);
        if (!t) {
            SDL_DestroySurface(b32);
            return SDL_CreateTextureFromSurface(ren, s);
        }
        SDL_UpdateTexture(t, nullptr, b32->pixels, b32->pitch);
        const std::string img = j.value("image", std::string(defImage));
        const std::string nimg = j.value("normals", img.size() > 4 ? img.substr(0, img.size() - 4) + "_n.png" : std::string());
        const double ns = j.value("normal_light", 0.0);
        SDL_Surface* nraw = ns > 0 && !nimg.empty() ? IMG_Load((dir / nimg).string().c_str()) : nullptr;
        if (nraw) {
            pl.base = b32, pl.nrm = SDL_ConvertSurface(nraw, SDL_PIXELFORMAT_ARGB8888), pl.strength = ns;
            SDL_DestroySurface(nraw);
        } else
            SDL_DestroySurface(b32);
        return t;
    }
    void lightProps() {
        if (!artLit.on() && !furnLit.on() && !snowLit.on()) return;
        const int step = int(std::lround(v3.yaw / (3.14159265358979 / 4)));
        if (step == propLitStep) return;
        propLitStep = step;
        const double ll = std::sqrt(v3.light[0] * v3.light[0] + v3.light[1] * v3.light[1] + v3.light[2] * v3.light[2]);
        const double L[3] = {v3.light[0] / ll, v3.light[1] / ll, v3.light[2] / ll};
        double rx = 1, ry = 0, tx = 0, ty = 1;
        v3.screenDirToWorld(1, 0, rx, ry);   // the screen's right
        v3.screenDirToWorld(0, 1, tx, ty);   // towards the viewer
        const double rl = std::max(1e-6, std::hypot(rx, ry)), tl = std::max(1e-6, std::hypot(tx, ty));
        const double a[3] = {rx / rl, ry / rl, 0}, u[3] = {0, 0, 1}, o[3] = {tx / tl, ty / tl, 0};
        std::vector<std::uint32_t> out;
        if (artLit.on() && artTex) {
            relight(artLit.base, artLit.nrm, a, u, o, L, artLit.strength, out);
            SDL_UpdateTexture(artTex, nullptr, out.data(), artLit.base->w * 4);
            if (treeTex) SDL_UpdateTexture(treeTex, nullptr, out.data(), artLit.base->w * 4);
        }
        if (snowLit.on() && artSnowTex) {
            relight(snowLit.base, snowLit.nrm, a, u, o, L, snowLit.strength, out);
            SDL_UpdateTexture(artSnowTex, nullptr, out.data(), snowLit.base->w * 4);
            if (treeSnowTex) SDL_UpdateTexture(treeSnowTex, nullptr, out.data(), snowLit.base->w * 4);
        }
        if (furnLit.on() && furnTex) {
            relight(furnLit.base, furnLit.nrm, a, u, o, L, furnLit.strength, out);
            SDL_UpdateTexture(furnTex, nullptr, out.data(), furnLit.base->w * 4);
        }
    }
    void lightAtlas(SDL_Surface* base, SDL_Surface* nrm, double strength) {
        if (!base || !nrm || base->w != nrm->w || base->h != nrm->h || strength <= 0) return;
        const double ll = std::sqrt(v3.light[0] * v3.light[0] + v3.light[1] * v3.light[1] + v3.light[2] * v3.light[2]);
        const double L[3] = {v3.light[0] / ll, v3.light[1] / ll, v3.light[2] / ll};
        // a face's frame: the picture's x runs along the wall (the world's x or y), its y up, its normal out of the wall
        static const double N[4][2] = {{0, 1}, {1, 0}, {0, -1}, {-1, 0}}, Tn[4][2] = {{1, 0}, {0, 1}, {1, 0}, {0, 1}};
        std::vector<std::uint32_t> out;
        // a slope's frame: the picture's x along the eave, its y up the slope, its normal out of the slope
        const double sl = V3J.value("solids", Json::object()).value("roof_slope", 0.7), sn = std::sqrt(1.0 + sl * sl);
        for (int copy = 0; copy < 8; ++copy) {
            const int side = copy % 4;
            const bool roof = copy >= 4;
            // the frame's axes in the world: along (a), up the picture (u), out of the surface (o)
            const double a[3] = {Tn[side][0], Tn[side][1], 0};
            const double u[3] = {roof ? -N[side][0] / sn : 0, roof ? -N[side][1] / sn : 0, roof ? sl / sn : 1};
            const double o[3] = {roof ? N[side][0] * sl / sn : N[side][0], roof ? N[side][1] * sl / sn : N[side][1], roof ? 1 / sn : 0};
            relight(base, nrm, a, u, o, L, strength, out);
            SDL_Texture* t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, base->w, base->h);
            if (!t) continue;
            SDL_UpdateTexture(t, nullptr, out.data(), base->w * 4);
            SDL_SetTextureScaleMode(t, SDL_SCALEMODE_NEAREST);
            SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
            buildLit[copy] = t;
        }
    }
    // LR-185: decals.json: what time leaves on the buildings (moss, dirt, drips, cracks, chips, ivy)
    struct DecalRule {
        std::vector<SDL_FRect> pics;
        int at = 0;   // 0 the foot, 1 under the eave, 2 the middle
        double chance = 0, north = 0, low = 0, lift = 0;
        float alpha = 1;
    };
    std::vector<DecalRule> decalWalls, decalRoofs;
    SDL_Texture* decalTex = nullptr;
    double decalPpm = 32, decalShare = 1;
    void loadDecals(const std::filesystem::path& dir) {
        decalWalls.clear(), decalRoofs.clear();
        if (decalTex) SDL_DestroyTexture(decalTex), decalTex = nullptr;
        const Json j = parseOr(readText(dir / "decals.json"), Json::object());
        if (!j.is_object() || !j.contains("sprites") || !j.value("enabled", true)) return;
        SDL_Surface* sf = IMG_Load((dir / j.value("image", std::string("decals.png"))).string().c_str());
        if (!sf) return;
        decalTex = SDL_CreateTextureFromSurface(ren, sf);
        SDL_DestroySurface(sf);
        if (!decalTex) return;
        SDL_SetTextureScaleMode(decalTex, SDL_SCALEMODE_NEAREST);
        SDL_SetTextureBlendMode(decalTex, SDL_BLENDMODE_BLEND);
        decalPpm = std::max(1.0, j.value("px_per_m", 32.0)), decalShare = j.value("share", 1.0);
        auto rules = [&](const char* key, std::vector<DecalRule>& out) {
            for (const auto& e : j.value(key, Json::array())) {
                if (!e.is_object()) continue;
                DecalRule r;
                const std::string kind = e.value("kind", std::string()), at = e.value("at", std::string("foot"));
                for (int k = 0;; ++k) {
                    const auto it = j["sprites"].find(kind + std::to_string(k));
                    if (it == j["sprites"].end() || !it->is_object()) break;
                    r.pics.push_back(SDL_FRect{float(it->value("x", 0.0)), float(it->value("y", 0.0)), float(it->value("w", 0.0)), float(it->value("h", 0.0))});
                }
                if (r.pics.empty()) continue;
                r.at = at == "top" ? 1 : at == "mid" ? 2 : 0;
                r.chance = e.value("chance", 0.0), r.north = e.value("north", 0.0), r.low = e.value("low", 0.0), r.lift = e.value("lift_m", 0.0), r.alpha = float(e.value("alpha", 1.0));
                out.push_back(std::move(r));
            }
        };
        rules("walls", decalWalls), rules("roofs", decalRoofs);
    }
    bool aged(long long building) const {   // the houses time has touched (the others stay clean)
        return decalTex && double(hash2(int(building & 0xffff), int((building >> 16) & 0xffff), 1850u) % 1000) < decalShare * 1000;
    }
    float buildSideLight[4] = {1.0f, 0.8f, 0.62f, 0.9f};   // south, east, north, west
    // LR-179: walls3d.json + its atlas: wall modules rendered from 3D models from 8 sides
    struct WallView {
        SDL_FRect src{};
        float ax = 0, ay = 0;
    };
    std::map<std::string, std::array<WallView, 8>> wallMods;   // "<material>_<kind>"
    std::map<std::string, SDL_FRect> wallTex;                  // seamless textures of the atlas (roofs)
    SDL_Texture* wallsTex = nullptr;
    double wallModH = 3.0;
    int wallViewSign = -1, wallViewOffset = 0, wallViewQuarter = 2;
    Json NATURE = Json::object();   // LR-179: nature2d.json (upright sprites, tall, scatter)
    Json V3J = Json::object();      // LR-179: view3d.json as read (walls, roofs)
    // LR-303: the led person inside a house: the camera closer and on the house, its roof off, the outside dark
    lr::client2d::InteriorCfg icfg;
    lr::client2d::FocusState focus;
    int zoomOut = 2, zoomIn = -1;   // the zoom outside (given back on the way out), the zoom set inside (-1: none)
    bool farOut = false, focusPinned = false;
    // LR-201: the woods, the scatter rules and the clusters (nature2d.json, nature_art.json): client2d/nature_place, shared with the sim
    lr::client2d::NaturePlacer placer;
    using ForestCfg = lr::client2d::NaturePlacer::ForestCfg;
    std::unordered_map<std::string, std::vector<std::string>> tallOf;         // object type -> upright sprites
    std::map<std::string, std::unordered_map<std::string, std::vector<std::string>>> tallOfSet;   // LR-184: set -> type -> sprites
    struct GrassLand {
        double k = 1, flowers = 0;
        std::vector<ui::Colour> cols;
    };
    struct GrassCfg {   // LR-184: nature_art.json "grass"
        bool on = false;
        double perM2 = 5, ppm = 16, minPx = 12, swayM = 0.05, swayHz = 0.45, gustM = 0.16, gustSpeed = 3, gustScale = 7, dirX = 1, dirY = 0.35;
        double bendR = 0.75, bendPush = 0.26, bendSquash = 0.5;
        double mouseR = 1.7, mousePush = 0.75, mouseSquash = 0.8, mouseEase = 0.12, thinPx = 0, toneM = 6;
        std::vector<SDL_FRect> spr, flowers;
        std::unordered_map<std::string, GrassLand> grounds;
        std::map<std::string, std::unordered_map<std::string, GrassLand>> sets;
    } grassCfg;
    struct TreeWind {   // LR-185: nature_art.json "tree_wind": crowns bend and flutter in the grass's own wind
        bool on = true;
        double bend = 0.02, sway = 0.006, swayHz = 0.28, flutter = 0.014, flutterHz = 1.1;
        std::vector<std::string> still;   // pictures that do not move (rocks, stumps): substrings of the name
    } treeWind;
    // LR-220: the season's snow lying (sky2d snowCover, nature_art.json "under_snow"): the grass and the low
    // herbs go under it, the trees, shrubs and stones wear their snowy picture; on/off keep it from flickering
    struct UnderSnow {
        double on = 0.45, off = 0.25;
        std::vector<std::string> hide;   // substrings of the pictures that go under the snow
    } underSnow;
    bool seasonSnow = false;
    bool underSnowHidden(const std::string& name) const {
        if (!seasonSnow) return false;
        for (const std::string& h : underSnow.hide)
            if (name.find(h) != std::string::npos) return true;
        return false;
    }
    struct GrassBand {
        struct At {
            const Chunk::Tuft* t;
            float sx, sy;
            double h;
        };
        std::vector<At> at;
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    };
    std::vector<GrassBand> grassBands;
    std::unordered_map<long long, std::vector<std::pair<float, float>>> grassFeet;   // who walks where, by the cell
    std::vector<std::uint8_t> feetNear;   // LR-185: 1 where a cell is next to a foot (the view's cells from feetX0, feetY0)
    int feetX0 = 0, feetY0 = 0, feetW = 0, feetH = 0;
    double grassMx = 0, grassMy = 0, grassMk = 0, grassMt = 0;   // LR-185: the pointer parting the grass (eased), its strength
    std::unordered_map<long long, std::vector<std::uint8_t>> paintCells;   // LR-185: the painted land by the cell: 0 the ground's own, 1 rock, 2 snow, 3 bare earth
    Json NART = Json::object();     // LR-184: nature_art.json (drawn nature by the belts of the setting)
    SDL_Texture* artTex = nullptr;
    SDL_Texture* treeTex = nullptr;    // and once more for the trees' parts (shaded by the colour mod)
    SDL_Texture* grassTex = nullptr;   // the same picture again: the tufts are coloured by their vertices, the sprites are not
    std::unordered_map<std::string, SDL_FRect> artSprites;
    double artPpm = 32;
    // LR-185: trees assembled from parts (nature_art.json kits): a trunk, boughs, clumps of foliage; every tree its own by a seed
    struct TreeKit {
        std::vector<SDL_FRect> trunks, clumps;
        std::vector<float> trunkTop;   // LR-185: the top of each trunk from its picture's middle (art px)
        std::vector<std::pair<SDL_FRect, bool>> boughs;   // the picture, its thick end on the right
        double sizeLo = 0.8, sizeHi = 1.15, sway = 0.06;
        int form = 0;   // LR-185: 0 round, 1 crown_high, 2 tier, 3 column, 4 palm, 5 bush, 6 bare
        SDL_FRect mass() const { return !clumps.empty() ? clumps[0] : !trunks.empty() ? trunks[0] : SDL_FRect{0, 0, 32, 32}; }
    };
    struct TreePart {
        SDL_FRect src;
        float x, y, w, h;   // the centre's offset from the foot and the size, art pixels of the atlas (y up)
        bool flip;
        float shade;
        bool crown;
    };
    std::unordered_map<std::string, TreeKit> treeKits;
    std::unordered_map<std::uint64_t, std::vector<TreePart>> treeCache;
    const TreeKit* kitOf(const std::string& n) const {
        if (n.rfind("kit:", 0) != 0) return nullptr;
        const auto it = treeKits.find(n.substr(4));
        return it == treeKits.end() ? nullptr : &it->second;
    }
    const std::vector<TreePart>& treeParts(const std::string& name, const TreeKit& k, std::uint32_t seed) {
        const std::uint64_t key = (std::uint64_t(std::hash<std::string>{}(name)) << 32) ^ seed;
        if (const auto it = treeCache.find(key); it != treeCache.end()) return it->second;
        if (treeCache.size() > 20000) treeCache.clear();
        std::uint32_t st = seed * 2654435761u + 12345u;
        auto U = [&](double a, double b) {
            st ^= st << 13, st ^= st >> 17, st ^= st << 5;
            return a + (b - a) * double(st & 0xffffff) / double(0x1000000);
        };
        auto R = [&](int n) { return std::min(n - 1, int(U(0, n))); };
        std::vector<TreePart> out;
        if (k.form >= 1) {
            shapeTree(k, out, U, R);
            return treeCache[key] = std::move(out);
        }
        const SDL_FRect tr = k.trunks[std::size_t(R(int(k.trunks.size())))];
        const bool tflip = U(0, 1) < 0.5;
        const double tk = U(k.sizeLo, k.sizeHi) * U(0.9, 1.1), tw = tr.w * tk, th = tr.h * tk * U(0.95, 1.25);
        auto clump = [&](std::initializer_list<int> pick, double kk, double shade, double x, double y) {
            const int which = std::min(int(k.clumps.size()) - 1, *(pick.begin() + R(int(pick.size()))));
            const SDL_FRect c = k.clumps[std::size_t(which)];
            out.push_back({c, float(x), float(y), float(c.w * kk), float(c.h * kk), U(0, 1) < 0.5, float(std::min(1.0, shade)), true});
        };
        std::vector<std::pair<double, double>> tips;
        if (!k.boughs.empty())
            for (int i = 0, n = R(3); i < n; ++i) {
                const auto& [b, thickRight] = k.boughs[std::size_t(R(int(k.boughs.size())))];
                const bool left = (U(0, 1) < 0.5) == (i == 0);
                const double bk = tk * U(0.5, 0.7), bw = b.w * bk, bh = b.h * bk, cy = th * (1.0 - U(0.12, 0.3));
                const double cx = left ? 5 - bw / 2 : -5 + bw / 2;
                out.push_back({b, float(cx), float(cy), float(bw), float(bh), thickRight != left, 0.85f, false});
                tips.push_back({left ? 5 - bw * 0.8 : -5 + bw * 0.8, cy + bh * 0.15});
            }
        out.push_back({tr, 0, float(th / 2), float(tw), float(th), tflip, 1.0f, false});
        if (!k.clumps.empty()) {
            const SDL_FRect m = k.clumps[0];
            const double mk = tk * U(0.95, 1.25), mw = m.w * mk, mh = m.h * mk, cx = U(-5, 5), cy = th * 0.82 + mh * 0.22;
            const int n = 3 + R(4);
            std::vector<std::pair<double, double>> back, front;   // (height, x)
            for (int i = 0; i < n; ++i) {
                const double ang = 6.2832 * (i + U(-0.3, 0.3)) / n, y = cy + std::sin(ang) * mh * U(0.22, 0.38), x = cx + std::cos(ang) * mw * U(0.28, 0.42);
                (y > cy ? back : front).push_back({y, x});
            }
            std::sort(back.begin(), back.end(), [](auto& a, auto& b) { return a.first > b.first; });
            std::sort(front.begin(), front.end(), [](auto& a, auto& b) { return a.first > b.first; });
            for (const auto& [y, x] : back) clump({1, 1, 2}, tk * U(0.7, 0.95), 0.78, x, y);
            out.push_back({m, float(cx), float(cy), float(mw), float(mh), U(0, 1) < 0.5, 0.92f, true});
            for (const auto& [x, y] : tips) clump({2, 3}, tk * U(0.6, 0.85), 0.9, x, y);
            for (std::size_t i = 0; i < front.size(); ++i) clump({1, 2, 2, 3}, tk * U(0.6, 0.9), 0.96 + 0.04 * double(i) / double(std::max<std::size_t>(1, front.size())), front[i].second, front[i].first);
        }
        return treeCache[key] = std::move(out);
    }
    // LR-185: the other forms of a tree: a crown high on a bare trunk (pine), tiers of a spruce from the foot up,
    // a cypress's column, a palm's fronds from its top, a bush with no trunk, bare boughs (a dead tree)
    template <class FU, class FR>
    void shapeTree(const TreeKit& k, std::vector<TreePart>& out, FU& U, FR& R) {
        const double tk = U(k.sizeLo, k.sizeHi) * U(0.9, 1.1);
        double th = 0, topX = 0;
        SDL_FRect tr{0, 0, 0, 0};
        const bool flipT = U(0, 1) < 0.5;
        if (!k.trunks.empty()) {
            const std::size_t ti = std::size_t(R(int(k.trunks.size())));
            tr = k.trunks[ti];
            th = tr.h * tk;
            topX = (ti < k.trunkTop.size() ? k.trunkTop[ti] : 0.0) * tk * (flipT ? -1 : 1);   // the crown hangs on the trunk's top
        }
        auto part = [&](const SDL_FRect& r, double kk, double x, double y, double shade, bool crown, bool flip) {
            out.push_back({r, float(x), float(y), float(r.w * kk), float(r.h * kk), flip, float(std::min(1.0, shade)), crown});
        };
        auto pickC = [&](int lo, int hi) {   // a clump among [lo, hi)
            lo = std::min(lo, int(k.clumps.size()) - 1), hi = std::clamp(hi, lo + 1, int(k.clumps.size()));
            return k.clumps[std::size_t(lo + R(hi - lo))];
        };
        auto trunkPart = [&]() { if (th > 0) part(tr, tk, 0, th / 2, 1.0, false, flipT); };
        auto boughs = [&](int n, double lo, double hi, double kk) {
            for (int i = 0; i < n && !k.boughs.empty(); ++i) {
                const auto& [b, thickRight] = k.boughs[std::size_t(R(int(k.boughs.size())))];
                const bool left = (U(0, 1) < 0.5) == (i % 2 == 0);
                const double bk = tk * U(kk * 0.8, kk * 1.1), bw = b.w * bk, cy = th * U(lo, hi);
                part(b, bk, left ? 3 - bw / 2 : -3 + bw / 2, cy, 0.88, false, thickRight != left);
            }
        };
        switch (k.form) {
        case 1: {   // a crown high on a bare trunk: a few flat masses at the top
            boughs(2 + R(2), 0.6, 0.85, 0.9);
            trunkPart();
            if (k.clumps.empty()) break;
            const SDL_FRect m = k.clumps[0];
            const double cy = th * U(0.9, 0.98), cx = topX + U(-3, 3);
            for (int i = 0, n = 3 + R(3); i < n; ++i)
                part(pickC(1, 4), tk * U(0.75, 1.0), cx + U(-0.45, 0.45) * m.w * tk, cy + U(0.0, 0.35) * m.h * tk, 0.8, true, U(0, 1) < 0.5);
            part(m, tk * U(0.9, 1.1), cx, cy, 0.94, true, U(0, 1) < 0.5);
            for (int i = 0, n = 1 + R(3); i < n; ++i)
                part(pickC(1, 4), tk * U(0.6, 0.85), cx + U(-0.5, 0.5) * m.w * tk, cy - U(0.05, 0.3) * m.h * tk, 1.0, true, U(0, 1) < 0.5);
            break;
        }
        case 2: {   // tiers: the widest at the foot of the crown, each next narrower and higher; the tip on top
            trunkPart();
            const int nt = int(k.clumps.size()) - 1;
            if (nt < 1) break;
            const double base = th * U(0.08, 0.14), top = th * U(0.95, 1.02);
            const int skip = R(2);   // a younger tree loses its lowest tier
            const int n = nt - skip;
            for (int i = 0; i < n; ++i) {
                const SDL_FRect c = k.clumps[std::size_t(i + skip)];
                const double f = double(i) / std::max(1, n - 1), y = base + (top - base) * f;
                part(c, tk * U(0.92, 1.08), topX * f + U(-1.5, 1.5), y, 0.82 + 0.18 * f, true, U(0, 1) < 0.5);
            }
            const SDL_FRect tip = k.clumps[std::size_t(nt)];
            part(tip, tk, topX, std::max(top, th) + tip.h * tk * 0.3, 1.0, true, false);   // over the trunk's top
            break;
        }
        case 3: {   // a column: the main flame on a short trunk, lesser ones along its sides
            trunkPart();
            if (k.clumps.empty()) break;
            const SDL_FRect m = pickC(0, int(k.clumps.size()));   // LR-185: codex's columns are whole: one of them, no side flames
            const double kk = tk * U(0.9, 1.15), mh = m.h * kk, cy = th * 0.6 + mh / 2;
            for (int i = 0, n = 0; i < n; ++i) {
                const SDL_FRect c = pickC(1, 4);
                part(c, kk * U(0.8, 1.0), U(-0.28, 0.28) * m.w * kk, cy - mh * U(0.0, 0.3), 0.8, true, U(0, 1) < 0.5);
            }
            part(m, kk, 0, cy, 0.95, true, U(0, 1) < 0.5);
            break;
        }
        case 4: {   // a palm: fronds from the top of the trunk, the back ones darker, the heart over them
            if (th <= 0) break;
            const int n = 5 + R(4);
            std::vector<std::pair<int, bool>> fr;   // which, to the left
            for (int i = 0; i < n && !k.boughs.empty(); ++i) fr.push_back({R(int(k.boughs.size())), i % 2 == 0});
            trunkPart();
            for (int pass = 0; pass < 2; ++pass)
                for (std::size_t i = 0; i < fr.size(); ++i) {
                    if (int(i % 3 == 0) != (1 - pass)) continue;   // a third behind, then the rest in front
                    const auto& [b, thickRight] = k.boughs[std::size_t(fr[i].first)];
                    const bool left = fr[i].second;
                    const double bk = tk * U(0.8, 1.05), bw = b.w * bk, bh = b.h * bk;
                    (void)bh;   // a frond's base sits in the middle of its picture's height
                    const double cx = topX + (left ? -bw / 2 + 2 : bw / 2 - 2), cy = th - 1 + U(-2, 2);
                    part(b, bk, cx, cy, pass == 0 ? 0.78 : 1.0, true, thickRight != left);
                }
            if (!k.clumps.empty()) part(k.clumps[0], tk, topX, th - 2, 1.0, true, false);
            break;
        }
        case 5: {   // a bush: masses on the ground, the main in the middle
            if (k.clumps.empty()) break;
            const SDL_FRect m = k.clumps[0];
            const double kk = tk, mh = m.h * kk;
            for (int i = 0, n = 2 + R(3); i < n; ++i)
                part(pickC(1, 4), kk * U(0.7, 1.0), U(-0.45, 0.45) * m.w * kk, mh * U(0.45, 0.75), 0.8, true, U(0, 1) < 0.5);
            part(m, kk, 0, mh * 0.48, 0.94, true, U(0, 1) < 0.5);
            for (int i = 0, n = 1 + R(3); i < n; ++i)
                part(pickC(1, 4), kk * U(0.55, 0.8), U(-0.5, 0.5) * m.w * kk, mh * U(0.25, 0.45), 1.0, true, U(0, 1) < 0.5);
            break;
        }
        case 6:   // bare: boughs off a forked trunk
            boughs(3 + R(3), 0.55, 0.95, 0.75);
            trunkPart();
            break;
        default: break;
        }
    }
    // LR-185: the wind at a point: the grass's gusts running over the land (0..~0.65) and a slow sway of the thing's own (-1..1)
    void windAt(double x, double y, double ph, double& gust, double& sway, double& dx, double& dy) const {
        const GrassCfg& c = grassCfg;
        const double t = nowMs() / 1000.0, dl = std::max(1e-6, std::hypot(c.dirX, c.dirY));
        dx = c.dirX / dl, dy = c.dirY / dl;
        gust = std::max(0.0, noise2((x - dx * t * c.gustSpeed) / c.gustScale, (y - dy * t * c.gustSpeed) / c.gustScale, 1841u) - 0.35);
        sway = std::sin(t * 6.2832 * treeWind.swayHz + ph);
    }
    // a picture bent by the wind as a strip mesh: its foot (screen y footY) holds, a point h screen px above it moves
    // by lean(h) to the side; crown parts also flutter a little on their own beat
    template <class Lean>
    void drawBent(SDL_Texture* tex, const SDL_FRect& src, const SDL_FRect& dst, bool flip, Uint8 shade, Lean lean) {
        float tw = 1, th = 1;
        SDL_GetTextureSize(tex, &tw, &th);
        static std::vector<SDL_Vertex> vb;
        static std::vector<int> ib;
        vb.clear(), ib.clear();
        const int rows = std::clamp(int(dst.h / 6.0f), 2, 10);
        const float c = shade / 255.0f;
        float u0 = (src.x + 0.01f) / tw, u1 = (src.x + src.w - 0.01f) / tw;
        if (flip) std::swap(u0, u1);
        for (int r = 0; r <= rows; ++r) {
            const float f = float(r) / float(rows), y = dst.y + dst.h * f, v = (src.y + 0.01f + (src.h - 0.02f) * f) / th;
            const float ox = std::round(lean(y));
            vb.push_back({{std::round(dst.x) + ox, std::round(y)}, {c, c, c, 1}, {u0, v}});
            vb.push_back({{std::round(dst.x + dst.w) + ox, std::round(y)}, {c, c, c, 1}, {u1, v}});
            if (r) {
                const int a = 2 * (r - 1);
                for (const int q : {a, a + 1, a + 3, a, a + 3, a + 2}) ib.push_back(q);
            }
        }
        SDL_SetTextureColorMod(tex, 255, 255, 255);
        SDL_RenderGeometry(ren, tex, vb.data(), int(vb.size()), ib.data(), int(ib.size()));
    }
    bool stillPicture(const std::string& n) const {
        for (const auto& s : treeWind.still)
            if (n.find(s) != std::string::npos) return true;
        return false;
    }
    // a drawn picture standing upright (a whole tree, a bush) bent by the wind over its height
    void drawUprightWind(const Sprite& sp, const SDL_FRect& d, bool flip, double wx, double wy, std::uint32_t seed, const std::string& name) {
        if (!treeWind.on || stillPicture(name) || d.h < 6) {
            SDL_RenderTextureRotated(ren, sp.tex, &sp.src, &d, 0.0, nullptr, flip ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
            return;
        }
        double gust, sway, dx, dy;
        windAt(wx, wy, double(seed % 628) / 100.0, gust, sway, dx, dy);
        const float foot = d.y + d.h, pxm = float(v3.tp);   // screen px a metre
        const double hm = d.h / pxm;                         // the picture's height, m
        const double top = (treeWind.sway * sway + treeWind.bend * gust * 2.2) * hm * dx * pxm;   // the top's shift, px
        const double t = nowMs() / 1000.0, ph = double(seed % 97);
        drawBent(sp.tex, sp.src, d, flip, 255, [&](float y) {
            const double v = std::clamp(double(foot - y) / std::max(1.0f, d.h), 0.0, 1.0);
            return float(top * std::pow(v, 1.6) + treeWind.flutter * pxm * v * v * std::sin(t * 6.2832 * treeWind.flutterHz + ph + y * 0.08) * (0.4 + gust * 2));
        });
    }
    // a tree of a kit with its foot at (sx, sy): the whole tree bends with the wind from its foot (trunk and crown
    // together, so the crown stays on its trunk), the crown's clumps also flutter each on its own beat
    void drawTree(const std::string& name, const TreeKit& k, std::uint32_t seed, float sx, float sy, float sc, double wx, double wy, bool snow = false, float scale = 1.0f) {
        SDL_Texture* tt = snow && treeSnowTex ? treeSnowTex : treeTex;
        const float u = sc * scale * float(T / artPpm), foot = sy + sc;
        const double t = nowMs() / 1000.0;
        double gust = 0, sway = 0, dx = 1, dy = 0;
        windAt(wx, wy, double(seed % 628) / 100.0, gust, sway, dx, dy);
        const std::vector<TreePart>& parts = treeParts(name, k, seed);
        float hpx = 1;   // the tree's height on screen
        for (const TreePart& p : parts) hpx = std::max(hpx, (p.y + p.h / 2) * u);
        const float pxm = sc * float(T);   // screen px a metre
        const double kk = std::max(0.3, k.sway / 0.06);   // the kit's own suppleness (a spruce stiffer than a birch)
        const double top = treeWind.on ? (treeWind.sway * sway + treeWind.bend * gust * 2.2) * (hpx / pxm) * dx * pxm * kk : 0.0;
        auto bend = [&](float y) { const double v = std::clamp(double(foot - y) / hpx, 0.0, 1.0); return top * std::pow(v, 1.6); };
        std::uint32_t i = 0;
        for (const TreePart& p : parts) {
            ++i;
            const SDL_FRect dst{std::round(sx + (p.x - p.w / 2) * u), std::round(foot - (p.y + p.h / 2) * u), std::round(p.w * u), std::round(p.h * u)};
            const Uint8 c = Uint8(std::clamp(p.shade, 0.0f, 1.0f) * 255.0f);
            if (!treeWind.on || dst.h < 4) {
                SDL_SetTextureColorMod(tt, c, c, c);
                SDL_RenderTextureRotated(ren, tt, &p.src, &dst, 0.0, nullptr, p.flip ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
                continue;
            }
            const double fl = p.crown ? treeWind.flutter * pxm * kk * (0.4 + gust * 2) : 0.0, ph = double(seed % 97) + i * 1.7;
            drawBent(tt, p.src, dst, p.flip, c, [&](float y) {
                const double v = std::clamp(double(foot - y) / hpx, 0.0, 1.0);
                return float(bend(y) + fl * v * std::sin(t * 6.2832 * treeWind.flutterHz + ph));
            });
        }
    }
    static std::uint32_t seedAt(double x, double y) { return hash2(int(std::floor(x * 8)), int(std::floor(y * 8)), 1855u); }
    bool hasSprite(const std::string& n) const { return kitOf(n) || artSprites.count(n) || sprites.has(n) || d3Has(n); }
    // art pixels of the 16 px/m grid in one pixel of the sprite
    float spK(const Sprite& sp) const {
        if (!sp.tex) return 1.0f;
        if (sp.tex == artTex || sp.tex == artSnowTex) return float(T / artPpm);
        if (d3Atlas.owns(sp.tex) || d3BigAtlas.owns(sp.tex) || d3HugeAtlas.owns(sp.tex)) return float(T / d3Kit->ppm);
        return 1.0f;
    }
    // LR-185: the painted land at a point is snow
    bool snowyAt(double x, double y) const {
        const int gx = int(std::floor(x)), gy = int(std::floor(y)), cx = int(std::floor(double(gx) / CH)), cy = int(std::floor(double(gy) / CH));
        const auto it = paintCells.find((long long)cx * 65536 + cy);
        if (it == paintCells.end()) return false;
        const std::size_t i = std::size_t((gy - cy * CH) * CH + (gx - cx * CH));
        return i < it->second.size() && it->second[i] == 2;
    }
    std::unordered_map<long long, HeightPatch> heights;   // LR-178: by chunk (cx * 65536 + cy)
    bool yawSet = false;
    double hLo = 0, hHi = 0;        // the heights round the camera (for the view ray)
    bool camHSet = false;
    bool camPinned = false;         // a shot's camera (LR_2D_CAM): nothing moves it
    Json BEASTS = Json::object();   // LR-170: beasts2d.json (the bestiary's 48x64-style beasts)
    Json ANIM2D = Json::object();   // LR-183: animals2d.json (codex's animals: 4 sides, walk, graze)
    std::filesystem::file_time_type anim2dTime{};
    std::map<std::string, std::string> UI;
    SpriteSet sprites;
    std::vector<std::pair<std::regex, std::string>> actsRe;
    std::unordered_set<std::string> hidden;
    std::unordered_map<std::string, Chunk> chunks;
    int chunkVersion = 0;
    std::vector<Json> people;
    std::unordered_map<long long, std::size_t> byId;
    std::unordered_map<long long, Vis> vis;
    Json clock = Json::object();
    bool paused = false;
    double tps = 0.05;   // LR-209: sim ticks a second; the server says its own at the first poll
    long long selId = -1, hoverId = -1, me = -1;
    Json selCard;
    Json meCard;                       // LR-137: the led person while another is selected
    Json HUD;                          // content/sprites_2d/hud2d.json
    Json WLOOK = Json::object();       // LR-153: content/sprites_2d/worldmap2d.json
    Json FIGHT;                        // LR-152: content/sprites_2d/combat2d.json
    Json RITES = Json::object();       // LR-171: content/sprites_2d/rites2d.json (rite fx, sway, the woohoo cloud)
    Fight2d fights;                    // LR-152: the combat state (fights played back over the map)
    long long fightSeen = -1;          // the last fight id the state route handed over
    std::set<std::string> folded{"tier.safety", "tier.esteem", "tier.purpose", "tier.spirit", "tier.other"};
    std::string tipText;               // what the pointer is over in the HUD (shown in the bar)
    bool haveHover = false;
    double hoverX = 0, hoverY = 0;
    double camX = 0, camY = 0;
    int zoom = 2;
    bool follow = false, glyphs = false, altDown = false, fullscreen = false;
    std::string roofMode = "auto";
    double lastFrame = 0, lastPoll = -1e9, lastBar = -1e9, lastPollAsk = -1e9;
    long long lastInvite = 0;   // LR-157: the NPC's ask the talk window was opened for
    long long lastOffer = 0;    // LR-274: the NPC's ask (deal, favour, help) the talk window was opened for
    long long worldGen = -1;     // LR-160: the server's world (a new game or a load changes it)
    long long eventSeq = -1;     // LR-160: the shared acts seen
    std::uint64_t dataGen = 0;   // LR-142: the data generation the sprites and the map rules were read at
    bool selectedMe = false;

    // --- LR-177: the culture theme and the HUD v2 ---------------------------------------
    lr::client2d::ThemeBook themes;
    lr::client2d::Theme2d theme0 = lr::client2d::themeFromJson(Json::object());   // the wood, when no theme loads
    const lr::client2d::Theme2d* th = nullptr;
    std::string themeId, themeForce;   // themeForce: LR_2D_THEME (shots)
    std::string themePreview;          // LR-189: a culture tried on the new lineage screen
    Json HV2 = Json::object(), HV2I = Json::object();   // content/ui/hud_v2.json, sprites_2d/hud_v2_icons.json
    std::map<std::string, std::shared_ptr<ui::FontFace>> headFaces;
    bool useV2 = true;   // LR_2D_HUD=v1: the LR-137 column and bar
    bool hudOff = false; // LR-192: LR_2D_HUD=off: no HUD at all (to measure what it costs)
    // LR-192: the frame's parts (ms), summed over the frames since the last report
    double perfMap = 0, perfHud = 0, perfWin = 0, perfAll = 0, perfV2 = 0;
    int perfN = 0;
    Uint64 perfLast = 0;
    void perfAdd(Uint64 a, Uint64 b, Uint64 c2, Uint64 d) {
        const double f = 1000.0 / double(SDL_GetPerformanceFrequency());
        perfMap += double(b - a) * f, perfHud += double(c2 - b) * f, perfWin += double(d - c2) * f;
    }
    void perfFrame() {
        static const bool on = SDL_getenv("LR_2D_PERF") != nullptr;
        static bool told = false;
        if (!told) told = true, std::cout << "perf: " << (on ? "on" : "off") << std::endl;
        if (!on) return;
        const Uint64 now = SDL_GetPerformanceCounter();
        if (perfLast) perfAll += double(now - perfLast) * 1000.0 / double(SDL_GetPerformanceFrequency());
        perfLast = now;
        if (++perfN < 10) return;
        char buf[200];
        std::snprintf(buf, sizeof buf, "perf: frame %.2f ms (%.0f fps), map %.2f, overlay %.2f (hud v2 %.2f), windows %.2f, zoom %d", perfAll / perfN,
                      perfAll > 0 ? 1000.0 * perfN / perfAll : 0.0, perfMap / perfN, perfHud / perfN, perfV2 / perfN, perfWin / perfN, farZoom ? 0 : zoom);
        std::cout << buf << std::endl;
        perfMap = perfHud = perfWin = perfAll = perfV2 = 0;
        perfN = 0;
    }

    // --- leading ------------------------------------------------------------------
    std::vector<std::pair<double, double>> path;
    double lastSteer = 0, lastMove = 0;
    bool haveSteer = false;
    double steerX = 0, steerY = 0;
    double markerX = 0, markerY = 0, markerAt = -1e9;
    std::unordered_set<long long> walls;   // wall lines of the ground storey
    int wallsVersion = -1;
    std::array<Slot, 8> slots{};
    Json checked = Json::array();
    long long barFor = -2;

    // --- interface ------------------------------------------------------------------
    std::string toastText;
    double toastUntil = 0;
    std::unordered_map<long long, Bubble> bubbles;
    std::deque<std::pair<std::string, double>> lines;
    bool menuOpen = false, menuAsk = false;   // menuAsk: LR-177, "Ask..." opened (the acts on the person)
    float menuX = 0, menuY = 0;
    std::string menuTitle;
    long long menuTarget = -1;
    long long menuOwner = 0;   // LR-205: the family a thing of the menu belongs to (0: nobody's)
    Json menuActs = Json::array();
    ui::Input in;
    std::unique_ptr<Screens> screens;
    // LR-356: the main menu at start stands on a picture (content/ui/menu.json), not on the live world behind it:
    // until the player leaves the first menu or a world is made or loaded, the map is not drawn at all
    bool played = false;
    SDL_Texture* menuBg = nullptr;
    SDL_Color menuBgFill{20, 16, 12, 255};
    void loadMenuBg() {
        if (menuBg) SDL_DestroyTexture(menuBg), menuBg = nullptr;
        const auto dir = root / "content/ui";
        const Json j = parseOr(readText(dir / "menu.json"), Json::object());
        if (!j.is_object()) return;
        const std::string fill = j.value("fill", std::string());
        if (fill.size() == 7 && fill[0] == '#') {
            const unsigned v = unsigned(std::strtoul(fill.c_str() + 1, nullptr, 16));
            menuBgFill = SDL_Color{Uint8(v >> 16 & 0xff), Uint8(v >> 8 & 0xff), Uint8(v & 0xff), 255};
        }
        const std::string img = j.value("background", std::string());
        if (img.empty()) return;
        if (SDL_Surface* sf = IMG_Load((dir / img).string().c_str())) {
            menuBg = SDL_CreateTextureFromSurface(ren, sf);
            SDL_DestroySurface(sf);
            if (menuBg) SDL_SetTextureScaleMode(menuBg, SDL_SCALEMODE_LINEAR);
        }
    }
    bool backdropOn() {
        if (played) return false;
        if (!screens || !screens->top()) {
            if (me <= 0) {   // LR-357: no world yet (the window starts without one): the menu again
                if (screens) screens->start();
                return true;
            }
            return !(played = true);   // the first menu left: the world from now on
        }
        return true;
    }
    void drawBackdrop() {
        SDL_SetRenderDrawColor(ren, menuBgFill.r, menuBgFill.g, menuBgFill.b, 255);
        SDL_RenderClear(ren);
        if (!menuBg) return;
        float tw = 1, th = 1;
        SDL_GetTextureSize(menuBg, &tw, &th);
        const float k = std::max(float(W) / tw, float(H) / th);   // covers the screen, the middle kept
        const SDL_FRect d{(float(W) - tw * k) / 2, (float(H) - th * k) / 2, tw * k, th * k};
        SDL_RenderTexture(ren, menuBg, nullptr, &d);
    }
    bool dragging = false;
    bool orbiting = false;   // LR-359: Alt + the middle button: the free camera turns and tilts
    float dragX = 0, dragY = 0;
    double dragCamX = 0, dragCamY = 0;
    bool clickedWorld = false, rclickedWorld = false;
    float clickX = 0, clickY = 0;
    bool shift = false;

    // --- shots (--shot) --------------------------------------------------------------
    std::string shotPath;
    double shotAfter = 6.0;
    int selectIndex = -1;
    std::string focusSp;   // LR-183: LR_2D_FOCUS_SP, a beast kind for a shot

    // ======================================================================
    std::string L(const std::string& k, const std::map<std::string, std::string>& args = {}) const override {
        const auto it = UI.find(k);
        std::string s = it == UI.end() ? k : it->second;
        for (const auto& [a, v] : args) {
            const std::string tag = "{" + a + "}";
            for (std::size_t p = s.find(tag); p != std::string::npos; p = s.find(tag, p + v.size())) s.replace(p, tag.size(), v);
        }
        return s;
    }
    Json get(const std::string& path) override {
        int code = 0;
        const std::string b = host->call("GET", path, "", &code);
        return code == 200 ? parseOr(b, Json()) : Json();
    }
    Json post(const std::string& path, const Json& body) override {
        int code = 0;
        const std::string b = host->call("POST", path, body.dump(), &code);
        return code == 200 ? parseOr(b, Json()) : Json();
    }
    Json cmd(const Json& body) override { return post("/api/cmd", body); }
    // LR-196: the map's chunks, the state's poll and the bar's check go to the world from a thread of their own:
    // a call waits for the sim's step (the world is the step's while it runs) and a chunk's answer is a big
    // JSON to make and to read, so on the frame's thread they were the stalls of a walk. The answers come
    // back to the frame's thread (takeCalls) and are used there; a new world drops the ones still on the way.
    struct Call {
        std::string method, path, body;
        std::function<void(int, std::string&, Json&)> done;
        bool parse = true;
        int epoch = 0;
        int code = 0;
        std::string out;
        Json j;
    };
    std::mutex callMu;
    std::condition_variable callCv;
    std::deque<Call> callTodo, callDone;
    std::thread caller;
    bool callStop = false;
    int callEpoch = 0;
    void callAsync(const std::string& method, const std::string& path, const std::string& body, std::function<void(int, std::string&, Json&)> done,
                   bool parse = true) {
        if (!caller.joinable()) {   // no thread (stopped): as before, at once
            Call c{method, path, body, std::move(done), parse};
            c.out = host->call(method, path, body, &c.code);
            if (parse && c.code == 200) c.j = parseOr(c.out, Json());
            c.done(c.code, c.out, c.j);
            return;
        }
        std::lock_guard<std::mutex> lk(callMu);
        callTodo.push_back(Call{method, path, body, std::move(done), parse, callEpoch});
        callCv.notify_one();
    }
    void startCaller() {
        if (caller.joinable() || SDL_getenv("LR_2D_SYNC_CALLS")) return;
        callStop = false;
        caller = std::thread([this] {
            for (;;) {
                Call c;
                {
                    std::unique_lock<std::mutex> lk(callMu);
                    callCv.wait(lk, [&] { return callStop || !callTodo.empty(); });
                    if (callStop) return;
                    c = std::move(callTodo.front());
                    callTodo.pop_front();
                }
                try {
                    c.out = host->call(c.method, c.path, c.body, &c.code);
                    if (c.parse && c.code == 200) c.j = parseOr(c.out, Json());
                } catch (const std::exception& e) {
                    c.code = 0, c.out = e.what();
                }
                std::lock_guard<std::mutex> lk(callMu);
                callDone.push_back(std::move(c));
            }
        });
    }
    void stopCaller() {
        if (!caller.joinable()) return;
        {
            std::lock_guard<std::mutex> lk(callMu);
            callStop = true;
            callTodo.clear();
        }
        callCv.notify_all();
        caller.join();
        callDone.clear();
    }
    void takeCalls() {
        std::deque<Call> got;
        {
            std::lock_guard<std::mutex> lk(callMu);
            got.swap(callDone);
        }
        for (Call& c : got)
            if (c.epoch == callEpoch) c.done(c.code, c.out, c.j);
    }
    void toast(const std::string& t) override {
        if (t.empty()) return;
        toastText = t;
        toastUntil = nowMs() + 3200;
    }
    void getAsync(const std::string& path, std::function<void(const Json&)> done) override {
        callAsync("GET", path, "", [done = std::move(done)](int code, std::string&, Json& j) { done(code == 200 ? j : Json()); });
    }
    void cmdAsync(const Json& body) override {
        callAsync("POST", "/api/cmd", body.dump(), [this](int code, std::string&, Json& r) {
            if (code != 200) return;
            const std::string res = str(r, "result");
            if (!res.empty() && res != "ok") toast(str(r, "text").empty() ? res : str(r, "text"));
        });
    }
    void cmdToast(const Json& body) override {
        const Json r = cmd(body);
        const std::string res = str(r, "result");
        if (!res.empty() && res != "ok") toast(str(r, "text").empty() ? res : str(r, "text"));
    }

    // --- what the screens use (ctx2d.hpp) ----------------------------------------------
    ui::Ui& gui() override { return ui; }
    ui::Input& input() override { return in; }
    float u() const override { return U; }
    float screenW() const override { return float(W); }
    float screenH() const override { return float(H); }
    std::string fit(const std::string& s, float width, float px) const override {
        std::string r = ui.fit(s, width, fs(px));
        // LR-205: the layout check counts the texts cut short with "…" per view (the cut ones listed)
        if (lay.record && !lay.scope.empty() && r != s) {
            auto& c = lay.cuts[lay.scope + " " + std::to_string(W) + "x" + std::to_string(H)];
            if (c.insert(s.substr(0, 40)).second && SDL_getenv("LR_2D_LAYOUT_CUTS")) std::cout << "layout cut: " << lay.scope << ": \"" << s.substr(0, 60) << "\"" << std::endl;
        }
        return r;
    }
    std::string fitHead(const std::string& s, float width, float px) const override { return ui.fit(s, width, fs(px), true); }
    bool spriteAt(const std::string& name, const Json& recolour, float x, float y, float size, float alpha) override {
        const Sprite sp = sprite(name, recolour);
        if (!sp) return false;
        blit(sp, x, y, size, size, alpha);
        return true;
    }
    void pawn(const Json& p, char side, float x, float y, float size) override {   // AL-136
        if (FigureSpec fig; figureSpec(p, fig)) {   // LR-165: the whole figure in the square
            blit(figureSprite(fig, side, PawnPose{}), x, y, size, size);
            return;
        }
        blit(pawnSprite(pawnSpec(p), side, 0), x, y, size, size);
    }
    void face(long long id, const std::string& name, float x, float y, float size) override {
        if (const Json* p = person(id)) {
            portrait(*p, x, y, size);
            return;
        }
        fill(x, y, size, size, kLeatherD);
        frame(x, y, size, size, kBronze, 1);
        std::size_t at = 0;
        ui::nextCodepoint(name, at);
        textC(x + size / 2, y + size / 2 - textH(size * 0.5f) / 2, name.substr(0, at), kGold, size * 0.5f);
    }
    const Json& statics() const override { return ST; }
    const Json& map2d() const override { return MAP; }
    const Json& craftLook() const override { return LOOK; }
    void refreshMap() override {
        for (auto& [k, c] : chunks) c.at = 0;
    }
    const Json& resources() const override { return RES; }
    const Json& worldLook() const override { return WLOOK; }
    void walkTo(double x, double y) override {
        if (me < 0 || !vis.count(me)) return;
        rebuildWalls();
        std::vector<std::pair<double, double>> found;
        if (findPath(vis[me].x, vis[me].y, x, y, found)) {
            path = found;
            markerX = std::floor(x) + 0.5, markerY = std::floor(y) + 0.5, markerAt = nowMs();
        } else toast(L("ui2d.no_way"));
    }
    const std::vector<Json>& peopleList() const override { return people; }
    long long meId() const override { return me; }
    long long selected() const override { return selId; }
    void lookAt(double x, double y) override {
        camX = x;
        camY = y;
        follow = lr::client2d::cameraFollowAfter(follow, lr::client2d::CamEvent::LookAt, true);
    }
    void setFollow(bool on) override { follow = on && followStart; }   // LR-205: the player may keep the camera free
    // LR-195: the normal speed of time (content/ui/hud_v2.json normal_tps): the hero's pace is 1 there
    double normalTps() const { return HV2.value("normal_tps", 0.05); }
    void refresh() override { poll(); }
    bool isPaused() const override { return paused; }
    void setPaused(bool on) override {
        paused = on;
        cmdAsync({{"op", "pause"}, {"on", on}});   // LR-236: the frame does not wait for the step
    }
    double camAtX() const override { return camX; }
    double camAtY() const override { return camY; }
    int zoomLevel() const override { return zoom; }
    void quitGame() override { post("/api/quit", {{"autosave", true}}); }
    // LR-160: multiplayer
    std::string remoteAddr() const override { return host ? host->remote : std::string(); }
    bool connectTo(const std::string& addr) override { return host && host->connect && host->connect(addr); }
    void menuPause(bool on) override { cmdAsync({{"op", "pause"}, {"on", on}, {"menu", true}}); }
    // a new world in play: the map, the people, the camera start over
    void worldChanged(const Json& view) override {
        played = true;   // LR-356
        ++callEpoch;   // LR-196: the answers on the way are the old world's
        waitPaintJobs();
        chunkAsked.clear(), pollAsked = barAsked = false;
        for (auto& [k, c] : chunks)
            if (c.tex) SDL_DestroyTexture(c.tex);
        chunks.clear();
        ++chunkVersion;
        people.clear();
        byId.clear();
        vis.clear();
        bubbles.clear();
        lines.clear();
        path.clear();
        fights.clear();
        fightSeen = -1;
        selId = me = -1;
        selCard = Json();
        selectedMe = false;
        menuOpen = false;
        barFor = -2;
        UI.clear();
        actsRe.clear();
        hidden.clear();
        camX = camY = 0;
        hudV2Reset();   // LR-177
        loadStatic();
        if (view.is_object() && view.contains("x") && view["x"].is_number()) {
            camX = view["x"].get<double>();
            camY = view.value("y", camY);
        }
        if (view.is_object() && view.contains("zoom") && view["zoom"].is_number()) zoom = std::clamp(view["zoom"].get<int>(), 1, 3);
        poll();
    }

    // --- view math ---------------------------------------------------------------------
    float mapW() const override { return float(W) - (useV2 ? 0 : sideW()); }   // LR-177: v2 floats over the whole map
    float mapH() const override { return float(H) - (useV2 ? 0 : barH()); }
    float sideW() const { return std::round(300 * U); }
    float barH() const { return std::round(32 * U); }
    double dpr() const { return std::max(1.0, std::round(double(U))); }
    bool farZoom = false;   // LR-179: the far view (half a pixel a sprite's pixel): mountains whole
    double scale() const { return (farZoom && zoom == 1 ? 0.5 : double(zoom)) * dpr(); }
    void zoomBy(int d) {
        if (d < 0 && zoom == 1) farZoom = true;
        else if (d > 0 && farZoom) farZoom = false;
        else zoom = std::clamp(zoom + d, 1, 3);
        if (zoom != 1) farZoom = false;
    }
    double tilePx() const override { return T * scale(); }
    // LR-178: the 3D view is on (never in the glyph mode, never on a flat world)
    bool use3d() const { return v3.enabled && !glyphs && !heights.empty(); }
    // the relief's height at a world point from the chunks' corner heights (bilinear);
    // a point no chunk has yet takes the camera's height
    double groundH(double wx, double wy) const {
        const int cx = int(std::floor(wx / CH)), cy = int(std::floor(wy / CH));
        const auto it = heights.find((long long)cx * 65536 + cy);
        if (it == heights.end()) return v3.camH;
        const HeightPatch& hp = it->second;
        const double fx = std::clamp(wx - hp.x0, 0.0, double(hp.w) - 1e-6), fy = std::clamp(wy - hp.y0, 0.0, double(hp.h) - 1e-6);
        const int x = int(fx), y = int(fy);
        const double tx = fx - x, ty = fy - y;
        const double a = hp.at(x, y) + (hp.at(x + 1, y) - hp.at(x, y)) * tx, b = hp.at(x, y + 1) + (hp.at(x + 1, y + 1) - hp.at(x, y + 1)) * tx;
        return a + (b - a) * ty;
    }
    void toScreen(double wx, double wy, float& sx, float& sy) const override {
        if (use3d()) {
            v3.project(wx, wy, std::isnan(underDrawZ) ? groundH(wx, wy) : underDrawZ, sx, sy);   // LR-311: under the ground, its floor
            sx = std::round(sx), sy = std::round(sy);
            return;
        }
        sx = float(std::round((wx - camX) * tilePx() + mapW() / 2));
        sy = float(std::round((wy - camY) * tilePx() + mapH() / 2));
    }
    void toWorld(double sx, double sy, double& wx, double& wy) const override {
        if (use3d()) {
            v3.unproject(sx, sy, hLo, hHi, [this](double x, double y) { return groundH(x, y); }, wx, wy);
            return;
        }
        wx = (sx - mapW() / 2) / tilePx() + camX;
        wy = (sy - mapH() / 2) / tilePx() + camY;
    }
    // the world box the map area shows (with a margin): the screen corners at the lowest and
    // the highest ground round the camera
    void viewBox(double margin, double& x0, double& y0, double& x1, double& y1) const {
        if (!use3d()) {
            toWorld(-margin * tilePx(), -margin * tilePx(), x0, y0);
            toWorld(mapW() + margin * tilePx(), mapH() + margin * tilePx(), x1, y1);
            return;
        }
        x0 = y0 = 1e18, x1 = y1 = -1e18;
        const double m = margin * tilePx();
        for (const double h : {hLo - 2, hHi + 2})
            for (const auto& [sx, sy] : {std::pair<double, double>{-m, -m}, {mapW() + m, -m}, {-m, mapH() + m}, {mapW() + m, mapH() + m}}) {
                double wx, wy;
                v3.unprojectAt(sx, sy, h, wx, wy);
                x0 = std::min(x0, wx), y0 = std::min(y0, wy), x1 = std::max(x1, wx), y1 = std::max(y1, wy);
            }
    }
    // once a frame before drawing the map: the camera's ground and the heights round it
    void frame3d(double dt) {
        if (v3.step(dt)) { /* turning */ }
        if (v3.freeCam && use3d() && !ui.typing()) {   // LR-359: the free camera's held keys
            const bool* ks = SDL_GetKeyboardState(nullptr);
            const int turnDir = int(ks[SDL_SCANCODE_PERIOD]) - int(ks[SDL_SCANCODE_COMMA]);
            const int tiltDir = int(ks[SDL_SCANCODE_PAGEUP]) - int(ks[SDL_SCANCODE_PAGEDOWN]);
            if (turnDir || tiltDir) v3.freeHold(turnDir, tiltDir, dt);
        }
        if (heights.empty()) return;
        const double want = [&] {
            const auto it = heights.find((long long)int(std::floor(camX / CH)) * 65536 + int(std::floor(camY / CH)));
            if (const double uz = meUnderZ(); !std::isnan(uz)) return uz;   // LR-311: the led person under the ground
            return it == heights.end() ? v3.camH : groundH(camX, camY);
        }();
        v3.camH = camHSet ? v3.camH + (want - v3.camH) * std::min(1.0, dt * 5) : want;
        camHSet = true;
        v3.setFrame(camX, camY, v3.camH, tilePx(), mapW() / 2, mapH() / 2);
        double lo = 1e9, hi = -1e9;
        const int ccx = int(std::floor(camX / CH)), ccy = int(std::floor(camY / CH));
        for (int dy = -2; dy <= 2; ++dy)
            for (int dx = -2; dx <= 2; ++dx) {
                const auto it = heights.find((long long)(ccx + dx) * 65536 + (ccy + dy));
                if (it == heights.end()) continue;
                for (const float h : it->second.v) lo = std::min(lo, double(h)), hi = std::max(hi, double(h));
            }
        if (lo > hi) lo = hi = v3.camH;
        hLo = lo, hHi = hi;
    }
    const Json* person(long long id) const override {
        const auto it = byId.find(id);
        return it == byId.end() ? nullptr : &people[it->second];
    }

    // --- drawing primitives --------------------------------------------------------------
    void fill(float x, float y, float w, float h, const ui::Colour& c) override {
        if (lay.on && c.a > 0.02f) layCheck({x, y, w, h}, "", false);
        SDL_SetRenderDrawColorFloat(ren, c.r, c.g, c.b, c.a);
        const SDL_FRect r{x, y, w, h};
        SDL_RenderFillRect(ren, &r);
        ui.ink({x, y, w, h});
    }
    void tris(const std::vector<SDL_Vertex>& v) override {
        if (v.size() < 3) return;
        SDL_RenderGeometry(ren, nullptr, v.data(), int(v.size() / 3 * 3), nullptr, 0);
        float x0 = v[0].position.x, y0 = v[0].position.y, x1 = x0, y1 = y0;
        for (const auto& p : v) {
            x0 = std::min(x0, p.position.x), y0 = std::min(y0, p.position.y);
            x1 = std::max(x1, p.position.x), y1 = std::max(y1, p.position.y);
        }
        if (lay.on) layCheck({x0, y0, x1 - x0, y1 - y0}, "", false);
        ui.ink({x0, y0, x1 - x0, y1 - y0});
    }
    void frame(float x, float y, float w, float h, const ui::Colour& c, float t) override {
        fill(x, y, w, t, c);
        fill(x, y + h - t, w, t, c);
        fill(x, y, t, h, c);
        fill(x + w - t, y, t, h, c);
    }
    void ellipse(float cx, float cy, float rx, float ry, const ui::Colour& c) {
        SDL_SetRenderDrawColorFloat(ren, c.r, c.g, c.b, c.a);
        for (int dy = int(-ry); dy <= int(ry); ++dy) {
            const float k = 1.0f - float(dy * dy) / (ry * ry);
            if (k < 0) continue;
            const float hw = rx * std::sqrt(k);
            const SDL_FRect r{cx - hw, cy + float(dy), hw * 2, 1};
            SDL_RenderFillRect(ren, &r);
        }
    }
    void ring(float cx, float cy, float rx, float ry, float t, const ui::Colour& c) {
        SDL_SetRenderDrawColorFloat(ren, c.r, c.g, c.b, c.a);
        const int n = 64;
        for (int i = 0; i < n; ++i) {
            const double a = i * 2 * 3.14159265358979 / n;
            const SDL_FRect r{float(cx + rx * std::cos(a) - t / 2), float(cy + ry * std::sin(a) - t / 2), t, t};
            SDL_RenderFillRect(ren, &r);
        }
    }
    // LR-137: the pixel skin. One art pixel is px() screen pixels (2 at 1080p): frames,
    // bevels, gauges and the 9x9 icons of hud2d.json are drawn on that grid.
    float px() const { return std::max(1.0f, std::round(2 * U)); }
    // specks of darker and lighter wood, fixed to the screen grid so they do not crawl
    void grain(const ui::Rect& r) {
        const float p = px(), cell = 8 * p;
        static const ui::Colour dark = hexc("#2c1a0f"), light = hexc("#46301e");
        for (float y = std::floor(r.y / cell) * cell; y < r.bottom(); y += cell)
            for (float x = std::floor(r.x / cell) * cell; x < r.right(); x += cell) {
                unsigned h = unsigned(int(x / p)) * 73856093u ^ unsigned(int(y / p)) * 19349663u;
                h ^= h >> 13;
                h *= 0x5bd1e995u;
                h ^= h >> 15;
                const float gx = x + float(h % 7) * p, gy = y + float((h >> 4) % 7) * p, gw = float(1 + (h >> 8) % 3) * p;
                if (gx < r.x || gy < r.y || gx + gw > r.right() || gy + p > r.bottom()) continue;
                fill(gx, gy, gw, p, (h >> 11) & 1 ? dark : light);
            }
    }
    // a carved frame: an outline, a bronze bevel lit from the top left, a dark seam, grained walnut
    void carved(const ui::Rect& r) override {
        if (th) {   // LR-177: the culture theme's frame
            panel(r);
            return;
        }
        const float p = px();
        fill(r.x, r.y, r.w, r.h, kOut);
        fill(r.x + p, r.y + p, r.w - 2 * p, r.h - 2 * p, kBronze);
        fill(r.x + p, r.y + p, r.w - 2 * p, p, kBronzeL);
        fill(r.x + p, r.y + p, p, r.h - 2 * p, kBronzeL);
        fill(r.x + 2 * p, r.y + 2 * p, r.w - 4 * p, r.h - 4 * p, kOut);
        fill(r.x + 3 * p, r.y + 3 * p, r.w - 6 * p, r.h - 6 * p, kWalnut);
        grain({r.x + 3 * p, r.y + 3 * p, r.w - 6 * p, r.h - 6 * p});
        ui.claim(r);
    }
    float rim() const { return 3 * px(); }   // how thick carved() is
    // a small plate (party frames, slots): an outline, leather with a one-pixel bevel
    float pixel() const override { return px(); }
    const Json& hud() const override { return HUD; }
    void plate(const ui::Rect& r, bool lit = false) override {
        const float p = px();
        fill(r.x, r.y, r.w, r.h, lit ? kGold : kOut);
        fill(r.x + p, r.y + p, r.w - 2 * p, r.h - 2 * p, kLeather);
        fill(r.x + p, r.y + p, r.w - 2 * p, p, kBronze.withAlpha(0.7f));
        fill(r.x + p, r.y + p, p, r.h - 2 * p, kBronze.withAlpha(0.7f));
        fill(r.x + 2 * p, r.y + 2 * p, r.w - 3 * p, r.h - 3 * p, kLeather);
        ui.claim(r);
    }
    // a sunk well (portraits, icon slots, fold rows): dark, shadowed at the top left
    void well(const ui::Rect& r) override {
        const float p = px();
        fill(r.x, r.y, r.w, r.h, kOut);
        fill(r.x + p, r.y + p, r.w - 2 * p, r.h - 2 * p, kLeatherD);
        fill(r.x + p, r.y + r.h - 2 * p, r.w - 2 * p, p, kLeather);
        fill(r.x + r.w - 2 * p, r.y + p, p, r.h - 2 * p, kLeather);
    }
    void parchBox(const ui::Rect& r) override {
        const float p = px();
        static const ui::Colour rimC = hexc("#c8b488");
        fill(r.x - p, r.y - p, r.w + 2 * p, r.h + 2 * p, kOut);
        fill(r.x, r.y, r.w, r.h, rimC);
        fill(r.x + p, r.y + p, r.w - 2 * p, r.h - 2 * p, kParch);
    }
    // a text scale for a size in pixels; LR-199: never below the smallest text (hud_v2.json ui.min_text_px)
    float fs(float px) const { return std::max(px, minTextPx) / (bodyPx * U); }
    void loadBodyFont() {
        auto f = ui::FontFace::load(root / "assets/fonts" / bodyFontFile);
        pixelFont = f && bodyGrid > 0;
        if (!f) f = ui::FontFace::load(root / "assets/fonts/Tiny5-Regular.ttf"), pixelFont = f != nullptr, bodyGrid = 8;
        if (!f) f = ui::FontFace::load(root / "assets/fonts/Kurale-Regular.ttf"), pixelFont = false;
        if (!f) return;
        if (fontBold == fontFace || !fontBold) fontBold = f;
        fontFace = f;
        themeId.clear();   // the culture's heading face again on the next frame
    }
    void text(float x, float y, const std::string& s, const ui::Colour& c, float px, bool shadow = false) override {
        if (lay.on && !s.empty()) layCheck({x, y, textW(s, px), textH(px)}, s, true);
        if (shadow) ui.text(x + std::max(1.0f, U), y + std::max(1.0f, U), s, ui::Colour(0, 0, 0, c.a), fs(px));
        ui.text(x, y, s, c, fs(px));
    }
    float textW(const std::string& s, float px) const override { return ui.textWidth(s, fs(px)); }
    float textH(float px) const override { return ui.textHeight(fs(px)); }
    void textC(float cx, float y, const std::string& s, const ui::Colour& c, float px, bool shadow = false) override {
        text(cx - textW(s, px) / 2, y, s, c, px, shadow);
    }
    // a gauge in pips: an outline, segments of four art pixels, the filled ones with a
    // darker lower edge. A gauge narrower than two pips is one plain bar.
    void gauge(const ui::Rect& r, double v, const ui::Colour& c) override {
        const float p = px();
        const float h = std::max(r.h, 4 * p);
        const ui::Rect b{std::round(r.x), std::round(r.y + (r.h - h) / 2), std::round(r.w), std::round(h)};
        fill(b.x, b.y, b.w, b.h, kOut);
        const float iw = b.w - 2 * p, ih = b.h - 2 * p;
        if (iw <= 0 || ih <= 0) return;
        fill(b.x + p, b.y + p, iw, ih, kLeatherD);
        const int n = std::max(1, int(std::lround(iw / (4 * p))));
        const float seg = iw / float(n);
        const double vv = std::clamp(v, 0.0, 1.0);
        const int on = n >= 2 ? int(std::lround(vv * n)) : 0;
        const float fw = n >= 2 ? seg * float(on) : float(iw * vv);
        if (fw > 0) {
            fill(b.x + p, b.y + p, fw, ih, c);
            fill(b.x + p, b.y + p + ih - p, fw, p, ui::Colour(c.r * 0.6f, c.g * 0.6f, c.b * 0.6f, c.a));
            fill(b.x + p, b.y + p, fw, p, ui::Colour(std::min(1.0f, c.r * 1.25f), std::min(1.0f, c.g * 1.25f), std::min(1.0f, c.b * 1.25f), c.a));
        }
        if (n >= 2)
            for (int i = 1; i < n; ++i) fill(std::round(b.x + p + seg * float(i)) - p / 2, b.y + p, p, ih, kOut);
    }
    // a gauge of `n` pips at (x, y); its width
    float pips(float x, float y, int n, double v, const ui::Colour& c) override {
        const float p = px(), w = float(n) * 4 * p + 2 * p;
        gauge({x, y, w, 5 * p}, v, c);   // 5 art pixels: the bevels leave a lit middle
        return w;
    }
    // a hud2d.json icon (9x9 art pixels) at (x, y)
    float iconSize() const override { return 9 * px(); }
    void icon(const std::string& name, float x, float y, float size = 0) override {
        if (name.empty()) return;
        const float s = size > 0 ? size : iconSize();
        blit(sprite(name), std::round(x), std::round(y), s, s);
    }

    // --- pictures ------------------------------------------------------------------------
    Sprite sprite(const std::string& name, const Json& recolour = Json()) {
        if (const TreeKit* k = kitOf(name)) return Sprite{artTex, k->mass()};   // its size and shadow: the crown's mass
        if (const auto a = artSprites.find(name); a != artSprites.end()) return Sprite{artTex, a->second};
        if (name.rfind("p3:", 0) == 0) return d3Sprite(name);   // LR-265
        std::string k = "s:" + name;
        std::map<char, char> rc;
        if (recolour.is_object())
            for (const auto& [a, b] : recolour.items())
                if (!a.empty() && b.is_string() && !b.get<std::string>().empty()) {
                    rc[a[0]] = b.get<std::string>()[0];
                    k += "|" + a + b.get<std::string>();
                }
        if (const Sprite* s = atlas.find(k)) return *s;
        if (const Sprite* s = bigAtlas.find(k)) return *s;
        const Pixels px = sprites.get(name, rc);
        return px.size > kCell - 2 ? bigAtlas.put(k, px) : atlas.put(k, px);   // LR-179: up to 96 px upright
    }
    // LR-179: the upright sprite of a sim's thing in the 3D view (nature2d.json "tall"), by its id
    const std::string* tallSprite(const std::string& type, long long id, double x, double y) const {
        if (!tallOfSet.empty())
            if (const auto s = tallOfSet.find(setAt(x, y)); s != tallOfSet.end())
                if (const auto t = s->second.find(type); t != s->second.end() && !t->second.empty())
                    return &t->second[std::size_t(std::llabs(id)) % t->second.size()];
        const auto it = tallOf.find(type);
        if (it == tallOf.end() || it->second.empty()) return nullptr;
        return &it->second[std::size_t(std::llabs(id)) % it->second.size()];
    }
    // an upright sprite standing with the middle of its bottom row at (sx, sy), in its natural size
    SDL_FRect uprightRect(const Sprite& sp, float sx, float sy, float sc) const {
        const float k = sc * spK(sp);
        return {sx - sp.src.w * k / 2, sy - sp.src.h * k + sc, sp.src.w * k, sp.src.h * k};
    }
    Sprite pawnSprite(const PawnSpec& spec, char side, int bob) {
        PawnPose pose;
        pose.bob = bob;
        return pawnSprite(spec, side, pose);
    }
    Sprite pawnSprite(const PawnSpec& spec, char side, const PawnPose& pose) {
        PawnPose still = pose;   // LR-233: the named moves are LPC's only
        still.act.clear(), still.frame = 0;
        const std::string k = "p:" + spec.key() + side + still.key();
        if (const Sprite* s = atlas.find(k)) return *s;
        return atlas.put(k, pawnPixels(spec, side, still));
    }
    // LR-139: the frame of the pawn's walk, work or idle breath now
    PawnPose poseOf(const Json& p, const Vis& v) const {
        PawnPose pose = pawnPose(v.moving, v.walked, str(p, "st") == "Work", nowMs(), ident(p, "id"));
        // LR-233: at work an LPC person plays the act's own move (lpc2d.json work_moves: praying casts, hunting shoots)
        if (pose.work)
            if (const std::string mv = lpcWorkMove(str(p, "ia")); !mv.empty()) {
                const double ms = std::max(200.0, lpcData().value("work_move_ms", 1100.0));
                const double u = std::fmod(nowMs() / ms + double(ident(p, "id") % 7) / 7.0, 1.0);
                pose.act = mv, pose.frame = lpcMoveFrame(mv, u, 0.5);
            }
        return pose;
    }
    // LR-139: a person's height against the kind's: each one a little taller or shorter
    static float heightK(const Json& p) {
        const std::uint32_t h = idHash(num(p, "id"), 11);
        return 0.94f + float(h % 13) * 0.01f;
    }
    // LR-183: an animal of animals2d.json (codex's sheets in content/sprites_2d: rows N W S E, columns
    // stand, walk 1..4, graze), `n` x `n` art pixels, its feet on row `foot`; empty: none
    std::map<std::string, std::shared_ptr<Pixels>> animImg;   // sheet file -> the whole sheet (size: width; rows follow)
    Sprite animalArt(const std::string& sp, char face, int col, int& n, int& foot) {
        static const Json none = Json::object();
        const Json& all = ANIM2D.contains("animals") && ANIM2D["animals"].is_object() ? ANIM2D["animals"] : none;
        const Json& alias = ANIM2D.contains("alias") && ANIM2D["alias"].is_object() ? ANIM2D["alias"] : none;
        const std::string kind = all.contains(sp) ? sp : alias.contains(sp) && alias[sp].is_string() ? alias[sp].get<std::string>() : sp;
        if (sp.empty() || !all.contains(kind)) return Sprite{};
        const Json& a = all[kind];
        n = int(num(a, "frame", 64)), foot = int(num(a, "foot", n - 2));
        const int cols = int(num(a, "cols", 6));
        const Json& rows = ANIM2D.value("rows", Json::object());
        const int row = int(rows.value(std::string(1, face), 2));
        col = std::clamp(col, 0, cols - 1);
        const std::string k = "an:" + sp + face + std::to_string(col);
        if (const Sprite* s = bigAtlas.find(k)) return *s;
        const std::string file = str(a, "file");
        auto it = animImg.find(file);
        if (it == animImg.end()) {
            std::shared_ptr<Pixels> sheet;
            if (SDL_Surface* sf = IMG_Load((root / "content/sprites_2d" / file).string().c_str())) {
                if (SDL_Surface* c = SDL_ConvertSurface(sf, SDL_PIXELFORMAT_ARGB8888)) {
                    sheet = std::make_shared<Pixels>();
                    sheet->size = c->w;
                    sheet->px.resize(std::size_t(c->w) * std::size_t(c->h));
                    for (int y = 0; y < c->h; ++y)
                        std::memcpy(sheet->px.data() + std::size_t(y) * std::size_t(c->w), static_cast<const unsigned char*>(c->pixels) + std::size_t(y) * std::size_t(c->pitch), std::size_t(c->w) * 4);
                    SDL_DestroySurface(c);
                }
                SDL_DestroySurface(sf);
            }
            it = animImg.emplace(file, sheet).first;
        }
        const Pixels* sh = it->second.get();
        if (!sh || sh->size < (col + 1) * n || int(sh->px.size()) < (row + 1) * n * sh->size) return Sprite{};
        Pixels px;
        px.size = n;
        px.px.resize(std::size_t(n) * std::size_t(n));
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) px.px[std::size_t(y) * n + x] = sh->px[std::size_t(row * n + y) * sh->size + col * n + x];
        return bigAtlas.put(k, px);
    }
    // the column of the animal's sheet: the walk while moving, else mostly standing with a graze now and then
    static int animalCol(const Json& p, const Vis& v, double ms) {
        if (v.moving) return 1 + (int(std::floor(v.walked * 2.0)) & 3);
        const double s = ms / 1000.0 + double(idHash(num(p, "id"), 5) % 1000) / 100.0;
        return std::fmod(s, 9.0) < 4.0 ? 5 : 0;
    }
    // the square it is drawn into: the feet at (sx, sy + sc), at the people's scale
    SDL_FRect animalRect(int n, int foot, float sx, float sy, float sc) const {
        const float u = sc * float(figureData().value("world_px_per_art_px", 1.0 / 3.0)), w = float(n) * u;
        return {sx - w / 2, sy + sc - float(foot + 1) * u, w, w};
    }
    // LR-170: a beast of beasts2d.json, `n` x `n` art pixels with the feet on the last row; empty: none
    Sprite beastArt(const std::string& sp, char face, int& n) {
        const Json& all = BEASTS.contains("beasts") && BEASTS["beasts"].is_object() ? BEASTS["beasts"] : BEASTS;
        if (sp.empty() || !all.contains(sp)) return Sprite{};
        const std::string k = std::string("ba:") + sp + face;
        if (const Sprite* s = bigAtlas.find(k); s && beastN.count(k)) {
            n = beastN[k];
            return *s;
        }
        const Pixels px = beastArtPixels(all[sp], face);
        n = beastN[k] = px.size;
        return bigAtlas.put(k, px);
    }
    std::map<std::string, int> beastN;
    // the square a beast of beasts2d.json is drawn into, its feet at (sx, sy + sc), at the people's scale
    SDL_FRect beastArtRect(int n, float sx, float sy, float sc) const {
        const float u = sc * float(figureData().value("world_px_per_art_px", 1.0 / 3.0)), w = float(n) * u;
        return {sx - w / 2, sy + sc - w, w, w};
    }
    Sprite beastSprite(const std::string& sp, char face) {
        const std::string k = std::string("b:") + sp + face;
        if (const Sprite* s = atlas.find(k)) return *s;
        return atlas.put(k, beastPixels(sp, face));
    }
    // LR-159: a mount or a vehicle as data (content/sprites_2d/transport2d.json: tr_<kind>, facing
    // east, tr_<kind>_1 the other step of the walk), N x N; mirrored for the west. Empty: none.
    std::map<std::string, int> trSize;
    Sprite trSprite(const std::string& sp, char face, int frame, int& n) {
        std::string name = "tr_" + sp + (frame ? "_1" : "");
        if (!sprites.has(name)) name = "tr_" + sp;
        if (!sprites.has(name)) return Sprite{};
        const std::string k = "t:" + name + face;
        if (const Sprite* s = atlas.find(k); s && trSize.count(name)) {
            n = trSize[name];
            return *s;
        }
        Pixels px = sprites.get(name);
        n = trSize[name] = px.size;
        if (face == 'W')
            for (int y = 0; y < px.size; ++y)
                std::reverse(px.px.begin() + std::ptrdiff_t(y * px.size), px.px.begin() + std::ptrdiff_t((y + 1) * px.size));
        return atlas.put(k, px);
    }
    // the side a mount or a vehicle shows: its walk's east or west, else the sim's facing
    static char trFace(const Json& p, const Vis& v) {
        if (v.face == 'E' || v.face == 'W') return v.face;
        return num(p, "fx", 1) < 0 ? 'W' : 'E';
    }
    static int trFrame(const Vis& v) { return v.moving ? (int(std::floor(v.walked * 1.5)) & 1) : 0; }
    // draws the beast or vehicle `sp` with its feet / wheels at (sx, sy); false: no such sprite
    bool drawTr(const std::string& sp, char face, int frame, float sx, float sy, float sc, double id = 0) {
        int n = 16;
        const Sprite t = trSprite(sp, face, frame, n);
        if (!t) return drawVessel(sp, face, sx, sy, sc, id);
        blit(t, sx - float(n) / 2 * sc, sy - float(n - 3) * sc, float(n) * sc, float(n) * sc);
        return true;
    }
    // LR-335: a vessel with no drawn sprite is a decor3d kind (decor3d.json "vessel": raft, boat, ship) built
    // side-on, bow east (mirrored for the west), a variant by the vessel's id; its keel at (sx, sy)
    static std::string vesselName(const std::string& sp, double id, int variants) {
        return "p3:" + sp + "#" + std::to_string(int(std::llround(std::max(0.0, id))) % std::max(1, variants));
    }
    bool drawVessel(const std::string& sp, char face, float sx, float sy, float sc, double id) {
        if (!d3Kit->has(sp)) return false;
        const Sprite s = d3Sprite(vesselName(sp, id, d3Kit->variantsOf(sp)));
        if (!s) return true;   // baking: nothing yet, but nothing else either
        const float k = spK(s) * sc, w = s.src.w * k, h = s.src.h * k;
        const SDL_FRect d{sx - w / 2, sy - h + k, w, h};
        ui.ink({d.x, d.y, d.w, d.h});
        SDL_RenderTextureRotated(ren, s.tex, &s.src, &d, 0.0, nullptr, face == 'W' ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
        return true;
    }
    void blit(const Sprite& s, float x, float y, float w, float h, float alpha = 1.0f, double angle = 0) {
        if (!s) return;
        SDL_SetTextureAlphaModFloat(s.tex, alpha);
        ui.ink({x, y, w, h});
        const SDL_FRect d{x, y, w, h};
        if (angle != 0) SDL_RenderTextureRotated(ren, s.tex, &s.src, &d, angle, nullptr, SDL_FLIP_NONE);
        else SDL_RenderTexture(ren, s.tex, &s.src, &d);
        if (alpha != 1.0f) SDL_SetTextureAlphaModFloat(s.tex, 1.0f);
    }

    // --- pawns from what the sim says the person wears and holds ------------------------
    std::string famColour(const Json& p) const {
        if (p.contains("look") && p["look"].is_object() && !str(p["look"], "cloth").empty()) return str(p["look"], "cloth");   // AL-136
        const Json list = MAP.value("family_colours", Json::array({"#8a6a48"}));
        if (!list.is_array() || list.empty()) return "#8a6a48";
        return list[idHash(std::max(0.0, num(p, "famId")), 3) % list.size()].get<std::string>();
    }
    // LR-139: an entry of a list in pawns2d.json npc (the fallback when the data has none)
    static std::string npcPick(const char* key, std::uint32_t k, const char* fallback) {
        const Json& npc = pawnParts().contains("npc") ? pawnParts()["npc"] : Json::object();
        if (!npc.contains(key) || !npc[key].is_array() || npc[key].empty()) return fallback;
        const Json& v = npc[key][k % npc[key].size()];
        return v.is_string() ? v.get<std::string>() : fallback;
    }
    static double npcNum(const char* key, double fallback) {
        const Json& P = pawnParts();
        if (!P.contains("npc") || !P["npc"].contains(key) || !P["npc"][key].is_number()) return fallback;
        return P["npc"][key].get<double>();
    }
    PawnSpec pawnSpec(const Json& p) const {
        // how the people one meets look (pawns2d.json npc: bodies, skins, hair colours, beards, kerchiefs)
        const std::uint32_t h = idHash(num(p, "id"), 1);
        const double age = num(p, "age", 30);
        const bool child = age < npcNum("child_age", 13), f = str(p, "sex") == "f";
        PawnSpec spec;
        spec.child = child;
        spec.body = f ? npcPick("bodies_f", h, "fem") : npcPick("bodies_m", h, "norm");
        spec.skin = npcPick("skins", h >> 3, "light");
        if (!str(p, "rskin").empty()) spec.skin = str(p, "rskin");   // AL-114: the kind's skin
        if (flag(p, "stone")) spec.skin = npcPick("stone", 0, "#8c8c86");   // a troll asleep as stone
        // LR-139: the kind's look (species body.pawn): ears, head, nose, brow, eyes, tusks, build
        std::string beardRule, hairRule, hairSet, beardSet;
        if (p.contains("rlook") && p["rlook"].is_object()) {
            const Json& rl = p["rlook"];
            spec.ears = str(rl, "ears");
            spec.head = str(rl, "head");
            spec.nose = str(rl, "nose");
            spec.brow = str(rl, "brow");
            spec.eyes = str(rl, "eyes");
            spec.tusks = str(rl, "tusks");
            spec.build = child ? "" : str(rl, "build");
            spec.skinPat = str(rl, "skin_pattern");
            beardRule = str(rl, "beard");
            hairRule = str(rl, "hair");
            hairSet = str(rl, f ? "hair_f" : "hair_m");   // LR-139: the kind's cuts and beards
            beardSet = str(rl, "beards");
            if (child && spec.tusks == "yes") spec.tusks = "small";
        }
        std::string hc = npcPick("hair_colours", h >> 6, "#5a3a20");
        if (age >= npcNum("grey_age", 55)) hc = npcPick("grey", 0, "#b0b0a8");
        spec.hair = {f ? npcPick("hair_f", h >> 9, "long") : npcPick("hair_m", h >> 9, "short"), hc};
        const int beardIn = std::max(1, int(npcNum("beard_one_in", 3)));   // all but one in N grown men
        if (!f && !child && age >= npcNum("beard_age", 18) && ((h >> 12) % beardIn)) spec.beard = true;
        if (beardRule == "never") spec.beard = false;
        if (beardRule == "rare") spec.beard = spec.beard && (h >> 18) % std::max(1, int(npcNum("rare_one_in", 4))) == 0;
        if (beardRule == "long" && !f && !child) spec.beard = spec.longBeard = true;   // a dwarf's pride
        if (hairRule == "none") spec.hair.first = "none";
        if (hairRule == "tuft") spec.hair.first = "tuft";
        auto pick = [](const std::string& set, std::uint32_t k) {
            std::vector<std::string> v;
            std::istringstream in(set);
            for (std::string w; in >> w;) v.push_back(w);
            return v.empty() ? std::string() : v[k % v.size()];
        };
        const std::uint32_t h2 = idHash(num(p, "id"), 5);
        if (!child)
            if (const std::string cut = pick(hairSet, h2); !cut.empty()) spec.hair.first = cut;
        if (spec.beard) {
            const std::string bs = pick(beardSet, h2 >> 8);
            if (bs.empty() && beardRule != "long") spec.beard = false;   // a kind without beards
            else spec.beardStyle = bs;
        }
        // AL-136: the look chosen at the character's creation
        if (p.contains("look") && p["look"].is_object()) {
            const Json& lk = p["look"];
            if (!str(lk, "body").empty() && !child) spec.body = str(lk, "body");
            if (!str(lk, "skin").empty() && !flag(p, "stone")) spec.skin = str(lk, "skin");
            if (!str(lk, "hair").empty()) spec.hair.first = str(lk, "hair");
            if (!str(lk, "hair_colour").empty()) spec.hair.second = str(lk, "hair_colour");
            if (const std::string b = str(lk, "beard"); !b.empty()) {
                spec.beard = !f && !child && b != "no";
                spec.beardStyle = b == "yes" || b == "no" ? "" : b;   // LR-139: a style, or the old yes = full
                if (spec.beardStyle == "long") spec.longBeard = true;
                else spec.longBeard = false;
            }
        }
        std::vector<std::pair<std::string, std::string>> wear;
        std::set<std::string> kinds;
        const Json& W = MAP.contains("wear") ? MAP["wear"] : Json::object();
        if (p.contains("worn") && p["worn"].is_array())
            for (const auto& it : p["worn"]) {
                if (!it.is_string() || !W.contains(it.get<std::string>())) continue;
                const std::string id = it.get<std::string>();
                const Json& w = W[id];
                // AL-109: a woman's tunic is a gown, "family" is the household's colour, a dyed thing its dye's
                const std::string layer = f && w.contains("layer_f") ? str(w, "layer_f") : str(w, "layer");
                std::string c = str(w, "colour");
                if (c == "family") c = famColour(p);
                if (p.contains("dye") && p["dye"].is_object() && p["dye"].contains(id) && MAP.contains("dyes"))
                    c = MAP["dyes"].value(p["dye"][id].get<std::string>(), c);
                kinds.insert(layer);
                if (layer == "cloak") spec.cloak = c;
                else if (layer == "cap" || layer == "helmet" || layer == "hood") spec.hat = {layer, c};
                else wear.push_back({layer, c});
            }
        // LR-139: what the sim says is worn, nothing more: without a torso thing the pawn is bare
        spec.naked = !kinds.count("shirt") && !kinds.count("robe") && !kinds.count("mail") && !kinds.count("tabard");
        static const std::vector<std::string> order = {"shirt", "robe", "mail", "pants", "boots", "tabard", "apron", "belt", "bag", "pack"};
        auto rank = [&](const std::string& k) {
            const auto it = std::find(order.begin(), order.end(), k);
            return it == order.end() ? -1 : int(it - order.begin());
        };
        std::stable_sort(wear.begin(), wear.end(), [&](const auto& a, const auto& b) { return rank(a.first) < rank(b.first); });
        spec.wear = wear;
        if (spec.hat.first.empty() && f && !child && !spec.naked && ((h >> 15) % 100) < npcNum("kerchief_pct", 40))
            spec.hat = {"kerchief", npcPick("kerchief", 0, "#e8e0d0")};
        // AL-109: the sim says what is in hand now (the act's tool, else a carried weapon)
        const std::string held = str(p, "held");
        if (MAP.contains("tools") && !held.empty())
            for (const auto& pt : MAP["tools"])
                if (held.find(pt[0].get<std::string>()) != std::string::npos) {
                    spec.tool = pt[1].get<std::string>();
                    break;
                }
        return spec;
    }
    // --- LR-165: people as 48x64 figures (content/sprites_2d/figures2d.json) -------------------
    // The people by the race (a regional people: hellene, northman...), else by the culture; the
    // dress by the culture and what the sim says is worn (mail: war, a cloak: warm, a torso
    // thing: daily, now and then festive, at a rite: rite); nothing on the torso: bare.
    bool figureSpec(const Json& p, FigureSpec& f) const {
        if (!figuresOn() || !str(p, "sp").empty()) return false;
        const Json& F = figureData();
        const Json& peoples = F["peoples"];
        auto table = [&](const char* k) -> const Json& { static const Json none = Json::object(); return F.contains(k) && F[k].is_object() ? F[k] : none; };
        std::string cul = str(p, "cul");
        if (table("cultures_legacy").contains(cul)) cul = table("cultures_legacy")[cul].get<std::string>();
        const std::string race = str(p, "race");
        std::string people;
        if (table("races").contains(race)) people = table("races")[race].get<std::string>();
        else if (!race.empty() && peoples.contains(race)) people = race;
        else if (table("cultures_people").contains(cul)) people = table("cultures_people")[cul].get<std::string>();
        else people = F.value("default_people", std::string("woodfolk"));
        if (!peoples.contains(people)) return false;
        const Json& P = peoples[people];
        if (cul.empty() || !table("cultures").contains(cul)) cul = P.value("culture", std::string());
        f = FigureSpec{};
        f.people = people;
        f.culture = cul;
        const long long id = ident(p, "id");
        const double age = num(p, "age", 30);
        f.fem = str(p, "sex") == "f";
        f.child = age < F.value("child_age", 13.0);
        f.v = int(idHash(double(std::max(0LL, id)), 21) % 1000);
        f.hide = F.value("hide_nudity", false) || hideNudity;
        if (age >= F.value("grey_age", 55.0)) f.hairColour = F.value("grey", std::string("#b0b0a8"));
        if (flag(p, "stone")) f.skin = F.value("stone", std::string("#8c8c86"));
        if (p.contains("look") && p["look"].is_object()) {   // AL-136: the look chosen at creation
            const Json& lk = p["look"];
            if (!str(lk, "skin").empty() && !flag(p, "stone")) f.skin = str(lk, "skin");
            if (!str(lk, "hair").empty()) f.hair = str(lk, "hair");
            if (!str(lk, "hair_colour").empty()) f.hairColour = str(lk, "hair_colour");
            if (!str(lk, "beard").empty()) f.beard = str(lk, "beard");
        }
        // what is worn: the layers of map2d.json wear
        std::set<std::string> layers;
        std::string torsoItem;
        const Json& W = MAP.contains("wear") ? MAP["wear"] : Json::object();
        if (p.contains("worn") && p["worn"].is_array())
            for (const auto& it : p["worn"]) {
                if (!it.is_string() || !W.contains(it.get<std::string>())) continue;
                const std::string layer = str(W[it.get<std::string>()], "layer");
                layers.insert(layer);
                if (torsoItem.empty() && (layer == "shirt" || layer == "robe" || layer == "mail" || layer == "tabard")) torsoItem = it.get<std::string>();
            }
        std::string slotName;
        for (const auto& rule : F.value("outfit_by_worn", Json::array())) {
            for (const auto& h : rule.value("has", Json::array()))
                if (h.is_string() && layers.count(h.get<std::string>())) slotName = rule.value("slot", std::string());
            if (!slotName.empty()) break;
        }
        if (!slotName.empty()) {
            const std::string ia = str(p, "ia");
            for (const auto& a : F.value("rite_acts", Json::array()))
                if (a.is_string() && !ia.empty() && ia.find(a.get<std::string>()) != std::string::npos) slotName = "rite";
            if (slotName == "daily" && (idHash(double(std::max(0LL, id)), 23) % std::max(1, F.value("festive_one_in", 4))) == 0) slotName = "festive";
            const Json& cu = table("cultures").contains(cul) ? table("cultures")[cul] : Json::object();
            f.outfit = cu.value(slotName, cu.value("daily", std::string()));
        }
        if (!torsoItem.empty() && p.contains("dye") && p["dye"].is_object() && p["dye"].contains(torsoItem) && MAP.contains("dyes"))
            f.dye = MAP["dyes"].value(p["dye"][torsoItem].get<std::string>(), std::string());
        // the tool in hand (map2d.json tools); a weapon shows the outfit's kit too (shield, spear)
        const std::string held = str(p, "held");
        if (MAP.contains("tools") && !held.empty())
            for (const auto& pt : MAP["tools"])
                if (held.find(pt[0].get<std::string>()) != std::string::npos) {
                    f.tool = pt[1].get<std::string>();
                    break;
                }
        for (const auto& k : F.value("kit_tools", Json::array()))
            if (k.is_string() && k.get<std::string>() == f.tool) f.kit = true;
        return true;
    }
    bool hideNudity = false;   // LR-165: the player's "hide nudity" (LR_2D_HIDE_NUDITY=1, or figures2d.json hide_nudity)
    // LR-205: the player's settings, kept in the user's folder (SDL's pref path) as lr_settings.json;
    // not read for shots and the layout check (LR_2D_SHOT / LR_2D_LAYOUT_CHECK), so they stay the same
    float uiScale = 1.0f;     // times the density
    bool tipsOn = true;       // the hint by the pointer
    bool followStart = true;  // the camera follows the led one at the start
    std::string userTheme;    // a culture's frame for all ("": the led one's culture)
    bool settingsOn = false;
    std::filesystem::path settingsPath() const {
        std::filesystem::path p;
        if (char* d = SDL_GetPrefPath("LivelyRealms", "LivelyRealms")) {
            p = std::filesystem::path(d) / "lr_settings.json";
            SDL_free(d);
        } else p = root / "lr_settings.json";
        return p;
    }
    // LR-298: the talk's language model (off by default): the toggle, the provider, its URL, model and key
    Json llmSet = {{"llm_dialogue", false}, {"llm_provider", "local"}, {"llm_url", ""}, {"llm_model", ""}, {"llm_key", ""}};
    Json settings() const override {
        Json s = {{"fullscreen", fullscreen}, {"ui_scale", std::round(uiScale * 100) / 100}, {"tips", tipsOn}, {"theme", userTheme},
                  {"view3d", v3.enabled}, {"roofs", roofMode}, {"follow", followStart}, {"hide_nudity", hideNudity}};
        for (const auto& [k, v] : llmSet.items()) s[k] = v;
        return s;
    }
    // the world's side gets the model's settings (it runs the talk); once at the start and on a change
    void pushLlm() { cmd({{"op", "llm_config"}, {"settings", llmSet}}); }
    void applySetting(const std::string& k, const Json& v) {
        if (k == "fullscreen" && v.is_boolean() && v.get<bool>() != fullscreen) toggleFullscreen();
        else if (k == "ui_scale" && v.is_number()) {
            uiScale = std::clamp(v.get<float>(), 0.7f, 1.5f);
            if (ren) measure();
        } else if (k == "tips" && v.is_boolean()) tipsOn = v.get<bool>();
        else if (k == "theme" && v.is_string()) {
            userTheme = v.get<std::string>();
            themeForce = userTheme;
            themeId.clear();
            th = nullptr;
        } else if (k == "view3d" && v.is_boolean()) v3.enabled = v.get<bool>();
        else if (k == "roofs" && v.is_string() && (v == "auto" || v == "all" || v == "none")) roofMode = v.get<std::string>();
        else if (k == "follow" && v.is_boolean()) followStart = v.get<bool>(), follow = followStart && (me >= 0 || selId >= 0);
        else if (k == "hide_nudity" && v.is_boolean()) hideNudity = v.get<bool>(), figuresTime = {};
        else if (k.rfind("llm_", 0) == 0 && llmSet.contains(k) && v.type() == llmSet[k].type()) {
            if (k == "llm_provider" && v != "local" && v != "openai" && v != "anthropic") return;
            llmSet[k] = v;
            if (screens) pushLlm();
        }
    }
    void setSetting(const std::string& k, const Json& v) override {
        applySetting(k, v);
        if (!settingsOn) return;
        std::error_code ec;
        std::ofstream(settingsPath()) << settings().dump(1);
        (void)ec;
    }
    void loadSettings() {
        if (SDL_getenv("LR_2D_SHOT") || SDL_getenv("LR_2D_LAYOUT_CHECK")) return;
        settingsOn = true;
        const Json s = parseOr(readText(settingsPath()), Json::object());
        if (!s.is_object()) return;
        for (const auto& [k, v] : s.items()) applySetting(k, v);
    }
    // ---- LR-250: 3D pawns (content/sprites_2d/pawns3d.json, src/client2d/pawn3d) ------------------------
    // A model is baked to a pixel picture for its turn against the camera (dirs a circle), the walk's frame,
    // the camera's look (View3d's pR/pH: the same projection as the relief and the 3D houses) and the pixels
    // per metre on the screen now (a zoom re-bakes, in ppm_step steps), on the Pawn3dWorker thread, and kept in
    // its own atlas. Until a picture is there the pawn shows its last one (or the old figure, the first time).
    Json P3 = Json::object();
    struct P3Model {
        std::shared_ptr<const lr::pawn3d::Model> m;
        std::filesystem::file_time_type t{};
    };
    std::map<std::string, P3Model> p3Models;
    struct P3Pic {
        Sprite sprite;
        int size = 0, footX = 0, footY = 0;
        double ppm = 0;
    };
    std::unordered_map<std::string, P3Pic> p3Pics;
    std::unordered_set<std::string> p3Pending;
    std::unordered_map<long long, std::string> p3Last;   // a pawn's last picture
    std::shared_ptr<const Pawn3dWorker::Look> p3Look = std::make_shared<Pawn3dWorker::Look>();
    lr::pawn3d::WalkCfg p3Walk;
    lr::pawn3d::AnimSet p3Anims;   // LR-320: the procedural animations and props (pawns3d.json anims, acts, props)
    std::map<std::string, std::shared_ptr<const lr::pawn3d::Model>> p3Props;   // model#prop -> the model with it in hand
    Pawn3dWorker p3Worker;
    int p3Gen = 0;
    void loadPawns3d() {
        const auto path = root / "content/sprites_2d/pawns3d.json";
        std::error_code ec;
        p3Time = std::filesystem::last_write_time(path, ec);
        P3 = parseOr(readText(path), Json::object());
        if (!P3.is_object()) P3 = Json::object();
        auto look = std::make_shared<Pawn3dWorker::Look>();
        look->style = lr::pawn3d::loadStyle(P3.value("style", Json::object()));
        look->faces = lr::pawn3d::loadFaces(P3.value("faces", Json::object()));
        p3Look = look;
        p3Walk = lr::pawn3d::loadWalk(P3.value("walk", Json::object()));
        p3Anims = lr::pawn3d::loadAnims(P3);
        p3Models.clear();
        p3Props.clear();
    }
    // a model file changed on disk (a new export from Blender): read again
    bool p3ModelsChanged() const {
        for (const auto& [mid, pm] : p3Models) {
            if (!P3.contains("models") || !P3["models"].contains(mid)) return true;
            std::error_code ec;
            const auto t = std::filesystem::last_write_time(root / P3["models"][mid].value("file", std::string()), ec);
            if (!ec && t != pm.t) return true;
        }
        return false;
    }
    void p3Clear() {
        p3Props.clear();   // a model read again: its copies with props too
        p3Atlas.clear();
        p3Pics.clear();
        p3Pending.clear();
        p3Last.clear();
        ++p3Gen;   // pictures still being baked for the old data are dropped
    }
    bool pawns3dOn() const {
        if (const char* e = SDL_getenv("LR_2D_PAWN3D")) return *e == '1';
        return P3.value("enabled", false);
    }
    std::shared_ptr<const lr::pawn3d::Model> p3Model(const std::string& mid) {
        if (auto it = p3Models.find(mid); it != p3Models.end()) return it->second.m;
        P3Model& pm = p3Models[mid];
        if (!P3.contains("models") || !P3["models"].contains(mid)) return nullptr;
        const auto file = root / P3["models"][mid].value("file", std::string());
        std::error_code ec;
        pm.t = std::filesystem::last_write_time(file, ec);
        auto m = std::make_shared<lr::pawn3d::Model>();
        std::string e;
        if (lr::pawn3d::loadGltfFile(file.string(), *m, e) && m->height > 0) pm.m = m;
        else std::cerr << "pawns3d: " << mid << ": " << e << std::endl;
        return pm.m;
    }
    // LR-320: the model with a prop in hand (pawns3d.json props), made once
    std::shared_ptr<const lr::pawn3d::Model> p3ModelWith(const std::string& mid, const std::string& prop) {
        const auto m = p3Model(mid);
        const auto pr = p3Anims.props.find(prop);
        if (!m || prop.empty() || pr == p3Anims.props.end()) return m;
        auto& slot = p3Props[mid + "#" + prop];
        if (!slot) slot = std::make_shared<lr::pawn3d::Model>(lr::pawn3d::withProp(*m, pr->second));
        return slot;
    }
    // LR-320: what a person does now as a 3D animation: "" walks (or stands) as walkPose, else an anim of
    // pawns3d.json and how far into it (u, 0..1 of a cycle or a move); a fight's moves, a fall, lying, an act
    struct P3Act {
        std::string anim;
        double u = 0;
    };
    P3Act p3ActOf(const Json& p, const Vis& v, long long id, bool inFight, const FightPose& fp, bool lying, bool riding) const {
        auto has = [&](const std::string& a) { return p3Anims.find(a) != nullptr; };
        auto cycle = [&](const std::string& a) {   // a loop by the clock, each person out of step by its id
            const lr::pawn3d::Anim* an = p3Anims.find(a);
            return P3Act{a, an ? std::fmod(nowMs() / an->ms + double((id * 37) % 101) / 101.0, 1.0) : 0.0};
        };
        if (inFight) {
            if (fp.lie >= 1 && has("lie")) return {"lie", 0};
            if (fp.lie > 0 && has("fall")) return {"fall", fp.lie};
            if (!fp.act.empty() && has(fp.act)) return {fp.act, fp.actU};
            if (fp.kneel > 0.5 && has("kneel")) return {"kneel", 0};
            if (v.moving) return {};
            return has("guard") ? cycle("guard") : P3Act{};
        }
        const std::string st = str(p, "st");
        if (lying) {
            const std::string a = flag(p, "alive") && st == "Sleep" ? "sleep" : "lie";
            return has(a) ? cycle(a) : P3Act{};
        }
        if (riding) return has("sit") ? cycle("sit") : P3Act{};
        if (v.moving) return {};
        // the act's own move (chop, dig, eat...), else the body's state (Eat, Pray, Talk...), else idle
        const std::string a = st == "Idle" || st == "Move" ? p3Anims.stateAnim("Idle", "") : p3Anims.actAnim(str(p, "ia"), p3Anims.stateAnim(st, "idle"));
        return has(a) ? cycle(a) : P3Act{};
    }
    // the model a figure takes ("" none): its people in "peoples" (empty: any), not a child unless "children"
    std::string p3ModelOf(const FigureSpec& f) const {
        if (f.child && !P3.value("children", false)) return "";
        const Json ps = P3.value("peoples", Json::array());
        if (ps.is_array() && !ps.empty() && std::find(ps.begin(), ps.end(), Json(f.people)) == ps.end()) return "";
        const Json pick = P3.value("pick", Json::object());
        const std::string mid = pick.value(f.fem ? "f" : "m", std::string());
        return P3.contains("models") && P3["models"].contains(mid) ? mid : "";
    }
    // LR-265: decor3d.json - the land's things built in code, a picture per kind and variant ("p3:boulder#7"),
    // baked on the Decor3dWorker thread on first sight; until then the place shows nothing
    std::shared_ptr<const lr::decor3d::Kit> d3Kit = std::make_shared<lr::decor3d::Kit>();
    Decor3dWorker d3Worker;
    std::unordered_set<std::string> d3Pending;
    std::set<std::string> d3Names;   // the variant names the chunks point to (kept for the session)
    int d3Gen = 0;
    std::uint64_t d3Done = 0;   // pictures taken so far: the GPU batches of the scatter are rebuilt when it grows
    std::uint64_t d3CamKey = 0;
    void loadDecor3d(const std::filesystem::path& dir) {
        auto k = std::make_shared<lr::decor3d::Kit>(lr::decor3d::loadKit(parseOr(readText(dir / "decor3d.json"), Json::object())));
        if (SDL_getenv("LR_2D_NO_DECOR3D")) k->kinds.clear();
        d3Kit = k;
        d3Clear();
    }
    void d3Clear() {
        d3Atlas.clear(), d3BigAtlas.clear(), d3HugeAtlas.clear();
        d3Pending.clear();
        d3Last.clear();
        ++d3Gen, ++d3Done;   // pictures still being baked for the old data are dropped
    }
    bool d3Has(const std::string& n) const {
        std::string kind;
        int v = 0;
        return lr::decor3d::parseName(n, kind, v) && d3Kit->has(kind);
    }
    // the stable name of a variant of a "p3:" picture placed at (x, y)
    const std::string* d3Variant(const std::string& base, double x, double y) {
        if (base.find('#') != std::string::npos) return &*d3Names.insert(base).first;
        return &*d3Names.insert(lr::decor3d::variantName(base, x, y, d3Kit->variantsOf(base.substr(3)))).first;
    }
    lr::pawn3d::Camera d3Camera() const {
        lr::pawn3d::Camera cam = lr::pawn3d::Camera::pitch(d3Kit->pitchDeg, d3Kit->ppm);
        if (use3d()) cam.pR = v3.pR, cam.pH = v3.pH, cam.dR = v3.dR, cam.dH = v3.dH;   // the 3D view's own projection
        return cam;
    }
    // LR-359: the impostor frame the camera looks from now (impostor2d): its turn and its screen pitch; the flat
    // view has one frame (-1, the camera as it is)
    // a mirrored place shows the mirror of the frame from the other side, so it turns the right way too
    int d3Frame(bool mirrored = false) const {
        if (!use3d()) return -1;
        return lr::impostor::frameOf({d3Kit->impostorGrid}, mirrored ? v3.yaw : -v3.yaw, lr::impostor::screenPitch(d3Camera()));
    }
    std::unordered_map<std::string, Sprite> d3Last;   // LR-359: a picture's last frame shown (while the new one bakes)
    Sprite d3Sprite(const std::string& name, bool snow = false, bool mirrored = false) {
        const std::string base = snow ? name + "~snow" : name;
        const int f = d3Frame(mirrored);
        const std::string key = f < 0 ? base : base + "@" + std::to_string(f);
        auto found = [&](const Sprite& s) {
            d3Last[base + (mirrored ? "~m" : "")] = s;
            return s;
        };
        if (const Sprite* s = d3Atlas.find(key)) return found(*s);
        if (const Sprite* s = d3BigAtlas.find(key)) return found(*s);
        if (const Sprite* s = d3HugeAtlas.find(key)) return found(*s);
        std::string kind;
        int v = 0;
        if (!lr::decor3d::parseName(name, kind, v) || !d3Kit->has(kind)) return {};
        if (!d3Pending.count(key)) {
            d3Pending.insert(key);
            const lr::pawn3d::Camera cam = f < 0 ? d3Camera() : lr::impostor::frameCamera({d3Kit->impostorGrid}, f, d3Camera());
            d3Worker.post({key, kind, d3Gen, lr::decor3d::variantSeed(kind, v), d3Kit, cam, snow});
        }
        if (const auto it = d3Last.find(base + (mirrored ? "~m" : "")); it != d3Last.end()) return it->second;   // the frame before, until this one is baked
        return snow ? d3Sprite(name, false, mirrored) : Sprite{};   // the snowy one baking: the bare one meanwhile
    }
    static bool isD3(const std::string& n) { return n.rfind("p3:", 0) == 0; }
    // LR-268: bushes and trees of decor3d sway in the wind like the drawn ones; stones do not
    bool d3Sways(const std::string& n) const {
        std::string kind;
        int v = 0;
        return isD3(n) && lr::decor3d::parseName(n, kind, v) && lr::decor3d::sways(*d3Kit, kind);
    }
    void d3Take() {
        // the view's scale changed (LR-359: not its turn or tilt, those are the impostor frames): every picture
        // is baked again; the flat view keys its one camera whole
        KeyMix ck;
        const lr::pawn3d::Camera cam = d3Camera();
        if (use3d()) ck.d(std::hypot(cam.pR, cam.pH)).d(std::hypot(cam.dR, cam.dH)) << std::uint64_t(d3Kit->impostorGrid);
        else ck.d(cam.pR).d(cam.pH).d(cam.dR).d(cam.dH);
        if (d3Atlas.count() + d3BigAtlas.count() + d3HugeAtlas.count() > std::size_t(d3Kit->impostorMax)) d3Clear();   // a long session
        if (ck.k != d3CamKey) {
            if (d3CamKey) d3Clear();
            d3CamKey = ck.k;
        }
        for (auto& d : d3Worker.take()) {
            if (d.gen != d3Gen) continue;
            d3Pending.erase(d.name);
            Pixels px;
            px.size = d.pic.size, px.px = std::move(d.pic.px);
            if (px.size > 256) d3HugeAtlas.put(d.name, px);
            else if (px.size > 128) d3BigAtlas.put(d.name, px);
            else d3Atlas.put(d.name, px);
            if (prof.on) prof.ms["d3.bake"] += d.pic.ms, ++prof.n["d3.bake"];
            ++d3Done;
        }
    }
    // the finished pictures into the atlas (once a frame)
    void p3Take() {
        for (auto& d : p3Worker.take()) {
            if (d.gen != p3Gen) continue;
            p3Pending.erase(d.key);
            P3Pic pic;
            const lr::pawn3d::Image& im = d.image;
            const int S = std::max(im.w, im.h);
            if (S > 0) {
                Pixels px;
                px.size = S;
                px.px.assign(std::size_t(S) * std::size_t(S), 0);
                const int ox = (S - im.w) / 2, oy = S - im.h;   // the feet at the bottom, centred
                for (int y = 0; y < im.h; ++y)
                    std::memcpy(px.px.data() + std::size_t(y + oy) * std::size_t(S) + std::size_t(ox), im.px.data() + std::size_t(y) * std::size_t(im.w), std::size_t(im.w) * 4);
                pic.sprite = p3Atlas.put(d.key, px);
                pic.size = S, pic.footX = im.footX + ox, pic.footY = im.footY + oy, pic.ppm = d.ppm;
            }
            if (prof.on) prof.ms["p3.bake"] += d.ms, ++prof.n["p3.bake"];   // LR_2D_PROFILE: the bakes (on the thread) and their ms
            p3Pics[d.key] = pic;
        }
        if (p3Pics.size() > 4000) p3Clear();   // a long session: start the cache again
    }
    // the picture of a person drawn as a 3D model now, and the screen pixels per picture pixel; nullptr: not one
    const P3Pic* pawn3dPic(const FigureSpec& f, const Json& p, const Vis& v, long long id, float sc, float& unit, const P3Act& act) {
        if (!pawns3dOn()) return nullptr;
        const std::string mid = p3ModelOf(f);
        if (mid.empty()) return nullptr;
        const auto base = p3Model(mid);
        if (!base) return nullptr;
        // LR-320: the anim (none: the walk) and the prop in hand: what is held, else the anim's own ("-": none)
        const lr::pawn3d::Anim* an = act.anim.empty() ? nullptr : p3Anims.find(act.anim);
        std::string prop = p3Anims.heldProp(str(p, "held"));
        if (an && (an->prop == "-" || prop.empty())) prop = an->prop == "-" ? "" : an->prop;
        const auto m = p3ModelWith(mid, prop);
        if (!m) return nullptr;
        // screen pixels per metre of this person; the render's ppm in steps (the cache), within the bounds
        const double want = P3.value("height_world_px", 21.0) / double(m->height) * heightK(p) * double(sc);
        const double step = std::max(1.0, P3.value("ppm_step", 4.0));
        const double ppm = std::clamp(std::round(want / step) * step, P3.value("ppm_min", 16.0), P3.value("ppm_max", 96.0));
        // the camera: the 3D view's own numbers (pawns, relief and houses in one projection), else a pitch
        lr::pawn3d::Camera cam = lr::pawn3d::Camera::pitch(P3.value("camera", Json::object()).value("pitch_deg", 56.0), ppm);
        if (use3d()) cam.pR = v3.pR, cam.pH = v3.pH, cam.dR = v3.dR, cam.dH = v3.dH;
        if (use3d()) cam = lr::impostor::snapPitch(cam, P3.value("pitch_step_deg", 5.0));   // LR-359: the free tilt in steps (the cache)
        const double c = use3d() ? v3.c : 1.0, s = use3d() ? v3.s : 0.0;
        const double fx = v.hx * c - v.hy * s, fy = v.hx * s + v.hy * c;   // the heading on the screen (as sideOf)
        const int dirs = std::max(4, P3.value("dirs", 16));
        constexpr double kTau = 6.28318530717958647692;
        const int di = ((int(std::lround(std::atan2(fx, fy) / kTau * dirs)) % dirs) + dirs) % dirs;   // 0: towards the viewer
        cam.turn = di * kTau / dirs;
        const int frames = std::max(1, P3.value("frames", 8));
        const double cyc = std::max(100.0, P3.value("walk_ms", 1100.0));
        const int fr = an ? lr::pawn3d::animFrame(*an, act.u)
                          : v.moving ? int(std::fmod(nowMs() + double((id * 137) % 1000), cyc) / cyc * frames) % frames : -1;
        const bool bare = f.outfit.empty() && !hideNudity;
        char key[240];
        std::snprintf(key, sizeof key, "%s|%s|%s|%d|%d|%d|%d|%.0f|%.3f|%.3f", mid.c_str(), act.anim.c_str(), prop.c_str(), int(bare), di, fr, dirs, ppm,
                      cam.pR, cam.pH);
        auto shown = [&](const std::string& k) -> const P3Pic* {
            const auto it = p3Pics.find(k);
            if (it == p3Pics.end() || !it->second.sprite) return nullptr;
            unit = float(want / it->second.ppm);
            if (prof.on) ++prof.n["p3.drawn"];
            return &it->second;
        };
        if (const P3Pic* pic = shown(key)) {
            p3Last[id] = key;
            return pic;
        }
        if (!p3Pending.count(key) && p3Worker.waiting() < std::size_t(std::max(1, P3.value("queue_max", 64)))) {
            // the frame's own pose (the middle of its slice of the cycle; a move played once: its slice's start..end)
            lr::pawn3d::Pose pose = an ? lr::pawn3d::animPose(*an, an->loop ? (fr + 0.5) / an->frames : an->frames > 1 ? double(fr) / (an->frames - 1) : 0.0)
                                       : lr::pawn3d::walkPose(p3Walk, fr < 0 ? 0.0 : double(fr) / frames, fr >= 0);
            if (bare)
                for (const auto& h : P3["models"][mid].value("hide_bare", Json::array())) pose.hide.insert(h.get<std::string>());
            p3Pending.insert(key);
            p3Worker.post({key, p3Gen, m, p3Look, std::move(pose), cam, 128});
            if (SDL_getenv("LR_2D_SYNC_PAWN3D")) {
                p3Take();
                if (const P3Pic* pic = shown(key)) return p3Last[id] = key, pic;
            }
        }
        const auto last = p3Last.find(id);   // still baking: the last picture of this pawn meanwhile
        return last != p3Last.end() ? shown(last->second) : nullptr;
    }
    Sprite figureSprite(const FigureSpec& f, char side, const PawnPose& pose) {
        if (lpcCovers(f)) {   // LR-175: the LPC person restyled (lpc2d.json), else the 48x64 figure
            const std::string k = "l:" + f.key() + side + pose.key();
            if (const Sprite* s = bigAtlas.find(k)) return *s;
            return bigAtlas.put(k, lpcPixels(f, side, pose));
        }
        PawnPose still = pose;   // LR-233: the named moves are LPC's only
        still.act.clear(), still.frame = 0;
        const std::string k = "f:" + f.key() + side + still.key();
        if (const Sprite* s = bigAtlas.find(k)) return *s;
        return bigAtlas.put(k, figurePixels(f, side, still));
    }
    // The square a figure is drawn into with its feet at (sx, sy): art pixels of `sc` screen
    // pixels per world pixel times figures2d.json world_px_per_art_px, the people's scale, one's height.
    SDL_FRect figureRect(const FigureSpec& f, const Json& p, char side, float sx, float sy, float sc) const {
        const Json& F = figureData();
        const Json& P = F["peoples"].contains(f.people) ? F["peoples"][f.people] : Json::object();
        if (lpcCovers(f)) {   // LR-175: the LPC frame, the feet at lpc2d.json anchor (every side has its own row)
            const LpcPlace L = lpcPlace(f);   // LR-176: the people's own frame, feet and stretch
            const float u = sc * float(L.worldPx) * float(P.value("scale", 1.0)) * heightK(p);
            return {sx - (L.ax + 0.5f) * u * L.sx, sy - (L.ay + 0.5f) * u * L.sy, float(L.frame) * u * L.sx, float(L.frame) * u * L.sy};
        }
        const Json& cv = F.value(P.value("cen", false) ? "canvas_cen" : "canvas", Json::object());
        const float n = float(std::max(cv.value("w", 96), cv.value("h", 96)));
        float ax = n / 2, ay = n - 6;
        if (cv.contains("anchor") && cv["anchor"].is_array() && cv["anchor"].size() >= 2) ax = cv["anchor"][0].get<float>(), ay = cv["anchor"][1].get<float>();
        if (side == 'W') ax = float(cv.value("w", 96)) - 1 - ax;
        const float u = sc * float(F.value("world_px_per_art_px", 1.0 / 3.0)) * float(P.value("scale", 1.0)) * heightK(p);
        return {sx - (ax + 0.5f) * u, sy - (ay + 0.5f) * u, n * u, n * u};
    }
    std::string actIcon(const Json& p) const {
        if (!flag(p, "alive")) return "";
        if (str(p, "st") == "Sleep") return "ic_sleep";
        const std::string ia = str(p, "ia");
        for (const auto& [re, sp] : actsRe)
            if (std::regex_search(ia, re)) return sp;
        return "";
    }
    const Json& thingLook(const std::string& type) const {
        static const Json none = Json::object();
        const Json& mo = MAP.contains("objects") ? MAP["objects"] : none;
        if (mo.contains(type)) return mo[type];
        if (RES.is_object() && RES.contains("objects") && RES["objects"].contains(type)) return RES["objects"][type];
        return mo.contains("_default") ? mo["_default"] : none;
    }

    // ======================================================================
    // start
    bool open() {
        SDL_SetMainReady();
        SDL_SetHint(SDL_HINT_RENDER_DRIVER, "direct3d12,direct3d11,opengl,software");
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
            err = SDL_GetError();
            return false;
        }
        win = SDL_CreateWindow("Lively Realms", 1600, 900, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN);
        if (!win) {
            err = SDL_GetError();
            return false;
        }
        ren = SDL_CreateRenderer(win, nullptr);
        if (!ren) {
            err = SDL_GetError();
            return false;
        }
        const char* vs = SDL_getenv("LR_2D_VSYNC");   // LR-194: LR_2D_VSYNC=0 for measuring the frame without the display's pace
        SDL_SetRenderVSync(ren, vs && *vs == '0' ? 0 : 1);
        std::cout << "renderer: " << SDL_GetRendererName(ren) << std::endl;
        atlas.attach(ren);
        bigAtlas.attach(ren);
        p3Atlas.attach(ren);
        d3Atlas.attach(ren), d3BigAtlas.attach(ren), d3HugeAtlas.attach(ren);
        atmos.attach(ren);
        ui.init(ren);
        // LR-199: the body face (hud_v2.json ui.body_font, Noto Sans: OFL, full Cyrillic, dense and
        // readable small); Tiny5 then Kurale when it is missing. Headings: the culture's face.
        loadBodyFont();
        bool sized = false;
        if (const char* sz = SDL_getenv("LR_2D_SIZE")) {   // shots: the window's size, "1920x1080"
            int ww = 0, wh = 0;
            if (std::sscanf(sz, "%dx%d", &ww, &wh) == 2 && ww > 0 && wh > 0) SDL_SetWindowSize(win, ww, wh), sized = true;
        }
        measure();
        if (!sized) SDL_MaximizeWindow(win);   // LR-197: a given size stays (shots at 1280x720, 2560x1440)
        SDL_ShowWindow(win);
        loadingFrame("");
        return true;
    }
    void measure() {
        SDL_GetRenderOutputSize(ren, &W, &H);
        int ww = 1, wh = 1;
        SDL_GetWindowSize(win, &ww, &wh);
        mouseK = ww > 0 ? float(W) / float(ww) : 1.0f;
        // LR-197: the display's scale, shrunk on a window too small for the design's windows
        // (1500x840 of the 1920x1080 layout, with the culture frames' bands) - 1280x720, a
        // 125% display at 1080p - so they fit whole; never below 0.75
        // LR-199: times the density (the dense UI), never below 0.6
        const float dpi = std::clamp(SDL_GetWindowDisplayScale(win), 1.0f, 3.0f);
        U = std::clamp(std::min({dpi, float(W) / 1540.0f, float(H) / 880.0f}) * density * uiScale, 0.6f, 3.0f);   // LR-205: the player's scale
        if (fontFace) ui.setFont(fontFace, fontBold ? fontBold : fontFace, bodyPx * U, 1.0f);
        skin();
    }
    // LR-137: the engine's buttons, toggles and scroll bars in the pixel frame's colours
    void skin() {
        ui::Theme& t = ui.theme();
        t.pixel = px();
        t.fontGrid = pixelFont ? std::max(1, bodyGrid) : 0;   // a pixel face (Tiny5: an 8-pixel em) on whole multiples
        t.bevelLight = kBronzeL.withAlpha(0.55f);
        t.bevelDark = kOut;
        t.slot = kLeather;
        t.slotHot = hexc("#5a3a24");
        t.slotDown = kLeatherD;
        t.slotEdge = kOut;
        t.accent = kGold;
        t.label = kText;
        t.labelSoft = kDim;
        t.paper = kParch;
        t.paperEdge = kOut;
        t.ink = kInk;
        t.buttonSkin = [this](const ui::Rect& r, int state, ui::Colour* ink) { return buttonPlate(r, state, ink); };   // LR-193
    }
    void loadingFrame(const std::string& why) {
        for (int i = 0; i < 2; ++i) {
            SDL_PumpEvents();
            measure();
            SDL_SetRenderDrawColorFloat(ren, 0.07f, 0.04f, 0.02f, 1);
            SDL_RenderClear(ren);
            ui::Input none;
            ui.begin(none, W, H);
            textC(W / 2.0f, H / 2.0f - 60 * U, "LivelyRealms", kGold, 40 * U, true);
            if (why.empty()) textC(W / 2.0f, H / 2.0f + 10 * U, "…", kText, 22 * U, true);
            else ui.paragraph(W / 2.0f - 300 * U, H / 2.0f, 600 * U, why, kBad, fs(16 * U));
            ui.end();
            SDL_RenderPresent(ren);
        }
    }
    void fail(const std::string& why) {
        if (!ren) return;
        for (;;) {
            SDL_Event e;
            while (SDL_PollEvent(&e))
                if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED ||
                    (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_ESCAPE))
                    return;
            loadingFrame(why);
            SDL_Delay(30);
        }
    }

    // --- LR-177: the culture themes --------------------------------------------------------
    void loadThemes() {
        std::vector<Json> files;
        for (const auto& p : lr::sim::data::listPaths(root / "content/ui/themes")) files.push_back(parseOr(readText(p), Json()));
        const Json regions = parseOr(readText(root / "content/ai/regional/regions.json"), Json::object());
        themes = lr::client2d::ThemeBook::make(files, regions);
        loadArts();
        HV2 = parseOr(readText(root / "content/ui/hud_v2.json"), Json::object());
        if (const Json u = HV2.value("ui", Json::object()); u.is_object()) {   // LR-199
            bodyFontFile = u.value("body_font", bodyFontFile);
            bodyGrid = u.value("body_grid", bodyGrid);
            bodyPx = std::max(6.0f, u.value("body_px", bodyPx));
            minTextPx = u.value("min_text_px", minTextPx);
            minTextH = u.value("min_text_h", minTextH);
            density = std::clamp(u.value("density", density), 0.4f, 2.0f);
            minHitPx = u.value("min_hit_px", minHitPx);
        }
        if (ren) loadBodyFont(), measure();
        HV2I = parseOr(readText(root / "content/sprites_2d/hud_v2_icons.json"), Json::object());
        th = nullptr;
        themeId.clear();   // applied again on the next frame
    }
    static ui::Colour tc(lr::client2d::Rgba32 v, float a = 1.0f) {
        return ui::Colour::rgb(int(v >> 24 & 0xff), int(v >> 16 & 0xff), int(v >> 8 & 0xff), float(v & 0xff) / 255.0f * a);
    }
    static ui::Colour mixc(const ui::Colour& a, const ui::Colour& b, float k) {
        return ui::Colour(a.r + (b.r - a.r) * k, a.g + (b.g - a.g) * k, a.b + (b.b - a.b) * k, 1.0f);
    }
    // the theme of the led person's culture (else the selected one's; LR_2D_THEME names one)
    void pickTheme() {
        if (themes.empty()) return;
        const lr::client2d::Theme2d* t = nullptr;
        if (!themePreview.empty()) t = themes.forCulture(themePreview);
        if (!t && !themeForce.empty()) t = themes.find(themeForce);
        if (!t) {
            const Json* p = person(me >= 0 ? me : selId);
            t = themes.forCulture(p ? str(*p, "cul") : std::string());
        }
        if (!t || (t == th && t->id == themeId)) return;
        applyTheme(*t);
    }
    void applyTheme(const lr::client2d::Theme2d& t) {
        th = &t;
        themeId = t.id;
        auto k = [&](const char* n) { return tc(t.colour(n)); };
        pal::panel = k("panel"), pal::panel2 = k("panel2"), pal::fd = k("fd"), pal::fl = k("fl"), pal::acc = k("acc"), pal::acc2 = k("acc2");
        pal::onAcc = k("on_acc"), pal::warn = k("warn"), pal::magic = k("magic");
        pal::walnut = pal::panel;
        pal::walnutD = mixc(pal::panel, pal::fd, 0.45f);
        pal::leather = pal::panel2;
        pal::leatherD = mixc(pal::panel2, pal::fd, 0.4f);
        pal::bronze = pal::fl;
        pal::bronzeL = mixc(pal::fl, ui::Colour(1, 1, 1, 1), 0.35f);
        pal::gold = pal::acc;
        pal::text = k("ink");
        pal::dim = k("dim");
        pal::bad = k("bad");
        pal::good = k("good");
        pal::mid = pal::warn;
        pal::out = pal::fd;
        // the heading face of the culture (assets/fonts); the body face when it is missing
        fontBold = fontFace;
        if (!t.headFont.empty()) {
            auto it = headFaces.find(t.headFont);
            if (it == headFaces.end()) it = headFaces.emplace(t.headFont, ui::FontFace::load(root / "assets/fonts" / t.headFont)).first;
            if (it->second) fontBold = it->second;
        }
        if (fontFace) ui.setFont(fontFace, fontBold, bodyPx * U, 1.0f);
        skin();
        std::cout << "window: theme " << t.id << std::endl;
    }
    const lr::client2d::Theme2d& theme() const override { return th ? *th : theme0; }
    const lr::client2d::Theme2d* themeOf(const std::string& culture) const override { return themes.empty() ? nullptr : themes.forCulture(culture); }
    void previewTheme(const std::string& culture) override { themePreview = culture; }
    std::string word(const std::string& w) const override {
        const auto it = theme().words.find(w);
        return it == theme().words.end() ? w : L(it->second);
    }
    const Json& hudV2() const override { return HV2; }
    // a picture of pixels into the atlas once (the theme's tiles and icons)
    Sprite pixelSprite(const std::string& key, int w, int h, const std::function<Rgba(int, int)>& at) {
        if (const Sprite* s = atlas.find(key)) return *s;
        Pixels p;
        p.size = std::max(w, h);
        p.px.assign(std::size_t(p.size) * std::size_t(p.size), 0);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) p.px[std::size_t(y) * std::size_t(p.size) + std::size_t(x)] = at(x, y);
        return atlas.put(key, p);
    }
    static Rgba argb(lr::client2d::Rgba32 v) { return (v & 0xff) << 24 | v >> 8; }
    // `s` (its top left w x h art pixels) tiled over r at `k` screen pixels an art pixel
    void tile(const Sprite& s, int w, int h, float k, const ui::Rect& r) {
        if (!s) return;
        const float tw = float(w) * k, thh = float(h) * k;
        for (float y = r.y; y < r.bottom() - 0.5f; y += thh)
            for (float x = r.x; x < r.right() - 0.5f; x += tw) {
                const float cw = std::min(tw, r.right() - x), ch = std::min(thh, r.bottom() - y);
                Sprite part = s;
                part.src.w = float(w) * cw / tw;
                part.src.h = float(h) * ch / thh;
                blit(part, x, y, cw, ch);
            }
    }
    // --- LR-193: the themes' drawn art (content/ui/art/<id>.json + .png) ----------------------
    struct ArtSet {
        lr::client2d::ThemeArt a;
        SDL_Texture* tex = nullptr;
    };
    std::map<std::string, ArtSet> arts;   // by the theme's "art"
    void loadArts() {
        for (auto& [k, a] : arts)
            if (a.tex) SDL_DestroyTexture(a.tex);
        arts.clear();
        for (const auto& kv : panelTex)
            if (kv.second) SDL_DestroyTexture(kv.second);
        panelTex.clear();
        const auto dir = root / "content/ui/art";
        for (const std::string& id : themes.ids()) {
            const lr::client2d::Theme2d* t = themes.find(id);
            if (!t || t->art.empty() || arts.count(t->art)) continue;
            ArtSet set;
            set.a = lr::client2d::themeArtFromJson(parseOr(readText(dir / (t->art + ".json")), Json::object()));
            if (set.a.image.empty()) continue;
            if (SDL_Surface* sf = IMG_Load((dir / set.a.image).string().c_str())) {
                set.tex = SDL_CreateTextureFromSurface(ren, sf);
                SDL_DestroySurface(sf);
            }
            if (!set.tex) {
                SDL_Log("ui art %s: %s", t->art.c_str(), SDL_GetError());
                continue;
            }
            SDL_SetTextureScaleMode(set.tex, SDL_SCALEMODE_NEAREST);
            SDL_SetTextureBlendMode(set.tex, SDL_BLENDMODE_BLEND);
            arts.emplace(t->art, std::move(set));
        }
    }
    const ArtSet* artNow() const {
        const std::string& a = theme().art;
        if (a.empty()) return nullptr;
        const auto it = arts.find(a);
        return it == arts.end() ? nullptr : &it->second;
    }
    float artK() const {
        const ArtSet* s = artNow();
        return std::max(1.0f, std::round(float(s ? s->a.scale : 1) * U));
    }
    // the frame is drawn from the art on a panel big enough for its corners
    bool ornate(const ui::Rect& r) const {
        const ArtSet* s = artNow();
        if (!s || !s->a.hasFrame()) return false;
        const float c = float(s->a.corner) * artK();
        return r.w >= 4 * c && r.h >= 3 * c;
    }
    // a part's art pixels [sx, sx+sw) x [sy, sy+sh) onto the screen rect
    void artBlit(const ArtSet& s, const lr::client2d::ThemeArt::Box& b, float sx, float sy, float sw, float sh, const ui::Rect& d, float alpha = 1.0f) {
        if (sw <= 0 || sh <= 0 || d.w <= 0 || d.h <= 0) return;
        const SDL_FRect src{float(b.x) + sx, float(b.y) + sy, sw, sh};
        const SDL_FRect dst{d.x, d.y, d.w, d.h};
        if (alpha != 1.0f) SDL_SetTextureAlphaModFloat(s.tex, alpha);
        SDL_RenderTexture(ren, s.tex, &src, &dst);
        if (alpha != 1.0f) SDL_SetTextureAlphaModFloat(s.tex, 1.0f);
        ui.ink(d);
    }
    // a part tiled over r at k screen px an art px (the last tile cut)
    void artTile(const ArtSet& s, const std::string& part, const ui::Rect& r, float k) {
        const auto it = s.a.parts.find(part);
        if (it == s.a.parts.end()) return;
        const auto& b = it->second;
        const float tw = float(b.w) * k, thh = float(b.h) * k;
        for (float y = r.y; y < r.bottom() - 0.5f; y += thh)
            for (float x = r.x; x < r.right() - 0.5f; x += tw) {
                const float cw = std::min(tw, r.right() - x), ch = std::min(thh, r.bottom() - y);
                artBlit(s, b, 0, 0, cw / k, ch / k, {x, y, cw, ch});
            }
    }
    void artPart(const ArtSet& s, const std::string& part, float x, float y, float k) {
        const auto it = s.a.parts.find(part);
        if (it == s.a.parts.end()) return;
        const auto& b = it->second;
        artBlit(s, b, 0, 0, float(b.w), float(b.h), {x, y, float(b.w) * k, float(b.h) * k});
    }
    // the nine parts of the frame over r: the fill, the bands tiled between the corners, the corners
    void artFrame(const ArtSet& s, const ui::Rect& r, float k) {
        const auto& a = s.a;
        const float c = float(a.corner) * k, t = float(a.top) * k, bo = float(a.bottom) * k, l = float(a.left) * k, ri = float(a.right) * k;
        fill(r.x + l / 2, r.y + t / 2, r.w - (l + ri) / 2, r.h - (t + bo) / 2, tc(a.panel));
        artTile(s, "frame_fill", {r.x + l, r.y + t, r.w - l - ri, r.h - t - bo}, k);
        artTile(s, "frame_t", {r.x + c, r.y, r.w - 2 * c, t}, k);
        artTile(s, "frame_b", {r.x + c, r.bottom() - bo, r.w - 2 * c, bo}, k);
        artTile(s, "frame_l", {r.x, r.y + c, l, r.h - 2 * c}, k);
        artTile(s, "frame_r", {r.right() - ri, r.y + c, ri, r.h - 2 * c}, k);
        artPart(s, "frame_tl", r.x, r.y, k);
        artPart(s, "frame_tr", r.right() - c, r.y, k);
        artPart(s, "frame_bl", r.x, r.bottom() - c, k);
        artPart(s, "frame_br", r.right() - c, r.bottom() - c, k);
    }
    float frameIn(const ui::Rect& r) const override {
        if (ornate(r)) return float(artNow()->a.band()) * artK();
        return float(theme().border) * U;
    }
    // a plate across r: its ends kept in proportion to its height, its plain middle stretched; a
    // plate too short for its ends is drawn whole into r
    bool artPlate(const std::string& part, const ui::Rect& r) override {
        const ArtSet* s = artNow();
        if (!s || r.w <= 0 || r.h <= 0) return false;
        const auto it = s->a.parts.find(part);
        if (it == s->a.parts.end()) return false;
        const auto& b = it->second;
        const float ky = r.h / float(b.h), e = float(s->a.end(part)), ew = std::round(e * ky);
        if (r.w < 2 * ew + 2 || e * 2 >= float(b.w) - 1) {
            artBlit(*s, b, 0, 0, float(b.w), float(b.h), r);
            return true;
        }
        artBlit(*s, b, 0, 0, e, float(b.h), {r.x, r.y, ew, r.h});
        artBlit(*s, b, float(b.w) - e, 0, e, float(b.h), {r.right() - ew, r.y, ew, r.h});
        if (const auto m = s->a.mids.find(part); m != s->a.mids.end() && float(m->second) < float(b.w) - 2 * e - 4) {
            // a kept middle: the line between the ends and it stretched from just inside each end
            const float mw = float(m->second), mx0 = std::floor((float(b.w) - mw) / 2), mww = std::round(mw * ky);
            const float cx = std::round(r.x + (r.w - mww) / 2);
            if (cx - (r.x + ew) > 0) {
                artBlit(*s, b, e + 1, 0, 2, float(b.h), {r.x + ew, r.y, cx - (r.x + ew), r.h});
                artBlit(*s, b, float(b.w) - e - 3, 0, 2, float(b.h), {cx + mww, r.y, r.right() - ew - (cx + mww), r.h});
                artBlit(*s, b, mx0, 0, mw, float(b.h), {cx, r.y, mww, r.h});
                return true;
            }
        }
        const float mid = std::floor(float(b.w) / 2) - 1;
        artBlit(*s, b, mid, 0, 2, float(b.h), {r.x + ew, r.y, r.w - 2 * ew, r.h});
        return true;
    }
    ui::Colour artInk(const std::string& part, const ui::Colour& fallback) const override {
        const ArtSet* s = artNow();
        if (!s) return fallback;
        const auto it = s->a.inks.find(part);
        return it == s->a.inks.end() ? fallback : tc(it->second);
    }
    bool artPiece(const std::string& part, float cx, float cy) override {
        const ArtSet* s = artNow();
        if (!s || !s->a.has(part)) return false;
        const auto& b = s->a.parts.at(part);
        const float k = artK();
        artPart(*s, part, std::round(cx - float(b.w) * k / 2), std::round(cy - float(b.h) * k / 2), k);
        return true;
    }
    float artW(const std::string& part) const override {
        const ArtSet* s = artNow();
        return s && s->a.has(part) ? float(s->a.parts.at(part).w) * artK() : 0;
    }
    float artH(const std::string& part) const override {
        const ArtSet* s = artNow();
        return s && s->a.has(part) ? float(s->a.parts.at(part).h) * artK() : 0;
    }
    // the engine's buttons and toggles on the theme's plate (ui::Theme::buttonSkin): wide enough
    // ones only, and not the tall cards; under the mouse lit, disabled faded
    bool buttonPlate(const ui::Rect& r, int state, ui::Colour* ink) {
        const ArtSet* s = artNow();
        if (!s) return false;
        const std::string part = state == 2 && s->a.has("button_lit") ? "button_lit" : "button";
        if (!s->a.has(part)) return false;
        const auto& b = s->a.parts.at(part);
        if (r.w > 0 && (r.w < r.h * 1.6f || r.h > float(b.h) * artK() * 2.2f)) return false;
        if (ink && state != 3) *ink = artInk(part, *ink);
        if (r.w <= 0 || r.h <= 0) return true;   // asked only
        if (state == 3) {
            SDL_SetTextureAlphaModFloat(s->tex, 0.5f);
            artPlate(part, r);
            SDL_SetTextureAlphaModFloat(s->tex, 1.0f);
            return true;
        }
        artPlate(part, r);
        if (state == 1) {   // lit: the plate once more, added
            SDL_SetTextureBlendMode(s->tex, SDL_BLENDMODE_ADD);
            SDL_SetTextureAlphaModFloat(s->tex, 0.18f);
            artPlate(part, r);
            SDL_SetTextureAlphaModFloat(s->tex, 1.0f);
            SDL_SetTextureBlendMode(s->tex, SDL_BLENDMODE_BLEND);
        }
        return true;
    }

    // the themed frame (design: a dark border, a lit line of the frame colour, a dark seam, the
    // panel with its texture, a drop shadow under it); LR-193: the theme's drawn frame on a big panel
    void panel(const ui::Rect& r0) override {
        const lr::client2d::Theme2d& t = theme();
        if (ornate(r0)) {
            const ArtSet& a = *artNow();
            const ui::Rect r{std::round(r0.x), std::round(r0.y), std::round(r0.w), std::round(r0.h)};
            if (t.shadow > 0) fill(r.x + 4 * U, r.bottom(), r.w - 8 * U, std::round(float(t.shadow) * U), ui::Colour(0, 0, 0, t.shadowAlpha));
            // drawn once into a texture of the panel's size (as LR-192's textured panels)
            const int iw = int(r.w), ih = int(r.h);
            const std::string key = "art:" + t.art + ":" + std::to_string(iw) + "x" + std::to_string(ih) + ":" + std::to_string(int(artK()));
            if (!panelTex.count(key) && panelTex.size() > 160) {   // bounded, as below
                for (auto& [k2, tex] : panelTex)
                    if (tex) SDL_DestroyTexture(tex);
                panelTex.clear();
            }
            SDL_Texture*& pt = panelTex[key];
            if (!pt && iw > 0 && ih > 0) {
                pt = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, iw, ih);
                if (pt) {
                    SDL_SetTextureScaleMode(pt, SDL_SCALEMODE_NEAREST);
                    SDL_SetTextureBlendMode(pt, SDL_BLENDMODE_BLEND);
                    SDL_Texture* was = SDL_GetRenderTarget(ren);
                    SDL_SetRenderTarget(ren, pt);
                    SDL_SetRenderDrawColor(ren, 0, 0, 0, 0);
                    SDL_RenderClear(ren);
                    artFrame(a, {0, 0, r.w, r.h}, artK());
                    SDL_SetRenderTarget(ren, was);
                }
            }
            if (pt) {
                const SDL_FRect dst{r.x, r.y, r.w, r.h};
                SDL_RenderTexture(ren, pt, nullptr, &dst);
                ui.ink(r);
            } else artFrame(a, r, artK());
            ui.claim(r);
            return;
        }
        const ui::Rect r{std::round(r0.x), std::round(r0.y), std::round(r0.w), std::round(r0.h)};
        const float b = std::round(float(t.border) * U), i = std::round(float(t.inner) * U), s = std::round(float(t.seam) * U);
        if (t.shadow > 0) fill(r.x, r.bottom(), r.w, std::round(float(t.shadow) * U), ui::Colour(0, 0, 0, t.shadowAlpha));
        fill(r.x, r.y, r.w, r.h, pal::fd);
        fill(r.x + b, r.y + b, r.w - 2 * b, r.h - 2 * b, pal::fl);
        fill(r.x + b + i, r.y + b + i, r.w - 2 * (b + i), r.h - 2 * (b + i), pal::fd);
        const ui::Rect in{r.x + b + i + s, r.y + b + i + s, r.w - 2 * (b + i + s), r.h - 2 * (b + i + s)};
        fill(in.x, in.y, in.w, in.h, pal::panel);
        // the design's texture lies under the inner lines too: from the border in
        if (!t.texture.empty()) {
            const Sprite tx = pixelSprite("tt:" + t.id, t.texW, t.texH, [&](int x, int y) {
                // the rects composed over each other ("over"), as the page draws them
                float ra = 0, rr = 0, rg = 0, rb = 0;
                for (const auto& q : t.texture)
                    if (x >= q.x && x < q.x + q.w && y >= q.y && y < q.y + q.h) {
                        const float a = float(q.c & 0xff) / 255.0f;
                        rr = float(q.c >> 24 & 0xff) * a + rr * (1 - a), rg = float(q.c >> 16 & 0xff) * a + rg * (1 - a);
                        rb = float(q.c >> 8 & 0xff) * a + rb * (1 - a), ra = a + ra * (1 - a);
                    }
                if (ra <= 0) return Rgba(0);
                return Rgba(std::lround(ra * 255)) << 24 | Rgba(std::lround(rr / ra)) << 16 | Rgba(std::lround(rg / ra)) << 8 | Rgba(std::lround(rb / ra));
            });
            // LR-192: the tiled texture of a panel of this size is drawn once into a texture and
            // then put down whole (hundreds of tiles a panel made the HUD cost ms a frame)
            const int iw = int(in.w), ih = int(in.h);
            if (iw > 0 && ih > 0) {
                const std::string key = t.id + ":" + std::to_string(iw) + "x" + std::to_string(ih);
                SDL_Texture*& pt = panelTex[key];
                if (!pt) {
                    if (panelTex.size() > 160) {   // a bounded cache: sizes come and go with windows
                        for (auto& [k2, tex] : panelTex)
                            if (tex && k2 != key) SDL_DestroyTexture(tex), tex = nullptr;
                        std::erase_if(panelTex, [&](const auto& e) { return e.first != key; });
                    }
                    pt = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, iw, ih);
                    if (pt) {
                        SDL_SetTextureScaleMode(pt, SDL_SCALEMODE_NEAREST);
                        SDL_SetTextureBlendMode(pt, SDL_BLENDMODE_BLEND);
                        SDL_Texture* was = SDL_GetRenderTarget(ren);
                        SDL_SetRenderTarget(ren, pt);
                        SDL_SetRenderDrawColor(ren, 0, 0, 0, 0);
                        SDL_RenderClear(ren);
                        tile(tx, t.texW, t.texH, std::max(1.0f, std::round(float(t.texScale) * U)), {0, 0, in.w, in.h});
                        SDL_SetRenderTarget(ren, was);
                    }
                }
                if (pt) {
                    const SDL_FRect dst{in.x, in.y, float(iw), float(ih)};
                    SDL_RenderTexture(ren, pt, nullptr, &dst);
                } else tile(tx, t.texW, t.texH, std::max(1.0f, std::round(float(t.texScale) * U)), in);
            }
        }
        ui.claim(r);
    }
    std::map<std::string, SDL_Texture*> panelTex;   // LR-192: the panels' textures by theme and size
    struct Layer {
        SDL_Texture* tex = nullptr;
        std::string key;
        int w = 0, h = 0;
    };
    std::map<std::string, Layer> layers;   // LR-192
    void layer(const std::string& name, const std::string& key, const std::function<void()>& draw) override {
        Layer& l = layers[name];
        const std::string k = key + "|" + theme().id + "|" + std::to_string(W) + "x" + std::to_string(H);
        if (!l.tex || l.w != W || l.h != H) {
            if (l.tex) SDL_DestroyTexture(l.tex);
            l.tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, W, H);
            l.w = W, l.h = H, l.key.clear();
            if (l.tex) {
                SDL_SetTextureScaleMode(l.tex, SDL_SCALEMODE_NEAREST);
                SDL_SetTextureBlendMode(l.tex, SDL_BLENDMODE_BLEND);
            }
        }
        if (!l.tex) {   // no target textures: draw as before
            draw();
            return;
        }
        if (l.key != k) {
            SDL_Texture* was = SDL_GetRenderTarget(ren);
            SDL_SetRenderTarget(ren, l.tex);
            SDL_SetRenderDrawColor(ren, 0, 0, 0, 0);
            SDL_RenderClear(ren);
            draw();
            SDL_SetRenderTarget(ren, was);
            l.key = k;
        }
        SDL_RenderTexture(ren, l.tex, nullptr, nullptr);
    }
    float ornament(float x, float y, float w) override {
        if (const ArtSet* a = artNow(); a && a->a.has("band")) {   // LR-193: the drawn frieze
            const float k = artK(), h = float(a->a.parts.at("band").h) * k;
            artTile(*a, "band", {std::round(x), std::round(y), std::round(w), h}, k);
            return h;
        }
        const lr::client2d::Theme2d& t = theme();
        if (t.ornament.empty()) return 0;
        const float k = std::max(1.0f, std::round(float(t.ornamentScale) * U));
        const Sprite s = pixelSprite("to:" + t.id, t.ornamentW(), t.ornamentH(), [&](int x, int y) {
            const auto it = t.ornamentColours.find(t.ornament[std::size_t(y)][std::size_t(x)]);
            return it == t.ornamentColours.end() ? Rgba(0) : argb(it->second);
        });
        const float h = float(t.ornamentH()) * k;
        tile(s, t.ornamentW(), t.ornamentH(), k, {std::round(x), std::round(y), std::round(w), h});
        return h;
    }
    void glyph(const std::string& icon, float x, float y, float size, const ui::Colour& c1, const ui::Colour& c2, float alpha = 1.0f) override {
        const Json& all = HV2I.value("icons", Json::object());
        const Json* rows = all.contains(icon) ? &all[icon] : all.contains("eye") ? &all["eye"] : nullptr;
        if (!rows || !rows->is_array()) return;
        auto hex8 = [](const ui::Colour& c) {
            char b[16];
            std::snprintf(b, sizeof b, "%02x%02x%02x%02x", int(c.r * 255), int(c.g * 255), int(c.b * 255), int(c.a * 255));
            return std::string(b);
        };
        const int n = int(rows->size()), top = std::max(0, (12 - n) / 2);   // shorter icons sit in the middle
        const Rgba a1 = Rgba(std::lround(c1.a * 255)) << 24 | Rgba(std::lround(c1.r * 255)) << 16 | Rgba(std::lround(c1.g * 255)) << 8 | Rgba(std::lround(c1.b * 255));
        const Rgba a2 = Rgba(std::lround(c2.a * 255)) << 24 | Rgba(std::lround(c2.r * 255)) << 16 | Rgba(std::lround(c2.g * 255)) << 8 | Rgba(std::lround(c2.b * 255));
        const Sprite s = pixelSprite("tg:" + icon + hex8(c1) + hex8(c2), 12, 12, [&](int px, int py) {
            const int ry = py - top;
            if (ry < 0 || ry >= n || !(*rows)[std::size_t(ry)].is_string()) return Rgba(0);
            const std::string& row = (*rows)[std::size_t(ry)].get_ref<const std::string&>();
            const char ch = std::size_t(px) < row.size() ? row[std::size_t(px)] : '.';
            return ch == '#' ? a1 : ch == '+' ? a2 : Rgba(0);
        });
        // whole art pixels: the size snapped to a multiple of 12 (at least 12), centred
        const float k = std::max(1.0f, std::round(size / 12.0f)), sz = 12 * k;
        blit(s, std::round(x + (size - sz) / 2), std::round(y + (size - sz) / 2), sz, sz, alpha);
    }
    void head(float x, float y, const std::string& s, const ui::Colour& c, float px) override {
        if (lay.on && !s.empty()) layCheck({x, y, headW(s, px), textH(px)}, s, true);
        ui.text(x, y, s, c, fs(px), true);
    }
    // --- LR-197: the layout check ------------------------------------------------------------
    // LR_2D_LAYOUT_CHECK=1 walks every window (and its tabs), the HUD and its drawers in every
    // culture theme at 1280x720, 1920x1080 and 2560x1440; what a window draws must lie inside
    // its frame's inside, what the HUD draws inside the screen, and no two texts may overlap.
    // The findings go to stdout ("layout: ..."), the count last; the run then quits.
    struct Lay {
        bool on = false, record = false;
        std::string scope;
        ui::Rect bounds{};
        std::vector<std::pair<ui::Rect, std::string>> texts;
        std::map<std::string, int> issues;   // a finding -> how often
        mutable std::map<std::string, std::set<std::string>> cuts;   // LR-205: a view -> the texts cut short in it
        // LR-199, the density: per screen size, a view's area (its frame's inside, a share of the
        // screen), its texts and their height summed over the recorded views
        struct Dens { double area = 0, texts = 0, textH = 0; int views = 0; };
        std::map<std::string, Dens> dens;
        std::map<std::string, double> densPx;   // the screen's pixels per size
        std::string densKey;
    } lay;
    // the walk: each step a theme, a size, a window (and tab) or a HUD drawer; laid out 4 frames, the 4th recorded
    struct LayStep {
        std::string theme;
        int w = 0, h = 0;
        std::string screen, tab, drawer;
    };
    std::vector<LayStep> layPlan;
    std::size_t layAt = 0;
    int layFrame = 0;
    void layoutDriver() {
        static bool init = false;
        if (!init) {
            init = true;
            if (!SDL_getenv("LR_2D_LAYOUT_CHECK")) return;
            lay.on = true;
            const std::vector<std::pair<std::string, std::string>> scr = {
                {"", ""}, {"", "journal"}, {"", "gods"}, {"sheet", "overview"}, {"sheet", "things"}, {"sheet", "skills"}, {"sheet", "relations"},
                {"sheet", "chronicle"}, {"settle", "overview"}, {"settle", "rights"}, {"settle", "zones"}, {"settle", "orders"}, {"settle", "build"},
                {"colony", ""}, {"workshop", "bench"}, {"workshop", "things"}, {"dynasty", ""}, {"death", ""}, {"menu", ""}, {"lineage", ""}, {"worldset", ""},
                {"new", ""}, {"map", ""}, {"culture", ""}, {"chronicle", ""}, {"talk", ""}, {"talk", "wheel"}, {"talk", "wheel_tone"}, {"trade", ""}, {"build", ""},
                {"settings", "game"}, {"settings", "keys"}, {"pick", "newcomer"}};   // LR-205
            std::vector<std::string> themesL = {"hellenic", "assyrian", "egyptian", "steppe", "northern", "forest"};
            if (const char* t = SDL_getenv("LR_2D_LAYOUT_THEMES")) {
                themesL.clear();
                std::stringstream ss(t);
                for (std::string x; std::getline(ss, x, ',');) themesL.push_back(x);
            }
            // LR-247: LR_2D_LAYOUT_SCREENS=talk,trade walks only those windows (a drawer by its name)
            std::set<std::string> only;
            if (const char* o = SDL_getenv("LR_2D_LAYOUT_SCREENS")) {
                std::stringstream ss(o);
                for (std::string x; std::getline(ss, x, ',');) only.insert(x);
            }
            for (const auto& [w0, h0] : std::vector<std::pair<int, int>>{{1280, 720}, {1920, 1080}, {2560, 1440}})
                for (const auto& th : themesL)
                    for (const auto& [s, tb] : scr) {
                        if (!only.empty() && !only.count(s.empty() ? tb : s)) continue;
                        LayStep st;
                        st.theme = th, st.w = w0, st.h = h0;
                        if (s.empty()) st.drawer = tb;
                        else st.screen = s, st.tab = tb;
                        layPlan.push_back(st);
                    }
        }
        if (!lay.on || people.empty() || me < 0) return;
        lay.record = false;
        if (layAt >= layPlan.size()) {
            for (const auto& [k, d] : lay.dens)
                if (d.views > 0) {
                    char b[200];
                    std::snprintf(b, sizeof b, "layout: density %s: %d views, window %.1f%% of the screen, %.1f texts a view, %.1f texts a 100k px, text %.1f px high",
                                  k.c_str(), d.views, 100.0 * d.area / d.views, d.texts / d.views, d.area > 0 ? d.texts / d.area / (double(lay.densPx[k]) / 1e5) : 0.0,
                                  d.texts > 0 ? d.textH / d.texts : 0.0);
                    std::cout << b << std::endl;
                }
            for (const auto& [k, c] : lay.cuts) std::cout << "layout: cut texts " << k << ": " << c.size() << std::endl;   // LR-205
            int n = 0;
            for (const auto& [k, c] : lay.issues) {
                std::cout << "layout: " << k << " (x" << c << ")" << std::endl;
                ++n;
            }
            std::cout << "layout: " << n << " findings in " << layPlan.size() << " views" << std::endl;
            lay.on = false;
            post("/api/quit", {{"autosave", false}});
            return;
        }
        const LayStep& st = layPlan[layAt];
        if (layFrame == 0) {
            std::cout << "layout step " << layAt << ": " << st.w << "x" << st.h << " " << st.theme << " " << (st.screen.empty() ? "drawer " + st.drawer : st.screen + "/" + st.tab) << std::endl;
            if (themeForce != st.theme) themeForce = st.theme, themeId.clear();
            if (W != st.w || H != st.h) {
                SDL_RestoreWindow(win);
                SDL_SetWindowSize(win, st.w, st.h);
            }
            screens->closeAll();
            menuOpen = false;
            hudV2Drawer(st.drawer);
            if (!st.screen.empty()) {
                Json arg;
                if (st.screen == "death") arg = -1;
                if (st.screen == "talk" || st.screen == "trade") {   // the nearest other person
                    double best = 1e18;
                    if (const Json* mp = person(me))
                        for (const Json& p : people)
                            if (str(p, "sp").empty() && flag(p, "alive") && ident(p, "id") != me) {
                                const double dd = std::hypot(num(p, "x") - num(*mp, "x"), num(p, "y") - num(*mp, "y"));
                                if (dd < best) best = dd, arg = ident(p, "id");
                            }
                }
                screens->open(st.screen, arg);
                if (!st.tab.empty() && screens->top()) screens->top()->tab = st.tab;
            }
        }
        ++layFrame;
        if (layFrame == 4) lay.record = true;
        if (layFrame >= 5) {
            if (W != st.w || H != st.h) ++lay.issues["window " + std::to_string(st.w) + "x" + std::to_string(st.h) + " came out " + std::to_string(W) + "x" + std::to_string(H)];
            layFrame = 0;
            ++layAt;
        }
    }
    void layoutScope(const std::string& scope, const ui::Rect& bounds) override {
        lay.scope = scope;
        lay.bounds = bounds;
        lay.texts.clear();
        lay.densKey.clear();
        // the windows' density (the HUD's scope is the whole screen: not a window)
        if (lay.record && !scope.empty() && scope != "hud" && bounds.w > 0 && bounds.h > 0) {
            lay.densKey = std::to_string(W) + "x" + std::to_string(H);
            auto& d = lay.dens[lay.densKey];
            lay.densPx[lay.densKey] = double(W) * H;
            d.area += double(bounds.w) * bounds.h / (double(W) * H);
            ++d.views;
        }
    }
    float minHit() const override { return minHitPx; }
    // LR-199: something the player clicks or points at: never smaller than ui.min_hit_px
    void layoutHit(const ui::Rect& r) override {
        if (!lay.record || lay.scope.empty() || r.w <= 0 || r.h <= 0) return;
        if (r.h < minHitPx - 0.5f || r.w < minHitPx - 0.5f) {
            char d[120];
            std::snprintf(d, sizeof d, "hit too small %.0fx%.0f (min %.0f) at %.0f,%.0f", r.w, r.h, minHitPx, r.x, r.y);
            ++lay.issues[lay.scope + " " + std::to_string(W) + "x" + std::to_string(H) + " " + theme().id + ": " + d];
        }
    }
    void layCheck(const ui::Rect& r0, const std::string& what, bool isText) {
        if (!lay.record || lay.scope.empty() || r0.w <= 0 || r0.h <= 0) return;
        ui::Rect r = r0;
        // a part clipped away (a scrolled list) is not seen: only its visible part counts
        if (SDL_RenderClipEnabled(ren)) {
            SDL_Rect cl;
            if (SDL_GetRenderClipRect(ren, &cl)) {
                const float x0 = std::max(r.x, float(cl.x)), y0 = std::max(r.y, float(cl.y));
                const float x1 = std::min(r.right(), float(cl.x + cl.w)), y1 = std::min(r.bottom(), float(cl.y + cl.h));
                if (x1 <= x0 || y1 <= y0) return;
                r = {x0, y0, x1 - x0, y1 - y0};
            }
        }
        const float tol = 1.5f;
        const ui::Rect& b = lay.bounds;
        const std::string tag = lay.scope + " " + std::to_string(W) + "x" + std::to_string(H) + " " + theme().id + ": ";
        char d[96];
        if (r.x < b.x - tol || r.y < b.y - tol || r.right() > b.right() + tol || r.bottom() > b.bottom() + tol) {
            std::snprintf(d, sizeof d, "out of bounds by L%.0f T%.0f R%.0f B%.0f", std::max(0.0f, b.x - r.x), std::max(0.0f, b.y - r.y),
                          std::max(0.0f, r.right() - b.right()), std::max(0.0f, r.bottom() - b.bottom()));
            char at[64];
            std::snprintf(at, sizeof at, " box %.0f,%.0f %.0fx%.0f", r0.x, r0.y, r0.w, r0.h);
            ++lay.issues[tag + d + (isText ? " text \"" + what.substr(0, 40) + "\"" : std::string(at))];
        }
        if (!isText) return;
        if (r0.h < minTextH - 0.25f) {   // LR-199: too small to read
            char d[80];
            std::snprintf(d, sizeof d, "text too small (%.1f px high, min %.0f)", r0.h, minTextH);
            ++lay.issues[tag + d + " \"" + what.substr(0, 30) + "\""];
        }
        if (!lay.densKey.empty()) {
            auto& dn = lay.dens[lay.densKey];
            dn.texts += 1;
            dn.textH += r0.h;
        }
        for (const auto& [t, s] : lay.texts) {
            const float ix = std::min(t.right(), r.right()) - std::max(t.x, r.x), iy = std::min(t.bottom(), r.bottom()) - std::max(t.y, r.y);
            if (ix <= 2 || iy <= 2) continue;
            if (s == what && std::abs(t.x - r.x) < 3 && std::abs(t.y - r.y) < 3) continue;   // a shadow, a redraw
            if (ix * iy < 0.25f * std::min(t.w * t.h, r.w * r.h)) continue;
            ++lay.issues[tag + "texts overlap: \"" + s.substr(0, 30) + "\" / \"" + what.substr(0, 30) + "\""];
        }
        lay.texts.push_back({r, what});
    }
    float headW(const std::string& s, float px) const override { return ui.textWidth(s, fs(px), true); }

    void loadStatic() {
        ST = get("/api/static");
        if (!ST.is_object()) ST = Json::object();
        const Json strings = ST.value("ui", Json::object());   // kept: items() of a temporary dangles
        for (const auto& [k, v] : strings.items())
            if (v.is_string()) UI[k] = v.get<std::string>();
        const auto dir = root / "content/sprites_2d";
        loadMenuBg();   // LR-356
        sprites.load(parseOr(readText(dir / "sprites.json"), Json::object()));
        MAP = parseOr(readText(dir / "map2d.json"), Json::object());
        loadPawnParts();   // LR-139: hair, beards, ears, builds... as data
        RES = parseOr(readText(dir / "resources.json"), Json());
        LOOK = parseOr(readText(dir / "craft2d.json"), Json::object());
        atmos.configure(parseOr(readText(dir / "sky2d.json"), Json::object()));
        sprites.merge(LOOK);
        sprites.merge(parseOr(readText(dir / "crops2d.json"), Json::object()));   // AL-112: fields and gardens
        sprites.merge(parseOr(readText(dir / "transport2d.json"), Json::object()));   // LR-159: mounts and vehicles
        trSize.clear();
        CLIFFS = parseOr(readText(dir / "cliffs2d.json"), Json::object());   // LR-156: cliffs of the relief
        V3J = parseOr(readText(dir / "view3d.json"), Json::object());
        icfg = lr::client2d::loadInteriorCfg(parseOr(readText(dir / "interior_focus.json"), Json::object()));   // LR-303
        underKit = lr::under3d::loadKit(parseOr(readText(dir / "under3d.json"), Json::object()));   // LR-311
        loadView3d(V3J);   // LR-178: the 3D view
        loadWalls3d(dir);   // LR-179: wall modules as billboards
        loadBuildMats(dir);   // LR-180: materials of the procedural buildings
        loadHouses3d(dir);    // LR-242: the procedural 3D houses
        loadDecals(dir);
        PAINT = parseOr(readText(dir / "terrain_paint.json"), Json::object());   // LR-179: the painted terrain
        paintDir = dir;
        loadPaint();
        NATURE = parseOr(readText(dir / "nature2d.json"), Json::object());   // LR-179: upright nature, scatter
        loadNatureRules(parseOr(readText(dir / ".." / "world" / "nature.json"), Json::object()));   // LR-200: what of it is a thing of the sim
        sprites.merge(NATURE);
        loadDecor3d(dir);   // LR-265: before the rules, which keep only the pictures there are
        loadNatureArt(dir);
        loadNature();
        sprites.merge(CLIFFS);
        HUD = parseOr(readText(dir / "hud2d.json"), Json::object());   // LR-137: the pixel HUD
        FIGHT = parseOr(readText(dir / "combat2d.json"), Json::object());   // LR-152: the combat state
        RITES = parseOr(readText(dir / "rites2d.json"), Json::object());   // LR-171: rites and intimacy shown
        fights.configure(FIGHT);
        sprites.merge(HUD);
        WLOOK = parseOr(readText(dir / "worldmap2d.json"), Json::object());   // LR-153: the world map
        sprites.merge(WLOOK);
        loadThemes();   // LR-177
        for (const auto& a : MAP.value("acts", Json::array()))
            if (a.is_array() && a.size() >= 2) try {
                    actsRe.push_back({std::regex(a[0].get<std::string>(), std::regex::ECMAScript), a[1].get<std::string>()});
                } catch (...) {
                }
        for (const auto& h : MAP.value("hidden", Json::array()))
            if (h.is_string()) hidden.insert(h.get<std::string>());
        SDL_SetWindowTitle(win, L("ui2d.title").c_str());
        std::cout << "window: static " << ST.size() << " keys, " << UI.size() << " strings, map " << MAP.size() << " keys" << std::endl;
        for (const auto& s : ST.value("settlements", Json::array()))
            if (str(s, "mode") == "full" || camX == 0) {
                camX = num(s, "x");
                camY = num(s, "y");
                if (str(s, "mode") == "full") break;
            }
        slots = {Slot{"act", "chat", true}, Slot{"goal", "eat"}, Slot{"goal", "drink"}, Slot{"goal", "rest"}, Slot{}, Slot{}, Slot{}, Slot{}};
        if (useV2) {   // LR-177: the bar holds the special acts of hud_v2.json (prayer, draughts, salve...)
            slots = {};
            std::size_t i = 0;
            for (const auto& h : HV2.value("hotbar", Json::array())) {
                if (i >= slots.size()) break;
                const Json& acts = arr(h, "acts");
                if (!acts.empty() && acts[0].is_string()) slots[i] = Slot{"act", acts[0].get<std::string>(), false};
                ++i;
            }
        }
    }

    // LR-142: the content was reloaded (a JSON changed on disk): read the sprites, the map rules
    // and the HUD again, keep the camera and the quick bar, repaint everything.
    void reloadStatic() {
        waitPaintJobs();   // LR-196
        const double cx = camX, cy = camY;
        const auto keepSlots = slots;
        UI.clear();
        actsRe.clear();
        hidden.clear();
        loadStatic();
        camX = cx;
        camY = cy;
        slots = keepSlots;
        atlas.clear();
        bigAtlas.clear();
        tileStones.clear();
        // LR-355: a chunk's decor points into the scatter rules just reloaded (the setting's own sprites_2d,
        // a hot reload): it is laid out again, never drawn (its shadows, its trees) from the old rules
        for (auto& [k, c] : chunks) {
            repaint(c);
            c.decor.clear(), c.critters.clear(), c.grass.clear();
            c.scattered = false;
        }
        std::cout << "window: data reloaded" << std::endl;
    }

    // LR-179: the scatter rules and the upright sprites of things (nature2d.json)
    // LR-184: the drawn nature (nature_art.json): an atlas at its own scale, rules over nature2d.json's
    void loadNatureArt(const std::filesystem::path& dir) {
        artSprites.clear();
        if (artTex) SDL_DestroyTexture(artTex), artTex = nullptr;
        if (grassTex) SDL_DestroyTexture(grassTex), grassTex = nullptr;
        if (treeTex) SDL_DestroyTexture(treeTex), treeTex = nullptr;
        if (artSnowTex) SDL_DestroyTexture(artSnowTex), artSnowTex = nullptr;
        if (treeSnowTex) SDL_DestroyTexture(treeSnowTex), treeSnowTex = nullptr;
        treeKits.clear(), treeCache.clear();
        NART = parseOr(readText(dir / "nature_art.json"), Json::object());
        if (!NART.is_object() || !NART.contains("sprites")) return;
        if (SDL_Surface* s = IMG_Load((dir / NART.value("image", std::string("nature_art.png"))).string().c_str())) {
            artTex = propTexture(dir, NART, "nature_art.png", s, artLit);
            snowLit.drop();
            if (SDL_Surface* sb = SDL_ConvertSurface(s, SDL_PIXELFORMAT_ARGB8888)) {   // LR-185: the snowy copy
                snowify(sb);
                for (SDL_Texture** t : {&artSnowTex, &treeSnowTex}) {
                    *t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, sb->w, sb->h);
                    if (*t) {
                        SDL_UpdateTexture(*t, nullptr, sb->pixels, sb->pitch);
                        SDL_SetTextureScaleMode(*t, SDL_SCALEMODE_NEAREST), SDL_SetTextureBlendMode(*t, SDL_BLENDMODE_BLEND);
                    }
                }
                if (artLit.on()) snowLit.base = sb, snowLit.nrm = SDL_ConvertSurface(artLit.nrm, SDL_PIXELFORMAT_ARGB8888), snowLit.strength = artLit.strength;
                else SDL_DestroySurface(sb);
            }
            grassTex = SDL_CreateTextureFromSurface(ren, s);
            treeTex = artTex ? SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, s->w, s->h) : nullptr;
            if (treeTex) {
                if (SDL_Surface* b32 = SDL_ConvertSurface(s, SDL_PIXELFORMAT_ARGB8888)) {
                    SDL_UpdateTexture(treeTex, nullptr, b32->pixels, b32->pitch);
                    SDL_DestroySurface(b32);
                }
            }
            SDL_DestroySurface(s);
        }
        if (grassTex) SDL_SetTextureScaleMode(grassTex, SDL_SCALEMODE_NEAREST), SDL_SetTextureBlendMode(grassTex, SDL_BLENDMODE_BLEND);
        if (!artTex) return;
        SDL_SetTextureScaleMode(artTex, SDL_SCALEMODE_NEAREST);
        SDL_SetTextureBlendMode(artTex, SDL_BLENDMODE_BLEND);
        artPpm = std::max(1.0, NART.value("px_per_m", 32.0));
        for (const auto& [n, r] : NART["sprites"].items())
            if (r.is_object()) artSprites[n] = SDL_FRect{float(r.value("x", 0.0)), float(r.value("y", 0.0)), float(r.value("w", 0.0)), float(r.value("h", 0.0))};
        if (treeTex && NART.contains("kits") && NART["kits"].is_object()) {
            SDL_SetTextureScaleMode(treeTex, SDL_SCALEMODE_NEAREST), SDL_SetTextureBlendMode(treeTex, SDL_BLENDMODE_BLEND);
            for (const auto& [name, e] : NART["kits"].items()) {
                TreeKit k;
                auto rect = [&](const Json& n, SDL_FRect& r) {
                    if (!n.is_string()) return false;
                    const auto a = artSprites.find(n.get<std::string>());
                    if (a == artSprites.end()) return false;
                    r = a->second;
                    return true;
                };
                SDL_FRect r;
                const Json tops = e.value("trunk_top", Json::array());
                std::size_t ti = 0;
                for (const auto& n : e.value("trunks", Json::array())) {
                    if (rect(n, r)) k.trunks.push_back(r), k.trunkTop.push_back(ti < tops.size() && tops[ti].is_number() ? tops[ti].get<float>() : 0.0f);
                    ++ti;
                }
                for (const auto& n : e.value("clumps", Json::array()))
                    if (rect(n, r)) k.clumps.push_back(r);
                for (const auto& b : e.value("boughs", Json::array()))
                    if (b.is_object() && rect(b.value("name", Json()), r)) k.boughs.push_back({r, b.value("thick", std::string("left")) == "right"});
                if (const Json sz = e.value("size", Json::array()); sz.is_array() && sz.size() >= 2) k.sizeLo = sz[0].get<double>(), k.sizeHi = sz[1].get<double>();
                k.sway = e.value("sway_m", k.sway);
                static const char* forms[7] = {"round", "crown_high", "tier", "column", "palm", "bush", "bare"};
                const std::string fm = e.value("form", std::string("round"));
                for (int q = 0; q < 7; ++q)
                    if (fm == forms[q]) k.form = q;
                const bool ok = k.form == 5 ? !k.clumps.empty() : k.form == 6 ? !k.trunks.empty() : !k.trunks.empty() && !k.clumps.empty();
                if (ok) treeKits[name] = std::move(k);
            }
        }
        underSnow = UnderSnow{};
        if (const Json us = NART.value("under_snow", Json::object()); us.is_object()) {
            underSnow.on = us.value("on", underSnow.on), underSnow.off = std::min(underSnow.on, us.value("off", underSnow.off));
            for (const auto& n : us.value("hide", Json::array()))
                if (n.is_string()) underSnow.hide.push_back(n.get<std::string>());
        }
        grassCfg = GrassCfg{};
        const Json g = NART.value("grass", Json::object());
        if (!g.is_object() || g.empty()) return;
        GrassCfg& c = grassCfg;
        c.perM2 = g.value("per_m2", c.perM2), c.ppm = std::max(1.0, g.value("px_per_m", c.ppm)), c.minPx = g.value("min_px_per_m", c.minPx);
        if (const Json tw = NART.value("tree_wind", Json::object()); tw.is_object()) {
            TreeWind& q = treeWind;
            q.on = tw.value("enabled", true), q.bend = tw.value("bend", q.bend), q.sway = tw.value("sway", q.sway), q.swayHz = tw.value("sway_hz", q.swayHz);
            q.flutter = tw.value("flutter_m", q.flutter), q.flutterHz = tw.value("flutter_hz", q.flutterHz);
            q.still.clear();
            for (const auto& n : tw.value("still", Json::array()))
                if (n.is_string()) q.still.push_back(n.get<std::string>());
        }
        const Json w = g.value("wind", Json::object()), bd = g.value("bend", Json::object());
        c.swayM = w.value("sway_m", c.swayM), c.swayHz = w.value("sway_hz", c.swayHz), c.gustM = w.value("gust_m", c.gustM);
        c.gustSpeed = w.value("gust_speed_m", c.gustSpeed), c.gustScale = std::max(0.5, w.value("gust_scale_m", c.gustScale));
        if (w.contains("dir") && w["dir"].is_array() && w["dir"].size() >= 2) c.dirX = w["dir"][0].get<double>(), c.dirY = w["dir"][1].get<double>();
        c.bendR = std::max(0.05, bd.value("radius_m", c.bendR)), c.bendPush = bd.value("push_m", c.bendPush), c.bendSquash = bd.value("squash", c.bendSquash);
        const Json ms = g.value("mouse", Json::object());
        c.mouseR = ms.value("radius_m", 0.0), c.mousePush = ms.value("push_m", c.mousePush), c.mouseSquash = ms.value("squash", c.mouseSquash), c.mouseEase = std::max(0.01, ms.value("ease_s", c.mouseEase));
        c.thinPx = g.value("thin_below_px_per_m", 0.0), c.toneM = std::max(1.0, g.value("tone_patch_m", c.toneM));
        for (const auto& n : g.value("flowers", Json::array()))
            if (n.is_string())
                if (const auto a = artSprites.find(n.get<std::string>()); a != artSprites.end()) c.flowers.push_back(a->second);
        for (const auto& n : g.value("sprites", Json::array()))
            if (n.is_string())
                if (const auto a = artSprites.find(n.get<std::string>()); a != artSprites.end()) c.spr.push_back(a->second);
        auto lands = [](const Json& m, std::unordered_map<std::string, GrassLand>& out) {
            if (!m.is_object()) return;
            for (const auto& [name, e] : m.items()) {
                GrassLand l;
                l.k = e.value("k", 1.0), l.flowers = e.value("flowers", 0.0);
                for (const auto& h : e.value("colours", Json::array()))
                    if (h.is_string()) l.cols.push_back(hexc(h.get<std::string>().c_str()));
                if (!l.cols.empty() && l.k > 0) out[name] = std::move(l);
            }
        };
        lands(g.value("grounds", Json::object()), c.grounds);
        if (g.contains("sets") && g["sets"].is_object())
            for (const auto& [set, m] : g["sets"].items()) lands(m, c.sets[set]);
        c.on = grassTex && !c.spr.empty() && !c.grounds.empty() && c.perM2 > 0;
    }
    void loadNature() {
        tallOf.clear();
        tallOfSet.clear();
        const bool art = artTex && !artSprites.empty();
        auto names = [&](const Json& l) {
            std::vector<std::string> out;
            if (l.is_array())
                for (const auto& n : l)
                    if (n.is_string() && hasSprite(n.get<std::string>())) out.push_back(n.get<std::string>());
            return out;
        };
        placer.load(NATURE, NART, art, [this](const std::string& n) { return hasSprite(n); }, PAINT);
        Json tall = NATURE.value("tall", Json::object());
        if (art && NART.contains("tall") && NART["tall"].is_object())
            for (const auto& [type, list] : NART["tall"].items()) tall[type] = list;
        for (const auto& [type, list] : tall.items())
            if (auto v = names(list); !v.empty()) tallOf[type] = std::move(v);
        if (art && NART.contains("tall_sets") && NART["tall_sets"].is_object())
            for (const auto& [set, m] : NART["tall_sets"].items())
                if (m.is_object())
                    for (const auto& [type, list] : m.items())
                        if (auto v = names(list); !v.empty()) tallOfSet[set][type] = std::move(v);
        for (auto& [k, c] : chunks) c.scattered = false;
    }
    // LR-185: rows [0, n) split over the cores (the painting of a chunk: each row writes only its own pixels)
    static inline thread_local bool paintJobThread = false;   // LR-196
    template <class F>
    static void parallelRows(int n, F&& f) {
        static const int cores = SDL_getenv("LR_2D_PAINT_THREADS") ? std::max(1, std::atoi(SDL_getenv("LR_2D_PAINT_THREADS"))) : int(std::clamp(std::thread::hardware_concurrency(), 1u, 12u));
        // LR-196: a terrain painted on a thread of its own takes a third of the cores, the frame keeps the rest
        const int k = std::min(paintJobThread ? std::max(1, cores / 3) : cores, std::max(1, n / 16));
        if (k <= 1) return void(f(0, n));
        std::vector<std::thread> ts;
        ts.reserve(std::size_t(k - 1));
        const int per = (n + k - 1) / k;
        for (int i = 1; i < k; ++i) ts.emplace_back([&, i] { f(std::min(n, i * per), std::min(n, (i + 1) * per)); });
        f(0, std::min(n, per));
        for (auto& t : ts) t.join();
    }
    static std::uint32_t hash2(int x, int y, std::uint32_t seed) {
        std::uint32_t h = std::uint32_t(x) * 374761393u + std::uint32_t(y) * 668265263u + seed * 2246822519u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return h ^ (h >> 16);
    }
    static double noise2(double x, double y, std::uint32_t seed) {   // 0..1, smooth
        const double fx = std::floor(x), fy = std::floor(y);
        const int xi = int(fx), yi = int(fy);
        const double tx = x - fx, ty = y - fy, u = tx * tx * (3 - 2 * tx), v = ty * ty * (3 - 2 * ty);
        auto h = [&](int a, int b) { return double(hash2(a, b, seed) & 0xffff) / 65535.0; };
        const double a = h(xi, yi) + (h(xi + 1, yi) - h(xi, yi)) * u, b = h(xi, yi + 1) + (h(xi + 1, yi + 1) - h(xi, yi + 1)) * u;
        return a + (b - a) * v;
    }
    // LR-180: the materials of the procedural buildings (build_mats.json, build_mats.png)
    void loadBuildMats(const std::filesystem::path& dir) {
        buildMats.clear();
        buildPieces.clear();
        buildSprites.clear();
        buildDefaultMat = -1;
        buildDoor = buildWindow = BuildOpening{};
        if (buildTex) SDL_DestroyTexture(buildTex), buildTex = nullptr;
        const Json j = parseOr(readText(dir / "build_mats.json"), Json::object());
        if (!j.is_object() || !j.contains("materials") || !j.value("enabled", true)) return;
        SDL_Surface* sf = IMG_Load((dir / j.value("image", std::string("build_mats.png"))).string().c_str());
        if (!sf) {
            SDL_Log("build_mats: %s", SDL_GetError());
            return;
        }
        buildTex = SDL_CreateTextureFromSurface(ren, sf);
        for (SDL_Texture*& t : buildLit)
            if (t) SDL_DestroyTexture(t), t = nullptr;
        if (const double ns = j.value("details", Json::object()).value("normal_light", 0.0); buildTex && ns > 0) {
            const std::string img = j.value("image", std::string("build_mats.png"));
            const std::string nimg = j.value("normals", img.size() > 4 ? img.substr(0, img.size() - 4) + "_n.png" : std::string());
            SDL_Surface* nraw = nimg.empty() ? nullptr : IMG_Load((dir / nimg).string().c_str());
            SDL_Surface* b32 = SDL_ConvertSurface(sf, SDL_PIXELFORMAT_ARGB8888);
            SDL_Surface* n32 = nraw ? SDL_ConvertSurface(nraw, SDL_PIXELFORMAT_ARGB8888) : nullptr;
            lightAtlas(b32, n32, ns);
            if (nraw) SDL_DestroySurface(nraw);
            if (b32) SDL_DestroySurface(b32);
            if (n32) SDL_DestroySurface(n32);
        }
        SDL_DestroySurface(sf);
        if (!buildTex) return;
        SDL_SetTextureScaleMode(buildTex, SDL_SCALEMODE_NEAREST);
        SDL_SetTextureBlendMode(buildTex, SDL_BLENDMODE_BLEND);
        if (j.contains("sprites") && j["sprites"].is_object())
            for (const auto& [name, r] : j["sprites"].items())
                if (r.is_object()) buildSprites[name] = SDL_FRect{float(r.value("x", 0.0)), float(r.value("y", 0.0)), float(r.value("w", 0.0)), float(r.value("h", 0.0))};
        std::map<std::string, int> idx;
        for (const auto& [name, m] : j["materials"].items()) {
            if (!m.is_object()) continue;
            BuildMat bm;
            bm.name = name, bm.roof = m.value("roof", std::string("roof_tile"));
            if (m.contains("faces") && m["faces"].is_array())
                for (const auto& f : m["faces"])
                    if (f.is_string())
                        if (const auto it = buildSprites.find(f.get<std::string>()); it != buildSprites.end()) bm.faces.push_back(it->second);
            for (const char* key : {"aged", "aged_shade"})
                if (m.contains(key) && m[key].is_array())
                    for (const auto& f : m[key])
                        if (f.is_string())
                            if (const auto it = buildSprites.find(f.get<std::string>()); it != buildSprites.end()) (std::string(key) == "aged" ? bm.aged : bm.agedShade).push_back(it->second);
            if (bm.faces.empty()) continue;
            bm.top = hexc(m.value("top", std::string("#6a4426")).c_str());
            if (const auto it = buildSprites.find(m.value("gable", std::string())); it != buildSprites.end()) bm.gable = it->second;
            if (const auto it = buildSprites.find(m.value("post", std::string())); it != buildSprites.end()) bm.post = it->second;
            if (const auto it = buildSprites.find(m.value("chimney", std::string())); it != buildSprites.end()) bm.chimney = it->second;
            idx[name] = int(buildMats.size());
            buildMats.push_back(bm);
        }
        if (j.contains("pieces") && j["pieces"].is_object())
            for (const auto& [sub, m] : j["pieces"].items()) {
                if (!m.is_string()) continue;
                const auto it = idx.find(m.get<std::string>());
                if (it == idx.end()) continue;
                if (sub == "default") buildDefaultMat = it->second;
                else buildPieces.push_back({sub, it->second});
            }
        // the longer substrings first ("wattle_daub" before "daub")
        std::sort(buildPieces.begin(), buildPieces.end(), [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
        if (buildDefaultMat < 0 && !buildMats.empty()) buildDefaultMat = 0;
        auto opening = [&](const char* key, BuildOpening& o) {
            const Json q = j.value("openings", Json::object()).value(key, Json::object());
            const auto it = buildSprites.find(q.value("sprite", std::string(key)));
            if (it == buildSprites.end()) return;
            o.src = it->second, o.w = q.value("w_m", 1.0), o.h = q.value("h_m", 2.0), o.sill = q.value("sill_m", 0.0), o.ok = true;
        };
        opening("door", buildDoor);
        opening("window", buildWindow);
        buildWindowPlain = buildWindow;
        {
            const Json q = j.value("openings", Json::object()).value("window", Json::object());
            buildPlainShare = q.value("plain_share", 0.0);
            if (const auto it = buildSprites.find(q.value("plain", std::string())); it != buildSprites.end()) buildWindowPlain.src = it->second;
            else buildPlainShare = 0;
        }
        buildCovers.clear();
        if (j.contains("covers") && j["covers"].is_object())
            for (const auto& [name, c] : j["covers"].items()) {
                if (!c.is_object()) continue;
                BuildCover bc;
                bc.ridge = hexc(c.value("ridge", std::string("#d0a070")).c_str());
                bc.valley = hexc(c.value("valley", std::string("#30201a")).c_str());
                bc.fascia = hexc(c.value("fascia", std::string("#4a2e1c")).c_str());
                bc.finial = c.value("finial", std::string());
                for (const auto& a : c.value("aged", Json::array()))
                    if (a.is_string() && buildSprites.count(a.get<std::string>())) bc.aged.push_back(a.get<std::string>());
                buildCovers[name] = bc;
            }
        buildDetails = j.value("details", Json::object());
        buildPpm = std::max(1.0, j.value("px_per_m", 16.0));
        for (const auto& [name, m] : j["materials"].items()) {   // the sets' own doors and windows
            const auto it = idx.find(name);
            if (it == idx.end() || !m.is_object()) continue;
            if (const auto d = buildSprites.find(m.value("door", std::string())); d != buildSprites.end()) buildMats[std::size_t(it->second)].door = d->second;
            if (const auto d = buildSprites.find(m.value("window", std::string())); d != buildSprites.end()) buildMats[std::size_t(it->second)].window = d->second;
        }
        buildSets.clear();
        buildStyleSets.clear();
        setPlaces.clear();
        if (j.contains("style_sets") && j["style_sets"].is_object())
            for (const auto& [st, v] : j["style_sets"].items())
                if (v.is_string()) buildStyleSets[st] = v.get<std::string>();
        if (j.contains("sets") && j["sets"].is_object())
            for (const auto& [name, e] : j["sets"].items()) {
                if (!e.is_object()) continue;
                BuildSet bs;
                for (const auto& [base, v] : e.items()) {
                    if (!v.is_string()) continue;
                    if (base == "column") {
                        bs.column = hexc(v.get<std::string>().c_str());
                        continue;
                    }
                    if (base == "curb_pic") {
                        if (const auto f = buildSprites.find(v.get<std::string>()); f != buildSprites.end()) bs.curbPic = f->second;
                        continue;
                    }
                    if (base == "curb") {
                        bs.curb = hexc(v.get<std::string>().c_str());
                        continue;
                    }
                    if (base == "floor") {
                        if (const auto f = buildSprites.find(v.get<std::string>()); f != buildSprites.end()) bs.floor = f->second;
                        continue;
                    }
                    const auto a = idx.find(base), b = idx.find(v.get<std::string>());
                    if (a != idx.end() && b != idx.end()) bs.of[a->second] = b->second;
                }
                if (const Json cs = j.value("columns", Json::object()).value(name, Json::object()); cs.is_object() && cs.contains("pic")) {
                    auto& c = bs.col;
                    const auto spr = [&](const char* k) {
                        const auto f = buildSprites.find(cs.value(k, std::string()));
                        return f != buildSprites.end() ? f->second : SDL_FRect{0, 0, 0, 0};
                    };
                    c.pic = spr("pic"), c.trim = spr("trim");
                    c.sides = std::clamp(cs.value("sides", 8), 3, 24), c.r0 = cs.value("r0", 1.0), c.r1 = cs.value("r1", 1.0);
                    static const char* mats[4] = {"shaft", "trim", "stone", "col"};
                    const Json tops = cs.value("tops", Json::object());
                    for (int m = 0; m < 4; ++m) c.tops[m] = hexc(tops.value(mats[m], std::string("#888888")).c_str());
                    for (const char* part : {"base", "cap"})
                        for (const auto& r : cs.value(part, Json::array())) {
                            if (!r.is_object()) continue;
                            BuildSet::Ring g;
                            g.r0 = r.value("r0", 1.0), g.r1 = r.value("r1", g.r0), g.h = std::max(0.0, r.value("h", 0.1)), g.k = r.value("k", 1.0);
                            g.sides = std::clamp(r.value("sides", 0), 0, 24);
                            const std::string m = r.value("mat", std::string("trim"));
                            for (int q = 0; q < 4; ++q)
                                if (m == mats[q]) g.mat = q;
                            (part[0] == 'b' ? c.base : c.cap).push_back(g);
                        }
                    c.on = c.pic.w > 0;
                }
                buildSets[name] = bs;
            }
        // furniture
        furnThings.clear();
        if (furnTex) SDL_DestroyTexture(furnTex), furnTex = nullptr;
        const Json fj = parseOr(readText(dir / "furniture2d.json"), Json::object());
        if (fj.is_object() && fj.contains("things") && fj.contains("sprites")) {
            if (SDL_Surface* fs = IMG_Load((dir / fj.value("image", std::string("furniture2d.png"))).string().c_str())) {
                furnTex = propTexture(dir, fj, "furniture2d.png", fs, furnLit);
                SDL_DestroySurface(fs);
            }
            if (furnTex) {
                SDL_SetTextureScaleMode(furnTex, SDL_SCALEMODE_NEAREST);
                SDL_SetTextureBlendMode(furnTex, SDL_BLENDMODE_BLEND);
                furnPpm = std::max(1.0, fj.value("px_per_m", 32.0)), furnFoot = fj.value("foot_m", 0.4);
                for (const auto& [type, e] : fj["things"].items()) {
                    if (!e.is_object()) continue;
                    for (const auto& [set, sn] : e.items()) {
                        if (!sn.is_string() || !fj["sprites"].contains(sn.get<std::string>())) continue;
                        const Json& r = fj["sprites"][sn.get<std::string>()];
                        auto rect = [&](const std::string& n) {
                            if (!fj["sprites"].contains(n)) return SDL_FRect{0, 0, 0, 0};
                            const Json& q = fj["sprites"][n];
                            return SDL_FRect{float(q.value("x", 0.0)), float(q.value("y", 0.0)), float(q.value("w", 0.0)), float(q.value("h", 0.0))};
                        };
                        FurnPic fp;
                        fp.front = rect(sn.get<std::string>());
                        if (fj.contains("views") && fj["views"].contains(sn.get<std::string>())) {
                            const Json& v = fj["views"][sn.get<std::string>()];
                            if (v.contains("back") && v["back"].is_string()) fp.back = rect(v["back"].get<std::string>());
                            if (v.contains("side") && v["side"].is_string()) fp.side = rect(v["side"].get<std::string>());
                        }
                        (void)r;
                        furnThings[type][set] = fp;
                    }
                }
            }
        }
        const Json sl = j.value("side_light", Json::object());
        static const char* sides[4] = {"south", "east", "north", "west"};
        for (int k = 0; k < 4; ++k) buildSideLight[k] = float(sl.value(sides[k], double(buildSideLight[k])));
    }
    // LR-182: the set of the place: the nearest settlement's build style (static `settlements[].style`)
    mutable std::vector<std::tuple<double, double, std::string>> setPlaces;   // the settlements: x, y, the set
    const std::string& setAt(double x, double y) const {
        static const std::string none;
        if (setPlaces.empty() && ST.is_object() && ST.contains("settlements"))
            for (const auto& s : ST["settlements"]) {
                auto it = buildStyleSets.find(str(s, "style"));
                if (it == buildStyleSets.end()) it = buildStyleSets.find("default");
                setPlaces.emplace_back(num(s, "x"), num(s, "y"), it == buildStyleSets.end() ? std::string() : it->second);
            }
        const std::string* best = &none;
        double bd = 1e30;
        for (const auto& [px, py, set] : setPlaces) {
            const double dx = px - x, dy = py - y, d = dx * dx + dy * dy;
            if (d < bd) bd = d, best = &set;
        }
        return *best;
    }
    int buildMatIn(const std::string& set, int base) const {
        const auto s = buildSets.find(set);
        if (s == buildSets.end()) return base;
        const auto m = s->second.of.find(base);
        return m == s->second.of.end() ? base : m->second;
    }
    int buildMatOf(const std::string& piece) const {
        for (const auto& [sub, m] : buildPieces)
            if (piece.find(sub) != std::string::npos) return m;
        return buildDefaultMat;
    }
    // LR-179: the wall modules' atlas (walls3d.json, walls3d.png); without it walls stay boxes
    void loadWalls3d(const std::filesystem::path& dir) {
        wallMods.clear();
        wallTex.clear();
        if (wallsTex) SDL_DestroyTexture(wallsTex), wallsTex = nullptr;
        const Json j = parseOr(readText(dir / "walls3d.json"), Json::object());
        if (!j.is_object() || !j.contains("modules") || !j.value("enabled", true)) return;
        SDL_Surface* sf = IMG_Load((dir / j.value("image", std::string("walls3d.png"))).string().c_str());
        if (!sf) {
            SDL_Log("walls3d: %s", SDL_GetError());
            return;
        }
        wallsTex = SDL_CreateTextureFromSurface(ren, sf);
        SDL_DestroySurface(sf);
        if (!wallsTex) return;
        SDL_SetTextureScaleMode(wallsTex, SDL_SCALEMODE_NEAREST);
        SDL_SetTextureBlendMode(wallsTex, SDL_BLENDMODE_BLEND);
        wallModH = j.value("height_m", 3.0);
        wallViewSign = j.value("view_sign", -1) < 0 ? -1 : 1;
        wallViewOffset = j.value("view_offset", 0);
        wallViewQuarter = j.value("view_quarter", 2);
        if (const char* e = SDL_getenv("LR_2D_WALLVIEW")) std::sscanf(e, "%d,%d,%d", &wallViewSign, &wallViewOffset, &wallViewQuarter);   // tuning
        auto rect = [](const Json& r) { return SDL_FRect{float(r.value("x", 0.0)), float(r.value("y", 0.0)), float(r.value("w", 0.0)), float(r.value("h", 0.0))}; };
        for (const auto& [name, m] : j["modules"].items()) {
            if (!m.is_object() || !m.contains("views") || !m["views"].is_array() || m["views"].size() != 8) continue;
            std::array<WallView, 8> vs;
            for (std::size_t k = 0; k < 8; ++k) {
                const Json& v = m["views"][k];
                vs[k].src = rect(v), vs[k].ax = float(v.value("ax", 0.0)), vs[k].ay = float(v.value("ay", 0.0));
            }
            wallMods[name] = vs;
        }
        if (j.contains("textures") && j["textures"].is_object())
            for (const auto& [name, t] : j["textures"].items())
                if (t.is_object()) wallTex[name] = rect(t);
    }
    // the wall module's two nearest views for the camera's turn and the blend between them
    // (0: only the first, the camera at rest); false without the atlas
    bool wallViews(const std::string& material, int kind, bool hz, bool flip, const WallView*& v0, const WallView*& v1, float& blend) const {
        if (!wallsTex) return false;
        const double q = v3.yaw / (3.14159265358979 / 4);
        static const char* kinds[3] = {"_wall", "_door", "_window"};
        auto it = wallMods.find(material + kinds[std::clamp(kind, 0, 2)]);
        if (it == wallMods.end()) it = wallMods.find(material + "_wall");
        if (it == wallMods.end()) it = wallMods.find(std::string("wood") + kinds[std::clamp(kind, 0, 2)]);
        if (it == wallMods.end()) return false;
        auto at = [&](int turn) { return &it->second[std::size_t(((wallViewSign * turn + (hz ? 0 : wallViewQuarter) + (flip ? 4 : 0) + wallViewOffset) % 8 + 8) % 8)]; };
        const int lo = int(std::floor(q));
        const double t = q - lo;
        if (t < 0.02) v0 = v1 = at(lo), blend = 0;
        else if (t > 0.98) v0 = v1 = at(lo + 1), blend = 0;
        else v0 = at(lo), v1 = at(lo + 1), blend = float(t);
        return true;
    }
    // --- LR-179: the ground painted as one continuous terrain (terrain_paint.json) ------------
    struct PaintMat {
        std::vector<std::uint32_t> ramp;
        double base = 0.6, light = 0.5, patch = 0.3, patchM = 5, fine = 0.2, fineM = 1, speck = 0, strata = 0, strataM = 1, facet = 0, facetM = 4, rim = 0;
        int floor = 0;   // the darkest tone the shade alone reaches (joints and rims go under it)
        int det = -1;    // LR-185: the drawn surface (a tile of the detail picture) and how far it moves the tone
        double detK = 0;
    };
    struct PaintDetail {
        int w = 0, h = 0;
        std::vector<float> v;   // 0..1, tiling
    };
    std::vector<PaintDetail> paintDetails;
    double paintDetailPpm = 16;
    std::filesystem::path paintDir;
    std::vector<PaintMat> paintMats;
    std::vector<int> paintOfGround;   // by the ground's index: a material or -1 (left as tiles)
    int paintRock = -1, paintSnow = -1, paintEarth = -1, paintPpm = 8;
    bool paintOn = false;
    double paintWarp = 0.8, rockSlope = 0.5, rockNoise = 0.3, rockNoiseM = 7, earthBelow = -1e9, snowFrom = 1e9, snowNoise = 0, snowNoiseScale = 26, snowSteep = 1e9, snowProm = 0, snowPromR = 64, snowAlways = 1e9;
    // LR-185: the edges between the surfaces: the turf overhangs the paving and the paths, with a dark lip and a shadow
    double edgeOver = 0, edgeNoiseM = 0.45;
    int edgeShadowA = 0;
    std::vector<int> edgeRank;            // by the material: the higher lies over the lower; -1 takes no part
    std::vector<std::uint8_t> edgeSoft;   // by the material: it thins out in scattered pixels, without a lip
    std::vector<std::uint8_t> edgeOnto;   // by the ground's index: a tiled ground the land may overhang
    double wearDirt = 0, wearMoss = 0, wearCrack = 0;   // LR-185: what time left on the paved ground
    // LR-185: a paved tile's stones and joints (the joints: pixels darker than the tile's mean), each stone its centre
    struct TileStones {
        int size = 0;
        double period = 1;                        // LR-185: metres the picture covers (a drawn texture: several)
        std::vector<game2d::Rgba> px;
        std::vector<std::int16_t> stone;          // -1 a joint
        std::vector<std::array<float, 3>> cen;    // x, y, pixels
        std::vector<std::uint8_t> nearJoint;      // a stone's pixel next to a joint
    };
    std::map<std::string, TileStones> tileStones;
    struct TileImage { int n = 0; double period = 1; std::vector<game2d::Rgba> px; };
    std::map<std::string, TileImage> tileImages;   // LR-185: terrain_paint.json "tile_images": a paved tile drawn as a texture
    std::map<std::string, std::map<std::string, std::string>> tileBySet;   // LR-185: "by_set": a belt's set -> ground tile -> its own tile
    const TileStones& stonesOf(const std::string& tile) {
        if (const auto it = tileStones.find(tile); it != tileStones.end()) return it->second;
        TileStones& t = tileStones[tile];
        game2d::Pixels p;
        if (const auto ti = tileImages.find(tile); ti != tileImages.end()) p.size = ti->second.n, p.px = ti->second.px, t.period = ti->second.period;
        else p = sprites.get(tile);
        const int n = p.size;
        if (n <= 0 || int(p.px.size()) < n * n) return t;
        t.size = n, t.px = p.px;
        std::vector<double> lum(std::size_t(n) * n);
        double mean = 0;
        for (std::size_t i = 0; i < lum.size(); ++i) {
            const game2d::Rgba c = p.px[i];
            lum[i] = 0.3 * ((c >> 16) & 0xff) + 0.59 * ((c >> 8) & 0xff) + 0.11 * (c & 0xff);
            mean += lum[i];
        }
        mean /= double(lum.size());
        t.stone.assign(lum.size(), -2);
        t.nearJoint.assign(lum.size(), 0);
        for (std::size_t i = 0; i < lum.size(); ++i)
            if (lum[i] < mean * 0.8) t.stone[i] = -1;
        // the stones: the joints' gaps filled one by one (the tile wraps round, as it does on the ground)
        for (int i0 = 0; i0 < n * n; ++i0) {
            if (t.stone[std::size_t(i0)] != -2) continue;
            const std::int16_t id = std::int16_t(t.cen.size());
            std::array<float, 3> c{0, 0, 0};
            std::vector<int> st{i0};
            t.stone[std::size_t(i0)] = id;
            const int ox = i0 % n, oy = i0 / n;
            while (!st.empty()) {
                const int i = st.back();
                st.pop_back();
                int x = i % n, y = i / n;
                // keep the stone whole across the tile's border: count its pixels near the seed
                double ux = x, uy = y;
                if (ux - ox > n / 2) ux -= n; else if (ox - ux > n / 2) ux += n;
                if (uy - oy > n / 2) uy -= n; else if (oy - uy > n / 2) uy += n;
                c[0] += float(ux), c[1] += float(uy), c[2] += 1;
                const int nb[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                for (const auto& d : nb) {
                    const int qx = (x + d[0] + n) % n, qy = (y + d[1] + n) % n, q = qy * n + qx;
                    if (t.stone[std::size_t(q)] == -1) t.nearJoint[std::size_t(i)] = 1;
                    if (t.stone[std::size_t(q)] == -2) t.stone[std::size_t(q)] = id, st.push_back(q);
                }
            }
            c[0] /= std::max(1.0f, c[2]), c[1] /= std::max(1.0f, c[2]);
            t.cen.push_back(c);
        }
        return t;
    }
    int wearDirtMat = -1, wearMossMat = -1;
    bool painted3d() const { return paintOn && use3d(); }
    void loadPaint() {
        waitPaintJobs();   // LR-196: they read the paint's settings
        paintMats.clear();
        paintOfGround.clear();
        paintRock = paintSnow = paintEarth = -1;
        paintOn = PAINT.value("enabled", false);
        paintPpm = std::clamp(PAINT.value("px_per_m", 8), 2, 16);
        paintWarp = std::clamp(PAINT.value("warp_m", 0.8), 0.0, 0.95);
        std::map<std::string, int> idx, detIdx;
        paintDetails.clear();
        if (const Json dj = PAINT.value("detail", Json::object()); dj.is_object() && dj.contains("tiles") && !paintDir.empty()) {
            paintDetailPpm = std::max(1.0, dj.value("px_per_m", 16.0));
            if (SDL_Surface* raw = IMG_Load((paintDir / dj.value("image", std::string("ground_detail.png"))).string().c_str())) {
                if (SDL_Surface* sf = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_ARGB8888)) {
                    for (const auto& [name, r] : dj["tiles"].items()) {
                        const int tx = r.value("x", 0), ty = r.value("y", 0), tw = r.value("w", 0), th = r.value("h", 0);
                        if (tw <= 0 || th <= 0 || tx < 0 || ty < 0 || tx + tw > sf->w || ty + th > sf->h) continue;
                        PaintDetail d;
                        d.w = tw, d.h = th, d.v.resize(std::size_t(tw) * std::size_t(th));
                        for (int y = 0; y < th; ++y) {
                            const std::uint32_t* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(sf->pixels) + std::size_t(ty + y) * std::size_t(sf->pitch)) + tx;
                            for (int x = 0; x < tw; ++x) d.v[std::size_t(y) * tw + x] = float((row[x] >> 8) & 0xff) / 255.0f;
                        }
                        detIdx[name] = int(paintDetails.size());
                        paintDetails.push_back(std::move(d));
                    }
                    SDL_DestroySurface(sf);
                }
                SDL_DestroySurface(raw);
            }
        }
        tileImages.clear(), tileStones.clear(), tileBySet.clear();
        if (const Json ti = PAINT.value("tile_images", Json::object()); ti.is_object() && ti.contains("tiles") && !paintDir.empty()) {
            if (SDL_Surface* raw = IMG_Load((paintDir / ti.value("image", std::string("ground_tiles.png"))).string().c_str())) {
                if (SDL_Surface* sf = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_ARGB8888)) {
                    for (const auto& [name, r] : ti["tiles"].items()) {
                        const int tx = r.value("x", 0), ty = r.value("y", 0), tn = r.value("w", 0);
                        if (tn <= 0 || tx < 0 || ty < 0 || tx + tn > sf->w || ty + tn > sf->h) continue;
                        TileImage im;
                        im.n = tn, im.period = std::max(1.0, r.value("period_m", 4.0)), im.px.resize(std::size_t(tn) * std::size_t(tn));
                        for (int y = 0; y < tn; ++y) {
                            const std::uint32_t* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(sf->pixels) + std::size_t(ty + y) * std::size_t(sf->pitch)) + tx;
                            for (int x = 0; x < tn; ++x) im.px[std::size_t(y) * tn + x] = row[x] | 0xff000000u;
                        }
                        tileImages[name] = std::move(im);
                    }
                    if (const Json bs = ti.value("by_set", Json::object()); bs.is_object())
                        for (const auto& [set, m] : bs.items())
                            if (m.is_object())
                                for (const auto& [from, to] : m.items())
                                    if (to.is_string() && tileImages.count(to.get<std::string>())) tileBySet[set][from] = to.get<std::string>();
                    SDL_DestroySurface(sf);
                }
                SDL_DestroySurface(raw);
            }
        }
        const Json mats = PAINT.value("materials", Json::object());
        for (const auto& [name, m] : mats.items()) {
            if (!m.is_object()) continue;
            PaintMat pm;
            if (m.contains("ramp") && m["ramp"].is_array())
                for (const auto& c : m["ramp"])
                    if (c.is_string()) {
                        const std::string hx = c.get<std::string>();
                        if (hx.size() == 7 && hx[0] == '#') pm.ramp.push_back(0xff000000u | std::uint32_t(std::stoul(hx.substr(1), nullptr, 16)));
                    }
            if (pm.ramp.empty()) continue;
            pm.base = m.value("base", pm.base), pm.light = m.value("light", pm.light);
            pm.patch = m.value("patch", pm.patch), pm.patchM = std::max(0.2, m.value("patch_m", pm.patchM));
            pm.fine = m.value("fine", pm.fine), pm.fineM = std::max(0.1, m.value("fine_m", pm.fineM));
            pm.speck = m.value("speck", pm.speck);
            pm.strata = m.value("strata", pm.strata), pm.strataM = std::max(0.1, m.value("strata_m", pm.strataM));
            pm.facet = m.value("facet", pm.facet), pm.facetM = std::max(0.3, m.value("facet_m", pm.facetM));
            pm.rim = m.value("rim", pm.rim);
            pm.floor = m.value("floor", 0);
            if (const auto di = detIdx.find(m.value("detail", std::string())); di != detIdx.end()) pm.det = di->second, pm.detK = m.value("detail_k", 0.3);
            idx[name] = int(paintMats.size());
            paintMats.push_back(pm);
        }
        auto of = [&](const std::string& n) { const auto it = idx.find(n); return it == idx.end() ? -1 : it->second; };
        paintRock = of("rock"), paintSnow = of("snow"), paintEarth = of("earth");
        const Json names = ST.value("ground", Json::array());
        const Json gm = PAINT.value("ground", Json::object());
        for (const auto& n : names) paintOfGround.push_back(n.is_string() && gm.contains(n.get<std::string>()) && gm[n.get<std::string>()].is_string() ? of(gm[n.get<std::string>()].get<std::string>()) : -1);
        {
            const Json ed = PAINT.value("edges", Json::object());
            edgeOver = ed.value("over_m", 0.0), edgeNoiseM = std::max(0.1, ed.value("noise_m", 0.45));
            edgeShadowA = std::clamp(int(ed.value("shadow", 0.0) * 255), 0, 255);
            edgeRank.assign(paintMats.size(), -1), edgeSoft.assign(paintMats.size(), 0), edgeOnto.assign(names.size(), 0);
            int k = 0;
            for (const auto& n : ed.value("rank", Json::array()))
                if (n.is_string() && of(n.get<std::string>()) >= 0) edgeRank[std::size_t(of(n.get<std::string>()))] = k++;
            for (const auto& n : ed.value("soft", Json::array()))
                if (n.is_string() && of(n.get<std::string>()) >= 0) edgeSoft[std::size_t(of(n.get<std::string>()))] = 1;
            for (const auto& n : ed.value("onto", Json::array()))
                for (std::size_t g = 0; g < names.size(); ++g)
                    if (names[g] == n) edgeOnto[g] = 1;
        }
        {
            const Json wr = PAINT.value("wear", Json::object());
            wearDirt = wr.value("dirt", 0.0), wearMoss = wr.value("moss", 0.0), wearCrack = wr.value("crack", 0.0);
            wearDirtMat = of(wr.value("dirt_mat", std::string("soil"))), wearMossMat = of(wr.value("moss_mat", std::string("grass")));
        }
        const Json r = PAINT.value("rock", Json::object()), sn = PAINT.value("snow", Json::object());
        rockSlope = r.value("slope", 0.5), rockNoise = r.value("noise", 0.3), rockNoiseM = std::max(0.5, r.value("noise_m", 7.0));
        earthBelow = r.value("earth_below_m", -1e9);
        snowFrom = sn.value("from_m", 1e9), snowNoise = sn.value("noise_m", 0.0), snowNoiseScale = std::max(1.0, sn.value("noise_scale_m", 26.0));
        snowSteep = sn.value("steep_max", 1e9);
        snowProm = sn.value("prominence_m", 0.0), snowPromR = std::clamp(sn.value("prominence_r_m", 64.0), 8.0, 128.0), snowAlways = sn.value("always_from_m", 1e9);
        if (paintMats.empty()) paintOn = false;
        for (auto& [k, c] : chunks) repaint(c);
    }
    // a corner's height anywhere (the chunk's own patch or a neighbour's; clamped into `own`)
    double cornerH(const HeightPatch& own, int gx, int gy) const {
        const int ox = gx - own.x0, oy = gy - own.y0;
        if (ox >= 0 && oy >= 0 && ox <= own.w && oy <= own.h) return own.at(ox, oy);
        const int cx = int(std::floor(double(gx) / CH)), cy = int(std::floor(double(gy) / CH));
        if (const auto it = heights.find((long long)cx * 65536 + cy); it != heights.end()) {
            const HeightPatch& hp = it->second;
            const int x = gx - hp.x0, y = gy - hp.y0;
            if (x >= 0 && y >= 0 && x <= hp.w && y <= hp.h) return hp.at(x, y);
        }
        return own.at(std::clamp(ox, 0, own.w), std::clamp(oy, 0, own.h));
    }
    // the natural ground of a chunk painted pixel by pixel over its tiles: the material by the
    // slope and the height, the tone by the light, the strata and the noise; roads, floors,
    // fields and water stay tiles (their pixels are left clear)
    // LR-196: the painted terrain of a chunk is made on a thread of its own (a few hundred ms of the pixels'
    // noise and light); what it reads of the window (the heights round it, the neighbours' ground, the pavings)
    // is taken here first, and the picture is laid on the chunk's texture when it is ready (paintTerrainOut)
    struct PaintJob {
        std::thread th;
        std::atomic<bool> done{false};
        std::uint64_t gen = 0;
        int PW = 0, PH = 0;
        std::vector<std::uint32_t> buf;
        std::vector<std::uint8_t> cellMat;
        bool ok = false;
        ~PaintJob() {
            if (th.joinable()) th.join();
        }
    };
    std::map<long long, std::unique_ptr<PaintJob>> paintJobs;
    std::uint64_t paintSeq = 0;
    void repaint(Chunk& c) { c.painted = false, c.paintGen = ++paintSeq; }
    void waitPaintJobs() { paintJobs.clear(); }   // each joins its thread
    std::unique_ptr<PaintJob> paintTerrainJob(const Chunk& c, int x0, int y0, int w, int h, const std::string& ground) {
        auto job = std::make_unique<PaintJob>();
        job->gen = c.paintGen;
        const auto hi = heights.find((long long)int(std::floor(double(x0) / CH)) * 65536 + int(std::floor(double(y0) / CH)));
        if (hi == heights.end() || w <= 0 || h <= 0) { job->done = true; return job; }
        const HeightPatch& own = hi->second;
        if (own.w != w || own.h != h) { job->done = true; return job; }
        const int P = paintPpm, PW = w * P, PH = h * P;
        const std::map<std::string, std::string>* beltTiles = nullptr;   // LR-185: the nearest settlement's set paves its own way
        if (!tileBySet.empty())
            if (const auto bs = tileBySet.find(setAt(x0 + w / 2.0, y0 + h / 2.0)); bs != tileBySet.end()) beltTiles = &bs->second;
        const Json names = ST.value("ground", Json::array());
        // corners with a ring of 2 round the chunk
        const int CW = w + 5, CHh = h + 5;
        std::vector<float> cor(std::size_t(CW) * std::size_t(CHh));
        for (int y = 0; y < CHh; ++y)
            for (int x = 0; x < CW; ++x) cor[std::size_t(y) * CW + x] = float(cornerH(own, x0 + x - 2, y0 + y - 2));
        // the cells' materials with a ring of 1 (the neighbours' ground where they are known)
        const int GW = w + 2;
        std::vector<int> gm(std::size_t(GW) * std::size_t(h + 2), -2);
        auto matOf = [&](int gi) { return gi >= 0 && gi < int(paintOfGround.size()) ? paintOfGround[std::size_t(gi)] : -1; };
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const std::size_t i = std::size_t(y * w + x);
                gm[std::size_t(y + 1) * GW + (x + 1)] = matOf(i < ground.size() ? ground[i] - 97 : 0);
            }
        for (int y = -1; y <= h; ++y)
            for (int x = -1; x <= w; ++x) {
                if (x >= 0 && y >= 0 && x < w && y < h) continue;
                int m = gm[std::size_t(std::clamp(y, 0, h - 1) + 1) * GW + (std::clamp(x, 0, w - 1) + 1)];
                const int gx = x0 + x, gy = y0 + y, cx = int(std::floor(double(gx) / CH)), cy = int(std::floor(double(gy) / CH));
                if (const auto nb = chunks.find(std::to_string(cx) + "," + std::to_string(cy)); nb != chunks.end() && nb->second.j.is_object()) {
                    const Json& nj = nb->second.j;
                    const int nw = int(num(nj, "w")), nx = gx - int(num(nj, "x0")), ny = gy - int(num(nj, "y0"));
                    if (nj.contains("ground") && nj["ground"].is_string() && nx >= 0 && ny >= 0 && nx < nw) {
                        const std::string& ng = nj["ground"].get_ref<const std::string&>();
                        if (const std::size_t k = std::size_t(ny * nw + nx); k < ng.size()) m = matOf(ng[k] - 97);
                    }
                }
                gm[std::size_t(y + 1) * GW + (x + 1)] = m;
            }
        // the lowest ground within snowPromR of a coarse grid's points (every 8 m): a point's
        // rise over it is how much of a peak it is
        const int LS = 8, LW = w / LS + 2, LH = h / LS + 2;
        std::vector<float> low;
        if (paintSnow >= 0 && snowProm > 0) {
            // minima of 8 m blocks first, then of the blocks within the radius
            const int R = int(std::ceil(snowPromR / LS)), BW = LW + 2 * R, BH = LH + 2 * R;
            std::vector<float> blk(std::size_t(BW) * std::size_t(BH));
            for (int by = 0; by < BH; ++by)
                for (int bx = 0; bx < BW; ++bx) {
                    float m = 1e9f;
                    for (int sy = 0; sy < 2; ++sy)
                        for (int sx = 0; sx < 2; ++sx) m = std::min(m, float(cornerH(own, x0 + (bx - R) * LS + sx * 4, y0 + (by - R) * LS + sy * 4)));
                    blk[std::size_t(by) * BW + bx] = m;
                }
            low.resize(std::size_t(LW) * std::size_t(LH));
            for (int ly2 = 0; ly2 < LH; ++ly2)
                for (int lx2 = 0; lx2 < LW; ++lx2) {
                    float m = 1e9f;
                    for (int dy = -R; dy <= R; ++dy)
                        for (int dx = -R; dx <= R; ++dx)
                            if (dx * dx + dy * dy <= R * R) m = std::min(m, blk[std::size_t(ly2 + R + dy) * BW + (lx2 + R + dx)]);
                    low[std::size_t(ly2) * LW + lx2] = m;
                }
        }
        // LR-185: each ground's paving (the belt's own), found once here: the rows below run on several cores and only read it
        std::vector<const TileStones*> tileOfGround(names.size(), nullptr);
        for (std::size_t g = 0; g < names.size(); ++g) {
            if (!names[g].is_string()) continue;
            std::string tname = tileSprite(names[g].get<std::string>(), 0);
            if (beltTiles) if (const auto bt = beltTiles->find(tname); bt != beltTiles->end()) tname = bt->second;
            tileOfGround[g] = &stonesOf(tname);
        }
        const View3d v3c = v3;
        PaintJob* out = job.get();
        job->th = std::thread([=, this, ground = std::string(ground)]() mutable {
        const View3d& v3 = v3c;   // the camera as it was asked with
        paintJobThread = true;
        // LR-185: the slope that picks rock and snow, taken over 4 m and softened, so a cliff's border is one line
        // (the pixel's own slope still lights it); per corner of the metre grid
        std::vector<float> slopeM(std::size_t(w + 1) * std::size_t(h + 1));
        for (int y = 0; y <= h; ++y)
            for (int x = 0; x <= w; ++x) {
                auto C = [&](int ax, int ay) { return double(cor[std::size_t(std::clamp(ay + 2, 0, CHh - 1)) * CW + std::clamp(ax + 2, 0, CW - 1)]); };
                double sum = 0;
                for (int d = 1; d <= 2; ++d) {
                    const double gx2 = (C(x + d, y) - C(x - d, y)) / (2.0 * d), gy2 = (C(x, y + d) - C(x, y - d)) / (2.0 * d);
                    sum += std::sqrt(gx2 * gx2 + gy2 * gy2);
                }
                slopeM[std::size_t(y) * (w + 1) + x] = float(sum / 2);
            }
        auto slopeAt = [&](double lx, double ly) {
            lx = std::clamp(lx, 0.0, double(w) - 1e-6), ly = std::clamp(ly, 0.0, double(h) - 1e-6);
            const int ix = int(lx), iy = int(ly);
            const double tx = lx - ix, ty = ly - iy;
            auto S = [&](int a, int b2) { return double(slopeM[std::size_t(b2) * (w + 1) + a]); };
            return (S(ix, iy) * (1 - tx) + S(ix + 1, iy) * tx) * (1 - ty) + (S(ix, iy + 1) * (1 - tx) + S(ix + 1, iy + 1) * tx) * ty;
        };
        // the smooth height (Catmull-Rom over the corners) on the paint's grid with a ring of 1
        const int HW = PW + 2, HH = PH + 2;
        std::vector<float> H(std::size_t(HW) * std::size_t(HH));
        auto cr = [](double t, double* wgt) {
            const double t2 = t * t, t3 = t2 * t;
            wgt[0] = -0.5 * t3 + t2 - 0.5 * t, wgt[1] = 1.5 * t3 - 2.5 * t2 + 1, wgt[2] = -1.5 * t3 + 2 * t2 + 0.5 * t, wgt[3] = 0.5 * t3 - 0.5 * t2;
        };
        std::vector<double> wxs(std::size_t(HW) * 4);
        std::vector<int> ixs(static_cast<std::size_t>(HW));
        for (int px = 0; px < HW; ++px) {
            const double u = (px - 1 + 0.5) / P;
            const double f = std::floor(u);
            ixs[std::size_t(px)] = int(f);
            cr(u - f, &wxs[std::size_t(px) * 4]);
        }
        parallelRows(HH, [&](int r0, int r1) {
        for (int py = r0; py < r1; ++py) {
            const double v = (py - 1 + 0.5) / P, fv = std::floor(v);
            const int iy = int(fv);
            double wy[4];
            cr(v - fv, wy);
            for (int px = 0; px < HW; ++px) {
                const int ix = ixs[std::size_t(px)];
                const double* wx = &wxs[std::size_t(px) * 4];
                double sum = 0;
                for (int b = 0; b < 4; ++b) {
                    const float* row = &cor[std::size_t(iy + b + 1) * CW + std::size_t(ix + 1)];   // corner iy - 1 + b, ring 2
                    sum += wy[b] * (wx[0] * row[0] + wx[1] * row[1] + wx[2] * row[2] + wx[3] * row[3]);
                }
                H[std::size_t(py) * HW + px] = float(sum);
            }
        }
        });
        const double ln = std::sqrt(v3.light[0] * v3.light[0] + v3.light[1] * v3.light[1] + v3.light[2] * v3.light[2]);
        const double lx = v3.light[0] / ln, ly = v3.light[1] / ln, lz = v3.light[2] / ln;
        auto fbm = [](double x, double y, std::uint32_t seed) { return (noise2(x, y, seed) * 2 + noise2(x * 2.3 + 11.7, y * 2.3 - 4.1, seed + 1u)) / 3; };
        auto ridged = [](double x, double y, std::uint32_t seed) {
            const double a = 1 - std::abs(noise2(x, y, seed) * 2 - 1), b = 1 - std::abs(noise2(x * 2.1 + 3.3, y * 2.1 + 7.7, seed + 1u) * 2 - 1);
            return (a * a * 2 + b * b) / 3;
        };
        std::vector<std::uint32_t> buf(std::size_t(PW) * std::size_t(PH), 0u);
        std::vector<std::uint8_t> cellMat(std::size_t(w) * std::size_t(h), 0);
        std::vector<std::int16_t> matBuf(buf.size(), -1);   // LR-185: the pixel's material (-1 a tile) and its tone, for the edges
        std::vector<std::uint8_t> toneBuf(buf.size(), 0);
        const double step = 1.0 / P;
        parallelRows(PH, [&](int r0, int r1) {
        for (int py = r0; py < r1; ++py)
            for (int px = 0; px < PW; ++px) {
                const int cxl = px / P, cyl = py / P;
                int ownMat = gm[std::size_t(cyl + 1) * GW + (cxl + 1)];
                const double wx = x0 + (px + 0.5) * step, wy = y0 + (py + 0.5) * step;
                bool over = false;
                if (ownMat < 0) {   // a road, a floor, a field, water: its tile stays, but the land next to it overhangs a paved one
                    const std::size_t ci = std::size_t(cyl * w + cxl);
                    const int gi = ci < ground.size() ? ground[ci] - 97 : -1;
                    if (edgeOver <= 0 || gi < 0 || gi >= int(edgeOnto.size()) || !edgeOnto[std::size_t(gi)]) continue;
                    const double fx = (px + 0.5) * step - cxl, fy = (py + 0.5) * step - cyl;
                    double best = 1e9;
                    int bm = -1;
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx) {
                            if (!dx && !dy) continue;
                            const int m2 = gm[std::size_t(cyl + 1 + dy) * GW + (cxl + 1 + dx)];
                            if (m2 < 0 || edgeRank[std::size_t(m2)] < 0) continue;
                            const double ddx = dx < 0 ? fx : dx > 0 ? 1 - fx : 0, ddy = dy < 0 ? fy : dy > 0 ? 1 - fy : 0;
                            const double dd = std::hypot(ddx, ddy) * (edgeSoft[std::size_t(m2)] ? 1.0 : 0.999);   // the turf wins a tie
                            if (dd < best) best = dd, bm = m2;
                        }
                    const double reach = bm < 0 ? 0 : edgeOver * (0.25 + 1.5 * noise2(wx / edgeNoiseM, wy / edgeNoiseM, 95u)) * (edgeSoft[std::size_t(bm)] ? 1.6 : 1.0);
                    bool take = bm >= 0 && best < reach;
                    if (take && edgeSoft[std::size_t(bm)] && double(hash2(x0 * P + px, y0 * P + py, 96u) & 0xffff) / 65535.0 > 1.0 - best / reach) take = false;
                    if (!take) {   // the paving's own wear, by its stones and joints: moss and dirt in the joints, stones of their own tone, a sunk one, cracks
                        const std::uint32_t hw = hash2(x0 * P + px, y0 * P + py, 97u);
                        const double rnd = double(hw & 0xffff) / 65535.0;
                        std::uint32_t outc = 0;
                        static const TileStones noStones;
                        const TileStones& ts = gi < int(tileOfGround.size()) && tileOfGround[std::size_t(gi)] ? *tileOfGround[std::size_t(gi)] : noStones;
                        if (ts.size > 0) {
                            // a drawn texture spans period metres of the world; a 1 m tile its cell
                            const double ux = ts.period > 1 ? wx / ts.period - std::floor(wx / ts.period) : fx, uy = ts.period > 1 ? wy / ts.period - std::floor(wy / ts.period) : fy;
                            const int n = ts.size, tx = std::clamp(int(ux * n), 0, n - 1), ty = std::clamp(int(uy * n), 0, n - 1);
                            const std::size_t ti = std::size_t(ty * n + tx);
                            const game2d::Rgba base = ts.px[ti];
                            const int sid = ts.stone[ti];
                            const double mossF = fbm(wx / 3.2 + 31, wy / 3.2 - 9, 100u), dirtF = fbm(wx / 2.6 - 13, wy / 2.6 + 5, 101u);
                            const auto ramp = [&](int m, std::size_t k) { const auto& rp = paintMats[std::size_t(m)].ramp; return rp[std::min(rp.size() - 1, k)]; };
                            if (sid < 0) {   // a joint: moss where the ground keeps damp, soil trodden in elsewhere
                                if (wearMoss > 0 && wearMossMat >= 0 && mossF > 1.0 - 0.55 * wearMoss && rnd < 0.85)
                                    outc = ramp(wearMossMat, (hw >> 16) % 3);
                                else if (wearDirt > 0 && wearDirtMat >= 0 && dirtF > 1.0 - 0.6 * wearDirt && rnd < 0.7)
                                    outc = ramp(wearDirtMat, paintMats[std::size_t(wearDirtMat)].ramp.size() / 2 + ((hw >> 16) & 1));
                            } else {
                                const auto& c = ts.cen[std::size_t(sid)];
                                const std::uint32_t hs = hash2(cxl + x0 + int(c[0] * 7), cyl + y0 + int(c[1] * 5), 102u + std::uint32_t(sid));
                                const double rs = double(hs & 0xffff) / 65535.0;
                                double k = 0.9 + 0.16 * double((hs >> 16) & 0xff) / 255.0;   // every stone its own tone
                                if (rs < 0.06 * (wearDirt + wearCrack)) k *= 0.8;          // a sunk stone, dirtier
                                if (ts.nearJoint[ti] && wearMoss > 0 && wearMossMat >= 0 && mossF > 1.0 - 0.4 * wearMoss && rnd < 0.45)
                                    outc = ramp(wearMossMat, (hw >> 16) % 3);               // the moss creeps over the stone's edge
                                else if (wearCrack > 0 && rs > 1.0 - 0.3 * wearCrack && c[2] >= 10) {   // a crack across the stone
                                    const double ang = double((hs >> 8) & 0xff) / 255.0 * 3.14159265, dx = std::cos(ang), dy = std::sin(ang);
                                    double lx2 = tx - c[0], ly2 = ty - c[1];
                                    if (lx2 > n / 2) lx2 -= n; else if (lx2 < -n / 2) lx2 += n;
                                    if (ly2 > n / 2) ly2 -= n; else if (ly2 < -n / 2) ly2 += n;
                                    const double across = lx2 * dy - ly2 * dx + (noise2(wx * 3, wy * 3, 103u) - 0.5) * 0.9;
                                    if (std::abs(across) < 0.5) k *= 0.55;
                                }
                                if (!outc && wearDirt > 0 && wearDirtMat >= 0 && dirtF > 1.0 - 0.4 * wearDirt && rnd < (dirtF - (1.0 - 0.4 * wearDirt)) * 5)
                                    k *= 0.86;                                               // trodden grime
                                if (!outc && std::abs(k - 1.0) > 0.015) outc = game2d::mulRgb(base, k) | 0xff000000u;
                                if (!outc && ts.period > 1) outc = base | 0xff000000u;   // LR-185: the drawn texture itself, not the 1 m tile under it
                            }
                        }
                        if (outc) buf[std::size_t(py) * PW + px] = outc;
                        continue;
                    }
                    ownMat = bm, over = true;
                }
                const std::size_t hi0 = std::size_t(py + 1) * HW + std::size_t(px + 1);
                const double hh = H[hi0];
                const double gx = (H[hi0 + 1] - H[hi0 - 1]) / (2 * step), gy = (H[hi0 + HW] - H[hi0 - HW]) / (2 * step);
                const double slope = std::sqrt(gx * gx + gy * gy);
                const double slopeW = slopeAt((px + 0.5) / P, (py + 0.5) / P);   // the wide slope: rock and snow by it
                // the cell's material, its border warped
                int mat = ownMat;
                if (paintWarp > 0 && !over) {
                    const double ox = (noise2(wx / 2.3, wy / 2.3, 91u) - 0.5) * 2 * paintWarp, oy = (noise2(wx / 2.3 + 40, wy / 2.3 - 17, 92u) - 0.5) * 2 * paintWarp;
                    const int qx = std::clamp(int(std::floor(wx + ox)) - x0, -1, w), qy = std::clamp(int(std::floor(wy + oy)) - y0, -1, h);
                    if (const int m2 = gm[std::size_t(qy + 1) * GW + (qx + 1)]; m2 >= 0) mat = m2;
                }
                double rim = 1e9;   // how near the material's edge (in its own units)
                const double rn = fbm(wx / rockNoiseM, wy / rockNoiseM, 71u) - 0.5;
                if (paintRock >= 0) {
                    const double over = slopeW - rockSlope * (1.0 + 2.0 * rockNoise * rn);
                    if (over > 0) mat = paintEarth >= 0 && hh < earthBelow ? paintEarth : paintRock, rim = over;
                }
                if (paintSnow >= 0) {
                    const double sj = (fbm(wx / snowNoiseScale, wy / snowNoiseScale, 73u) - 0.5) * 2 * snowNoise;
                    double sn = hh + sj - snowFrom;
                    if (!low.empty() && hh + sj < snowAlways) {
                        const double fx = (px + 0.5) * step / LS, fy = (py + 0.5) * step / LS;
                        const int ix = int(fx), iy = int(fy);
                        const double tx = fx - ix, ty = fy - iy;
                        auto Lw = [&](int a, int b) { return double(low[std::size_t(b) * LW + a]); };
                        const double lo = (Lw(ix, iy) * (1 - tx) + Lw(ix + 1, iy) * tx) * (1 - ty) + (Lw(ix, iy + 1) * (1 - tx) + Lw(ix + 1, iy + 1) * tx) * ty;
                        sn = std::min(sn, hh + sj * 0.5 - lo - snowProm);
                    }
                    if (sn > 0 && slopeW * (1.0 + rn) <= snowSteep) mat = paintSnow, rim = std::min(sn, (snowSteep - slopeW * (1.0 + rn)) * 3.0);
                    else if (sn > 0 && paintRock >= 0 && mat != paintRock) mat = paintRock, rim = std::min(sn, (slopeW * (1.0 + rn) - snowSteep) * 3.0);   // LR-185: too steep for snow up there: bare rock, not turf
                }
                if (!over && px % P == P / 2 && py % P == P / 2) cellMat[std::size_t(cyl) * w + cxl] = mat == paintSnow ? 2 : mat == paintRock ? 1 : (mat == paintEarth && mat != ownMat) ? 3 : 0;
                const PaintMat& pm = paintMats[std::size_t(mat)];
                // the light: the slope (with the material's facets) against the sun
                double nx = -gx * v3.vk, ny = -gy * v3.vk;
                if (pm.facet > 0) {
                    const double e = 0.35, fm = pm.facetM;
                    const double f0 = ridged(wx / fm, wy / fm, 81u);
                    nx -= (ridged((wx + e) / fm, wy / fm, 81u) - f0) / e * pm.facet * fm * 0.5;
                    ny -= (ridged(wx / fm, (wy + e) / fm, 81u) - f0) / e * pm.facet * fm * 0.5;
                }
                const double nn = std::sqrt(nx * nx + ny * ny + 1.0);
                const double d = (nx * lx + ny * ly + lz) / nn - lz;   // 0 on flat ground
                bool joint = false;
                double t = pm.base + pm.light * d;
                t += pm.patch * (fbm(wx / pm.patchM, wy / pm.patchM, 61u + std::uint32_t(mat)) - 0.5);
                t += pm.fine * (noise2(wx / pm.fineM, wy / pm.fineM, 63u + std::uint32_t(mat)) - 0.5);
                if (pm.det >= 0) {
                    const PaintDetail& dt = paintDetails[std::size_t(pm.det)];
                    const long long ux = (long long)std::floor(wx * paintDetailPpm), uy = (long long)std::floor(wy * paintDetailPpm);
                    t += pm.detK * (double(dt.v[std::size_t(((uy % dt.h) + dt.h) % dt.h) * dt.w + std::size_t(((ux % dt.w) + dt.w) % dt.w)]) - 0.5);
                }
                if (pm.strata > 0) {
                    const double band = (hh + (noise2(wx / 5.0, wy / 5.0, 65u) - 0.5) * 1.6) / pm.strataM;
                    const int bi = int(std::floor(band));
                    t += pm.strata * (double(hash2(bi, 7, 67u) & 0xff) / 255.0 - 0.5);
                    joint = band - bi < 0.14;   // the dark joint between the layers
                }
                const int n = int(pm.ramp.size());
                int k = std::max(pm.floor, int(std::floor(std::clamp(t, 0.0, 0.999) * n)));
                if (joint) k -= 1;
                if (pm.speck > 0) {
                    const std::uint32_t hs = hash2(x0 * P + px, y0 * P + py, 69u);
                    if (double(hs & 0xffff) / 65535.0 < pm.speck) k += (hs >> 16) & 1 ? 1 : -1;
                }
                if (pm.rim > 0 && rim < pm.rim) k = mat == paintSnow ? std::max(0, k - 2) : 0;
                k = std::clamp(k, 0, n - 1);
                buf[std::size_t(py) * PW + px] = pm.ramp[std::size_t(k)];
                matBuf[std::size_t(py) * PW + px] = std::int16_t(mat), toneBuf[std::size_t(py) * PW + px] = std::uint8_t(k);
            }
        });
        if (edgeOver > 0) {   // LR-185: the lip of the higher surface and its shadow on the lower one
            auto rk = [&](int px, int py, int self) {
                if (px < 0 || py < 0 || px >= PW || py >= PH) return self;
                const int m = matBuf[std::size_t(py) * PW + px];
                return m < 0 ? -1 : edgeRank[std::size_t(m)] < 0 ? -2 : edgeSoft[std::size_t(m)] ? 0 : 1 + edgeRank[std::size_t(m)];
            };
            parallelRows(PH, [&](int r0, int r1) {
            for (int py = r0; py < r1; ++py)
                for (int px = 0; px < PW; ++px) {
                    const std::size_t i = std::size_t(py) * PW + px;
                    const int m = matBuf[i];
                    if (m >= 0 && edgeRank[std::size_t(m)] < 0) continue;   // rock and snow keep their own rims
                    const int self = m < 0 ? -1 : edgeSoft[std::size_t(m)] ? 0 : 1 + edgeRank[std::size_t(m)];
                    int lo = self, hi1 = self, hi2 = self;
                    static const int ox[4] = {0, 1, 0, -1}, oy[4] = {-1, 0, 1, 0};
                    for (int d = 0; d < 4; ++d) {
                        const int r1 = rk(px + ox[d], py + oy[d], self);
                        if (r1 == -2) continue;
                        lo = std::min(lo, r1), hi1 = std::max(hi1, r1);
                        if (d == 0 || d == 3)   // the light comes from the north-west: the shadow falls further south and east
                            if (const int r2 = rk(px + ox[d] * 2, py + oy[d] * 2, self); r2 != -2) hi2 = std::max(hi2, r2);
                    }
                    if (m >= 0) {
                        const PaintMat& pm = paintMats[std::size_t(m)];
                        int k = toneBuf[i];
                        if (self >= 1 && lo < self) k = lo < 0 ? 0 : std::min(k, 1);              // the turf's dark lip
                        else if (hi1 >= 1 && hi1 > self) k = std::max(0, k - 2);                   // the shadow under it
                        else if (hi2 >= 1 && hi2 > self && ((px + py) & 1)) k = std::max(0, k - 1);
                        else continue;
                        buf[i] = pm.ramp[std::size_t(std::min(k, int(pm.ramp.size()) - 1))];
                    } else if (edgeShadowA > 0) {
                        if (hi1 >= 1) buf[i] = std::uint32_t(edgeShadowA) << 24 | 0x1a140e;
                        else if (hi2 >= 1 && ((px + py) & 1)) buf[i] = std::uint32_t(edgeShadowA * 2 / 3) << 24 | 0x1a140e;
                    }
                }
            });
        }
        out->PW = PW, out->PH = PH, out->buf = std::move(buf), out->cellMat = std::move(cellMat), out->ok = true;
        out->done = true;
        });
        return job;
    }
    void paintTerrainOut(const Chunk& c, int x0, int y0, int w, int h, PaintJob& job) {
        if (!job.ok) return;
        const int PW = job.PW, PH = job.PH;
        std::vector<std::uint32_t>& buf = job.buf;
        std::vector<std::uint8_t>& cellMat = job.cellMat;
        {   // LR-185: what grows follows the painted land
            auto& pc = paintCells[(long long)int(std::floor(double(x0) / CH)) * 65536 + int(std::floor(double(y0) / CH))];
            if (pc != cellMat) pc = std::move(cellMat), const_cast<Chunk&>(c).scattered = false;
        }
        SDL_Texture* t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, PW, PH);
        if (!t) return;
        SDL_UpdateTexture(t, nullptr, buf.data(), PW * 4);
        SDL_SetTextureScaleMode(t, SDL_SCALEMODE_NEAREST);
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
        const SDL_FRect dst{0, 0, float(w * T), float(h * T)};
        SDL_RenderTexture(ren, t, nullptr, &dst);
        SDL_DestroyTexture(t);
    }
    // what grows on a chunk: at most one thing a cell, by the cell's hash, the ground's rules
    // and their clumps; nothing by walls, on plots, in rooms or on the sim's things
    // LR-185: the woods of a chunk by density (see ForestCfg). The lattice is the world's, so a grove crosses chunk borders whole.
    // LR-185: where a wood's animal is now: it walks from spot to spot round its home, then stands or grazes there
    struct CritterNow { double x = 0, y = 0; char face = 'S'; int col = 0; const Chunk::Critter* c = nullptr; };
    std::vector<CritterNow> critterNow;   // this frame's
    CritterNow critterAt(const Chunk::Critter& c, double sec) const {
        const ForestCfg& f = placer.forest;
        const double T = f.crCycle * (0.8 + 0.4 * double(c.seed & 0xff) / 255.0), u = sec / T + double((c.seed >> 8) & 0xff) / 255.0;
        const long long k = (long long)std::floor(u);
        auto spot = [&](long long i, double& x, double& y) {
            const std::uint32_t h = hash2(int(i & 0x7fffffff), int(c.seed & 0x7fff), 18570u + (c.seed >> 16));
            const double a = double(h & 0xffff) / 65536.0 * 6.2831853, r = c.range * std::sqrt(double((h >> 16) & 0xffff) / 65536.0);
            x = c.hx + std::cos(a) * r, y = c.hy + std::sin(a) * r;
        };
        double ax, ay, bx, by;
        spot(k - 1, ax, ay), spot(k, bx, by);
        const double dx = bx - ax, dy = by - ay, d = std::hypot(dx, dy), walkS = d / f.crSpeed, in = (u - double(k)) * T;
        CritterNow n;
        n.c = &c;
        const char face = std::abs(dx) > std::abs(dy) ? (dx > 0 ? 'E' : 'W') : (dy > 0 ? 'S' : 'N');
        n.face = face;
        if (in < walkS && d > 0.05) {
            const double q = in / walkS;
            n.x = ax + dx * q, n.y = ay + dy * q;
            n.col = 1 + (int(std::floor(in * f.crSpeed * 2.0)) & 3);
        } else {
            n.x = bx, n.y = by;
            const double rest = in - walkS;
            n.col = std::fmod(rest + double(c.seed & 7), 7.0) < 3.0 ? 5 : 0;   // grazing now and then
        }
        return n;
    }
    // ======================================================================
    // LR-200: living nature. Each tree, shrub, stone and tuft the scatter draws is a thing of the sim once one turns to
    // it: the sim makes the object where the picture stands (nature_claim, content/world/nature.json says of what type
    // by the picture's name), the acts of that type work on it; spent, it goes for good (nature_gone of the grid: the
    // picture is dropped or its stump drawn). A claimed thing ([7] = 1 in the grid's things) is drawn as its picture.
    struct NatRule {
        std::vector<std::string> match;
        std::string object;
        bool none = false;
    };
    std::vector<NatRule> natRules;
    std::string natGrassObject = "grass_patch";
    double natGrassCell = 2.0;
    const std::string natStump = "na_forest_stump", natStumpOld = "up_stump";
    void loadNatureRules(const Json& j) {
        natRules.clear();
        if (const Json g = j.value("grass", Json::object()); g.is_object())
            natGrassObject = g.value("object", std::string("grass_patch")), natGrassCell = std::max(0.5, g.value("cell_m", 2.0));
        for (const auto& r : j.value("rules", Json::array())) {
            if (!r.is_object()) continue;
            NatRule n;
            for (const auto& m : r.value("match", Json::array()))
                if (m.is_string()) n.match.push_back(m.get<std::string>());
            n.object = r.value("object", std::string());
            n.none = r.value("none", false);
            natRules.push_back(std::move(n));
        }
    }
    // the object type a picture becomes ("" none: not to be touched)
    const std::string& natObjectOf(const std::string& art) const {
        static const std::string none;
        for (const NatRule& r : natRules)
            for (const auto& m : r.match)
                if (!m.empty() && art.find(m) != std::string::npos) return r.none ? none : r.object;
        return none;
    }
    static long long natCm(double v) { return std::llround(v * 100.0); }
    static long long natKey(double x, double y) { return natCm(x) * 4294967296LL + (natCm(y) & 0xffffffffLL); }
    static bool natureThing(const Json& th) { return th.is_array() && th.size() >= 8 && th[7].is_number() && th[7].get<double>() > 0; }
    static double thingFill(const Json& th) { return th.is_array() && th.size() >= 7 && th[6].is_number() ? th[6].get<double>() : -1.0; }
    // after the scatter: the places gone dropped (or their stumps), the grass mown, the claimed things matched to their pictures
    void applyNature(Chunk& c) {
        c.natShown.clear();
        const Json& j = c.j;
        const double x0 = num(j, "x0"), y0 = num(j, "y0"), x1 = x0 + num(j, "w"), y1 = y0 + num(j, "h");
        std::unordered_map<long long, std::string> gone;
        for (const auto& g : arr(j, "nature_gone"))
            if (g.is_array() && g.size() >= 3) gone[natKey(g[0].get<double>(), g[1].get<double>())] = g[2].get<std::string>();
        std::unordered_map<long long, const Json*> claimed;
        std::vector<const Json*> mown;   // the grass cells cut down
        for (const auto& th : arr(j, "things")) {
            if (!natureThing(th)) continue;
            claimed[natKey(th[2].get<double>(), th[3].get<double>())] = &th;
            if (th[1].get<std::string>() == natGrassObject && thingFill(th) >= 0 && thingFill(th) < 0.99) mown.push_back(&th);
        }
        if (!gone.empty() || !claimed.empty()) {
            const std::string& stump = sprite(natStump) ? natStump : natStumpOld;
            std::vector<Chunk::Decor> keep;
            keep.reserve(c.decor.size());
            for (Chunk::Decor d : c.decor) {
                const long long k = natKey(d.x, d.y);
                if (const auto g = gone.find(k); g != gone.end()) {
                    if (g->second.empty()) continue;   // nothing left there
                    d.sprite = &stump, d.shadow = false, d.scale = 1.0f;
                    gone.erase(g);
                }
                if (const auto t = claimed.find(k); t != claimed.end()) {
                    c.natShown.insert((*t->second)[0].get<long long>());
                    // grass and plants picked bare are not seen until they grow again
                    if ((*t->second)[1].get<std::string>() == natGrassObject && thingFill(*t->second) >= 0 && thingFill(*t->second) < 0.5) continue;
                }
                keep.push_back(d);
            }
            for (const auto& [k, left] : gone) {   // a stump of a tree the scatter does not grow now (the land repainted): still there
                if (left.empty()) continue;
                const double gx = double(k >> 32) / 100.0, gy = double(std::int32_t(k & 0xffffffffLL)) / 100.0;
                if (gx < x0 || gx >= x1 || gy < y0 || gy >= y1) continue;
                Chunk::Decor d;
                d.x = float(gx), d.y = float(gy), d.sprite = &stump, d.snow = snowyAt(gx, gy);
                keep.push_back(d);
                if (const auto t = claimed.find(k); t != claimed.end()) c.natShown.insert((*t->second)[0].get<long long>());
            }
            c.decor = std::move(keep);
        }
        if (!mown.empty()) {   // a mown cell keeps only as many tufts as have grown back
            const double hc = natGrassCell / 2;
            std::vector<Chunk::Tuft> keep;
            keep.reserve(c.grass.size());
            for (const Chunk::Tuft& t : c.grass) {
                bool cut = false;
                for (const Json* m : mown) {
                    if (std::abs(t.x - (*m)[2].get<double>()) > hc || std::abs(t.y - (*m)[3].get<double>()) > hc) continue;
                    cut = double(hash2(int(t.x * 64), int(t.y * 64), 200u) & 0xffff) / 65536.0 >= thingFill(*m);
                    break;
                }
                if (!cut) keep.push_back(t);
            }
            c.grass = std::move(keep);
        }
    }
    // the picture of the scatter under a point of the screen (the frontmost whose picture covers it), null: none
    const Chunk::Decor* decorAtScreen(float px, float py, std::string* object = nullptr) {
        const Chunk::Decor* best = nullptr;
        double bestDepth = -1e300;
        const float sc = float(scale());
        for (const auto& [k, c] : chunks)
            for (const Chunk::Decor& d : c.decor) {
                if (!d.sprite) continue;
                const std::string& ob = natObjectOf(*d.sprite);
                if (ob.empty()) continue;
                float sx, sy;
                toScreen(d.x, d.y, sx, sy);
                // the picture's box: a kit's tree is about its size of metres tall, a drawn one by its pixels
                float w, h;
                if (d.sprite->rfind("kit:", 0) == 0) h = float(6.0 * d.scale * T * sc), w = h * 0.55f;
                else {
                    const Sprite sp = sprite(*d.sprite);
                    if (!sp) continue;
                    const SDL_FRect r = uprightRect(sp, sx, sy, sc * d.scale);
                    w = std::max(r.w, float(0.5 * T * sc)), h = std::max(r.h, float(0.4 * T * sc));
                }
                if (px < sx - w / 2 || px > sx + w / 2 || py < sy - h || py > sy + float(0.25 * T * sc)) continue;
                const double dp = use3d() ? v3.depth(d.x, d.y, groundH(d.x, d.y)) : d.y;
                if (dp > bestDepth) bestDepth = dp, best = &d, object && (*object = ob, true);
            }
        return best;
    }
    // the grass under a world point: a tuft of the thick grass within reach of it
    bool grassAt(double wx, double wy) const {
        for (const auto& [k, c] : chunks) {
            const double x0 = num(c.j, "x0"), y0 = num(c.j, "y0");
            if (wx < x0 - 1 || wy < y0 - 1 || wx > x0 + num(c.j, "w") + 1 || wy > y0 + num(c.j, "h") + 1) continue;
            for (const Chunk::Tuft& t : c.grass)
                if (!t.flower && std::abs(t.x - wx) < 0.6 && std::abs(t.y - wy) < 0.6) return true;
        }
        return false;
    }
    // the sim's thing for a picture of the land (made on the first turn to it); -1: none to be had
    long long claimNature(double x, double y, const std::string& art) {
        const Json r = cmd({{"op", "cmd"}, {"type", "nature_claim"}, {"args", {{"x", double(natCm(x)) / 100.0}, {"y", double(natCm(y)) / 100.0}, {"art", art}}}});
        if (!str(r, "result").empty() && str(r, "result") != "ok") {
            toast(str(r, "text").empty() ? str(r, "result") : str(r, "text"));
            return -1;
        }
        for (auto& [k, c] : chunks)   // the grid round it again soon: the thing shows as claimed
            if (std::abs(num(c.j, "x0") + num(c.j, "w") / 2 - x) < CH && std::abs(num(c.j, "y0") + num(c.j, "h") / 2 - y) < CH) c.at = 0;
        return r.contains("object") && r["object"].is_number() ? r["object"].get<long long>() : -1;
    }
    void scatterChunk(Chunk& c) {
        scatterChunkRules(c);
        applyNature(c);
    }
    void scatterChunkRules(Chunk& c) {
        c.decor.clear();
        c.critters.clear();
        c.grass.clear();
        c.scattered = true;
        ++c.decorGen;
        if (placer.empty()) return;
        const Json& j = c.j;
        const int w = int(num(j, "w")), h = int(num(j, "h")), x0 = int(num(j, "x0")), y0 = int(num(j, "y0"));
        const std::string ground = str(j, "ground"), crop = str(j, "crop");
        if (w <= 0 || h <= 0 || ground.size() < std::size_t(w * h)) return;
        const Json names = ST.value("ground", Json::array());
        const Json sc = NATURE.value("scatter", Json::object());
        const std::uint32_t seed = std::uint32_t(sc.value("seed", 1));
        const double clear = sc.value("clear_m", 2.0);
        std::vector<std::uint8_t> busy(std::size_t(w * h), 0);
        auto mark = [&](double ax, double ay, double bx, double by) {
            for (int y = std::max(0, int(std::floor(ay - clear)) - y0); y <= std::min(h - 1, int(std::floor(by + clear)) - y0); ++y)
                for (int x = std::max(0, int(std::floor(ax - clear)) - x0); x <= std::min(w - 1, int(std::floor(bx + clear)) - x0); ++x) busy[std::size_t(y * w + x)] = 1;
        };
        for (const auto& [k, o] : chunks) {   // the neighbours' walls reach over the border too
            if (std::abs(num(o.j, "x0") - x0) > CH || std::abs(num(o.j, "y0") - y0) > CH) continue;
            for (const auto& e : arr(o.j, "edges")) {
                const bool hz = str(e, "axis") == "h";
                mark(num(e, "x"), num(e, "y"), num(e, "x") + (hz ? num(e, "len") : 0), num(e, "y") + (hz ? 0 : num(e, "len")));
            }
            for (const auto& r : arr(o.j, "rooms")) mark(num(r, "x0"), num(r, "y0"), num(r, "x1"), num(r, "y1"));
            for (const auto& th : arr(o.j, "things"))
                if (th.is_array() && th.size() >= 4 && !natureThing(th)) mark(th[2].get<double>() + clear - 0.6, th[3].get<double>() + clear - 0.6, th[2].get<double>() - clear + 0.6, th[3].get<double>() - clear + 0.6);
        }
        const std::string& placeSet = setAt(x0 + w / 2.0, y0 + h / 2.0);   // LR-184: the belt's own plants
        const auto pcIt = paintCells.find((long long)(x0 / CH) * 65536 + y0 / CH);
        const std::vector<std::uint8_t>* pcells = pcIt != paintCells.end() && pcIt->second.size() == std::size_t(w * h) ? &pcIt->second : nullptr;
        if (grassCfg.on) {   // LR-184: the thick grass: tufts on every cell of a grassy land outside the rooms
            std::vector<std::uint8_t> inside(std::size_t(w * h), 0);
            for (const auto& [k, o] : chunks) {
                if (std::abs(num(o.j, "x0") - x0) > CH || std::abs(num(o.j, "y0") - y0) > CH) continue;
                for (const auto& r : arr(o.j, "rooms"))
                    for (int y = std::max(0, int(num(r, "y0")) - y0); y <= std::min(h - 1, int(num(r, "y1")) - y0); ++y)
                        for (int x = std::max(0, int(num(r, "x0")) - x0); x <= std::min(w - 1, int(num(r, "x1")) - x0); ++x) inside[std::size_t(y * w + x)] = 1;
            }
            const auto hpg = heights.find((long long)(x0 / CH) * 65536 + y0 / CH);
            const auto ps = grassCfg.sets.find(placeSet);
            std::vector<const GrassLand*> land(names.size(), nullptr);
            for (std::size_t g = 0; g < names.size(); ++g) {
                const std::string gn = names[g].get<std::string>();
                if (ps != grassCfg.sets.end())
                    if (const auto it = ps->second.find(gn); it != ps->second.end()) land[g] = &it->second;
                if (!land[g])
                    if (const auto it = grassCfg.grounds.find(gn); it != grassCfg.grounds.end()) land[g] = &it->second;
            }
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const std::size_t i = std::size_t(y * w + x);
                    const int g = ground[i] - 97;
                    if (g < 0 || g >= int(land.size()) || !land[std::size_t(g)] || inside[i]) continue;
                    if (i < crop.size() && crop[i] != '.') continue;
                    if (pcells && (*pcells)[i]) continue;   // rock, snow, bare earth
                    if (!pcells && hpg != heights.end()) {
                        const HeightPatch& H = hpg->second;
                        if (std::hypot(double(H.at(x + 1, y)) - H.at(x, y), double(H.at(x, y + 1)) - H.at(x, y)) > 0.55) continue;   // rock shows there
                    }
                    const GrassLand& L = *land[std::size_t(g)];
                    const int X = x0 + x, Y = y0 + y;
                    // thicker and thinner in patches
                    const double dens = grassCfg.perM2 * L.k * (0.55 + 0.9 * noise2(X / 9.0, Y / 9.0, seed * 17u + 5u));
                    const std::uint32_t h0 = hash2(X, Y, seed + 184u);
                    const int n = int(dens) + (double(h0 & 0xffff) / 65536.0 < dens - int(dens) ? 1 : 0);
                    for (int q = 0; q < n; ++q) {
                        const std::uint32_t hh = hash2(X * 7 + q, Y * 13 + q * 3, seed + 1840u);
                        Chunk::Tuft t;
                        t.x = float(X + double(hh & 0xff) / 255.0), t.y = float(Y + double((hh >> 8) & 0xff) / 255.0);
                        t.spr = std::uint8_t((hh >> 16) % grassCfg.spr.size());
                        if (!grassCfg.flowers.empty() && double(hash2(X + q * 31, Y - q * 17, seed + 1860u) & 0xffff) / 65536.0 < L.flowers) {
                            t.flower = 1, t.spr = std::uint8_t((hh >> 16) % grassCfg.flowers.size());
                            t.ph = float((hh >> 4) & 0xff) / 255.0f * 6.2832f;
                            c.grass.push_back(t);
                            continue;
                        }
                        // the tone drifts in patches (lighter and darker sweeps of the field), a little of its own on each tuft
                        const double tn = std::clamp(noise2(t.x / grassCfg.toneM, t.y / grassCfg.toneM, seed * 13u + 3u) * 1.5 - 0.25 + (double((hh >> 20) & 0xff) / 255.0 - 0.5) * 0.45, 0.0, 0.999) * double(L.cols.size() - 1);
                        const ui::Colour &c0 = L.cols[std::size_t(tn)], &c1 = L.cols[std::min(L.cols.size() - 1, std::size_t(tn) + 1)];
                        const float fr = float(tn - std::floor(tn));
                        t.r = c0.r + (c1.r - c0.r) * fr, t.g = c0.g + (c1.g - c0.g) * fr, t.b = c0.b + (c1.b - c0.b) * fr;
                        t.ph = float((hh >> 4) & 0xff) / 255.0f * 6.2832f;
                        c.grass.push_back(t);
                    }
                }
        }
        // LR-201: the woods, the scatter and the clusters: the same placement as the sim's (client2d/nature_place)
        const auto hp = heights.find((long long)(x0 / CH) * 65536 + y0 / CH);
        struct WinLand final : lr::client2d::NatureLand {
            const Impl* win = nullptr;
            const HeightPatch* hp = nullptr;
            double height(double x, double y) const override { return win->groundH(x, y); }
            bool snowy(double x, double y) const override { return win->snowyAt(x, y); }
            double corner(int x, int y) const override { return hp ? double(hp->at(x - hp->x0, y - hp->y0)) : 0.0; }
        } land;
        land.win = this, land.hp = hp != heights.end() ? &hp->second : nullptr;
        std::vector<std::string> nameList;
        nameList.reserve(names.size());
        for (const auto& n : names) nameList.push_back(n.is_string() ? n.get<std::string>() : std::string());
        lr::client2d::NatureChunk nc;
        nc.x0 = x0, nc.y0 = y0, nc.w = w, nc.h = h;
        nc.ground = &ground, nc.crop = &crop, nc.names = &nameList, nc.pcells = pcells, nc.paintOfGround = &paintOfGround, nc.set = &placeSet;
        nc.heights = land.hp != nullptr;
        nc.busy = &busy;
        std::vector<lr::client2d::NatureDecor> placed;
        std::vector<lr::client2d::NatureCritter> crs;
        placer.place(nc, land, placed, &crs);
        c.decor.reserve(placed.size());
        for (const auto& d : placed) {
            Chunk::Decor o;
            o.x = d.x, o.y = d.y, o.sprite = d.art, o.shadow = d.shadow, o.snow = d.snow, o.flip = d.flip, o.scale = d.scale;
            if (o.sprite && o.sprite->rfind("p3:", 0) == 0) o.sprite = d3Variant(*o.sprite, d.x, d.y);   // LR-265: each place its own
            c.decor.push_back(o);
        }
        for (const auto& k : crs) c.critters.push_back(Chunk::Critter{k.hx, k.hy, k.range, k.kind, k.seed});
    }
    // LR-178: view3d.json (keeps the camera's turn)
    void loadView3d(const Json& j) {
        View3d d;
        v3.enabled = j.value("enabled", d.enabled);
        v3.pitchDeg = j.value("pitch_deg", d.pitchDeg);
        v3.vk = j.value("vertical_scale", d.vk);
        v3.oblGround = j.value("ground_px", 0.0) / T, v3.oblHeight = j.value("height_px", 0.0) / T;   // LR-180: the oblique view
        v3.stepDeg = j.value("turn_step_deg", d.stepDeg);
        v3.turnDegS = j.value("turn_speed_deg_s", d.turnDegS);
        v3.freeCam = j.value("free_camera", d.freeCam);   // LR-359
        v3.pitchMinDeg = j.value("pitch_min_deg", d.pitchMinDeg), v3.pitchMaxDeg = j.value("pitch_max_deg", d.pitchMaxDeg);
        v3.tiltDegS = j.value("tilt_speed_deg_s", d.tiltDegS), v3.orbitDegPx = j.value("orbit_deg_px", d.orbitDegPx);
        if (!v3.freeCam) v3.tilt = -1;
        v3.ambient = j.value("ambient", d.ambient);
        v3.diffuse = j.value("diffuse", d.diffuse);
        v3.shadeMin = j.value("shade_min", d.shadeMin);
        v3.flatBright = j.value("flat_brightness", d.flatBright);
        if (!yawSet) v3.yaw = v3.yawTo = j.value("yaw_deg", 0.0) * 3.14159265358979 / 180.0, yawSet = true;   // LR-179: the camera starts isometric
        if (j.contains("light") && j["light"].is_array() && j["light"].size() == 3)
            for (int k = 0; k < 3; ++k) v3.light[k] = j["light"][std::size_t(k)].get<double>();
    }

    // --- ground chunks --------------------------------------------------------------------
    // LR-156: the cliff pieces a cell shows, bottom first (as web/game2d.js cliffPieces): the mask
    // of its higher neighbours (1 N, 2 E, 4 S, 8 W, 16 NE, 32 SE, 64 SW, 128 NW), style, ramp, variant
    static std::vector<std::string> cliffPieces(int m, const std::string& style, bool ramp, int v) {
        const std::string p = "cf_" + style + "_";
        std::vector<std::string> out;
        auto side = [&](const char* d) { out.push_back(ramp ? p + "ramp_" + d : p + d + "_" + std::to_string(v)); };
        if (m & 4) side("s");
        else {
            if ((m & 32) && !(m & 2)) out.push_back(p + "c_se");
            if ((m & 64) && !(m & 8)) out.push_back(p + "c_sw");
        }
        if (m & 2) side("e");
        if (m & 8) side("w");
        if (m & 1) side("n");
        else {
            if ((m & 16) && !(m & 2)) out.push_back(p + "c_ne");
            if ((m & 128) && !(m & 8)) out.push_back(p + "c_nw");
        }
        return out;
    }
    std::string tileSprite(const std::string& g, int v) const {
        const Json tiles = MAP.value("tiles", Json::object());
        if (tiles.contains(g) && tiles[g].is_array() && !tiles[g].empty()) return tiles[g][std::size_t(v) % tiles[g].size()].get<std::string>();
        return "tl_grass";
    }
    // LR-178: where two grounds meet, the one higher in map2d.json "blend.order" reaches over
    // the edge into the other's cell with a ragged pixel border and a darker rim (side and
    // corner pieces cut from its own tile, made once into the atlas)
    Sprite blendPiece(const std::string& tile, int side, int variant) {
        const std::string k = "blend:" + tile + ":" + std::to_string(side) + ":" + std::to_string(variant);
        if (const Sprite* sp = atlas.find(k)) return *sp;
        Pixels p = sprites.get(tile);
        if (p.size != T) return atlas.put(k, Pixels{});
        const Json B = MAP.value("blend", Json::object());
        const int d0 = B.contains("depth_px") ? B["depth_px"][0].get<int>() : 2, d1 = B.contains("depth_px") ? B["depth_px"][1].get<int>() : 4;
        const double rim = B.value("rim", 0.62);
        // the reach along the edge: a ragged line in whole pixels, steps of at most one
        std::array<int, T> reach{};
        std::uint32_t hsh = std::uint32_t(variant * 2654435761u + 977u);
        int r = (d0 + d1) / 2;
        for (int a = 0; a < T; ++a) {
            hsh = hsh * 1664525u + 1013904223u;
            const int st = int((hsh >> 24) % 3) - 1;
            r = std::clamp(r + st, d0, d1);
            reach[std::size_t(a)] = r;
        }
        auto inside = [&](int x, int y) -> bool {
            if (x < 0 || y < 0 || x >= T || y >= T) return false;
            if (side < 4) {   // N E S W: depth from that edge
                const int along = side == 0 || side == 2 ? x : y;
                const int from = side == 0 ? y : side == 1 ? T - 1 - x : side == 2 ? T - 1 - y : x;
                return from < reach[std::size_t(along)];
            }
            // corners NE SE SW NW: a ragged quarter round the corner
            const int cx = side == 4 || side == 5 ? T - 1 : 0, cy = side == 4 || side == 7 ? 0 : T - 1;
            const double d = std::hypot(double(x - cx), double(y - cy));
            return d < reach[std::size_t((x + y) % T)] + 0.6;
        };
        for (int y = 0; y < T; ++y)
            for (int x = 0; x < T; ++x) {
                Rgba& c = p.px[std::size_t(y * T + x)];
                if (!inside(x, y)) {
                    c = 0;
                    continue;
                }
                // the rim: a kept pixel next to a cut one inside the cell
                const bool edge = (!inside(x - 1, y) && x > 0) || (!inside(x + 1, y) && x < T - 1) || (!inside(x, y - 1) && y > 0) || (!inside(x, y + 1) && y < T - 1);
                if (edge && (c >> 24)) c = mulRgb(c, rim);
            }
        return atlas.put(k, p);
    }
    // LR-196: a cell the painted terrain covers whole (its ground has a paint): its tile and edges are not drawn under it
    bool paintedOver(int gi) const {
        return !glyphs && painted3d() && gi >= 0 && gi < int(paintOfGround.size()) && paintOfGround[std::size_t(gi)] >= 0 && !SDL_getenv("LR_2D_TILES_UNDER");
    }
    void blendGround(const Json& j, const std::string& ground, const std::string& var, const Json& names) {
        const Json B = MAP.value("blend", Json::object());
        if (!B.contains("order") || !B["order"].is_array()) return;
        std::vector<int> rank(names.size(), -1);
        for (std::size_t g = 0; g < names.size(); ++g)
            for (std::size_t o = 0; o < B["order"].size(); ++o)
                if (B["order"][o] == names[g]) rank[g] = int(o);
        const int w = int(num(j, "w")), h = int(num(j, "h")), nv = std::max(1, B.value("variants", 3));
        const int bx0 = int(num(j, "x0")), by0 = int(num(j, "y0"));
        auto G = [&](int x, int y) -> int {
            if (x < 0 || y < 0 || x >= w || y >= h) {   // LR-179: the neighbour chunk's ground
                const int X = bx0 + x, Y = by0 + y;
                if (X < 0 || Y < 0) return -1;
                const auto nb = chunks.find(std::to_string(X / CH) + "," + std::to_string(Y / CH));
                if (nb == chunks.end()) return -1;
                const Json& nj = nb->second.j;
                const int nw = int(num(nj, "w")), lx = X - int(num(nj, "x0")), ly = Y - int(num(nj, "y0"));
                if (!nj.contains("ground") || !nj["ground"].is_string()) return -1;
                const std::string& ng = nj["ground"].get_ref<const std::string&>();
                const std::size_t i = std::size_t(ly * nw + lx);
                return lx >= 0 && ly >= 0 && lx < nw && i < ng.size() ? ng[i] - 97 : -1;
            }
            const std::size_t i = std::size_t(y * w + x);
            return i < ground.size() ? ground[i] - 97 : -1;
        };
        auto R = [&](int g) { return g >= 0 && g < int(rank.size()) ? rank[std::size_t(g)] : -1; };
        static const int dx[8] = {0, 1, 0, -1, 1, 1, -1, -1}, dy[8] = {-1, 0, 1, 0, -1, 1, 1, -1};
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const int own = G(x, y), ro = R(own);
                if (ro < 0 || paintedOver(own)) continue;
                const std::size_t i = std::size_t(y * w + x);
                const int v = i * 2 + 1 < var.size() ? std::stoi(var.substr(i * 2, 2), nullptr, 16) : 0;
                // the higher grounds round the cell, lowest rank first so the highest lies on top
                std::vector<std::pair<int, int>> over;   // (rank, side)
                for (int d = 0; d < 8; ++d) {
                    const int n = G(x + dx[d], y + dy[d]), rn = R(n);
                    if (rn <= ro) continue;
                    if (d >= 4) {   // a corner only where neither side next to it is that ground
                        const int a = G(x + dx[d], y), b = G(x, y + dy[d]);
                        if (a == n || b == n) continue;
                    }
                    over.push_back({rn, d});
                }
                std::sort(over.begin(), over.end());
                for (const auto& [rn, d] : over) {
                    const int n = G(x + dx[d], y + dy[d]);
                    const std::string gname = names[std::size_t(n)].get<std::string>();
                    // the piece's raggedness follows the shared edge, so both sides of a long border vary
                    const int along = d == 0 || d == 2 ? x : y;
                    blit(blendPiece(tileSprite(gname, v), d, (along * 7 + (d < 4 ? 0 : 3) + v) % nv), float(x * T), float(y * T), T, T);
                }
            }
    }
    // LR-196: false while its painted terrain is still being made (the old picture stays meanwhile)
    bool paintChunk(Chunk& c) {
        std::unique_ptr<PaintJob> terrain;
        if (!glyphs && painted3d()) {
            const Json& j = c.j;
            const int w = int(num(j, "w")), h = int(num(j, "h")), x0 = int(num(j, "x0")), y0 = int(num(j, "y0"));
            const long long key = (long long)int(std::floor(double(x0) / CH)) * 65536 + int(std::floor(double(y0) / CH));
            std::unique_ptr<PaintJob>& job = paintJobs[key];
            if (job && job->done && job->gen != c.paintGen) job.reset();   // made for an older paint
            if (!job) {
                int running = 0;
                for (const auto& [k, pj] : paintJobs)
                    if (pj && !pj->done) ++running;
                if (running >= 1) return false;
                timed("p.terrainIn", [&] { job = paintTerrainJob(c, x0, y0, w, h, str(j, "ground")); });
                if (SDL_getenv("LR_2D_SYNC_PAINT") && job->th.joinable()) job->th.join();
            }
            if (!job->done) return false;
            if (job->th.joinable()) job->th.join();
            terrain = std::move(job);
            paintJobs.erase(key);
        }
        if (!c.tex) {
            c.tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, CH * T, CH * T);
            if (!c.tex) return false;
            SDL_SetTextureScaleMode(c.tex, SDL_SCALEMODE_NEAREST);
            SDL_SetTextureBlendMode(c.tex, SDL_BLENDMODE_BLEND);
        }
        SDL_Texture* was = SDL_GetRenderTarget(ren);
        SDL_SetRenderTarget(ren, c.tex);
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 0);
        SDL_RenderClear(ren);
        const Json& j = c.j;
        const int w = int(num(j, "w")), h = int(num(j, "h")), x0 = int(num(j, "x0")), y0 = int(num(j, "y0"));
        const std::string ground = str(j, "ground"), var = str(j, "var");
        const Json names = ST.value("ground", Json::array());
        const Json gg = MAP.value("glyph_ground", Json::object());
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const std::size_t i = std::size_t(y * w + x);
                const int gi = i < ground.size() ? ground[i] - 97 : 0;
                if (paintedOver(gi)) continue;
                int v = 0;
                if (i * 2 + 1 < var.size()) v = std::stoi(var.substr(i * 2, 2), nullptr, 16);
                const std::string gname = gi >= 0 && gi < int(names.size()) ? names[std::size_t(gi)].get<std::string>() : "grass";
                if (glyphs) {
                    fill(float(x * T), float(y * T), T, T, hexc("#100c08"));
                    const std::string cl = gg.contains(gname) ? gg[gname][1].get<std::string>() : "l";
                    fill(float(x * T + 6), float(y * T + 6), 4, 4, col(sprites.colour(cl), 0.55f));
                    continue;
                }
                const Sprite sp = sprite(tileSprite(gname, v));
                const bool turn = gname == "grass" || gname == "meadow" || gname == "forest" || gname == "marsh" || gname == "sand" ||
                                  gname == "rock" || gname == "snow" || gname == "dirt";   // LR-178
                const int rot = turn ? (v >> 4) & 3 : 0;
                blit(sp, float(x * T), float(y * T), T, T, 1.0f, rot * 90.0);
            }
        if (!glyphs) timed("p.blend", [&] { blendGround(j, ground, var, names); });   // LR-178: pixel edges between the grounds
        if (terrain) timed("p.terrainOut", [&] { paintTerrainOut(c, x0, y0, w, h, *terrain); });   // LR-179: one painted terrain over the natural ground
        // LR-156: the relief: lower ground a little darker (the cliffs come over the crops)
        const std::string level = str(j, "level");
        const Json crules = CLIFFS.value("rules", Json::object());
        if (!level.empty() && !glyphs && !use3d()) {   // LR-178: the 3D view lights the slopes itself
            const double low = num(crules, "shade_low", 0.16), per = num(crules, "shade_per_level", 0.02);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const std::size_t i = std::size_t(y * w + x);
                    const double a = i < level.size() ? low - per * double(level[i] - '0') : 0.0;
                    if (a > 0.005) fill(float(x * T), float(y * T), T, T, hexc("#000000").withAlpha(float(a)));
                }
        }
        // AL-112: fields and gardens over the ground (one char per cell, '.' none)
        const std::string crop = str(j, "crop");
        const Json cropTiles = j.value("crop_tiles", Json::array());
        if (!crop.empty())
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const std::size_t i = std::size_t(y * w + x);
                    if (i >= crop.size() || crop[i] == '.') continue;
                    const std::size_t k = std::size_t(crop[i] - '0');
                    if (k >= cropTiles.size() || !cropTiles[k].is_array() || cropTiles[k].size() < 2) continue;
                    const std::string name = cropTiles[k][0].get<std::string>();
                    const int rot = cropTiles[k][1].get<int>();
                    if (glyphs) {
                        if (name.find("path") != std::string::npos) continue;
                        char cl = 'l';
                        if (name.find("over") != std::string::npos) cl = 'T';
                        else if (name.find("ripe") != std::string::npos) cl = 'y';
                        else if (name.find("tilled") != std::string::npos || name.find("sown") != std::string::npos) cl = 'n';
                        else if (name.find("fallow") != std::string::npos || name.find("bare") != std::string::npos ||
                                 name.find("stubble") != std::string::npos) cl = 't';
                        fill(float(x * T), float(y * T), T, T, hexc("#100c08"));
                        fill(float(x * T + 5), float(y * T + 5), 6, 6, col(sprites.colour(cl), 0.7f));
                        continue;
                    }
                    blit(sprite(name), float(x * T), float(y * T), T, T, 1.0f, rot * 90.0);
                }
        // LR-156: cliffs of the higher neighbours (mask, style, ramp per cell; web/game2d.js cliffPieces)
        const std::string cliff = str(j, "cliff"), cstyle = str(j, "cliff_style");
        const Json cstyles = j.value("cliff_styles", Json::array());
        if (!cliff.empty() && cstyle.size() * 2 == cliff.size() && !use3d()) {
            const int nv = std::max(1, int(num(crules, "variants", 1)));
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const std::size_t i = std::size_t(y * w + x);
                    if (i >= cstyle.size()) break;
                    const int m = std::stoi(cliff.substr(i * 2, 2), nullptr, 16);
                    if (!m) continue;
                    const char sc = cstyle[i];
                    const bool ramp = sc < 'a';
                    const std::size_t si = std::size_t(sc - (ramp ? 'A' : 'a'));
                    const std::string style = si < cstyles.size() && cstyles[si].is_string() ? cstyles[si].get<std::string>() : "stone";
                    if (glyphs) {
                        fill(float(x * T + 2), float(y * T + ((m & 1) ? 2 : 11)), T - 4, 3, col(sprites.colour('x'), 0.8f));
                        continue;
                    }
                    int v = 0;
                    if (i * 2 + 1 < var.size()) v = std::stoi(var.substr(i * 2, 2), nullptr, 16) % nv;
                    for (const std::string& nm : cliffPieces(m, style, ramp, v)) blit(sprite(nm), float(x * T), float(y * T), T, T, 1.0f, 0.0);
                }
        }
        // walls, doors, windows of the ground storey on the cell lines (4 px strips)
        auto pc = [&](char l) { return col(sprites.colour(l)); };
        for (const auto& e : arr(j, "edges")) {
            if (use3d()) break;   // LR-179: the walls stand up (drawWallBox)
            if (num(e, "z") != 0 || str(e, "kind") == "gable") continue;
            const std::string piece = str(e, "piece"), kind = str(e, "kind");
            char a = 'n', b = 'N';
            if (piece.find("daub") != std::string::npos) a = 'w', b = 'e';
            else if (piece.find("stone") != std::string::npos) a = 'W', b = 'M';
            const float lx = float((num(e, "x") - x0) * T), ly = float((num(e, "y") - y0) * T), len = float(num(e, "len") * T);
            const bool hz = str(e, "axis") == "h";
            const float rx = hz ? lx : lx - 2, ry = hz ? ly - 2 : ly, rw = hz ? len : 4, rh = hz ? 4 : len;
            const float al = flag(e, "built") ? 1.0f : 0.45f;
            if (glyphs) {
                fill(rx, ry, rw, rh, col(sprites.colour(kind == "door" ? 'o' : 'w'), al));
                continue;
            }
            fill(rx - 1, ry - 1, rw + 2, rh + 2, kOut.withAlpha(al));
            fill(rx, ry, rw, rh, pc(a).withAlpha(al));
            for (float k = 3; k < len; k += 6)
                if (hz) fill(lx + k, ly - 2, 1, 4, pc(b).withAlpha(al));
                else fill(lx - 2, ly + k, 4, 1, pc(b).withAlpha(al));
            if (kind == "door") {
                if (hz) {
                    fill(lx + 6, ly - 2, len - 12, 4, pc('n').withAlpha(al));
                    fill(lx + 6, ly - 2, 1, 4, kOut.withAlpha(al));
                    fill(lx + len - 7, ly - 2, 1, 4, kOut.withAlpha(al));
                    fill(lx + 8, ly - 1, len - 16, 2, pc('t').withAlpha(al));
                } else {
                    fill(lx - 2, ly + 6, 4, len - 12, pc('n').withAlpha(al));
                    fill(lx - 2, ly + 6, 4, 1, kOut.withAlpha(al));
                    fill(lx - 2, ly + len - 7, 4, 1, kOut.withAlpha(al));
                    fill(lx - 1, ly + 8, 2, len - 16, pc('t').withAlpha(al));
                }
            } else if (kind == "window") {
                if (hz) fill(lx + 10, ly - 1, len - 20, 2, pc('U').withAlpha(al));
                else fill(lx - 1, ly + 10, 2, len - 20, pc('U').withAlpha(al));
            }
        }
        SDL_SetRenderTarget(ren, was);
        c.painted = true;
        c.glyph = glyphs;
        c.as3d = use3d();
        return true;
    }
    bool paintBusy(const Chunk& c) const {   // LR-196: its terrain is being made
        const long long key = (long long)int(std::floor(num(c.j, "x0") / CH)) * 65536 + int(std::floor(num(c.j, "y0") / CH));
        return paintJobs.count(key) > 0;
    }
    // LR-185: LR_2D_PROFILE=1: where a frame's time goes, printed every 2 s (ms a frame); LR_2D_PAN="dx,dy" m/s moves the camera
    // LR-196: the chunks of this frame with the ring round the view; a ring chunk's piece of work (a paint, a
    // mesh, the scatter, the grass, the trees, the shadows) only one a frame
    std::vector<std::pair<int, int>> warmVc;
    std::set<long long> warmKeys;
    bool warmUsed = false;
    bool mayBuild(int cx, int cy) {
        if (warmKeys.count((long long)cx * 65536 + cy)) return true;
        if (warmUsed) return false;
        warmUsed = true;
        return true;
    }
    struct Prof {
        bool on = false;
        double since = 0;
        int frames = 0;
        std::map<std::string, double> ms;   // a part -> its ms over the window
        std::map<std::string, int> n;       // a count -> over the window
        // LR-194: the worst frame of the window (a hitch) and where its time went
        double last = 0, worst = 0;
        std::map<std::string, double> before, worstParts;
        int hitches = 0;   // frames over 33 ms
    } prof;
    double panX = 0, panY = 0;
    template <class F>
    void timed(const char* what, F&& f) {
        if (!prof.on) return void(f());
        const double t0 = preciseMs();
        f();
        prof.ms[what] += preciseMs() - t0, ++prof.n[what];
    }
    void profFrame() {
        if (!prof.on) return;
        ++prof.frames;
        const double t = preciseMs();
        if (prof.since == 0) prof.since = t;
        if (prof.last > 0) {
            const double dt = t - prof.last;
            if (dt > 33) ++prof.hitches;
            if (dt > prof.worst) {
                prof.worst = dt;
                prof.worstParts.clear();
                for (const auto& [k, v] : prof.ms) {
                    const auto b = prof.before.find(k);
                    const double d = v - (b == prof.before.end() ? 0.0 : b->second);
                    if (d > 0.5) prof.worstParts[k] = d;
                }
            }
        }
        prof.last = t;
        prof.before = prof.ms;
        if (t - prof.since < 2000) return;
        const double f = std::max(1, prof.frames);
        std::cerr << "PROF fps " << int(f * 1000 / (t - prof.since)) << " zoom " << zoom << (farZoom ? " far" : "") << " chunks " << chunks.size() << " |";
        for (const auto& [k, v] : prof.ms) std::cerr << " " << k << " " << std::fixed << std::setprecision(1) << v / f;
        std::cerr << " | per frame:";
        for (const auto& [k, v] : prof.n) std::cerr << " " << k << " " << std::setprecision(2) << v / f;
        if (g2_IsGpu(ren)) {   // LR-194: what the GPU layer did in the last frame
            const G2Stats g = g2_LastFrameStats(ren);
            std::cerr << " | gpu draws " << g.draws << " passes " << g.passes << " uploads " << g.uploads << " cmds " << g.commands << " verts " << g.vertices;
        }
        std::cerr << std::endl;
        {   // LR-194: the hitches
            std::vector<std::pair<double, std::string>> top;
            for (const auto& [k, v] : prof.worstParts) top.push_back({v, k});
            std::sort(top.rbegin(), top.rend());
            std::cerr << "HITCH worst " << std::fixed << std::setprecision(1) << prof.worst << " ms, frames over 33 ms " << prof.hitches << " |";
            for (std::size_t i = 0; i < top.size() && i < 10; ++i) std::cerr << " " << top[i].second << " " << top[i].first;
            std::cerr << std::endl;
        }
        prof.ms.clear(), prof.n.clear(), prof.frames = 0, prof.since = t;
        prof.before.clear(), prof.worstParts.clear(), prof.worst = 0, prof.hitches = 0;
    }
    std::set<long long> chunkAsked;   // LR-196: chunks asked for, their answers on the way
    // a chunk asked for (from the calls' thread); false when it is on the way already or too many are
    bool requestChunk(int cx, int cy) {
        const long long key = (long long)cx * 65536 + cy;
        if (chunkAsked.count(key) || (caller.joinable() && chunkAsked.size() >= 4)) return false;
        chunkAsked.insert(key);
        callAsync("GET",
                  "/api/grid?x=" + std::to_string(cx * CH) + "&y=" + std::to_string(cy * CH) + "&w=" + std::to_string(CH) + "&h=" + std::to_string(CH), "",
                  [this, cx, cy, key](int code, std::string& b, Json& nj) {
                      chunkAsked.erase(key);
                      if (code == 200) timed("chunkIn", [&] { chunkCame(cx, cy, b, nj); });
                  });
        return true;
    }
    void chunkCame(int cx, int cy, std::string& b, Json& nj) {
        const std::string k = std::to_string(cx) + "," + std::to_string(cy);
        Chunk& c = chunks[k];
        c.at = nowMs();
        if (c.painted && c.body == b) return;
        if (!nj.is_object()) nj = Json::object();
        // LR-185: only the things changed (a felled tree, a dropped pot, a crop's growth shows in "things" too): the
        // painted ground and its neighbours stay as they are; a repaint of nine chunks every few seconds was a stall
        auto groundSig = [](const Json& j) {
            std::string sig;
            for (const char* k : {"w", "h", "x0", "y0", "ground", "var", "level", "crop", "hm", "edges", "rooms", "roofs"})
                if (const auto it = j.find(k); it != j.end()) sig += it->dump(), sig += '|';
            return sig;
        };
        if (c.painted && c.j.is_object() && groundSig(nj) == groundSig(c.j)) {
            if (prof.on) ++prof.n["things"];
            c.body = b;
            c.j = std::move(nj);
            c.scattered = false;   // the scatter keeps clear of the things (its own chunk only; the grass comes out the same)
            ++chunkVersion;
            return;
        }
        if (prof.on && c.painted) ++prof.n["changed"];
        // LR-185: a crop grown, a floor laid, a wall raised: the chunk itself is painted again; the
        // neighbours (their edges look over the border) only when the land itself or the heights changed
        const bool landChanged = !c.painted || !c.j.is_object() || str(nj, "ground") != str(c.j, "ground") || nj.value("hm", Json()) != c.j.value("hm", Json());
        c.body = b;
        c.j = std::move(nj);
        repaint(c);
        ++chunkVersion;
        // LR-179: the ground edges and the scatter look over the border: the neighbours follow
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx)
                if (const auto nb = chunks.find(std::to_string(cx + dx) + "," + std::to_string(cy + dy)); nb != chunks.end() && (landChanged || (dx == 0 && dy == 0)))
                    repaint(nb->second), nb->second.scattered = false;
        // LR-178: the corner heights (decimetres) for the 3D view
        const Json& hm = c.j.contains("hm") ? c.j["hm"] : Json();
        const int w = int(num(c.j, "w")), h = int(num(c.j, "h"));
        if (hm.is_array() && w > 0 && h > 0 && hm.size() == std::size_t(w + 1) * std::size_t(h + 1)) {
            HeightPatch& hp = heights[(long long)cx * 65536 + cy];
            ++hp.ver;
            hp.x0 = int(num(c.j, "x0")), hp.y0 = int(num(c.j, "y0")), hp.w = w, hp.h = h;
            hp.v.resize(hm.size());
            for (std::size_t i = 0; i < hm.size(); ++i) hp.v[i] = hm[i].is_number() ? hm[i].get<float>() / 10.0f : 0.0f;
        }
    }
    std::vector<std::pair<int, int>> visibleChunks() const {
        double x0, y0, x1, y1;
        viewBox(0, x0, y0, x1, y1);   // LR-178: the 3D view turns and lifts the box
        const double size = num(ST, "size", 12000);
        std::vector<std::pair<int, int>> out;
        for (int cy = int(std::floor(y0 / CH)); cy <= int(std::floor(y1 / CH)); ++cy)
            for (int cx = int(std::floor(x0 / CH)); cx <= int(std::floor(x1 / CH)); ++cx)
                if (cx >= 0 && cy >= 0 && cx * CH < size && cy * CH < size) out.push_back({cx, cy});
        return out;
    }
    void forgetFarChunks() {
        if (chunks.size() < 110) return;
        std::vector<std::pair<double, std::string>> far;
        for (const auto& [k, c] : chunks) {
            const double cx = num(c.j, "x0") + CH / 2.0, cy = num(c.j, "y0") + CH / 2.0;
            far.push_back({std::hypot(cx - camX, cy - camY), k});
        }
        std::sort(far.begin(), far.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (std::size_t i = 0; i < far.size() && chunks.size() > 80; ++i) {
            if (chunks[far[i].second].tex) SDL_DestroyTexture(chunks[far[i].second].tex);
            {
                const Json& fj = chunks[far[i].second].j;
                heights.erase((long long)(int(num(fj, "x0")) / CH) * 65536 + int(num(fj, "y0")) / CH);
            }
            chunks.erase(far[i].second);
            ++chunkVersion;
        }
    }

    // LR-160: what the other players did to the shared things (pause, speed, a new game, a load), and who came in
    void netEvents(const Json& s) {
        const Json net = s.value("net", Json::object());
        const long long you = net.value("you", 0LL);
        for (const auto& e : net.value("events", Json::array())) {
            const long long seq = e.value("seq", 0LL);
            if (seq <= eventSeq) continue;
            const bool first = eventSeq < 0;
            if (!first && e.value("by", 0LL) != you) {
                const std::string what = e.value("what", std::string());
                std::string speed = std::to_string(e.value("tps", normalTps()) / std::max(1e-6, normalTps()));   // LR-209: as a multiple
                speed = speed.substr(0, speed.find('.') + 2);
                toast(L("ui2d.net.ev." + what, {{"who", e.value("name", std::string())}, {"n", speed}}));
            }
        }
        for (const auto& e : net.value("events", Json::array())) eventSeq = std::max(eventSeq, e.value("seq", 0LL));
        if (eventSeq < 0) eventSeq = 0;
    }

    // --- polling -----------------------------------------------------------------------------
    std::set<std::string> shownOutcomes;   // LR-125
    bool outcomesPrimed = false;
    bool pollAsked = false, barAsked = false;   // LR-196
    std::string pollQuery() const {
        const int r = int(std::ceil(std::hypot(mapW(), mapH()) / tilePx())) + 30;
        std::string q = "/api/state?vx=" + std::to_string(int(std::lround(camX))) + "&vy=" + std::to_string(int(std::lround(camY))) +
                        "&vr=" + std::to_string(r);
        if (selId >= 0) q += "&sel=" + std::to_string(selId);
        q += "&fs=" + std::to_string(fightSeen);   // LR-152: the fights after the last one seen
        return q;
    }
    int pollSeq = 0;
    void poll() {
        lastPoll = nowMs();
        ++pollSeq;   // an answer still on the way is older than this one
        polled(get(pollQuery()));
    }
    // LR-196: the poll of every quarter second from the calls' thread
    void pollAsync() {
        if (pollAsked) return;
        pollAsked = true;
        lastPollAsk = nowMs();
        callAsync("GET", pollQuery(), "", [this, seq = pollSeq](int code, std::string&, Json& s) {
            pollAsked = false;
            if (code != 200 || seq != pollSeq) return;
            lastPoll = nowMs();
            timed("polled", [&] { polled(s); });
        });
    }
    void polled(const Json& s) {
        if (!s.is_object()) return;
        // LR-160: another player made a new world or loaded one: this window starts over on it
        if (const long long gen = s.contains("world_gen") && s["world_gen"].is_number() ? s["world_gen"].get<long long>() : -1;
            gen >= 0 && gen != worldGen) {
            const bool first = worldGen < 0;
            worldGen = gen;
            if (!first) {
                worldChanged(Json::object());
                if (me < 0 && screens && !screens->isOpen("pick")) screens->open("pick");
                return;
            }
        }
        netEvents(s);
        clock = s;
        paused = flag(s, "paused");
        tps = num(s, "tps", normalTps());
        const long long m = s.contains("me") && s["me"].is_number() && s["me"].get<long long>() > 0 ? s["me"].get<long long>() : -1;
        // LR-195: a new led person leaves the camera as the player set it
        if (m >= 0 && m != me)
            follow = lr::client2d::cameraFollowAfter(follow, me < 0 ? lr::client2d::CamEvent::FirstLed : lr::client2d::CamEvent::NewLed, true);
        // LR-188: the led one died and the house went to the heir: whose hearth burns on
        if (me >= 0 && m >= 0 && m != me && screens && !screens->isOpen("death")) {
            const Json dj = get("/api/dynasty/death?dead=" + std::to_string(me));
            if (dj.is_object() && dj.value("chosen", Json()).is_null()) screens->open("death", Json(me));
        }
        me = m;
        people.clear();
        byId.clear();
        for (const auto& p : s.value("people", Json::array())) {
            byId[ident(p, "id")] = people.size();
            people.push_back(p);
        }
        for (auto it = vis.begin(); it != vis.end();)
            if (!byId.count(it->first)) it = vis.erase(it);
            else ++it;
        selCard = s.contains("sel") ? s["sel"] : Json();
        meCard = s.contains("me_card") ? s["me_card"] : Json();
        // LR-125: how the acts of the led person came out, each told once
        for (const auto& o : s.value("outcomes", Json::array())) {
            const std::string k = str(o, "key");
            if (k.empty() || shownOutcomes.count(k)) continue;
            shownOutcomes.insert(k);
            if (outcomesPrimed) toast(str(o, "text"));
        }
        outcomesPrimed = true;
        // LR-152: new fights near the view play as the combat state; the led person's holds the world
        for (const auto& f : s.value("fights", Json::array())) {
            auto nameOf = [&](long long id) {
                const Json* p = person(id);
                return p ? str(*p, "name") : std::string();
            };
            const double hold = fights.add(f, nowMs(), me, nameOf(ident(f, "a")), nameOf(ident(f, "b")));
            if (hold > 0) cmdAsync({{"op", "hold"}, {"ms", hold}});
            fightSeen = std::max(fightSeen, ident(f, "id"));
        }
        if (fightSeen < 0 && s.contains("fight_last") && s["fight_last"].is_number()) fightSeen = s["fight_last"].get<long long>();
        if (screens) screens->polled();
        // LR-157: an NPC asks the player's person (to talk, or an act of theirs): the talk window
        // opens with them, to say yes or no; the world waits meanwhile (the app pauses it)
        if (screens && s.contains("invite") && s["invite"].is_object()) {
            const Json& inv = s["invite"];
            const long long who = jid(inv, "who");
            const long long key = who * 1000003LL + (long long)jnum(inv, "since", 0) + 1;
            if (who >= 0 && key != lastInvite) {
                lastInvite = key;
                screens->open("talk", Json(who));
                if (Win* t = screens->top(); t && t->id == "talk") t->data["invite"] = true;
                else cmd({{"op", "cmd"}, {"type", "answer_social"}, {"args", {{"id", me}, {"accept", false}}}});   // no window: a no
            }
        }
        // LR-274: what an NPC asks of the player's person: the talk window opens with them to answer it
        if (screens && s.contains("player_ask") && s["player_ask"].is_object()) {
            const Json& to = s["player_ask"];
            const long long who = jid(to, "who");
            const long long key = who * 1000003LL + (long long)jnum(to, "tick", 0) + 3;
            if (who >= 0 && key != lastOffer) {
                lastOffer = key;
                screens->open("talk", Json(who));
                if (!screens->top() || screens->top()->id != "talk")
                    cmd({{"op", "cmd"}, {"type", "answer_ask"}, {"args", {{"id", me}, {"accept", false}, {"from", who}}}});   // no window: a no
            }
        }
        if (selId >= 0 && !byId.count(selId)) selId = -1;
        if (me != barFor) {
            barFor = me;
            checkBar();
        }
        if (me >= 0 && !selectedMe && selId < 0) {
            selectedMe = true;
            selId = me;
        }
        const double t = nowMs();
        for (const auto& e : s.value("speech", Json::array())) {
            const bool bark = flag(e, "bark");
            bubbles[ident(e, "who")] = {str(e, "line"), t + (bark ? 3500 : 5000), bark};
            if (!bark) {
                lines.push_back({str(e, "full"), t});
                if (lines.size() > 7) lines.pop_front();
            }
        }
    }
    void select(long long id) override {
        selId = id;
        selCard = Json();
        poll();
    }
    Json barBody() const {
        Json list = Json::array();
        for (const Slot& s : slots) list.push_back({{"kind", s.kind}, {"id", s.id}, {"target", s.target}});
        return {{"slots", list}, {"target", selId >= 0 && selId != me ? selId : 0}};
    }
    void checkBar() {
        lastBar = nowMs();
        if (me < 0) return;
        const Json c = post("/api/bar", barBody());
        if (c.is_array()) checked = c;
    }
    void checkBarAsync() {   // LR-196
        lastBar = nowMs();
        if (me < 0 || barAsked) return;
        barAsked = true;
        callAsync("POST", "/api/bar", barBody().dump(), [this](int code, std::string&, Json& c) {
            barAsked = false;
            if (code == 200 && c.is_array()) checked = c;
        });
    }

    // --- smoothing: pawns slide over the cells toward where the sim puts them --------------
    void stepVis(double dt) {
        for (const Json& p : people) {
            const long long id = ident(p, "id");
            const double px = num(p, "x"), py = num(p, "y");
            auto [it, fresh] = vis.try_emplace(id);
            Vis& v = it->second;
            if (fresh) {
                v.x = px;
                v.y = py;
            }
            // AL-108: standing still, one looks where the sim turned one (at the act's target)
            const bool faced = p.contains("fx");
            const double fx = num(p, "fx"), fy = num(p, "fy");
            auto lookSim = [&] {
                if (faced && (fx || fy)) v.face = std::abs(fx) > std::abs(fy) ? (fx > 0 ? 'E' : 'W') : (fy > 0 ? 'S' : 'N'), v.hx = fx, v.hy = fy;
            };
            if (v.driven) {
                if (!v.moving) lookSim();
                continue;
            }
            const double dx = px - v.x, dy = py - v.y, d = std::hypot(dx, dy);
            if (d > 80) {
                v.x = px, v.y = py, v.moving = false;
                continue;
            }
            if (d < 0.02) {
                v.moving = false;
                lookSim();
                continue;
            }
            const double speed = std::max(3.5, d * 1.6), s = std::min(d, speed * dt);
            const int before = int(std::floor(v.x)) + int(std::floor(v.y));
            v.x += dx / d * s;
            v.y += dy / d * s;
            v.walked += s;
            v.moving = true;
            if (int(std::floor(v.x)) + int(std::floor(v.y)) != before) v.bob ^= 1;
            v.face = sideOf(dx, dy);   // LR-178: the side shown is the screen's
            v.hx = dx, v.hy = dy;
        }
        // LR-152: the fighters of a fight being played stand where the fight puts them
        const double now = nowMs();
        fights.tick(now, dt);
        for (auto& [id, v] : vis) {
            FightPose fp;
            if (!fights.pose(id, now, fp)) continue;
            v.x = fp.x, v.y = fp.y, v.face = fp.face, v.moving = false;
        }
    }

    // --- the map as the walk sees it (play.js) ---------------------------------------------
    const Chunk* chunkAt(double x, double y) const {
        const auto it = chunks.find(std::to_string(int(std::floor(x / CH))) + "," + std::to_string(int(std::floor(y / CH))));
        return it == chunks.end() ? nullptr : &it->second;
    }
    std::string groundAt(double x, double y) const {
        const Chunk* c = chunkAt(x, y);
        if (!c) return "";
        const Json& j = c->j;
        const int w = int(num(j, "w"));
        const long i = long(std::floor(y) - num(j, "y0")) * w + long(std::floor(x) - num(j, "x0"));
        const std::string g = str(j, "ground");
        if (i < 0 || i >= long(g.size())) return "";
        const int gi = g[std::size_t(i)] - 97;
        const Json names = ST.value("ground", Json::array());
        return gi >= 0 && gi < int(names.size()) ? names[std::size_t(gi)].get<std::string>() : "";
    }
    static long long wallKey(char axis, int x, int y) { return (long long)(axis == 'h') << 62 | (long long)(x & 0xfffffff) << 30 | (y & 0x3fffffff); }
    void rebuildWalls() {
        if (wallsVersion == chunkVersion) return;
        wallsVersion = chunkVersion;
        walls.clear();
        for (const auto& [k, c] : chunks)
            for (const auto& e : arr(c.j, "edges")) {
                if (num(e, "z") != 0 || str(e, "kind") == "door" || !flag(e, "built")) continue;
                const int ex = int(num(e, "x")), ey = int(num(e, "y")), len = int(num(e, "len"));
                const bool hz = str(e, "axis") == "h";
                for (int i = 0; i < len; ++i) walls.insert(hz ? wallKey('h', ex + i, ey) : wallKey('v', ex, ey + i));
            }
    }
    bool passCell(double x, double y) const {
        const std::string g = groundAt(x, y);
        return !g.empty() && g != "water";
    }
    bool stepOk(int ax, int ay, int bx, int by) const {
        if (!passCell(bx + 0.5, by + 0.5)) return false;
        if (bx != ax) return !walls.count(wallKey('v', std::max(ax, bx), ay));
        if (by != ay) return !walls.count(wallKey('h', ax, std::max(ay, by)));
        return true;
    }
    bool moveOk(double ax, double ay, double bx, double by) const {
        const int cx0 = int(std::floor(ax)), cy0 = int(std::floor(ay)), cx1 = int(std::floor(bx)), cy1 = int(std::floor(by));
        if (cx0 == cx1 && cy0 == cy1) return true;
        if (cx0 != cx1 && cy0 != cy1)
            return (stepOk(cx0, cy0, cx1, cy0) && stepOk(cx1, cy0, cx1, cy1)) || (stepOk(cx0, cy0, cx0, cy1) && stepOk(cx0, cy1, cx1, cy1));
        return stepOk(cx0, cy0, cx1, cy1);
    }
    bool sight(double ax, double ay, double bx, double by) const {
        const double d = std::hypot(bx - ax, by - ay);
        const int n = int(std::ceil(d * 3));
        double px = ax, py = ay;
        for (int i = 1; i <= n; ++i) {
            const double x = ax + (bx - ax) * i / n, y = ay + (by - ay) * i / n;
            if (!moveOk(px, py, x, y)) return false;
            px = x, py = y;
        }
        return true;
    }
    bool findPath(double fsx, double fsy, double ftx, double fty, std::vector<std::pair<double, double>>& out) const {
        const int sx = int(std::floor(fsx)), sy = int(std::floor(fsy)), tx = int(std::floor(ftx)), ty = int(std::floor(fty));
        if (!passCell(tx + 0.5, ty + 0.5)) return false;
        auto key = [](int x, int y) { return (long long)x * 100003 + y; };
        using Node = std::tuple<int, int, int, int>;   // f, g, x, y
        std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;
        std::unordered_map<long long, std::pair<int, int>> came;
        std::unordered_map<long long, int> cost;
        open.push({std::abs(tx - sx) + std::abs(ty - sy), 0, sx, sy});
        cost[key(sx, sy)] = 0;
        int n = 0;
        while (!open.empty() && n++ < 40000) {
            const auto [f, g, x, y] = open.top();
            open.pop();
            (void)f;
            if (x == tx && y == ty) {
                std::vector<std::pair<double, double>> pts;
                int cx = x, cy = y;
                while (came.count(key(cx, cy))) {
                    pts.push_back({cx + 0.5, cy + 0.5});
                    const auto pr = came.at(key(cx, cy));
                    cx = pr.first, cy = pr.second;
                }
                std::reverse(pts.begin(), pts.end());
                // drop the cells a straight walk passes anyway
                out.clear();
                double ax = sx + 0.5, ay = sy + 0.5;
                std::size_t i = 0;
                while (i < pts.size()) {
                    std::size_t j = pts.size() - 1;
                    while (j > i && !sight(ax, ay, pts[j].first, pts[j].second)) --j;
                    out.push_back(pts[j]);
                    ax = pts[j].first, ay = pts[j].second;
                    i = j + 1;
                }
                return true;
            }
            const auto ci = cost.find(key(x, y));
            if (ci != cost.end() && g > ci->second) continue;
            const int d4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            for (auto& d : d4) {
                const int nx = x + d[0], ny = y + d[1];
                if (!stepOk(x, y, nx, ny)) continue;
                const int ng = g + 1;
                const auto nk = key(nx, ny);
                const auto old = cost.find(nk);
                if (old != cost.end() && ng >= old->second) continue;
                cost[nk] = ng;
                came[nk] = {x, y};
                open.push({ng + std::abs(tx - nx) + std::abs(ty - ny), ng, nx, ny});
            }
        }
        return false;
    }

    // --- walking the player's person (play.js) ------------------------------------------------
    // LR-178: the side a figure going (dx, dy) in the world shows: as the screen sees the step
    char sideOf(double dx, double dy) const {
        double fx = dx, fy = dy;
        if (use3d()) fx = dx * v3.c - dy * v3.s, fy = dx * v3.s + dy * v3.c;
        return std::abs(fx) > std::abs(fy) ? (fx > 0 ? 'E' : 'W') : (fy > 0 ? 'S' : 'N');
    }
    void walkMe(double dt) {
        if (me < 0) return;
        const auto it = vis.find(me);
        if (it == vis.end()) return;
        Vis& v = it->second;
        if (fights.mineActive(nowMs())) return;   // LR-152: the fight plays itself
        rebuildWalls();
        const bool* k = SDL_GetKeyboardState(nullptr);
        const bool typing = ui.typing();
        double dx = 0, dy = 0;
        if (!typing) {
            dx = (k[SDL_SCANCODE_D] ? 1 : 0) - (k[SDL_SCANCODE_A] ? 1 : 0);
            dy = (k[SDL_SCANCODE_S] ? 1 : 0) - (k[SDL_SCANCODE_W] ? 1 : 0);
            if ((dx || dy) && use3d()) v3.screenDirToWorld(dx, dy, dx, dy);   // LR-178: the keys go along the screen
        }
        const double t = nowMs();
        // LR-152: a spent body cannot run (stamina back above the data's share first)
        const Json* mp = person(me);
        const bool winded = mp && flag(*mp, "wnd");
        const bool run = (k[SDL_SCANCODE_LSHIFT] || k[SDL_SCANCODE_RSHIFT]) && !winded;
        if (dx || dy) path.clear();
        if (!dx && !dy && !path.empty()) {
            const auto [px, py] = path.front();
            const double d = std::hypot(px - v.x, py - v.y);
            if (d < 0.15) path.erase(path.begin());
            else dx = (px - v.x) / d, dy = (py - v.y) / d;
        }
        if (dx || dy) {
            // LR-159: on a horse or at the reins the step is the sim's (spd)
            // LR-195: one tempo with the world: the walk scales with the speed of time
            const double spd = person(me) ? std::max(0.05, num(*person(me), "spd", 1.0)) : 1.0;
            const double len = std::hypot(dx, dy), sp = lr::client2d::heroWalkMps(run, spd, paused ? 0.0 : tps, normalTps()) * dt;
            double s = sp;
            if (!path.empty()) s = std::min(sp, std::hypot(path.front().first - v.x, path.front().second - v.y));
            const double nx = v.x + dx / len * s, ny = v.y + dy / len * s;
            const int before = int(std::floor(v.x)) + int(std::floor(v.y));
            const double wx = v.x, wy = v.y;
            if (moveOk(v.x, v.y, nx, ny)) v.x = nx, v.y = ny;
            else if (moveOk(v.x, v.y, nx, v.y)) v.x = nx;
            else if (moveOk(v.x, v.y, v.x, ny)) v.y = ny;
            else path.clear();
            v.walked += std::hypot(v.x - wx, v.y - wy);
            if (int(std::floor(v.x)) + int(std::floor(v.y)) != before) v.bob ^= 1;
            v.face = sideOf(dx, dy);   // LR-178: the side shown is the screen's
            v.hx = dx, v.hy = dy;
            v.moving = true;
            v.driven = true;
            lastMove = t;
            follow = lr::client2d::cameraFollowAfter(follow, lr::client2d::CamEvent::HeroWalk, true);   // LR-195: the walk keeps the mode
        } else if (v.driven) v.moving = false;
        if (v.driven && t - lastSteer > 120 && (!haveSteer || std::hypot(steerX - v.x, steerY - v.y) > 0.05)) {
            // LR-152, LR-195: the seconds of the walk for the stamina, at the world's pace
            const double sdt = std::clamp((t - lastSteer) / 1000.0 * lr::client2d::paceScale(paused ? 0.0 : tps, normalTps()), 0.0, 1.0);
            lastSteer = t;
            haveSteer = true;
            steerX = v.x, steerY = v.y;
            // LR-236: from the calls' thread: on the frame's one the walk waited for the sim's substep every 120 ms
            cmdAsync({{"op", "cmd"}, {"type", "steer"}, {"args", {{"id", me}, {"x", v.x}, {"y", v.y}, {"run", run}, {"dt", sdt}}}});
        }
        if (v.driven && t - lastMove > 700 && t - lastSteer > 300) v.driven = false;
    }

    // --- picking ---------------------------------------------------------------------------------
    const Json* pickPerson(double wx, double wy) const {
        const Json* best = nullptr;
        double bd = 1.1;
        for (const Json& p : people) {
            const auto it = vis.find(ident(p, "id"));
            if (it == vis.end()) continue;
            const double d = std::hypot(it->second.x - wx, (it->second.y - 0.5) - wy);
            if (d < bd || (d == bd && str(p, "sp").empty())) bd = d, best = &p;
        }
        return best;
    }
    const Json* thingAt(double wx, double wy) const {
        const Json* best = nullptr;
        double bd = 0.9;
        for (const auto& [k, c] : chunks)
            for (const auto& t : arr(c.j, "things")) {
                if (!t.is_array() || t.size() < 4 || hidden.count(t[1].get<std::string>())) continue;
                const double d = std::hypot(t[2].get<double>() - wx, t[3].get<double>() - wy);
                if (d < bd) bd = d, best = &t;
            }
        return best;
    }
    // LR-205: whose a thing is: its family (things [5]); 0 nobody's
    long long thingOwner(long long id) const {
        for (const auto& [k, c] : chunks)
            for (const auto& t : arr(c.j, "things"))
                if (t.is_array() && t.size() >= 6 && t[0].is_number() && t[0].get<long long>() == id) return t[5].is_number() ? t[5].get<long long>() : 0;
        return 0;
    }
    // "yours" / "<family>'s" for a thing's owner ("" nobody's): shown, not forbidden
    std::string ownerNote(long long fam) const {
        if (fam <= 0) return "";
        const Json* mp = person(me);
        if (mp && ident(*mp, "famId") == fam) return L("ui2d.own.mine");
        const Json fams = ST.value("families", Json::object());
        const std::string k = std::to_string(fam);
        return L("ui2d.own.theirs", {{"fam", fams.contains(k) && fams[k].is_string() ? fams[k].get<std::string>() : L("ui2d.own.someone")}});
    }
    std::vector<long long> openBuildings() const {
        std::vector<long long> open;
        auto mark = [&](double x, double y) {
            for (const auto& [k, c] : chunks)
                for (const auto& r : arr(c.j, "rooms"))
                    if (x >= num(r, "x0") && x < num(r, "x1") && y >= num(r, "y0") && y < num(r, "y1"))
                        open.push_back(ident(r, "building"));
        };
        if (selId >= 0 && vis.count(selId)) mark(vis.at(selId).x, vis.at(selId).y);
        if (haveHover) mark(hoverX, hoverY);
        if (focus.shown.valid()) open.push_back(focus.shown.building);   // LR-303: the house one is inside
        return open;
    }

    // ======================================================================
    // the map
    void drawMap() {
        const double sc = scale(), tp = tilePx();
        lightProps();   // LR-185: the upright pictures lit for the camera's turn
        fill(0, 0, float(W), float(H), glyphs ? hexc("#100c08") : hexc("#1a2a12"));
        const auto vc = visibleChunks();
        int asked = 0, repaints = 0;
        const double t = nowMs();
        // LR-196: the ring of chunks round the view comes and is made ready ahead (asked, painted, its meshes and
        // scatter built), one piece of work a frame (mayBuild), so a walk finds them ready at the edge
        warmUsed = false;
        warmVc = vc;
        warmKeys.clear();
        for (const auto& [cx, cy] : vc) warmKeys.insert((long long)cx * 65536 + cy);
        if (vc.size() <= 48 && !SDL_getenv("LR_2D_NO_WARM")) {
            int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
            for (const auto& [cx, cy] : vc) x0 = std::min(x0, cx), y0 = std::min(y0, cy), x1 = std::max(x1, cx), y1 = std::max(y1, cy);
            const double size = num(ST, "size", 12000);
            std::vector<std::pair<double, std::pair<int, int>>> ring;
            for (int cy = y0 - 1; cy <= y1 + 1; ++cy)
                for (int cx = x0 - 1; cx <= x1 + 1; ++cx)
                    if (cx >= 0 && cy >= 0 && cx * CH < size && cy * CH < size && !warmKeys.count((long long)cx * 65536 + cy))
                        ring.push_back({std::hypot((cx + 0.5) * CH - camX, (cy + 0.5) * CH - camY), {cx, cy}});
            std::sort(ring.begin(), ring.end());
            for (const auto& r : ring) warmVc.push_back(r.second);
        }
        for (const auto& [cx, cy] : warmVc) {
            const bool seen = warmKeys.count((long long)cx * 65536 + cy) > 0;
            const std::string k = std::to_string(cx) + "," + std::to_string(cy);
            auto it = chunks.find(k);
            if (it == chunks.end()) {
                if (asked < 3 && requestChunk(cx, cy)) ++asked;
                continue;
            }
            Chunk& c = it->second;
            if (seen && t - c.at > 8000 && asked < 3 && requestChunk(cx, cy)) ++asked;   // things change: felled trees, new pieces
            // LR-185: a chunk with a picture already waits its turn: one repaint a frame, the old picture meanwhile
            if ((!c.painted || c.glyph != glyphs || c.as3d != use3d()) && (paintBusy(c) || (seen ? !c.tex || repaints++ < 1 : mayBuild(cx, cy))))
                timed(seen ? "paint" : "warmPaint", [&] { paintChunk(c); });
            if (!seen || !c.tex) continue;
            if (use3d()) continue;   // LR-178: laid over the relief below (drawGround3d)
            float sx, sy;
            toScreen(num(c.j, "x0"), num(c.j, "y0"), sx, sy);
            const SDL_FRect d{sx, sy, float(num(c.j, "w") * tp), float(num(c.j, "h") * tp)};
            const SDL_FRect s{0, 0, float(num(c.j, "w") * T), float(num(c.j, "h") * T)};
            SDL_RenderTexture(ren, c.tex, &s, &d);
        }
        forgetFarChunks();
        const bool in3d = use3d();
        if (in3d) guard("ground3d", [&] { drawGround3d(gpuDepth() ? warmVc : vc); });
        // drawables sorted by their foot: things, pawns (LR-178: in 3D by depth)
        double wx0, wy0, wx1, wy1;
        viewBox(2, wx0, wy0, wx1, wy1);
        struct Item {
            double y;
            const Json* thing;
            const Json* person;
            int kind = 0;                        // LR-179: 1 a scattered thing, 2 a wall piece, 3 a roof, 4 grass, 5 a wood's animal, 6 a 3D house (LR-242)
            const Chunk::Decor* decor = nullptr;
            std::size_t idx = 0;
            double wx = 0, wy = 0;
        };
        std::vector<Item> items;
        double tItems = prof.on ? preciseMs() : 0;   // LR-185: the profile of the list's making
        auto lap = [&](const char* k) { if (prof.on) { const double n = preciseMs(); prof.ms[k] += n - tItems; tItems = n; } };
        critterNow.clear();
        const Json thin = MAP.value("thin", Json::object());
        for (const auto& [cx, cy] : vc) {
            const auto it = chunks.find(std::to_string(cx) + "," + std::to_string(cy));
            if (it == chunks.end()) continue;
            const Json& j = it->second.j;
            const double x0 = num(j, "x0"), y0 = num(j, "y0"), w = num(j, "w"), h = num(j, "h");
            for (const auto& th : arr(j, "things")) {
                if (!th.is_array() || th.size() < 5) continue;
                const std::string type = th[1].get<std::string>();
                const double x = th[2].get<double>(), y = th[3].get<double>();
                if (th[4].get<double>() > 0 || hidden.count(type)) continue;
                if (x < x0 || x >= x0 + w || y < y0 || y >= y0 + h) continue;
                if (x < wx0 || x > wx1 || y < wy0 || y > wy1) continue;
                if (thin.contains(type) && thin[type].get<int>() > 1 && th[0].get<long long>() % thin[type].get<int>()) continue;
                if (in3d && natureThing(th) && it->second.natShown.count(th[0].get<long long>())) continue;   // LR-200: its picture is drawn
                items.push_back({in3d ? v3.depth(x, y, groundH(x, y)) : y, &th, nullptr});
            }
            if (in3d) {   // LR-179: the scatter
                Chunk& ch = it->second;
                if (!ch.scattered) timed("scatter", [&] { scatterChunk(ch); });
                for (const Chunk::Decor& d : ch.decor) {
                    if (d.x < wx0 || d.x > wx1 || d.y < wy0 || d.y > wy1) continue;
                    if (underSnowHidden(*d.sprite)) continue;   // LR-220
                    Item q{v3.depth(d.x, d.y, groundH(d.x, d.y)), nullptr, nullptr};
                    q.kind = 1, q.decor = &d, q.wx = d.x, q.wy = d.y;
                    items.push_back(q);
                }
                for (const Chunk::Critter& cr : ch.critters) {   // LR-185: the woods' animals
                    if (cr.hx < wx0 - cr.range || cr.hx > wx1 + cr.range || cr.hy < wy0 - cr.range || cr.hy > wy1 + cr.range) continue;
                    const CritterNow n = critterAt(cr, nowMs() / 1000.0);
                    Item q{v3.depth(n.x, n.y, groundH(n.x, n.y)) + 0.6, nullptr, nullptr};   // over the tufts at its feet, or the thick grass hides a hare
                    q.kind = 5, q.idx = critterNow.size(), q.wx = n.x, q.wy = n.y;
                    critterNow.push_back(n);
                    items.push_back(q);
                }
            }
        }
        lap("m.things");
        grassBands.clear();
        if (in3d && grassCfg.on && artTex && v3.tp >= grassCfg.minPx && !seasonSnow) {   // LR-184 (LR-220: not under snow): the grass in bands by depth, so a walker stands in it
            std::unordered_map<long long, std::size_t> bandOf;
            for (const auto& [cx, cy] : gpuGrass(in3d) ? std::vector<std::pair<int, int>>{} : vc) {   // LR-194: on the GPU no bands
                const auto it = chunks.find(std::to_string(cx) + "," + std::to_string(cy));
                if (it == chunks.end()) continue;
                const bool thin = v3.tp < grassCfg.thinPx;
                std::size_t ti = 0;
                for (const Chunk::Tuft& t : it->second.grass) {
                    if (thin && (ti++ & 1)) continue;
                    if (t.x < wx0 || t.x > wx1 || t.y < wy0 || t.y > wy1) continue;
                    const double gh = groundH(t.x, t.y), d = v3.depth(t.x, t.y, gh);
                    const long long key = (long long)std::floor(d * 2);
                    auto [b, fresh] = bandOf.try_emplace(key, grassBands.size());
                    if (fresh) {
                        grassBands.emplace_back();
                        Item q{double(key) / 2 + 0.25, nullptr, nullptr};
                        q.kind = 4, q.idx = b->second;
                        items.push_back(q);
                    }
                    GrassBand& gb = grassBands[b->second];
                    GrassBand::At a{&t, 0, 0, gh};
                    v3.project(t.x, t.y, gh, a.sx, a.sy);
                    gb.x0 = std::min(gb.x0, a.sx - 8), gb.x1 = std::max(gb.x1, a.sx + 8), gb.y0 = std::min(gb.y0, a.sy - 12), gb.y1 = std::max(gb.y1, a.sy);
                    gb.at.push_back(a);
                }
            }
            {   // LR-185: the pointer parts the grass; the parting follows it softly and closes when it leaves
                const double now = nowMs() / 1000.0, dt = std::clamp(now - grassMt, 0.0, 0.25), a = 1.0 - std::exp(-dt / grassCfg.mouseEase);
                grassMt = now;
                bool on = haveHover && grassCfg.mouseR > 0;
                double hx = hoverX, hy = hoverY;
                static const char* fake = SDL_getenv("LR_2D_GRASS_MOUSE");   // shots: the pointer "dx,dy" metres from the camera
                if (fake && grassCfg.mouseR > 0) {
                    double dx = 0, dy = 0;
                    if (std::sscanf(fake, "%lf,%lf", &dx, &dy) == 2) hx = camX + dx, hy = camY + dy, on = true;
                }
                if (on) {
                    if (grassMk < 0.02) grassMx = hx, grassMy = hy;
                    grassMx += (hx - grassMx) * a, grassMy += (hy - grassMy) * a;
                }
                grassMk += ((on ? 1.0 : 0.0) - grassMk) * a;
            }
            grassFeet.clear();
            for (const Json& p : people)
                if (const auto pv = vis.find(ident(p, "id")); pv != vis.end())
                    grassFeet[(long long)std::floor(pv->second.x) * 100003LL + (long long)std::floor(pv->second.y)].push_back({float(pv->second.x), float(pv->second.y)});
            // LR-185: the cells near a foot as a bitmap over the view, so a tuft far from everyone asks nothing
            feetX0 = int(std::floor(wx0)) - 2, feetY0 = int(std::floor(wy0)) - 2;
            feetW = std::max(1, int(std::ceil(wx1)) + 2 - feetX0), feetH = std::max(1, int(std::ceil(wy1)) + 2 - feetY0);
            feetNear.assign(std::size_t(feetW) * std::size_t(feetH), 0);
            for (const auto& [key, list] : grassFeet)
                for (const auto& [px, py] : list) {
                    const int cx = int(std::floor(px)) - feetX0, cy = int(std::floor(py)) - feetY0;
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx)
                            if (cx + dx >= 0 && cy + dy >= 0 && cx + dx < feetW && cy + dy < feetH) feetNear[std::size_t(cy + dy) * std::size_t(feetW) + std::size_t(cx + dx)] = 1;
                }
        }
        lap("m.grassList");
        if (in3d) {   // LR-179: walls and roofs stand up
            buildSolids();
            pumpHouses3d();
            pumpUnder();   // LR-311
            for (std::size_t i = 0; i < wallBoxes.size(); ++i) {
                const WallBox& b = wallBoxes[i];
                if (b.house3d && house3dShown(b.building)) continue;   // LR-242
                const double mx = (b.x0 + b.x1) / 2, my = (b.y0 + b.y1) / 2;
                if (mx < wx0 || mx > wx1 || my < wy0 || my > wy1) continue;
                Item q{v3.depth(mx, my, b.base), nullptr, nullptr};
                q.kind = 2, q.idx = i, q.wx = mx, q.wy = my;
                items.push_back(q);
            }
            for (std::size_t i = 0; i < roofSolids.size(); ++i) {
                const RoofSolid& r = roofSolids[i];
                if (r.house3d && house3dShown(r.building)) continue;   // LR-242
                double dmax = -1e300;
                for (const auto& [cxw, cyw] : {std::pair<double, double>{r.x0, r.y0}, {r.x1, r.y0}, {r.x0, r.y1}, {r.x1, r.y1}}) dmax = std::max(dmax, v3.depth(cxw, cyw, r.base));
                Item q{dmax + 1e-3, nullptr, nullptr};
                q.kind = 3, q.idx = i, q.wx = (r.x0 + r.x1) / 2, q.wy = (r.y0 + r.y1) / 2;
                items.push_back(q);
            }
            // LR-242: the 3D houses: made on their thread when seen; with the depth buffer drawn before the
            // drawables (they test against it), without it each house is one drawable, its triangles far first
            for (std::size_t i = 0; i < housePlans.size(); ++i) {
                const HousePlan& hp = housePlans[i];
                if (hp.x1 < wx0 - 3 || hp.x0 > wx1 + 3 || hp.y1 < wy0 - 3 || hp.y0 > wy1 + 3) continue;
                requestHouse3d(hp);
                if (gpuDepth() || !house3dShown(hp.building)) continue;
                double dmax = -1e300;
                for (const auto& [cxw, cyw] : {std::pair<double, double>{hp.x0, hp.y0}, {hp.x1, hp.y0}, {hp.x0, hp.y1}, {hp.x1, hp.y1}}) dmax = std::max(dmax, v3.depth(cxw, cyw, hp.plan.base));
                Item q{dmax + 1e-3, nullptr, nullptr};
                q.kind = 6, q.idx = i, q.wx = (hp.x0 + hp.x1) / 2, q.wy = (hp.y0 + hp.y1) / 2;
                items.push_back(q);
            }
        }
        for (const Json& p : people) {
            const auto it = vis.find(ident(p, "id"));
            if (it == vis.end() || it->second.x < wx0 || it->second.x > wx1 || it->second.y < wy0 || it->second.y > wy1) continue;
            const Vis& pv = it->second;
            items.push_back({in3d ? v3.depth(pv.x, pv.y, groundH(pv.x, pv.y)) : pv.y, nullptr, &p});
        }
        lap("m.solids");
        std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.y < b.y; });
        lap("m.sort");
        if (in3d && buildTex && !buildSets.empty()) {   // LR-182: the rooms' floors in the set of the place
            std::unordered_set<long long> seen;
            for (const auto& [k, c] : chunks)
                for (const auto& r : arr(c.j, "rooms")) {
                    if (num(r, "z") != 0 || !seen.insert(ident(r, "id")).second) continue;
                    const int x0 = int(num(r, "x0")), y0 = int(num(r, "y0")), x1 = int(num(r, "x1")), y1 = int(num(r, "y1"));
                    if (x1 < wx0 || x0 > wx1 || y1 < wy0 || y0 > wy1) continue;
                    const auto bs = buildSets.find(setAt((x0 + x1) / 2.0, (y0 + y1) / 2.0));
                    if (bs == buildSets.end() || bs->second.floor.w <= 0) continue;
                    const SDL_FRect& f = bs->second.floor;
                    const float cw = float(buildPpm), nx = std::max(1.0f, std::floor(f.w / cw)), ny = std::max(1.0f, std::floor(f.h / cw));
                    for (int y = y0; y < y1; ++y)
                        for (int x = x0; x < x1; ++x) {
                            const float ix = float(((x % int(nx)) + int(nx)) % int(nx)), iy = float(((y % int(ny)) + int(ny)) % int(ny));
                            groundTile(Sprite{buildTex, SDL_FRect{f.x + ix * cw + 0.02f, f.y + iy * cw + 0.02f, cw - 0.04f, cw - 0.04f}}, x, y);
                        }
                }
            // LR-185: a stone border round the floors' outer edge (a plinth under the walls, a step at a porch)
            const Json S = V3J.value("solids", Json::object());
            const double outFull = S.value("curb_out_m", 0.26), outSide = std::min(outFull, S.value("curb_side_m", 0.15)), in = S.value("curb_in_m", 0.06), ch = S.value("curb_h_m", 0.12);
            if (outFull > 0) {
                std::unordered_set<long long> cells;
                auto key = [](int x, int y) { return (long long)x * 1000003LL + y; };
                seen.clear();
                std::vector<std::array<int, 4>> boxes;
                for (const auto& [k, c] : chunks)
                    for (const auto& r : arr(c.j, "rooms")) {
                        if (num(r, "z") != 0 || !seen.insert(ident(r, "id")).second) continue;
                        const int x0 = int(num(r, "x0")), y0 = int(num(r, "y0")), x1 = int(num(r, "x1")), y1 = int(num(r, "y1"));
                        if (x1 < wx0 - 2 || x0 > wx1 + 2 || y1 < wy0 - 2 || y0 > wy1 + 2) continue;
                        boxes.push_back({x0, y0, x1, y1});
                        for (int y = y0; y < y1; ++y)
                            for (int x = x0; x < x1; ++x) cells.insert(key(x, y));
                    }
                double tvx, tvy;
                v3.screenDirToWorld(0, 1, tvx, tvy);
                auto isIn = [&](int x, int y) { return cells.count(key(x, y)) > 0; };
                static const int sdx[4] = {0, 1, 0, -1}, sdy[4] = {-1, 0, 1, 0};
                for (const auto& b : boxes) {
                    const auto bs = buildSets.find(setAt((b[0] + b[2]) / 2.0, (b[1] + b[3]) / 2.0));
                    if (bs == buildSets.end()) continue;
                    const ui::Colour top = bs->second.curb;
                    auto dim = [&](float k) { return ui::Colour{top.r * k, top.g * k, top.b * k, top.a}; };
                    const ui::Colour side = dim(0.68f), edge = dim(0.55f);
                    for (int pass = 0; pass < 2; ++pass)   // the faces first, the tops over them
                        for (int y = b[1]; y < b[3]; ++y)
                            for (int x = b[0]; x < b[2]; ++x)
                                for (int d = 0; d < 4; ++d) {
                                    if (isIn(x + sdx[d], y + sdy[d])) continue;
                                    // the side from a to b, the outside to the right of nothing in particular: n is the outward normal
                                    const double nx = sdx[d], ny = sdy[d], ax0 = d == 1 ? x + 1 : x, ay0 = d == 2 ? y + 1 : y;
                                    // a side seen edge-on keeps a narrow ledge (hidden under its wall): a wide one reads as a pale strip up the wall
                                    const bool edgeOn = std::abs(nx * tvx + ny * tvy) < 0.3;
                                    const double out = edgeOn ? outSide : outFull, outP = edgeOn ? outFull : outSide;
                                    const bool hz = d == 0 || d == 2;
                                    // the corners: reach out where the border turns outward, stay where the next cell carries it on
                                    const int px = hz ? 1 : 0, py = hz ? 0 : 1;
                                    const bool prevOn = isIn(x - px, y - py) && !isIn(x - px + sdx[d], y - py + sdy[d]);
                                    const bool nextOn = isIn(x + px, y + py) && !isIn(x + px + sdx[d], y + py + sdy[d]);
                                    const double e0 = prevOn ? 0 : isIn(x - px + sdx[d], y - py + sdy[d]) ? in : -outP;
                                    const double e1 = nextOn ? 1 : isIn(x + px + sdx[d], y + py + sdy[d]) ? 1 - in : 1 + outP;
                                    const double sx0 = ax0 + px * e0, sy0 = ay0 + py * e0, sx1 = ax0 + px * e1, sy1 = ay0 + py * e1;
                                    const double g0 = groundH(sx0, sy0), g1 = groundH(sx1, sy1);
                                    // the picture's stretch for this piece: it runs on along the border by the world's metres
                                    const SDL_FRect& cp = bs->second.curbPic;
                                    const double along0 = hz ? sx0 : sy0, len = (hz ? sx1 - sx0 : sy1 - sy0);
                                    const double ppmC = cp.w / 2.0;
                                    double cu0 = (along0 - std::floor(along0 / 2.0) * 2.0) * ppmC, cu1 = cu0 + len * ppmC;
                                    if (cu1 > cp.w) cu0 = std::max(0.0, cu0 - (cu1 - cp.w)), cu1 = cp.w;
                                    const float topRows = cp.h * 10.0f / 16.0f;
                                    if (pass == 0) {
                                        if (nx * tvx + ny * tvy <= 0.02) continue;
                                        const double q[4][3] = {{sx0 + nx * out, sy0 + ny * out, g0 + ch}, {sx1 + nx * out, sy1 + ny * out, g1 + ch},
                                                                {sx1 + nx * out, sy1 + ny * out, g1 - 0.05}, {sx0 + nx * out, sy0 + ny * out, g0 - 0.05}};
                                        if (cp.w > 0) {
                                            const Sprite sp{buildTex, SDL_FRect{cp.x + float(cu0), cp.y + topRows, float(cu1 - cu0), cp.h - topRows}};
                                            quad3(q, ui::Colour(1, 1, 1, 1), &sp, 1.0f);
                                        } else quad3(q, side, nullptr, 1.0f);
                                    } else {
                                        const double q[4][3] = {{sx0 - nx * in, sy0 - ny * in, g0 + ch}, {sx1 - nx * in, sy1 - ny * in, g1 + ch},
                                                                {sx1 + nx * out, sy1 + ny * out, g1 + ch}, {sx0 + nx * out, sy0 + ny * out, g0 + ch}};
                                        if (cp.w > 0) {
                                            const Sprite sp{buildTex, SDL_FRect{cp.x + float(cu0), cp.y, float(cu1 - cu0), topRows}};
                                            quad3(q, ui::Colour(1, 1, 1, 1), &sp, 1.0f);
                                        } else {
                                            quad3(q, top, nullptr, 1.0f);
                                            const double jw = 0.03;
                                            const double jq[4][3] = {{sx0 - nx * in, sy0 - ny * in, g0 + ch}, {sx0 - nx * in + px * jw, sy0 - ny * in + py * jw, g0 + ch},
                                                                     {sx0 + nx * out + px * jw, sy0 + ny * out + py * jw, g0 + ch}, {sx0 + nx * out, sy0 + ny * out, g0 + ch}};
                                            if (prevOn && ((x * 3 + y * 5 + d) % 3 != 0)) quad3(jq, edge, nullptr, 1.0f);
                                        }
                                    }
                                }
                }
            }
        }
        lap("m.floors");
        // AL-110: the ground's weather, the shadows, what shines (before the drawables cover the ground)
        std::vector<const Json*> things;
        std::vector<const Json*> folk;
        for (const Item& it : items)
            if (it.kind == 0) (it.thing ? things : folk).push_back(it.thing ? it.thing : it.person);
        shadowDecor.clear();
        for (const Item& it : items)
            if (it.kind == 1 && it.decor->shadow) shadowDecor.push_back(it.decor);
        lap("m.lists");
        frameVc = &warmVc;
        guard("atmos", [&] { atmosBegin(things, folk, sc); });
        frameVc = nullptr;
        lap("m.atmosIn");
        // LR-178: in 3D the ground in front of a drawable that rises over it is drawn again in turn
        std::vector<double> itemDepth;
        std::vector<SDL_FRect> itemBox;
        if (in3d && !gpuDepth()) {
            const float s = float(sc);
            for (const Item& it : items) {
                double x, y;
                float bw = 48, bh = 64;
                if (it.kind == 4) {
                    const GrassBand& gb = grassBands[it.idx];
                    itemDepth.push_back(it.y);
                    itemBox.push_back({gb.x0, gb.y0, gb.x1 - gb.x0, gb.y1 - gb.y0});
                    continue;
                }
                if (it.kind) {
                    x = it.wx, y = it.wy;
                    if (it.kind == 1) {
                        const Sprite sp = sprite(*it.decor->sprite);
                        bw = sp.src.w * spK(sp), bh = sp.src.h * spK(sp);
                        if (kitOf(*it.decor->sprite)) bw *= 1.5f, bh *= 2.0f;
                    } else if (it.kind == 5) bw = 32, bh = 32;   // LR-185: a wood's animal
                    else bw = bh = 0;   // walls and roofs: the ground is flat round a house
                } else if (it.thing) {
                    x = (*it.thing)[2].get<double>(), y = (*it.thing)[3].get<double>();
                    bw = 24, bh = 24;
                    if (const std::string* tn = tallSprite((*it.thing)[1].get<std::string>(), (*it.thing)[0].get<long long>(), x, y)) {
                        const Sprite sp = sprite(*tn);
                        bw = sp.src.w * spK(sp), bh = sp.src.h * spK(sp);
                        if (kitOf(*tn)) bw *= 1.5f, bh *= 2.0f;
                    }
                } else {
                    const Vis& pv = vis[ident(*it.person, "id")];
                    x = pv.x, y = pv.y;
                }
                float fx, fy;
                toScreen(x, y, fx, fy);
                itemDepth.push_back(it.y);
                itemBox.push_back({fx - bw / 2 * s, fy - bh * s, bw * s, bh * s});
            }
        }
        lap("m.boxes");
        std::vector<std::size_t> occl = in3d && !gpuDepth() ? occluders(itemDepth, itemBox) : std::vector<std::size_t>{};
        lap("m.occl");
        std::size_t oi = 0;
        static const char* kindName[7] = {"d.thing", "d.tree", "d.wall", "d.roof", "d.grass", "d.critter", "d.house"};
        double pt = prof.on ? preciseMs() : 0;
        int pk = -1;
        auto profKind = [&](int k) {   // LR-185: the profile: each kind of drawable, and the ground drawn again in front
            if (!prof.on) return;
            const double t = preciseMs();
            prof.ms[pk >= 0 ? kindName[pk] : "d.tris"] += t - pt;
            pt = t, pk = k;
            if (k >= 0) ++prof.n[kindName[k]];
        };
        const bool zItems = in3d && gpuDepth();   // LR-194: the drawables test their foot's depth against the ground
        if (gpuGrass(in3d) && artTex && v3.tp >= grassCfg.minPx && !seasonSnow) {   // LR-220: not under snow
            profKind(-1);
            guard("grassGpu", [&] { drawGrassGpu(warmVc); });
            profKind(4);
        }
        recBeginFrame();
        if (in3d && gpuDepth()) {   // LR-242: the 3D houses write the depth the drawables test against
            profKind(-1);
            guard("houses3d", [&] { drawHouses3dGpu(); });
            profKind(6);
        }
        const bool treesGpu = gpuTrees(in3d);
        if (treesGpu) {
            profKind(-1);
            guard("treesGpu", [&] { drawTreesGpu(warmVc); });
            profKind(1);
        }
        for (const Item& it : items) {
            if (treesGpu && it.kind == 1) continue;   // LR-194: drawn above, on the GPU
            profKind(-1);
            drawTris3d(occl, oi, it.y);
            profKind(std::clamp(it.kind, 0, 6));
            if (zItems) g2_SetDrawDepth(ren, depthZ(it.y));
            if (it.kind == 1) {
                float fx, fy;
                toScreen(it.wx, it.wy, fx, fy);
                if (const TreeKit* k = kitOf(*it.decor->sprite)) {
                    drawTree(*it.decor->sprite, *k, seedAt(it.wx, it.wy), fx, fy, float(sc), it.wx, it.wy, it.decor->snow || seasonSnow, it.decor->scale);
                } else {
                    const std::string& nm = *it.decor->sprite;
                    const bool d3 = isD3(nm);
                    Sprite sp = d3 ? d3Sprite(nm, it.decor->snow || seasonSnow, it.decor->flip) : sprite(nm);   // LR-268
                    if ((it.decor->snow || seasonSnow) && sp.tex == artTex && artSnowTex) sp.tex = artSnowTex;
                    const SDL_FRect d = uprightRect(sp, fx, fy, float(sc) * it.decor->scale);
                    const SDL_FRect dd{d.x, d.y + float(sc) - float(sc) * it.decor->scale, d.w, d.h};   // the foot stays where it was
                    if (d3 && sp.tex && d3Sways(nm)) drawUprightWind(sp, dd, it.decor->flip, it.wx, it.wy, seedAt(it.wx, it.wy), nm);
                    else if (d3 && sp.tex) SDL_RenderTextureRotated(ren, sp.tex, &sp.src, &dd, 0.0, nullptr, it.decor->flip ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
                    else if (sp.tex == artTex || sp.tex == artSnowTex) drawUprightWind(sp, dd, it.decor->flip, it.wx, it.wy, seedAt(it.wx, it.wy), *it.decor->sprite);
                    else blit(sp, dd.x, dd.y, dd.w, dd.h);
                }
            } else if (it.kind == 2) guard("wall", [&] { drawWallCached(wallBoxes[it.idx]); });
            else if (it.kind == 3) guard("roof", [&] { drawRoofCached(roofSolids[it.idx]); });
            else if (it.kind == 6) guard("house3d", [&] { drawHouse3dSdl(housePlans[it.idx]); });
            else if (it.kind == 4) drawGrassBand(grassBands[it.idx]);
            else if (it.kind == 5) {   // LR-185: a wood's animal
                const CritterNow& n = critterNow[it.idx];
                int an = 0, foot = 0;
                if (const Sprite a = animalArt(*n.c->kind, n.face, n.col, an, foot)) {
                    float fx, fy;
                    toScreen(n.x, n.y, fx, fy);
                    const SDL_FRect d = animalRect(an, foot, fx, fy, float(sc));
                    blit(a, d.x, d.y, d.w, d.h);
                }
            }
            else if (it.thing) guard("thing", [&] { drawThing(*it.thing, sc); });
            else guard("pawn", [&] { drawPawn(*it.person, vis[ident(*it.person, "id")], sc); });
        }
        if (zItems) g2_SetDrawDepth(ren, 0.0f);
        profKind(-1);
        drawTris3d(occl, oi, 1e300);
        profKind(-1);
        guard("fights", [&] { fights.drawWorld(*this, t, float(sc)); });   // LR-152: weapons, sparks, blood, words
        guard("rites", [&] { drawRites(sc); });   // LR-171: the rites' smoke, sparks, petals; the woohoo cloud
        guard("stamina", [&] { drawStaminaPawn(sc); });
        guard("drawRoofs", [&] { drawRoofs(tp); });
        guard("atmosLight", [&] { atmosEnd(sc); });
        guard("interiorDark", [&] { drawInteriorDark(); });   // LR-303
        guard("under", [&] { drawUnderground(sc); });   // LR-311
        guard("build", [&] { screens->drawWorld(); });
        // LR-137: the room names are in the place plate (drawPlace), not over the map
        guard("drawPlay", [&] { drawPlay(sc); });
        guard("drawSelection", [&] { drawSelection(sc); });
        guard("drawOverheads", [&] { drawOverheads(sc); });
        guard("drawBubbles", [&] { drawBubbles(sc); });
        if (!atmos.enabled) guard("drawNight", [&] { drawNight(); });
        if (const char* g = SDL_getenv("LR_2D_TREE_GALLERY")) guard("treeGallery", [&] { drawTreeGallery(g, sc); });
    }
    // LR-185: a shot's gallery of the trees from parts: every kit (or those named, comma separated) in a row, seeds along it
    void drawTreeGallery(const std::string& which0, double sc) {
        const bool snow = which0.rfind("snow:", 0) == 0;   // the snowy pictures
        const std::string which = snow ? which0.substr(5) : which0;
        fill(0, 0, float(W), float(H), snow ? hexc("#c8d2dc") : hexc("#5d7a3a"));
        if (which.rfind("art:", 0) == 0) {   // the drawn things whose names start so, in rows at the game's scale
            std::vector<std::string> ns;
            for (const auto& [n, r] : artSprites)
                if (n.rfind(which.substr(4), 0) == 0) ns.push_back(n);
            std::sort(ns.begin(), ns.end());
            float x = 40, y = 200, rowH = 0;
            const float k = float(T / artPpm) * float(sc);
            for (const auto& n : ns) {
                const SDL_FRect& r = artSprites.at(n);
                if (x + r.w * k > float(W) - 120) x = 40, y += rowH + 12, rowH = 0;
                const SDL_FRect d{x, y, r.w * k, r.h * k};
                SDL_RenderTexture(ren, snow && artSnowTex ? artSnowTex : artTex, &r, &d);
                x += r.w * k + 14, rowH = std::max(rowH, r.h * k);
            }
            return;
        }
        std::vector<std::string> names;
        for (const auto& [n, k] : treeKits)
            if (which == "1" || which == "all" || ("," + which + ",").find("," + n + ",") != std::string::npos) names.push_back(n);
        std::sort(names.begin(), names.end());
        if (names.empty()) return;
        const int per = 6;
        const float rowH = float(H) / float(names.size() + 0.3), colW = float(W) / float(per + 1);
        const float k = rowH / float(8.5 * T);
        (void)sc;
        for (std::size_t r = 0; r < names.size(); ++r) {
            const TreeKit& kit = treeKits.at(names[r]);
            const float y = rowH * float(r + 1) + rowH * 0.15f;
            text(6, y - 14, names[r], hexc("#f4ecd8"), 12);
            for (int c = 0; c < per; ++c) drawTree("kit:" + names[r], kit, std::uint32_t(1000 + r * 97 + c * 13), colW * float(c + 1), y - k, k, 0, 0, snow);
        }
    }
    // --- LR-178: the ground in 3D ------------------------------------------------------------
    struct Tri3d {
        double depth = 0, dmin = 0;   // the centroid's depth, the farthest corner's
        SDL_Texture* tex = nullptr;
        SDL_Vertex v[3];
        float vd[3] = {};             // LR-194: each corner's depth (the GPU mesh)
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;   // screen box
    };
    std::vector<Tri3d> tris3d;   // this frame's ground, far first
    std::vector<const Chunk::Decor*> shadowDecor;   // LR-179: this frame's scattered things that cast a shadow
    // every visible cell as two triangles over its corners' heights, its tile from the chunk's
    // texture, lit by its slope; drawn far to near
    // LR-185: a chunk's ground mesh, made once in screen pixels with the camera at the world's origin;
    // a frame only shifts it by the camera (the view does not turn then) and culls it to the screen
    // LR-194: a mesh kept on the GPU (gpu2d), gone with its owner
    struct GpuMesh {
        G2Mesh* m = nullptr;
        GpuMesh() = default;
        GpuMesh(const GpuMesh&) = delete;
        GpuMesh& operator=(const GpuMesh&) = delete;
        GpuMesh(GpuMesh&& o) noexcept : m(o.m) { o.m = nullptr; }
        GpuMesh& operator=(GpuMesh&& o) noexcept {
            if (this != &o) reset(), m = o.m, o.m = nullptr;
            return *this;
        }
        ~GpuMesh() { reset(); }
        void reset() {
            if (m) g2_DestroyMesh(m);
            m = nullptr;
        }
    };
    struct GroundMesh {
        std::vector<Tri3d> tris;   // far first
        GpuMesh gpu;               // LR-194: the same triangles on the GPU (when the frame has a depth buffer)
        float bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;   // the screen box with the camera at the origin
        double dMid = 0;                            // the depth of its middle, to draw the chunks far first
        GpuMesh grass;                              // LR-194: the chunk's tufts as instances (grass.vert)
        int grassN = 0;
        const void* grassSrc = nullptr;
        std::size_t grassSrcN = 0;
        std::uint32_t grassGen = 0;   // LR-200
        unsigned grassVer = 0;
        double gtp = 0, gc = 1, gs = 0, gpR = 0, gpH = 0, gdR = 0, gdH = 0;
        struct TreeBatch {                          // LR-194 step 4: the scatter's parts by texture (tree.vert)
            SDL_Texture* tex = nullptr;
            GpuMesh buf;
            int n = 0;
        };
        std::vector<TreeBatch> trees;
        float tbx0 = 0, tby0 = 0, tbx1 = 0, tby1 = 0;   // their screen box with the camera at the origin
        std::uint64_t treeKey = 0;                      // what they were built from
        std::vector<TreeBatch> shadows;                 // LR-194: the scatter's sun shadows (shadow.vert)
        float sbx0 = 0, sby0 = 0, sbx1 = 0, sby1 = 0, shMax = 0;   // the feet's box, the tallest caster (m)
        std::uint64_t shadowKey = 0;
        SDL_Texture* tex = nullptr;
        unsigned ver = 0;
        int st = 1;
        double tp = 0, c = 1, s = 0, pR = 0, pH = 0, dR = 0, dH = 0, vk = 0;
        bool painted = false;
        bool fits(const View3d& v, SDL_Texture* t, unsigned hv, int step, bool pnt) const {
            return t == tex && hv == ver && step == st && pnt == painted && v.tp == tp && v.c == c && v.s == s && v.pR == pR && v.pH == pH &&
                   v.dR == dR && v.dH == dH && v.vk == vk;
        }
    };
    std::unordered_map<long long, GroundMesh> groundMeshes;
    void buildGroundMesh(GroundMesh& gm, const HeightPatch& hp, SDL_Texture* texture, int st) {
        gm.tris.clear();
        gm.gpu.reset();
        gm.tex = texture, gm.ver = hp.ver, gm.st = st, gm.painted = painted3d();
        gm.tp = v3.tp, gm.c = v3.c, gm.s = v3.s, gm.pR = v3.pR, gm.pH = v3.pH, gm.dR = v3.dR, gm.dH = v3.dH, gm.vk = v3.vk;
        const double tp = v3.tp, c = v3.c, sn = v3.s, pR = v3.pR, pH = v3.pH, dR = v3.dR, dH = v3.dH;
        auto proj = [&](double X, double Y, double h, float& sx, float& sy) {
            sx = float((X * c - Y * sn) * tp);
            sy = float(((X * sn + Y * c) * pR - h * pH) * tp);
        };
        auto depth = [&](double X, double Y, double h) { return (X * sn + Y * c) * dR + h * dH; };
        const float tex = float(CH * T);
        gm.tris.reserve(std::size_t(hp.w / st + 1) * std::size_t(hp.h / st + 1) * 2);
        for (int y = 0; y < hp.h; y += st)
            for (int x = 0; x < hp.w; x += st) {
                const int xs = std::min(st, hp.w - x), ys = std::min(st, hp.h - y);
                const double X = hp.x0 + x, Y = hp.y0 + y;
                const double h00 = hp.at(x, y), h10 = hp.at(x + xs, y), h01 = hp.at(x, y + ys), h11 = hp.at(x + xs, y + ys);
                float sx[4], sy[4];
                proj(X, Y, h00, sx[0], sy[0]);
                proj(X + xs, Y, h10, sx[1], sy[1]);
                proj(X, Y + ys, h01, sx[2], sy[2]);
                proj(X + xs, Y + ys, h11, sx[3], sy[3]);
                const float u0 = float(x * T) / tex, u1 = float((x + xs) * T) / tex, t0 = float(y * T) / tex, t1 = float((y + ys) * T) / tex;
                const float uu[4] = {u0, u1, u0, u1}, tt[4] = {t0, t0, t1, t1};
                const double hh[4] = {h00, h10, h01, h11};
                static const int tri[2][3] = {{0, 1, 3}, {0, 3, 2}};
                // LR-179: the light by the corner (the slope over two cells round it), so a
                // mountainside is shaded smoothly instead of cell by cell
                float lc[4];
                for (int q = 0; q < 4; ++q) {
                    const int vx = x + (q & 1) * xs, vy = y + (q >> 1) * ys;
                    const int xl = std::max(0, vx - 1), xr = std::min(hp.w, vx + 1), yu = std::max(0, vy - 1), yd = std::min(hp.h, vy + 1);
                    const double gx = (hp.at(xr, vy) - hp.at(xl, vy)) / std::max(1, xr - xl) * v3.vk;
                    const double gy = (hp.at(vx, yd) - hp.at(vx, yu)) / std::max(1, yd - yu) * v3.vk;
                    lc[q] = gm.painted ? 1.0f : float(v3.shade(-gx, -gy, 1.0));   // the painted terrain carries its own light
                }
                for (const auto& k : tri) {
                    Tri3d t;
                    t.tex = texture;
                    double cxw = 0, cyw = 0, chw = 0;
                    t.dmin = 1e300;
                    for (int m = 0; m < 3; ++m) {
                        const int q = k[m];
                        t.v[m].position = {sx[q], sy[q]};
                        t.v[m].tex_coord = {uu[q], tt[q]};
                        t.v[m].color = {lc[q], lc[q], lc[q], 1.0f};
                        cxw += X + (q & 1) * xs, cyw += Y + (q >> 1) * ys, chw += hh[q];
                        t.vd[m] = float(depth(X + (q & 1) * xs, Y + (q >> 1) * ys, hh[q]));
                        t.dmin = std::min(t.dmin, double(t.vd[m]));
                    }
                    t.depth = depth(cxw / 3, cyw / 3, chw / 3);
                    t.x0 = std::min({t.v[0].position.x, t.v[1].position.x, t.v[2].position.x});
                    t.x1 = std::max({t.v[0].position.x, t.v[1].position.x, t.v[2].position.x});
                    t.y0 = std::min({t.v[0].position.y, t.v[1].position.y, t.v[2].position.y});
                    t.y1 = std::max({t.v[0].position.y, t.v[1].position.y, t.v[2].position.y});
                    gm.tris.push_back(t);
                }
            }
        std::sort(gm.tris.begin(), gm.tris.end(), [](const Tri3d& a, const Tri3d& b) { return a.depth < b.depth; });
        gm.bx0 = gm.by0 = 1e30f, gm.bx1 = gm.by1 = -1e30f;
        double dsum = 0;
        for (const Tri3d& t : gm.tris) {
            gm.bx0 = std::min(gm.bx0, t.x0), gm.by0 = std::min(gm.by0, t.y0), gm.bx1 = std::max(gm.bx1, t.x1), gm.by1 = std::max(gm.by1, t.y1);
            dsum += t.depth;
        }
        gm.dMid = gm.tris.empty() ? 0 : dsum / double(gm.tris.size());
        if (gpuDepth()) {   // LR-194: the triangles go to the GPU once; a frame only shifts them
            std::vector<G2MeshVertex> mv;
            mv.reserve(gm.tris.size() * 3);
            for (const Tri3d& t : gm.tris)
                for (int m = 0; m < 3; ++m)
                    mv.push_back({t.v[m].position.x, t.v[m].position.y, t.vd[m], t.v[m].color, t.v[m].tex_coord.x, t.v[m].tex_coord.y});
            gm.gpu.m = g2_CreateMesh(ren, mv.data(), int(mv.size()));
        }
    }
    // LR-194: the ground lives on the GPU and the frame has a depth buffer: the ground writes it, the drawables
    // test their foot's depth against it (instead of the ground in front drawn again over them)
    bool gpuDepth() const { return g2_HasDepth(ren) && !SDL_getenv("LR_2D_NO_GPU_GROUND"); }
    static constexpr double kDepthZ = 1.0 / 4096.0;   // depth units (metres) -> the depth buffer's z
    static constexpr double kFootBias = 0.6;           // a drawable's foot counts this much nearer: its feet stay on a slope
    float depthZ(double d) const { return float(std::clamp(0.5 - (d + kFootBias) * kDepthZ, 0.0001, 0.9999)); }
    // LR-194 step 3: the grass on the GPU - each chunk's tufts once as instances, the wind, the feet and the
    // pointer in grass.vert; the tufts write the depth, so a walker behind a tuft is hidden by it
    struct GrassInst {
        float wx, wy, gh, ph;
        float bx, by, d, flower;
        float r, g, b, a;
        float u0, v0, u1, v1;
        float sw, sh;
    };
    G2Program* grassProg = nullptr;       // the tufts' colour: blended far first, testing the depth
    G2Program* grassDepthProg = nullptr;  // then the depth of their solid pixels, for the walkers behind them
    bool gpuGrass(bool in3d) const { return in3d && gpuDepth() && grassCfg.on && grassTex && !SDL_getenv("LR_2D_NO_GPU_GRASS"); }
    void buildGrassGpu(GroundMesh& gm, const Chunk& ch, const HeightPatch& hp) {
        gm.grass.reset();
        gm.grassN = 0;
        gm.grassSrc = ch.grass.data(), gm.grassSrcN = ch.grass.size(), gm.grassVer = hp.ver, gm.grassGen = ch.decorGen;
        gm.gtp = v3.tp, gm.gc = v3.c, gm.gs = v3.s, gm.gpR = v3.pR, gm.gpH = v3.pH, gm.gdR = v3.dR, gm.gdH = v3.dH;
        if (ch.grass.empty()) return;
        const GrassCfg& c = grassCfg;
        float tw = 1, th = 1;
        SDL_GetTextureSize(grassTex, &tw, &th);
        std::vector<GrassInst> v;
        v.reserve(ch.grass.size());
        for (const Chunk::Tuft& u : ch.grass) {
            const SDL_FRect& src = u.flower ? c.flowers[u.spr] : c.spr[u.spr];
            const double gh = groundH(u.x, u.y), X = u.x, Y = u.y;
            const float bx = float((X * v3.c - Y * v3.s) * v3.tp), by = float(((X * v3.s + Y * v3.c) * v3.pR - gh * v3.pH) * v3.tp);
            const float d = float((X * v3.s + Y * v3.c) * v3.dR + gh * v3.dH);
            v.push_back({u.x, u.y, float(gh), u.ph, bx, by, d, u.flower ? 1.0f : 0.0f, u.r, u.g, u.b, 1.0f,
                         (src.x + 0.01f) / tw, (src.y + 0.01f) / th, (src.x + src.w - 0.01f) / tw, (src.y + src.h - 0.01f) / th, src.w, src.h});
        }
        // far first, as the bands were drawn (the thinning keeps every other of the chunk's own order)
        std::vector<int> ord(v.size());
        for (std::size_t i = 0; i < ord.size(); ++i) ord[i] = int(i);
        std::stable_sort(ord.begin(), ord.end(), [&](int a, int b) { return v[std::size_t(a)].d < v[std::size_t(b)].d; });
        std::vector<GrassInst> sorted(v.size());
        for (std::size_t i = 0; i < ord.size(); ++i) sorted[i] = v[std::size_t(ord[i])], sorted[i].a = float(ord[i] & 1);
        v.swap(sorted);
        gm.grass.m = g2_CreateBuffer(ren, v.data(), v.size() * sizeof(GrassInst));
        gm.grassN = gm.grass.m ? int(v.size()) : 0;
    }
    void drawGrassGpu(const std::vector<std::pair<int, int>>& vc) {
        if (!grassProg) {
            G2ProgramDesc d;
            d.vertexSpv = g2_grass_vert_spv, d.vertexSize = sizeof g2_grass_vert_spv;
            d.stride = int(sizeof(GrassInst));
            d.perInstance = true;
            d.attrs[0] = {0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, int(offsetof(GrassInst, wx))};
            d.attrs[1] = {1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, int(offsetof(GrassInst, bx))};
            d.attrs[2] = {2, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, int(offsetof(GrassInst, r))};
            d.attrs[3] = {3, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, int(offsetof(GrassInst, u0))};
            d.attrs[4] = {4, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, int(offsetof(GrassInst, sw))};
            d.numAttrs = 5;
            grassProg = g2_CreateProgram(ren, d);
            d.depthOnly = true;
            grassDepthProg = g2_CreateProgram(ren, d);
            if (!grassProg || !grassDepthProg) return;
        }
        const GrassCfg& c = grassCfg;
        struct U {
            float size[4], off[4], jx[4], jy[4], wind[4], sway[4], mouse[4], part[4], bend[4], feet[32][4];
        } u{};
        const float ox = float(v3.cx - (v3.camX * v3.c - v3.camY * v3.s) * v3.tp);
        const float oy = float(v3.cy - ((v3.camX * v3.s + v3.camY * v3.c) * v3.pR - v3.camH * v3.pH) * v3.tp);
        const double od = -(v3.camX * v3.s + v3.camY * v3.c) * v3.dR - v3.camH * v3.dH;
        const double dl = std::max(1e-6, std::hypot(c.dirX, c.dirY));
        const float tp = float(v3.tp);
        u.size[0] = 2.0f / float(W), u.size[1] = 2.0f / float(H), u.size[2] = float(kDepthZ), u.size[3] = float(nowMs() / 1000.0);
        u.off[0] = ox, u.off[1] = oy, u.off[2] = float(od), u.off[3] = v3.tp < c.thinPx ? 1.0f : 0.0f;
        u.jx[0] = float(v3.c) * tp, u.jx[1] = float(-v3.s) * tp, u.jx[2] = 0, u.jx[3] = float(v3.tp / c.ppm);
        u.jy[0] = float(v3.s * v3.pR) * tp, u.jy[1] = float(v3.c * v3.pR) * tp, u.jy[2] = float(-v3.pH) * tp, u.jy[3] = float(c.ppm);
        u.wind[0] = float(c.dirX / dl), u.wind[1] = float(c.dirY / dl), u.wind[2] = float(c.gustSpeed), u.wind[3] = float(c.gustScale);
        u.sway[0] = float(c.swayM), u.sway[1] = float(c.swayHz), u.sway[2] = float(c.gustM);
        u.mouse[0] = float(grassMx), u.mouse[1] = float(grassMy), u.mouse[2] = float(grassMk), u.mouse[3] = float(c.mouseR);
        u.part[0] = float(c.mousePush), u.part[1] = float(c.mouseSquash), u.part[2] = float(c.bendR), u.part[3] = float(c.bendPush);
        int nf = 0;
        for (const auto& [key, list] : grassFeet)
            for (const auto& [px, py] : list)
                if (nf < 64) u.feet[nf / 2][(nf & 1) * 2] = px, u.feet[nf / 2][(nf & 1) * 2 + 1] = py, ++nf;
        u.bend[0] = float(c.bendSquash), u.bend[1] = float(nf);
        const float W0 = -float(tilePx()) * 4, H0 = -float(tilePx()) * 2, W1 = mapW() + float(tilePx()) * 4, H1 = mapH() + float(tilePx()) * 6;
        for (const auto& [cx, cy] : vc) {
            const long long key = (long long)cx * 65536 + cy;
            const auto ci = chunks.find(std::to_string(cx) + "," + std::to_string(cy));
            const auto hi = heights.find(key);
            const auto gi = groundMeshes.find(key);
            if (ci == chunks.end() || hi == heights.end() || gi == groundMeshes.end()) continue;
            GroundMesh& gm = gi->second;
            const Chunk& ch = ci->second;
            if (gm.grassSrc != ch.grass.data() || gm.grassSrcN != ch.grass.size() || gm.grassGen != ch.decorGen || gm.grassVer != hi->second.ver || gm.gtp != v3.tp ||
                gm.gc != v3.c || gm.gs != v3.s || gm.gpR != v3.pR || gm.gpH != v3.pH || gm.gdR != v3.dR || gm.gdH != v3.dH) {
                if (!mayBuild(cx, cy)) continue;   // LR-196
                timed("grassBuild", [&] { buildGrassGpu(gm, ch, hi->second); });
            }
            if (gm.bx1 + ox < W0 || gm.bx0 + ox > W1 || gm.by1 + oy < H0 || gm.by0 + oy > H1) continue;
            if (gm.grassN > 0) {
                g2_DrawProgram(ren, grassProg, gm.grass.m, 6, gm.grassN, grassTex, &u, int(sizeof u));
                g2_DrawProgram(ren, grassDepthProg, gm.grass.m, 6, gm.grassN, grassTex, &u, int(sizeof u));
            }
        }
    }

    // LR-194 step 4: the scatter on the GPU - each chunk's trees (their parts), drawn pictures and rocks once as
    // instances by texture, the wind's bend and the crowns' flutter in tree.vert; colour far first testing the
    // depth, then the depth of the solid pixels (a walker behind a trunk is hidden by it, as the grass does)
    struct TreeInst {
        float wx, wy, phS, phF;
        float bx, by, d, mode;
        float lx, ty, w, h;
        float u0, v0, u1, v1;
        float shade, kk, hm, crown;
        std::uint32_t tight[8];   // LR-358: tight2d::Rows::pack (zero: the whole square)
    };
    G2Program* treeProg = nullptr;
    G2Program* treeDepthProg = nullptr;
    bool gpuTrees(bool in3d) const { return in3d && gpuDepth() && !SDL_getenv("LR_2D_NO_GPU_TREES"); }
    std::uint64_t treeBuildKey(const Chunk& ch, const HeightPatch& hp) const {
        std::uint64_t k = 1469598103934665603ull;
        auto mix = [&](std::uint64_t v) { k = (k ^ v) * 1099511628211ull; };
        auto mixd = [&](double d) { std::uint64_t v; std::memcpy(&v, &d, sizeof v); mix(v); };
        mix(std::uint64_t(reinterpret_cast<std::uintptr_t>(ch.decor.data()))), mix(ch.decor.size()), mix(ch.decorGen), mix(hp.ver), mix(dataGen), mix(d3Done);
        mix(std::uint64_t(reinterpret_cast<std::uintptr_t>(treeTex))), mix(std::uint64_t(reinterpret_cast<std::uintptr_t>(treeSnowTex)));
        mix(std::uint64_t(reinterpret_cast<std::uintptr_t>(artTex))), mix(std::uint64_t(reinterpret_cast<std::uintptr_t>(artSnowTex)));
        mixd(v3.tp), mixd(v3.c), mixd(v3.s), mixd(v3.pR), mixd(v3.pH), mixd(v3.dR), mixd(v3.dH), mix(treeWind.on), mix(seasonSnow);
        return k;
    }
    void buildTreesGpu(GroundMesh& gm, const Chunk& ch, const HeightPatch& hp) {
        gm.trees.clear();
        gm.treeKey = treeBuildKey(ch, hp);
        gm.tbx0 = gm.tby0 = 1e30f, gm.tbx1 = gm.tby1 = -1e30f;
        std::vector<std::pair<SDL_Texture*, std::vector<TreeInst>>> by;
        auto batch = [&](SDL_Texture* t) -> std::vector<TreeInst>& {
            for (auto& b : by)
                if (b.first == t) return b.second;
            by.push_back({t, {}});
            return by.back().second;
        };
        std::vector<std::pair<double, const Chunk::Decor*>> ord;
        ord.reserve(ch.decor.size());
        for (const Chunk::Decor& d : ch.decor)
            if (!underSnowHidden(*d.sprite)) ord.push_back({v3.depth(d.x, d.y, groundH(d.x, d.y)), &d});   // LR-220
        std::stable_sort(ord.begin(), ord.end(), [](const auto& a, const auto& b) { return a.first < b.first; });   // far first
        const float tp = float(v3.tp), footM = 1.0f / float(T);
        for (const auto& [dep, dp] : ord) {
            const Chunk::Decor& d = *dp;
            const std::uint32_t seed = seedAt(d.x, d.y);
            const double gh = groundH(d.x, d.y), X = d.x, Y = d.y;
            const float bx = float((X * v3.c - Y * v3.s) * v3.tp), by0 = float(((X * v3.s + Y * v3.c) * v3.pR - gh * v3.pH) * v3.tp);
            const float dz = float((X * v3.s + Y * v3.c) * v3.dR + gh * v3.dH + kFootBias);
            const float phS = float(double(seed % 628) / 100.0);
            auto put = [&](SDL_Texture* tex, const SDL_FRect& src, bool flip, float lx, float ty, float w, float h, float mode, float phF, float shade,
                           float kk, float hm, bool crown, bool inset, const lr::tight2d::Rows& tight = {}) {
                float tw = 1, th = 1;
                SDL_GetTextureSize(tex, &tw, &th);
                const float e = inset ? 0.01f : 0.0f;
                float u0 = (src.x + e) / tw, u1 = (src.x + src.w - e) / tw;
                if (flip) std::swap(u0, u1);
                TreeInst ti{d.x, d.y, phS, phF, bx, by0, dz, mode, lx, ty, w, h, u0, (src.y + e) / th, u1, (src.y + src.h - e) / th, shade, kk, hm,
                            crown ? 1.0f : 0.0f, {}};
                const auto tp8 = tight.pack();
                std::copy(tp8.begin(), tp8.end(), ti.tight);
                batch(tex).push_back(ti);
                const float x0 = bx + lx * tp, y1 = by0 + footM * tp, y0 = y1 - ty * tp, mg = 8 + 0.3f * h * tp;
                gm.tbx0 = std::min(gm.tbx0, x0 - mg), gm.tbx1 = std::max(gm.tbx1, x0 + w * tp + mg);
                gm.tby0 = std::min(gm.tby0, y0 - 8), gm.tby1 = std::max(gm.tby1, y0 + h * tp + 8);
            };
            if (const TreeKit* k = kitOf(*d.sprite)) {
                SDL_Texture* tt = (d.snow || seasonSnow) && treeSnowTex ? treeSnowTex : treeTex;
                if (!tt) continue;
                const std::vector<TreePart>& parts = treeParts(*d.sprite, *k, seed);
                const float um = d.scale / float(artPpm);   // metres an art pixel
                float hm = 0;
                for (const TreePart& p : parts) hm = std::max(hm, (p.y + p.h / 2) * um);
                const float kk = float(std::max(0.3, k->sway / 0.06));
                std::uint32_t i = 0;
                for (const TreePart& p : parts) {
                    ++i;
                    const float shade = float(Uint8(std::clamp(p.shade, 0.0f, 1.0f) * 255.0f)) / 255.0f;
                    put(tt, p.src, p.flip, (p.x - p.w / 2) * um, (p.y + p.h / 2) * um, p.w * um, p.h * um, 1.0f, float(double(seed % 97) + i * 1.7),
                        shade, kk, hm, p.crown, treeWind.on);
                }
            } else {
                const bool d3 = isD3(*d.sprite);
                Sprite sp = d3 ? d3Sprite(*d.sprite, d.snow || seasonSnow, d.flip) : sprite(*d.sprite);   // LR-268: a snowy picture of its own
                if (!sp.tex) continue;
                const bool art = sp.tex == artTex || sp.tex == artSnowTex;
                if ((d.snow || seasonSnow) && sp.tex == artTex && artSnowTex) sp.tex = artSnowTex;
                const float km = d.scale * spK(sp) / float(T);   // metres a sprite pixel
                const float w = sp.src.w * km, h = sp.src.h * km;
                const bool wind = (art || d3Sways(*d.sprite)) && treeWind.on && !stillPicture(*d.sprite);
                put(sp.tex, sp.src, (art || d3) && d.flip, -w / 2, h, w, h, wind ? 2.0f : 0.0f, float(seed % 97), 1.0f, 1.0f, h, false, wind,
                    d3 && !SDL_getenv("LR_2D_NO_TIGHT") ? sp.tight : lr::tight2d::Rows{});   // LR-358: the baked ones drawn tight
            }
        }
        for (auto& [tex, v] : by) {
            GroundMesh::TreeBatch b;
            b.tex = tex;
            b.buf.m = g2_CreateBuffer(ren, v.data(), v.size() * sizeof(TreeInst));
            b.n = b.buf.m ? int(v.size()) : 0;
            if (b.n) gm.trees.push_back(std::move(b));
        }
    }
    // LR-194 step 4: the scatter's sun shadows on the GPU - each chunk's shadow casters once as instances by
    // texture, sheared along the sun in shadow.vert, into the shadow buffer (LR_2D_NO_GPU_SHADOWS=1: as before)
    struct ShadowInst {
        float bx, by, w, h;
        float u0, v0, u1, v1;
    };
    G2Program* shadowProg = nullptr;
    const std::vector<std::pair<int, int>>* frameVc = nullptr;   // this frame's chunks (for the atmosphere)
    bool gpuShadows() const { return use3d() && gpuDepth() && !SDL_getenv("LR_2D_NO_GPU_SHADOWS"); }
    void buildShadowsGpu(GroundMesh& gm, const Chunk& ch, const HeightPatch& hp, std::uint64_t key) {
        gm.shadows.clear();
        gm.shadowKey = key;
        gm.sbx0 = gm.sby0 = 1e30f, gm.sbx1 = gm.sby1 = -1e30f, gm.shMax = 0;
        std::vector<std::pair<SDL_Texture*, std::vector<ShadowInst>>> by;
        for (const Chunk::Decor& d : ch.decor) {
            if (!d.shadow) continue;
            const Sprite up = sprite(*d.sprite);
            if (!up || !up.tex) continue;
            float tw = 1, th = 1;
            SDL_GetTextureSize(up.tex, &tw, &th);
            const double gh = groundH(d.x, d.y), X = d.x, Y = d.y;
            const float bx = float((X * v3.c - Y * v3.s) * v3.tp), byy = float(((X * v3.s + Y * v3.c) * v3.pR - gh * v3.pH) * v3.tp);
            const float km = spK(up) / float(T), w = up.src.w * km, h = up.src.h * km;
            std::vector<ShadowInst>* v = nullptr;
            for (auto& b : by)
                if (b.first == up.tex) v = &b.second;
            if (!v) by.push_back({up.tex, {}}), v = &by.back().second;
            v->push_back({bx, byy, w, h, up.src.x / tw, up.src.y / th, (up.src.x + up.src.w) / tw, (up.src.y + up.src.h) / th});
            const float hw = w * float(v3.tp) / 2;
            gm.sbx0 = std::min(gm.sbx0, bx - hw), gm.sbx1 = std::max(gm.sbx1, bx + hw);
            gm.sby0 = std::min(gm.sby0, byy), gm.sby1 = std::max(gm.sby1, byy);
            gm.shMax = std::max(gm.shMax, h);
        }
        (void)hp;
        for (auto& [tex, v] : by) {
            GroundMesh::TreeBatch b;
            b.tex = tex;
            b.buf.m = g2_CreateBuffer(ren, v.data(), v.size() * sizeof(ShadowInst));
            b.n = b.buf.m ? int(v.size()) : 0;
            if (b.n) gm.shadows.push_back(std::move(b));
        }
    }
    // false: not drawn here (the CPU loop draws them)
    bool drawShadowsGpu(double shX, double shY) {
        if (!frameVc || !atmos.shadowsOpen()) return false;
        if (!shadowProg) {
            G2ProgramDesc d;
            d.vertexSpv = g2_shadow_vert_spv, d.vertexSize = sizeof g2_shadow_vert_spv;
            d.stride = int(sizeof(ShadowInst));
            d.perInstance = true;
            d.attrs[0] = {0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, int(offsetof(ShadowInst, bx))};
            d.attrs[1] = {1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, int(offsetof(ShadowInst, u0))};
            d.numAttrs = 2;
            shadowProg = g2_CreateProgram(ren, d);
        }
        SDL_Texture* tgt = SDL_GetRenderTarget(ren);
        if (!shadowProg || !tgt) return false;
        float tw = 1, th = 1;
        SDL_GetTextureSize(tgt, &tw, &th);
        struct U {
            float size[4], off[4], sun[4];
        } u{};
        const float ox = float(v3.cx - (v3.camX * v3.c - v3.camY * v3.s) * v3.tp);
        const float oy = float(v3.cy - ((v3.camX * v3.s + v3.camY * v3.c) * v3.pR - v3.camH * v3.pH) * v3.tp);
        u.size[0] = 2.0f / tw, u.size[1] = 2.0f / th;
        u.off[0] = ox, u.off[1] = oy, u.off[2] = float(v3.tp), u.off[3] = float(v3.tp / T);
        u.sun[0] = float(shX), u.sun[1] = float(shY);
        KeyMix vk;
        vk.d(v3.tp).d(v3.c).d(v3.s).d(v3.pR).d(v3.pH) << dataGen << d3Done << std::uint64_t(reinterpret_cast<std::uintptr_t>(artTex));
        for (const auto& [cx, cy] : *frameVc) {
            const long long key = (long long)cx * 65536 + cy;
            const auto ci = chunks.find(std::to_string(cx) + "," + std::to_string(cy));
            const auto hi = heights.find(key);
            const auto gi = groundMeshes.find(key);
            if (ci == chunks.end() || hi == heights.end() || gi == groundMeshes.end()) continue;
            const Chunk& ch = ci->second;
            GroundMesh& gm = gi->second;
            const std::uint64_t k = (KeyMix() << vk.k << std::uint64_t(reinterpret_cast<std::uintptr_t>(ch.decor.data())) << ch.decor.size() << hi->second.ver).k;
            if (gm.shadowKey != k) {
                if (!mayBuild(cx, cy)) continue;   // LR-196
                timed("shadowBuild", [&] { buildShadowsGpu(gm, ch, hi->second, k); });
            }
            if (gm.shadows.empty()) continue;
            const float reach = gm.shMax * float(v3.tp), ex = float(std::abs(shX)) * reach, ey = float(std::abs(shY)) * reach;
            if (gm.sbx1 + ox + ex < 0 || gm.sbx0 + ox - ex > tw || gm.sby1 + oy + ey < 0 || gm.sby0 + oy - reach - ey > th) continue;
            for (const GroundMesh::TreeBatch& b : gm.shadows) g2_DrawProgram(ren, shadowProg, b.buf.m, 6, b.n, b.tex, &u, int(sizeof u));
        }
        return true;
    }
    void drawTreesGpu(const std::vector<std::pair<int, int>>& vc) {
        if (!treeProg) {
            G2ProgramDesc d;
            d.vertexSpv = g2_tree_vert_spv, d.vertexSize = sizeof g2_tree_vert_spv;
            d.stride = int(sizeof(TreeInst));
            d.perInstance = true;
            d.attrs[0] = {0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, int(offsetof(TreeInst, wx))};
            d.attrs[1] = {1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, int(offsetof(TreeInst, bx))};
            d.attrs[2] = {2, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, int(offsetof(TreeInst, lx))};
            d.attrs[3] = {3, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, int(offsetof(TreeInst, u0))};
            d.attrs[4] = {4, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, int(offsetof(TreeInst, shade))};
            d.attrs[5] = {5, SDL_GPU_VERTEXELEMENTFORMAT_UINT4, int(offsetof(TreeInst, tight))};
            d.attrs[6] = {6, SDL_GPU_VERTEXELEMENTFORMAT_UINT4, int(offsetof(TreeInst, tight) + 16)};
            d.numAttrs = 7;
            treeProg = g2_CreateProgram(ren, d);
            d.depthOnly = true;
            treeDepthProg = g2_CreateProgram(ren, d);
        }
        if (!treeProg || !treeDepthProg) return;
        const GrassCfg& c = grassCfg;
        struct U {
            float size[4], off[4], wind[4], tw[4], tw2[4];
        } u{};
        const float ox = float(v3.cx - (v3.camX * v3.c - v3.camY * v3.s) * v3.tp);
        const float oy = float(v3.cy - ((v3.camX * v3.s + v3.camY * v3.c) * v3.pR - v3.camH * v3.pH) * v3.tp);
        const double od = -(v3.camX * v3.s + v3.camY * v3.c) * v3.dR - v3.camH * v3.dH;
        const double dl = std::max(1e-6, std::hypot(c.dirX, c.dirY));
        u.size[0] = 2.0f / float(W), u.size[1] = 2.0f / float(H), u.size[2] = float(kDepthZ), u.size[3] = float(nowMs() / 1000.0);
        u.off[0] = ox, u.off[1] = oy, u.off[2] = float(od), u.off[3] = float(v3.tp);
        u.wind[0] = float(c.dirX / dl), u.wind[1] = float(c.dirY / dl), u.wind[2] = float(c.gustSpeed), u.wind[3] = float(c.gustScale);
        u.tw[0] = float(treeWind.sway), u.tw[1] = float(treeWind.bend), u.tw[2] = float(treeWind.flutter), u.tw[3] = float(treeWind.flutterHz);
        u.tw2[0] = float(treeWind.swayHz), u.tw2[1] = float(v3.tp / T), u.tw2[2] = treeWind.on ? 1.0f : 0.0f;
        const float W0 = -float(tilePx()) * 4, H0 = -float(tilePx()) * 2, W1 = mapW() + float(tilePx()) * 4, H1 = mapH() + float(tilePx()) * 6;
        for (const auto& [cx, cy] : vc) {
            const long long key = (long long)cx * 65536 + cy;
            const auto ci = chunks.find(std::to_string(cx) + "," + std::to_string(cy));
            const auto hi = heights.find(key);
            const auto gi = groundMeshes.find(key);
            if (ci == chunks.end() || hi == heights.end() || gi == groundMeshes.end()) continue;
            Chunk& ch = ci->second;
            if (!ch.scattered) {
                if (!mayBuild(cx, cy)) continue;   // LR-196
                timed("scatter", [&] { scatterChunk(ch); });
            }
            GroundMesh& gm = gi->second;
            if (gm.treeKey != treeBuildKey(ch, hi->second)) {
                if (!mayBuild(cx, cy)) continue;
                timed("treeBuild", [&] { buildTreesGpu(gm, ch, hi->second); });
            }
            if (gm.trees.empty() || gm.tbx1 + ox < W0 || gm.tbx0 + ox > W1 || gm.tby1 + oy < H0 || gm.tby0 + oy > H1) continue;
            for (const GroundMesh::TreeBatch& b : gm.trees) {   // each texture's depth before the next one's colour
                g2_DrawProgram(ren, treeProg, b.buf.m, 60, b.n, b.tex, &u, int(sizeof u));
                g2_DrawProgram(ren, treeDepthProg, b.buf.m, 60, b.n, b.tex, &u, int(sizeof u));
            }
        }
    }
    // every visible cell as two triangles over its corners' heights, its tile from the chunk's
    // texture, lit by its slope; drawn far to near
    void drawGround3d(const std::vector<std::pair<int, int>>& vc) {
        tris3d.clear();
        const float W0 = -float(tilePx()) * 2, H0 = -float(tilePx()) * 2, W1 = mapW() + float(tilePx()) * 2, H1 = mapH() + float(tilePx()) * 4;
        // LR-185: far out a cell of the mesh spans 2 or 4 metres (a metre is a few pixels there)
        const int st = tilePx() < 6 ? 4 : tilePx() < 12 ? 2 : 1;
        // the camera's shift of the origin's mesh (View3d::project with the world's origin taken out)
        const float ox = float(v3.cx - (v3.camX * v3.c - v3.camY * v3.s) * v3.tp);
        const float oy = float(v3.cy - ((v3.camX * v3.s + v3.camY * v3.c) * v3.pR - v3.camH * v3.pH) * v3.tp);
        const double od = -(v3.camX * v3.s + v3.camY * v3.c) * v3.dR - v3.camH * v3.dH;
        if (gpuDepth()) {   // LR-194: each chunk's mesh as it is on the GPU, far chunks first
            std::vector<std::pair<double, GroundMesh*>> draw;
            for (const auto& [cx, cy] : vc) {
                const auto ci = chunks.find(std::to_string(cx) + "," + std::to_string(cy));
                const auto hi = heights.find((long long)cx * 65536 + cy);
                if (ci == chunks.end() || !ci->second.tex || hi == heights.end()) continue;
                GroundMesh& gm = groundMeshes[(long long)cx * 65536 + cy];
                if (!gm.fits(v3, ci->second.tex, hi->second.ver, st, painted3d()) || !gm.gpu.m) {
                    if (!mayBuild(cx, cy)) continue;   // LR-196
                    timed("meshBuild", [&] { buildGroundMesh(gm, hi->second, ci->second.tex, st); });
                }
                if (!gm.gpu.m || gm.bx1 + ox < W0 || gm.bx0 + ox > W1 || gm.by1 + oy < H0 || gm.by0 + oy > H1) continue;
                draw.push_back({gm.dMid, &gm});
            }
            std::sort(draw.begin(), draw.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            for (const auto& [d, gm] : draw) g2_DrawMesh(ren, gm->gpu.m, gm->tex, ox, oy, float(od), float(kDepthZ));
            if (groundMeshes.size() > chunks.size() + 16)
                for (auto it = groundMeshes.begin(); it != groundMeshes.end();) {
                    const long long k = it->first;
                    const int kx = int(k / 65536), ky = int(k % 65536);
                    it = chunks.count(std::to_string(kx) + "," + std::to_string(ky)) ? std::next(it) : groundMeshes.erase(it);
                }
            return;
        }
        std::size_t runs = 0;
        std::vector<std::size_t> cuts{0};
        for (const auto& [cx, cy] : vc) {
            const auto ci = chunks.find(std::to_string(cx) + "," + std::to_string(cy));
            const auto hi = heights.find((long long)cx * 65536 + cy);
            if (ci == chunks.end() || !ci->second.tex || hi == heights.end()) continue;
            GroundMesh& gm = groundMeshes[(long long)cx * 65536 + cy];
            if (!gm.fits(v3, ci->second.tex, hi->second.ver, st, painted3d())) timed("meshBuild", [&] { buildGroundMesh(gm, hi->second, ci->second.tex, st); });
            for (const Tri3d& src : gm.tris) {
                if (src.x1 + ox < W0 || src.x0 + ox > W1 || src.y1 + oy < H0 || src.y0 + oy > H1) continue;
                Tri3d& t = tris3d.emplace_back(src);
                for (SDL_Vertex& v : t.v) v.position.x += ox, v.position.y += oy;
                t.x0 += ox, t.x1 += ox, t.y0 += oy, t.y1 += oy;
                t.depth += od, t.dmin += od;
            }
            if (tris3d.size() > cuts.back()) cuts.push_back(tris3d.size()), ++runs;
        }
        // each chunk's run is far first already: merge the runs pairwise instead of sorting it all
        while (cuts.size() > 2) {
            std::vector<std::size_t> next{0};
            for (std::size_t i = 0; i + 2 < cuts.size(); i += 2) {
                std::inplace_merge(tris3d.begin() + std::ptrdiff_t(cuts[i]), tris3d.begin() + std::ptrdiff_t(cuts[i + 1]),
                                   tris3d.begin() + std::ptrdiff_t(cuts[i + 2]), [](const Tri3d& a, const Tri3d& b) { return a.depth < b.depth; });
                next.push_back(cuts[i + 2]);
            }
            if (cuts.size() % 2 == 0) next.push_back(cuts.back());
            cuts.swap(next);
        }
        (void)runs;
        if (groundMeshes.size() > chunks.size() + 16)   // the chunks forgotten: their meshes go too
            for (auto it = groundMeshes.begin(); it != groundMeshes.end();) {
                const long long k = it->first;
                const int kx = int(k / 65536), ky = int(k % 65536);
                it = chunks.count(std::to_string(kx) + "," + std::to_string(ky)) ? std::next(it) : groundMeshes.erase(it);
            }
        std::vector<std::size_t> all(tris3d.size());
        for (std::size_t i = 0; i < all.size(); ++i) all[i] = i;
        std::size_t at = 0;
        drawTris3d(all, at, 1e300);
    }
    // --- LR-179: walls and roofs as solids ---------------------------------------------------
    struct WallBox {
        double x0 = 0, y0 = 0, x1 = 0, y1 = 0, base = 0, top = 0;
        char a = 'n', b = 'N';   // the material's two palette letters
        int kind = 0;            // 0 wall, 1 door, 2 window
        const char* material = "wood";   // the module's material (walls3d.json)
        bool full = false;       // a built wall at its whole height (a module's sprite fits)
        bool flip = false;       // the inside is on the wall's south / east side: the facade looks the other way
        int mat = -1;            // LR-180: the material (buildMats) of a procedural wall
        std::uint32_t seed = 0;  // the building's: which of the material's faces
        double edgeMid = 0, edgeLen = 1;   // the whole edge along its axis (an opening sits at its middle)
        bool built = true;
        bool hz = true, first = false, last = false;
        float alpha = 1.0f;
        bool aged = false;       // LR-185: time left its marks on this house
        bool column = false;     // LR-184: a porch's post: a shaft with a base and a capital
        ui::Colour colC{};
        std::string colSet;      // LR-185: the set whose column it is (build_mats.json columns)
        long long building = -1; // LR-242: whose wall it is
        bool house3d = false;    // LR-242: its building is drawn as a procedural 3D house (once that is made)
    };
    struct RoofSolid {
        double x0 = 0, y0 = 0, x1 = 0, y1 = 0, base = 0;   // the building's box, its walls' top
        std::vector<std::pair<int, int>> cells;            // 1 m cells
        long long building = -1;
        std::string cover;                                 // LR-180: the covering (a sprite of build_mats.json)
        int gable = 0;                                     // 0 hip, 1 the ridge runs east-west, 2 north-south
        int wallMat = -1;                                  // the walls' material (the gable ends)
        bool house3d = false;                              // LR-242: drawn as a procedural 3D house
    };
    std::vector<WallBox> wallBoxes;
    std::vector<RoofSolid> roofSolids;
    // this frame's walls (1 m pieces of the edges) and roofs (a hip roof over each closed building)
    std::uint64_t solidsKey = 0;   // LR-194: what the walls and roofs were last made from (kept until it changes)
    void buildSolids() {
        const auto open = roofMode == "auto" ? openBuildings() : std::vector<long long>{};
        {
            KeyMix m;
            m << std::uint64_t(chunkVersion) << dataGen << std::uint64_t(reinterpret_cast<std::uintptr_t>(buildTex))
              << std::uint64_t(reinterpret_cast<std::uintptr_t>(decalTex)) << open.size();
            m.d(decalShare).str(roofMode);
            for (long long b : open) m << std::uint64_t(b);
            if (m.k == solidsKey && !SDL_getenv("LR_2D_NO_SOLIDS_CACHE")) return;
            solidsKey = m.k;
        }
        wallBoxes.clear();
        roofSolids.clear();
        const Json S = V3J.value("solids", Json::object());
        const double wallM = S.value("wall_m", 2.6), openM = S.value("wall_open_m", 0.7), thick = S.value("wall_thick_m", 0.3), planM = S.value("wall_plan_m", 0.25);
        const bool none = roofMode == "none";
        auto isOpen = [&](long long b) { return none || std::find(open.begin(), open.end(), b) != open.end(); };
        // the rooms of the open buildings: their walls are cut low
        std::vector<std::array<double, 4>> openRooms;
        std::unordered_set<long long> seenRoom;
        for (const auto& [k, c] : chunks)
            for (const auto& r : arr(c.j, "rooms"))
                if (num(r, "z") == 0 && isOpen(ident(r, "building")) && seenRoom.insert(ident(r, "id")).second)
                    openRooms.push_back({num(r, "x0") - 0.5, num(r, "y0") - 0.5, num(r, "x1") + 0.5, num(r, "y1") + 0.5});
        std::vector<std::array<double, 5>> allRooms;   // every ground-floor room's cells' box, its building
        for (const auto& [k, c] : chunks)
            for (const auto& r : arr(c.j, "rooms"))
                if (num(r, "z") == 0) allRooms.push_back({num(r, "x0"), num(r, "y0"), num(r, "x1"), num(r, "y1"), double(ident(r, "building"))});
        std::unordered_map<long long, std::map<int, int>> matVotes;   // building -> material -> wall metres
        std::unordered_set<long long> seenEdge;
        std::unordered_map<long long, std::vector<lr::build3d::EdgeIn>> houseEdges;   // LR-242
        std::unordered_set<long long> houseUnbuilt;
        std::set<std::pair<int, int>> wallV;   // LR-184: the plan's corners a wall touches
        for (const auto& [k, c] : chunks)
            for (const auto& e : arr(c.j, "edges")) {
                if (num(e, "z") != 0 || str(e, "kind") == "gable") continue;
                const bool hz = str(e, "axis") == "h";
                const double ex = num(e, "x"), ey = num(e, "y"), len = num(e, "len");
                if (!seenEdge.insert(((long long)(ex * 4) * 400009LL + (long long)(ey * 4)) * 2 + (hz ? 1 : 0)).second) continue;
                const std::string piece = str(e, "piece"), kind = str(e, "kind");
                WallBox proto;
                if (piece.find("daub") != std::string::npos) proto.a = 'w', proto.b = 'e', proto.material = "daub";
                else if (piece.find("stone") != std::string::npos) proto.a = 'W', proto.b = 'M', proto.material = "stone";
                proto.kind = kind == "door" ? 1 : kind == "window" ? 2 : 0;
                proto.hz = hz;
                const bool built = flag(e, "built");
                proto.alpha = built ? 1.0f : 0.5f;
                const double mx = ex + (hz ? len / 2 : 0), my = ey + (hz ? 0 : len / 2);
                bool low = none;
                for (const auto& r : openRooms)
                    if (mx >= r[0] && mx <= r[2] && my >= r[1] && my <= r[3]) low = true;
                const double hM = !built ? planM : low ? openM : wallM;
                proto.full = built && !low;
                proto.flip = false;
                long long bld = -1;
                {   // which side the room is on, whose wall it is
                    const double px = mx + (hz ? 0 : 0.6), py = my + (hz ? 0.6 : 0), qx = mx - (hz ? 0 : 0.6), qy = my - (hz ? 0.6 : 0);
                    for (const auto& r : allRooms) {
                        if (px >= r[0] && px <= r[2] && py >= r[1] && py <= r[3]) proto.flip = true, bld = (long long)r[4];
                        else if (bld < 0 && qx >= r[0] && qx <= r[2] && qy >= r[1] && qy <= r[3]) bld = (long long)r[4];
                    }
                }
                proto.mat = buildTex ? buildMatIn(setAt(mx, my), buildMatOf(piece)) : -1;
                proto.built = built;
                proto.building = bld;
                if (bld >= 0) {   // LR-242: the house's walls for its 3D plan
                    if (!built) houseUnbuilt.insert(bld);
                    const int bm = buildMatOf(piece);
                    houseEdges[bld].push_back({ex, ey, len, hz, proto.kind, bm >= 0 && bm < int(buildMats.size()) ? buildMats[std::size_t(bm)].name : std::string()});
                }
                proto.seed = hash2(int(bld & 0xffff), int((bld >> 16) & 0xffff), 180u);
                proto.aged = bld >= 0 && aged(bld);
                proto.edgeMid = (hz ? ex : ey) + len / 2, proto.edgeLen = len;
                if (bld >= 0 && proto.mat >= 0) matVotes[bld][proto.mat] += int(std::ceil(len));
                const int n = std::max(1, int(std::ceil(len - 1e-6)));
                for (int i = 0; i <= n; ++i) wallV.insert({int(std::lround(ex + (hz ? i : 0))), int(std::lround(ey + (hz ? 0 : i)))});
                for (int i = 0; i < n; ++i) {
                    WallBox b = proto;
                    const double a0 = double(i), a1 = std::min(len, double(i + 1));
                    b.x0 = hz ? ex + a0 : ex - thick / 2, b.x1 = hz ? ex + a1 : ex + thick / 2;
                    b.y0 = hz ? ey - thick / 2 : ey + a0, b.y1 = hz ? ey + thick / 2 : ey + a1;
                    b.first = i == 0, b.last = i == n - 1;
                    b.base = groundH((b.x0 + b.x1) / 2, (b.y0 + b.y1) / 2);
                    b.top = b.base + hM;
                    wallBoxes.push_back(b);
                }
            }
        planHouses(houseEdges, houseUnbuilt, isOpen);
        if (none) return;
        std::unordered_map<long long, std::size_t> byBuilding;
        std::unordered_set<long long> seenCell;
        for (const auto& [k, c] : chunks)
            for (const auto& r : arr(c.j, "roofs")) {
                const long long b = ident(r, "building");
                if (b < 0 || isOpen(b)) continue;
                const int rx = int(num(r, "x")), ry = int(num(r, "y")), len = int(num(r, "len"));
                auto [it, fresh] = byBuilding.try_emplace(b, roofSolids.size());
                if (fresh) {
                    roofSolids.emplace_back();
                    roofSolids.back().x0 = roofSolids.back().y0 = 1e18, roofSolids.back().x1 = roofSolids.back().y1 = -1e18;
                }
                RoofSolid& rs = roofSolids[it->second];
                rs.x0 = std::min(rs.x0, double(rx)), rs.y0 = std::min(rs.y0, double(ry));
                rs.x1 = std::max(rs.x1, double(rx + len)), rs.y1 = std::max(rs.y1, double(ry + len));
                for (int dy = 0; dy < len; ++dy)
                    for (int dx = 0; dx < len; ++dx)
                        if (seenCell.insert((long long)(rx + dx) * 100003LL + (ry + dy)).second) rs.cells.push_back({rx + dx, ry + dy});
            }
        for (RoofSolid& rs : roofSolids) rs.base = groundH((rs.x0 + rs.x1) / 2, (rs.y0 + rs.y1) / 2) + wallM;
        // LR-180: a roof's covering by its building's walls, its shape by the building
        const std::string shape = S.value("roof_shape", std::string("auto"));
        for (const auto& [b, at] : byBuilding) {
            RoofSolid& rs = roofSolids[at];
            rs.building = b;
            rs.house3d = house3dIds.count(b) > 0;
            int best = buildDefaultMat, most = 0;
            if (const auto mv = matVotes.find(b); mv != matVotes.end())
                for (const auto& [m, n] : mv->second)
                    if (n > most) best = m, most = n;
            if (best >= 0 && best < int(buildMats.size())) rs.cover = buildMats[std::size_t(best)].roof, rs.wallMat = best;
            const std::uint32_t hsh = hash2(int(b & 0xffff), int((b >> 16) & 0xffff), 181u);
            const bool wide = rs.x1 - rs.x0 >= rs.y1 - rs.y0;
            if (shape == "gable" || (shape == "auto" && (hsh & 3) != 0)) rs.gable = wide ? 1 : 2;
            // LR-184: a roofs edge with no wall under it is a porch: posts stand under its outer corners
            // and every second metre of its open sides
            std::set<std::pair<int, int>> rc(rs.cells.begin(), rs.cells.end());
            std::set<std::pair<int, int>> posts;
            const double cw = S.value("porch_post_m", 0.3), inset = S.value("porch_post_inset_m", 0.12);
            for (const auto& [cx, cy] : rs.cells) {
                for (int k = 0; k < 4; ++k) {
                    const int vx = cx + (k & 1), vy = cy + (k >> 1);   // a corner of the cell
                    if (posts.count({vx, vy}) || wallV.count({vx, vy})) continue;
                    int n = 0;
                    double ox = 0, oy = 0;
                    for (int q = 0; q < 4; ++q) {
                        const int qx = vx - 1 + (q & 1), qy = vy - 1 + (q >> 1);
                        if (rc.count({qx, qy})) ++n, ox += qx + 0.5 - vx, oy += qy + 0.5 - vy;
                    }
                    const bool corner = n == 1, side = n == 2 && (ox == 0 ? vx : vy) % 2 == 0 && (ox != 0 || oy != 0);
                    if (!corner && !side) continue;
                    if (side) {   // not in front of a door
                        bool door = false;
                        for (const WallBox& w : wallBoxes)
                            if (w.kind == 1 && !w.column && std::abs((ox == 0 ? w.edgeMid - vx : w.edgeMid - vy)) < 0.9 && std::abs(ox == 0 ? (w.y0 + w.y1) / 2 - vy : (w.x0 + w.x1) / 2 - vx) < 4.5 && w.hz == (ox == 0)) door = true;
                        if (door) continue;
                    }
                    posts.insert({vx, vy});
                    WallBox c;
                    const double px = vx + (ox > 0 ? inset + cw / 2 : ox < 0 ? -inset - cw / 2 : 0), py = vy + (oy > 0 ? inset + cw / 2 : oy < 0 ? -inset - cw / 2 : 0);
                    c.x0 = px - cw / 2, c.x1 = px + cw / 2, c.y0 = py - cw / 2, c.y1 = py + cw / 2;
                    c.base = groundH(px, py), c.top = rs.base;
                    c.column = true, c.full = true;
                    c.building = b, c.house3d = house3dIds.count(b) > 0;
                    const auto bs = buildSets.find(setAt(px, py));
                    c.colC = bs != buildSets.end() ? bs->second.column : hexc("#74502e");
                    if (bs != buildSets.end()) c.colSet = bs->first;
                    wallBoxes.push_back(c);
                }
            }
        }
    }
    // --- LR-242: procedural 3D houses (lr::build3d, content/sprites_2d/build3d.json) --------------------------
    // A closed, built house of the sim (its walls, its rooms, the cells under its roof) becomes a plan; the
    // generator makes its triangles and its own texture on the HouseWorker thread; the frame projects them
    // with the camera into a gpu2d mesh that writes the depth (the walkers test against it). The old walls and
    // roofs of that house stay in wallBoxes / roofSolids (the furniture leans on them) but are not drawn once
    // its 3D house is there. Off: view3d.json solids.houses3d false or LR_2D_NO_HOUSE3D=1.
    struct HousePlan {
        long long building = -1;
        lr::build3d::Plan plan;
        std::uint64_t key = 0;
        double x0 = 0, y0 = 0, x1 = 0, y1 = 0;   // the cells' box
    };
    std::vector<HousePlan> housePlans;
    std::unordered_set<long long> house3dIds;
    std::shared_ptr<const lr::build3d::Config> house3dCfg;
    std::uint64_t house3dGen = 0;
    struct House3d {
        std::uint64_t key = 0, pending = 0;
        lr::build3d::House h;
        SDL_Texture* tex = nullptr;
        GpuMesh mesh;
        double tp = 0, c = 1, s = 0, pR = 0, pH = 0, dR = 0, dH = 0;
        float bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;   // the screen box with the camera at the origin
        int seen = 0;
        House3d() = default;
        House3d(const House3d&) = delete;
        House3d& operator=(const House3d&) = delete;
        ~House3d() { drop(); }
        void drop() {
            mesh.reset();
            if (tex) SDL_DestroyTexture(tex);
            tex = nullptr;
        }
    };
    std::unordered_map<long long, House3d> houses3d;
    HouseWorker houseWorker;
    int house3dFrame = 0;
    void loadHouses3d(const std::filesystem::path& dir) {
        const Json j = parseOr(readText(dir / "build3d.json"), Json::object());
        house3dCfg = j.is_object() && j.contains("styles") ? std::make_shared<const lr::build3d::Config>(lr::build3d::loadConfig(j)) : nullptr;
        ++house3dGen;
        solidsKey = 0;   // the plans again
    }
    bool houses3dOn() const {
        return house3dCfg && V3J.value("solids", Json::object()).value("houses3d", true) && !SDL_getenv("LR_2D_NO_HOUSE3D");
    }
    template <class IsOpen>
    void planHouses(const std::unordered_map<long long, std::vector<lr::build3d::EdgeIn>>& edges, const std::unordered_set<long long>& unbuilt, const IsOpen& isOpen) {
        housePlans.clear();
        house3dIds.clear();
        if (!houses3dOn()) return;
        std::unordered_map<long long, std::vector<std::pair<int, int>>> roofCells, roomCells;
        std::unordered_map<long long, int> topZ;
        std::set<std::tuple<long long, int, int>> seenRoof, seenRoom;
        std::unordered_set<long long> seenId;
        for (const auto& [k, c] : chunks) {
            for (const auto& r : arr(c.j, "roofs")) {
                const long long b = ident(r, "building");
                if (b < 0) continue;
                const int rx = int(std::floor(num(r, "x"))), ry = int(std::floor(num(r, "y"))), len = std::max(1, int(std::lround(num(r, "len"))));
                for (int dy = 0; dy < len; ++dy)
                    for (int dx = 0; dx < len; ++dx)
                        if (seenRoof.insert({b, rx + dx, ry + dy}).second) roofCells[b].push_back({rx + dx, ry + dy});
            }
            for (const auto& r : arr(c.j, "rooms")) {
                const long long b = ident(r, "building");
                if (b < 0 || !seenId.insert(ident(r, "id")).second) continue;
                const int z = int(num(r, "z"));
                topZ[b] = std::max(topZ[b], z);
                if (z != 0) continue;
                for (int y = int(num(r, "y0")); y < int(num(r, "y1")); ++y)
                    for (int x = int(num(r, "x0")); x < int(num(r, "x1")); ++x)
                        if (seenRoom.insert({b, x, y}).second) roomCells[b].push_back({x, y});
            }
        }
        for (auto& [b, cells] : roofCells) {
            const auto ei = edges.find(b);
            const auto ri = roomCells.find(b);
            if (unbuilt.count(b) || ei == edges.end() || ri == roomCells.end() || cells.empty()) continue;
            std::sort(cells.begin(), cells.end());   // the same plan whatever order the chunks came in
            HousePlan hp;
            hp.building = b;
            lr::build3d::Plan& p = hp.plan;
            p.walls = lr::build3d::wallsFromEdges(ei->second, ri->second);
            p.blocks = lr::build3d::blocksFromCells(cells);
            if (p.walls.empty() || p.blocks.empty()) continue;
            hp.x0 = hp.y0 = 1e18, hp.x1 = hp.y1 = -1e18;
            for (const auto& [x, y] : cells) hp.x0 = std::min(hp.x0, double(x)), hp.y0 = std::min(hp.y0, double(y)), hp.x1 = std::max(hp.x1, double(x + 1)), hp.y1 = std::max(hp.y1, double(y + 1));
            const std::string& set = setAt((hp.x0 + hp.x1) / 2, (hp.y0 + hp.y1) / 2);
            p.style = set.empty() ? std::string("default") : set;
            p.seed = hash2(int(b & 0xffff), int((b >> 16) & 0xffff), 242u);
            p.base = 1e18;   // the lowest ground under the house: the walls go into the slope, nothing hangs
            for (const auto& bk : p.blocks)
                for (const auto& [cx, cy] : {std::pair<double, double>{bk.x0, bk.y0}, {bk.x1, bk.y0}, {bk.x0, bk.y1}, {bk.x1, bk.y1}, {(bk.x0 + bk.x1) / 2, (bk.y0 + bk.y1) / 2}})
                    p.base = std::min(p.base, groundH(cx, cy));
            p.floors = std::clamp(topZ[b] + 1, 1, 3);
            p.open = isOpen(b);
            KeyMix m;
            m << house3dGen << std::uint64_t(p.seed) << std::uint64_t(p.floors) << std::uint64_t(p.open);
            m.d(p.base).str(p.style);
            for (const auto& w : p.walls) {
                m.d(w.ax).d(w.ay).d(w.bx).d(w.by) << std::uint64_t(std::int64_t(w.outer));
                m.str(w.material);
                for (const auto& o : w.openings) m.d(o.u).d(o.v) << std::uint64_t(o.kind);
            }
            for (const auto& bk : p.blocks) m.d(bk.x0).d(bk.y0).d(bk.x1).d(bk.y1);
            hp.key = m.k;
            house3dIds.insert(b);
            housePlans.push_back(std::move(hp));
        }
        for (WallBox& w : wallBoxes) w.house3d = w.building >= 0 && house3dIds.count(w.building) > 0;
    }
    // the finished houses from the thread: their pictures to textures
    void pumpHouses3d() {
        ++house3dFrame;
        for (auto& d : houseWorker.take()) {
            House3d& H = houses3d[d.building];
            if (d.key != H.pending) continue;   // a newer plan is on its way
            H.drop();
            H.h = std::move(d.house);
            H.key = d.key;
            H.tp = 0;   // the mesh anew
            const auto& A = H.h.atlas;
            if (A.w <= 0 || A.h <= 0) continue;
            H.tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, A.w, A.h);
            if (!H.tex) continue;
            SDL_SetTextureScaleMode(H.tex, SDL_SCALEMODE_NEAREST);
            SDL_UpdateTexture(H.tex, nullptr, A.rgba.data(), A.w * 4);
        }
        if (house3dFrame % 120 == 0)   // the houses long out of sight
            for (auto it = houses3d.begin(); it != houses3d.end();) it = house3dFrame - it->second.seen > 900 ? houses3d.erase(it) : std::next(it);
    }
    bool house3dShown(long long b) const {
        const auto it = houses3d.find(b);
        return it != houses3d.end() && it->second.tex;
    }
    void requestHouse3d(const HousePlan& hp) {
        House3d& H = houses3d[hp.building];
        H.seen = house3dFrame;
        if (H.key == hp.key || H.pending == hp.key || !house3dCfg) return;
        H.pending = hp.key;
        houseWorker.post(hp.building, hp.key, hp.plan, house3dCfg);
    }
    // a face's light: the sides' light round the turn, the slopes towards the sky's
    float house3dLight(const lr::build3d::Face& f) const {
        const double up = std::max(0.0, double(f.nz));
        const double side = sideLightAt(std::atan2(double(f.ny), double(f.nx)));
        return float(side * (1 - up) + 1.08 * up);
    }
    void house3dSmoke(const House3d& H) {
        if (!H.h.smoke) return;
        const Json CHs = buildDetails.value("chimney", Json::object());
        if (!CHs.value("smoke", true)) return;
        RoofSmoke sm;
        sm.on = true, sm.px = H.h.smokeX, sm.py = H.h.smokeY, sm.zt = H.h.smokeZ, sm.bh = std::uint32_t(H.key);
        sm.n = std::clamp(CHs.value("smoke_puffs", 5), 1, 12);
        sm.up = CHs.value("smoke_rise_m", 2.6);
        sm.c = hexc(CHs.value("smoke_colour", std::string("#e8e4dc")).c_str());
        drawRoofSmoke(sm);
    }
    // with the depth buffer: every house in sight as its mesh, before the drawables
    void drawHouses3dGpu() {
        const float ox = float(v3.cx - (v3.camX * v3.c - v3.camY * v3.s) * v3.tp);
        const float oy = float(v3.cy - ((v3.camX * v3.s + v3.camY * v3.c) * v3.pR - v3.camH * v3.pH) * v3.tp);
        const double od = -(v3.camX * v3.s + v3.camY * v3.c) * v3.dR - v3.camH * v3.dH;
        const float W0 = -float(tilePx()) * 4, H0 = -float(tilePx()) * 8, W1 = mapW() + float(tilePx()) * 4, H1 = mapH() + float(tilePx()) * 8;
        std::vector<House3d*> smoke;
        for (const HousePlan& hp : housePlans) {
            const auto it = houses3d.find(hp.building);
            if (it == houses3d.end() || !it->second.tex) continue;
            House3d& H = it->second;
            if (H.tp != v3.tp || H.c != v3.c || H.s != v3.s || H.pR != v3.pR || H.pH != v3.pH || H.dR != v3.dR || H.dH != v3.dH || !H.mesh.m) {
                H.mesh.reset();
                H.tp = v3.tp, H.c = v3.c, H.s = v3.s, H.pR = v3.pR, H.pH = v3.pH, H.dR = v3.dR, H.dH = v3.dH;
                std::vector<G2MeshVertex> mv;
                mv.reserve(H.h.triangles() * 3);
                H.bx0 = H.by0 = 1e30f, H.bx1 = H.by1 = -1e30f;
                for (const auto& f : H.h.faces) {
                    const float l = house3dLight(f);
                    for (const auto& v : f.tris) {
                        const float sx = float((v.x * v3.c - v.y * v3.s) * v3.tp), sy = float(((v.x * v3.s + v.y * v3.c) * v3.pR - v.z * v3.pH) * v3.tp);
                        const float d = float((v.x * v3.s + v.y * v3.c) * v3.dR + v.z * v3.dH);
                        mv.push_back({sx, sy, d, SDL_FColor{l, l, l, 1.0f}, v.u, v.v});
                        H.bx0 = std::min(H.bx0, sx), H.by0 = std::min(H.by0, sy), H.bx1 = std::max(H.bx1, sx), H.by1 = std::max(H.by1, sy);
                    }
                }
                if (!mv.empty()) H.mesh.m = g2_CreateMesh(ren, mv.data(), int(mv.size()));
            }
            if (!H.mesh.m || H.bx1 + ox < W0 || H.bx0 + ox > W1 || H.by1 + oy < H0 || H.by0 + oy > H1) continue;
            g2_DrawMesh(ren, H.mesh.m, H.tex, ox, oy, float(od), float(kDepthZ));
            smoke.push_back(&H);
        }
        for (House3d* H : smoke) house3dSmoke(*H);
        if (prof.on) prof.n["h3.plans"] += int(housePlans.size()), prof.n["h3.drawn"] += int(smoke.size());
    }
    // without the depth buffer (LR_2D_RENDER=sdl): the house's triangles far first, as one drawable
    void drawHouse3dSdl(const HousePlan& hp) {
        const auto it = houses3d.find(hp.building);
        if (it == houses3d.end() || !it->second.tex) return;
        const House3d& H = it->second;
        struct T {
            double d;
            SDL_Vertex v[3];
        };
        static std::vector<T> tris;
        static std::vector<SDL_Vertex> vb;
        tris.clear(), vb.clear();
        for (const auto& f : H.h.faces) {
            const float l = house3dLight(f);
            for (std::size_t k = 0; k + 2 < f.tris.size(); k += 3) {
                T t;
                t.d = 0;
                for (int m = 0; m < 3; ++m) {
                    const auto& v = f.tris[k + std::size_t(m)];
                    v3.project(v.x, v.y, v.z, t.v[m].position.x, t.v[m].position.y);
                    t.v[m].color = {l, l, l, 1.0f}, t.v[m].tex_coord = {v.u, v.v};
                    t.d += v3.depth(v.x, v.y, v.z) / 3;
                }
                tris.push_back(t);
            }
        }
        std::sort(tris.begin(), tris.end(), [](const T& a, const T& b) { return a.d < b.d; });
        for (const T& t : tris) vb.insert(vb.end(), t.v, t.v + 3);
        if (!vb.empty()) SDL_RenderGeometry(ren, H.tex, vb.data(), int(vb.size()), nullptr, 0);
        house3dSmoke(H);
    }
    // LR-184: a band of the grass: every tuft a quad whose top leans with the wind (a slow sway of its
    // own and the gusts that run over the field) and away from the feet of those who walk through
    void drawGrassBand(const GrassBand& gb) {
        const GrassCfg& c = grassCfg;
        static std::vector<SDL_Vertex> vb;
        static std::vector<int> ib;
        vb.clear(), ib.clear();
        float tw = 1, th = 1;
        SDL_GetTextureSize(grassTex, &tw, &th);
        const double t = nowMs() / 1000.0, dl = std::max(1e-6, std::hypot(c.dirX, c.dirY)), wxd = c.dirX / dl, wyd = c.dirY / dl;
        const float k = float(v3.tp / c.ppm);
        for (const GrassBand::At& a : gb.at) {
            const Chunk::Tuft& u = *a.t;
            const SDL_FRect& src = u.flower ? c.flowers[u.spr] : c.spr[u.spr];
            const double gust = noise2((u.x - wxd * t * c.gustSpeed) / c.gustScale, (u.y - wyd * t * c.gustSpeed) / c.gustScale, 1841u) - 0.35;
            const double lean = c.swayM * std::sin(t * 6.2832 * c.swayHz + u.ph) + c.gustM * std::max(0.0, gust) * 1.6;
            double ox = wxd * lean, oy = wyd * lean, hk = 1.0, dark = 0.0;
            const int fx = int(std::floor(u.x)), fy = int(std::floor(u.y));
            const int nx = fx - feetX0, ny = fy - feetY0;
            const bool nearFoot = !grassFeet.empty() && nx >= 0 && ny >= 0 && nx < feetW && ny < feetH && feetNear[std::size_t(ny) * std::size_t(feetW) + std::size_t(nx)];
            if (nearFoot)
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const auto f = grassFeet.find((long long)(fx + dx) * 100003LL + (fy + dy));
                        if (f == grassFeet.end()) continue;
                        for (const auto& [px, py] : f->second) {
                            const double ex = u.x - px, ey = u.y - py, d = std::hypot(ex, ey);
                            if (d >= c.bendR) continue;
                            const double p = 1.0 - d / c.bendR, inv = d > 1e-4 ? 1.0 / d : 0.0;
                            ox += ex * inv * c.bendPush * p, oy += ey * inv * c.bendPush * p;
                            hk = std::min(hk, 1.0 - c.bendSquash * p);
                        }
                    }
            if (grassMk > 0.01) {
                const double ex = u.x - grassMx, ey = u.y - grassMy, d = std::hypot(ex, ey);
                if (d < c.mouseR) {
                    double p = 1.0 - d / c.mouseR;
                    p = p * p * (3 - 2 * p) * grassMk;   // soft at the rim, flat in the middle
                    const double inv = d > 1e-4 ? 1.0 / d : 0.0;
                    ox += ex * inv * c.mousePush * p, oy += ey * inv * c.mousePush * p;
                    hk = std::min(hk, 1.0 - c.mouseSquash * p);
                    dark = p * 0.28;   // the parted blades lie in their neighbours' shade
                }
            }
            const double hm = src.h / c.ppm * hk;
            float tx, ty;
            v3.project(u.x + ox, u.y + oy, a.h + hm, tx, ty);
            tx = std::round(tx), ty = std::round(ty);
            const float bx = std::round(a.sx), by = std::round(a.sy), hw = src.w * k / 2;
            const float dk = float(1.0 - dark);
            const SDL_FColor col = u.flower ? SDL_FColor{dk, dk, dk, 1} : SDL_FColor{u.r * dk, u.g * dk, u.b * dk, 1.0f};
            const int v0 = int(vb.size());
            const float u0 = (src.x + 0.01f) / tw, u1 = (src.x + src.w - 0.01f) / tw, w0 = (src.y + 0.01f) / th, w1 = (src.y + src.h - 0.01f) / th;
            vb.push_back({{tx - hw, ty}, col, {u0, w0}});
            vb.push_back({{tx + hw, ty}, col, {u1, w0}});
            vb.push_back({{bx + hw, by}, col, {u1, w1}});
            vb.push_back({{bx - hw, by}, col, {u0, w1}});
            for (const int q : {0, 1, 2, 0, 2, 3}) ib.push_back(v0 + q);
        }
        if (!vb.empty()) SDL_RenderGeometry(ren, grassTex, vb.data(), int(vb.size()), ib.data(), int(ib.size()));
    }
    // LR-184: a post: three boxes in one colour, lit by their sides
    // LR-185: the light of a face whose normal turns to the angle a (world, 0 east, pi/2 south): the sides' light
    // (buildSideLight) carried round between them, so a round shaft runs from its lit side to its shaded one
    float sideLightAt(double a) const {
        static const int order[4] = {1, 0, 3, 2};                               // east, south, west, north round the turn
        double t = std::fmod(a, 6.2831853);
        if (t < 0) t += 6.2831853;
        const int q = int(t / 1.5707963) % 4;
        const double f = (t - q * 1.5707963) / 1.5707963;
        return float(buildSideLight[order[q]] * (1 - f) + buildSideLight[order[(q + 1) % 4]] * f);
    }
    // the nearest side (0 south, 1 east, 2 north, 3 west) of the angle a
    static int sideOfAngle(double a) {
        const int q = int(std::lround(a / 1.5707963)) & 3;   // 0 east, 1 south, 2 west, 3 north
        static const int to[4] = {1, 0, 3, 2};
        return to[q];
    }
    // LR-185: a column of the belt's order (build_mats.json columns): rings of faces round the post, the shaft
    // with its picture unrolled round it (fluted, painted, mosaic, timber), the base and the capital ring by ring
    bool drawColumnStyled(const WallBox& b) {
        const auto bs = buildSets.find(b.colSet);
        if (bs == buildSets.end() || !bs->second.col.on || !buildTex) return false;
        const BuildSet& set = bs->second;
        const BuildSet::Column& C = set.col;
        double tvx, tvy;
        v3.screenDirToWorld(0, 1, tvx, tvy);
        const double mx = (b.x0 + b.x1) / 2, my = (b.y0 + b.y1) / 2, r = (b.x1 - b.x0) / 2, H = b.top - b.base;
        double hb = 0, hc = 0;
        for (const auto& g : C.base) hb += g.h;
        for (const auto& g : C.cap) hc += g.h;
        if (hb + hc > H * 0.6) return false;
        const float ppm = float(buildPpm);
        // a frustum of n faces from z0 (radius ra) to z1 (radius rb); its picture by mat, its top as a polygon
        auto ring = [&](int n, double z0, double z1, double ra, double rb, int mat, float k, bool top) {
            const double off = n == 4 ? 0.7853982 : 0.0;   // a square post stands square to the walls
            const double dz = std::max(1e-3, z1 - z0), tilt = (ra - rb) / dz;   // > 0: the face looks up
            const double up = tilt / std::sqrt(1 + tilt * tilt);
            SDL_FRect pic = mat == 0 ? C.pic : mat == 1 ? C.trim : set.curbPic;
            const bool tex = mat != 3 && pic.w > 0;
            for (int i = 0; i < n; ++i) {
                const double a0 = off + 6.2831853 * i / n, a1 = off + 6.2831853 * (i + 1) / n, am = (a0 + a1) / 2;
                const double nx = std::cos(am), ny = std::sin(am);
                if (nx * tvx + ny * tvy <= 0.02) continue;
                float l = sideLightAt(am) * k;
                l = up > 0 ? float(l * (1 - up) + 1.14 * k * up) : float(l * (1 + 0.6 * up));
                const double q[4][3] = {{mx + std::cos(a0) * rb, my + std::sin(a0) * rb, b.base + z1}, {mx + std::cos(a1) * rb, my + std::sin(a1) * rb, b.base + z1},
                                        {mx + std::cos(a1) * ra, my + std::sin(a1) * ra, b.base + z0}, {mx + std::cos(a0) * ra, my + std::sin(a0) * ra, b.base + z0}};
                if (!tex) {
                    quad3(q, C.tops[3], nullptr, l * 0.92f);
                    continue;
                }
                SDL_FRect src = pic;
                if (mat == 0) {   // the shaft: the turn across, the rows from the capital down
                    src.x = pic.x + pic.w * float(i) / float(n), src.w = pic.w / float(n);
                    src.h = std::min(pic.h, float(dz) * ppm);
                } else if (mat == 1) {
                    src.x = pic.x + pic.w * float(i) / float(n), src.w = pic.w / float(n);
                } else {          // the curb's face rows, a piece of it round each face
                    src.x = pic.x + std::fmod(float(i) * 9.0f, std::max(1.0f, pic.w - 10.0f)), src.w = std::min(pic.w, float(std::hypot(std::cos(a1) - std::cos(a0), std::sin(a1) - std::sin(a0)) * ra) * ppm);
                    src.y = pic.y + 10, src.h = std::max(1.0f, pic.h - 10);
                }
                const Sprite sp{litTex(sideOfAngle(am)), src};
                quad3(q, ui::Colour(1, 1, 1, 1), &sp, l);
            }
            if (!top) return;
            SDL_Vertex v[24];
            int idx[66], ni = 0;
            const ui::Colour& tc = C.tops[mat];
            const float tk = 1.12f * k;
            for (int i = 0; i < n && i < 24; ++i) {
                const double a = off + 6.2831853 * i / n;
                v3.project(mx + std::cos(a) * rb, my + std::sin(a) * rb, b.base + z1, v[i].position.x, v[i].position.y);
                v[i].color = {tc.r * tk, tc.g * tk, tc.b * tk, 1.0f}, v[i].tex_coord = {0, 0};
                if (i >= 2) idx[ni++] = 0, idx[ni++] = i - 1, idx[ni++] = i;
            }
            SDL_RenderGeometry(ren, nullptr, v, std::min(n, 24), idx, ni);
        };
        const double sh[4][3] = {{mx - r * 2, my + r * 1.4, b.base}, {mx + r * 2, my + r * 1.4, b.base}, {mx + r * 2, my + r * 2.6, b.base}, {mx - r * 2, my + r * 2.6, b.base}};
        quad3(sh, ui::Colour(0, 0, 0, 0.18f), nullptr, 1.0f);
        double z = 0;
        for (std::size_t i = 0; i < C.base.size(); ++i) {
            const auto& g = C.base[i];
            ring(g.sides ? g.sides : C.sides, z, z + g.h, r * g.r0, r * g.r1, g.mat, float(g.k), true);
            z += g.h;
        }
        ring(C.sides, z, H - hc, r * C.r0, r * C.r1, 0, 1.0f, false);
        z = H - hc;
        for (std::size_t i = 0; i < C.cap.size(); ++i) {
            const auto& g = C.cap[i];
            ring(g.sides ? g.sides : C.sides, z, z + g.h, r * g.r0, r * g.r1, g.mat, float(g.k), true);
            z += g.h;
        }
        return true;
    }
    void drawColumn(const WallBox& b) {
        if (drawColumnStyled(b)) return;
        double tvx, tvy;
        v3.screenDirToWorld(0, 1, tvx, tvy);
        const double mx = (b.x0 + b.x1) / 2, my = (b.y0 + b.y1) / 2, r = (b.x1 - b.x0) / 2, H = b.top - b.base;
        auto box = [&](double hw, double h0, double h1, float k) {
            const double x0 = mx - hw, x1 = mx + hw, y0 = my - hw, y1 = my + hw;
            const double fc[4][6] = {{x0, y1, x1, y1, 0, 1}, {x1, y0, x0, y0, 0, -1}, {x1, y1, x1, y0, 1, 0}, {x0, y0, x0, y1, -1, 0}};
            static const int side[4] = {0, 2, 1, 3};
            for (int i = 0; i < 4; ++i) {
                if (fc[i][4] * tvx + fc[i][5] * tvy <= 0.02) continue;
                // the shaft is round to the eye: a lit strip, the body, a shaded strip
                const float ls[3] = {1.1f, 1.0f, 0.82f};
                for (int t = 0; t < 3; ++t) {
                    const double a = t / 3.0, c = (t + 1) / 3.0;
                    const double ax = fc[i][0] + (fc[i][2] - fc[i][0]) * a, ay = fc[i][1] + (fc[i][3] - fc[i][1]) * a;
                    const double bx = fc[i][0] + (fc[i][2] - fc[i][0]) * c, by = fc[i][1] + (fc[i][3] - fc[i][1]) * c;
                    const double q[4][3] = {{ax, ay, b.base + h1}, {bx, by, b.base + h1}, {bx, by, b.base + h0}, {ax, ay, b.base + h0}};
                    quad3(q, b.colC, nullptr, buildSideLight[side[i]] * ls[t] * k);
                }
            }
            const double t[4][3] = {{x0, y0, b.base + h1}, {x1, y0, b.base + h1}, {x1, y1, b.base + h1}, {x0, y1, b.base + h1}};
            quad3(t, b.colC, nullptr, 1.12f * k);
        };
        const double q2[4][3] = {{mx - r * 2, my + r * 1.4, b.base}, {mx + r * 2, my + r * 1.4, b.base}, {mx + r * 2, my + r * 2.6, b.base}, {mx - r * 2, my + r * 2.6, b.base}};
        quad3(q2, ui::Colour(0, 0, 0, 0.18f), nullptr, 1.0f);
        box(r * 1.45, 0, 0.14, 0.92f);
        box(r, 0.14, H - 0.2, 1.0f);
        box(r * 1.25, H - 0.2, H - 0.12, 0.9f);
        box(r * 1.6, H - 0.12, H, 1.0f);
    }
    // a quad of four world points (x, y, height) in one colour, or textured
    void quad3(const double p[4][3], const ui::Colour& c, const Sprite* sp = nullptr, float light = 1.0f) {
        SDL_Vertex v[4];
        float tw = 1, th = 1;
        if (sp && *sp) SDL_GetTextureSize(sp->tex, &tw, &th);
        for (int k = 0; k < 4; ++k) {
            v3.project(p[k][0], p[k][1], p[k][2], v[k].position.x, v[k].position.y);
            if (sp && *sp) {
                v[k].tex_coord = {(sp->src.x + ((k == 1 || k == 2) ? sp->src.w : 0)) / tw, (sp->src.y + (k >= 2 ? sp->src.h : 0)) / th};
                v[k].color = {light, light, light, c.a};
            } else {
                v[k].tex_coord = {0, 0};
                v[k].color = {c.r * light, c.g * light, c.b * light, c.a};
            }
        }
        static const int idx[6] = {0, 1, 2, 0, 2, 3};
        SDL_RenderGeometry(ren, sp && *sp ? sp->tex : nullptr, v, 4, idx, 6);
    }
    // LR-180: a wall piece built from the plan: its faces turned to the viewer carry the
    // material's panel (2 m of it along the wall, cut from the foot up when the wall is low),
    // a door or a window lies over the edge's middle, the top is the material's cut
    bool drawWallProc(const WallBox& b) {
        if (b.column) return drawColumn(b), true;
        if (!buildTex || b.mat < 0 || b.mat >= int(buildMats.size()) || !b.built) return false;
        const BuildMat& bm = buildMats[std::size_t(b.mat)];
        const SDL_FRect face = bm.faces[b.seed % bm.faces.size()];
        double tvx, tvy;
        v3.screenDirToWorld(0, 1, tvx, tvy);
        // the ends reach into the corner (half the thickness), so corners close without a step
        const double th = b.hz ? (b.y1 - b.y0) : (b.x1 - b.x0), ext = th / 2;
        const double x0 = b.x0 - (b.hz && b.first ? ext : 0), x1 = b.x1 + (b.hz && b.last ? ext : 0);
        const double y0 = b.y0 - (!b.hz && b.first ? ext : 0), y1 = b.y1 + (!b.hz && b.last ? ext : 0);
        const double H = b.top - b.base, ppm = buildPpm, texH = face.h / ppm;   // the panel's height in metres
        const double hShow = std::min(H, texH);
        struct Face {
            double ax, ay, bx, by, nx, ny;
            bool along;
            int side;   // 0 south, 1 east, 2 north, 3 west
        };
        const Face faces[4] = {{x0, y1, x1, y1, 0, 1, b.hz, 0}, {x1, y0, x0, y0, 0, -1, b.hz, 2}, {x1, y1, x1, y0, 1, 0, !b.hz, 1}, {x0, y0, x0, y1, -1, 0, !b.hz, 3}};
        for (const Face& f : faces) {
            // LR-185: an aged house's outer faces carry the panel time has worked on (the shaded sides the mossier one)
            const std::vector<SDL_FRect>& ag = f.side >= 2 && !bm.agedShade.empty() ? bm.agedShade : bm.aged;
            const bool old = b.aged && b.built && !ag.empty() && (!f.along || (f.nx + f.ny > 0) != b.flip) && ag[0].h == face.h;   // a wall's end lies in its neighbour's outer face
            const SDL_FRect fc = old ? ag[(b.seed >> 3) % ag.size()] : face;
            if (f.nx * tvx + f.ny * tvy <= 0.02) continue;
            const float light = buildSideLight[f.side];
            // a part of the face between the axis coordinates c0..c1 and the heights h0..h1 with the source rect
            auto part = [&](double c0, double c1, double h0, double h1, const SDL_FRect& src) {
                const bool alongX = std::abs(f.ny) > 0.5;
                const double lo = alongX ? std::min(f.ax, f.bx) : std::min(f.ay, f.by), hi = alongX ? std::max(f.ax, f.bx) : std::max(f.ay, f.by);
                c0 = std::max(c0, lo), c1 = std::min(c1, hi);
                if (c1 - c0 < 1e-6) return;
                const double px0 = alongX ? c0 : f.ax, py0 = alongX ? f.ay : c0, px1 = alongX ? c1 : f.ax, py1 = alongX ? f.ay : c1;
                const double q[4][3] = {{px0, py0, b.base + h1}, {px1, py1, b.base + h1}, {px1, py1, b.base + h0}, {px0, py0, b.base + h0}};
                const Sprite sp{litTex(f.side), src};
                quad3(q, ui::Colour(1, 1, 1, b.alpha), &sp, light);
            };
            const bool alongX = std::abs(f.ny) > 0.5;
            const double c0 = alongX ? std::min(f.ax, f.bx) : std::min(f.ay, f.by), c1 = alongX ? std::max(f.ax, f.bx) : std::max(f.ay, f.by);
            // the panel repeats every 2 m of the world: this piece's stretch of it
            const double wrap = fc.w / ppm;
            const double cu = c0 + (old ? double((b.seed >> 5) % 6) : 0.0);   // every aged house starts elsewhere along the long panel
            double u0 = (cu - std::floor(cu / wrap) * wrap) * ppm, u1 = u0 + (c1 - c0) * ppm;
            if (u1 > fc.w) u0 = std::max(0.0, u0 - (u1 - fc.w)), u1 = fc.w;
            part(c0, c1, 0, hShow, SDL_FRect{fc.x + float(u0), fc.y + fc.h - float(hShow * ppm), float(u1 - u0), float(hShow * ppm)});
            if (f.along && H >= texH - 0.2) {   // LR-181: the eave's shadow under the roof, the wall's foot darkening the ground
                const double es = buildDetails.value("eave_shade_m", 0.4), fs = buildDetails.value("foot_shade_m", 0.3);
                const float ea = float(buildDetails.value("eave_shade", 0.28)), fa = float(buildDetails.value("foot_shade", 0.2));
                const double q1[4][3] = {{f.ax, f.ay, b.base + H}, {f.bx, f.by, b.base + H}, {f.bx, f.by, b.base + H - es}, {f.ax, f.ay, b.base + H - es}};
                quad3(q1, ui::Colour(0, 0, 0, ea * b.alpha), nullptr, 1.0f);
                const double q2[4][3] = {{f.ax, f.ay, b.base}, {f.bx, f.by, b.base}, {f.bx + f.nx * fs, f.by + f.ny * fs, b.base}, {f.ax + f.nx * fs, f.ay + f.ny * fs, b.base}};
                quad3(q2, ui::Colour(0, 0, 0, fa * b.alpha), nullptr, 1.0f);
            }
            if (f.along && b.built && b.aged && b.kind != 1 && H >= texH - 0.2 && (f.nx + f.ny > 0) != b.flip) {   // LR-185: what time left on the outer face
                const int cell = int(std::floor((c0 + c1) / 2)), ri0 = alongX ? 0 : 7;
                for (std::size_t ri = 0; ri < decalWalls.size(); ++ri) {
                    const DecalRule& dr = decalWalls[ri];
                    if (b.kind == 2 && dr.at != 0) continue;   // a window keeps its wall clean above the foot
                    const std::uint32_t hs = hash2(cell * 4 + f.side, int(b.seed & 0x7fff) + int(ri) * 131 + ri0, 1851u);
                    if (double(hs & 0xffff) / 65535.0 >= dr.chance + (f.side >= 2 ? dr.north : 0.0)) continue;
                    const SDL_FRect pic = dr.pics[(hs >> 16) % dr.pics.size()];
                    const double w = pic.w / decalPpm, h = std::min(H, pic.h / decalPpm);
                    if (w > c1 - c0 + 1e-6) continue;
                    const double a0 = c0 + (c1 - c0 - w) * double((hs >> 20) & 0xff) / 255.0;
                    const double h0 = dr.at == 0 ? std::min(dr.lift, H - h) : dr.at == 1 ? std::max(0.0, H - h - dr.lift) : 0.4 + std::max(0.0, H - 0.9 - h) * double((hs >> 24) & 0xff) / 255.0;
                    const double px0 = alongX ? a0 : f.ax, py0 = alongX ? f.ay : a0, px1 = alongX ? a0 + w : f.ax, py1 = alongX ? f.ay : a0 + w;
                    const double q[4][3] = {{px0, py0, b.base + h0 + h}, {px1, py1, b.base + h0 + h}, {px1, py1, b.base + h0}, {px0, py0, b.base + h0}};
                    const float hp = float(h * decalPpm);
                    // the foot's decals keep their lower rows, the eave's their upper ones
                    const Sprite sp{decalTex, SDL_FRect{pic.x, dr.at == 0 ? pic.y + pic.h - hp : pic.y, pic.w, hp}};
                    quad3(q, ui::Colour(1, 1, 1, dr.alpha * b.alpha), &sp, std::min(1.0f, light + 0.1f));
                }
            }
            if (f.along && bm.post.w > 0) {   // LR-181: the corner post / quoins at the wall's ends
                const double pw = bm.post.w / ppm;
                const SDL_FRect ps{bm.post.x, bm.post.y + bm.post.h - float(hShow * ppm), bm.post.w, float(hShow * ppm)};
                if (b.first) part(c0, c0 + pw, 0, hShow, ps);
                if (b.last) part(c1 - pw, c1, 0, hShow, SDL_FRect{ps.x + ps.w, ps.y, -ps.w, ps.h});
            }
            if (!f.along || b.kind == 0) continue;
            BuildOpening o = b.kind == 1 ? buildDoor : ((b.seed >> 8) % 1000 < buildPlainShare * 1000 ? buildWindowPlain : buildWindow);
            if (const SDL_FRect& own = b.kind == 1 ? bm.door : bm.window; own.w > 0) o.src = own, o.w = own.w / ppm, o.h = own.h / ppm, o.ok = true;   // LR-182
            if (!o.ok || H < o.sill + 0.3) continue;
            // the opening over the edge's middle: this piece shows its share of it
            const double w = std::min(o.w, b.edgeLen), oc0 = b.edgeMid - w / 2, oc1 = b.edgeMid + w / 2;
            const double a0 = std::max(c0, oc0), a1 = std::min(c1, oc1);
            if (a1 - a0 < 1e-6) continue;
            const double top = std::min(H, o.sill + o.h), shown = (top - o.sill) / o.h;
            const double su0 = (a0 - oc0) / w * o.src.w, su1 = (a1 - oc0) / w * o.src.w;
            part(a0, a1, o.sill, top, SDL_FRect{o.src.x + float(su0), o.src.y + o.src.h * float(1.0 - shown), float(su1 - su0), o.src.h * float(shown)});
        }
        const double t[4][3] = {{x0, y0, b.top}, {x1, y0, b.top}, {x1, y1, b.top}, {x0, y1, b.top}};
        quad3(t, bm.top.withAlpha(b.alpha), nullptr, H < texH - 0.2 ? 0.75f : 1.0f);
        return true;
    }
    // a wall piece: the side faces turned to the viewer, then its top; a door's leaf, a window's pane on the faces
    // LR-181: a chimney's smoke (live: drawn every frame, also over a recorded roof)
    struct RoofSmoke {
        bool on = false;
        double px = 0, py = 0, zt = 0, up = 0;
        int n = 0;
        ui::Colour c{};
        std::uint32_t bh = 0;
    };
    RoofSmoke* roofSmokeOut = nullptr;   // set: drawRoofSolid hands the smoke here instead of drawing it
    void drawRoofSmoke(const RoofSmoke& sm) {
        if (!sm.on) return;
        const double now = double(SDL_GetTicks()) / 1000.0;
        for (int k = 0; k < sm.n; ++k) {
            const double ph = std::fmod(now * 0.22 + double(k) / sm.n + double(sm.bh & 0xff) / 255.0, 1.0);
            float sx, sy;
            v3.project(sm.px, sm.py, sm.zt + 0.15 + sm.up * ph, sx, sy);
            const float u = float(scale()), sz = std::round(2.0f + 5.0f * float(ph)) * u;
            const float dx = std::round(float(std::sin(ph * 5.0 + k * 1.7) * 2.0 + ph * 6.0)) * u;
            SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColorFloat(ren, sm.c.r, sm.c.g, sm.c.b, float((1.0 - ph) * 0.55));
            const SDL_FRect pr{std::round(sx + dx - sz / 2), std::round(sy - sz / 2), sz, sz};
            SDL_RenderFillRect(ren, &pr);
        }
    }
    // LR-194 step 4: the walls and roofs drawn once and kept on the GPU (gpu2d recordings): a frame only shifts
    // them with the camera, until they or the view change (LR_2D_NO_GPU_SOLIDS=1: built every frame as before)
    struct RecSlot {
        G2Rec* rec = nullptr;
        std::uint64_t key = 0;
        bool none = false;    // could not be kept with this key: draw it as before
        double ox = 0, oy = 0;
        int seen = 0;
        RoofSmoke smoke;
        RecSlot() = default;
        RecSlot(const RecSlot&) = delete;
        RecSlot& operator=(const RecSlot&) = delete;
        RecSlot(RecSlot&& o) noexcept : rec(o.rec), key(o.key), none(o.none), ox(o.ox), oy(o.oy), seen(o.seen), smoke(o.smoke) { o.rec = nullptr; }
        ~RecSlot() { reset(); }
        void reset() {
            if (rec) g2_DestroyRecord(rec);
            rec = nullptr, none = false;
        }
    };
    std::unordered_map<std::uint64_t, RecSlot> recSlots;
    int recFrame = 0;
    std::uint64_t recView = 0;   // this frame's view (the projection, the data): a key part of every recording
    struct KeyMix {
        std::uint64_t k = 1469598103934665603ull;
        KeyMix& operator<<(std::uint64_t v) { k = (k ^ v) * 1099511628211ull; k ^= k >> 29; return *this; }
        KeyMix& d(double v) { std::uint64_t u; std::memcpy(&u, &v, sizeof u); return *this << u; }
        KeyMix& str(const std::string& v) { return *this << std::hash<std::string>{}(v); }
    };
    bool recOn() const { return gpuDepth() && !SDL_getenv("LR_2D_NO_GPU_SOLIDS"); }
    void recBeginFrame() {
        ++recFrame;
        KeyMix m;
        m.d(v3.tp).d(v3.c).d(v3.s).d(v3.pR).d(v3.pH).d(v3.dR).d(v3.dH).d(v3.vk) << dataGen << std::uint64_t(W) << std::uint64_t(H);
        recView = m.k;
        if (recFrame % 120 == 0)
            for (auto it = recSlots.begin(); it != recSlots.end();) it = recFrame - it->second.seen > 240 ? recSlots.erase(it) : std::next(it);
    }
    template <class F>
    RecSlot* drawRecorded(std::uint64_t id, std::uint64_t key, F&& draw) {
        if (!recOn()) {
            draw();
            return nullptr;
        }
        // the world's origin on the screen: a still thing's vertices move with it
        const double ox = v3.cx - (v3.camX * v3.c - v3.camY * v3.s) * v3.tp, oy = v3.cy - ((v3.camX * v3.s + v3.camY * v3.c) * v3.pR - v3.camH * v3.pH) * v3.tp;
        key = (KeyMix() << key << recView).k;
        RecSlot& sl = recSlots[id];
        sl.seen = recFrame;
        if (sl.key == key && sl.rec && g2_DrawRecord(ren, sl.rec, float(ox - sl.ox), float(oy - sl.oy))) return &sl;
        if (sl.key == key && sl.none) {
            draw();
            return &sl;
        }
        sl.reset();
        sl.key = key, sl.ox = ox, sl.oy = oy, sl.smoke = RoofSmoke{};
        const bool rec = g2_BeginRecord(ren);
        draw();
        if (rec) sl.rec = g2_EndRecord(ren);
        sl.none = !sl.rec;
        return &sl;
    }
    void drawWallCached(const WallBox& b) {
        KeyMix m;
        m.d(b.x0).d(b.y0).d(b.x1).d(b.y1).d(b.base) << std::uint64_t(b.kind) << std::uint64_t(b.hz) << std::uint64_t(b.flip);
        const std::uint64_t id = m.k;
        m.d(b.top) << std::uint64_t(b.a) << std::uint64_t(b.b) << std::uint64_t(b.full) << std::uint64_t(std::int64_t(b.mat)) << b.seed;
        m.d(b.edgeMid).d(b.edgeLen).d(b.alpha) << std::uint64_t(b.built) << std::uint64_t(b.first) << std::uint64_t(b.last) << std::uint64_t(b.aged)
                                               << std::uint64_t(b.column);
        m.d(b.colC.r).d(b.colC.g).d(b.colC.b).d(b.colC.a).str(b.colSet).str(b.material ? b.material : "");
        drawRecorded(id, m.k, [&] { drawWallBox(b); });
    }
    void drawRoofCached(const RoofSolid& r) {
        KeyMix m;
        m << std::uint64_t(r.building) << 7u;
        m.d(r.x0).d(r.y0);
        const std::uint64_t id = m.k;
        m.d(r.x1).d(r.y1).d(r.base) << std::uint64_t(r.gable) << std::uint64_t(std::int64_t(r.wallMat)) << std::uint64_t(aged(r.building));
        m.str(r.cover);
        for (const auto& [cx, cy] : r.cells) m << std::uint64_t(std::uint32_t(cx)) << std::uint64_t(std::uint32_t(cy));
        RoofSmoke sm;
        bool fresh = false;
        RecSlot* sl = drawRecorded(id, m.k, [&] {
            fresh = true;
            roofSmokeOut = &sm;
            drawRoofSolid(r);
            roofSmokeOut = nullptr;
        });
        if (sl && fresh) sl->smoke = sm;
        drawRoofSmoke(sl ? sl->smoke : sm);
    }
    void drawWallBox(const WallBox& b) {
        const bool modules = V3J.value("solids", Json::object()).value("wall_style", std::string("procedural")) == "modules";
        if (!modules && drawWallProc(b)) return;   // LR-180
        if (b.full && modules) {   // LR-179: the module's billboard; in a turn the two nearest views cross-fade
            const WallView *w0 = nullptr, *w1 = nullptr;
            float blend = 0;
            if (wallViews(b.material, b.kind, b.hz, b.flip, w0, w1, blend)) {
                float sx, sy;
                v3.project((b.x0 + b.x1) / 2, (b.y0 + b.y1) / 2, b.base, sx, sy);
                const float k = float(scale());
                auto put = [&](const WallView* wv, float alpha) {
                    const SDL_FRect dst{std::round(sx - wv->ax * k), std::round(sy - wv->ay * k), wv->src.w * k, wv->src.h * k};
                    SDL_SetTextureAlphaModFloat(wallsTex, alpha);
                    SDL_RenderTexture(ren, wallsTex, &wv->src, &dst);
                };
                put(w0, b.alpha);
                if (blend > 0) put(w1, b.alpha * blend);
                SDL_SetTextureAlphaModFloat(wallsTex, 1.0f);
                return;
            }
        }
        double tvx, tvy;   // towards the viewer, in the world
        v3.screenDirToWorld(0, 1, tvx, tvy);
        const ui::Colour ca = col(sprites.colour(b.a), b.alpha), cb = col(sprites.colour(b.b), b.alpha), out = kOut.withAlpha(b.alpha);
        struct Face {
            double ax, ay, bx, by, nx, ny;
            bool along;   // a long face of the wall (not its end)
        };
        const Face faces[4] = {{b.x0, b.y1, b.x1, b.y1, 0, 1, b.hz}, {b.x1, b.y0, b.x0, b.y0, 0, -1, b.hz},
                               {b.x1, b.y1, b.x1, b.y0, 1, 0, !b.hz}, {b.x0, b.y0, b.x0, b.y1, -1, 0, !b.hz}};
        const double H = b.top - b.base;
        for (const Face& f : faces) {
            const double facing = f.nx * tvx + f.ny * tvy;
            if (facing <= 0.02) continue;
            const float light = float(v3.shade(f.nx, f.ny, 0.35));
            auto band = [&](double t0, double t1, double h0, double h1, const ui::Colour& c) {   // a part of the face: along t, up h (0..1)
                const double x0 = f.ax + (f.bx - f.ax) * t0, y0 = f.ay + (f.by - f.ay) * t0, x1 = f.ax + (f.bx - f.ax) * t1, y1 = f.ay + (f.by - f.ay) * t1;
                const double q[4][3] = {{x0, y0, b.base + H * h1}, {x1, y1, b.base + H * h1}, {x1, y1, b.base + H * h0}, {x0, y0, b.base + H * h0}};
                quad3(q, c, nullptr, light);
            };
            band(0, 1, 0, 1, ca);
            if (!f.along) continue;
            const double px = 1.0 / (T * std::max(0.3, H));   // an art pixel as a share of the height
            // courses: a darker line every half metre, the foot in shadow
            for (double hm = 0.5; hm < H - 0.2; hm += 0.5) band(0, 1, hm / H, hm / H + px, cb);
            band(0, 1, 0, 2 * px, cb);
            if (b.kind == 1 && H > 1.2) {   // the door's leaf with its frame and handle
                const double top = std::min(0.92, 2.0 / H);
                band(0.14, 0.86, 0, top + px, out);
                band(0.2, 0.8, 0, top, col(sprites.colour('n'), b.alpha));
                band(0.48, 0.52, 0, top, col(sprites.colour('N'), b.alpha));
                band(0.6, 0.66, top * 0.45, top * 0.45 + 2 * px, col(sprites.colour('t'), b.alpha));
            } else if (b.kind == 1) band(0.2, 0.8, 0, 1, col(sprites.colour('n'), b.alpha));
            else if (b.kind == 2 && H > 1.2) {   // the window: a frame, a pane, a cross
                const double lo = 1.0 / H, hi = std::min(0.9, 1.8 / H);
                band(0.22, 0.78, lo - px, hi + px, out);
                band(0.27, 0.73, lo, hi, col(sprites.colour('U'), b.alpha));
                band(0.49, 0.51, lo, hi, out);
                band(0.27, 0.73, (lo + hi) / 2 - px / 2, (lo + hi) / 2 + px / 2, out);
            }
        }
        const double t[4][3] = {{b.x0, b.y0, b.top}, {b.x1, b.y0, b.top}, {b.x1, b.y1, b.top}, {b.x0, b.y1, b.top}};
        quad3(t, cb, nullptr, 0.8f);
    }
    // a roof over the building's cells, whatever their outline, on a half-metre grid: a
    // corner's height is its distance into the roof (the largest square of roof round it)
    // times the slope, so slopes, ridges, hips and valleys follow the plan (an L, a T, a
    // yard). LR-180: a rectangular building may carry a gable roof (the distance counts
    // across the ridge only; the ends are closed with the walls' material); the covering
    // is a 2 m texture of build_mats.json, its rows along the eave of each slope
    void drawRoofSolid(const RoofSolid& r) {
        const Json S = V3J.value("solids", Json::object());
        const double slope = S.value("roof_slope", 0.7), eave = S.value("roof_eave_m", 0.35), maxRise = S.value("roof_rise_max_m", 4.0);
        Sprite tile = sprite("tl_roof");
        bool atlasTile = false;
        std::string coverPic = r.cover;
        if (const auto bc = buildCovers.find(r.cover); bc != buildCovers.end() && !bc->second.aged.empty() && aged(r.building))
            coverPic = bc->second.aged[hash2(int(r.building & 0xffff), 7, 1861u) % bc->second.aged.size()];
        if (const auto bs = buildSprites.find(coverPic); buildTex && bs != buildSprites.end()) tile = Sprite{buildTex, bs->second}, atlasTile = true;
        else if (const auto wt = wallTex.find(S.value("roof_texture", std::string("roof_tile"))); wallsTex && wt != wallTex.end()) tile = Sprite{wallsTex, wt->second}, atlasTile = true;
        const int X0 = int(std::floor(r.x0)), Y0 = int(std::floor(r.y0)), W1 = std::max(1, int(std::ceil(r.x1)) - X0), H1 = std::max(1, int(std::ceil(r.y1)) - Y0);
        const int W = W1 * 2, H = H1 * 2;   // half-metre cells
        std::vector<char> in(std::size_t(W) * std::size_t(H), 0);
        std::size_t count = 0;
        for (const auto& [cx, cy] : r.cells)
            if (cx >= X0 && cy >= Y0 && cx < X0 + W1 && cy < Y0 + H1) {
                ++count;
                for (int dy = 0; dy < 2; ++dy)
                    for (int dx = 0; dx < 2; ++dx) in[std::size_t((cy - Y0) * 2 + dy) * W + (cx - X0) * 2 + dx] = 1;
            }
        auto roofed = [&](int x, int y) { return x >= 0 && y >= 0 && x < W && y < H && in[std::size_t(y) * W + x]; };
        const int gable = count == std::size_t(W1) * std::size_t(H1) ? r.gable : 0;   // a gable roof only over a plain rectangle
        // a corner (i, j) of the grid: its depth into the roof and where its vertex stands
        struct Corner {
            double x = 0, y = 0, h = 0;
        };
        std::vector<Corner> cor(std::size_t(W + 1) * std::size_t(H + 1));
        for (int j = 0; j <= H; ++j)
            for (int i = 0; i <= W; ++i) {
                int d = 0;
                if (gable == 1) d = std::min(j, H - j);
                else if (gable == 2) d = std::min(i, W - i);
                else
                    for (;; ++d) {
                        bool all = true;
                        for (int y = j - d - 1; y <= j + d && all; ++y)
                            for (int x = i - d - 1; x <= i + d && all; ++x) all = roofed(x, y);
                        if (!all) break;
                    }
                Corner& c = cor[std::size_t(j) * (W + 1) + i];
                c.x = X0 + i * 0.5, c.y = Y0 + j * 0.5;
                c.h = r.base - 0.15 + std::min(maxRise, slope * d * 0.5);
                const bool a = roofed(i - 1, j - 1), b2 = roofed(i, j - 1), c2 = roofed(i - 1, j), e = roofed(i, j);
                const int n = int(a) + int(b2) + int(c2) + int(e);
                if (n < 4) {   // on the outline: out to the eave, away from the roof's cells round it
                    const int ox = ((a || c2) ? 0 : -1) + ((b2 || e) ? 0 : 1);
                    const int oy = ((a || b2) ? 0 : -1) + ((c2 || e) ? 0 : 1);
                    // a side of the outline moves straight out; an outer corner out both ways; an inner corner stays
                    if (n == 1) c.x += eave * (a || c2 ? 1 : -1), c.y += eave * (a || b2 ? 1 : -1);
                    else if (n == 2) c.x += eave * ox, c.y += eave * oy;
                    if (n <= 2 && d == 0) c.h -= slope * eave;   // an eave hangs lower; a gable's verge keeps the slope's line
                }
            }
        auto C = [&](int i, int j) -> const Corner& { return cor[std::size_t(j) * (W + 1) + i]; };
        double tvx, tvy;
        v3.screenDirToWorld(0, 1, tvx, tvy);
        // the gable ends turned to the viewer: the wall goes on up to the roof's line
        if (gable && buildTex && r.wallMat >= 0 && r.wallMat < int(buildMats.size())) {
            const BuildMat& bm = buildMats[std::size_t(r.wallMat)];
            const SDL_FRect face = bm.gable.w > 0 ? bm.gable : bm.faces[std::size_t(r.building & 0x7fff) % bm.faces.size()];
            float tw = 1, th = 1;
            SDL_GetTextureSize(buildTex, &tw, &th);
            const int n = gable == 1 ? H : W;   // the end's width in half-metres
            for (int end = 0; end < 2; ++end) {
                const double ox = gable == 1 ? (end ? 1 : -1) : 0, oy = gable == 2 ? (end ? 1 : -1) : 0;
                if (ox * tvx + oy * tvy <= 0.02) continue;
                const float light = buildSideLight[gable == 2 ? (end ? 0 : 2) : (end ? 1 : 3)];
                for (int k = 0; k < n; ++k) {
                    const double t0 = k * 0.5, t1 = t0 + 0.5;
                    const double h0 = std::min(maxRise, slope * std::min(k, n - k) * 0.5), h1 = std::min(maxRise, slope * std::min(k + 1, n - k - 1) * 0.5);
                    const double wx0 = gable == 1 ? (end ? X0 + W1 : X0) : X0 + t0, wy0 = gable == 1 ? Y0 + t0 : (end ? Y0 + H1 : Y0);
                    const double wx1 = gable == 1 ? wx0 : X0 + t1, wy1 = gable == 1 ? Y0 + t1 : wy0;
                    const double zb = r.base - 0.2;
                    // the panel repeats every 2 m; its middle rows (above the plinth, below the eave's shadow) go up the gable
                    const double c0 = gable == 1 ? wy0 : wx0;
                    const double u0 = (c0 - std::floor(c0 / 2.0) * 2.0) * buildPpm, u1 = u0 + buildPpm / 2;
                    const double vFoot = face.h - 12.0 * buildPpm / 16.0;
                    auto vOf = [&](double h) {   // up the panel and back down, so the rows never jump
                        const double R = vFoot - 6.0 * buildPpm / 16.0;
                        double t = std::fmod(h * buildPpm, 2 * R);
                        if (t > R) t = 2 * R - t;
                        return face.y + float(vFoot - t);
                    };
                    const double pts[4][3] = {{wx0, wy0, zb + 0.2 + h0}, {wx1, wy1, zb + 0.2 + h1}, {wx1, wy1, zb}, {wx0, wy0, zb}};
                    const float us[4] = {face.x + float(u0), face.x + float(u1), face.x + float(u1), face.x + float(u0)};
                    const float vs[4] = {vOf(h0 + 0.2), vOf(h1 + 0.2), vOf(0), vOf(0)};
                    SDL_Vertex v[4];
                    for (int q = 0; q < 4; ++q) {
                        v3.project(pts[q][0], pts[q][1], pts[q][2], v[q].position.x, v[q].position.y);
                        v[q].tex_coord = {us[q] / tw, vs[q] / th};
                        v[q].color = {light, light, light, 1.0f};
                    }
                    static const int idx[6] = {0, 1, 2, 0, 2, 3};
                    SDL_RenderGeometry(ren, buildTex, v, 4, idx, 6);
                }
            }
        }
        struct Cell {
            double depth;
            int x, y;
        };
        std::vector<Cell> cells;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
                if (roofed(x, y)) {
                    const double hm = (C(x, y).h + C(x + 1, y).h + C(x, y + 1).h + C(x + 1, y + 1).h) / 4;
                    cells.push_back({v3.depth(X0 + x * 0.5 + 0.25, Y0 + y * 0.5 + 0.25, hm), x, y});
                }
        std::sort(cells.begin(), cells.end(), [](const Cell& a, const Cell& b) { return a.depth < b.depth; });
        const auto bcIt = buildCovers.find(r.cover);
        const BuildCover cover = bcIt != buildCovers.end() ? bcIt->second : BuildCover{};
        const ui::Colour fascia = bcIt != buildCovers.end() ? cover.fascia : col(sprites.colour('C'));
        const float edgePx = float(buildDetails.value("edge_px", 0.0));
        const double backShade = buildDetails.value("back_shade", 1.0);
        const double fasciaM = buildDetails.value("fascia_m", 0.2);
        const std::uint32_t bh = hash2(int(r.building & 0xffff), int((r.building >> 16) & 0xffff), 1811u);
        const float tint = 1.0f + float(buildDetails.value("tint", 0.0)) * (float(bh & 0xff) / 127.5f - 1.0f);   // LR-181: every house's roof a touch lighter or darker
        float tw = 1, th = 1;
        SDL_GetTextureSize(tile.tex, &tw, &th);
        // LR-185: the slope a little darker at the eave and lighter at the ridge
        double hTop = r.base;
        for (const Corner& q : cor) hTop = std::max(hTop, q.h);
        const double hLow = r.base - 0.15, gradK = buildDetails.value("slope_grade", 0.0);
        auto grade = [&](double h) { return float(1.0 + gradK * (std::clamp((h - hLow) / std::max(0.5, hTop - hLow), 0.0, 1.0) - 0.55)); };
        auto tone = [](const ui::Colour& c, float k) { return ui::Colour{std::min(1.0f, c.r * k), std::min(1.0f, c.g * k), std::min(1.0f, c.b * k), c.a}; };
        const ui::Colour board = tone(fascia, float(buildDetails.value("verge_board", 1.0))), lip = tone(cover.ridge, 0.92f), under = tone(fascia, 0.55f);
        struct Seg {
            double x0, y0, h0, x1, y1, h1;
            float px;
            ui::Colour c;
        };
        std::vector<Seg> lines;   // the edges' lines, drawn over the whole covering
        const bool roofAged = aged(r.building) && !decalRoofs.empty();
        for (const Cell& c : cells) {
            const Corner &c00 = C(c.x, c.y), &c10 = C(c.x + 1, c.y), &c11 = C(c.x + 1, c.y + 1), &c01 = C(c.x, c.y + 1);
            // two triangles split along the diagonal that climbs most (a hip or a valley
            // runs along it), each lit by its own slope and carrying the covering's rows
            // along its own eave
            {
                const Corner* cs[4] = {&c00, &c10, &c11, &c01};
                const int gi[4] = {c.x, c.x + 1, c.x + 1, c.x}, gj[4] = {c.y, c.y, c.y + 1, c.y + 1};
                const bool main = std::abs(c00.h - c11.h) >= std::abs(c10.h - c01.h);
                const int tri[2][3] = {{main ? 0 : 1, main ? 1 : 2, main ? 2 : 3}, {main ? 0 : 1, main ? 2 : 3, main ? 3 : 0}};
                SDL_Vertex v[6];
                int triSide[2] = {0, 0};
                for (int t = 0; t < 2; ++t) {
                    const Corner &p0 = *cs[tri[t][0]], &p1 = *cs[tri[t][1]], &p2 = *cs[tri[t][2]];
                    const double ax = gi[tri[t][1]] - gi[tri[t][0]], ay = gj[tri[t][1]] - gj[tri[t][0]], az = (p1.h - p0.h) * 2 * v3.vk, bx = gi[tri[t][2]] - gi[tri[t][0]], by = gj[tri[t][2]] - gj[tri[t][0]], bz = (p2.h - p0.h) * 2 * v3.vk;
                    double nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx;
                    if (nz < 0) nx = -nx, ny = -ny, nz = -nz;
                    // LR-185: a slope that falls away from the viewer is seen from behind its ridge: darker, so the turn reads
                    const double away = -(nx * tvx + ny * tvy) / std::max(1e-9, std::sqrt(nx * nx + ny * ny + nz * nz));
                    const float l = float(std::clamp((0.5 + 0.55 * v3.shade(nx, ny, nz)) * tint * (away > 0.05 ? backShade : 1.0), 0.0, 1.0));   // softer than the ground: a roof keeps its colour in the shade
                    // the slope runs down along (nx, ny): the texture's rows lie across it
                    const bool alongY = std::abs(ny) >= std::abs(nx);
                    const int sgn = (alongY ? ny : nx) >= 0 ? 1 : -1;
                    triSide[t] = alongY ? (sgn > 0 ? 0 : 2) : (sgn > 0 ? 1 : 3);
                    int amin = 1 << 30, smin = 1 << 30;
                    for (int q = 0; q < 4; ++q) amin = std::min(amin, alongY ? gi[q] : gj[q]), smin = std::min(smin, sgn * (alongY ? gj[q] : gi[q]));
                    const int aper = std::max(4, int(std::lround(tile.src.w / (buildPpm / 2))));   // half-metres in the covering's run along the eave
                    const int abase = ((amin % aper) + aper) % aper;
                    // the rows' spacing on the screen, so a texel of the covering stays an art pixel on any slope
                    const double per = atlasTile ? tile.src.h / 2 : tile.src.w;   // the covering's period down the slope, texels (it lies twice down the sprite)
                    double rowPx = buildPpm / 2;              // texels per half-metre down the slope
                    {
                        const double gl = std::hypot(nx, ny), dz = gl > 1e-9 ? -gl / std::max(1e-9, nz) / v3.vk : 0;   // the fall per metre down the slope
                        const double ddx = alongY ? 0 : sgn, ddy = alongY ? sgn : 0, eex = alongY ? 1 : 0, eey = alongY ? 0 : 1;
                        float o0x, o0y, o1x, o1y, o2x, o2y;
                        v3.project(0, 0, 0, o0x, o0y), v3.project(ddx, ddy, dz, o1x, o1y), v3.project(eex, eey, 0, o2x, o2y);
                        const double ex = o2x - o0x, ey = o2y - o0y, sx = o1x - o0x, sy = o1y - o0y, el = std::hypot(ex, ey);
                        if (el > 1e-6) rowPx = std::clamp(std::abs(ex * sy - ey * sx) / el / v3.tp, 0.25, 2.5) * buildPpm / 2;
                    }
                    const double sbase = std::fmod(std::fmod(smin * rowPx, per) + per, per);
                    for (int m = 0; m < 3; ++m) {
                        const int q = tri[t][m];
                        SDL_Vertex& o = v[t * 3 + m];
                        v3.project(cs[q]->x, cs[q]->y, cs[q]->h, o.position.x, o.position.y);
                        if (atlasTile) {
                            const double ua = (abase + (alongY ? gi[q] : gj[q]) - amin) / double(aper), us = sbase + (sgn * (alongY ? gj[q] : gi[q]) - smin) * rowPx;
                            o.tex_coord = {(tile.src.x + 0.02f + float(ua) * (tile.src.w - 0.04f)) / tw, (tile.src.y + float(std::clamp(us, 0.02, double(tile.src.h) - 0.02))) / th};
                        } else {
                            o.tex_coord = {(tile.src.x + ((q == 1 || q == 2) ? tile.src.w : 0)) / tw, (tile.src.y + (q >= 2 ? tile.src.h : 0)) / th};
                        }
                        const float lg = std::min(1.0f, l * grade(cs[q]->h));
                        o.color = {lg, lg, lg, 1.0f};
                    }
                }
                {   // LR-184: the same a pixel lower first, so no hairline shows between the cells
                    SDL_Vertex u[6];
                    for (int m = 0; m < 6; ++m) u[m] = v[m], u[m].position.y += 1.0f;
                    SDL_RenderGeometry(ren, tile.tex, u, 6, nullptr, 0);
                }
                if (atlasTile && tile.tex == buildTex && buildLit[0]) {   // LR-185: each slope lit by the covering's own relief
                    SDL_RenderGeometry(ren, litTex(4 + triSide[0]), v, 3, nullptr, 0);
                    SDL_RenderGeometry(ren, litTex(4 + triSide[1]), v + 3, 3, nullptr, 0);
                } else SDL_RenderGeometry(ren, tile.tex, v, 6, nullptr, 0);
            }
            if (roofAged) {   // LR-185: moss and dark tiles here and there, more of the moss low by the eave
                const bool lowCell = (c00.h + c10.h + c11.h + c01.h) / 4 - hLow < 0.8;
                float dw = 1, dh = 1;
                SDL_GetTextureSize(decalTex, &dw, &dh);
                for (std::size_t ri = 0; ri < decalRoofs.size(); ++ri) {
                    const DecalRule& dr = decalRoofs[ri];
                    const std::uint32_t hs = hash2(X0 * 2 + c.x, Y0 * 2 + c.y, 1860u + std::uint32_t(ri));
                    if (double(hs & 0xffff) / 65535.0 >= dr.chance + (lowCell ? dr.low : 0.0)) continue;
                    const SDL_FRect pic = dr.pics[(hs >> 16) % dr.pics.size()];
                    const Corner* cs[4] = {&c00, &c10, &c11, &c01};
                    SDL_Vertex dv[4];
                    for (int q = 0; q < 4; ++q) {
                        v3.project(cs[q]->x, cs[q]->y, cs[q]->h, dv[q].position.x, dv[q].position.y);
                        dv[q].tex_coord = {(pic.x + ((q == 1 || q == 2) ? pic.w : 0)) / dw, (pic.y + (q >= 2 ? pic.h : 0)) / dh};
                        dv[q].color = {0.92f, 0.92f, 0.92f, dr.alpha};
                    }
                    static const int di[6] = {0, 1, 2, 0, 2, 3};
                    SDL_RenderGeometry(ren, decalTex, dv, 4, di, 6);
                }
            }
            // the eave's dark edge on the outline's sides turned to the viewer
            const struct {
                int dx, dy;
                const Corner *a, *b;
            } sides[4] = {{0, 1, &c01, &c11}, {0, -1, &c10, &c00}, {1, 0, &c11, &c10}, {-1, 0, &c00, &c01}};
            for (const auto& sd : sides) {
                if (roofed(c.x + sd.dx, c.y + sd.dy)) continue;
                if (sd.dx * tvx + sd.dy * tvy <= 0.02) {   // LR-185: the far and the side edges: a dark line closes the outline
                    if (edgePx > 0) lines.push_back({sd.a->x, sd.a->y, sd.a->h, sd.b->x, sd.b->y, sd.b->h, edgePx, under});
                    continue;
                }
                const bool verge = std::abs(sd.a->h - sd.b->h) > 1e-4;   // a gable's sloping edge: its barge board
                const double q[4][3] = {{sd.a->x, sd.a->y, sd.a->h}, {sd.b->x, sd.b->y, sd.b->h}, {sd.b->x, sd.b->y, sd.b->h - fasciaM}, {sd.a->x, sd.a->y, sd.a->h - fasciaM}};
                quad3(q, verge ? board : fascia, nullptr, 1.0f);
                if (edgePx > 0) {
                    lines.push_back({sd.a->x, sd.a->y, sd.a->h - fasciaM, sd.b->x, sd.b->y, sd.b->h - fasciaM, edgePx, under});
                    lines.push_back({sd.a->x, sd.a->y, sd.a->h, sd.b->x, sd.b->y, sd.b->h, edgePx, verge ? tone(board, 1.25f) : lip});
                }
            }
        }
        // LR-181: the ridge's cap, the hips' and the valleys' lines over the covering
        if (bcIt != buildCovers.end()) {
            const float ridgePx = float(buildDetails.value("ridge_px", 2.0)), hipPx = float(buildDetails.value("hip_px", 1.0));
            const float linePx = float(buildDetails.value("cap_outline_px", 0.0));
            const double eps = 1e-4;
            auto inside = [&](int i, int j) { return i >= 0 && j >= 0 && i <= W && j <= H; };
            auto ridgeAt = [&](int i, int j, bool hz) {   // the corner tops its neighbours across the edge
                const int ax = hz ? 0 : 1, ay = hz ? 1 : 0;
                return inside(i - ax, j - ay) && inside(i + ax, j + ay) && C(i - ax, j - ay).h < C(i, j).h - eps && C(i + ax, j + ay).h < C(i, j).h - eps;
            };
            std::vector<Seg> caps;
            std::map<std::pair<int, int>, int> ridgeEnds;   // a ridge's corner -> how many of its pieces meet there
            for (int j = 0; j <= H; ++j)
                for (int i = 0; i <= W; ++i) {
                    if (i < W && (roofed(i, j - 1) || roofed(i, j)) && ridgeAt(i, j, true) && ridgeAt(i + 1, j, true)) {
                        caps.push_back({C(i, j).x, C(i, j).y, C(i, j).h + 0.04, C(i + 1, j).x, C(i + 1, j).y, C(i + 1, j).h + 0.04, ridgePx, cover.ridge});
                        ++ridgeEnds[{i, j}], ++ridgeEnds[{i + 1, j}];
                    }
                    if (j < H && (roofed(i - 1, j) || roofed(i, j)) && ridgeAt(i, j, false) && ridgeAt(i, j + 1, false)) {
                        caps.push_back({C(i, j).x, C(i, j).y, C(i, j).h + 0.04, C(i, j + 1).x, C(i, j + 1).y, C(i, j + 1).h + 0.04, ridgePx, cover.ridge});
                        ++ridgeEnds[{i, j}], ++ridgeEnds[{i, j + 1}];
                    }
                }
            const std::size_t nRidge = caps.size();
            for (const Cell& c : cells) {
                const Corner* cs[4] = {&C(c.x, c.y), &C(c.x + 1, c.y), &C(c.x + 1, c.y + 1), &C(c.x, c.y + 1)};
                for (int q = 0; q < 4; ++q) {
                    const Corner &p = *cs[q], &o = *cs[(q + 2) % 4], &a = *cs[(q + 1) % 4], &b2 = *cs[(q + 3) % 4];
                    if (std::abs(a.h - b2.h) > eps) continue;
                    if (p.h > a.h + eps && o.h <= a.h + eps) caps.push_back({o.x, o.y, o.h + 0.03, p.x, p.y, p.h + 0.03, hipPx, cover.ridge});          // a hip climbs to p
                    else if (p.h < a.h - eps && std::abs(o.h - a.h) < eps) lines.push_back({p.x, p.y, p.h + 0.02, o.x, o.y, o.h + 0.02, std::max(1.0f, hipPx - 1), cover.valley});   // a valley runs down to p
                }
            }
            // LR-185: the edges' lines, then the caps as rounded tiles: a dark outline under all of them, the body,
            // a lit upper edge and a shaded lower one, the tiles' joints; where caps meet or end, a boss closes the joint
            for (const Seg& g : lines) seg3(g.x0, g.y0, g.h0, g.x1, g.y1, g.h1, g.px, g.c);
            struct Knot {
                double x, y, h;
                float px;
                int n;
            };
            std::map<std::tuple<long, long, long>, Knot> knots;
            for (const Seg& g : caps)
                for (int e = 0; e < 2; ++e) {
                    const double kx = e ? g.x1 : g.x0, ky = e ? g.y1 : g.y0, kh = e ? g.h1 : g.h0;
                    Knot& k = knots[{std::lround(kx * 8), std::lround(ky * 8), std::lround(kh * 8)}];
                    k.x = kx, k.y = ky, k.h = kh, k.px = std::max(k.px, g.px), ++k.n;
                }
            const ui::Colour capDark = tone(cover.ridge, 0.42f), capLit = tone(cover.ridge, 1.16f), capShade = tone(cover.ridge, 0.8f), capJoint = tone(cover.ridge, 0.66f);
            const double capUp = 1.0 / T;   // an art pixel up
            auto bossPx = [](const Knot& k) { return k.n == 2 ? k.px : k.px + 1.0f; };   // a joint of three, or a cap's end, stands a little prouder
            if (linePx > 0) {
                for (const Seg& g : caps) seg3(g.x0, g.y0, g.h0, g.x1, g.y1, g.h1, g.px + 2 * linePx, capDark);
                for (const auto& [key, k] : knots) dot3(k.x, k.y, k.h, bossPx(k) + 2 * linePx, capDark);
            }
            for (const Seg& g : caps) seg3(g.x0, g.y0, g.h0, g.x1, g.y1, g.h1, g.px, g.c);
            for (const Seg& g : caps) {
                if (g.px < 2) continue;
                seg3(g.x0, g.y0, g.h0 - capUp * (g.px - 1) / 2, g.x1, g.y1, g.h1 - capUp * (g.px - 1) / 2, 1.0f, capShade);
                seg3(g.x0, g.y0, g.h0 + capUp * (g.px - 1) / 2, g.x1, g.y1, g.h1 + capUp * (g.px - 1) / 2, 1.0f, capLit);
            }
            if (linePx > 0)
                for (const Seg& g : caps) {   // the joint between two cap tiles, every half metre
                    const double t = 0.5 - 0.06, t2 = 0.5 + 0.06;
                    seg3(g.x0 + (g.x1 - g.x0) * t, g.y0 + (g.y1 - g.y0) * t, g.h0 + (g.h1 - g.h0) * t, g.x0 + (g.x1 - g.x0) * t2, g.y0 + (g.y1 - g.y0) * t2, g.h0 + (g.h1 - g.h0) * t2, g.px, capJoint);
                }
            for (const auto& [key, k] : knots) {
                dot3(k.x, k.y, k.h, bossPx(k), cover.ridge);
                if (k.n != 2) dot3(k.x, k.y, k.h + capUp * bossPx(k) / 4, bossPx(k) / 2, capLit);
            }
            // what crowns the ridge's ends
            if (const double fm = buildDetails.value("finial_m", 0.0); fm > 0 && !cover.finial.empty() && cover.finial != "none")
                for (const auto& [ij, n] : ridgeEnds) {
                    if (n != 1 || !gable) continue;   // a hip's ridge ends in its hips
                    const Corner& p = C(ij.first, ij.second);
                    if (cover.finial == "cross" && gable) {   // the barge boards cross over the gable's top
                        const double dx = gable == 2 ? fm : 0, dy = gable == 1 ? fm : 0;
                        const bool end = gable == 1 ? ij.first == 0 || ij.first == W : ij.second == 0 || ij.second == H;
                        if (!end) continue;
                        for (int sgn = -1; sgn <= 1; sgn += 2) {
                            seg3(p.x - sgn * dx * 0.3, p.y - sgn * dy * 0.3, p.h - slope * fm * 0.3, p.x + sgn * dx, p.y + sgn * dy, p.h + slope * fm + 0.1, 2.0f + 2 * linePx, under);
                            seg3(p.x - sgn * dx * 0.3, p.y - sgn * dy * 0.3, p.h - slope * fm * 0.3, p.x + sgn * dx, p.y + sgn * dy, p.h + slope * fm + 0.1, 2.0f, tone(board, 1.2f));
                        }
                    } else {
                        seg3(p.x, p.y, p.h, p.x, p.y, p.h + fm, 3.0f + 2 * linePx, cover.valley);
                        seg3(p.x, p.y, p.h, p.x, p.y, p.h + fm - 0.03, 3.0f, cover.ridge);
                    }
                }
        } else
            for (const Seg& g : lines) seg3(g.x0, g.y0, g.h0, g.x1, g.y1, g.h1, g.px, g.c);
        // LR-181: a chimney through the slope on the viewer's side of the ridge, with its smoke
        const Json CH = buildDetails.value("chimney", Json::object());
        if (buildTex && r.wallMat >= 0 && r.wallMat < int(buildMats.size()) && buildMats[std::size_t(r.wallMat)].chimney.w > 0 && (hash2(int(r.building & 0xffff) * 7 + 3, int((r.building >> 16) & 0xffff) + 11, 1812u) % 1000) < CH.value("share", 0.0) * 1000) {
            const SDL_FRect src = buildMats[std::size_t(r.wallMat)].chimney;
            const double cw = CH.value("w_m", 0.6), rise = CH.value("rise_m", 1.3);
            // a place a third along the house, a step from the middle towards the viewer
            const double along = ((bh >> 18) & 1) ? 0.3 : 0.7;
            const bool ridgeEW = gable ? gable == 1 : W1 >= H1;
            const double off = CH.value("off_ridge_m", 0.9);
            double px = X0 + W1 * (ridgeEW ? along : 0.5), py = Y0 + H1 * (ridgeEW ? 0.5 : along);
            // off the ridge: down the slope turned to the viewer (or, seen along the ridge, to either side)
            if (ridgeEW) py += (std::abs(tvy) > 0.3 ? (tvy > 0 ? off : -off) : (((bh >> 19) & 1) ? off : -off));
            else px += (std::abs(tvx) > 0.3 ? (tvx > 0 ? off : -off) : (((bh >> 19) & 1) ? off : -off));
            px = std::floor(px * 2) / 2 + 0.25, py = std::floor(py * 2) / 2 + 0.25;   // a half-cell's middle
            const int ci = int(std::floor((px - X0) * 2)), cj = int(std::floor((py - Y0) * 2));
            if (roofed(ci, cj) && roofed(ci - 1, cj) && roofed(ci + 1, cj) && roofed(ci, cj - 1) && roofed(ci, cj + 1)) {
                const double hr = (C(ci, cj).h + C(ci + 1, cj).h + C(ci, cj + 1).h + C(ci + 1, cj + 1).h) / 4;
                const double x0 = px - cw / 2, x1 = px + cw / 2, y0 = py - cw / 2, y1 = py + cw / 2, zb = hr - 0.4, zt = hr + rise;
                const double hh = std::min(double(src.h) / buildPpm, zt - zb);
                const Sprite sp{buildTex, SDL_FRect{src.x, src.y, src.w, float(hh * buildPpm)}};
                struct F {
                    double ax, ay, bx, by, nx, ny;
                    int side;
                };
                const F fs[4] = {{x0, y1, x1, y1, 0, 1, 0}, {x1, y0, x0, y0, 0, -1, 2}, {x1, y1, x1, y0, 1, 0, 1}, {x0, y0, x0, y1, -1, 0, 3}};
                for (const F& f : fs) {
                    if (f.nx * tvx + f.ny * tvy <= 0.02) continue;
                    const double q[4][3] = {{f.ax, f.ay, zt}, {f.bx, f.by, zt}, {f.bx, f.by, zt - hh}, {f.ax, f.ay, zt - hh}};
                    quad3(q, ui::Colour(1, 1, 1, 1), &sp, buildSideLight[f.side]);
                }
                const double t[4][3] = {{x0, y0, zt}, {x1, y0, zt}, {x1, y1, zt}, {x0, y1, zt}};
                quad3(t, ui::Colour(0.62f, 0.58f, 0.52f, 1.0f), nullptr, 1.0f);
                const double in = cw * 0.22;
                const double t2[4][3] = {{x0 + in, y0 + in, zt}, {x1 - in, y0 + in, zt}, {x1 - in, y1 - in, zt}, {x0 + in, y1 - in, zt}};
                quad3(t2, ui::Colour(0.1f, 0.08f, 0.07f, 1.0f), nullptr, 1.0f);
                if (CH.value("smoke", true)) {
                    RoofSmoke sm;
                    sm.on = true, sm.px = px, sm.py = py, sm.zt = zt, sm.bh = bh;
                    sm.n = std::clamp(CH.value("smoke_puffs", 5), 1, 12);
                    sm.up = CH.value("smoke_rise_m", 2.6);
                    sm.c = hexc(CH.value("smoke_colour", std::string("#e8e4dc")).c_str());
                    if (roofSmokeOut) *roofSmokeOut = sm;   // LR-194: a recorded roof: the smoke goes on live
                    else drawRoofSmoke(sm);
                }
            }
        }
    }
    // LR-181: a line between two world points, `px` art pixels thick on the screen
    // LR-185: a square of `px` art pixels at a world point (a joint of the roof's caps)
    void dot3(double x, double y, double h, float px, const ui::Colour& c) {
        float sx, sy;
        v3.project(x, y, h, sx, sy);
        const float w = px * float(scale());
        SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColorFloat(ren, c.r, c.g, c.b, c.a);
        const SDL_FRect r{std::round(sx - w / 2), std::round(sy - w / 2), w, w};
        SDL_RenderFillRect(ren, &r);
    }
    void seg3(double x0, double y0, double h0, double x1, double y1, double h1, float px, const ui::Colour& c) {
        float ax, ay, bx, by;
        v3.project(x0, y0, h0, ax, ay), v3.project(x1, y1, h1, bx, by);
        const float dx = bx - ax, dy = by - ay, len = std::sqrt(dx * dx + dy * dy);
        if (len < 1e-3f) return;
        const float w = px * float(scale()) / 2, nx = -dy / len * w, ny = dx / len * w;
        SDL_Vertex v[4];
        const float xs[4] = {ax + nx, bx + nx, bx - nx, ax - nx}, ys[4] = {ay + ny, by + ny, by - ny, ay - ny};
        for (int k = 0; k < 4; ++k) v[k].position = {xs[k], ys[k]}, v[k].tex_coord = {0, 0}, v[k].color = {c.r, c.g, c.b, c.a};
        static const int idx[6] = {0, 1, 2, 0, 2, 3};
        SDL_RenderGeometry(ren, nullptr, v, 4, idx, 6);
    }
    // a 1 m sprite laid on the ground at the cell (x, y)
    void groundTile(const Sprite& sp, double x, double y) {
        if (!sp) return;
        float tw = 1, th = 1;
        SDL_GetTextureSize(sp.tex, &tw, &th);
        SDL_Vertex v[4];
        const double cx[4] = {x, x + 1, x, x + 1}, cy[4] = {y, y, y + 1, y + 1};
        for (int k = 0; k < 4; ++k) {
            v3.project(cx[k], cy[k], groundH(cx[k], cy[k]), v[k].position.x, v[k].position.y);
            v[k].tex_coord = {(sp.src.x + ((k & 1) ? sp.src.w : 0)) / tw, (sp.src.y + ((k >> 1) ? sp.src.h : 0)) / th};
            v[k].color = {1, 1, 1, 1};
        }
        static const int idx[6] = {0, 1, 3, 0, 3, 2};
        SDL_RenderGeometry(ren, sp.tex, v, 4, idx, 6);
    }
    // the triangles list[at..] nearer than `until` is far, batched by texture
    void drawTris3d(const std::vector<std::size_t>& list, std::size_t& at, double until) {
        static std::vector<SDL_Vertex> vb;   // LR-185: one buffer for every call of the frame
        vb.clear();
        SDL_Texture* tex = nullptr;
        auto flush = [&] {
            if (!vb.empty()) SDL_RenderGeometry(ren, tex, vb.data(), int(vb.size()), nullptr, 0);
            vb.clear();
        };
        while (at < list.size() && tris3d[list[at]].depth < until) {
            const Tri3d& t = tris3d[list[at++]];
            if (t.tex != tex) flush(), tex = t.tex;
            vb.insert(vb.end(), t.v, t.v + 3);
        }
        flush();
    }
    // the ground triangles that cover a drawable standing behind them (wholly nearer than its
    // foot, over its box and rising above the foot line), far first
    std::vector<std::size_t> occluders(const std::vector<double>& depth, const std::vector<SDL_FRect>& box) const {
        std::vector<std::size_t> out;
        if (box.empty() || tris3d.empty()) return out;
        const float bin = 96.0f;
        std::unordered_map<long long, std::vector<std::size_t>> bins;
        auto keyOf = [](int bx, int by) { return (long long)bx * 1000003LL + by; };
        for (std::size_t i = 0; i < box.size(); ++i) {
            const SDL_FRect& r = box[i];
            if (r.w <= 0 || r.h <= 0) continue;
            for (int by = int(std::floor(r.y / bin)); by <= int(std::floor((r.y + r.h) / bin)); ++by)
                for (int bx = int(std::floor(r.x / bin)); bx <= int(std::floor((r.x + r.w) / bin)); ++bx) bins[keyOf(bx, by)].push_back(i);
        }
        for (std::size_t t = 0; t < tris3d.size(); ++t) {
            const Tri3d& tr = tris3d[t];
            bool hit = false;
            for (int by = int(std::floor(tr.y0 / bin)); by <= int(std::floor(tr.y1 / bin)) && !hit; ++by)
                for (int bx = int(std::floor(tr.x0 / bin)); bx <= int(std::floor(tr.x1 / bin)) && !hit; ++bx) {
                    const auto it = bins.find(keyOf(bx, by));
                    if (it == bins.end()) continue;
                    for (const std::size_t i : it->second) {
                        const SDL_FRect& r = box[i];
                        if (depth[i] < tr.dmin && tr.y0 < r.y + r.h - 1 && tr.x1 > r.x && tr.x0 < r.x + r.w && tr.y1 > r.y) {
                            hit = true;
                            break;
                        }
                    }
                }
            if (hit) out.push_back(t);
        }
        return out;   // tris3d is sorted far first, so is this
    }
    void drawThing(const Json& th, double sc) {
        const std::string type = th[1].get<std::string>();
        const Json& look = thingLook(type);
        float sx, sy;
        toScreen(th[2].get<double>(), th[3].get<double>(), sx, sy);
        if (glyphs) {
            textC(sx, sy - float(7 * sc), str(look, "glyph").empty() ? "?" : str(look, "glyph"), col(sprites.colour(str(look, "colour").empty() ? "w" : str(look, "colour"))), float(13 * sc));
            return;
        }
        if (use3d())   // LR-179: a tree, a bush stand upright
            if (const std::string* tn = tallSprite(type, th[0].get<long long>(), th[2].get<double>(), th[3].get<double>())) {
                const bool snow = seasonSnow || snowyAt(th[2].get<double>(), th[3].get<double>());   // LR-220: the season's snow too
                if (const TreeKit* k = kitOf(*tn)) {
                    drawTree(*tn, *k, std::uint32_t(th[0].get<long long>()) * 2246822519u + 7u, sx, sy, float(sc), th[2].get<double>(), th[3].get<double>(), snow);
                    return;
                }
                Sprite up = sprite(*tn);
                if (snow && up.tex == artTex && artSnowTex) up.tex = artSnowTex;
                const SDL_FRect d = uprightRect(up, sx, sy, float(sc));
                if (up.tex == artTex || up.tex == artSnowTex) drawUprightWind(up, d, false, th[2].get<double>(), th[3].get<double>(), std::uint32_t(th[0].get<long long>()), *tn);
                else blit(up, d.x, d.y, d.w, d.h);
                return;
            }
        if (furnTex)   // LR-182: furniture and household things in the set of the place
            if (const auto ft = furnThings.find(type); ft != furnThings.end()) {
                auto fs = ft->second.find(setAt(th[2].get<double>(), th[3].get<double>()));
                if (fs == ft->second.end()) fs = ft->second.find("default");
                if (fs != ft->second.end()) {
                    const double tx = th[2].get<double>(), ty = th[3].get<double>();
                    // the walls round the thing: the nearest on each side
                    double lo = -1e9, hi = 1e9, no = -1e9, so = 1e9;
                    for (const WallBox& b : wallBoxes) {
                        if (b.column) continue;
                        if (!b.hz) {
                            if (ty < b.y0 - 0.45 || ty > b.y1 + 0.45) continue;
                            const double wx = (b.x0 + b.x1) / 2, th2 = (b.x1 - b.x0) / 2;
                            if (wx < tx) lo = std::max(lo, wx + th2);
                            else hi = std::min(hi, wx - th2);
                        } else {
                            if (tx < b.x0 - 0.45 || tx > b.x1 + 0.45) continue;
                            const double wy = (b.y0 + b.y1) / 2, th2 = (b.y1 - b.y0) / 2;
                            if (wy < ty) no = std::max(no, wy + th2);
                            else so = std::min(so, wy - th2);
                        }
                    }
                    // LR-185: the thing stands with its back to the nearest wall; the view of it by the camera's turn
                    double fxw = 0, fyw = 1;   // faces south when no wall is near
                    {
                        const double dN = ty - no, dS = so - ty, dW = tx - lo, dE = hi - tx, best = std::min(std::min(dN, dS), std::min(dW, dE));
                        if (best < 1.3) {
                            if (best == dN) fxw = 0, fyw = 1;
                            else if (best == dW) fxw = 1, fyw = 0;
                            else if (best == dE) fxw = -1, fyw = 0;
                            else fxw = 0, fyw = -1;
                        }
                    }
                    double tvx, tvy, rvx, rvy;
                    v3.screenDirToWorld(0, 1, tvx, tvy), v3.screenDirToWorld(1, 0, rvx, rvy);
                    const double toward = fxw * tvx + fyw * tvy, right = fxw * rvx + fyw * rvy;
                    const FurnPic& fp = fs->second;
                    SDL_FRect src = fp.front;
                    bool mirror = false;
                    if (toward < -0.7 && fp.back.w > 0) src = fp.back;
                    else if (std::abs(toward) <= 0.7 && fp.side.w > 0) src = fp.side, mirror = right < 0;
                    const float k = float(sc * T / furnPpm), w = src.w * k, h = src.h * k;
                    // LR-184: a wide thing by a wall moves off it, not through it
                    const double hw = src.w / furnPpm / 2 + 0.05;
                    double nx = tx, ny = ty;
                    if (std::abs(rvx) >= 0.7) {   // the picture's width lies along the world's x
                        if (hi - lo < hw * 2) nx = lo > -1e8 && hi < 1e8 ? (lo + hi) / 2 : tx;
                        else nx = std::clamp(tx, lo + hw, hi - hw);
                    } else {   // the camera is turned: along the world's y
                        if (so - no < hw * 2) ny = no > -1e8 && so < 1e8 ? (no + so) / 2 : ty;
                        else ny = std::clamp(ty, no + hw, so - hw);
                    }
                    if (std::hypot(nx - tx, ny - ty) > 1e-3 && std::hypot(nx - tx, ny - ty) < 1.5) toScreen(nx, ny, sx, sy);
                    const SDL_FRect dst{std::round(sx - w / 2), std::round(sy + float(furnFoot * T * sc) - h), w, h};
                    SDL_RenderTextureRotated(ren, furnTex, &src, &dst, 0.0, nullptr, mirror ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
                    return;
                }
            }
        const Sprite sp = sprite(str(look, "sprite"), look.value("recolour", Json()));
        if (!sp) return;
        const std::string sn = str(look, "sprite");
        static const std::regex tree("tree|grove|pine");
        const bool isTree = std::regex_search(type, tree) || sn == "ob_tree" || sn == "ob_pine";
        const float s = float(sc);
        if (isTree) {
            ellipse(sx, sy - s, 6 * s, 2.5f * s, ui::Colour(0, 0, 0, 0.22f));
            blit(sp, sx - 8 * s, sy - 15 * s, 16 * s, 16 * s);
        } else blit(sp, sx - 8 * s, sy - 8 * s, 16 * s, 16 * s);
    }
    void drawPawn(const Json& p, const Vis& v, double scd) {
        if (p.contains("uz") && std::isnan(underDrawZ)) return;   // LR-311: under the ground, drawn by drawUnderground
        float sx, sy;
        toScreen(v.x, v.y, sx, sy);
        const float sc = float(scd);
        riteSway(p, sx, sy, sc);   // LR-171: a dance, a procession, a trance sway the pawn
        const long long id = ident(p, "id");
        const std::string sp = str(p, "sp");
        const bool alive = flag(p, "alive");
        if (glyphs) {
            std::string g = alive ? (str(p, "rg").empty() ? "@" : str(p, "rg")) : "%";   // AL-114: the kind's glyph
            if (!sp.empty()) {
                std::size_t at = 0;
                const std::string nm = str(p, "name").empty() ? sp : str(p, "name");
                ui::nextCodepoint(nm, at);
                g = nm.substr(0, at);
            }
            const ui::Colour c = !sp.empty() ? col(sprites.colour('t')) : (id == selId ? hexc("#ffe080") : hexc(famColour(p).c_str()));
            textC(sx, sy - 7 * sc, g, c, 14 * sc);
            return;
        }
        ellipse(sx, sy + sc, (sp.empty() ? 5 : 4) * sc, 2 * sc, ui::Colour(0, 0, 0, 0.25f));
        const std::string st = str(p, "st");
        const bool lying = !alive || flag(p, "down") || st == "Sleep" || st == "Incapacitated";
        if (!sp.empty()) {
            // LR-159: a ridden beast is drawn under its rider, a driven vehicle with its driver
            if (p.contains("rider") || (flag(p, "veh") && p.contains("driver"))) return;
            int n = 0;
            if (int foot = 0; const Sprite a = animalArt(sp, v.face, animalCol(p, v, nowMs()), n, foot)) {   // LR-183
                const SDL_FRect d = animalRect(n, foot, sx, sy, sc);
                blit(a, d.x, d.y, d.w, d.h, alive ? 1.0f : 0.6f);
                return;
            }
            if (drawTr(sp, trFace(p, v), trFrame(v), sx, sy, sc, num(p, "id"))) return;
            if (const Sprite b = beastArt(sp, v.face == 'W' ? 'W' : 'E', n)) {   // LR-170
                const SDL_FRect d = beastArtRect(n, sx, sy, sc);
                blit(b, d.x, d.y, d.w, d.h, alive ? 1.0f : 0.6f);
                return;
            }
            blit(beastSprite(sp, v.face == 'W' ? 'W' : 'E'), sx - 8 * sc, sy - 11 * sc, 16 * sc, 16 * sc);
            return;
        }
        // LR-159: on a beast or on the box of a vehicle: it first, the person lifted onto it
        float lift = 0;
        char side = v.face;
        if (!lying && p.contains("ride") && p["ride"].is_object()) {
            const Json& r = p["ride"];
            const char f = trFace(p, v);
            if (drawTr(str(r, "sp"), f, trFrame(v), sx, sy, sc)) lift = float(num(r, "dy", 6)), side = f;
        } else if (!lying && p.contains("seat") && p["seat"].is_object() && flag(p["seat"], "driver")) {
            const Json& s = p["seat"];
            const char f = trFace(p, v);
            if (drawTr(str(s, "sp"), f, trFrame(v), sx, sy, sc, num(s, "veh"))) lift = float(num(s, "dy", 4)), side = f;
        }
        // LR-152: in a fight being played the pawn falls, kneels and flashes as the rounds say
        FightPose fp;
        const bool inFight = fights.pose(id, nowMs(), fp);
        const bool fallen = inFight ? fp.lie > 0 : lying;
        if (inFight) side = v.face;
        FigureSpec fig;
        if (figureSpec(p, fig)) {   // LR-165: the 48x64 figure, its feet at (sx, sy)
            // LR-233: an LPC person plays the fight's moves (lpc2d.json poses); one with its own fall sheet falls
            // by it instead of the picture turned on its side
            // LR-250: a person with a 3D model (pawns3d.json), standing or walking: baked to pixels for this camera
            // LR-320: and every other pose too (a fight's moves, a fall, lying, sleep, the act's work) as a procedural
            // animation of pawns3d.json: the old figure only where a person has no model
            if (float u = 1; const P3Pic* pic = pawn3dPic(fig, p, v, id, sc, u, p3ActOf(p, v, id, inFight, fp, fallen, lift > 0))) {
                const float fy = sy - lift * sc;
                const SDL_FRect r{sx - (float(pic->footX) + 0.5f) * u, fy - (float(pic->footY) + 0.5f) * u, float(pic->size) * u, float(pic->size) * u};
                blit(pic->sprite, r.x, r.y, r.w, r.h, alive ? 1.0f : 0.6f);
                if (inFight && fp.flash > 0) {
                    SDL_SetTextureColorModFloat(pic->sprite.tex, fp.flashColour.r, fp.flashColour.g, fp.flashColour.b);
                    SDL_SetTextureBlendMode(pic->sprite.tex, SDL_BLENDMODE_ADD);
                    blit(pic->sprite, r.x, r.y, r.w, r.h, float(fp.flash) * 0.8f);
                    SDL_SetTextureBlendMode(pic->sprite.tex, SDL_BLENDMODE_BLEND);
                    SDL_SetTextureColorModFloat(pic->sprite.tex, 1, 1, 1);
                }
                return;
            }
            const bool lpcFall = fallen && lpcPlays(fig, "fall");
            const bool down = fallen && !lpcFall && (!inFight || fp.lie >= 1);
            PawnPose pose = down || inFight ? PawnPose{} : poseOf(p, v);
            if (inFight && !fp.act.empty() && !fallen) pose.act = fp.act, pose.frame = lpcMoveFrame(fp.act, fp.actU, fp.actHit);
            if (lpcFall) pose = PawnPose{}, pose.act = "fall", pose.frame = lpcMoveFrame("fall", inFight ? fp.lie : 1.0, 0.01);
            const Sprite img = figureSprite(fig, down ? 'S' : side, pose);
            SDL_FRect r = figureRect(fig, p, down ? 'S' : side, sx, sy - lift * sc + float(fp.kneel * 4) * sc, sc);
            if (lpcFall) blit(img, r.x, r.y, r.w, r.h, alive ? 1.0f : 0.6f);
            else if (inFight && fp.lie > 0 && fp.lie < 1) blit(img, r.x, r.y + float(fp.lie * 8) * sc, r.w, r.h, 1.0f, -90.0 * fp.lie);
            else if (fallen) {
                const SDL_FRect c = figureRect(fig, p, 'S', sx, sy, sc);
                blit(img, c.x, c.y - c.h * 0.25f, c.w, c.h, alive ? 1.0f : 0.6f, -90);
            } else blit(img, r.x, r.y, r.w, r.h);
            if (inFight && fp.flash > 0 && img) {
                SDL_SetTextureColorModFloat(img.tex, fp.flashColour.r, fp.flashColour.g, fp.flashColour.b);
                SDL_SetTextureBlendMode(img.tex, SDL_BLENDMODE_ADD);
                blit(img, r.x, r.y, r.w, r.h, float(fp.flash) * 0.8f);
                SDL_SetTextureBlendMode(img.tex, SDL_BLENDMODE_BLEND);
                SDL_SetTextureColorModFloat(img.tex, 1, 1, 1);
            }
            return;
        }
        const Sprite img = fallen && (!inFight || fp.lie >= 1) ? pawnSprite(pawnSpec(p), 'S', 0)
                                                               : pawnSprite(pawnSpec(p), side, inFight ? PawnPose{} : poseOf(p, v));
        // AL-114: a kind's size (a goblin 16, an ogre or a troll 32 px against the 20 of a man); LR-139: and one's own
        const float k = (num(p, "rpx", 0) > 0 ? float(num(p, "rpx", 20)) / float(kPawn) : 1.0f) * heightK(p);
        if (inFight && fp.lie > 0 && fp.lie < 1) {
            blit(img, sx - 10 * sc * k, sy - 18 * sc * k + float(fp.lie * 8) * sc, kPawn * sc * k, kPawn * sc * k, 1.0f, -90.0 * fp.lie);
        } else if (fallen) {
            const float cx = sx, cy = sy - 3 * sc;
            blit(img, cx - 10 * sc * k, cy - 10 * sc * k, kPawn * sc * k, kPawn * sc * k, alive ? 1.0f : 0.6f, -90);
        } else blit(img, sx - 10 * sc * k, sy - (18 * k + lift) * sc + float(fp.kneel * 4) * sc, kPawn * sc * k, kPawn * sc * k);
        if (inFight && fp.flash > 0 && img) {   // the hit flash: the same pawn once more, tinted, fading
            SDL_SetTextureColorModFloat(img.tex, fp.flashColour.r, fp.flashColour.g, fp.flashColour.b);
            SDL_SetTextureBlendMode(img.tex, SDL_BLENDMODE_ADD);
            blit(img, sx - 10 * sc * k, sy - (18 * k + lift) * sc, kPawn * sc * k, kPawn * sc * k, float(fp.flash) * 0.8f);
            SDL_SetTextureBlendMode(img.tex, SDL_BLENDMODE_BLEND);
            SDL_SetTextureColorModFloat(img.tex, 1, 1, 1);
        }
    }
    void drawRoofs(double tp) {
        if (roofMode == "none" || use3d()) return;   // LR-179: in 3D the roofs are solids in the depth order
        const auto open = roofMode == "auto" ? openBuildings() : std::vector<long long>{};
        const Sprite roof = sprite("tl_roof");
        std::unordered_set<long long> seen;
        for (const auto& [k, c] : chunks)
            for (const auto& r : arr(c.j, "roofs")) {
                const long long b = ident(r, "building");
                if (b >= 0 && std::find(open.begin(), open.end(), b) != open.end()) continue;
                const long long key = (long long)num(r, "x") * 100003 + (long long)num(r, "y");
                if (!seen.insert(key).second) continue;
                float sx, sy;
                toScreen(num(r, "x"), num(r, "y"), sx, sy);
                const float len = float(num(r, "len")), t = float(tp);
                if (sx > mapW() || sy > mapH() || sx + len * t < 0 || sy + len * t < 0) continue;
                if (glyphs) {
                    fill(sx, sy, len * t, len * t, hexc("#a82820", 0.55f));
                    continue;
                }
                if (use3d()) {   // LR-178: the roof's tiles laid over the relief
                    for (int dy = 0; dy < int(len); ++dy)
                        for (int dx = 0; dx < int(len); ++dx) groundTile(roof, num(r, "x") + dx, num(r, "y") + dy);
                    continue;
                }
                for (int dy = 0; dy < int(len); ++dy)
                    for (int dx = 0; dx < int(len); ++dx) blit(roof, sx + dx * t, sy + dy * t, t, t);
                atmos.snowOn(sx, sy, len * t, len * t);   // AL-110
            }
    }
    void drawRoomLabels() {
        if (zoom < 2) return;
        const bool none = roofMode == "none";
        const auto open = roofMode == "auto" ? openBuildings() : std::vector<long long>{};
        std::unordered_set<long long> done;
        const Json rooms = ST.value("rooms", Json::object());
        const float s = float(scale());
        for (const auto& [k, c] : chunks)
            for (const auto& r : arr(c.j, "rooms")) {
                if (num(r, "z") != 0 || !done.insert(ident(r, "id")).second) continue;
                if (!none && std::find(open.begin(), open.end(), ident(r, "building")) == open.end()) continue;
                float sx, sy;
                toScreen((num(r, "x0") + num(r, "x1")) / 2, num(r, "y0") + 0.55, sx, sy);
                const std::string type = str(r, "type");
                const std::string name = rooms.contains(type) ? rooms[type].get<std::string>() : type;
                const float px = std::round(5.5f * s);
                const float w = textW(name, px) + 8 * float(dpr());
                fill(sx - w / 2, sy - 5 * s, w, 10 * s, hexc("#e8d8b0", 0.88f));
                textC(sx, sy - textH(px) / 2, name, hexc("#3a2414"), px);
            }
    }
    void drawSelection(double scd) {
        const Json* p = person(selId);
        if (!p || !vis.count(selId)) return;
        const Vis& v = vis.at(selId);
        const float sc = float(scd);
        float sx, sy;
        toScreen(v.x, v.y, sx, sy);
        if (p->contains("dest") && (*p)["dest"].is_array() && (*p)["dest"].size() >= 2) {
            const double dx = (*p)["dest"][0].get<double>(), dy = (*p)["dest"][1].get<double>(), d = std::hypot(dx - v.x, dy - v.y);
            for (int k = 1; k < d && k < 400; ++k) {
                float px, py;
                toScreen(v.x + (dx - v.x) * k / d, v.y + (dy - v.y) * k / d, px, py);
                fill(px - sc, py - sc, 2 * sc, 2 * sc, kGold);
            }
            float ex, ey;
            toScreen(dx, dy, ex, ey);
            frame(ex - 4 * sc, ey - 4 * sc, 8 * sc, 8 * sc, kGold, sc);
        }
        const float x0 = sx - 11 * sc, y0 = sy - 19 * sc, w = 22 * sc, h = 22 * sc, l = 5 * sc;
        for (int pass = 0; pass < 2; ++pass) {
            const float off = pass == 0 ? sc : 0;
            const ui::Colour c = pass == 0 ? kOut : kGold;
            fill(x0 + off, y0 + off, l, sc, c);
            fill(x0 + off, y0 + off, sc, l, c);
            fill(x0 + w - l + off, y0 + off, l, sc, c);
            fill(x0 + w - sc + off, y0 + off, sc, l, c);
            fill(x0 + off, y0 + h - sc + off, l, sc, c);
            fill(x0 + off, y0 + h - l + off, sc, l, c);
            fill(x0 + w - l + off, y0 + h - sc + off, l, sc, c);
            fill(x0 + w - sc + off, y0 + h - l + off, sc, l, c);
        }
    }
    // --- LR-171: rites and intimacy (content/sprites_2d/rites2d.json) ---------------------------
    // The step act's sway (rites2d.json poses): a dance hops, a procession bobs, a trance shakes.
    void riteSway(const Json& p, float& sx, float& sy, float sc) const {
        if (!p.contains("rite") || !RITES.contains("poses")) return;
        const std::string ia = str(p, "ia");
        const Json& P = RITES["poses"];
        if (!P.contains(ia)) return;
        const Json& q = P[ia];
        const double t = nowMs() / 1000.0, hz = q.value("hz", 1.0);
        const double ph = t * hz * 6.2831853 + double(idHash(num(p, "id"), 41) % 628) / 100.0;
        sy -= float(std::abs(std::sin(ph)) * q.value("bob", 0.0)) * sc;
        sx += float(std::sin(ph * 0.5) * q.value("sway", 0.0)) * sc;
    }
    // One particle effect of a step at a pawn's feet (sx, sy) in map pixels x sc.
    void riteFx(const Json& fx, long long id, bool leader, float sx, float sy, float sc, double t) {
        if (fx.value("leader_only", false) && !leader) return;
        const std::string kind = fx.value("kind", std::string("rise"));
        std::vector<ui::Colour> cols;
        for (const auto& c : fx.value("colours", Json::array()))
            if (c.is_string()) cols.push_back(hexc(c.get<std::string>().c_str()));
        if (cols.empty()) cols.push_back(kGold);
        const int n = std::max(1, fx.value("n", 4)) * (leader && kind == "column" ? 2 : 1);
        const float size = float(fx.value("size", 1.0)) * sc, spread = float(fx.value("spread", 4.0)),
                    height = float(fx.value("height", 10.0));
        const double period = std::max(0.1, fx.value("period_s", 1.5));
        const bool heart = fx.value("shape", std::string()) == "heart";
        const float head = sy - 18 * sc;
        for (int i = 0; i < n; ++i) {
            const std::uint32_t h = idHash(double(std::max(0LL, id)) * 31 + i, 53);
            double ph = t / period + double(h % 1000) / 1000.0;
            ph -= std::floor(ph);
            const float off = (float(h % 2001) / 1000.0f - 1.0f) * spread;
            const ui::Colour& c0 = cols[h % cols.size()];
            float x = sx + off * sc, y = head;
            float a = 1.0f;
            if (kind == "rise" || kind == "column") {
                y = (kind == "column" ? head - 4 * sc : head + 6 * sc) - float(ph) * height * sc;
                x = sx + off * sc * (kind == "column" ? 0.4f + float(ph) : 1.0f);
                a = 1.0f - float(ph);
            } else if (kind == "fall") {
                y = head - height * sc + float(ph) * (height + 16) * sc;
                x += float(std::sin(ph * 9.0 + i)) * 1.5f * sc;
                a = ph < 0.85 ? 1.0f : float((1.0 - ph) / 0.15);
            } else if (kind == "ring") {
                const double ang = 6.2831853 * (double(i) / n + ph);
                x = sx + float(std::cos(ang)) * spread * sc;
                y = sy - 2 * sc + float(std::sin(ang)) * spread * 0.4f * sc;
            } else if (kind == "burst") {
                const double ang = double(h % 628) / 100.0;
                const float r = float(ph) * spread * sc;
                x = sx + float(std::cos(ang)) * r;
                y = head + 4 * sc - float(std::abs(std::sin(ang))) * r - float(ph) * height * 0.3f * sc;
                a = 1.0f - float(ph);
            } else if (kind == "glow") {
                const float g = float(fx.value("size", 6.0)) * sc;
                const float pulse = 0.55f + 0.45f * float(std::sin(t * 6.2831853 / period));
                ui::Colour c = c0;
                c.a *= 0.22f * pulse;
                fill(sx - g, sy - 10 * sc - g * 0.6f, 2 * g, 1.2f * g, c);
                c.a *= 1.6f;
                fill(sx - g * 0.5f, sy - 10 * sc - g * 0.3f, g, 0.6f * g, c);
                return;
            }
            ui::Colour c = c0;
            c.a *= std::clamp(a, 0.0f, 1.0f);
            if (heart) {   // a 5x4 pixel heart
                static const char* kHeart[4] = {".#.#.", "#####", ".###.", "..#.."};
                for (int yy = 0; yy < 4; ++yy)
                    for (int xx = 0; xx < 5; ++xx)
                        if (kHeart[yy][xx] == '#') fill(x + (xx - 2) * size * 0.5f, y + yy * size * 0.5f, size * 0.5f, size * 0.5f, c);
            } else
                fill(std::round(x), std::round(y), size, size, c);
        }
    }
    // §1.1: intimacy is never shown: the pair goes under a pixel cloud (as the woohoo of the
    // Sims) with hearts rising over it; the same for every kind and culture.
    void woohooCloud(long long id, float sx, float sy, float sc, double t) {
        const Json& W = RITES.value("woohoo", Json::object());
        const Json& C = W.value("cloud", Json::object());
        const int cell = std::max(1, C.value("cell", 3)), cw = std::max(2, C.value("w", 30) / cell), ch = std::max(2, C.value("h", 18) / cell);
        std::vector<ui::Colour> cols;
        for (const auto& c : C.value("colours", Json::array()))
            if (c.is_string()) cols.push_back(hexc(c.get<std::string>().c_str()));
        if (cols.empty()) cols.push_back(hexc("#f2b8c6"));
        const ui::Colour edge = hexc(C.value("outline", std::string("#5a2a3a")).c_str());
        const float u = float(cell) * sc, x0 = sx - cw * u / 2, y0 = sy - (ch * u) - float(C.value("lift", 6)) * sc;
        const long long frame = (long long)(t * C.value("jitter_hz", 6.0));
        auto inside = [&](int x, int y) {
            const double dx = (x + 0.5 - cw / 2.0) / (cw / 2.0), dy = (y + 0.5 - ch / 2.0) / (ch / 2.0);
            // a lumpy cloud: an ellipse with a wobbling rim
            const double rim = 1.0 + 0.12 * std::sin(x * 1.7 + frame * 0.9) * std::cos(y * 2.3);
            return dx * dx + dy * dy <= rim;
        };
        for (int y = -1; y <= ch; ++y)
            for (int x = -1; x <= cw; ++x) {
                const bool in = inside(x, y);
                if (!in) {
                    const bool rim = inside(x - 1, y) || inside(x + 1, y) || inside(x, y - 1) || inside(x, y + 1);
                    if (rim) fill(x0 + x * u, y0 + y * u, u, u, edge);
                    continue;
                }
                const std::uint32_t h = idHash(double(std::max(0LL, id)) * 977 + x * 31 + y * 7 + frame, 67);
                fill(x0 + x * u, y0 + y * u, u, u, cols[h % cols.size()]);
            }
        const Json& H = W.value("hearts", Json::object());
        Json hf = {{"kind", "rise"}, {"colours", Json::array({H.value("colour", std::string("#ff4a6e")), H.value("light", std::string("#ffb0c0"))})},
                   {"n", H.value("n", 3)}, {"size", H.value("size", 1) * 2}, {"spread", cw * cell / 3}, {"height", H.value("rise", 16)},
                   {"period_s", H.value("period_s", 1.6)}, {"shape", "heart"}};
        riteFx(hf, id, false, sx, y0 + 12 * sc, sc, t);
        const Json& N = W.value("notes", Json::object());
        if (N.value("n", 0) > 0) {
            Json nf = {{"kind", "rise"}, {"colours", Json::array({N.value("colour", std::string("#ffffff"))})}, {"n", N.value("n", 1)},
                       {"size", 1}, {"spread", cw * cell / 2}, {"height", 10}, {"period_s", N.value("period_s", 2.2)}};
            riteFx(nf, id + 1, false, sx, y0 + 10 * sc, sc, t);
        }
    }
    void drawRites(double scd) {
        if (glyphs || !RITES.is_object()) return;
        const float sc = float(scd);
        const double t = nowMs() / 1000.0;
        const Json& FX = RITES.value("fx", Json::object());
        std::set<long long> clouded;
        for (const Json& p : people) {
            if (!str(p, "sp").empty() || !flag(p, "alive")) continue;
            const long long id = ident(p, "id");
            const auto it = vis.find(id);
            if (it == vis.end()) continue;
            float sx, sy;
            toScreen(it->second.x, it->second.y, sx, sy);
            if (sx < -60 || sy < -60 || sx > mapW() + 60 || sy > mapH() + 60) continue;
            if (flag(p, "woohoo")) {
                // one cloud for the pair: at the one who leads the act, over both
                const long long other = p.contains("rite") && p["rite"].contains("pair") ? p["rite"]["pair"].get<long long>() : -1;
                if (clouded.count(id) || (other >= 0 && clouded.count(other))) continue;
                clouded.insert(id);
                float ox = sx, oy = sy;
                if (other >= 0)
                    if (const auto o = vis.find(other); o != vis.end()) toScreen(o->second.x, o->second.y, ox, oy);
                woohooCloud(id, (sx + ox) / 2, std::max(sy, oy), sc, t);
                continue;
            }
            if (!p.contains("rite") || !p["rite"].is_object()) continue;
            const std::string fx = p["rite"].value("fx", std::string());
            if (fx.empty() || !FX.contains(fx)) continue;
            riteFx(FX[fx], id, p["rite"].value("leader", false), sx, sy, sc, t);
        }
    }
    void drawOverheads(double scd) {
        const float sc = float(scd);
        for (const Json& p : people) {
            if (!str(p, "sp").empty()) continue;
            const long long id = ident(p, "id");
            const auto it = vis.find(id);
            if (it == vis.end()) continue;
            float sx, sy;
            toScreen(it->second.x, it->second.y, sx, sy);
            if (sx < -50 || sy < -50 || sx > mapW() + 50 || sy > mapH() + 50) continue;
            const bool sel = id == selId, hov = id == hoverId;
            const std::string icon = actIcon(p);
            const bool showIcon = !icon.empty() && !glyphs && (zoom >= 2 || sel || hov);
            const float s = std::max(1.0f, std::floor(sc / 2));
            if (showIcon) {
                const float box = 18 * s, bx = sx - box / 2, by = sy - 20 * sc - box - 2 * s;
                fill(bx - s, by - s, box + 2 * s, box + 2 * s, kOut);
                fill(bx, by, box, box, kParch);
                blit(sprite(icon), bx + s, by + s, 16 * s, 16 * s);
            }
            if (altDown || sel || hov) {
                const float px = std::round(6 * std::max(2.0f, sc));
                const float y = sy - 20 * sc - (showIcon ? 20 * s + 2 : 0) - textH(px) - 2;
                const std::string name = str(p, "name");
                textC(sx + 1, y + 1, name, ui::Colour(0, 0, 0, 1), px);
                textC(sx, y, name, sel ? kGold : kText, px);
            }
        }
    }
    void drawBubbles(double scd) {
        const float sc = float(scd);
        const double t = nowMs();
        const float px = std::round(5.5f * std::max(2.0f, sc));
        for (auto it = bubbles.begin(); it != bubbles.end();) {
            if (t > it->second.until) {
                it = bubbles.erase(it);
                continue;
            }
            const auto pv = vis.find(it->first);
            if (pv == vis.end()) {
                ++it;
                continue;
            }
            float sx, sy;
            toScreen(pv->second.x, pv->second.y, sx, sy);
            const std::string text = utf8Cut(it->second.line, 58);
            const float w = textW(text, px) + 10 * float(dpr()), h = 9 * std::max(2.0f, sc) * 0.75f, y = sy - 26 * sc;
            const float a = it->second.bark ? 0.75f : 0.95f;
            fill(sx - w / 2 - 1, y - h - 1, w + 2, h + 2, kOut.withAlpha(a));
            fill(sx - w / 2, y - h, w, h, (it->second.bark ? hexc("#d8ccb0") : kParch).withAlpha(a));
            textC(sx, y - h + (h - textH(px)) / 2, text, kInk.withAlpha(a), px);
            ++it;
        }
    }
    void drawPlay(double scd) {
        const float sc = float(scd);
        const double t = nowMs();
        if (t - markerAt < 1500 && !path.empty()) {
            float x, y;
            toScreen(markerX, markerY, x, y);
            const float r = float((4 + (t - markerAt) / 300) * sc);
            frame(x - r, y - r, 2 * r, 2 * r, kGold, sc);
        }
        if (!path.empty() && me >= 0)
            for (const auto& [x, y] : path) {
                float sx, sy;
                toScreen(x, y, sx, sy);
                fill(sx - sc, sy - sc, 2 * sc, 2 * sc, kGold.withAlpha(0.7f));
            }
        if (me >= 0 && vis.count(me)) {
            float sx, sy;
            toScreen(vis[me].x, vis[me].y, sx, sy);
            ring(sx, sy + sc, 7 * sc, 3 * sc, std::max(1.0f, sc * 0.75f), kPlayer);
        }
    }
    // ======================================================================
    // AL-110: light, shadows and weather (native/atmos2d): what casts, what shines
    struct WLight {
        double x = 0, y = 0, r = 4, rgb[3] = {1, 0.7, 0.4}, i = 1, flicker = 0;
        std::uint64_t key = 0;
        bool smoke = false;
    };
    struct RoomBox {
        double x0, y0, x1, y1;
        long long building;
        int awake = 0, all = 0;
    };
    std::vector<WLight> wlights;
    std::vector<RoomBox> roomBoxes;
    std::vector<std::array<float, 5>> panes;          // lit windows: screen x, y, w, h, strength
    std::vector<std::array<double, 3>> torches;        // world x, y, key
    std::vector<std::array<double, 3>> fxFlames;       // the sim's fires: world x, y, strength
    double atmosLast = 0;

    int roomAt(double x, double y) const {
        for (std::size_t i = 0; i < roomBoxes.size(); ++i)
            if (x >= roomBoxes[i].x0 && x < roomBoxes[i].x1 && y >= roomBoxes[i].y0 && y < roomBoxes[i].y1) return int(i);
        return -1;
    }
    static void rgbOf(const Json& l, double out[3]) {
        const Json c = l.value("rgb", Json::array());
        if (c.is_array() && c.size() >= 3)
            for (int k = 0; k < 3; ++k) out[k] = c[k].get<double>();
    }
    // The pawn as drawPawn draws it standing (false: lying, a glyph).
    bool pawnLook(const Json& p, const Vis& v, double scd, Sprite& img, SDL_FRect& dst, float& foot, bool& beast) {
        const std::string st = str(p, "st");
        if (glyphs || !flag(p, "alive") || flag(p, "down") || st == "Sleep" || st == "Incapacitated") return false;
        float sx, sy;
        toScreen(v.x, v.y, sx, sy);
        const float sc = float(scd);
        const std::string sp = str(p, "sp");
        beast = !sp.empty();
        if (beast) {
            int n = 0;
            if (p.contains("rider") || (flag(p, "veh") && p.contains("driver"))) return false;   // LR-159: drawn with them
            if (int ft = 0; const Sprite a = animalArt(sp, v.face, animalCol(p, v, nowMs()), n, ft)) {   // LR-183
                img = a;
                dst = animalRect(n, ft, sx, sy, sc);
                foot = sy + 1 * sc;
                return true;
            }
            if (const Sprite t = trSprite(sp, trFace(p, v), trFrame(v), n)) {
                img = t;
                dst = {sx - float(n) / 2 * sc, sy - float(n - 3) * sc, float(n) * sc, float(n) * sc};
                foot = sy + 3 * sc;
                return true;
            }
            if (const Sprite b = beastArt(sp, v.face == 'W' ? 'W' : 'E', n)) {   // LR-170
                img = b;
                dst = beastArtRect(n, sx, sy, sc);
                foot = sy + 1 * sc;
                return true;
            }
            img = beastSprite(sp, v.face == 'W' ? 'W' : 'E');
            dst = {sx - 8 * sc, sy - 11 * sc, 16 * sc, 16 * sc};
            foot = sy + 4 * sc;
        } else {
            if (FigureSpec fig; figureSpec(p, fig)) {   // LR-165
                img = figureSprite(fig, v.face, poseOf(p, v));
                dst = figureRect(fig, p, v.face, sx, sy, sc);
                foot = sy + 1 * sc;
                return bool(img);
            }
            img = pawnSprite(pawnSpec(p), v.face, poseOf(p, v));
            const float k = (num(p, "rpx", 0) > 0 ? float(num(p, "rpx", 20)) / float(kPawn) : 1.0f) * heightK(p);
            dst = {sx - 10 * sc * k, sy - 18 * sc * k, kPawn * sc * k, kPawn * sc * k};
            foot = sy + 1 * sc;
        }
        return bool(img);
    }

    void atmosBegin(const std::vector<const Json*>& things, const std::vector<const Json*>& folk, double sc) {
        atmos.enabled = !glyphs;
        double tMark = prof.on ? preciseMs() : 0;
        const double t = nowMs();
        const double dt = atmosLast > 0 ? std::min(0.25, (t - atmosLast) / 1000) : 0.0;
        atmosLast = t;
        const double frac = paused ? 0.0 : std::clamp((t - lastPoll) / 1000.0 * tps, 0.0, 1.0);
        atmos.update(clock.value("sky", Json()), clock.value("sky_next", Json()), frac, dt, t / 1000);
        atmos.frame(mapW(), mapH(), camX, camY, tilePx(), float(sc));
        {   // LR-220: the season's snow lying, with a margin so it does not flicker at the edge
            const double sn = atmos.enabled ? atmos.sky().snow : 0.0;
            seasonSnow = seasonSnow ? sn > underSnow.off : sn > underSnow.on;
        }
        if (use3d()) atmos.project = [this](double x, double y, float& ox, float& oy) { toScreen(x, y, ox, oy); };   // LR-178
        else atmos.project = nullptr;
        if (prof.on) { prof.ms["a.update"] += preciseMs() - tMark; tMark = preciseMs(); }
        wlights.clear(), panes.clear(), torches.clear(), roomBoxes.clear(), fxFlames.clear();
        if (!atmos.enabled) return;
        const SkyNow& k = atmos.sky();
        const double tp = tilePx(), hour = num(clock.value("sky", Json::object()), "hour", 12);

        // the ground storey's rooms and who is in them
        std::unordered_set<int> seenRoom;
        for (const auto& [key, c] : chunks)
            for (const auto& r : arr(c.j, "rooms"))
                if (num(r, "z") == 0 && seenRoom.insert(int(ident(r, "id"))).second)
                    roomBoxes.push_back({num(r, "x0"), num(r, "y0"), num(r, "x1"), num(r, "y1"), ident(r, "building")});
        std::vector<int> where(folk.size(), -1);
        for (std::size_t i = 0; i < folk.size(); ++i) {
            const Json& p = *folk[i];
            if (!str(p, "sp").empty() || !flag(p, "alive")) continue;
            const auto v = vis.find(ident(p, "id"));
            if (v == vis.end()) continue;
            where[i] = roomAt(v->second.x, v->second.y);
            if (where[i] < 0) continue;
            RoomBox& rb = roomBoxes[std::size_t(where[i])];
            ++rb.all;
            if (str(p, "st") != "Sleep") ++rb.awake;
        }
        if (prof.on) { prof.ms["a.rooms"] += preciseMs() - tMark; tMark = preciseMs(); }
        std::unordered_map<long long, std::pair<int, int>> houses;   // building -> awake, all
        for (const RoomBox& rb : roomBoxes) {
            auto& hh = houses[rb.building];
            hh.first += rb.awake, hh.second += rb.all;
        }
        const auto open = roofMode == "auto" ? openBuildings() : std::vector<long long>{};
        auto roofed = [&](long long b) {   // its roof drawn: what is inside does not shine out
            return b >= 0 && roofMode != "none" && std::find(open.begin(), open.end(), b) == open.end();
        };
        auto workerNear = [&](double x, double y, double r, bool working) {
            for (const Json* p : folk) {
                if (!str(*p, "sp").empty() || !flag(*p, "alive")) continue;
                const auto v = vis.find(ident(*p, "id"));
                if (v == vis.end() || std::hypot(v->second.x - x, v->second.y - y) > r) continue;
                if (!working || str(*p, "st") == "Work") return true;
            }
            return false;
        };

        // fires, ovens, forges, shrines
        for (const Json* th : things) {
            const std::string type = (*th)[1].get<std::string>();
            const Json* L = atmos.lightOf(type);
            if (!L) continue;
            const double x = (*th)[2].get<double>(), y = (*th)[3].get<double>();
            const std::string when = str(*L, "when");
            double on = 1;
            if (when == "hearth") {
                const bool meal = (hour >= 5 && hour < 9) || (hour >= 11.5 && hour < 13.5) || (hour >= 17 && hour < 23.5);
                on = meal || workerNear(x, y, 2.5, true) ? 1.0 : 0.3;   // embers between meals
            } else if (when == "evening") on = hour >= 17.5 || hour < 1 || workerNear(x, y, 3, false) ? 1.0 : 0.0;
            else if (when == "worked") on = workerNear(x, y, 2.5, true) ? 1.0 : 0.15;
            if (on <= 0) continue;
            const int room = roomAt(x, y);
            const bool hidden = room >= 0 && roofed(roomBoxes[std::size_t(room)].building);
            WLight l;
            l.x = x, l.y = y, l.r = num(*L, "r", 5), l.i = hidden ? 0.0 : num(*L, "i", 1) * on, l.flicker = num(*L, "flicker", 0.2);
            rgbOf(*L, l.rgb);
            l.key = std::uint64_t((*th)[0].get<long long>());
            l.smoke = on >= 0.9 && atmos.smokes(type);   // under a roof: out of the chimney
            wlights.push_back(l);
        }
        if (prof.on) { prof.ms["a.fires"] += preciseMs() - tMark; tMark = preciseMs(); }
        // the windows of a house someone is in: lit while they are up, and in the evening
        if (const Json* W = atmos.lightOf("window"); W && k.lights > 0.05) {
            std::unordered_set<long long> done;
            for (const auto& [key, c] : chunks)
                for (const auto& e : arr(c.j, "edges")) {
                    if (num(e, "z") != 0 || str(e, "kind") != "window" || !flag(e, "built")) continue;
                    const double x = num(e, "x"), y = num(e, "y"), len = num(e, "len");
                    const bool hz = str(e, "axis") == "h";
                    if (!done.insert((long long)(x * 2) * 1000003 + (long long)(y * 2) * 7 + hz).second) continue;
                    const double cx = hz ? x + len / 2 : x, cy = hz ? y : y + len / 2;
                    // the room behind it; the light falls out the other way
                    int room = roomAt(hz ? cx : cx - 0.5, hz ? cy - 0.5 : cy);
                    double out = 1.0;
                    if (room < 0) room = roomAt(hz ? cx : cx + 0.5, hz ? cy + 0.5 : cy), out = -1.0;
                    if (room < 0) continue;
                    if (roomAt(hz ? cx : cx + 0.5 * out, hz ? cy + 0.5 * out : cy) >= 0) out = 0;   // between two rooms
                    const auto hh = houses[roomBoxes[std::size_t(room)].building];
                    const bool lit = hh.first > 0 || (hh.second > 0 && hour >= 16 && hour < 22.5);
                    if (!lit) continue;
                    WLight l;
                    l.x = cx + (hz ? 0 : out * 1.2), l.y = cy + (hz ? out * 1.2 : 0);
                    l.r = num(*W, "r", 3.8), l.i = num(*W, "i", 0.7), l.flicker = num(*W, "flicker", 0.08);
                    rgbOf(*W, l.rgb);
                    l.key = std::uint64_t(x * 131 + y * 7919);
                    wlights.push_back(l);
                    float sx, sy;
                    const double m = 10.0 / T, th = 2.0 / T;
                    toScreen(hz ? x + m : x - th / 2, hz ? y - th / 2 : y + m, sx, sy);
                    panes.push_back({sx, sy, float((hz ? len - 2 * m : th) * tp), float((hz ? th : len - 2 * m) * tp), float(l.i)});
                }
            // a candle in the rooms one sees into
            for (const RoomBox& rb : roomBoxes)
                if (rb.awake > 0 && !roofed(rb.building)) {
                    WLight l;
                    l.x = (rb.x0 + rb.x1) / 2, l.y = (rb.y0 + rb.y1) / 2;
                    l.r = 1.5 + 0.6 * std::max(rb.x1 - rb.x0, rb.y1 - rb.y0), l.i = 0.55, l.flicker = 0.12;
                    rgbOf(*W, l.rgb);
                    l.key = std::uint64_t(l.x * 31 + l.y * 17);
                    wlights.push_back(l);
                }
        }
        if (prof.on) { prof.ms["a.windows"] += preciseMs() - tMark; tMark = preciseMs(); }
        // a torch in the hand of whoever is out at night
        if (const Json* Tl = atmos.lightOf("torch"); Tl && k.lights > 0.45)
            for (std::size_t i = 0; i < folk.size(); ++i) {
                const Json& p = *folk[i];
                if (where[i] >= 0 || !str(p, "sp").empty() || !flag(p, "alive") || flag(p, "down") || str(p, "st") == "Sleep") continue;
                const auto v = vis.find(ident(p, "id"));
                if (v == vis.end()) continue;
                WLight l;
                l.x = v->second.x + 0.35, l.y = v->second.y - 0.4;
                l.r = num(*Tl, "r", 5), l.i = num(*Tl, "i", 0.85) * std::min(1.0, (k.lights - 0.45) * 4), l.flicker = num(*Tl, "flicker", 0.3);
                rgbOf(*Tl, l.rgb);
                l.key = std::uint64_t(ident(p, "id"));
                wlights.push_back(l);
                torches.push_back({v->second.x, v->second.y, double(ident(p, "id"))});
            }
        // lights the sim gives (fire, magic: [{x, y, r, rgb, i, flicker}]) when it does
        // AL-115: the sim's own fire, magic, steam (/api/state world_fx, metres of the world)
        const Json wfx = clock.value("world_fx", Json::object());
        fxFlames.clear();
        for (const auto& f : wfx.value("fx", Json::array())) {
            if (!f.is_object()) continue;
            const std::string kind = str(f, "kind");
            const double x = num(f, "x"), y = num(f, "y"), st = std::clamp(num(f, "strength", 1), 0.0, 1.5);
            const std::uint64_t key = std::uint64_t(x * 977 + y * 31) ^ 0x5bd1e995u;
            if (kind == "flame") {
                WLight l;
                l.x = x, l.y = y, l.r = 3 + 4 * st, l.i = std::min(1.0, 0.6 + 0.4 * st), l.flicker = 0.45, l.key = key;
                l.rgb[0] = 1.0, l.rgb[1] = 0.55, l.rgb[2] = 0.2;
                wlights.push_back(l);
                fxFlames.push_back({x, y, st});
                atmos.addSmoke(x, y - 0.3, key, st, 2);
            } else if (kind == "steam") atmos.addSmoke(x, y, key, st, 1);
            else if (kind == "smoke") atmos.addSmoke(x, y, key, st, 0);
        }
        for (const auto& sl : wfx.value("lights", clock.value("lights", Json::array()))) {
            if (!sl.is_object()) continue;
            WLight l;
            l.x = num(sl, "x"), l.y = num(sl, "y"), l.r = num(sl, "r", 4), l.i = num(sl, "i", 1), l.flicker = num(sl, "flicker", 0.2);
            rgbOf(sl, l.rgb);
            l.key = std::uint64_t(l.x * 977 + l.y * 31);
            wlights.push_back(l);
        }

        // the ground: wet, snow; then the sun's shadows of things, people and houses
        if (prof.on) { prof.ms["a.fx"] += preciseMs() - tMark; tMark = preciseMs(); }
        timed("a.ground", [&] { atmos.drawGround(); });
        atmos.beginShadows();
        const double tA0 = prof.on ? preciseMs() : 0;
        const float s = float(sc);
        static const std::regex treeRe("tree|grove|pine");
        for (const Json* th : things) {
            const std::string type = (*th)[1].get<std::string>();
            const Json& look = thingLook(type);
            const std::string sn = str(look, "sprite");
            const bool isTree = std::regex_search(type, treeRe) || sn == "ob_tree" || sn == "ob_pine";
            const double hgt = atmos.heightOf(type, atmos.heightOf(isTree ? "tree" : "thing", 1.0));
            if (hgt <= 0.05) continue;
            float sx, sy;
            toScreen((*th)[2].get<double>(), (*th)[3].get<double>(), sx, sy);
            if (use3d())   // LR-179: the upright sprite's own shadow
                if (const std::string* tn = tallSprite(type, (*th)[0].get<long long>(), (*th)[2].get<double>(), (*th)[3].get<double>())) {
                    const Sprite up = sprite(*tn);
                    const double uh = up.src.h * spK(up) / T;
                    atmos.shadowSprite(up.tex, up.src, uprightRect(up, sx, sy, s), sy, float(k.shadowX * uh * tp), float(k.shadowY * uh * tp));
                    continue;
                }
            const Sprite sp = sprite(sn, look.value("recolour", Json()));
            if (!sp) continue;
            const SDL_FRect d = isTree ? SDL_FRect{sx - 8 * s, sy - 15 * s, 16 * s, 16 * s} : SDL_FRect{sx - 8 * s, sy - 8 * s, 16 * s, 16 * s};
            atmos.shadowSprite(sp.tex, sp.src, d, isTree ? sy : sy + 6 * s, float(k.shadowX * hgt * tp), float(k.shadowY * hgt * tp));
        }
        if (prof.on) prof.ms["a.shThings"] += preciseMs() - tA0;
        const double tA1 = prof.on ? preciseMs() : 0;
        const bool decorGpu = gpuShadows() && drawShadowsGpu(k.shadowX, k.shadowY);   // LR-194
        for (const Chunk::Decor* dc : decorGpu ? std::vector<const Chunk::Decor*>{} : shadowDecor) {   // LR-179: scattered trees and boulders
            const Sprite up = sprite(*dc->sprite);
            if (!up) continue;
            float sx, sy;
            toScreen(dc->x, dc->y, sx, sy);
            const double uh = up.src.h * spK(up) / T;
            atmos.shadowSprite(up.tex, up.src, uprightRect(up, sx, sy, s), sy, float(k.shadowX * uh * tp), float(k.shadowY * uh * tp));
        }
        if (prof.on) prof.ms["a.shDecor"] += preciseMs() - tA1;
        const double tA2 = prof.on ? preciseMs() : 0;
        for (const Json* p : folk) {
            const auto v = vis.find(ident(*p, "id"));
            if (v == vis.end()) continue;
            Sprite img;
            SDL_FRect d;
            float foot;
            bool beast;
            if (!pawnLook(*p, v->second, sc, img, d, foot, beast)) continue;
            const double hgt = atmos.heightOf(beast ? "beast" : "pawn", beast ? 1.0 : 1.7);
            atmos.shadowSprite(img.tex, img.src, d, foot, float(k.shadowX * hgt * tp), float(k.shadowY * hgt * tp));
        }
        if (prof.on) prof.ms["a.shFolk"] += preciseMs() - tA2;
        {
            std::unordered_set<long long> seen;
            const double hgt = atmos.heightOf("roof", 3.2);
            for (const auto& [key, c] : chunks)
                for (const auto& r : arr(c.j, "roofs")) {   // z: the roof's step up to the ridge
                    const long long rk = (long long)num(r, "x") * 100003 + (long long)num(r, "y");
                    if (!seen.insert(rk).second) continue;
                    atmos.shadowBox(num(r, "x"), num(r, "y"), num(r, "x") + num(r, "len"), num(r, "y") + num(r, "len"),
                                    hgt + 0.9 * std::max(0.0, num(r, "z") - 1));
                }
        }
        if (prof.on) prof.ms["a.shDecorFolkRoofs"] += preciseMs() - tA1;
        timed("a.endShadows", [&] { atmos.endShadows(); });
        // at night the people by a fire cast a shadow away from it
        if (k.lights > 0.3)
            for (const Json* p : folk) {
                const auto v = vis.find(ident(*p, "id"));
                if (v == vis.end()) continue;
                const WLight* best = nullptr;
                double bd = 1e9;
                for (const WLight& l : wlights) {
                    if (l.i < 0.3 || l.key == std::uint64_t(ident(*p, "id"))) continue;
                    const double d = std::hypot(v->second.x - l.x, v->second.y - l.y);
                    if (d < l.r * 0.9 && d > 0.3 && d < bd) bd = d, best = &l;
                }
                if (!best) continue;
                Sprite img;
                SDL_FRect d;
                float foot;
                bool beast;
                if (!pawnLook(*p, v->second, sc, img, d, foot, beast)) continue;
                const double dx = (v->second.x - best->x) / bd, dy = (v->second.y - best->y) / bd;
                const double len = (beast ? 1.0 : 1.7) * tp * (0.35 + 0.9 * bd / best->r);
                const float a = float(0.5 * k.lights * best->i * (1 - bd / (best->r * 0.9)));
                atmos.fireShadow(img.tex, img.src, d, foot, float(dx * len), float(dy * len), a);
            }
    }

    void atmosEnd(double sc) {
        if (!atmos.enabled) return;
        const SkyNow& k = atmos.sky();
        for (const WLight& l : wlights) {
            if (l.smoke) atmos.addSmoke(l.x, l.y - 0.3, l.key, 1.0);
            if (l.i > 0.01) atmos.addLight(l.x, l.y, l.r, l.rgb, l.i, l.flicker, l.key);
        }
        atmos.drawAir();
        atmos.drawLight();
        // what shines by itself: the panes of lit windows, the flames of torches
        for (const auto& p : panes) atmos.glow(p[0], p[1], p[2], p[3], 1.0, 0.8, 0.45, p[4] * k.lights);
        const float s = float(sc);
        for (const auto& tch : torches) {
            float sx, sy;
            toScreen(tch[0], tch[1], sx, sy);
            const double f = atmos.flick(std::uint64_t(tch[2]), 0.5);
            atmos.glow(sx + 5 * s, sy - 13 * s, 1.5f * s, 1 * s, 0.45, 0.3, 0.18, 1.0);              // the stick
            atmos.glow(sx + 5 * s, sy - float(15 + f) * s, 1.5f * s, float(2 + f) * s, 1.0, 0.62, 0.2, 0.95);   // the flame
            atmos.glow(sx + 5.25f * s, sy - 14.5f * s, 1 * s, 1 * s, 1.0, 0.95, 0.6, 1.0);
        }
        for (const auto& f : fxFlames) {   // tongues of the sim's fires
            float sx, sy;
            toScreen(f[0], f[1], sx, sy);
            const std::uint64_t key = std::uint64_t(f[0] * 977 + f[1] * 31);
            for (int k = 0; k < 3; ++k) {
                const double fl = atmos.flick(key + k * 131, 0.8);
                const float w = float((2.5 + f[2] * 2) * s), hgt = float((4 + f[2] * 5) * fl * s), ox = float((k - 1) * 3) * s;
                atmos.glow(sx + ox - w / 2, sy - hgt, w, hgt, 1.0, 0.45 + 0.15 * k, 0.12, 0.85);
                atmos.glow(sx + ox - w / 4, sy - hgt * 0.6f, w / 2, hgt * 0.6f, 1.0, 0.9, 0.5, 0.9);
            }
        }
        atmos.drawPrecip();
    }

    void drawNight() {
        const std::string tm = str(clock, "time");
        int hh = 12, mm = 0;
        if (const auto colon = tm.find(':'); colon != std::string::npos) hh = std::atoi(tm.c_str()), mm = std::atoi(tm.c_str() + colon + 1);
        const double h = hh + mm / 60.0;
        double a = 0;
        if (h >= 21 || h < 4.5) a = 0.55;
        else if (h >= 19.5) a = 0.55 * (h - 19.5) / 1.5;
        else if (h < 6) a = 0.55 * (6 - h) / 1.5;
        if (a > 0) fill(0, 0, mapW(), mapH(), ui::Colour::rgb(14, 18, 48, float(a)));
        const Json w = clock.value("weather", Json::object());
        if (num(w, "rain") > 0.5 && !glyphs) {
            SDL_SetRenderDrawColorFloat(ren, 170 / 255.f, 190 / 255.f, 220 / 255.f, 0.35f);
            const double t = nowMs() / 40;
            const float d = float(dpr());
            for (int i = 0; i < 160; ++i) {
                const float x = float(std::fmod(idHash(i, 9) % std::max(1, int(mapW())) + t * 3, mapW()));
                const float y = float(std::fmod(idHash(i, 5) % std::max(1, int(mapH())) + t * 9, mapH()));
                SDL_RenderLine(ren, x, y, x - 4 * d, y + 10 * d);
            }
        }
    }

    // ======================================================================
    // the interface
    void portrait(const Json& p, float x, float y, float size) {
        fill(x, y, size, size, kLeatherD);
        if (!str(p, "sp").empty()) {
            int n = 0;
            if (const Sprite b = beastArt(str(p, "sp"), 'E', n)) blit(b, x + size * 0.05f, y + size * 0.05f, size * 0.9f, size * 0.9f);   // LR-170
            else blit(beastSprite(str(p, "sp"), 'E'), x + size * 0.1f, y + size * 0.1f, size * 0.8f, size * 0.8f);
            return;
        }
        if (FigureSpec fig; figureSpec(p, fig)) {   // LR-165: the head and shoulders of the figure
            Sprite img = figureSprite(fig, 'S', PawnPose{});
            if (img && lpcCovers(fig)) {   // LR-175: the head square of the LPC frame
                const LpcPlace L = lpcPlace(fig);
                img.src.x += float(L.portX), img.src.y += float(L.portY);
                img.src.w = img.src.h = float(L.portSize);
                blit(img, x, y, size, size);
            } else if (img) {
                const Json& F = figureData();
                const Json& P = F["peoples"].contains(fig.people) ? F["peoples"][fig.people] : Json::object();
                const Json& cv = F.value(P.value("cen", false) ? "canvas_cen" : "canvas", Json::object());
                const float sy = float(P.value("t", Json::object()).value("sy", 1.0)) * (fig.child ? 0.62f : 1.0f);
                const float headTop = float(cv.value("oy", 24)) + 66.0f - 44.0f * sy - 22.0f - 6.0f;
                const float side = 44.0f;
                img.src.x += float(cv.value("ox", 24)) + 24.0f - side / 2;
                img.src.y += std::max(0.0f, headTop);
                img.src.w = img.src.h = side;
                blit(img, x, y, size, size);
            }
            return;
        }
        blit(pawnSprite(pawnSpec(p), 'S', 0), x, y, size, size);
    }
    std::string actOf(const Json& p) const {
        if (!str(p, "act").empty()) return str(p, "act");
        if (!str(p, "goal").empty()) return str(p, "goal");
        return L("ui2d.idle");
    }
    // --- LR-137: the pixel HUD ---------------------------------------------------------------
    // where (wx, wy) is: the settlement near it, then the room there or the ground
    std::string placeOf(double wx, double wy) const {
        std::string town;
        double bd = 350.0 * 350.0;
        for (const auto& s : ST.value("settlements", Json::array())) {
            const double dx = num(s, "x") - wx, dy = num(s, "y") - wy, d2 = dx * dx + dy * dy;
            if (d2 < bd) bd = d2, town = str(s, "name");
        }
        const int cx = int(std::floor(wx)), cy = int(std::floor(wy));
        std::string where;
        const Json rooms = ST.value("rooms", Json::object());
        for (const auto& [k, c] : chunks) {
            const int x0 = int(num(c.j, "x0")), y0 = int(num(c.j, "y0")), w = int(num(c.j, "w")), h = int(num(c.j, "h"));
            if (cx < x0 || cy < y0 || cx >= x0 + w || cy >= y0 + h) continue;
            for (const auto& r : arr(c.j, "rooms"))
                if (num(r, "z") == 0 && cx >= num(r, "x0") && cx < num(r, "x1") && cy >= num(r, "y0") && cy < num(r, "y1")) {
                    const std::string ty = str(r, "type");
                    where = rooms.contains(ty) && rooms[ty].is_string() ? rooms[ty].get<std::string>() : ty;
                }
            if (where.empty()) {
                const std::string g = str(c.j, "ground");
                const std::size_t i = std::size_t(cy - y0) * std::size_t(w) + std::size_t(cx - x0);
                const Json names = ST.value("ground", Json::array());
                if (i < g.size()) {
                    const int gi = g[i] - 'a';
                    if (gi >= 0 && gi < int(names.size()) && names[std::size_t(gi)].is_string())
                        where = L("ui2d.place." + names[std::size_t(gi)].get<std::string>());
                }
            }
            break;
        }
        if (town.empty()) town = L("ui2d.place.wild");
        return where.empty() ? town : town + "  >  " + where;
    }
    std::string moodletIcon(const Json& m) const {
        const std::string id = str(m, "id");
        for (const auto& e : HUD.value("moodlets", Json::array()))
            if (e.is_array() && e.size() >= 2) try {
                    if (std::regex_search(id, std::regex(e[0].get<std::string>()))) return e[1].get<std::string>();
                } catch (...) {
                }
        return HUD.value(num(m, "v") >= 0 ? "moodlet_good" : "moodlet_bad", "");
    }
    std::string hoursText(double h) const {
        if (h < 0) return L("ui2d.hud.lasting");
        return L("ui2d.hud.hours", {{"n", std::to_string(int(std::ceil(h)))}});
    }
    std::string signedPct(double v) const { return (v >= 0 ? "+" : "-") + std::to_string(int(std::lround(std::abs(v) * 100))); }
    void tip(const ui::Rect& r, const std::string& t) {
        if (r.contains(in.mouseX, in.mouseY)) tipText = t;
    }
    // the led person's frame (WoW's player frame): the portrait, the name and health / strength
    // in pips, no taller than the portrait (LR-145: what ails them is in the column, the rest in the sheet)
    float heroW() const { return 250 * U; }   // the hero frame's width
    float drawHero(float x, float y) {
        const Json& d = selId == me ? selCard : meCard;
        const Json* pp = person(me);
        if (!pp || !d.is_object()) return 0;
        const float p = px(), r0 = rim() + 2 * U, w = heroW(), port = 56 * U, rowH = 18 * U;
        const float h = 2 * r0 + port;
        carved({x, y, w, h});
        const float ix = x + r0, iy = y + r0;
        well({ix, iy, port, port});
        portrait(*pp, ix + p, iy + p, port - 2 * p);
        const float tx = ix + port + 8 * U, tw = x + w - r0 - tx;
        text(tx, iy, ui.fit(str(d, "name"), tw, fs(16 * U)), kGold, 16 * U, true);
        const double hp = num(d, "hp", 1), st = 1 - num(d, "fatigue");
        struct Row {
            const char* key;
            double v;
            ui::Colour c;
        };
        const Row rows[] = {{"health", hp, kBad}, {"strength", st, kMid}};
        float ry = iy + port - 2 * rowH;
        for (const Row& r : rows) {
            const std::string ic = HUD["vitals"].value(r.key, "");
            icon(ic, tx, ry + (rowH - iconSize()) / 2);
            const float gw = pips(tx + iconSize() + 4 * U, ry + (rowH - 5 * p) / 2, 10, r.v, r.c);
            const std::string n = std::to_string(int(std::lround(r.v * 100)));
            text(tx + iconSize() + 8 * U + gw, ry + 2 * U, n, kText, 13 * U);
            tip({tx, ry, tw, rowH}, L(std::string("ui2d.hud.") + r.key) + ": " + n);
            ry += rowH;
        }
        ui.claim({x, y, w, h});
        return h;
    }
    // the selected other person (WoW's target frame)
    void drawTarget(float x, float y) {
        if (selId < 0 || selId == me || !selCard.is_object()) return;
        const Json* pp = person(selId);
        if (!pp) return;
        const float p = px(), r0 = rim() + 2 * U, w = 250 * U, port = 40 * U, h = 2 * r0 + port;
        carved({x, y, w, h});
        well({x + r0, y + r0, port, port});
        portrait(*pp, x + r0 + p, y + r0 + p, port - 2 * p);
        const float tx = x + r0 + port + 6 * U, tw = x + w - r0 - tx;
        text(tx, y + r0, ui.fit(str(selCard, "name"), tw, fs(13 * U)), kText, 13 * U, true);
        icon(HUD["vitals"].value("health", ""), tx, y + r0 + 16 * U);
        pips(tx + iconSize() + 3 * U, y + r0 + 16 * U + (iconSize() - 5 * p) / 2, 10, num(selCard, "hp", 1), kBad);
        text(tx, y + r0 + 30 * U, ui.fit(actOf(selCard), tw, fs(11 * U)), kDim, 11 * U);
    }
    // the led person's dynasty as party frames; a click selects and looks
    void drawParty(float x, float y) {
        const Json* mp = person(me);
        if (!mp) return;
        const std::string fam = str(*mp, "fam");
        std::vector<const Json*> kin;
        for (const Json& p : people)
            if (ident(p, "id") != me && str(p, "sp").empty() && flag(p, "alive") && !fam.empty() && str(p, "fam") == fam) kin.push_back(&p);
        if (kin.empty()) return;
        std::stable_sort(kin.begin(), kin.end(), [](const Json* a, const Json* b) { return num(*a, "age") > num(*b, "age"); });
        const Json& card = selId == me ? selCard : meCard;
        const std::string famn = card.is_object() && !str(card, "famn").empty() ? str(card, "famn") : fam;
        text(x + 2 * U, y, L("ui2d.hud.dynasty", {{"name", famn}}), kGold, 12 * U, true);
        y += 18 * U;
        const float p = px(), w = heroW(), h = 38 * U, port = 28 * U;
        int i = 0;
        for (const Json* k : kin) {
            if (i++ >= 7 || y + h > mapH() - 80 * U) break;
            const long long id = ident(*k, "id");
            const ui::Rect r{x, y, w, h};
            plate(r, id == selId);
            well({x + 2 * p + 2 * U, y + (h - port) / 2, port, port});
            portrait(*k, x + 3 * p + 2 * U, y + (h - port) / 2 + p, port - 2 * p);
            const float tx = x + 2 * p + port + 7 * U, tw = x + w - 2 * p - tx;
            text(tx, y + 3 * U, ui.fit(str(*k, "name"), tw, fs(12 * U)), kText, 12 * U);
            const float gw = pips(tx, y + 22 * U, 8, num(*k, "hp", 1), kBad);
            text(tx + gw + 5 * U, y + 19 * U, ui.fit(actOf(*k), tw - gw - 5 * U, fs(10 * U)), kDim, 10 * U);
            if (r.contains(in.mouseX, in.mouseY)) {
                tipText = str(*k, "name") + " · " + actOf(*k);
                if (in.pressed && !screens->any()) {
                    select(id);
                    if (vis.count(id)) camX = vis[id].x, camY = vis[id].y;
                }
            }
            y += h + 3 * U;
        }
    }
    // where the led person (or the camera) is: settlement > room or ground
    float drawPlace(float x, float y) {
        double wx = camX, wy = camY;
        if (const Json* mp = person(me)) {
            wx = num(*mp, "x"), wy = num(*mp, "y");
            if (vis.count(me)) wx = vis[me].x, wy = vis[me].y;
        }
        const std::string s = placeOf(wx, wy);
        const float h = 24 * U, w = textW(s, 13 * U) + iconSize() + 20 * U;
        parchBox({x, y, w, h});
        icon("hud_pin", x + 5 * U, y + (h - iconSize()) / 2);
        text(x + iconSize() + 11 * U, y + (h - textH(13 * U)) / 2, s, kInk, 13 * U);
        ui.claim({x, y, w, h});
        return h;
    }

    // a fold row of the column: an arrow, a gold label, a note on the right; a click opens / shuts it
    bool foldRow(const std::string& id, float x, float& y, float w, const std::string& label, const std::string& note) {
        const float h = 20 * U;
        const bool open = !folded.count(id);
        const ui::Rect r{x, y, w, h};
        well(r);
        const bool over = r.contains(in.mouseX, in.mouseY);
        text(x + 5 * U, y + 3 * U, open ? "v" : ">", kGold, 12 * U);
        text(x + 18 * U, y + 3 * U, label, over ? kText : kGold, 13 * U);
        if (!note.empty()) text(x + w - 5 * U - textW(note, 11 * U), y + 4 * U, note, kDim, 11 * U);
        if (over && in.pressed && !screens->any()) {
            if (open) folded.insert(id);
            else folded.erase(id);
        }
        y += h + 3 * U;
        return open;
    }
    void drawSide() {
        const ui::Rect side{mapW(), 0, sideW(), mapH()};
        carved(side);
        const float r0 = rim() + 3 * U, x = side.x + r0, w = side.w - 2 * r0;
        // LR-145: the screens as icon buttons (hud2d.json "screens", the key letter in the corner,
        // the name in the hint), the menu apart on the right with its own label
        const float bh = 42 * U, gap = 3 * U, mw = 58 * U;
        std::vector<std::pair<std::string, std::string>> tabs;
        std::string menuKey;
        for (const auto& sk : screens->columnScreens())
            if (sk.first == "menu") menuKey = sk.second;
            else tabs.push_back(sk);
        const float bw = std::floor((w - mw - 8 * U - gap * float(tabs.size() - 1)) / float(tabs.size()));
        const Json scrIcons = HUD.value("screens", Json::object());
        for (size_t i = 0; i < tabs.size(); ++i) {
            const auto& [id, k] = tabs[i];
            const ui::Rect r{x + float(i) * (bw + gap), r0, bw, bh};
            if (ui.toggle(ui::widgetId("side.screen", int(i)), r, "", screens->isOpen(id))) screens->openScreen(id);
            const float is = 2 * iconSize();
            icon(scrIcons.value(id, ""), r.x + (r.w - is) / 2, r.y + (r.h - is) / 2 + 5 * U, is);
            text(r.x + 3 * U, r.y + 1 * U, k, kInk, 10 * U);
            tip(r, L("ui2d.screen." + id) + " (" + k + ")");
        }
        {
            const ui::Rect r{x + w - mw, r0, mw, bh};
            if (ui.button(ui::widgetId("side.menu"), r, "", hexc("#b8683a"), kInk)) screens->openScreen("menu");
            const float p = px(), lw = 11 * p, lx = r.x + (r.w - lw) / 2;
            for (int i = 0; i < 3; ++i) fill(lx, r.y + 7 * U + float(i) * 3 * p, lw, p, kInk);
            const std::string ml = L("ui2d.screen.menu");
            text(r.x + (r.w - textW(ml, 11 * U)) / 2, r.y + r.h - textH(11 * U) - 3 * U, ml, kInk, 11 * U);
            tip(r, ml + " (" + menuKey + ")");
        }
        const float cy = r0 + bh + 8 * U;
        drawCard({x, cy, w, side.bottom() - cy - r0});
    }
    // words over as many lines as they need inside `width`
    std::vector<std::string> wrap(const std::string& s, float width, float px) const override {
        std::vector<std::string> out;
        std::string line, word;
        std::istringstream ws(s);
        while (ws >> word) {
            const std::string tried = line.empty() ? word : line + " " + word;
            if (!line.empty() && textW(tried, px) > width) {
                out.push_back(line);
                line = word;
            } else line = tried;
        }
        if (!line.empty() || out.empty()) out.push_back(line);
        for (auto& l : out) l = ui.fit(l, width, fs(px));
        return out;
    }
    float parchLines(float x, float y, float w, const std::vector<std::string>& ls, float px) override {
        std::vector<std::string> rows;
        for (const auto& l : ls)
            for (auto& r : wrap(l, w - 16 * U, px)) rows.push_back(r);
        const float lh = textH(px) + 5 * U, h = rows.size() * lh + 8 * U;
        parchBox({x, y, w, h});
        float yy = y + 5 * U;
        for (const auto& r : rows) {
            text(x + 8 * U, yy, r, kInk, px);
            yy += lh;
        }
        return h;
    }
    float chips(float x, float y, float w, const std::vector<std::string>& items) override {
        float cx = x, cy = y;
        const float px = 13 * U, h = textH(px) + 8 * U;
        for (const auto& it : items) {
            const float cw = std::min(w, textW(it, px) + 12 * U);
            if (cx + cw > x + w && cx > x) cx = x, cy += h + 4 * U;
            fill(cx, cy, cw, h, kLeatherD);
            frame(cx, cy, cw, h, kBronze.withAlpha(0.6f), 1);
            text(cx + 6 * U, cy + 4 * U, ui.fit(it, cw - 12 * U, fs(px)), kText, px);
            cx += cw + 4 * U;
        }
        return cy + h - y;
    }
    // the column's card of the selected person: who and what now, the needs by tier
    // (hud2d.json tiers, each folds) and the thoughts. The rest is in the sheet (C).
    void drawCard(const ui::Rect& r) {
        const Json& d = selCard;
        const Json* p = person(selId);
        if (!d.is_object() || !p) {
            parchLines(r.x, r.y, r.w, {L("ui2d.nobody")}, 13 * U);
            return;
        }
        const ui::Rect c = ui.beginScroll(ui::widgetId("side.card"), r);
        float y = c.y;
        const float w = c.w - 2 * U, x = c.x, pp = px();
        const bool human = str(*p, "sp").empty();
        // who: one line, the name and lead / release (the portrait and the rest are in the
        // frames over the map and in the sheet, LR-145)
        float bw = 0;
        // LR-138: one leads only one's own kin
        // LR-192: no letting go of one's own person; only another kin is led
        if (human && flag(d, "alive") && ident(d, "id") != me && (!d.contains("lead") || flag(d, "lead"))) {
            const long long id = ident(d, "id");
            const std::string lbl = L("ui2d.lead");
            bw = textW(lbl, 12 * U) + 16 * U;
            if (ui.button(ui::widgetId("card.lead"), {x + w - bw, y, bw, 20 * U}, lbl)) {
                cmdToast({{"op", "cmd"}, {"type", "take_control"}, {"args", {{"id", id}}}});
                poll();
            }
        }
        text(x + 2 * U, y + 2 * U, ui.fit(str(d, "name"), w - bw - 8 * U, fs(14 * U)), kGold, 14 * U, true);
        y += 24 * U;
        if (!flag(d, "alive")) {
            std::string dead = L("ui2d.dead");
            if (!str(d, "cause").empty()) dead += ": " + str(d, "cause");
            y += parchLines(x, y, w, {dead}, 12 * U) + 5 * U;
        }
        // now: the act and what it is for, one parchment line
        {
            std::string now = L("ui2d.doing") + ": " + (str(d, "act").empty() ? L("ui2d.idle") : str(d, "act"));
            if (!str(d, "goal").empty()) now += "  >  " + str(d, "goal");
            const float h = 20 * U;
            parchBox({x, y, w, h});
            text(x + 5 * U, y + (h - textH(12 * U)) / 2, ui.fit(now, w - 10 * U, fs(12 * U)), kInk, 12 * U);
            tip({x, y, w, h}, now);
            y += h + 5 * U;
        }
        // LR-145: the condition as chips: wounds, bleeding, worn out (was in the hero frame)
        {
            std::vector<std::pair<std::string, ui::Colour>> cond;
            bool bleeding = false;
            for (const auto& wd : arr(d, "wounds")) {
                std::string t = str(wd, "sev");
                if (!str(wd, "zone").empty()) t += (t.empty() ? "" : ", ") + str(wd, "zone");
                if (!t.empty()) cond.push_back({t, hexc("#e06048")});
                bleeding = bleeding || flag(wd, "bleeding");
            }
            if (bleeding) cond.push_back({L("ui2d.hud.bleeding"), hexc("#e06048")});
            if (num(d, "fatigue") > 0.7) cond.push_back({L("ui2d.hud.tired"), kGold});
            float cx = x;
            const float px = 11 * U, ch = textH(px) + 6 * U;
            for (const auto& [t, col] : cond) {
                const float cw = std::min(w, textW(t, px) + 10 * U);
                if (cx + cw > x + w && cx > x) cx = x, y += ch + 3 * U;
                well({cx, y, cw, ch});
                text(cx + 5 * U, y + 3 * U, ui.fit(t, cw - 10 * U, fs(px)), col, px);
                cx += cw + 3 * U;
            }
            if (!cond.empty()) y += ch + 6 * U;
        }
        // needs by tier: the tier's row shows its worst need, opened it lists them
        const Json& needs = arr(d, "needs");
        if (!needs.empty()) {
            text(x + 2 * U, y, L("ui2d.needs"), kGold, 13 * U, true);
            y += 19 * U;
            std::set<std::string> placed;
            // a need that matters little to this person (care, LR-140: grace of a non-believer) is dimmed
            auto careless = [](const Json& n) { return n.contains("care") && n["care"].is_number() && n["care"].get<double>() < 0.3; };
            auto tierRows = [&](const std::string& tid, const std::string& title, double sat,
                                const std::vector<std::pair<const Json*, std::string>>& list) {
                if (list.empty()) return;
                double worst = 1;
                for (const auto& [n, ic] : list)
                    if (!careless(*n)) worst = std::min(worst, num(*n, "v"));
                if (sat >= 0) worst = sat;   // the sim's own measure of the tier
                // a fold row with the worst need's pips inside
                const float h = 20 * U;
                const bool open = !folded.count("tier." + tid);
                const ui::Rect rr{x, y, w, h};
                well(rr);
                const bool over = rr.contains(in.mouseX, in.mouseY);
                text(x + 5 * U, y + 3 * U, open ? "v" : ">", kGold, 12 * U);
                text(x + 18 * U, y + 3 * U, title, over ? kText : kGold, 13 * U);
                const std::string wn = std::to_string(int(std::lround(worst * 100)));
                text(x + w - 5 * U - textW(wn, 11 * U), y + 4 * U, wn, kDim, 11 * U);
                pips(x + w - 40 * U - 5 * 4 * pp, y + (h - 4 * pp) / 2, 5, worst, tone(worst));
                if (over && in.pressed && !screens->any()) {
                    if (open) folded.insert("tier." + tid);
                    else folded.erase("tier." + tid);
                }
                y += h + 2 * U;
                if (!open) return;
                for (const auto& [n, ic] : list) {
                    const double v = num(*n, "v");
                    const float rh = 19 * U;
                    icon(ic, x + 12 * U, y + (rh - iconSize()) / 2);
                    const std::string vn = std::to_string(int(std::lround(v * 100)));
                    const ui::Colour nc = careless(*n) ? kDim : v < 0.6 ? kGold : kText;
                    text(x + 12 * U + iconSize() + 5 * U, y + 3 * U, ui.fit(str(*n, "name"), w - 120 * U, fs(12 * U)), nc, 12 * U);
                    pips(x + w - 40 * U - 5 * 4 * pp, y + (rh - 4 * pp) / 2, 5, v, tone(v));
                    text(x + w - 5 * U - textW(vn, 11 * U), y + 4 * U, vn, kDim, 11 * U);
                    y += rh;
                }
                y += 3 * U;
            };
            // the icons by need id (hud2d.json)
            std::map<std::string, std::string> needIcon;
            for (const auto& t : HUD.value("tiers", Json::array()))
                for (const auto& e : arr(t, "needs"))
                    if (e.is_array() && e.size() >= 2) needIcon[e[0].get<std::string>()] = e[1].get<std::string>();
            auto iconOf = [&](const std::string& id) {
                const auto it = needIcon.find(id);
                return it != needIcon.end() ? it->second : HUD.value("other_need", "");
            };
            auto take = [&](const std::string& id, std::vector<std::pair<const Json*, std::string>>& list) {
                for (const auto& n : needs)
                    if (str(n, "id") == id && !placed.count(id)) {
                        list.push_back({&n, iconOf(id)});
                        placed.insert(id);
                    }
            };
            if (const Json& tiers = arr(d, "tiers"); !tiers.empty()) {
                // LR-140: the sim's tiers, in the pyramid's order, with their names and fill
                for (const auto& t : tiers) {
                    std::vector<std::pair<const Json*, std::string>> list;
                    for (const auto& id : arr(t, "needs"))
                        if (id.is_string()) take(id.get<std::string>(), list);
                    tierRows(str(t, "id"), str(t, "name"), t.contains("sat") && t["sat"].is_number() ? t["sat"].get<double>() : -1, list);
                }
            } else
                for (const auto& t : HUD.value("tiers", Json::array())) {   // an older sim: the tiers of hud2d.json
                    std::vector<std::pair<const Json*, std::string>> list;
                    for (const auto& e : arr(t, "needs"))
                        if (e.is_array() && !e.empty()) take(e[0].get<std::string>(), list);
                    tierRows(str(t, "id"), L("ui2d.tier." + str(t, "id")), -1, list);
                }
            std::vector<std::pair<const Json*, std::string>> rest;
            for (const auto& n : needs)
                if (!placed.count(str(n, "id"))) rest.push_back({&n, iconOf(str(n, "id"))});
            tierRows("other", L("ui2d.tier.other"), -1, rest);
            y += 3 * U;
        }
        // thoughts
        const Json& moods = arr(d, "moodlets");
        if (!moods.empty()) {
            double sum = 0;
            for (const auto& m : moods) sum += num(m, "v");
            if (foldRow("thoughts", x, y, w, L("ui2d.hud.thoughts"), signedPct(sum))) {
                for (const auto& m : moods) {
                    const float rh = 19 * U;
                    const double v = num(m, "v");
                    icon(moodletIcon(m), x + 4 * U, y + (rh - iconSize()) / 2);
                    const std::string vs = signedPct(v);
                    text(x + iconSize() + 8 * U, y + 3 * U, vs, v >= 0 ? hexc("#8ac85a") : hexc("#e06048"), 12 * U);
                    const std::string hrs = hoursText(num(m, "h", -1));
                    text(x + iconSize() + 40 * U, y + 3 * U, ui.fit(str(m, "name"), w - iconSize() - 48 * U - textW(hrs, 11 * U), fs(12 * U)), kText, 12 * U);
                    text(x + w - textW(hrs, 11 * U), y + 4 * U, hrs, kDim, 11 * U);
                    y += rh;
                }
                y += 3 * U;
            }
        }
        ui.endScroll(y);
    }
    void drawBar() {
        const ui::Rect b{0, mapH(), float(W), barH()};
        carved(b);
        const float pad = rim() + 2 * U, h = b.h - 2 * pad, y = b.y + pad;
        float x = b.right() - pad;
        auto btn = [&](const char* id, const std::string& label, float w, bool on) {
            x -= w;
            const bool hit = ui.toggle(ui::widgetId(id), {x, y, w, h}, label, on);
            x -= 3 * U;
            return hit;
        };
        if (btn("bar.follow", L("ui2d.follow"), 84 * U, follow)) follow = lr::client2d::cameraFollowAfter(follow, lr::client2d::CamEvent::Toggle, selId >= 0 || me >= 0);
        if (btn("bar.mode", L(glyphs ? "ui2d.mode.glyphs" : "ui2d.mode.sprites"), 84 * U, false)) glyphs = !glyphs;
        if (btn("bar.roofs", L("ui2d.roofs." + roofMode), 104 * U, false)) cycleRoofs();
        if (btn("bar.zoom", L("ui2d.zoom", {{"n", std::to_string(zoom)}}), 64 * U, false)) zoom = zoom % 3 + 1;
        if (btn("bar.faster", "+", 24 * U, false)) setSpeed(1);
        {
            const std::string sp = paused ? L("ui2d.paused") : L("ui2d.speed", {{"n", tpsText()}});
            const float w = textW(sp, 12 * U) + 12 * U;
            x -= w;
            ui.textCentred({x, y, w, h}, sp, kText, fs(12 * U));
            x -= 3 * U;
        }
        if (btn("bar.slower", "-", 24 * U, false)) setSpeed(-1);
        if (btn("bar.pause", paused ? ">" : "||", 30 * U, paused)) togglePause();
        // the clock and the hint on parchment
        std::string clk;
        if (clock.contains("day")) {
            clk = L("ui2d.day", {{"n", std::to_string(int(num(clock, "day")) + 1)}}) + " · " + L("ui2d.season." + str(clock, "season")) + " · " +
                  str(clock, "time");
            const Json w = clock.value("weather", Json::object());
            if (w.is_object() && w.contains("t"))
                clk += " · " + std::to_string(int(std::lround(num(w, "t")))) + "° " + (num(w, "rain") > 0.5 ? L("ui2d.rain") : L("ui2d.dry"));
        }
        const float cw = textW(clk, 12 * U) + 16 * U;
        x -= cw + 2 * U;
        parchBox({x, y, cw, h});
        text(x + 8 * U, y + (h - textH(12 * U)) / 2, clk, kInk, 12 * U);
        x -= 8 * U;
        const ui::Rect hr{b.x + pad + 2 * U, y, x - b.x - pad - 2 * U, h};
        text(hr.x, y + (h - textH(12 * U)) / 2, ui.fit(hintText(), hr.w, fs(12 * U)), kText, 12 * U);
    }
    std::string tpsText() const {
        char b[32];
        const double k = tps / std::max(1e-6, normalTps());   // LR-209: the multiple of the normal speed
        std::snprintf(b, sizeof b, std::abs(k - std::round(k)) < 1e-3 ? "%.0f" : "%.1f", k);
        return b;
    }
    std::string hintText() const {
        if (!tipText.empty()) return tipText;
        if (const Json* p = person(hoverId)) {
            std::string s = L("ui2d.hint.person", {{"name", str(*p, "name")}, {"act", actOf(*p)}});
            if (p->contains("dest") && (*p)["dest"].is_array() && (*p)["dest"].size() >= 2)
                s += " · " + L("ui2d.hint.walk", {{"m", std::to_string(int(std::lround(std::hypot((*p)["dest"][0].get<double>() - num(*p, "x"),
                                                                                                  (*p)["dest"][1].get<double>() - num(*p, "y")))))}});
            return s;
        }
        if (haveHover) {
            const Json* thing = nullptr;
            const Json* room = nullptr;
            for (const auto& [k, c] : chunks) {
                for (const auto& t : arr(c.j, "things"))
                    if (t.is_array() && t.size() >= 4 && !hidden.count(t[1].get<std::string>()) && std::abs(t[2].get<double>() - hoverX) < 0.6 &&
                        std::abs(t[3].get<double>() - hoverY) < 0.6)
                        thing = &t;
                for (const auto& r : arr(c.j, "rooms"))
                    if (num(r, "z") == 0 && hoverX >= num(r, "x0") && hoverX < num(r, "x1") && hoverY >= num(r, "y0") && hoverY < num(r, "y1")) room = &r;
            }
            std::string s;
            const Json objs = ST.value("objects", Json::object()), rooms = ST.value("rooms", Json::object());
            if (thing) {
                const std::string ty = (*thing)[1].get<std::string>();
                s = L("ui2d.hint.thing", {{"name", objs.contains(ty) ? objs[ty].get<std::string>() : ty}});
                if (thing->size() >= 6 && (*thing)[5].is_number())
                    if (const std::string own = ownerNote((*thing)[5].get<long long>()); !own.empty()) s += " · " + own;   // LR-205
            }
            if (room) {
                const std::string ty = str(*room, "type");
                if (!s.empty()) s += " · ";
                s += L("ui2d.hint.room", {{"room", rooms.contains(ty) ? rooms[ty].get<std::string>() : ty}});
            }
            if (!s.empty()) return s;
        }
        return L("ui2d.hint.keys");
    }
    // LR-152: the led person's stamina over the pawn while it is not full (as in Kingdom Come)
    void drawStaminaPawn(double scd) {
        const Json* p = person(me);
        if (!p || !p->contains("sta") || !vis.count(me)) return;
        const Json& S = FIGHT.value("stamina_hud", Json::object());
        const double share = num(*p, "sta", 1);
        if (share >= num(S, "show_below", 0.98) || fights.mineActive(nowMs())) return;
        const Vis& v = vis.at(me);
        float sx, sy;
        toScreen(v.x, v.y, sx, sy);
        const float sc = float(scd), w = float(num(S, "pawn_w", 14)) * sc, h = std::max(1.0f, float(num(S, "pawn_h", 1.2)) * sc);
        const float x0 = sx - w / 2, y0 = sy - 22 * sc;
        const std::string back = str(S, "back").empty() ? "#1a120a" : str(S, "back");
        const std::string col = flag(*p, "wnd") ? (str(S, "winded").empty() ? "#a05030" : str(S, "winded"))
                                                : (str(S, "colour").empty() ? "#e8c040" : str(S, "colour"));
        fill(x0 - sc / 2, y0 - sc / 2, w + sc, h + sc, hexc(back.c_str()));
        fill(x0, y0, float(w * std::clamp(share, 0.0, 1.0)), h, hexc(col.c_str()));
    }
    void drawOverlay() {
        tipText.clear();
        const double t = nowMs();
        if (!useV2) guard("fightBanner", [&] { fights.drawBanner(*this, t); });   // LR-152 (v2: over the quick bar, LR-205)
        if (useV2) {   // LR-177: the design "Game v2" (hud2d_view.cpp)
            HudFeed f;
            f.card = me >= 0 ? (selId == me ? selCard : meCard) : selCard;
            f.clock = clock;
            f.tps = tps;
            f.paused = paused;
            f.now = t;
            f.said.assign(lines.begin(), lines.end());
            f.toast = toastText;
            f.toastUntil = toastUntil;
            f.setTps = [this](double v) {
                if (v <= 0) {
                    if (!paused) togglePause();
                    return;
                }
                if (paused) togglePause();
                tps = v;
                cmdAsync({{"op", "speed"}, {"tps", tps}});
            };
            // LR-192: the camera, roofs, 3D, speed and menu buttons by the clock; the place and the
            // selected one under it; the map's hover hint
            f.follow = follow;
            f.threeD = v3.enabled;
            f.roofs = roofMode;
            f.press = [this](SDL_Scancode sc) { key(sc); };
            f.openScreen = [this](const std::string& id) { screens->openScreen(id); };
            {
                double wx = camX, wy = camY;
                if (const Json* mp = person(me)) {
                    wx = num(*mp, "x"), wy = num(*mp, "y");
                    if (vis.count(me)) wx = vis[me].x, wy = vis[me].y;
                }
                f.place = placeOf(wx, wy);
            }
            if (selId >= 0 && selId != me && selCard.is_object()) f.target = selCard, f.targetId = selId;
            if (hoverId >= 0 || haveHover) {   // the map's own hint, not the keys' help (that is in the menu)
                f.hint = hintText();
                if (f.hint == L("ui2d.hint.keys")) f.hint.clear();
            }
            f.personMenu = [this](long long id, float x, float y) {
                const Json* p = person(id);
                openMenu(id == me ? -1 : id, id == me ? L("ui2d.self") : p ? str(*p, "name") : std::string(), x, y);
            };
            const Uint64 hv0 = SDL_GetPerformanceCounter();
            if (!hudOff) drawHudV2(*this, *screens, f);
            perfV2 += double(SDL_GetPerformanceCounter() - hv0) * 1000.0 / double(SDL_GetPerformanceFrequency());
            if (tipText.empty()) tipText = f.tip.empty() ? f.hint : f.tip;   // LR-192: the map's hint too
            drawHotbarV2();
            drawMenu();
            return;
        }
        // toast
        if (t < toastUntil && !toastText.empty()) {
            const float px = 15 * U, w = textW(toastText, px) + 28 * U, h = textH(px) + 12 * U;
            const float x = mapW() / 2 - w / 2, y = 18 * U;
            fill(x, y, w, h, kLeather);
            frame(x, y, w, h, kBronze, std::max(1.0f, 2 * U));
            textC(mapW() / 2, y + 6 * U, toastText, kGold, px);
        }
        // what people said, bottom left
        {
            float y = mapH() - (me >= 0 ? 70 : 16) * U;   // over the quick bar when it is there
            const float px = 14 * U;
            for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
                if (t - it->second > 40000) continue;
                y -= textH(px) + 6 * U;
                const float a = t - it->second > 15000 ? 0.55f : 1.0f;
                const std::string s = ui.fit(it->first, mapW() * 0.45f, fs(px));
                fill(12 * U, y - 2 * U, textW(s, px) + 16 * U, textH(px) + 4 * U, ui::Colour(0, 0, 0, 0.45f * a));
                text(20 * U, y, s, kText.withAlpha(a), px, true);
            }
        }
        // LR-137: the hero's frame, the target, where, the dynasty (top left of the map)
        {
            const float x0 = 8 * U, y0 = 8 * U;
            const float hh = drawHero(x0, y0);
            const float px0 = x0 + (hh > 0 ? heroW() + 8 * U : 0);
            const float ph = drawPlace(px0, y0);
            drawTarget(px0, y0 + ph + 6 * U);
            drawParty(x0, y0 + (hh > 0 ? hh + 8 * U : ph + 8 * U));
        }
        // the dock: the act going on and the quick bar (icons of map2d.json acts, names in the hint)
        if (me >= 0) {
            const float p = px(), sw = 44 * U, gap = 2 * U, total = 8 * sw + 7 * gap, r0 = rim();
            const float x0 = std::round(mapW() / 2 - total / 2), y0 = std::round(mapH() - sh_dock() - 8 * U + r0);
            carved({x0 - r0 - 2 * U, y0 - r0 - 2 * U, total + 2 * r0 + 4 * U, sw + 2 * r0 + 4 * U});
            const Json* mp = person(me);
            if (mp && mp->contains("prog") && (*mp)["prog"].is_number() && !str(*mp, "act").empty()) {
                const float gw = 50 * 4 * p / 2;
                const float cy = y0 - r0 - 12 * U - 4 * p;
                const std::string act = str(*mp, "act");
                text(mapW() / 2 - gw / 2 - textW(act, 13 * U) - 8 * U, cy - 4 * U, act, kGold, 13 * U, true);
                gauge({mapW() / 2 - gw / 2, cy, gw, 4 * p}, num(*mp, "prog"), kGold);
            }
            for (int i = 0; i < 8; ++i) {
                const ui::Rect r{x0 + i * (sw + gap), y0, sw, sw};
                const Slot& s = slots[std::size_t(i)];
                const Json c = i < int(checked.size()) ? checked[std::size_t(i)] : Json();
                const bool off = !s.id.empty() && c.is_object() && !flag(c, "can");
                well(r);
                if (off) frame(r.x, r.y, r.w, r.h, kBad.withAlpha(0.7f), p);
                ui.claim(r);
                if (!s.id.empty()) {
                    const std::string name = c.is_object() && !str(c, "name").empty() ? str(c, "name") : s.id;
                    std::string ic;
                    for (const auto& [re, sp] : actsRe)
                        if (std::regex_search(s.id, re)) {
                            ic = sp;
                            break;
                        }
                    if (!ic.empty()) blit(sprite(ic), r.x + (sw - 32 * U) / 2, r.y + (sw - 32 * U) / 2 + 2 * U, 32 * U, 32 * U, off ? 0.45f : 1.0f);
                    else {
                        auto rows = wrap(name, r.w - 8 * U, 10 * U);
                        for (std::size_t k = 0; k < rows.size() && k < 2; ++k)
                            text(r.x + 4 * U, r.y + 14 * U + k * (textH(10 * U) + 1 * U), rows[k], off ? kDim : kText, 10 * U);
                    }
                    tip(r, std::to_string(i + 1) + ": " + name + (off && !str(c, "why").empty() ? " (" + str(c, "why") + ")" : ""));
                }
                text(r.x + 3 * U, r.y + 1 * U, std::to_string(i + 1), kGold, 11 * U, true);
                if (r.contains(in.mouseX, in.mouseY) && !screens->any()) {
                    if (in.pressed) useSlot(i);
                    if (in.rightPressed) {
                        slots[std::size_t(i)] = Slot{};
                        checkBar();
                    }
                }
            }
        }
        drawMenu();
    }
    // LR-177: the bar of special acts (design "Game v2" hotbar): the hud_v2.json slots with their
    // icons, the number key top left; a slot the sim says one cannot use now is dimmed, its why
    // in the hint. Acts pinned from the menu follow the special ones. Hidden while one talks.
    // LR-205: the led one's fight over the quick bar: who against whom, the round, how far it is,
    // one's stamina; it stands where the act's line would be (the act waits under it)
    float drawFightStrip(float bottom) {
        Fight2d::Status st;
        const Json* mp = person(me);
        if (!fights.status(*this, nowMs(), me, st)) return 0;
        const float px1 = 14 * U, px2 = 12 * U, b = std::max(1.0f, std::round(2 * U));
        const float w = std::round(std::max({textW(st.title, px1), textW(st.round, px2) + 140 * U, 300 * U}) + 32 * U);
        const float h = std::round(textH(px1) + textH(px2) + 22 * U);
        const ui::Rect r{std::round(float(W) / 2 - w / 2), std::round(bottom - h), w, h};
        fill(r.x, r.y, r.w, r.h, pal::fd);
        fill(r.x + b, r.y + b, r.w - 2 * b, r.h - 2 * b, pal::panel);
        fill(r.x + b, r.y + b, r.w - 2 * b, std::round(3 * U), pal::bad);   // the fight's red edge
        glyph("drop", r.x + 8 * U, r.y + 8 * U, 18 * U, pal::bad, pal::panel2);
        text(r.x + 32 * U, r.y + 7 * U, ui.fit(st.title, r.w - 40 * U, fs(px1)), pal::text, px1, true);
        const float ly = r.y + 9 * U + textH(px1);
        text(r.x + 32 * U, ly, st.round, pal::dim, px2);
        // how far the fight is, and one's stamina (from the fight's own rounds, else the state's)
        const float gx = r.x + 32 * U + textW(st.round, px2) + 10 * U, gw = r.right() - 10 * U - gx;
        double sta = st.stamina >= 0 ? st.stamina / 100.0 : mp ? num(*mp, "sta", 1) : 1;
        gauge({gx, ly + 2 * U, gw, std::round(4 * U)}, st.progress, pal::acc);
        gauge({gx, ly + 8 * U, gw, std::round(4 * U)}, std::clamp(sta, 0.0, 1.0), pal::good);
        ui.claim(r);
        if (r.contains(in.mouseX, in.mouseY)) tipText = L("ui2d.fight.strip_tip");
        return h + 6 * U;
    }
    void drawHotbarV2() {
        if (me < 0 || screens->isOpen("talk") || screens->isOpen("trade")) return;
        const Json& defs = HV2.value("hotbar", Json::array());
        int n = int(std::min<std::size_t>(defs.size(), slots.size()));
        for (int i = n; i < int(slots.size()); ++i)
            if (!slots[std::size_t(i)].id.empty()) n = i + 1;
        if (n <= 0) {
            drawFightStrip(float(H) - 24 * U);
            return;
        }
        const float sw = std::round(54 * U), gap = std::round(4 * U), pad = std::round(6 * U) + float(theme().border + theme().inner + theme().seam) * U;
        const float total = float(n) * sw + float(n - 1) * gap;
        const ui::Rect box{std::round(float(W) / 2 - total / 2 - pad), std::round(float(H) - 24 * U - sw - 2 * pad), std::round(total + 2 * pad), std::round(sw + 2 * pad)};
        panel(box);
        const float b = std::max(1.0f, std::round(2 * U));
        // LR-205: the fight first, right over the bar; the act's line over it
        const float fightH = drawFightStrip(box.y - 4 * U);
        // the act going on, over the bar
        if (const Json* mp = person(me); mp && mp->contains("prog") && (*mp)["prog"].is_number() && !str(*mp, "act").empty()) {
            const float gw = 200 * U, cy = box.y - 18 * U - fightH;
            const std::string act = str(*mp, "act");
            text(float(W) / 2 - gw / 2 - textW(act, 14 * U) - 8 * U, cy - 6 * U, act, pal::text, 14 * U, true);
            gauge({float(W) / 2 - gw / 2, cy, gw, 4 * px()}, num(*mp, "prog"), pal::acc);
            // LR-192: cancel it (X), as v1's dock did
            const ui::Rect xr{float(W) / 2 + gw / 2 + 8 * U, cy - 9 * U, 20 * U, 20 * U};
            const bool xh = xr.contains(in.mouseX, in.mouseY);
            fill(xr.x, xr.y, xr.w, xr.h, pal::fd);
            fill(xr.x + b, xr.y + b, xr.w - 2 * b, xr.h - 2 * b, xh ? pal::bad : pal::panel2);
            glyph("cross", xr.x + 3 * U, xr.y + 3 * U, 14 * U, pal::text, pal::text);
            ui.claim(xr);
            if (xh) {
                tipText = L("ui2d.hv.cancel_act") + " [X]";
                if (in.pressed && !screens->any()) key(SDL_SCANCODE_X);
            }
        }
        for (int i = 0; i < n; ++i) {
            const ui::Rect r{box.x + pad + float(i) * (sw + gap), box.y + pad, sw, sw};
            const Slot& s = slots[std::size_t(i)];
            const Json c = i < int(checked.size()) ? checked[std::size_t(i)] : Json();
            const bool off = s.id.empty() || (c.is_object() && !flag(c, "can"));
            fill(r.x, r.y, r.w, r.h, pal::fd);
            fill(r.x + b, r.y + b, r.w - 2 * b, r.h - 2 * b, off ? pal::fd : pal::panel2);
            const Json def = i < int(defs.size()) ? defs[std::size_t(i)] : Json::object();
            std::string name = c.is_object() && !str(c, "name").empty() ? str(c, "name") : def.contains("name") ? L(str(def, "name")) : s.id;
            if (!str(def, "icon").empty())
                glyph(str(def, "icon"), r.x + (sw - 32 * U) / 2, r.y + (sw - 32 * U) / 2, 32 * U, pal::text, i == 0 ? pal::acc : pal::fl, off ? 0.35f : 1.0f);
            else
                for (const auto& [re, sp] : actsRe)
                    if (std::regex_search(s.id, re)) {
                        blit(sprite(sp), r.x + (sw - 32 * U) / 2, r.y + (sw - 32 * U) / 2, 32 * U, 32 * U, off ? 0.35f : 1.0f);
                        break;
                    }
            text(r.x + 4 * U, r.y + 2 * U, std::to_string(i + 1), pal::dim, 11 * U);
            ui.claim(r);
            if (r.contains(in.mouseX, in.mouseY)) {
                tipText = std::to_string(i + 1) + ": " + name + (off && c.is_object() && !str(c, "why").empty() ? " (" + str(c, "why") + ")" : "");
                if (!screens->any()) {
                    if (in.pressed) useSlot(i);
                    if (in.rightPressed && i >= int(defs.size())) {
                        slots[std::size_t(i)] = Slot{};
                        checkBar();
                    }
                }
            }
        }
    }
    // LR-177: the hint by the pointer (v2 has no bottom bar to show it)
    void drawTip() {
        if (tipText.empty() || !tipsOn) return;
        // LR-205: a long hint wraps over lines (it was cut to one)
        const float px0 = 15 * U, maxW = std::min(float(W) * 0.4f, 520 * U);
        const auto rows = wrap(tipText, maxW - 20 * U, px0);
        float tw = 0;
        for (const auto& r : rows) tw = std::max(tw, textW(r, px0));
        const float lh = textH(px0) + 3 * U, w = std::min(maxW, tw + 20 * U), h = float(rows.size()) * lh + 9 * U;
        float x = in.mouseX + 18 * U, y = in.mouseY + 20 * U;
        if (x + w > float(W) - 4 * U) x = in.mouseX - w - 10 * U;
        if (y + h > float(H) - 4 * U) y = in.mouseY - h - 10 * U;
        x = std::max(4 * U, x), y = std::max(4 * U, y);
        fill(x, y, w, h, pal::fd);
        fill(x + U, y + U, w - 2 * U, h - 2 * U, pal::panel);
        for (std::size_t k = 0; k < rows.size(); ++k) text(x + 10 * U, y + 6 * U + float(k) * lh, rows[k], pal::text, px0);
    }
    float sh_dock() const { return 44 * U; }
    // LR-177: the context menu of the design "Game v2": a themed card with the name and a line of
    // who it is; on a person Talk (T), Trade, Ask... (opens the acts on them), Play as (only one's
    // own kin, LR-138), Inspect; on oneself or a thing the acts at once
    void drawMenuV2() {
        float w = std::round(340 * U);
        const float rowH = std::round(34 * U), fr = float(theme().border + theme().inner + theme().seam) * U;
        float pad = std::round(6 * U) + fr;
        const Json* tp = menuTarget >= 0 ? person(menuTarget) : nullptr;
        const bool withPerson = tp && str(*tp, "sp").empty();
        const Json* mp = person(me);
        const bool kin = withPerson && mp && !str(*mp, "fam").empty() && str(*tp, "fam") == str(*mp, "fam") && flag(*tp, "alive");
        std::string sub;
        if (!withPerson) sub = ownerNote(menuOwner);   // LR-205: whose the thing is
        if (withPerson) {
            sub = std::to_string(int(num(*tp, "age")));
            const std::string famShown = str(*tp, "famName").empty() ? str(*tp, "fam") : str(*tp, "famName");   // LR-318
            if (!famShown.empty()) sub += " · " + famShown;
            sub += " · " + actOf(*tp);
        }
        struct Row {
            std::string icon, name, hint;
            ui::Colour col;
            int kind;   // 0 talk 1 trade 2 ask 3 play 4 inspect 10+i act i
            float indent = 0;
        };
        std::vector<Row> rows;
        const bool showActs = !withPerson || menuAsk;
        if (withPerson) {
            rows.push_back({"talk", L("ui2d.talk.open"), "T", pal::text, 0});
            rows.push_back({"coin", L("ui2d.talk.trade"), "", pal::text, 1});
            rows.push_back({"bag", L("ui2d.hv.give"), "", pal::text, 1});   // LR-192: the design's "give a thing": the trade window's gift
            rows.push_back({"hand", L("ui2d.hv.ask"), menuAsk ? "v" : ">", pal::text, 2});
        }
        if (showActs) {
            int i = 0;
            for (const auto& a : menuActs) {
                const float mins = float(num(a, "minutes"));
                const std::string tm = mins <= 0 ? "" : mins >= 60 ? L("ui2d.hours", {{"n", std::to_string(int(std::lround(mins / 60)))}}) : L("ui2d.minutes", {{"n", std::to_string(int(mins))}});
                rows.push_back({"", str(a, "name"), tm, flag(a, "can") ? pal::text : pal::dim, 10 + i++, withPerson ? 22 * U : 0});
            }
            if (menuActs.empty()) rows.push_back({"cross", L("ui2d.no_acts"), "", pal::dim, -1, withPerson ? 22 * U : 0});
        }
        if (withPerson) {
            if (kin) rows.push_back({"hero", L("ui2d.hv.play_as", {{"name", str(*tp, "name")}}), "", pal::acc, 3});
            rows.push_back({"eye", L("ui2d.insp.open"), "", pal::text, 4});
            rows.push_back({"scroll", L("ui2d.hv.sheet_of"), "C", pal::text, 5});   // LR-192: v1's sheet and "look at"
            rows.push_back({"map", L("ui2d.hv.follow_them"), "F", pal::text, 6});
        }
        // LR-205: as wide as its longest row (the names were cut at a fixed 340), up to 40% of the screen
        {
            float need = headW(menuTitle, 21 * U) + 16 * U;
            for (const Row& r : rows) need = std::max(need, r.indent + 40 * U + textW(r.name, 17 * U) + (r.hint.empty() ? 0 : textW(r.hint, 11 * U) + 8 * U) + 26 * U);
            w = std::round(std::clamp(need + 2 * pad, 340 * U, std::max(340 * U, float(W) * 0.4f)));
        }
        // LR-321: the head's lines by the text's real height (a bigger text size set in the options
        // pushed the name over the line under it at the old fixed 30 px)
        const float nameH = std::max(28 * U, textH(21 * U)), subH = sub.empty() ? 0 : std::max(18 * U, textH(14 * U));
        const float headH = 2 * U + nameH + (sub.empty() ? 0 : 2 * U + subH) + 10 * U;
        float listMax = float(H) - 40 * U - headH - 2 * pad;
        float h = std::round(headH + std::min(listMax, float(rows.size()) * rowH) + 2 * pad);
        // LR-197: a menu big enough for the culture's drawn frame keeps its rows inside the frame
        if (const float fin = frameIn({0, 0, w, h}); fin + std::round(6 * U) > pad) {
            pad = fin + std::round(6 * U);
            listMax = float(H) - 40 * U - headH - 2 * pad;
            h = std::round(headH + std::min(listMax, float(rows.size()) * rowH) + 2 * pad);
        }
        const float x = std::round(std::min(menuX + 14 * U, float(W) - w - 10 * U)), y = std::round(std::max(10 * U, std::min(menuY - 10 * U, float(H) - h - 10 * U)));
        const ui::Rect box{x, y, w, h};
        panel(box);
        head(x + pad + 4 * U, y + pad + 2 * U, ui.fit(menuTitle, w - 2 * pad, fs(21 * U), true), pal::text, 21 * U);
        if (!sub.empty()) text(x + pad + 4 * U, y + pad + 4 * U + nameH, ui.fit(sub, w - 2 * pad - 8 * U, fs(14 * U)), pal::dim, 14 * U);
        fill(x + pad, y + pad + headH - 6 * U, w - 2 * pad, std::round(2 * U), pal::fd);
        const ui::Rect listR{x + pad, y + pad + headH, w - 2 * pad, h - headH - 2 * pad};
        const ui::Rect c = ui.beginScroll(ui::widgetId("menu2.rows"), listR);
        float yy = c.y;
        int pick = -100;
        bool pinPick = false;
        for (std::size_t k = 0; k < rows.size(); ++k) {
            const Row& r = rows[k];
            const ui::Rect rr{c.x, yy, c.w, rowH};
            const bool hot = rr.contains(in.mouseX, in.mouseY) && listR.contains(in.mouseX, in.mouseY);
            if (hot) fill(rr.x, rr.y, rr.w, rr.h, ui::Colour(1, 1, 1, 0.08f));
            float tx = rr.x + 8 * U + r.indent;
            if (!r.icon.empty()) glyph(r.icon, tx, rr.y + (rowH - 22 * U) / 2, 22 * U, r.col, pal::fl);
            else if (r.kind >= 10) {
                for (const auto& [re, sp] : actsRe)
                    if (std::regex_search(str(menuActs[std::size_t(r.kind - 10)], "id"), re)) {
                        blit(sprite(sp), tx - 2 * U, rr.y + (rowH - 26 * U) / 2, 26 * U, 26 * U, r.col.a < 1 || !flag(menuActs[std::size_t(r.kind - 10)], "can") ? 0.45f : 1.0f);
                        break;
                    }
            }
            tx += 32 * U;
            const float hw = r.hint.empty() ? 0 : textW(r.hint, 11 * U) + 8 * U;
            const float pinW = r.kind >= 10 ? 20 * U : 0;
            text(tx, rr.y + (rowH - textH(17 * U)) / 2, ui.fit(r.name, rr.right() - tx - hw - pinW - 6 * U, fs(17 * U)), r.col, 17 * U);
            if (!r.hint.empty()) text(rr.right() - pinW - hw, rr.y + (rowH - textH(11 * U)) / 2, r.hint, pal::dim, 11 * U);
            if (r.kind >= 10) {
                const ui::Rect pin{rr.right() - pinW, rr.y, pinW, rowH};
                text(pin.x + 4 * U, rr.y + (rowH - textH(15 * U)) / 2, "+", pin.contains(in.mouseX, in.mouseY) ? pal::acc : pal::dim, 15 * U);
                if (hot && in.pressed && pin.contains(in.mouseX, in.mouseY)) pinPick = true;
                // LR-192: what the act gives, does to the other and the law says (v1's second line)
                if (hot) {
                    const Json& a = menuActs[std::size_t(r.kind - 10)];
                    std::string sub2;
                    for (const auto& g : a.value("gains", Json::array())) sub2 += (sub2.empty() ? "" : ", ") + g.get<std::string>();
                    for (const auto& g : a.value("to_target", Json::array())) sub2 += (sub2.empty() ? "-> " : ", -> ") + g.get<std::string>();
                    if (!flag(a, "can") && !str(a, "why").empty()) sub2 = str(a, "why");
                    for (const auto& g : a.value("legal", Json::array())) sub2 += (sub2.empty() ? "" : " · ") + g.get<std::string>();
                    if (!sub2.empty()) tipText = sub2;
                }
            }
            if (hot && in.pressed) pick = r.kind;
            yy += rowH;
        }
        ui.endScroll(yy);
        const long long target = menuTarget;
        if (pick == 0 || pick == 1) {
            menuOpen = false;
            screens->open(pick == 0 ? "talk" : "trade", Json(target));
            return;
        }
        if (pick == 2) {
            menuAsk = !menuAsk;
            return;
        }
        if (pick == 3) {
            menuOpen = false;
            cmdToast({{"op", "cmd"}, {"type", "take_control"}, {"args", {{"id", target}}}});
            poll();
            return;
        }
        if (pick == 4) {
            menuOpen = false;
            screens->open("inspect", Json(target));
            return;
        }
        if (pick == 5) {
            menuOpen = false;
            screens->open("sheet", Json(target));
            return;
        }
        if (pick == 6) {   // select them and keep the camera on them
            menuOpen = false;
            select(target);
            if (const Json* p = person(target)) lookAt(num(*p, "x"), num(*p, "y"));
            follow = lr::client2d::cameraFollowAfter(follow, lr::client2d::CamEvent::ShowAndFollow, true);
            return;
        }
        if (pick >= 10) {
            const Json a = menuActs[std::size_t(pick - 10)];
            if (pinPick) {
                pinToBar(Slot{"act", str(a, "id"), withPerson});
                return;
            }
            if (!flag(a, "can")) return;
            if (a.contains("choices") && a["choices"].is_array()) {   // LR-123: the choices replace the list
                Json list = Json::array();
                for (Json ch : a["choices"]) {
                    ch["minutes"] = a.value("minutes", 0);
                    list.push_back(ch);
                }
                menuActs = list;
                menuTitle = str(a, "name");
                return;
            }
            menuOpen = false;
            if (!str(a, "cmd").empty()) {   // LR-122: put on / take off
                cmdToast({{"op", "cmd"}, {"type", str(a, "cmd")}, {"args", {{"id", me}, {"item", str(a, "item")}}}});
                poll();
                return;
            }
            perform(str(a, "id"), target);
            return;
        }
        if (menuJust) menuJust = false;
        else if (in.pressed && !box.contains(in.mouseX, in.mouseY)) menuOpen = false;
    }
    void drawMenu() {
        if (!menuOpen) return;
        if (useV2) {
            drawMenuV2();
            return;
        }
        const float w = 340 * U, rowH = 40 * U, pad = 8 * U;
        std::size_t n = menuActs.size();
        const bool withPerson = menuTarget >= 0 && person(menuTarget) && str(*person(menuTarget), "sp").empty();
        const float extra = withPerson ? 38 * U : 0;   // talk / trade / inspect over the acts
        float h = 34 * U + extra + std::max<std::size_t>(n, 1) * (rowH + 2 * U) + pad;
        h = std::min(h, mapH() - 20 * U);
        float x = std::min(menuX + 14 * U, mapW() - w - 10 * U), y = std::max(10 * U, std::min(menuY - 20 * U, mapH() - h - 10 * U));
        const ui::Rect box{x, y, w, h};
        fill(box.x, box.y, box.w, box.h, kLeather);
        frame(box.x, box.y, box.w, box.h, kBronze, std::max(1.0f, 2 * U));
        ui.claim(box);
        text(x + pad, y + 6 * U, ui.fit(menuTitle, w - 2 * pad, fs(16 * U)), kGold, 16 * U, true);
        if (withPerson) {
            // LR-162: talk / trade / inspect (what this house knows of them)
            const float bw = (w - 2 * pad - 12 * U) / 3;
            if (ui.button(ui::widgetId("menu.talk"), {x + pad, y + 32 * U, bw, 30 * U}, L("ui2d.talk.open"))) {
                menuOpen = false;
                screens->open("talk", Json(menuTarget));
                return;
            }
            if (ui.button(ui::widgetId("menu.trade"), {x + pad + bw + 6 * U, y + 32 * U, bw, 30 * U}, L("ui2d.talk.trade"))) {
                menuOpen = false;
                screens->open("trade", Json(menuTarget));
                return;
            }
            if (ui.button(ui::widgetId("menu.inspect"), {x + pad + 2 * (bw + 6 * U), y + 32 * U, bw, 30 * U}, L("ui2d.insp.open"))) {
                menuOpen = false;
                screens->open("inspect", Json(menuTarget));
                return;
            }
        }
        const ui::Rect listR{x + pad, y + 32 * U + extra, w - 2 * pad, h - 36 * U - extra};
        const ui::Rect c = ui.beginScroll(ui::widgetId("menu.acts"), listR);
        float yy = c.y;
        if (menuActs.empty()) {
            parchLines(c.x, yy, c.w, {L("ui2d.no_acts")}, 14 * U);
            yy += 30 * U;
        }
        int i = 0;
        std::string chosen;
        Json expand;   // LR-123: a parametric act's choices replace the list
        Json direct;   // LR-122: a sim command of its own (wear / take_off)
        for (const auto& a : menuActs) {
            const bool can = flag(a, "can");
            const ui::Rect r{c.x, yy, c.w, rowH};
            const bool hit = ui.selectable(ui::widgetId("menu.act", i++), r, false);
            const float mins = float(num(a, "minutes"));
            const std::string tm = mins >= 60 ? L("ui2d.hours", {{"n", std::to_string(int(std::lround(mins / 60)))}})
                                              : L("ui2d.minutes", {{"n", std::to_string(int(mins))}});
            // LR-161: the act's picture (map2d.json acts, as over the head and on the quick bar)
            float tx = r.x + 6 * U;
            for (const auto& [re, sp] : actsRe)
                if (std::regex_search(str(a, "id"), re)) {
                    blit(sprite(sp), r.x + 4 * U, r.y + (rowH - 32 * U) / 2, 32 * U, 32 * U, can ? 1.0f : 0.45f);
                    tx = r.x + 40 * U;
                    break;
                }
            text(tx, r.y + 3 * U, ui.fit(str(a, "name"), r.right() - 84 * U - tx, fs(14 * U)), can ? kText : kDim, 14 * U);
            text(r.right() - textW(tm, 12 * U) - 30 * U, r.y + 4 * U, tm, kDim, 12 * U);
            // pin to the quick bar
            const ui::Rect pin{r.right() - 24 * U, r.y + 2 * U, 22 * U, 18 * U};
            text(pin.x + 4 * U, pin.y, "+", kGold, 15 * U);
            std::string sub;
            for (const auto& g : a.value("gains", Json::array())) sub += (sub.empty() ? "" : ", ") + g.get<std::string>();
            for (const auto& g : a.value("to_target", Json::array())) sub += (sub.empty() ? "→ " : ", → ") + g.get<std::string>();
            if (!can && !str(a, "why").empty()) sub = str(a, "why");
            for (const auto& g : a.value("legal", Json::array())) sub += (sub.empty() ? "" : " · ") + g.get<std::string>();
            text(tx, r.y + 21 * U, ui.fit(sub, r.right() - 6 * U - tx, fs(11 * U)), !can ? kBad : kDim, 11 * U);
            if (hit) {
                if (pin.contains(in.mouseX, in.mouseY)) pinToBar(Slot{"act", str(a, "id"), menuTarget >= 0 && person(menuTarget) && str(*person(menuTarget), "sp").empty()});
                else if (can && a.contains("choices") && a["choices"].is_array()) expand = a;
                else if (can && !str(a, "cmd").empty()) direct = a;   // LR-122: put on / take off
                else if (can) chosen = str(a, "id");
            }
            yy += rowH + 2 * U;
        }
        ui.endScroll(yy);
        if (direct.is_object()) {
            menuOpen = false;
            cmdToast({{"op", "cmd"}, {"type", str(direct, "cmd")}, {"args", {{"id", me}, {"item", str(direct, "item")}}}});
            poll();
            return;
        }
        if (expand.is_object()) {
            Json list = Json::array();
            for (Json ch : expand["choices"]) {
                ch["minutes"] = expand.value("minutes", 0);
                ch["to_target"] = Json::array();
                ch["legal"] = Json::array();
                list.push_back(ch);
            }
            menuActs = list;
            menuTitle = str(expand, "name");
            return;
        }
        if (!chosen.empty()) {
            menuOpen = false;
            perform(chosen, menuTarget);
        }
        if (in.pressed && !box.contains(in.mouseX, in.mouseY)) menuOpen = false;
    }
    void openMenu(long long target, const std::string& title, float sx, float sy) {
        if (me < 0) {
            toast(L("ui2d.lead_first"));
            return;
        }
        Json acts = get("/api/acts" + (target >= 0 ? "?target=" + std::to_string(target) : std::string()));
        if (!acts.is_array()) acts = Json::array();
        std::stable_sort(acts.begin(), acts.end(), [](const Json& a, const Json& b) { return flag(a, "can") > flag(b, "can"); });
        menuActs = acts;
        menuTarget = target;
        menuTitle = title;
        menuOwner = target >= 0 && !person(target) ? thingOwner(target) : 0;   // LR-205
        menuX = sx, menuY = sy;
        menuOpen = true;
        menuAsk = false;
        menuJust = true;   // LR-192: the click that opened it is not a click outside it
    }
    bool menuJust = false;
    void perform(const std::string& id, long long target) {
        path.clear();
        if (vis.count(me)) vis[me].driven = false;
        Json args = {{"id", me}, {"interaction", id}};
        if (target >= 0) args["target"] = target;
        cmdToast({{"op", "cmd"}, {"type", "perform"}, {"args", args}});
        poll();
    }
    void pinToBar(const Slot& s) {
        for (std::size_t i = 0; i < slots.size(); ++i)
            if (slots[i].id.empty()) {
                slots[i] = s;
                checkBar();
                toast(L("ui2d.pinned", {{"n", std::to_string(i + 1)}}));
                return;
            }
        toast(L("ui2d.bar_full"));
    }
    void useSlot(int i) {
        const Slot& s = slots[std::size_t(i)];
        if (s.id.empty() || me < 0) return;
        const Json c = i < int(checked.size()) ? checked[std::size_t(i)] : Json();
        if (c.is_object() && !flag(c, "can")) {
            toast(str(c, "why").empty() ? L("ui2d.cannot") : str(c, "why"));
            return;
        }
        if (s.kind == "goal") {
            path.clear();
            cmdToast({{"op", "cmd"}, {"type", "set_goal"}, {"args", {{"id", me}, {"goal", s.id}}}});
        } else perform(s.id, c.is_object() && flag(c, "needs_target") ? selId : -1);
    }

    // --- controls ------------------------------------------------------------------------
    // LR-209: the speeds as multiples of the normal one (hud_v2.json normal_tps)
    static constexpr double SPEEDS[] = {0.5, 1, 2, 3, 6, 12, 24};
    void setSpeed(int dir) {
        const double k = tps / std::max(1e-6, normalTps());
        int i = 0;
        while (i < 7 && SPEEDS[i] < k - 1e-6) ++i;
        if (i >= 7) i = 6;
        i = std::clamp(i + dir, 0, 6);
        tps = SPEEDS[i] * normalTps();
        cmdAsync({{"op", "speed"}, {"tps", tps}});
    }
    void togglePause() {
        paused = !paused;
        cmdAsync({{"op", "pause"}, {"on", paused}});
    }
    void cycleRoofs() { roofMode = roofMode == "auto" ? "all" : roofMode == "all" ? "none" : "auto"; }
    void toggleFullscreen() {
        fullscreen = !fullscreen;
        SDL_SetWindowFullscreen(win, fullscreen);
    }
    bool key(SDL_Scancode sc) {
        if (ui.typing()) return false;
        if (sc == SDL_SCANCODE_ESCAPE && menuOpen) {
            menuOpen = false;
            return true;
        }
        if (sc == SDL_SCANCODE_F11) {
            toggleFullscreen();
            return true;
        }
        // LR-177: the rail's keys and Esc for a drawer come before the screens' letters
        if (useV2 && screens && !(SDL_GetModState() & (SDL_KMOD_CTRL | SDL_KMOD_ALT)) && hudV2Key(*this, *screens, sc)) {
            menuOpen = false;
            return true;
        }
        if (screens && screens->key(sc, SDL_GetModState())) {
            menuOpen = false;
            return true;
        }
        const bool leading = me >= 0;
        if (leading && sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_8 && !altDown) {
            useSlot(int(sc - SDL_SCANCODE_1));
            return true;
        }
        switch (sc) {
        case SDL_SCANCODE_X:
            if (leading) {
                path.clear();
                cmd({{"op", "cmd"}, {"type", "cancel_goal"}, {"args", {{"id", me}}}});
                poll();
            }
            return true;
        case SDL_SCANCODE_SPACE: togglePause(); return true;
        case SDL_SCANCODE_Z:
            if (farZoom) farZoom = false;
            else if (zoom == 3) zoom = 1, farZoom = true;
            else ++zoom;
            return true;
        case SDL_SCANCODE_Y: cycleRoofs(); return true;     // LR-177: R is the kin, G the gods
        case SDL_SCANCODE_F3: glyphs = !glyphs; return true;
        case SDL_SCANCODE_V:                                          // LR-178: 3D / flat (V is the rail's settlement in HUD v2)
        case SDL_SCANCODE_F4: v3.enabled = !v3.enabled; return true;
        case SDL_SCANCODE_COMMA:                                        // LR-178: turn the camera (LR-359: free - held, frame3d)
            if (!v3.freeCam) v3.turn(-1);
            return true;
        case SDL_SCANCODE_PERIOD:
            if (!v3.freeCam) v3.turn(1);
            return true;
        case SDL_SCANCODE_F: follow = lr::client2d::cameraFollowAfter(follow, lr::client2d::CamEvent::Toggle, selId >= 0 || me >= 0); return true;
        case SDL_SCANCODE_F11: toggleFullscreen(); return true;
        case SDL_SCANCODE_ESCAPE:
            if (menuOpen) menuOpen = false;
            else select(-1);
            return true;
        case SDL_SCANCODE_MINUS:
        case SDL_SCANCODE_KP_MINUS: setSpeed(-1); return true;
        case SDL_SCANCODE_EQUALS:
        case SDL_SCANCODE_KP_PLUS: setSpeed(1); return true;
        default: return false;
        }
    }

    // LR-139: pawns2d.json is read at the start and again whenever it changes on disk, so
    // a new cut or a kind's ears show at once, without a rebuild or a restart.
    std::filesystem::file_time_type partsTime{}, figuresTime{}, beastsTime{}, lpcTime{}, p3Time{};
    double partsChecked = 0;
    void loadPawnParts() {
        const auto path = root / "content/sprites_2d/pawns2d.json";
        std::error_code ec;
        partsTime = std::filesystem::last_write_time(path, ec);
        setPawnParts(parseOr(readText(path), Json::object()));
        // LR-165: the 48x64 figures (figures2d.json): when there, people are drawn by them
        const auto fp = root / "content/sprites_2d/figures2d.json";
        figuresTime = std::filesystem::last_write_time(fp, ec);
        setFigureData(parseOr(readText(fp), Json::object()));
        const auto bp = root / "content/sprites_2d/beasts2d.json";   // LR-170: the bestiary's beasts
        beastsTime = std::filesystem::last_write_time(bp, ec);
        BEASTS = parseOr(readText(bp), Json::object());
        const auto ap = root / "content/sprites_2d/animals2d.json";   // LR-183
        anim2dTime = std::filesystem::last_write_time(ap, ec);
        ANIM2D = parseOr(readText(ap), Json::object());
        animImg.clear();
        loadPawns3d();
        // LR-175: LPC people (lpc2d.json); the sheets are read from its root on first use
        const auto lp = root / "content/sprites_2d/lpc2d.json";
        lpcTime = std::filesystem::last_write_time(lp, ec);
        const Json lpc = parseOr(readText(lp), Json::object());
        setLpcData(lpc);
        const std::filesystem::path dir = root / lpc.value("root", std::string("assets_local/lpc"));
        setLpcLoader([dir](const std::string& file, LpcImage& out) {
            SDL_Surface* s = IMG_Load((dir / file).string().c_str());
            if (!s) return false;
            SDL_Surface* c = SDL_ConvertSurface(s, SDL_PIXELFORMAT_ARGB8888);
            SDL_DestroySurface(s);
            if (!c) return false;
            out.w = c->w, out.h = c->h;
            out.px.resize(std::size_t(c->w) * std::size_t(c->h));
            for (int y = 0; y < c->h; ++y)
                std::memcpy(out.px.data() + std::size_t(y) * std::size_t(c->w), static_cast<const unsigned char*>(c->pixels) + std::size_t(y) * std::size_t(c->pitch), std::size_t(c->w) * 4);
            SDL_DestroySurface(c);
            return true;
        });
    }
    void watchPawnParts() {
        if (nowMs() - partsChecked < 1000) return;
        partsChecked = nowMs();
        std::error_code ec, ec2;
        const auto t = std::filesystem::last_write_time(root / "content/sprites_2d/pawns2d.json", ec);
        const auto tf = std::filesystem::last_write_time(root / "content/sprites_2d/figures2d.json", ec2);
        std::error_code ec3;
        const auto tb = std::filesystem::last_write_time(root / "content/sprites_2d/beasts2d.json", ec3);
        std::error_code ec4;
        const auto tl = std::filesystem::last_write_time(root / "content/sprites_2d/lpc2d.json", ec4);
        std::error_code ec5;
        const auto ta = std::filesystem::last_write_time(root / "content/sprites_2d/animals2d.json", ec5);
        std::error_code ec6;
        const auto t3 = std::filesystem::last_write_time(root / "content/sprites_2d/pawns3d.json", ec6);
        if ((ec || t == partsTime) && (ec2 || tf == figuresTime) && (ec3 || tb == beastsTime) && (ec4 || tl == lpcTime) && (ec5 || ta == anim2dTime) &&
            (ec6 || t3 == p3Time) && !p3ModelsChanged())
            return;
        loadPawnParts();
        atlas.clear();
        bigAtlas.clear();   // every sprite is drawn again on demand
        p3Clear();
    }

    // --- one frame -------------------------------------------------------------------------
    bool events() {
        watchPawnParts();
        p3Take();   // LR-250: the 3D pawn pictures baked since the last frame
        d3Take();   // LR-265: the land's things baked since the last frame
        in.pressed = in.released = in.rightPressed = in.doubleClick = false;
        in.wheel = 0;
        in.text.clear();
        in.backspace = in.enter = in.escape = in.tab = false;
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED: return false;
            case SDL_EVENT_RENDER_TARGETS_RESET:
            case SDL_EVENT_RENDER_DEVICE_RESET:
                for (auto& [k, c] : chunks) repaint(c);
                if (e.type == SDL_EVENT_RENDER_DEVICE_RESET) {
                    for (auto& [k, c] : chunks) c.tex = nullptr;
                    atlas.clear();
                    bigAtlas.clear();
                    atmos.release();
                    ui.shutdown();
                    ui.init(ren);
                }
                break;
            case SDL_EVENT_WINDOW_FOCUS_LOST: altDown = false; break;
            case SDL_EVENT_KEY_DOWN: {
                const SDL_Scancode sc = e.key.scancode;
                if (sc == SDL_SCANCODE_LALT || sc == SDL_SCANCODE_RALT) altDown = true;
                if (sc == SDL_SCANCODE_RETURN && (e.key.mod & SDL_KMOD_ALT)) {
                    toggleFullscreen();
                    break;
                }
                if (sc == SDL_SCANCODE_BACKSPACE) in.backspace = true;
                if (sc == SDL_SCANCODE_RETURN) in.enter = true;
                if (sc == SDL_SCANCODE_ESCAPE) in.escape = true;
                if (!e.key.repeat) key(sc);
                break;
            }
            case SDL_EVENT_KEY_UP:
                if (e.key.scancode == SDL_SCANCODE_LALT || e.key.scancode == SDL_SCANCODE_RALT) altDown = false;
                break;
            case SDL_EVENT_TEXT_INPUT: in.text += e.text.text; break;
            case SDL_EVENT_MOUSE_MOTION:
                in.mouseX = e.motion.x * mouseK;
                in.mouseY = e.motion.y * mouseK;
                if (orbiting) {   // LR-359: Alt + the middle button turns and tilts the free camera
                    v3.freeMove((in.mouseX - dragX) * v3.orbitDegPx, (in.mouseY - dragY) * v3.orbitDegPx);
                    dragX = in.mouseX, dragY = in.mouseY;
                } else if (dragging) {
                    double dx = (in.mouseX - dragX) / tilePx(), dy = (in.mouseY - dragY) / tilePx();
                    if (use3d()) v3.screenDirToWorld(dx, dy / v3.sp, dx, dy);   // LR-178: the turned, tilted camera
                    camX = dragCamX - dx;
                    camY = dragCamY - dy;
                    follow = false;
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN: {
                const float mx = e.button.x * mouseK, my = e.button.y * mouseK;
                shift = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
                if (e.button.button == SDL_BUTTON_LEFT) {
                    in.down = true;
                    in.pressed = true;
                    in.doubleClick = e.button.clicks >= 2;
                    clickedWorld = true;
                    clickX = mx, clickY = my;
                } else if (e.button.button == SDL_BUTTON_RIGHT) {
                    in.rightDown = true;
                    in.rightPressed = true;
                    if (shift) startDrag(mx, my);
                    else rclickedWorld = true, clickX = mx, clickY = my;
                } else if (e.button.button == SDL_BUTTON_MIDDLE) {
                    in.middleDown = true;
                    if (altDown && v3.freeCam && use3d()) orbiting = true, dragX = mx, dragY = my;
                    else startDrag(mx, my);
                }
                break;
            }
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (e.button.button == SDL_BUTTON_LEFT) in.down = false, in.released = true;
                if (e.button.button == SDL_BUTTON_RIGHT) in.rightDown = false, dragging = false;
                if (e.button.button == SDL_BUTTON_MIDDLE) in.middleDown = false, dragging = false, orbiting = false;
                break;
            case SDL_EVENT_MOUSE_WHEEL: in.wheel += e.wheel.y; break;
            default: break;
            }
        }
        const SDL_Keymod mod = SDL_GetModState();
        in.shift = (mod & SDL_KMOD_SHIFT) != 0;
        in.ctrl = (mod & SDL_KMOD_CTRL) != 0;
        return true;
    }
    void startDrag(float mx, float my) {
        dragging = true;
        dragX = mx, dragY = my;
        dragCamX = camX, dragCamY = camY;
    }
    void worldInput() {
        const bool overUi = in.overUi || in.mouseX >= mapW() || in.mouseY >= mapH();
        {
            double wx, wy;
            toWorld(in.mouseX, in.mouseY, wx, wy);
            if (screens->mapInput(wx, wy, in, overUi || dragging)) {   // the build mode has the pointer
                if (!overUi && in.wheel != 0) {
                    double bx, by, ax, ay;
                    toWorld(in.mouseX, in.mouseY, bx, by);
                    zoomBy(in.wheel > 0 ? 1 : -1);
                    toWorld(in.mouseX, in.mouseY, ax, ay);
                    camX += bx - ax;
                    camY += by - ay;
                }
                clickedWorld = rclickedWorld = false;
                haveHover = false;
                return;
            }
        }
        if (!overUi && !dragging) {
            toWorld(in.mouseX, in.mouseY, hoverX, hoverY);
            haveHover = true;
            const Json* p = pickPerson(hoverX, hoverY);
            hoverId = p ? ident(*p, "id") : -1;
        } else {
            haveHover = false;
            hoverId = -1;
        }
        if (!overUi && in.wheel != 0) {
            double bx, by, ax, ay;
            toWorld(in.mouseX, in.mouseY, bx, by);
            zoomBy(in.wheel > 0 ? 1 : -1);
            toWorld(in.mouseX, in.mouseY, ax, ay);
            camX += bx - ax;
            camY += by - ay;
        }
        if (clickedWorld && !overUi && !menuOpen) {
            double wx, wy;
            toWorld(clickX, clickY, wx, wy);
            const Json* p = pickPerson(wx, wy);
            bool done = false;
            if (me >= 0 && !shift && !p && vis.count(me)) {
                rebuildWalls();
                std::vector<std::pair<double, double>> found;
                if (findPath(vis[me].x, vis[me].y, wx, wy, found)) {
                    path = found;
                    markerX = std::floor(wx) + 0.5, markerY = std::floor(wy) + 0.5, markerAt = nowMs();
                } else toast(L("ui2d.no_way"));
                done = true;
            }
            // LR-205: a click on the one already selected lets go of them
            if (!done) select(p && ident(*p, "id") != selId ? ident(*p, "id") : -1);
        }
        if (rclickedWorld && !overUi) {
            double wx, wy;
            toWorld(clickX, clickY, wx, wy);
            if (const Json* p = pickPerson(wx, wy)) {
                const long long id = ident(*p, "id");
                openMenu(id == me ? -1 : id, id == me ? L("ui2d.self") : str(*p, "name"), clickX, clickY);
            } else if (const Json* t = thingAt(wx, wy)) {
                const std::string ty = (*t)[1].get<std::string>();
                const Json objs = ST.value("objects", Json::object());
                openMenu((*t)[0].get<long long>(), objs.contains(ty) ? objs[ty].get<std::string>() : ty, clickX, clickY);
            } else if (std::string ob; const Chunk::Decor* d = use3d() ? decorAtScreen(clickX, clickY, &ob) : nullptr) {   // LR-200: a tree, a stone, a shrub of the land
                const Json objs = ST.value("objects", Json::object());
                const std::string art = *d->sprite;
                const double dx = d->x, dy = d->y;
                if (const long long id = claimNature(dx, dy, art); id >= 0) openMenu(id, objs.contains(ob) ? objs[ob].get<std::string>() : ob, clickX, clickY);
            } else if (grassAt(wx, wy)) {   // LR-200: the thick grass: its cell
                const Json objs = ST.value("objects", Json::object());
                if (const long long id = claimNature(wx, wy, "grass"); id >= 0)
                    openMenu(id, objs.contains(natGrassObject) ? objs[natGrassObject].get<std::string>() : natGrassObject, clickX, clickY);
            } else {
                menuOpen = false;
                if (selId >= 0 && selId != me) select(-1);   // LR-205: a right click on bare ground lets go of the selected
            }
        }
        clickedWorld = rclickedWorld = false;
    }
    // LR-303: the enclosed ground-floor rooms of the chunks
    std::vector<lr::client2d::RoomBox> focusRooms() const {
        std::vector<lr::client2d::RoomBox> out;
        for (const auto& [k, c] : chunks)
            for (const auto& r : arr(c.j, "rooms"))
                if (num(r, "z") == 0 && flag(r, "enclosed"))
                    out.push_back({ident(r, "id"), ident(r, "building"), 0, true, {num(r, "x0"), num(r, "y0"), num(r, "x1"), num(r, "y1")}});
        return out;
    }
    // LR-303: is the led person inside a house: fade the focus, set the zoom on the way in, give it back on the way out
    void focusStep(double dt) {
        namespace c2 = lr::client2d;
        c2::Interior here;
        if (icfg.enabled && !glyphs && me >= 0 && vis.count(me) && !SDL_getenv("LR_2D_NO_FOCUS"))
            here = c2::interiorAt(focusRooms(), vis.at(me).x, vis.at(me).y);
        const c2::FocusEvent ev = c2::stepFocus(focus, here, dt, icfg);
        if (ev == c2::FocusEvent::Enter) {
            if (zoomIn < 0) zoomOut = zoom, farOut = farZoom;   // the first door: remember the zoom outside
            zoomIn = c2::interiorZoom(focus.shown, icfg, farOut ? 1 : zoomOut, mapW(), mapH(), T * dpr());
            zoom = zoomIn, farZoom = false, focusPinned = true;
        } else if (ev == c2::FocusEvent::Leave) {
            if (zoomIn >= 0 && zoom == zoomIn && !farZoom) zoom = zoomOut, farZoom = farOut;   // not zoomed by hand inside
            zoomIn = -1, focusPinned = false;
        }
    }
    // LR-303: the dark over everything outside the house one is in: a mesh over the view, soft at the walls
    // LR-311: the underground (src/client2d/under3d). While the led person is under the ground, the surface goes dark
    // and what is dug round them is drawn cut open at their roof, the people under it at their floors; the boxes come
    // from /api/under once a second and are rebuilt on a thread when the underground or the person's level changes.
    struct UnderMesh {
        lr::build3d::House h;
        SDL_Texture* tex = nullptr;
        UnderMesh() = default;
        UnderMesh(const UnderMesh&) = delete;
        UnderMesh& operator=(const UnderMesh&) = delete;
        ~UnderMesh() {
            if (tex) SDL_DestroyTexture(tex);
        }
    };
    lr::under3d::Kit underKit;
    std::vector<std::unique_ptr<UnderMesh>> underMeshes;
    std::future<std::vector<lr::build3d::House>> underJob;
    bool underBusy = false, underAsking = false;
    std::uint64_t underKey = 0;
    double underAskAt = 0;
    double underDrawZ = std::numeric_limits<double>::quiet_NaN();   // set while the people under are drawn
    double meUnderZ() const {
        const Json* p = me >= 0 ? person(me) : nullptr;
        return p && p->contains("uz") ? jnum(*p, "uz", 0) : std::numeric_limits<double>::quiet_NaN();
    }
    void pumpUnder() {
        if (underBusy && underJob.valid() && underJob.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            std::vector<lr::build3d::House> hs = underJob.get();
            underBusy = false;
            underMeshes.clear();
            for (auto& h : hs) {
                if (h.atlas.w <= 0 || h.atlas.h <= 0) continue;
                auto m = std::make_unique<UnderMesh>();
                m->h = std::move(h);
                m->tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, m->h.atlas.w, m->h.atlas.h);
                if (!m->tex) continue;
                SDL_SetTextureScaleMode(m->tex, SDL_SCALEMODE_NEAREST);
                SDL_UpdateTexture(m->tex, nullptr, m->h.atlas.rgba.data(), m->h.atlas.w * 4);
                underMeshes.push_back(std::move(m));
            }
            // the columns far (north) first: their faces lie behind the nearer ones'
            std::sort(underMeshes.begin(), underMeshes.end(), [](const auto& a, const auto& b) {
                return a->h.y0 != b->h.y0 ? a->h.y0 < b->h.y0 : a->h.x0 < b->h.x0;
            });
        }
        const double uz = meUnderZ();
        if (std::isnan(uz)) {
            underMeshes.clear();
            underKey = 0;
            return;
        }
        const double now = nowMs();
        if (underAsking || underBusy || now < underAskAt) return;
        const Json* p = person(me);
        if (!p) return;
        underAskAt = now + 1000;
        underAsking = true;
        const int R = 24, x = int(std::floor(jnum(*p, "x", 0))) - R, y = int(std::floor(jnum(*p, "y", 0))) - R;
        getAsync("/api/under?x=" + std::to_string(x) + "&y=" + std::to_string(y) + "&w=" + std::to_string(2 * R) + "&h=" + std::to_string(2 * R),
                 [this, uz](const Json& j) {
                     underAsking = false;
                     if (!j.is_object()) return;
                     const int floorVox = int(std::floor(uz / 0.5 + 0.25));
                     const std::uint64_t key = j.value("v", std::uint64_t(0)) * 1000003ull + std::uint64_t(floorVox + 100000);
                     if (key == underKey || underBusy) return;
                     underKey = key;
                     std::vector<lr::under3d::VoxBox> boxes;
                     for (const auto& bj : j.value("boxes", Json::array())) {
                         lr::under3d::VoxBox b;
                         if (lr::under3d::fromJson(bj, b)) boxes.push_back(std::move(b));
                     }
                     underBusy = true;
                     underJob = std::async(std::launch::async, [boxes = std::move(boxes), kit = underKit, floorVox]() {
                         std::vector<lr::build3d::House> out;
                         lr::under3d::Cut cut;
                         cut.on = true, cut.maxZ = floorVox + 4, cut.restZ = floorVox + 4;
                         for (const auto& b : boxes) out.push_back(lr::under3d::houseOf(b, kit, lr::under3d::lightOf(b, kit, {}), cut, 1.0));
                         return out;
                     });
                 });
    }
    void drawUnderground(double sc) {
        if (std::isnan(meUnderZ()) || !use3d()) return;
        fill(0, 0, float(W), float(H), ui::Colour(0.035f, 0.03f, 0.045f, 1.0f));
        struct T {
            double d;
            SDL_Vertex v[3];
        };
        static std::vector<T> tris;
        static std::vector<SDL_Vertex> vb;
        for (const auto& m : underMeshes) {
            tris.clear(), vb.clear();
            for (const auto& f : m->h.faces)
                for (std::size_t k = 0; k + 2 < f.tris.size(); k += 3) {
                    T t;
                    t.d = 0;
                    for (int i = 0; i < 3; ++i) {
                        const auto& v = f.tris[k + std::size_t(i)];
                        v3.project(v.x, v.y, v.z, t.v[i].position.x, t.v[i].position.y);
                        t.v[i].color = {1.0f, 1.0f, 1.0f, 1.0f}, t.v[i].tex_coord = {v.u, v.v};
                        t.d += v3.depth(v.x, v.y, v.z) / 3;
                    }
                    tris.push_back(t);
                }
            std::sort(tris.begin(), tris.end(), [](const T& a, const T& b) { return a.d < b.d; });
            for (const T& t : tris) vb.insert(vb.end(), t.v, t.v + 3);
            if (!vb.empty()) SDL_RenderGeometry(ren, m->tex, vb.data(), int(vb.size()), nullptr, 0);
        }
        for (const Json& p : people) {
            if (!p.contains("uz")) continue;
            const auto it = vis.find(ident(p, "id"));
            if (it == vis.end()) continue;
            underDrawZ = jnum(p, "uz", 0);
            guard("underPawn", [&] { drawPawn(p, it->second, sc); });
        }
        underDrawZ = std::numeric_limits<double>::quiet_NaN();
    }
    void drawInteriorDark() {
        if (focus.t <= 0 || !focus.shown.valid()) return;
        const double a = lr::client2d::focusEase(focus.t);
        double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        viewBox(2, x0, y0, x1, y1);
        double g = icfg.gridM;
        while ((x1 - x0) * (y1 - y0) / (g * g) > 120000) g *= 2;   // a far view: a coarser mesh
        x0 = std::floor(x0 / g) * g, y0 = std::floor(y0 / g) * g;
        const int nx = int(std::ceil((x1 - x0) / g)) + 1, ny = int(std::ceil((y1 - y0) / g)) + 1;
        std::vector<float> al(std::size_t(nx) * std::size_t(ny));
        std::vector<SDL_FPoint> pt(al.size());
        for (int j = 0; j < ny; ++j)
            for (int i = 0; i < nx; ++i) {
                const double wx = x0 + i * g, wy = y0 + j * g;
                const std::size_t o = std::size_t(j) * std::size_t(nx) + std::size_t(i);
                al[o] = float(lr::client2d::interiorDark(focus.shown, icfg, wx, wy) * a);
                toScreen(wx, wy, pt[o].x, pt[o].y);
            }
        std::vector<SDL_Vertex> v;
        v.reserve(al.size() * 6);
        auto vert = [&](std::size_t o) { v.push_back({pt[o], SDL_FColor{icfg.r, icfg.g, icfg.b, al[o]}, {0, 0}}); };
        for (int j = 0; j + 1 < ny; ++j)
            for (int i = 0; i + 1 < nx; ++i) {
                const std::size_t p00 = std::size_t(j) * std::size_t(nx) + std::size_t(i), p10 = p00 + 1, p01 = p00 + std::size_t(nx), p11 = p01 + 1;
                if (al[p00] <= 0 && al[p10] <= 0 && al[p01] <= 0 && al[p11] <= 0) continue;
                vert(p00), vert(p10), vert(p11), vert(p00), vert(p11), vert(p01);
            }
        if (!v.empty()) SDL_RenderGeometry(ren, nullptr, v.data(), int(v.size()), nullptr, 0);
    }
    void camera(double dt) {
        focusStep(dt);   // LR-303
        const bool* k = SDL_GetKeyboardState(nullptr);
        if (ui.typing()) return;
        const double pan = 18 * dt * (k[SDL_SCANCODE_LSHIFT] ? 3 : 1) / std::max(1.0, zoom * 0.6) * 3;
        const bool wasd = me < 0;
        double rx = 0, ry = 0;   // on the screen: right, down
        if ((wasd && k[SDL_SCANCODE_A]) || k[SDL_SCANCODE_LEFT]) rx -= pan, follow = false;
        if ((wasd && k[SDL_SCANCODE_D]) || k[SDL_SCANCODE_RIGHT]) rx += pan, follow = false;
        if ((wasd && k[SDL_SCANCODE_W]) || k[SDL_SCANCODE_UP]) ry -= pan, follow = false;
        if ((wasd && k[SDL_SCANCODE_S]) || k[SDL_SCANCODE_DOWN]) ry += pan, follow = false;
        if (panX || panY) rx += panX * dt, ry += panY * dt, follow = false;   // LR-185: a profile's flight
        if (rx || ry) {
            focusPinned = false;   // LR-303: panned by hand: the camera leaves the house
            double dx = rx, dy = ry;
            if (use3d()) v3.screenDirToWorld(rx, ry, dx, dy);   // LR-178: the turned camera
            camX += dx, camY += dy;
        }
        // LR-303: inside a house the camera stands on it (pinned), whether it followed or not
        const bool onHouse = focusPinned && focus.inside && me >= 0 && vis.count(me) && !camPinned;
        const long long fid = onHouse ? me : follow && !camPinned ? (me >= 0 ? me : selId) : -1;
        if (fid >= 0 && vis.count(fid)) {
            const Vis& v = vis[fid];
            double tx = v.x, ty = v.y;
            if (onHouse) lr::client2d::interiorCamera(focus.shown, icfg, v.x, v.y, mapW() / tilePx(), mapH() / tilePx(), tx, ty);
            camX += (tx - camX) * std::min(1.0, dt * 6);
            camY += (ty - camY) * std::min(1.0, dt * 6);
        }
    }
    void shotScript(double elapsed) {
        if (!focusSp.empty() && !people.empty()) {   // LR-183: shots of a beast (LR_2D_FOCUS_SP): the camera on the nearest of that kind
            const Json* best = nullptr;
            double bd = 1e300;
            for (const Json& p : people)
                if (str(p, "sp") == focusSp && flag(p, "alive")) {
                    const double d = std::hypot(num(p, "x") - camX, num(p, "y") - camY);
                    if (d < bd) bd = d, best = &p;
                }
            if (best) camX = num(*best, "x"), camY = num(*best, "y"), follow = false, selectIndex = -1, camPinned = true;
            else {
                std::set<std::string> kinds;
                for (const Json& p : people) if (!str(p, "sp").empty()) kinds.insert(str(p, "sp"));
                std::string all;
                for (const auto& k : kinds) all += k + " ";
                std::cerr << "window: no " << focusSp << " to look at; beasts: " << all << std::endl;
            }
            focusSp.clear();
        }
        if (selectIndex >= 0 && selId < 0 && !people.empty()) {
            std::vector<const Json*> humans;
            for (const Json& p : people)
                if (str(p, "sp").empty() && flag(p, "alive")) humans.push_back(&p);
            if (!humans.empty()) {
                const Json* p = humans[std::min(humans.size() - 1, std::size_t(selectIndex))];
                selId = ident(*p, "id");
                camX = num(*p, "x"), camY = num(*p, "y");
                follow = true;
                selectIndex = -1;
            }
        }
        (void)elapsed;
    }

    // A broken answer costs that part of one frame, not the game: said once a second at most.
    double lastComplaint = -1e9;
    template <class F>
    void guard(const char* what, F&& f) {
        const double t0 = prof.on ? preciseMs() : 0;
        struct Done { Impl* w; const char* k; double t0; ~Done() { if (w->prof.on) w->prof.ms[k] += preciseMs() - t0; } } done{this, what, t0};
        try {
            f();
        } catch (const std::exception& e) {
            if (nowMs() - lastComplaint > 1000) {
                lastComplaint = nowMs();
                std::cerr << "window: " << what << ": " << e.what() << std::endl;
            }
        }
    }

    void run(Host& h) {
        host = &h;
        struct StopCaller {
            Impl* w;
            ~StopCaller() { w->stopCaller(), w->waitPaintJobs(); }
        } stopCallerAtEnd{this};
        if (const char* s = SDL_getenv("LR_2D_HUD")) useV2 = std::string(s) != "v1", hudOff = std::string(s) == "off";   // LR-177, LR-192
        if (const char* s = SDL_getenv("LR_2D_THEME")) themeForce = s;
        loadingFrame("");
        loadStatic();
        dataGen = lr::sim::data::generation();
        if (const char* s = SDL_getenv("LR_2D_SHOT")) shotPath = s;
        if (const char* s = SDL_getenv("LR_2D_HIDE_NUDITY")) hideNudity = *s == '1';   // LR-165
        if (const char* s = SDL_getenv("LR_2D_SHOT_AFTER")) shotAfter = std::atof(s);
        if (const char* s = SDL_getenv("LR_2D_SELECT")) selectIndex = std::atoi(s);
        if (const char* s = SDL_getenv("LR_2D_FOCUS_SP")) focusSp = s;
        if (const char* s = SDL_getenv("LR_2D_PROFILE")) prof.on = *s == '1';
        if (const char* s = SDL_getenv("LR_2D_PAN")) std::sscanf(s, "%lf,%lf", &panX, &panY);
        if (const char* s = SDL_getenv("LR_2D_ZOOM")) farZoom = std::atoi(s) == 0, zoom = std::clamp(std::atoi(s), 1, 3);
        if (const char* s = SDL_getenv("LR_2D_YAW")) v3.yaw = v3.yawTo = std::atof(s) * 3.14159265358979 / 180.0;   // LR-178: shots
        if (const char* s = SDL_getenv("LR_2D_FLAT"); s && *s == '1') v3.enabled = false;
        if (const char* s = SDL_getenv("LR_2D_ROOFS"); s && *s) roofMode = s;   // LR-180: shots of the cut-away ("none")
        if (const char* s = SDL_getenv("LR_2D_CAM")) {   // LR-178: shots of a place, "x,y" in metres from the camera's start
            double dx = 0, dy = 0;
            if (std::sscanf(s, "%lf,%lf", &dx, &dy) == 2) camX += dx, camY += dy, follow = false, selectIndex = -1, camPinned = true;
        }
        loadSettings();   // LR-205
        SDL_StartTextInput(win);
        screens = std::make_unique<Screens>(*this);
        poll();
        startCaller();   // LR-196
        if (settingsOn) pushLlm();   // LR-298
        if (const char* s = SDL_getenv("LR_2D_TPS")) tps = std::atof(s), cmd({{"op", "speed"}, {"tps", tps}}), cmd({{"op", "pause"}, {"on", false}});   // checks of a running world
        if (!SDL_getenv("LR_2D_SHOT")) screens->start();
        if (const char* o = SDL_getenv("LR_2D_OPEN")) {   // a shot of a screen: LR_2D_OPEN=menu|new|pick|saves|chronicle|...
            const char* arg = SDL_getenv("LR_2D_OPEN_ARG");
            Json a = arg ? Json(std::string(arg)) : Json();
            if (arg && std::string(arg) == "near" && person(me)) {   // the nearest person to one's own
                double best = 1e18;
                const double mx = num(*person(me), "x"), my = num(*person(me), "y");
                for (const Json& p : people)
                    if (str(p, "sp").empty() && flag(p, "alive") && ident(p, "id") != me) {
                        const double d = std::hypot(num(p, "x") - mx, num(p, "y") - my);
                        if (d < best) best = d, a = ident(p, "id");
                    }
            }
            screens->open(o, a);
            if (const char* t = SDL_getenv("LR_2D_TAB"); t && screens->top()) screens->top()->tab = t;
        }
        if (const char* d = SDL_getenv("LR_2D_DRAWER")) hudV2Drawer(d);   // LR-177: a shot of a drawer
        const double start = nowMs();
        lastFrame = start;
        while (!host->quitting()) {
            if (!events()) {
                post("/api/quit", {{"autosave", true}});
                break;
            }
            timed("measure", [&] { measure(); });
            const double t = nowMs(), dt = std::min(0.1, (t - lastFrame) / 1000);
            lastFrame = t;
            // LR-192: LR_2D_CLICKS="sec:x:y[:r][:key],..." - a click (r: right) at screen pixels, or a key
            // (SDL scancode name), at a second of the run: the live check of the HUD by a script
            {
                static std::vector<std::tuple<double, float, float, bool, std::string>> clicks = [] {
                    std::vector<std::tuple<double, float, float, bool, std::string>> v;
                    if (const char* e = SDL_getenv("LR_2D_CLICKS")) {
                        std::string all = e, item;
                        std::stringstream ss(all);
                        while (std::getline(ss, item, ',')) {
                            std::vector<std::string> f;
                            std::stringstream is(item);
                            std::string part;
                            while (std::getline(is, part, ':')) f.push_back(part);
                            if (f.size() >= 2 && f[1] == "key") v.emplace_back(std::atof(f[0].c_str()), 0.f, 0.f, false, f.size() > 2 ? f[2] : "");
                            else if (f.size() >= 3) v.emplace_back(std::atof(f[0].c_str()), float(std::atof(f[1].c_str())), float(std::atof(f[2].c_str())), f.size() > 3 && f[3] == "r", "");
                        }
                    }
                    return v;
                }();
                const double sec = (t - start) / 1000;
                for (auto it = clicks.begin(); it != clicks.end();)
                    if (std::get<0>(*it) <= sec) {
                        if (!std::get<4>(*it).empty()) {
                            const SDL_Scancode sc = SDL_GetScancodeFromName(std::get<4>(*it).c_str());
                            if (sc != SDL_SCANCODE_UNKNOWN) key(sc);
                        } else {
                            in.mouseX = std::get<1>(*it), in.mouseY = std::get<2>(*it);
                            if (std::get<3>(*it)) in.rightPressed = true, rclickedWorld = true;
                            else in.pressed = true, clickedWorld = true;   // a click on the map too (worldInput)
                            clickX = in.mouseX, clickY = in.mouseY;
                        }
                        std::cout << "click " << std::get<0>(*it) << std::endl;
                        it = clicks.erase(it);
                        break;   // one a frame
                    } else ++it;
            }
            timed("pump", [&] { host->pump(8); });
            guard("calls", [&] { takeCalls(); });   // LR-196: the world's answers from the calls' thread
            if (t - lastPoll > 250 && t - lastPollAsk > 250) guard("poll", [&] { pollAsync(); });
            if (t - lastBar > 1200) guard("bar", [&] { checkBarAsync(); });
            if (lr::sim::data::generation() != dataGen) {   // LR-142: hot reload
                dataGen = lr::sim::data::generation();
                guard("reload", [&] { reloadStatic(); });
            }
            timed("camera", [&] { camera(dt); });
            timed("stepVis", [&] { stepVis(dt); });
            guard("walk", [&] { walkMe(dt); });
            timed("frame3d", [&] { frame3d(dt); });   // LR-178: the camera's ground, its turn
            shotScript((t - start) / 1000);
            layoutDriver();   // LR-197
            SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
            SDL_RenderClear(ren);
            guard("theme", [&] { pickTheme(); });   // LR-177: the led person's culture
            ui.begin(in, W, H);
            // LR-192: LR_2D_PERF=1 logs where the frame goes (the map, the HUD, the windows)
            const Uint64 pf0 = SDL_GetPerformanceCounter();
            const bool backdrop = backdropOn();   // LR-356: the first menu on its picture, no world drawn
            if (backdrop) guard("backdrop", [&] { drawBackdrop(); });
            else guard("map", [&] { drawMap(); });
            const Uint64 pf1 = SDL_GetPerformanceCounter();
            layoutScope("hud", {0, 0, float(W), float(H)});   // LR-197: the HUD lies inside the screen
            if (!backdrop) guard("overlay", [&] { drawOverlay(); });
            layoutScope("", {});
            if (!backdrop && !useV2 && !hudOff) {
                guard("side", [&] { drawSide(); });
                guard("bar", [&] { drawBar(); });
            }
            const Uint64 pf2 = SDL_GetPerformanceCounter();
            guard("screens", [&] { screens->draw(); });
            if (!backdrop && useV2 && !hudOff) guard("tip", [&] { drawTip(); });
            ui.end();
            const Uint64 pf3 = SDL_GetPerformanceCounter();
            perfAdd(pf0, pf1, pf2, pf3);
            guard("input", [&] { worldInput(); });
            if (!shotPath.empty() && (t - start) / 1000 > shotAfter) {
                // LR-185: LR_2D_SHOT_FRAMES=n shots LR_2D_SHOT_STEP seconds apart (<path>_00.png ...), for a moving picture
                static int frames = SDL_getenv("LR_2D_SHOT_FRAMES") ? std::max(1, std::atoi(SDL_getenv("LR_2D_SHOT_FRAMES"))) : 1, frame = 0;
                static double step = SDL_getenv("LR_2D_SHOT_STEP") ? std::atof(SDL_getenv("LR_2D_SHOT_STEP")) : 0.15;
                std::string path = shotPath;
                if (frames > 1) {
                    char sfx[16];
                    std::snprintf(sfx, sizeof sfx, "_%02d.png", frame);
                    path = shotPath.substr(0, shotPath.size() > 4 ? shotPath.size() - 4 : shotPath.size()) + sfx;
                }
                if (SDL_Surface* s = SDL_RenderReadPixels(ren, nullptr)) {
                    if (!IMG_SavePNG(s, path.c_str())) std::cerr << "shot: " << SDL_GetError() << "\n";
                    else std::cout << "shot " << path << std::endl;
                    SDL_DestroySurface(s);
                }
                if (++frame < frames) shotAfter += step;
                else shotPath.clear();
                if (const char* q = SDL_getenv("LR_2D_SHOT_QUIT"); shotPath.empty() && q && *q == '1') {
                    post("/api/quit", {{"autosave", false}});
                }
            }
            timed("present", [&] { SDL_RenderPresent(ren); });
            profFrame();
            perfFrame();
        }
        SDL_StopTextInput(win);
    }

    ~Impl() {
        for (auto& [k, t] : panelTex)
            if (t) SDL_DestroyTexture(t);
        for (auto& [k, a] : arts)
            if (a.tex) SDL_DestroyTexture(a.tex);
        for (auto& [k, l] : layers)
            if (l.tex) SDL_DestroyTexture(l.tex);
        for (auto& [k, c] : chunks)
            if (c.tex) SDL_DestroyTexture(c.tex);
        groundMeshes.clear();   // LR-194: their GPU meshes go before the renderer
        houses3d.clear();       // LR-242
        recSlots.clear();
        atlas.clear();
        bigAtlas.clear();
        atmos.release();
        ui.shutdown();
        if (ren) SDL_DestroyRenderer(ren);
        if (win) SDL_DestroyWindow(win);
        SDL_Quit();
    }
};

Window::Window(std::string root) : impl_(std::make_unique<Impl>()) { impl_->root = std::move(root); }
Window::~Window() = default;
bool Window::open() { return impl_->open(); }
const std::string& Window::error() const { return impl_->err; }
void Window::run(Host& host) { impl_->run(host); }
void Window::fail(const std::string& why) { impl_->fail(why); }

} // namespace game2d

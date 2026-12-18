#pragma once
// LR-363 (U1): the view protocol v1 - what a client is told of the world, as bytes. One header for
// both sides: the server (src/view/view_server) writes it, a client (the UE plugin LRBridge, a test)
// reads it. Standard library only, no exceptions (UE builds without them), no allocations a reader
// cannot bound: a reader refuses a message whose counts run past its end.
//
// Every message: the magic "LRV1" (u32 LE), the kind (u8), then its body. Integers are LEB128
// varints (signed ones zigzag), floats IEEE f32 LE, strings a varint length then UTF-8 bytes.
//
//   Hello   the world's constants and who the client leads (sent once on connect)
//   Chunk   a square of the land: heights, ground, nature; sections a reader skips when unknown,
//           so a newer server stays readable by an older client
//   Frame   one step of the entity stream: what changed since the frame the client acked
//
// A chunk of level L covers kChunkCells * 2^L metres a side with kChunkSamples^2 heights (spacing
// 2^L m): every level is the same grid, the client's terrain is a quadtree of equal patches.
// Nature (trees, bushes, stones) is placed by the server (the same placement the sim gathers from)
// and comes only in level 0 chunks.
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace lr::view {

constexpr std::uint32_t kMagic = 0x3156524Cu;   // "LRV1"
constexpr std::uint32_t kProtoVersion = 1;
constexpr int kChunkCells = 64;                 // metres a side at level 0
constexpr int kChunkSamples = kChunkCells + 1;  // heights a side (corners)
constexpr int kMaxLevel = 6;                    // 64 m .. 4096 m chunks
constexpr float kHeightStepM = 0.01f;           // a chunk's heights: base + u16 * step

enum class MsgKind : std::uint8_t { hello = 1, chunk = 2, frame = 3 };
enum class ChunkSection : std::uint8_t { end = 0, heights = 1, ground = 2, nature = 3, fields = 4, rivers = 5, eco = 6 };
// LR-364: the core's world over a chunk: kFieldSamples^2 samples (every 4 cells: 4 * 2^L metres)
constexpr int kFieldSamples = kChunkCells / 4 + 1;
constexpr float kDry = -1.0e9f;   // FieldSample::water where there is none
enum class EntityKind : std::uint8_t { person = 0, beast = 1, object = 2 };

// The fields a frame's record carries (a new entity carries all).
enum EntityField : std::uint32_t {
    fieldLook = 1u << 0,    // kind, species/type, sex, culture, age, worn, held
    fieldPos = 1u << 1,     // x, y, z
    fieldFacing = 1u << 2,  // yaw
    fieldAct = 1u << 3,     // state, act, progress, destination
    fieldVital = 1u << 4,   // flags, health
    fieldAll = 0x1Fu,
};

enum EntityFlag : std::uint8_t {
    flagAlive = 1u << 0,
    flagDown = 1u << 1,     // knocked down
    flagPlayer = 1u << 2,   // led by a player
    flagMe = 1u << 3,       // led by the client this frame is for
    flagUnder = 1u << 4,    // under the ground (z is the floor's)
    flagMoving = 1u << 5,   // walking to dest
};

struct Hello {
    std::uint32_t proto = kProtoVersion;
    float worldSizeM = 0;
    std::uint32_t chunkCells = kChunkCells, chunkSamples = kChunkSamples, maxLevel = kMaxLevel;
    std::uint64_t seed = 0;
    std::uint64_t tick = 0;
    std::uint32_t ticksPerDay = 0;
    float minutesPerTick = 0;
    float normalTicksPerSecond = 0;   // the pace of x1: a client scales its walk by now / this
    std::string setting;
    std::uint32_t playerId = 0, me = 0;
    std::vector<std::string> groundNames;   // index = the ground byte of a chunk
};

struct NatureItem {
    std::uint32_t art = 0;     // index into Chunk::natureArt
    float x = 0, y = 0;        // metres from the chunk's corner
    float scale = 1;
    std::uint8_t flags = 0;    // 1 flip, 2 snow, 4 landscape kind, 8 far (LR-381: a far chunk's tree);
                               // LR-393: 16 a far tree standing for its grove, 32 for its stand (a far chunk's keep)
};

// LR-364: the core's world at a point (src/core/world): water, biome, soil, climate
struct FieldSample {
    float water = kDry;          // still water's surface, metres (sea 0, a lake's level), or kDry
    std::uint8_t biome = 0;      // Chunk::biomeNames
    std::uint8_t soil = 0;       // Chunk::soilNames
    std::uint8_t wetness = 0;    // topographic wetness 0..255 (ln(A/tan b) 0..20)
    std::uint8_t sediment = 0;   // loose deposit, decimetres (alluvium, screes)
    std::int8_t tempC = 0;       // mean annual temperature
    std::uint16_t rainMm = 0;    // a year's rain
};

// LR-364: a river through a chunk: its points from upstream down, one beyond each edge it crosses
struct RiverVertex {
    float x = 0, y = 0;          // metres from the chunk's corner (may lie a little outside)
    float width = 0, depth = 0;  // metres
    float surface = 0;           // the water's height, metres
};
struct RiverLine {
    std::vector<RiverVertex> points;
};

struct Chunk {
    std::uint32_t level = 0;
    std::int32_t cx = 0, cy = 0;            // in chunks of this level; corner = c * 64 * 2^level metres
    std::vector<float> heights;              // kChunkSamples^2, row 0 first (y), metres
    std::vector<std::uint8_t> ground;        // kChunkCells^2, Hello::groundNames
    std::vector<std::string> natureArt;
    std::vector<NatureItem> nature;
    std::vector<std::string> biomeNames, soilNames;   // LR-364: for fields
    std::vector<FieldSample> fields;                  // kFieldSamples^2, row 0 first, or empty
    std::vector<RiverLine> rivers;
    // LR-381: the landscape's ecology at the field samples (kFieldSamples^2 a name, 0..255 = 0..1,
    // name-major: eco[n * kFieldSamples^2 + j * kFieldSamples + i]); near chunks: the landscape fields;
    // far chunks (LR-384): the coarse cover (forest, marsh, outcrop, moisture) from the macro land
    std::vector<std::string> ecoNames;
    std::vector<std::uint8_t> eco;
    float sizeM() const { return float(kChunkCells << level); }
};

struct EntityRecord {
    std::uint32_t id = 0;
    bool removed = false;
    std::uint32_t fields = 0;
    // look
    EntityKind kind = EntityKind::person;
    std::uint32_t species = 0, culture = 0, held = 0;   // string ids (Frame strings); 0 = ""
    char sex = 'm';
    std::uint8_t age = 0;
    std::vector<std::uint32_t> worn;
    // pos, facing
    float x = 0, y = 0, z = 0;
    float yaw = 0;   // radians, 0 = +x, counter-clockwise
    // act
    std::uint32_t state = 0, act = 0;
    float progress = 0;
    float destX = 0, destY = 0;
    // vital
    std::uint8_t flags = 0;
    float health = 0;
};

struct Frame {
    std::uint64_t seq = 0;
    bool keyframe = false;        // the client drops what it had (entities and strings) first
    std::uint64_t tick = 0;
    float ticksPerSecond = 0;     // the clock's pace now (0 when paused) to run time on between frames
    std::uint32_t me = 0;
    std::uint32_t landEpoch = 0;  // grows when the land changed: level 0 chunks are fetched again
    std::uint32_t stringsBase = 0;  // the id of strings[0]; ids below it the client has
    std::vector<std::string> strings;
    std::vector<EntityRecord> entities;
};

// ---- writing ----

class Writer {
public:
    std::string out;
    void u8(std::uint8_t v) { out.push_back(char(v)); }
    void u16(std::uint16_t v) {
        u8(std::uint8_t(v));
        u8(std::uint8_t(v >> 8));
    }
    void u32(std::uint32_t v) {
        for (int i = 0; i < 4; ++i) u8(std::uint8_t(v >> (8 * i)));
    }
    void var(std::uint64_t v) {
        while (v >= 0x80) {
            u8(std::uint8_t(v | 0x80));
            v >>= 7;
        }
        u8(std::uint8_t(v));
    }
    void svar(std::int64_t v) { var((std::uint64_t(v) << 1) ^ std::uint64_t(v >> 63)); }
    void f32(float v) {
        std::uint32_t b;
        std::memcpy(&b, &v, 4);
        u32(b);
    }
    void str(const std::string& s) {
        var(s.size());
        out.append(s);
    }
    void bytes(const std::uint8_t* p, std::size_t n) { out.append(reinterpret_cast<const char*>(p), n); }
    void head(MsgKind k) {
        u32(kMagic);
        u8(std::uint8_t(k));
    }
};

// ---- reading ----

class Reader {
public:
    Reader(const std::uint8_t* p, std::size_t n) : p_(p), end_(p + n) {}
    bool ok() const { return ok_; }
    bool done() const { return p_ >= end_; }
    std::size_t left() const { return std::size_t(end_ - p_); }
    std::uint8_t u8() {
        if (p_ >= end_) return fail(), 0;
        return *p_++;
    }
    std::uint16_t u16() {
        const std::uint16_t a = u8();
        return std::uint16_t(a | (std::uint16_t(u8()) << 8));
    }
    std::uint32_t u32() {
        std::uint32_t v = 0;
        for (int i = 0; i < 4; ++i) v |= std::uint32_t(u8()) << (8 * i);
        return v;
    }
    std::uint64_t var() {
        std::uint64_t v = 0;
        for (int shift = 0; shift < 64; shift += 7) {
            const std::uint8_t b = u8();
            v |= std::uint64_t(b & 0x7F) << shift;
            if (!(b & 0x80)) return v;
        }
        return fail(), 0;
    }
    std::int64_t svar() {
        const std::uint64_t v = var();
        return std::int64_t(v >> 1) ^ -std::int64_t(v & 1);
    }
    float f32() {
        const std::uint32_t b = u32();
        float v;
        std::memcpy(&v, &b, 4);
        return v;
    }
    std::string str() {
        const std::uint64_t n = var();
        if (n > left()) return fail(), std::string();
        std::string s(reinterpret_cast<const char*>(p_), std::size_t(n));
        p_ += n;
        return s;
    }
    // A count of items of at least `minBytes` each that must fit in what is left.
    std::size_t count(std::size_t minBytes) {
        const std::uint64_t n = var();
        if (minBytes > 0 && n > left() / minBytes) return fail(), 0;
        return std::size_t(n);
    }
    bool bytes(std::uint8_t* dst, std::size_t n) {
        if (n > left()) return fail(), false;
        std::memcpy(dst, p_, n);
        p_ += n;
        return true;
    }
    void skip(std::size_t n) {
        if (n > left()) return fail();
        p_ += n;
    }
    bool head(MsgKind k) { return u32() == kMagic && u8() == std::uint8_t(k) && ok_; }
    void fail() {
        ok_ = false;
        p_ = end_;
    }

private:
    const std::uint8_t* p_;
    const std::uint8_t* end_;
    bool ok_ = true;
};

// ---- messages ----

inline std::string encodeHello(const Hello& h) {
    Writer w;
    w.head(MsgKind::hello);
    w.var(h.proto);
    w.f32(h.worldSizeM);
    w.var(h.chunkCells);
    w.var(h.chunkSamples);
    w.var(h.maxLevel);
    w.var(h.seed);
    w.var(h.tick);
    w.var(h.ticksPerDay);
    w.f32(h.minutesPerTick);
    w.f32(h.normalTicksPerSecond);
    w.str(h.setting);
    w.var(h.playerId);
    w.var(h.me);
    w.var(h.groundNames.size());
    for (const auto& s : h.groundNames) w.str(s);
    return std::move(w.out);
}

inline bool decodeHello(const std::uint8_t* p, std::size_t n, Hello& h) {
    Reader r(p, n);
    if (!r.head(MsgKind::hello)) return false;
    h.proto = std::uint32_t(r.var());
    h.worldSizeM = r.f32();
    h.chunkCells = std::uint32_t(r.var());
    h.chunkSamples = std::uint32_t(r.var());
    h.maxLevel = std::uint32_t(r.var());
    h.seed = r.var();
    h.tick = r.var();
    h.ticksPerDay = std::uint32_t(r.var());
    h.minutesPerTick = r.f32();
    h.normalTicksPerSecond = r.f32();
    h.setting = r.str();
    h.playerId = std::uint32_t(r.var());
    h.me = std::uint32_t(r.var());
    h.groundNames.resize(r.count(1));
    for (auto& s : h.groundNames) s = r.str();
    return r.ok();
}

inline std::string encodeChunk(const Chunk& c) {
    Writer w;
    w.head(MsgKind::chunk);
    w.var(c.level);
    w.svar(c.cx);
    w.svar(c.cy);
    auto section = [&w](ChunkSection id, const Writer& body) {
        w.u8(std::uint8_t(id));
        w.var(body.out.size());
        w.out.append(body.out);
    };
    if (c.heights.size() == std::size_t(kChunkSamples) * kChunkSamples) {
        float lo = c.heights[0], hi = c.heights[0];
        for (float v : c.heights) lo = v < lo ? v : lo, hi = v > hi ? v : hi;
        // a step of 1 cm while the chunk's span fits u16 (655 m), coarser beyond
        float step = kHeightStepM;
        while ((hi - lo) / step > 65535.0f) step *= 2.0f;
        Writer b;
        b.f32(lo);
        b.f32(step);
        for (float v : c.heights) {
            const float q = (v - lo) / step + 0.5f;
            b.u16(std::uint16_t(q < 0 ? 0 : q > 65535.0f ? 65535 : q));
        }
        section(ChunkSection::heights, b);
    }
    if (c.ground.size() == std::size_t(kChunkCells) * kChunkCells) {
        Writer b;
        b.bytes(c.ground.data(), c.ground.size());
        section(ChunkSection::ground, b);
    }
    if (!c.nature.empty()) {
        Writer b;
        b.var(c.natureArt.size());
        for (const auto& s : c.natureArt) b.str(s);
        b.var(c.nature.size());
        // LR-393: steps of 2^level cm from the corner: u16 holds the span at every level (1 cm alone wrapped past
        // 655 m: a far chunk of level 4+ folded its trees into its first 655 m - square woods and bare strips)
        const float unit = float(1u << c.level) / 100.0f, span = c.sizeM();
        for (const auto& t : c.nature) {
            b.var(t.art);
            auto cm = [span, unit](float v) { const float q = (v < 0 ? 0 : v > span ? span : v) / unit + 0.5f; return std::uint16_t(q > 65535.0f ? 65535 : q); };
            b.u16(cm(t.x));
            b.u16(cm(t.y));
            const float s = t.scale * 64.0f + 0.5f;
            b.u8(std::uint8_t(s < 1 ? 1 : s > 255 ? 255 : s));
            b.u8(t.flags);
        }
        section(ChunkSection::nature, b);
    }
    // a water surface in decimetres over -100 m (0: none)
    auto waterCode = [](float v) {
        if (v <= kDry * 0.5f) return std::uint16_t(0);
        const float q = (v + 100.0f) * 10.0f + 0.5f;
        return std::uint16_t(q < 1 ? 1 : q > 65535.0f ? 65535 : q);
    };
    if (c.fields.size() == std::size_t(kFieldSamples) * kFieldSamples) {
        Writer b;
        b.var(c.biomeNames.size());
        for (const auto& s : c.biomeNames) b.str(s);
        b.var(c.soilNames.size());
        for (const auto& s : c.soilNames) b.str(s);
        for (const auto& f : c.fields) {
            b.u16(waterCode(f.water));
            b.u8(f.biome);
            b.u8(f.soil);
            b.u8(f.wetness);
            b.u8(f.sediment);
            b.u8(std::uint8_t(f.tempC));
            b.u16(f.rainMm);
        }
        section(ChunkSection::fields, b);
    }
    if (!c.rivers.empty()) {
        // positions in units of 2^L cm from a corner one chunk out (a point may lie past an edge)
        const float unit = float(1u << c.level) / 100.0f, span = c.sizeM();
        auto pos = [&](float v) {
            const float q = (v + span) / unit + 0.5f;
            return std::uint16_t(q < 0 ? 0 : q > 65535.0f ? 65535 : q);
        };
        Writer b;
        b.var(c.rivers.size());
        for (const auto& r : c.rivers) {
            b.var(r.points.size());
            for (const auto& p : r.points) {
                b.u16(pos(p.x));
                b.u16(pos(p.y));
                const float wd = p.width * 10.0f + 0.5f, dp = p.depth * 10.0f + 0.5f;
                b.u16(std::uint16_t(wd > 65535.0f ? 65535 : wd));
                b.u8(std::uint8_t(dp > 255.0f ? 255 : dp));
                b.u16(waterCode(p.surface));
            }
        }
        section(ChunkSection::rivers, b);
    }
    const std::size_t ecoK = std::size_t(kFieldSamples) * kFieldSamples;
    if (!c.ecoNames.empty() && c.eco.size() == c.ecoNames.size() * ecoK) {
        Writer b;
        b.var(c.ecoNames.size());
        for (const auto& s : c.ecoNames) b.str(s);
        for (std::uint8_t v : c.eco) b.u8(v);
        section(ChunkSection::eco, b);
    }
    w.u8(std::uint8_t(ChunkSection::end));
    return std::move(w.out);
}

inline bool decodeChunk(const std::uint8_t* p, std::size_t n, Chunk& c) {
    Reader r(p, n);
    if (!r.head(MsgKind::chunk)) return false;
    c.level = std::uint32_t(r.var());
    c.cx = std::int32_t(r.svar());
    c.cy = std::int32_t(r.svar());
    c.heights.clear();
    c.ground.clear();
    c.natureArt.clear();
    c.nature.clear();
    c.biomeNames.clear();
    c.soilNames.clear();
    c.fields.clear();
    c.rivers.clear();
    auto waterOf = [](std::uint16_t v) { return v == 0 ? kDry : float(v) / 10.0f - 100.0f; };
    while (r.ok() && !r.done()) {
        const auto id = ChunkSection(r.u8());
        if (id == ChunkSection::end) break;
        const std::size_t len = std::size_t(r.var());
        if (len > r.left()) return false;
        Reader s(p + (n - r.left()), len);
        r.skip(len);
        switch (id) {
        case ChunkSection::heights: {
            const float lo = s.f32(), step = s.f32();
            const std::size_t k = std::size_t(kChunkSamples) * kChunkSamples;
            if (s.left() < k * 2) return false;
            c.heights.resize(k);
            for (auto& v : c.heights) v = lo + float(s.u16()) * step;
            break;
        }
        case ChunkSection::ground: {
            c.ground.resize(std::size_t(kChunkCells) * kChunkCells);
            if (!s.bytes(c.ground.data(), c.ground.size())) return false;
            break;
        }
        case ChunkSection::nature: {
            c.natureArt.resize(s.count(1));
            for (auto& a : c.natureArt) a = s.str();
            c.nature.resize(s.count(7));
            for (auto& t : c.nature) {
                t.art = std::uint32_t(s.var());
                t.x = float(s.u16()) * float(1u << c.level) / 100.0f;   // (LR-393: 2^level cm a step)
                t.y = float(s.u16()) * float(1u << c.level) / 100.0f;
                t.scale = float(s.u8()) / 64.0f;
                t.flags = s.u8();
                if (t.art >= c.natureArt.size()) return false;
            }
            break;
        }
        case ChunkSection::fields: {
            c.biomeNames.resize(s.count(1));
            for (auto& a : c.biomeNames) a = s.str();
            c.soilNames.resize(s.count(1));
            for (auto& a : c.soilNames) a = s.str();
            const std::size_t k = std::size_t(kFieldSamples) * kFieldSamples;
            if (s.left() < k * 9) return false;
            c.fields.resize(k);
            for (auto& f : c.fields) {
                f.water = waterOf(s.u16());
                f.biome = s.u8();
                f.soil = s.u8();
                f.wetness = s.u8();
                f.sediment = s.u8();
                f.tempC = std::int8_t(s.u8());
                f.rainMm = s.u16();
            }
            break;
        }
        case ChunkSection::rivers: {
            const float unit = float(1u << c.level) / 100.0f, span = c.sizeM();
            c.rivers.resize(s.count(1));
            for (auto& line : c.rivers) {
                line.points.resize(s.count(9));
                for (auto& p : line.points) {
                    p.x = float(s.u16()) * unit - span;
                    p.y = float(s.u16()) * unit - span;
                    p.width = float(s.u16()) / 10.0f;
                    p.depth = float(s.u8()) / 10.0f;
                    p.surface = waterOf(s.u16());
                }
            }
            break;
        }
        case ChunkSection::eco: {
            c.ecoNames.resize(s.count(1));
            for (auto& a : c.ecoNames) a = s.str();
            const std::size_t k = std::size_t(kFieldSamples) * kFieldSamples * c.ecoNames.size();
            if (s.left() < k) return false;
            c.eco.resize(k);
            for (auto& v : c.eco) v = s.u8();
            break;
        }
        default: break;   // a newer section: skipped
        }
        if (!s.ok()) return false;
    }
    return r.ok();
}

inline void encodeEntity(Writer& w, const EntityRecord& e) {
    w.var(e.id);
    w.u8(e.removed ? 1 : 0);
    if (e.removed) return;
    w.var(e.fields);
    if (e.fields & fieldLook) {
        w.u8(std::uint8_t(e.kind));
        w.var(e.species);
        w.u8(std::uint8_t(e.sex));
        w.var(e.culture);
        w.u8(e.age);
        w.var(e.worn.size());
        for (auto s : e.worn) w.var(s);
        w.var(e.held);
    }
    if (e.fields & fieldPos) {
        w.f32(e.x);
        w.f32(e.y);
        w.f32(e.z);
    }
    if (e.fields & fieldFacing) {
        constexpr float kTwoPi = 6.28318530718f;
        float a = e.yaw / kTwoPi;
        a -= float(int(a));
        if (a < 0) a += 1.0f;
        w.u16(std::uint16_t(a * 65536.0f) & 0xFFFF);
    }
    if (e.fields & fieldAct) {
        w.var(e.state);
        w.var(e.act);
        const float pr = e.progress * 255.0f + 0.5f;
        w.u8(std::uint8_t(pr < 0 ? 0 : pr > 255 ? 255 : pr));
        w.f32(e.destX);
        w.f32(e.destY);
    }
    if (e.fields & fieldVital) {
        w.u8(e.flags);
        const float hp = e.health * 255.0f + 0.5f;
        w.u8(std::uint8_t(hp < 0 ? 0 : hp > 255 ? 255 : hp));
    }
}

inline bool decodeEntity(Reader& r, EntityRecord& e) {
    e.id = std::uint32_t(r.var());
    e.removed = r.u8() != 0;
    if (e.removed) return r.ok();
    e.fields = std::uint32_t(r.var());
    if (e.fields & fieldLook) {
        e.kind = EntityKind(r.u8());
        e.species = std::uint32_t(r.var());
        e.sex = char(r.u8());
        e.culture = std::uint32_t(r.var());
        e.age = r.u8();
        e.worn.resize(r.count(1));
        for (auto& s : e.worn) s = std::uint32_t(r.var());
        e.held = std::uint32_t(r.var());
    }
    if (e.fields & fieldPos) {
        e.x = r.f32();
        e.y = r.f32();
        e.z = r.f32();
    }
    if (e.fields & fieldFacing) e.yaw = float(r.u16()) / 65536.0f * 6.28318530718f;
    if (e.fields & fieldAct) {
        e.state = std::uint32_t(r.var());
        e.act = std::uint32_t(r.var());
        e.progress = float(r.u8()) / 255.0f;
        e.destX = r.f32();
        e.destY = r.f32();
    }
    if (e.fields & fieldVital) {
        e.flags = r.u8();
        e.health = float(r.u8()) / 255.0f;
    }
    return r.ok();
}

inline std::string encodeFrame(const Frame& f) {
    Writer w;
    w.head(MsgKind::frame);
    w.var(f.seq);
    w.u8(f.keyframe ? 1 : 0);
    w.var(f.tick);
    w.f32(f.ticksPerSecond);
    w.var(f.me);
    w.var(f.landEpoch);
    w.var(f.stringsBase);
    w.var(f.strings.size());
    for (const auto& s : f.strings) w.str(s);
    w.var(f.entities.size());
    for (const auto& e : f.entities) encodeEntity(w, e);
    return std::move(w.out);
}

inline bool decodeFrame(const std::uint8_t* p, std::size_t n, Frame& f) {
    Reader r(p, n);
    if (!r.head(MsgKind::frame)) return false;
    f.seq = r.var();
    f.keyframe = r.u8() != 0;
    f.tick = r.var();
    f.ticksPerSecond = r.f32();
    f.me = std::uint32_t(r.var());
    f.landEpoch = std::uint32_t(r.var());
    f.stringsBase = std::uint32_t(r.var());
    f.strings.resize(r.count(1));
    for (auto& s : f.strings) s = r.str();
    f.entities.resize(r.count(2));
    for (auto& e : f.entities)
        if (!decodeEntity(r, e)) return false;
    return r.ok();
}

} // namespace lr::view

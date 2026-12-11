// LR-363 (U1): the view protocol's server side (view_server.hpp).
#include "view/view_server.hpp"

#include <algorithm>
#include <cmath>
#include <set>

#include "client2d/farm2d.hpp"
#include "client2d/lobby2d.hpp"
#include "client2d/nature_src.hpp"
#include "client2d/relief2d.hpp"
#include "client2d/view2d.hpp"
#include "sim/data_fs.hpp"
#include "sim/nature.hpp"
#include "sim/relief.hpp"
#include "sim/world.hpp"

namespace lr::view {

using sim::Character;
using sim::EntityId;
using sim::World;

namespace {

constexpr std::size_t kMaxCachedChunks = 1024;

std::uint64_t chunkKey(int level, int cx, int cy) {
    return (std::uint64_t(std::uint32_t(level)) << 56) ^ (std::uint64_t(std::uint32_t(cx) & 0xFFFFFFu) << 28) ^
           std::uint64_t(std::uint32_t(cy) & 0xFFFFFFFu);
}

std::uint64_t mix(std::uint64_t h, std::uint64_t v) {
    h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
    return h;
}

float yawOf(const sim::Vec2& facing) {
    if (facing.x == 0.0 && facing.y == 0.0) return 0.0f;
    return float(std::atan2(facing.y, facing.x));
}

bool moved(float a, float b, float eps) { return std::fabs(a - b) > eps; }

} // namespace

ViewServer::ViewServer() {
    strings_.push_back("");
    stringIds_.emplace("", 0);
}

ViewServer::~ViewServer() = default;

std::uint32_t ViewServer::intern(const std::string& s) {
    const auto it = stringIds_.find(s);
    if (it != stringIds_.end()) return it->second;
    const auto id = std::uint32_t(strings_.size());
    strings_.push_back(s);
    stringIds_.emplace(s, id);
    return id;
}

Hello ViewServer::hello(const World& w, int playerId, float normalTicksPerSecond) const {
    Hello h;
    h.worldSizeM = float(w.map().sizeM);
    h.seed = w.seed();
    h.tick = w.now();
    h.ticksPerDay = std::uint32_t(sim::kTicksPerDay);
    h.minutesPerTick = 24.0f * 60.0f / float(sim::kTicksPerDay);
    h.normalTicksPerSecond = normalTicksPerSecond;
    h.setting = sim::data::setting();
    h.playerId = std::uint32_t(std::max(0, playerId));
    h.me = client2d::controlledBy(w, playerId);
    h.groundNames = client2d::groundNames();
    return h;
}

Chunk ViewServer::buildChunk(const World& w, const LandRules& rules, int level, int cx, int cy) {
    Chunk c;
    c.level = std::uint32_t(level);
    c.cx = cx, c.cy = cy;
    const int step = 1 << level;
    const int x0 = cx * kChunkCells * step, y0 = cy * kChunkCells * step;
    c.heights.resize(std::size_t(kChunkSamples) * kChunkSamples);
    const sim::Relief* rel = sim::relief(w);
    for (int y = 0; y < kChunkSamples; ++y)
        for (int x = 0; x < kChunkSamples; ++x)
            c.heights[std::size_t(y * kChunkSamples + x)] =
                rel ? float(rel->heightAt({double(x0 + x * step), double(y0 + y * step)})) : 0.0f;
    c.ground.resize(std::size_t(kChunkCells) * kChunkCells);
    if (level == 0 && rules.ground) {
        // the cells as the server's other clients see them: roads, fields, the relief's rock and snow
        client2d::Grid2d g = client2d::buildGrid(w, *rules.ground, x0, y0, kChunkCells, kChunkCells);
        if (rules.crops) client2d::paintCrops(w, *rules.crops, g);
        if (rules.relief) client2d::paintRelief(w, *rules.relief, g);
        for (int y = 0; y < kChunkCells; ++y)
            for (int x = 0; x < kChunkCells; ++x) {
                const int gx = x0 + x, gy = y0 + y;
                const bool in = gx >= g.x0 && gy >= g.y0 && gx < g.x0 + g.w && gy < g.y0 + g.h;
                c.ground[std::size_t(y * kChunkCells + x)] = in ? std::uint8_t(g.at(gx, gy)) : std::uint8_t(client2d::Ground::water);
            }
    } else if (rules.ground) {
        // far: the ground at each cell's centre (no fields, no paint)
        for (int y = 0; y < kChunkCells; ++y)
            for (int x = 0; x < kChunkCells; ++x)
                c.ground[std::size_t(y * kChunkCells + x)] =
                    std::uint8_t(client2d::groundAt(w, *rules.ground, x0 + x * step + step / 2, y0 + y * step + step / 2));
    }
    if (level == 0 && rules.nature) {
        const auto gone = sim::natureGoneIn(w, x0, y0, x0 + kChunkCells, y0 + kChunkCells);
        auto isGone = [&gone](float x, float y) {
            for (const auto& g : gone)
                if (std::fabs(g.x - x) < 0.05 && std::fabs(g.y - y) < 0.05) return true;
            return false;
        };
        std::map<std::string, std::uint32_t> artIds;
        auto art = [&](const std::string& name) {
            const auto [it, added] = artIds.emplace(name, std::uint32_t(c.natureArt.size()));
            if (added) c.natureArt.push_back(name);
            return it->second;
        };
        for (const auto& d : rules.nature->chunkDecor(w, cx, cy)) {
            if (!d.art || isGone(d.x, d.y)) continue;
            NatureItem t;
            t.art = art(*d.art);
            t.x = d.x - float(x0), t.y = d.y - float(y0);
            if (t.x < 0 || t.y < 0 || t.x > float(kChunkCells) || t.y > float(kChunkCells)) continue;
            t.scale = d.scale;
            t.flags = std::uint8_t((d.flip ? 1 : 0) | (d.snow ? 2 : 0));
            c.nature.push_back(t);
        }
        for (const auto& g : gone)   // what a felled tree, a broken stone left behind
            if (!g.left.empty()) c.nature.push_back({art(g.left), float(g.x - x0), float(g.y - y0), 1.0f, 0});
    }
    return c;
}

const std::string& ViewServer::chunk(const World& w, const LandRules& rules, int level, int cx, int cy) {
    if (world_ != &w) {
        world_ = &w;
        chunks_.clear();
        sessions_.clear();
        ++landEpoch_;
    }
    level = std::clamp(level, 0, kMaxLevel);
    CachedChunk& cc = chunks_[chunkKey(level, cx, cy)];
    cc.used = ++chunkUse_;
    // far chunks are heights and the coarse ground: they never change; level 0 follows the land
    if (cc.bytes.empty() || (level == 0 && cc.epoch != landEpoch_)) {
        cc.bytes = encodeChunk(buildChunk(w, rules, level, cx, cy));
        cc.epoch = landEpoch_;
    }
    if (chunks_.size() > kMaxCachedChunks) {   // drop the least used quarter
        std::vector<std::pair<std::uint64_t, std::uint64_t>> byUse;
        byUse.reserve(chunks_.size());
        for (const auto& [k, v] : chunks_) byUse.push_back({v.used, k});
        std::nth_element(byUse.begin(), byUse.begin() + std::ptrdiff_t(byUse.size() / 4), byUse.end());
        const std::uint64_t keep = chunkKey(level, cx, cy);
        for (std::size_t i = 0; i < byUse.size() / 4; ++i)
            if (byUse[i].second != keep) chunks_.erase(byUse[i].second);
    }
    return chunks_[chunkKey(level, cx, cy)].bytes;
}

Frame ViewServer::frame(const World& w, int playerId, std::uint64_t ack, double fx, double fy, float ticksPerSecond) {
    if (world_ != &w) {
        world_ = &w;
        chunks_.clear();
        sessions_.clear();
        ++landEpoch_;
    }
    Session& s = sessions_[playerId];
    Frame f;
    // a client that did not get the last frame (or a new one) starts over from a keyframe
    if (ack == 0 || ack != s.seq) {
        s.sent.clear();
        s.stringsSent = 0;
        f.keyframe = true;
    }
    f.seq = ++s.seq;
    f.tick = w.now();
    f.ticksPerSecond = ticksPerSecond;
    f.me = client2d::controlledBy(w, playerId);
    f.landEpoch = landEpoch_;

    const double near2 = lod.nearM * lod.nearM, mid2 = lod.midM * lod.midM, drop2 = lod.dropM * lod.dropM;
    const double obj2 = lod.objectsM * lod.objectsM;
    const auto midPhase = std::uint64_t(lod.midEvery > 0 ? lod.midEvery : 1);
    std::unordered_map<std::uint32_t, char> seen;
    seen.reserve(s.sent.size() + 64);

    // a record of what changed for one entity in reach; `due`: its turn in this frame
    auto update = [&](std::uint32_t id, bool due, const EntityRecord& now, std::uint64_t look) {
        seen[id] = 1;
        auto it = s.sent.find(id);
        const bool fresh = it == s.sent.end();
        if (!fresh && !due) return;
        Sent& old = fresh ? s.sent[id] : it->second;
        std::uint32_t fields = fresh ? fieldAll : 0;
        if (!fresh) {
            if (old.look != look) fields |= fieldLook;
            if (moved(old.x, now.x, 0.01f) || moved(old.y, now.y, 0.01f) || moved(old.z, now.z, 0.02f)) fields |= fieldPos;
            if (moved(old.yaw, now.yaw, 0.01f)) fields |= fieldFacing;
            if (old.state != now.state || old.act != now.act || moved(old.progress, now.progress, 0.02f)) fields |= fieldAct;
            if (old.flags != now.flags || moved(old.health, now.health, 0.01f)) fields |= fieldVital;
        }
        if (!fields) return;
        old = {now.x, now.y, now.z, now.yaw, now.progress, now.health, now.state, now.act, now.flags, look};
        EntityRecord r = now;
        r.fields = fields;
        f.entities.push_back(std::move(r));
    };

    // per person the cheap fields first; the look (what is worn and held: heldItemOf walks the
    // content) only for one new to the client, or when the act changed, or on its turn every
    // `lookEvery` frames; the height only when the place changed
    constexpr std::uint64_t lookEvery = 30;
    for (const auto& [id, c] : w.characters()) {
        const double dx = c.pos.x - fx, dy = c.pos.y - fy, d2 = dx * dx + dy * dy;
        const auto known = s.sent.find(id);
        const bool isKnown = known != s.sent.end();
        // the person the player leads is always sent, however far the focus (the client's camera
        // starts away from them and finds them by this)
        if (id != f.me && d2 > (isKnown ? drop2 : mid2)) continue;
        const bool due = d2 <= near2 || (f.seq + id) % midPhase == 0 || id == f.me;
        if (isKnown && !due) {
            seen[id] = 1;
            continue;
        }
        EntityRecord e;
        e.id = id;
        e.x = float(c.pos.x), e.y = float(c.pos.y);
        const bool samePlace = isKnown && !moved(known->second.x, e.x, 0.01f) && !moved(known->second.y, e.y, 0.01f) &&
                               (known->second.flags & flagUnder) == (c.under ? flagUnder : 0);
        e.z = samePlace ? known->second.z : c.under ? float(c.floorZ) : float(sim::reliefHeightAt(w, c.pos));
        e.yaw = yawOf(c.facing);
        e.state = intern(c.ai.fsm.state);
        e.act = intern(client2d::actIdOf(c));
        const auto& fs = c.ai.fsm;
        if (fs.state != "Idle" && fs.state != "Move" && fs.timer > 0 && w.now() >= fs.started) {
            const double done = double(w.now() - fs.started);
            e.progress = float(done / (done + double(fs.timer)));
        }
        const bool walking = fs.interaction == "goto" || fs.state == "Move";
        if (walking) e.destX = float(fs.dest.x), e.destY = float(fs.dest.y);
        e.flags = std::uint8_t((c.body.alive ? flagAlive : 0) | (c.body.downUntil > w.now() ? flagDown : 0) |
                               (c.controller.isPlayer() ? flagPlayer : 0) | (id == f.me ? flagMe : 0) |
                               (c.under ? flagUnder : 0) | (walking ? flagMoving : 0));
        e.health = float(std::clamp(c.body.health, 0.0, 1.0));
        std::uint64_t look = isKnown ? known->second.look : 0;
        const bool lookDue = !isKnown || known->second.state != e.state || known->second.act != e.act ||
                             (f.seq + id) % lookEvery == 0;
        if (lookDue) {
            e.kind = c.isAnimal() ? EntityKind::beast : EntityKind::person;
            e.species = intern(c.species);
            e.sex = c.body.sex;
            e.culture = intern(c.culture);
            e.age = std::uint8_t(std::clamp(c.body.ageDays / sim::kDaysPerYear, 0, 255));
            for (const auto& [slot, item] : c.worn) e.worn.push_back(intern(item));
            e.held = c.isAnimal() ? 0 : intern(client2d::heldItemOf(w, c));
            look = mix(mix(mix(e.species, e.culture), mix(std::uint64_t(e.sex), e.age)), mix(e.held, std::uint64_t(e.kind)));
            for (auto wv : e.worn) look = mix(look, wv);
        }
        update(id, true, e, look);
    }

    // things: the objects near the focus, picked out of all (tens of thousands) only when the focus
    // moved on or every `objectsEvery` frames; between, the picked ones are looked at
    constexpr std::uint64_t objectsEvery = 20;
    const double refocus2 = 20.0 * 20.0;
    const double ox = fx - s.objectsAtX, oy = fy - s.objectsAtY;
    if (f.keyframe || ox * ox + oy * oy > refocus2 || f.seq % objectsEvery == 0) {
        s.objectsNear.clear();
        const std::set<EntityId> claimed = sim::natureClaimedIds(w);   // drawn as the land's nature
        const double pick2 = (lod.objectsM + 25.0) * (lod.objectsM + 25.0);
        for (const auto& [id, o] : w.objects()) {
            const double dx = o.pos.x - fx, dy = o.pos.y - fy;
            if (dx * dx + dy * dy <= pick2 && !claimed.count(id)) s.objectsNear.push_back(id);
        }
        s.objectsAtX = fx, s.objectsAtY = fy;
    }
    for (const EntityId id : s.objectsNear) {
        const auto it = w.objects().find(id);
        if (it == w.objects().end()) continue;
        const sim::WorldObject& o = it->second;
        const double dx = o.pos.x - fx, dy = o.pos.y - fy;
        if (dx * dx + dy * dy > obj2) continue;
        const auto known = s.sent.find(id);
        if (known != s.sent.end() && !moved(known->second.x, float(o.pos.x), 0.01f) && !moved(known->second.y, float(o.pos.y), 0.01f) &&
            !moved(known->second.yaw, float(o.yaw), 0.01f)) {
            seen[id] = 1;   // a thing that did not move: nothing to say
            continue;
        }
        EntityRecord e;
        e.id = id;
        e.kind = EntityKind::object;
        e.species = intern(o.type);
        e.x = float(o.pos.x), e.y = float(o.pos.y);
        e.z = o.under ? float(o.floorZ) : float(sim::reliefHeightAt(w, o.pos));
        e.yaw = float(o.yaw);
        e.flags = std::uint8_t(flagAlive | (o.under ? flagUnder : 0));
        e.health = 1.0f;
        update(id, true, e, mix(e.species, std::uint64_t(EntityKind::object)));
    }

    for (auto it = s.sent.begin(); it != s.sent.end();) {   // gone, or out of reach
        if (seen.count(it->first)) {
            ++it;
            continue;
        }
        EntityRecord r;
        r.id = it->first;
        r.removed = true;
        f.entities.push_back(r);
        it = s.sent.erase(it);
    }

    f.stringsBase = s.stringsSent;
    f.strings.assign(strings_.begin() + std::ptrdiff_t(s.stringsSent), strings_.end());
    s.stringsSent = std::uint32_t(strings_.size());
    return f;
}

} // namespace lr::view

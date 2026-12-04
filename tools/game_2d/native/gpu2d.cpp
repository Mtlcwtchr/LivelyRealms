// LR-194: the 2D client's renderer on SDL_GPU, with SDL_Renderer's functions. See gpu2d.hpp.
// Built without gpu2d_redirect.hpp (G2_IMPL): SDL_Renderer and SDL_Texture here are SDL's own.
#include "gpu2d.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>

#include "gpu2d_shaders.h"

namespace {

enum class Kind : std::uint8_t { Draw, Clear, Upload, Mesh, Program, Replay };

constexpr int kSlots = 8;   // textures one draw call binds (sprite.frag)

// SDL_Vertex and the slot of the batch's texture it samples
struct V {
    SDL_FPoint pos;
    SDL_FColor color;
    SDL_FPoint uv;
    float slot;
    float z;   // depth: 0 in front of everything
};

struct Cmd {
    Kind kind = Kind::Draw;
    G2Texture* target = nullptr;   // never null: the frame is a texture too
    G2Texture* tex[kSlots] = {};   // Draw: the textures of the batch (null = white)
    std::uint8_t smp[kSlots] = {}; // and their samplers: bit 0 linear, bit 1 wrap
    std::uint8_t slots = 0;
    std::uint8_t blend = 0;        // index into the pipeline table
    bool clipOn = false;
    SDL_Rect clip{};
    std::uint32_t first = 0, count = 0;   // Draw: vertices
    SDL_FColor color{};                   // Clear
    std::size_t off = 0;                  // Upload: bytes into the staging blob
    SDL_Rect rect{};                      // Upload: where in the texture
    G2Mesh* mesh = nullptr;               // Mesh: what, with tex[0]/smp[0], shifted by (ox, oy, od) and kz
    float shift[4] = {};                  // Replay: (dx, dy, the depth, 1) for sprite.vert, its vertices in mesh
    G2Program* prog = nullptr;            // Program: drawn with mesh as its buffer
    std::uint32_t verts = 0, instances = 0;
    std::size_t uoff = 0, ubytes = 0;     // its uniforms in G2Renderer::ublob
};

constexpr int kBlends = 7;   // NONE, BLEND, ADD, MOD, MUL, BLEND_PREMULTIPLIED, ADD_PREMULTIPLIED

int blendIndex(SDL_BlendMode m) {
    switch (m) {
        case SDL_BLENDMODE_BLEND: return 1;
        case SDL_BLENDMODE_ADD: return 2;
        case SDL_BLENDMODE_MOD: return 3;
        case SDL_BLENDMODE_MUL: return 4;
        case SDL_BLENDMODE_BLEND_PREMULTIPLIED: return 5;
        case SDL_BLENDMODE_ADD_PREMULTIPLIED: return 6;
        default: return 0;
    }
}

SDL_GPUColorTargetBlendState blendState(int i) {
    SDL_GPUColorTargetBlendState b{};
    b.color_blend_op = SDL_GPU_BLENDOP_ADD;
    b.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    b.enable_blend = i != 0;
    using F = SDL_GPUBlendFactor;
    auto set = [&](F sc, F dc, F sa, F da) {
        b.src_color_blendfactor = sc, b.dst_color_blendfactor = dc, b.src_alpha_blendfactor = sa, b.dst_alpha_blendfactor = da;
    };
    switch (i) {
        case 1: set(SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA); break;
        case 2: set(SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ONE); break;
        case 3: set(SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_SRC_COLOR, SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ONE); break;
        case 4: set(SDL_GPU_BLENDFACTOR_DST_COLOR, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ONE); break;
        case 5: set(SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA); break;
        case 6: set(SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ONE); break;
        default: set(SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ZERO); break;
    }
    return b;
}

bool formatHasAlpha(SDL_PixelFormat f) { return SDL_ISPIXELFORMAT_ALPHA(f); }

}  // namespace

struct G2Texture {
    G2Renderer* r = nullptr;
    SDL_Texture* sdl = nullptr;      // SDL back end
    SDL_GPUTexture* gpu = nullptr;   // GPU back end
    SDL_GPUTextureFormat gfmt = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
    SDL_PixelFormat fmt = SDL_PIXELFORMAT_ARGB8888;
    SDL_TextureAccess access = SDL_TEXTUREACCESS_STATIC;
    int w = 0, h = 0;
    SDL_BlendMode blend = SDL_BLENDMODE_NONE;
    SDL_ScaleMode scale = SDL_SCALEMODE_LINEAR;
    float cr = 1, cg = 1, cb = 1, ca = 1;
    bool clipOn = false;   // the clip rect of this texture as a render target
    SDL_Rect clip{};
};

struct G2Mesh {
    G2Renderer* r = nullptr;
    SDL_GPUBuffer* buf = nullptr;
    std::uint32_t n = 0;
};

// LR-194 step 4: draws kept on the GPU (g2_BeginRecord): their vertices in a buffer, in batches as addDraw makes them
struct G2Rec {
    G2Renderer* r = nullptr;
    std::vector<V> v;   // while recording
    struct Seg {
        G2Texture* tex[kSlots] = {};
        std::uint8_t smp[kSlots] = {};
        std::uint8_t slots = 0, blend = 0;
        std::uint32_t first = 0, count = 0;
    };
    std::vector<Seg> segs;
    bool bad = false;          // drew where a replay cannot (another target, a clip, a mesh)
    G2Mesh* mesh = nullptr;
    std::uint64_t gen = 0;     // the renderer's texGen when made: a texture it uses was destroyed since
};

struct G2Program {
    G2Renderer* r = nullptr;
    SDL_GPUShader* vs = nullptr;
    G2ProgramDesc desc{};
    SDL_GPUGraphicsPipeline* p[kBlends] = {};   // on the frame, with its depth buffer
    struct Flat {                               // LR-194 step 4: on a texture target (no depth), made when first used
        SDL_GPUTextureFormat fmt;
        SDL_GPUGraphicsPipeline* p[kBlends];
        bool tried[kBlends];
    };
    std::vector<Flat> flat;
};

struct G2Renderer {
    bool gpu = false;
    std::string name;
    // SDL back end
    SDL_Renderer* sdl = nullptr;
    // GPU back end
    SDL_Window* win = nullptr;
    SDL_GPUDevice* dev = nullptr;
    bool claimed = false;
    int vsync = 1;
    Uint64 paceNs = 0, nextNs = 0;   // vsync over MAILBOX: frames held to the display's refresh
    G2Texture back;              // the frame; blitted to the swapchain on present
    G2Texture* target = nullptr; // null = back
    float dr = 1, dg = 1, db = 1, da = 1;
    SDL_BlendMode dblend = SDL_BLENDMODE_NONE;
    float sx = 1, sy = 1;
    std::vector<V> verts;
    std::vector<Cmd> cmds;
    std::vector<std::uint8_t> staging;   // texture uploads of this frame
    std::vector<G2Texture*> dead;        // destroyed, released after the next submit
    std::vector<G2Mesh*> deadMeshes;
    G2Rec* rec = nullptr;                // recording now (g2_BeginRecord)
    std::uint64_t texGen = 0;            // bumped when a texture a recording uses is destroyed
    std::unordered_map<G2Texture*, int> recTex;   // the textures the recordings use, and how many
    struct MeshUp {
        G2Mesh* m;
        std::size_t off, bytes;
    };
    std::vector<MeshUp> meshUps;         // meshes made this frame: uploaded before the frame's draws
    float dz = 0;                        // the depth of what is drawn now (g2_SetDrawDepth)
    SDL_GPUTexture* depth = nullptr;     // the frame's depth buffer
    bool depthClear = true;              // the next pass on the frame clears it
    SDL_GPUTextureFormat depthFmt = SDL_GPU_TEXTUREFORMAT_INVALID;
    SDL_GPUShader* vs = nullptr;
    SDL_GPUShader* fs = nullptr;
    SDL_GPUShader* mvs = nullptr;        // mesh.vert
    SDL_GPUShader* cfs = nullptr;        // cutout.frag
    std::vector<std::uint8_t> ublob;     // the programs' uniforms of this frame
    std::vector<G2Program*> programs;
    struct Pipe {
        SDL_GPUTextureFormat fmt;
        bool depth, mesh;
        SDL_GPUGraphicsPipeline* p[kBlends];
    };
    std::vector<Pipe> pipes;
    SDL_GPUSampler* samplers[4] = {};
    G2Texture* white = nullptr;
    G2Texture* debugFont = nullptr;
    SDL_GPUBuffer* vbuf = nullptr;
    std::uint32_t vbufCap = 0;
    SDL_GPUTransferBuffer* tbuf = nullptr;
    std::uint32_t tbufCap = 0;
    SDL_GPUFence* lastFence = nullptr;   // headless: one frame in flight
    G2Stats stats, last;
};

SDL_GPUGraphicsPipeline* programFor(G2Renderer* r, G2Program* p, SDL_GPUTextureFormat fmt, bool depth, int b);

namespace {

G2Texture* cur(G2Renderer* r) { return r->target ? r->target : &r->back; }

// A pipeline for a target format, with or without the frame's depth buffer; sprites test the depth,
// meshes (the ground) test and write it.
SDL_GPUGraphicsPipeline* pipeline(G2Renderer* r, SDL_GPUTextureFormat fmt, bool depth, bool mesh, int blend) {
    for (auto& p : r->pipes)
        if (p.fmt == fmt && p.depth == depth && p.mesh == mesh) return p.p[blend];
    G2Renderer::Pipe np{fmt, depth, mesh, {}};
    for (int b = 0; b < kBlends; ++b) {
        SDL_GPUGraphicsPipelineCreateInfo pi{};
        pi.vertex_shader = mesh ? r->mvs : r->vs;
        pi.fragment_shader = r->fs;
        SDL_GPUVertexBufferDescription vb{};
        vb.slot = 0;
        vb.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
        SDL_GPUVertexAttribute at[5]{};
        if (mesh) {
            vb.pitch = sizeof(G2MeshVertex);
            at[0] = {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(G2MeshVertex, x)};
            at[1] = {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(G2MeshVertex, color)};
            at[2] = {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(G2MeshVertex, u)};
            pi.vertex_input_state.num_vertex_attributes = 3;
        } else {
            vb.pitch = sizeof(V);
            at[0] = {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(V, pos)};
            at[1] = {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(V, color)};
            at[2] = {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(V, uv)};
            at[3] = {3, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, offsetof(V, slot)};
            at[4] = {4, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, offsetof(V, z)};
            pi.vertex_input_state.num_vertex_attributes = 5;
        }
        pi.vertex_input_state.vertex_buffer_descriptions = &vb;
        pi.vertex_input_state.num_vertex_buffers = 1;
        pi.vertex_input_state.vertex_attributes = at;
        pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pi.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        pi.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        pi.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
        SDL_GPUColorTargetDescription ct{};
        ct.format = fmt;
        ct.blend_state = blendState(b);
        pi.target_info.color_target_descriptions = &ct;
        pi.target_info.num_color_targets = 1;
        if (depth) {
            pi.target_info.has_depth_stencil_target = true;
            pi.target_info.depth_stencil_format = r->depthFmt;
            pi.depth_stencil_state.enable_depth_test = true;
            pi.depth_stencil_state.enable_depth_write = mesh;
            pi.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        }
        np.p[b] = SDL_CreateGPUGraphicsPipeline(r->dev, &pi);
        if (!np.p[b]) std::cerr << "gpu2d: pipeline: " << SDL_GetError() << "\n";
    }
    r->pipes.push_back(np);
    return r->pipes.back().p[blend];
}

SDL_GPUTexture* makeGpuTexture(G2Renderer* r, SDL_GPUTextureFormat fmt, int w, int h) {
    SDL_GPUTextureCreateInfo ti{};
    ti.type = SDL_GPU_TEXTURETYPE_2D;
    ti.format = fmt;
    ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    ti.width = std::uint32_t(std::max(1, w));
    ti.height = std::uint32_t(std::max(1, h));
    ti.layer_count_or_depth = 1;
    ti.num_levels = 1;
    ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUTexture* t = SDL_CreateGPUTexture(r->dev, &ti);
    if (!t) std::cerr << "gpu2d: texture " << w << "x" << h << ": " << SDL_GetError() << "\n";
    return t;
}

// The frame follows the window's size; only between frames, never under recorded commands.
void ensureBack(G2Renderer* r) {
    if (!r->cmds.empty()) return;
    int w = r->back.w, h = r->back.h;
    if (r->win) SDL_GetWindowSizeInPixels(r->win, &w, &h);
    w = std::max(1, w), h = std::max(1, h);
    if (r->back.gpu && w == r->back.w && h == r->back.h) return;
    if (r->back.gpu) SDL_ReleaseGPUTexture(r->dev, r->back.gpu);
    r->back.gpu = makeGpuTexture(r, SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM, w, h);
    r->back.w = w, r->back.h = h;
    if (r->depth) SDL_ReleaseGPUTexture(r->dev, r->depth), r->depth = nullptr;
    if (r->depthFmt != SDL_GPU_TEXTUREFORMAT_INVALID) {
        SDL_GPUTextureCreateInfo ti{};
        ti.type = SDL_GPU_TEXTURETYPE_2D;
        ti.format = r->depthFmt;
        ti.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
        ti.width = std::uint32_t(w), ti.height = std::uint32_t(h);
        ti.layer_count_or_depth = 1, ti.num_levels = 1;
        ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
        r->depth = SDL_CreateGPUTexture(r->dev, &ti);
        r->depthClear = true;
    }
}

std::uint32_t align16(std::size_t n) { return std::uint32_t((n + 15) & ~std::size_t(15)); }

// Runs the recorded commands into one command buffer. `read` downloads a rect of a target at the end.
struct ReadBack {
    G2Texture* t = nullptr;
    SDL_Rect rect{};
    SDL_Surface* out = nullptr;
};

void flush(G2Renderer* r, bool present, ReadBack* read) {
    SDL_GPUCommandBuffer* cb = SDL_AcquireGPUCommandBuffer(r->dev);
    if (!cb) {
        std::cerr << "gpu2d: command buffer: " << SDL_GetError() << "\n";
        r->verts.clear(), r->cmds.clear(), r->staging.clear();
        return;
    }
    // one transfer: vertices first, then the texture uploads
    const std::size_t vbytes = r->verts.size() * sizeof(V);
    const std::size_t total = align16(vbytes) + r->staging.size();
    if (total > 0) {
        if (total > r->tbufCap) {
            if (r->tbuf) SDL_ReleaseGPUTransferBuffer(r->dev, r->tbuf);
            r->tbufCap = std::max<std::uint32_t>(align16(total * 3 / 2), 1u << 20);
            SDL_GPUTransferBufferCreateInfo ti{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, r->tbufCap, 0};
            r->tbuf = SDL_CreateGPUTransferBuffer(r->dev, &ti);
        }
        if (vbytes > r->vbufCap) {
            if (r->vbuf) SDL_ReleaseGPUBuffer(r->dev, r->vbuf);
            r->vbufCap = std::max<std::uint32_t>(align16(vbytes * 3 / 2), 1u << 20);
            SDL_GPUBufferCreateInfo bi{SDL_GPU_BUFFERUSAGE_VERTEX, r->vbufCap, 0};
            r->vbuf = SDL_CreateGPUBuffer(r->dev, &bi);
        }
        auto* p = static_cast<std::uint8_t*>(SDL_MapGPUTransferBuffer(r->dev, r->tbuf, true));
        if (p) {
            if (vbytes) std::memcpy(p, r->verts.data(), vbytes);
            if (!r->staging.empty()) std::memcpy(p + align16(vbytes), r->staging.data(), r->staging.size());
            SDL_UnmapGPUTransferBuffer(r->dev, r->tbuf);
        }
        if (vbytes || !r->meshUps.empty()) {
            SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cb);
            if (vbytes) {
                SDL_GPUTransferBufferLocation src{r->tbuf, 0};
                SDL_GPUBufferRegion dst{r->vbuf, 0, std::uint32_t(vbytes)};
                SDL_UploadToGPUBuffer(cp, &src, &dst, true);
            }
            for (const auto& u : r->meshUps) {
                SDL_GPUTransferBufferLocation src{r->tbuf, align16(vbytes) + std::uint32_t(u.off)};
                SDL_GPUBufferRegion dst{u.m->buf, 0, std::uint32_t(u.bytes)};
                SDL_UploadToGPUBuffer(cp, &src, &dst, false);
                ++r->stats.uploads;
            }
            SDL_EndGPUCopyPass(cp);
        }
    }
    r->meshUps.clear();
    const std::uint32_t upBase = align16(vbytes);

    SDL_GPURenderPass* pass = nullptr;
    G2Texture* passTarget = nullptr;
    SDL_GPUGraphicsPipeline* boundPipe = nullptr;
    SDL_GPUBuffer* boundVb = nullptr;
    bool passDepth = false;
    SDL_GPUTextureSamplerBinding bound[kSlots]{};
    bool scissorFull = true;
    SDL_Rect boundClip{-1, -1, -1, -1};
    auto endPass = [&] {
        if (pass) SDL_EndGPURenderPass(pass);
        pass = nullptr, passTarget = nullptr;
    };
    auto beginPass = [&](G2Texture* t, const SDL_FColor* clear) {
        endPass();
        SDL_GPUColorTargetInfo ci{};
        ci.texture = t->gpu;
        ci.load_op = clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
        if (clear) ci.clear_color = *clear;
        ci.store_op = SDL_GPU_STOREOP_STORE;
        // the frame has the depth buffer: cleared with the frame (RenderClear) or once after it is made
        SDL_GPUDepthStencilTargetInfo di{};
        passDepth = t == &r->back && r->depth;
        if (passDepth) {
            di.texture = r->depth;
            di.load_op = clear || r->depthClear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
            di.clear_depth = 1.0f;
            di.store_op = SDL_GPU_STOREOP_STORE;
            di.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
            di.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
            r->depthClear = false;
        }
        pass = SDL_BeginGPURenderPass(cb, &ci, 1, passDepth ? &di : nullptr);
        passTarget = t;
        boundPipe = nullptr, boundVb = nullptr, boundClip = {-1, -1, -1, -1}, scissorFull = false;
        for (auto& b : bound) b = {};
        ++r->stats.passes;
        if (!pass) return;
        SDL_GPUViewport vp{0, 0, float(t->w), float(t->h), 0, 1};
        SDL_SetGPUViewport(pass, &vp);
        const float u[8] = {2.0f / float(t->w), 2.0f / float(t->h), 0, 0, 0, 0, 0, 0};
        SDL_PushGPUVertexUniformData(cb, 0, u, sizeof u);
    };

    static int dump = SDL_getenv("LR_2D_GPU_DUMP") ? std::atoi(SDL_getenv("LR_2D_GPU_DUMP")) : -1;
    if (dump >= 0 && present && dump-- == 0)
        for (const Cmd& c : r->cmds)
            std::cerr << "G2 " << (c.kind == Kind::Draw ? "draw" : c.kind == Kind::Clear ? "clear" : c.kind == Kind::Mesh ? "mesh" : c.kind == Kind::Replay ? "replay" : c.kind == Kind::Program ? "program" : "upload") << " target " << (void*)c.target
                      << " " << (c.target ? c.target->w : 0) << "x" << (c.target ? c.target->h : 0) << " blend " << int(c.blend) << " slots " << int(c.slots)
                      << " n " << c.count << " tex0 " << (void*)c.tex[0] << "\n";
    for (const Cmd& c : r->cmds) {
        if (!c.target || !c.target->gpu) continue;
        if (c.kind == Kind::Clear) {
            beginPass(c.target, &c.color);
            continue;
        }
        if (c.kind == Kind::Upload) {
            endPass();
            SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cb);
            SDL_GPUTextureTransferInfo src{r->tbuf, upBase + std::uint32_t(c.off), std::uint32_t(c.rect.w), std::uint32_t(c.rect.h)};
            SDL_GPUTextureRegion dst{};
            dst.texture = c.target->gpu;
            dst.x = std::uint32_t(c.rect.x), dst.y = std::uint32_t(c.rect.y);
            dst.w = std::uint32_t(c.rect.w), dst.h = std::uint32_t(c.rect.h), dst.d = 1;
            SDL_UploadToGPUTexture(cp, &src, &dst, false);
            SDL_EndGPUCopyPass(cp);
            ++r->stats.uploads;
            continue;
        }
        if (!pass || passTarget != c.target) beginPass(c.target, nullptr);
        if (!pass) continue;
        if (c.kind == Kind::Program) {
            G2Program* pr = c.prog;
            SDL_GPUGraphicsPipeline* gp = programFor(r, pr, c.target->gfmt, passDepth, c.blend);
            if (!gp || !c.mesh || !c.mesh->buf) continue;
            if (gp != boundPipe) SDL_BindGPUGraphicsPipeline(pass, gp), boundPipe = gp;
            if (c.mesh->buf != boundVb) {
                SDL_GPUBufferBinding vb{c.mesh->buf, 0};
                SDL_BindGPUVertexBuffers(pass, 0, &vb, 1);
                boundVb = c.mesh->buf;
            }
            G2Texture* t = c.tex[0] && c.tex[0]->gpu ? c.tex[0] : r->white;
            SDL_GPUTextureSamplerBinding tb[kSlots];
            for (int i = 0; i < kSlots; ++i) tb[i] = {t->gpu, r->samplers[c.smp[0]]};
            SDL_BindGPUFragmentSamplers(pass, 0, tb, pr->desc.cutout || pr->desc.depthOnly ? 1 : kSlots);
            for (auto& b : bound) b = {};   // the sprites bind theirs again
            if (!scissorFull) {
                const SDL_Rect all{0, 0, c.target->w, c.target->h};
                SDL_SetGPUScissor(pass, &all);
                scissorFull = true;
            }
            SDL_PushGPUVertexUniformData(cb, 0, r->ublob.data() + c.uoff, std::uint32_t(c.ubytes));
            SDL_DrawGPUPrimitives(pass, c.verts, c.instances, 0, 0);
            ++r->stats.draws;
            const float u[8] = {2.0f / float(c.target->w), 2.0f / float(c.target->h), 0, 0, 0, 0, 0, 0};
            SDL_PushGPUVertexUniformData(cb, 0, u, sizeof u);
            continue;
        }
        const bool mesh = c.kind == Kind::Mesh, replay = c.kind == Kind::Replay;
        SDL_GPUGraphicsPipeline* gp = pipeline(r, c.target->gfmt, passDepth, mesh, c.blend);
        if (!gp) continue;
        if (gp != boundPipe) SDL_BindGPUGraphicsPipeline(pass, gp), boundPipe = gp;
        SDL_GPUBuffer* vbuf = mesh || replay ? (c.mesh ? c.mesh->buf : nullptr) : r->vbuf;
        if (!vbuf) continue;
        if (vbuf != boundVb) {
            SDL_GPUBufferBinding vb{vbuf, 0};
            SDL_BindGPUVertexBuffers(pass, 0, &vb, 1);
            boundVb = vbuf;
        }
        if (mesh) {
            const float u[8] = {2.0f / float(c.target->w), 2.0f / float(c.target->h), c.shift[3], 0, c.shift[0], c.shift[1], c.shift[2], 0};
            SDL_PushGPUVertexUniformData(cb, 0, u, sizeof u);
        } else if (replay) {
            const float u[8] = {2.0f / float(c.target->w), 2.0f / float(c.target->h), 0, 0, c.shift[0], c.shift[1], c.shift[2], c.shift[3]};
            SDL_PushGPUVertexUniformData(cb, 0, u, sizeof u);
        }
        SDL_GPUTextureSamplerBinding tb[kSlots];
        bool same = true;
        for (int i = 0; i < kSlots; ++i) {
            G2Texture* t = i < c.slots && c.tex[i] && c.tex[i]->gpu ? c.tex[i] : r->white;
            tb[i] = {t->gpu, r->samplers[i < c.slots ? c.smp[i] : 0]};
            same = same && tb[i].texture == bound[i].texture && tb[i].sampler == bound[i].sampler;
        }
        if (!same) {
            SDL_BindGPUFragmentSamplers(pass, 0, tb, kSlots);
            std::copy(tb, tb + kSlots, bound);
        }
        if (c.clipOn) {
            SDL_Rect cl = c.clip;
            const int x0 = std::clamp(cl.x, 0, c.target->w), y0 = std::clamp(cl.y, 0, c.target->h);
            const int x1 = std::clamp(cl.x + cl.w, 0, c.target->w), y1 = std::clamp(cl.y + cl.h, 0, c.target->h);
            if (x1 <= x0 || y1 <= y0) continue;
            cl = {x0, y0, x1 - x0, y1 - y0};
            if (scissorFull || cl.x != boundClip.x || cl.y != boundClip.y || cl.w != boundClip.w || cl.h != boundClip.h) {
                SDL_SetGPUScissor(pass, &cl);
                boundClip = cl, scissorFull = false;
            }
        } else if (!scissorFull) {
            const SDL_Rect all{0, 0, c.target->w, c.target->h};
            SDL_SetGPUScissor(pass, &all);
            scissorFull = true;
        }
        SDL_DrawGPUPrimitives(pass, mesh ? c.mesh->n : c.count, 1, mesh ? 0 : c.first, 0);
        ++r->stats.draws;
        if (mesh || replay) {   // the sprites' uniform back (u_off unused there, but keep the push in step)
            const float u[8] = {2.0f / float(c.target->w), 2.0f / float(c.target->h), 0, 0, 0, 0, 0, 0};
            SDL_PushGPUVertexUniformData(cb, 0, u, sizeof u);
        }
    }
    endPass();
    r->stats.vertices = int(r->verts.size());
    r->stats.commands = int(r->cmds.size());

    SDL_GPUTransferBuffer* down = nullptr;
    if (read && read->t && read->t->gpu && read->rect.w > 0 && read->rect.h > 0) {
        const std::uint32_t bytes = std::uint32_t(read->rect.w * read->rect.h * 4);
        SDL_GPUTransferBufferCreateInfo ti{SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, bytes, 0};
        down = SDL_CreateGPUTransferBuffer(r->dev, &ti);
        SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cb);
        SDL_GPUTextureRegion src{};
        src.texture = read->t->gpu;
        src.x = std::uint32_t(read->rect.x), src.y = std::uint32_t(read->rect.y);
        src.w = std::uint32_t(read->rect.w), src.h = std::uint32_t(read->rect.h), src.d = 1;
        SDL_GPUTextureTransferInfo dst{down, 0, std::uint32_t(read->rect.w), std::uint32_t(read->rect.h)};
        SDL_DownloadFromGPUTexture(cp, &src, &dst);
        SDL_EndGPUCopyPass(cp);
    }
    if (present && r->claimed) {
        SDL_GPUTexture* sw = nullptr;
        Uint32 sw_w = 0, sw_h = 0;
        if (SDL_WaitAndAcquireGPUSwapchainTexture(cb, r->win, &sw, &sw_w, &sw_h) && sw) {
            SDL_GPUBlitInfo bi{};
            bi.source.texture = r->back.gpu;
            bi.source.w = std::uint32_t(r->back.w), bi.source.h = std::uint32_t(r->back.h);
            bi.destination.texture = sw;
            bi.destination.w = sw_w, bi.destination.h = sw_h;
            bi.load_op = SDL_GPU_LOADOP_DONT_CARE;
            bi.filter = SDL_GPU_FILTER_NEAREST;
            SDL_BlitGPUTexture(cb, &bi);
        }
    }
    const bool wait = down || !r->claimed;
    SDL_GPUFence* fence = nullptr;
    if (wait) fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cb);
    else SDL_SubmitGPUCommandBuffer(cb);
    if (down) {
        if (fence) SDL_WaitForGPUFences(r->dev, true, &fence, 1);
        if (fence) SDL_ReleaseGPUFence(r->dev, fence), fence = nullptr;
        const SDL_PixelFormat pf = read->t->gfmt == SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM ? SDL_PIXELFORMAT_RGBA32 : SDL_PIXELFORMAT_ARGB8888;
        read->out = SDL_CreateSurface(read->rect.w, read->rect.h, pf);
        if (auto* p = static_cast<const std::uint8_t*>(SDL_MapGPUTransferBuffer(r->dev, down, false))) {
            if (read->out)
                for (int y = 0; y < read->rect.h; ++y)
                    std::memcpy(static_cast<std::uint8_t*>(read->out->pixels) + y * read->out->pitch, p + y * read->rect.w * 4, std::size_t(read->rect.w) * 4);
            SDL_UnmapGPUTransferBuffer(r->dev, down);
        }
        SDL_ReleaseGPUTransferBuffer(r->dev, down);
    } else if (fence) {
        // headless: no swapchain holds the pace, so keep at most one frame in flight
        if (r->lastFence) {
            SDL_WaitForGPUFences(r->dev, true, &r->lastFence, 1);
            SDL_ReleaseGPUFence(r->dev, r->lastFence);
        }
        r->lastFence = fence;
    }
    // what was destroyed during the frame goes now; SDL keeps the GPU objects until the GPU is done
    for (G2Texture* t : r->dead) {
        if (t->gpu) SDL_ReleaseGPUTexture(r->dev, t->gpu);
        delete t;
    }
    r->dead.clear();
    for (G2Mesh* m : r->deadMeshes) {
        if (m->buf) SDL_ReleaseGPUBuffer(r->dev, m->buf);
        delete m;
    }
    r->deadMeshes.clear();
    r->ublob.clear();
    r->verts.clear();
    r->cmds.clear();
    r->staging.clear();
    if (r->tbufCap > (64u << 20)) {   // a burst of uploads (loading the atlases) does not keep its buffer
        SDL_ReleaseGPUTransferBuffer(r->dev, r->tbuf);
        r->tbuf = nullptr, r->tbufCap = 0;
    }
    if (r->staging.capacity() > (64u << 20)) std::vector<std::uint8_t>().swap(r->staging);
}

// The swapchain's present mode. FIFO waits a whole extra refresh and more on a laptop whose screen hangs on
// the other GPU (RTX 3070 + Intel UHD at 144 Hz: exactly 30 FPS), so vsync is MAILBOX where the window has
// it, paced to the display's refresh here, and FIFO otherwise. Without vsync MAILBOX, else IMMEDIATE.
// LR_2D_PRESENT=fifo|mailbox|immediate and LR_2D_FRAMES=1..3 override (measuring).
bool applyPresent(G2Renderer* r) {
    auto ok = [&](SDL_GPUPresentMode m) { return SDL_WindowSupportsGPUPresentMode(r->dev, r->win, m); };
    SDL_GPUPresentMode m = SDL_GPU_PRESENTMODE_VSYNC;
    if (ok(SDL_GPU_PRESENTMODE_MAILBOX)) m = SDL_GPU_PRESENTMODE_MAILBOX;
    else if (r->vsync == 0 && ok(SDL_GPU_PRESENTMODE_IMMEDIATE)) m = SDL_GPU_PRESENTMODE_IMMEDIATE;
    if (const char* e = SDL_getenv("LR_2D_PRESENT")) {
        const std::string v = e;
        const SDL_GPUPresentMode want = v == "mailbox" ? SDL_GPU_PRESENTMODE_MAILBOX
                                        : v == "immediate" ? SDL_GPU_PRESENTMODE_IMMEDIATE : SDL_GPU_PRESENTMODE_VSYNC;
        if (ok(want)) m = want;
    }
    r->paceNs = 0;
    if (r->vsync != 0 && m == SDL_GPU_PRESENTMODE_MAILBOX) {
        const SDL_DisplayMode* dm = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(r->win));
        const float hz = dm && dm->refresh_rate > 1 ? dm->refresh_rate : 60.0f;
        r->paceNs = Uint64(1e9 / hz);
    }
    int frames = 2;
    if (const char* e = SDL_getenv("LR_2D_FRAMES")) frames = std::clamp(std::atoi(e), 1, 3);
    SDL_SetGPUAllowedFramesInFlight(r->dev, Uint32(frames));
    return SDL_SetGPUSwapchainParameters(r->dev, r->win, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, m);
}

bool gpuOpen(G2Renderer* r, SDL_Window* win) {
    const char* drv = SDL_getenv("LR_2D_GPU_DRIVER");   // default vulkan; the shaders are SPIR-V
    r->dev = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, SDL_getenv("LR_2D_GPU_DEBUG") != nullptr, drv ? drv : "vulkan");
    if (!r->dev) {
        std::cerr << "gpu2d: no GPU device (" << SDL_GetError() << "), using SDL_Renderer\n";
        return false;
    }
    r->win = win;
    if (win) {
        r->claimed = SDL_ClaimWindowForGPUDevice(r->dev, win);
        if (!r->claimed) std::cerr << "gpu2d: no swapchain (" << SDL_GetError() << "), drawing headless\n";
        else applyPresent(r);
    }
    SDL_GPUShaderCreateInfo si{};
    si.code = g2_sprite_vert_spv, si.code_size = sizeof g2_sprite_vert_spv;
    si.entrypoint = "main";
    si.format = SDL_GPU_SHADERFORMAT_SPIRV;
    si.stage = SDL_GPU_SHADERSTAGE_VERTEX;
    si.num_uniform_buffers = 1;
    r->vs = SDL_CreateGPUShader(r->dev, &si);
    si = {};
    si.code = g2_sprite_frag_spv, si.code_size = sizeof g2_sprite_frag_spv;
    si.entrypoint = "main";
    si.format = SDL_GPU_SHADERFORMAT_SPIRV;
    si.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    si.num_samplers = kSlots;
    r->fs = SDL_CreateGPUShader(r->dev, &si);
    si = {};
    si.code = g2_mesh_vert_spv, si.code_size = sizeof g2_mesh_vert_spv;
    si.entrypoint = "main";
    si.format = SDL_GPU_SHADERFORMAT_SPIRV;
    si.stage = SDL_GPU_SHADERSTAGE_VERTEX;
    si.num_uniform_buffers = 1;
    r->mvs = SDL_CreateGPUShader(r->dev, &si);
    si = {};
    si.code = g2_cutout_frag_spv, si.code_size = sizeof g2_cutout_frag_spv;
    si.entrypoint = "main";
    si.format = SDL_GPU_SHADERFORMAT_SPIRV;
    si.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    si.num_samplers = 1;
    r->cfs = SDL_CreateGPUShader(r->dev, &si);
    for (SDL_GPUTextureFormat f : {SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTUREFORMAT_D24_UNORM, SDL_GPU_TEXTUREFORMAT_D16_UNORM})
        if (SDL_GPUTextureSupportsFormat(r->dev, f, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)) {
            r->depthFmt = f;
            break;
        }
    if (!r->vs || !r->fs || !r->mvs) {
        std::cerr << "gpu2d: shaders: " << SDL_GetError() << "\n";
        return false;
    }
    for (int i = 0; i < 4; ++i) {
        SDL_GPUSamplerCreateInfo sc{};
        sc.min_filter = sc.mag_filter = (i & 1) ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
        sc.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        sc.address_mode_u = sc.address_mode_v = sc.address_mode_w =
                (i & 2) ? SDL_GPU_SAMPLERADDRESSMODE_REPEAT : SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        r->samplers[i] = SDL_CreateGPUSampler(r->dev, &sc);
    }
    r->back.r = r;
    r->back.access = SDL_TEXTUREACCESS_TARGET;
    ensureBack(r);
    r->gpu = true;
    r->name = std::string("gpu2d/") + SDL_GetGPUDeviceDriver(r->dev);
    r->white = g2_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 1, 1);
    const std::uint32_t px = 0xffffffffu;
    g2_UpdateTexture(r->white, nullptr, &px, 4);
    return r->back.gpu != nullptr;
}

void gpuClose(G2Renderer* r) {
    if (!r->dev) return;
    SDL_WaitForGPUIdle(r->dev);
    if (r->lastFence) SDL_ReleaseGPUFence(r->dev, r->lastFence);
    for (G2Texture* t : r->dead) {
        if (t->gpu) SDL_ReleaseGPUTexture(r->dev, t->gpu);
        delete t;
    }
    r->dead.clear();
    for (G2Mesh* m : r->deadMeshes) {
        if (m->buf) SDL_ReleaseGPUBuffer(r->dev, m->buf);
        delete m;
    }
    r->deadMeshes.clear();
    if (r->depth) SDL_ReleaseGPUTexture(r->dev, r->depth);
    if (r->mvs) SDL_ReleaseGPUShader(r->dev, r->mvs);
    if (r->cfs) SDL_ReleaseGPUShader(r->dev, r->cfs);
    for (G2Program* p : r->programs) {
        for (auto* g : p->p)
            if (g) SDL_ReleaseGPUGraphicsPipeline(r->dev, g);
        for (auto& f : p->flat)
            for (auto* g : f.p)
                if (g) SDL_ReleaseGPUGraphicsPipeline(r->dev, g);
        if (p->vs) SDL_ReleaseGPUShader(r->dev, p->vs);
        delete p;
    }
    r->programs.clear();
    if (r->white) SDL_ReleaseGPUTexture(r->dev, r->white->gpu), delete r->white;
    if (r->debugFont) SDL_ReleaseGPUTexture(r->dev, r->debugFont->gpu), delete r->debugFont;
    if (r->back.gpu) SDL_ReleaseGPUTexture(r->dev, r->back.gpu);
    for (auto& p : r->pipes)
        for (auto* g : p.p)
            if (g) SDL_ReleaseGPUGraphicsPipeline(r->dev, g);
    for (auto* s : r->samplers)
        if (s) SDL_ReleaseGPUSampler(r->dev, s);
    if (r->vs) SDL_ReleaseGPUShader(r->dev, r->vs);
    if (r->fs) SDL_ReleaseGPUShader(r->dev, r->fs);
    if (r->vbuf) SDL_ReleaseGPUBuffer(r->dev, r->vbuf);
    if (r->tbuf) SDL_ReleaseGPUTransferBuffer(r->dev, r->tbuf);
    if (r->claimed) SDL_ReleaseWindowFromGPUDevice(r->dev, r->win);
    SDL_DestroyGPUDevice(r->dev);
    r->dev = nullptr;
}

// Appends a draw of `n` new vertices (already in r->verts) and merges it with the one before when it can:
// same target, blend and clip, and the texture is in the batch's slots or there is a free one.
void recordDraw(G2Renderer* r, G2Texture* t, G2Texture* tex, int b, int sampler, std::uint32_t first, std::uint32_t n) {
    G2Rec* rc = r->rec;
    if (rc->bad) return;
    if (t != &r->back || t->clipOn) {
        rc->bad = true;
        return;
    }
    int slot = -1;
    if (!rc->segs.empty()) {
        G2Rec::Seg& p = rc->segs.back();
        if (p.blend == b) {
            for (int i = 0; i < p.slots; ++i)
                if (p.tex[i] == tex && p.smp[i] == sampler) slot = i;
            if (slot < 0 && p.slots < kSlots) slot = p.slots++, p.tex[slot] = tex, p.smp[slot] = std::uint8_t(sampler);
        }
    }
    if (slot < 0) {
        G2Rec::Seg sg;
        sg.tex[0] = tex, sg.smp[0] = std::uint8_t(sampler), sg.slots = 1, sg.blend = std::uint8_t(b);
        sg.first = std::uint32_t(rc->v.size());
        rc->segs.push_back(sg);
        slot = 0;
    }
    for (std::uint32_t i = first; i < first + n; ++i) {
        V v = r->verts[i];
        v.slot = float(slot);
        rc->v.push_back(v);
    }
    rc->segs.back().count += n;
}

void addDraw(G2Renderer* r, G2Texture* tex, SDL_BlendMode blend, int sampler, std::uint32_t first, std::uint32_t n) {
    if (n == 0) return;
    G2Texture* t = cur(r);
    const int b = blendIndex(blend);
    if (!tex) sampler = 0;
    if (r->rec) recordDraw(r, t, tex, b, sampler, first, n);
    auto setSlot = [&](int slot) {
        for (std::uint32_t i = first; i < first + n; ++i) r->verts[i].slot = float(slot);
    };
    if (!r->cmds.empty()) {
        Cmd& p = r->cmds.back();
        if (p.kind == Kind::Draw && p.target == t && p.blend == b && p.clipOn == t->clipOn &&
            (!t->clipOn || (p.clip.x == t->clip.x && p.clip.y == t->clip.y && p.clip.w == t->clip.w && p.clip.h == t->clip.h)) &&
            p.first + p.count == first) {
            int slot = -1;
            for (int i = 0; i < p.slots; ++i)
                if (p.tex[i] == tex && p.smp[i] == sampler) slot = i;
            if (slot < 0 && p.slots < kSlots) slot = p.slots++, p.tex[slot] = tex, p.smp[slot] = std::uint8_t(sampler);
            if (slot >= 0) {
                setSlot(slot);
                p.count += n;
                return;
            }
        }
    }
    Cmd c;
    c.kind = Kind::Draw;
    c.target = t;
    c.tex[0] = tex;
    c.smp[0] = std::uint8_t(sampler);
    c.slots = 1;
    c.blend = std::uint8_t(b);
    c.clipOn = t->clipOn;
    c.clip = t->clip;
    c.first = first;
    c.count = n;
    setSlot(0);
    r->cmds.push_back(c);
}

int samplerOf(const G2Texture* t, bool wrap) { return (t && t->scale != SDL_SCALEMODE_NEAREST ? 1 : 0) | (wrap ? 2 : 0); }

void pushQuad(G2Renderer* r, const SDL_FPoint p[4], const SDL_FPoint uv[4], SDL_FColor col) {
    static const int order[6] = {0, 1, 2, 0, 2, 3};
    for (int i : order) r->verts.push_back(V{{p[i].x * r->sx, p[i].y * r->sy}, col, uv[i], 0, r->target ? 0.0f : r->dz});
}

void fillQuad(G2Renderer* r, float x, float y, float w, float h) {
    if (w <= 0 || h <= 0) return;
    ensureBack(r);
    const std::uint32_t first = std::uint32_t(r->verts.size());
    const SDL_FPoint p[4] = {{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}};
    const SDL_FPoint uv[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    pushQuad(r, p, uv, {r->dr, r->dg, r->db, r->da});
    addDraw(r, nullptr, r->dblend, 0, first, 6);
}

void texQuad(G2Renderer* r, G2Texture* t, const SDL_FRect* src, const SDL_FPoint p[4], bool flipH, bool flipV) {
    ensureBack(r);
    SDL_FRect s = src ? *src : SDL_FRect{0, 0, float(t->w), float(t->h)};
    float u0 = s.x / float(t->w), v0 = s.y / float(t->h), u1 = (s.x + s.w) / float(t->w), v1 = (s.y + s.h) / float(t->h);
    if (flipH) std::swap(u0, u1);
    if (flipV) std::swap(v0, v1);
    const SDL_FPoint uv[4] = {{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}};
    const std::uint32_t first = std::uint32_t(r->verts.size());
    pushQuad(r, p, uv, {t->cr, t->cg, t->cb, t->ca});
    addDraw(r, t, t->blend, samplerOf(t, false), first, 6);
}

SDL_GPUTextureFormat gpuFormat(SDL_PixelFormat f) {
    switch (f) {
        case SDL_PIXELFORMAT_RGBA32: return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;   // = ABGR8888 on little endian
        default: return SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;                     // ARGB8888, XRGB8888
    }
}

}  // namespace

// ==========================================================================================
// renderer

G2Renderer* g2_CreateRenderer(SDL_Window* window, const char* name) {
    auto* r = new G2Renderer();
    const char* mode = SDL_getenv("LR_2D_RENDER");
    const char* drv = SDL_getenv("SDL_RENDER_DRIVER");
    const bool sdl = (mode && std::strcmp(mode, "sdl") == 0) || (drv && std::strcmp(drv, "software") == 0) || name;
    if (!sdl && gpuOpen(r, window)) return r;
    gpuClose(r);
    r->gpu = false;
    r->sdl = SDL_CreateRenderer(window, name);
    if (!r->sdl) {
        delete r;
        return nullptr;
    }
    r->name = SDL_GetRendererName(r->sdl);
    return r;
}

G2Renderer* g2_CreateSoftwareRenderer(SDL_Surface* surface) {
    auto* r = new G2Renderer();
    r->sdl = SDL_CreateSoftwareRenderer(surface);
    if (!r->sdl) {
        delete r;
        return nullptr;
    }
    r->name = "software";
    return r;
}

void g2_DestroyRenderer(G2Renderer* r) {
    if (!r) return;
    if (r->gpu) gpuClose(r);
    if (r->sdl) SDL_DestroyRenderer(r->sdl);
    delete r;
}

const char* g2_GetRendererName(G2Renderer* r) { return r ? r->name.c_str() : nullptr; }
bool g2_IsGpu(G2Renderer* r) { return r && r->gpu; }
G2Stats g2_LastFrameStats(G2Renderer* r) { return r ? r->last : G2Stats{}; }

bool g2_SetRenderVSync(G2Renderer* r, int vsync) {
    if (!r->gpu) return SDL_SetRenderVSync(r->sdl, vsync);
    r->vsync = vsync;
    return !r->claimed || applyPresent(r);
}

bool g2_GetRenderOutputSize(G2Renderer* r, int* w, int* h) {
    if (!r->gpu) return SDL_GetRenderOutputSize(r->sdl, w, h);
    ensureBack(r);
    if (r->win) return SDL_GetWindowSizeInPixels(r->win, w, h);
    if (w) *w = r->back.w;
    if (h) *h = r->back.h;
    return true;
}

bool g2_SetRenderScale(G2Renderer* r, float sx, float sy) {
    if (!r->gpu) return SDL_SetRenderScale(r->sdl, sx, sy);
    r->sx = sx, r->sy = sy;
    return true;
}
bool g2_GetRenderScale(G2Renderer* r, float* sx, float* sy) {
    if (!r->gpu) return SDL_GetRenderScale(r->sdl, sx, sy);
    if (sx) *sx = r->sx;
    if (sy) *sy = r->sy;
    return true;
}

// ==========================================================================================
// textures

G2Texture* g2_CreateTexture(G2Renderer* r, SDL_PixelFormat format, SDL_TextureAccess access, int w, int h) {
    if (!r || w <= 0 || h <= 0) return nullptr;
    auto* t = new G2Texture();
    t->r = r, t->fmt = format, t->access = access, t->w = w, t->h = h;
    t->blend = formatHasAlpha(format) ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE;
    if (!r->gpu) {
        t->sdl = SDL_CreateTexture(r->sdl, format, access, w, h);
        if (!t->sdl) {
            delete t;
            return nullptr;
        }
        return t;
    }
    t->gfmt = gpuFormat(format);
    t->gpu = makeGpuTexture(r, t->gfmt, w, h);
    if (!t->gpu) {
        delete t;
        return nullptr;
    }
    return t;
}

G2Texture* g2_CreateTextureFromSurface(G2Renderer* r, SDL_Surface* s) {
    if (!r || !s) return nullptr;
    if (!r->gpu) {
        auto* t = new G2Texture();
        t->r = r;
        t->sdl = SDL_CreateTextureFromSurface(r->sdl, s);
        if (!t->sdl) {
            delete t;
            return nullptr;
        }
        t->w = s->w, t->h = s->h;
        SDL_GetTextureBlendMode(t->sdl, &t->blend);
        return t;
    }
    // as SDL: alpha (or a colour key) blends, the surface's own blend mode and mods carry over
    SDL_Surface* c = s->format == SDL_PIXELFORMAT_ARGB8888 ? s : SDL_ConvertSurface(s, SDL_PIXELFORMAT_ARGB8888);
    if (!c) return nullptr;
    G2Texture* t = g2_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, s->w, s->h);
    if (t) {
        g2_UpdateTexture(t, nullptr, c->pixels, c->pitch);
        const bool alpha = formatHasAlpha(s->format) || SDL_SurfaceHasColorKey(s);
        SDL_BlendMode bm = SDL_BLENDMODE_NONE;
        SDL_GetSurfaceBlendMode(s, &bm);
        t->blend = alpha ? (bm == SDL_BLENDMODE_NONE ? SDL_BLENDMODE_BLEND : bm) : bm;
        Uint8 cr = 255, cg = 255, cb = 255, ca = 255;
        SDL_GetSurfaceColorMod(s, &cr, &cg, &cb);
        SDL_GetSurfaceAlphaMod(s, &ca);
        t->cr = cr / 255.0f, t->cg = cg / 255.0f, t->cb = cb / 255.0f, t->ca = ca / 255.0f;
    }
    if (c != s) SDL_DestroySurface(c);
    return t;
}

void g2_DestroyTexture(G2Texture* t) {
    if (!t) return;
    G2Renderer* r = t->r;
    if (t->sdl) {
        if (r && r->target == t) r->target = nullptr;
        SDL_DestroyTexture(t->sdl);
        delete t;
        return;
    }
    if (r && r->target == t) r->target = nullptr;
    if (r && r->recTex.erase(t)) ++r->texGen;   // the recordings that drew with it are drawn anew
    if (r && r->dev) {
        r->dead.push_back(t);   // commands of this frame may still use it
        return;
    }
    delete t;
}

bool g2_UpdateTexture(G2Texture* t, const SDL_Rect* rect, const void* pixels, int pitch) {
    if (!t || !pixels) return false;
    if (t->sdl) return SDL_UpdateTexture(t->sdl, rect, pixels, pitch);
    G2Renderer* r = t->r;
    SDL_Rect rc = rect ? *rect : SDL_Rect{0, 0, t->w, t->h};
    const int x0 = std::max(0, rc.x), y0 = std::max(0, rc.y);
    const int x1 = std::min(t->w, rc.x + rc.w), y1 = std::min(t->h, rc.y + rc.h);
    if (x1 <= x0 || y1 <= y0) return true;
    const auto* src = static_cast<const std::uint8_t*>(pixels) + std::ptrdiff_t(y0 - rc.y) * pitch + std::ptrdiff_t(x0 - rc.x) * 4;
    rc = {x0, y0, x1 - x0, y1 - y0};
    ensureBack(r);
    const std::size_t off = r->staging.size();
    const std::size_t row = std::size_t(rc.w) * 4;
    r->staging.resize(off + align16(row * std::size_t(rc.h)));
    for (int y = 0; y < rc.h; ++y) std::memcpy(r->staging.data() + off + std::size_t(y) * row, src + std::ptrdiff_t(y) * pitch, row);
    Cmd c;
    c.kind = Kind::Upload;
    c.target = t;
    c.off = off;
    c.rect = rc;
    r->cmds.push_back(c);
    return true;
}

bool g2_GetTextureSize(G2Texture* t, float* w, float* h) {
    if (!t) return false;
    if (w) *w = float(t->w);
    if (h) *h = float(t->h);
    return true;
}
bool g2_SetTextureBlendMode(G2Texture* t, SDL_BlendMode mode) {
    if (!t) return false;
    t->blend = mode;
    return t->sdl ? SDL_SetTextureBlendMode(t->sdl, mode) : true;
}
bool g2_GetTextureBlendMode(G2Texture* t, SDL_BlendMode* mode) {
    if (!t) return false;
    if (mode) *mode = t->blend;
    return true;
}
bool g2_SetTextureScaleMode(G2Texture* t, SDL_ScaleMode mode) {
    if (!t) return false;
    t->scale = mode;
    return t->sdl ? SDL_SetTextureScaleMode(t->sdl, mode) : true;
}
bool g2_GetTextureScaleMode(G2Texture* t, SDL_ScaleMode* mode) {
    if (!t) return false;
    if (mode) *mode = t->scale;
    return true;
}
bool g2_SetTextureColorMod(G2Texture* t, Uint8 r, Uint8 g, Uint8 b) {
    return g2_SetTextureColorModFloat(t, r / 255.0f, g / 255.0f, b / 255.0f);
}
bool g2_SetTextureColorModFloat(G2Texture* t, float r, float g, float b) {
    if (!t) return false;
    t->cr = r, t->cg = g, t->cb = b;
    return t->sdl ? SDL_SetTextureColorModFloat(t->sdl, r, g, b) : true;
}
bool g2_GetTextureColorModFloat(G2Texture* t, float* r, float* g, float* b) {
    if (!t) return false;
    if (r) *r = t->cr;
    if (g) *g = t->cg;
    if (b) *b = t->cb;
    return true;
}
bool g2_SetTextureAlphaMod(G2Texture* t, Uint8 a) { return g2_SetTextureAlphaModFloat(t, a / 255.0f); }
bool g2_SetTextureAlphaModFloat(G2Texture* t, float a) {
    if (!t) return false;
    t->ca = a;
    return t->sdl ? SDL_SetTextureAlphaModFloat(t->sdl, a) : true;
}
bool g2_GetTextureAlphaModFloat(G2Texture* t, float* a) {
    if (!t) return false;
    if (a) *a = t->ca;
    return true;
}

// ==========================================================================================
// state

bool g2_SetRenderTarget(G2Renderer* r, G2Texture* t) {
    if (!r->gpu) {
        if (!SDL_SetRenderTarget(r->sdl, t ? t->sdl : nullptr)) return false;
        r->target = t;
        return true;
    }
    if (t && t->access != SDL_TEXTUREACCESS_TARGET) return SDL_SetError("gpu2d: not a target texture");
    r->target = t;
    return true;
}
G2Texture* g2_GetRenderTarget(G2Renderer* r) { return r->target; }
bool g2_SetRenderDrawColor(G2Renderer* r, Uint8 cr, Uint8 cg, Uint8 cb, Uint8 ca) {
    return g2_SetRenderDrawColorFloat(r, cr / 255.0f, cg / 255.0f, cb / 255.0f, ca / 255.0f);
}
bool g2_SetRenderDrawColorFloat(G2Renderer* r, float cr, float cg, float cb, float ca) {
    r->dr = cr, r->dg = cg, r->db = cb, r->da = ca;
    return r->gpu ? true : SDL_SetRenderDrawColorFloat(r->sdl, cr, cg, cb, ca);
}
bool g2_GetRenderDrawColor(G2Renderer* r, Uint8* cr, Uint8* cg, Uint8* cb, Uint8* ca) {
    auto q = [](float v) { return Uint8(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
    if (cr) *cr = q(r->dr);
    if (cg) *cg = q(r->dg);
    if (cb) *cb = q(r->db);
    if (ca) *ca = q(r->da);
    return true;
}
bool g2_GetRenderDrawColorFloat(G2Renderer* r, float* cr, float* cg, float* cb, float* ca) {
    if (cr) *cr = r->dr;
    if (cg) *cg = r->dg;
    if (cb) *cb = r->db;
    if (ca) *ca = r->da;
    return true;
}
bool g2_SetRenderDrawBlendMode(G2Renderer* r, SDL_BlendMode mode) {
    r->dblend = mode;
    return r->gpu ? true : SDL_SetRenderDrawBlendMode(r->sdl, mode);
}
bool g2_GetRenderDrawBlendMode(G2Renderer* r, SDL_BlendMode* mode) {
    if (mode) *mode = r->dblend;
    return true;
}
bool g2_SetRenderClipRect(G2Renderer* r, const SDL_Rect* rect) {
    if (!r->gpu) return SDL_SetRenderClipRect(r->sdl, rect);
    G2Texture* t = cur(r);
    t->clipOn = rect != nullptr;
    if (rect) t->clip = *rect;
    return true;
}
bool g2_GetRenderClipRect(G2Renderer* r, SDL_Rect* rect) {
    if (!r->gpu) return SDL_GetRenderClipRect(r->sdl, rect);
    G2Texture* t = cur(r);
    if (rect) *rect = t->clipOn ? t->clip : SDL_Rect{0, 0, 0, 0};
    return true;
}
bool g2_RenderClipEnabled(G2Renderer* r) { return r->gpu ? cur(r)->clipOn : SDL_RenderClipEnabled(r->sdl); }

// ==========================================================================================
// drawing

bool g2_RenderClear(G2Renderer* r) {
    if (!r->gpu) return SDL_RenderClear(r->sdl);
    ensureBack(r);
    Cmd c;
    c.kind = Kind::Clear;
    c.target = cur(r);
    c.color = {r->dr, r->dg, r->db, r->da};
    r->cmds.push_back(c);
    return true;
}

bool g2_RenderGeometry(G2Renderer* r, G2Texture* t, const SDL_Vertex* v, int nv, const int* idx, int ni) {
    if (!r->gpu) return SDL_RenderGeometry(r->sdl, t ? t->sdl : nullptr, v, nv, idx, ni);
    if (!v || nv <= 0) return true;
    ensureBack(r);
    const std::uint32_t first = std::uint32_t(r->verts.size());
    const float z = r->target ? 0.0f : r->dz;
    bool wrap = false;
    auto put = [&](const SDL_Vertex& s) {
        if (t && (s.tex_coord.x < 0 || s.tex_coord.x > 1 || s.tex_coord.y < 0 || s.tex_coord.y > 1)) wrap = true;
        r->verts.push_back(V{{s.position.x * r->sx, s.position.y * r->sy}, s.color, s.tex_coord, 0, z});
    };
    if (idx) {
        const int n = ni - ni % 3;
        r->verts.reserve(r->verts.size() + std::size_t(n));
        for (int i = 0; i < n; ++i) {
            const int k = idx[i];
            if (k < 0 || k >= nv) {
                r->verts.resize(first);
                return SDL_SetError("gpu2d: index out of range");
            }
            put(v[k]);
        }
    } else {
        const int n = nv - nv % 3;
        r->verts.reserve(r->verts.size() + std::size_t(n));
        for (int i = 0; i < n; ++i) put(v[i]);
    }
    const std::uint32_t n = std::uint32_t(r->verts.size()) - first;
    addDraw(r, t, t ? t->blend : r->dblend, t ? samplerOf(t, wrap) : 0, first, n);
    return true;
}

bool g2_RenderTexture(G2Renderer* r, G2Texture* t, const SDL_FRect* src, const SDL_FRect* dst) {
    if (!t) return false;
    if (!r->gpu) return SDL_RenderTexture(r->sdl, t->sdl, src, dst);
    ensureBack(r);
    G2Texture* tg = cur(r);
    const SDL_FRect d = dst ? *dst : SDL_FRect{0, 0, float(tg->w) / r->sx, float(tg->h) / r->sy};
    const SDL_FPoint p[4] = {{d.x, d.y}, {d.x + d.w, d.y}, {d.x + d.w, d.y + d.h}, {d.x, d.y + d.h}};
    texQuad(r, t, src, p, false, false);
    return true;
}

bool g2_RenderTextureRotated(G2Renderer* r, G2Texture* t, const SDL_FRect* src, const SDL_FRect* dst, double angle,
                             const SDL_FPoint* center, SDL_FlipMode flip) {
    if (!t) return false;
    if (!r->gpu) return SDL_RenderTextureRotated(r->sdl, t->sdl, src, dst, angle, center, flip);
    ensureBack(r);
    G2Texture* tg = cur(r);
    const SDL_FRect d = dst ? *dst : SDL_FRect{0, 0, float(tg->w) / r->sx, float(tg->h) / r->sy};
    const SDL_FPoint c = center ? *center : SDL_FPoint{d.w / 2, d.h / 2};
    SDL_FPoint p[4] = {{d.x, d.y}, {d.x + d.w, d.y}, {d.x + d.w, d.y + d.h}, {d.x, d.y + d.h}};
    if (angle != 0.0) {
        const double a = angle * SDL_PI_D / 180.0;
        const float cs = float(std::cos(a)), sn = float(std::sin(a));
        const float cx = d.x + c.x, cy = d.y + c.y;
        for (auto& q : p) {
            const float x = q.x - cx, y = q.y - cy;
            q = {cx + x * cs - y * sn, cy + x * sn + y * cs};
        }
    }
    texQuad(r, t, src, p, (flip & SDL_FLIP_HORIZONTAL) != 0, (flip & SDL_FLIP_VERTICAL) != 0);
    return true;
}

bool g2_RenderTextureTiled(G2Renderer* r, G2Texture* t, const SDL_FRect* src, float scale, const SDL_FRect* dst) {
    if (!t) return false;
    if (!r->gpu) return SDL_RenderTextureTiled(r->sdl, t->sdl, src, scale, dst);
    if (scale <= 0) return true;
    ensureBack(r);
    G2Texture* tg = cur(r);
    const SDL_FRect d = dst ? *dst : SDL_FRect{0, 0, float(tg->w) / r->sx, float(tg->h) / r->sy};
    const SDL_FPoint p[4] = {{d.x, d.y}, {d.x + d.w, d.y}, {d.x + d.w, d.y + d.h}, {d.x, d.y + d.h}};
    const bool whole = !src || (src->x == 0 && src->y == 0 && src->w == float(t->w) && src->h == float(t->h));
    if (whole) {
        // the whole texture repeats: one quad with the sampler wrapping
        const float tw = float(t->w) * scale, th = float(t->h) * scale;
        const SDL_FPoint uv[4] = {{0, 0}, {d.w / tw, 0}, {d.w / tw, d.h / th}, {0, d.h / th}};
        const std::uint32_t first = std::uint32_t(r->verts.size());
        pushQuad(r, p, uv, {t->cr, t->cg, t->cb, t->ca});
        addDraw(r, t, t->blend, samplerOf(t, true), first, 6);
        return true;
    }
    const float tw = src->w * scale, th = src->h * scale;
    if (tw <= 0 || th <= 0) return true;
    for (float y = 0; y < d.h; y += th)
        for (float x = 0; x < d.w; x += tw) {
            const float w = std::min(tw, d.w - x), h = std::min(th, d.h - y);
            const SDL_FRect s{src->x, src->y, w / scale, h / scale};
            const SDL_FPoint q[4] = {{d.x + x, d.y + y}, {d.x + x + w, d.y + y}, {d.x + x + w, d.y + y + h}, {d.x + x, d.y + y + h}};
            texQuad(r, t, &s, q, false, false);
        }
    return true;
}

bool g2_RenderFillRect(G2Renderer* r, const SDL_FRect* rect) {
    if (!r->gpu) return SDL_RenderFillRect(r->sdl, rect);
    G2Texture* tg = cur(r);
    const SDL_FRect d = rect ? *rect : SDL_FRect{0, 0, float(tg->w) / r->sx, float(tg->h) / r->sy};
    fillQuad(r, d.x, d.y, d.w, d.h);
    return true;
}
bool g2_RenderFillRects(G2Renderer* r, const SDL_FRect* rects, int n) {
    if (!r->gpu) return SDL_RenderFillRects(r->sdl, rects, n);
    for (int i = 0; i < n; ++i) fillQuad(r, rects[i].x, rects[i].y, rects[i].w, rects[i].h);
    return true;
}
bool g2_RenderRect(G2Renderer* r, const SDL_FRect* rect) {
    if (!r->gpu) return SDL_RenderRect(r->sdl, rect);
    G2Texture* tg = cur(r);
    const SDL_FRect d = rect ? *rect : SDL_FRect{0, 0, float(tg->w) / r->sx, float(tg->h) / r->sy};
    if (d.w <= 0 || d.h <= 0) return true;
    // SDL's outline: one pixel inside the rect on each side
    fillQuad(r, d.x, d.y, d.w, 1);
    if (d.h > 1) fillQuad(r, d.x, d.y + d.h - 1, d.w, 1);
    if (d.h > 2) {
        fillQuad(r, d.x, d.y + 1, 1, d.h - 2);
        if (d.w > 1) fillQuad(r, d.x + d.w - 1, d.y + 1, 1, d.h - 2);
    }
    return true;
}
bool g2_RenderRects(G2Renderer* r, const SDL_FRect* rects, int n) {
    for (int i = 0; i < n; ++i) g2_RenderRect(r, &rects[i]);
    return true;
}
bool g2_RenderLine(G2Renderer* r, float x1, float y1, float x2, float y2) {
    if (!r->gpu) return SDL_RenderLine(r->sdl, x1, y1, x2, y2);
    ensureBack(r);
    // a one-pixel band through the pixel centres, half a pixel past each end
    const float ax = x1 + 0.5f, ay = y1 + 0.5f, bx = x2 + 0.5f, by = y2 + 0.5f;
    float dx = bx - ax, dy = by - ay;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1e-4f) {
        fillQuad(r, x1, y1, 1, 1);
        return true;
    }
    dx /= len, dy /= len;
    const float nx = -dy * 0.5f, ny = dx * 0.5f, ex = dx * 0.5f, ey = dy * 0.5f;
    const SDL_FPoint p[4] = {{ax - ex + nx, ay - ey + ny}, {bx + ex + nx, by + ey + ny}, {bx + ex - nx, by + ey - ny}, {ax - ex - nx, ay - ey - ny}};
    const SDL_FPoint uv[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    const std::uint32_t first = std::uint32_t(r->verts.size());
    pushQuad(r, p, uv, {r->dr, r->dg, r->db, r->da});
    addDraw(r, nullptr, r->dblend, 0, first, 6);
    return true;
}
bool g2_RenderLines(G2Renderer* r, const SDL_FPoint* pts, int n) {
    if (!r->gpu) return SDL_RenderLines(r->sdl, pts, n);
    for (int i = 0; i + 1 < n; ++i) g2_RenderLine(r, pts[i].x, pts[i].y, pts[i + 1].x, pts[i + 1].y);
    return true;
}
bool g2_RenderPoint(G2Renderer* r, float x, float y) {
    if (!r->gpu) return SDL_RenderPoint(r->sdl, x, y);
    fillQuad(r, std::floor(x), std::floor(y), 1, 1);
    return true;
}

// SDL's 8x8 debug font, drawn once by SDL's own software renderer into a strip of glyphs 32..126.
bool g2_RenderDebugText(G2Renderer* r, float x, float y, const char* s) {
    if (!r->gpu) return SDL_RenderDebugText(r->sdl, x, y, s);
    if (!s) return true;
    if (!r->debugFont) {
        const int n = 95;
        SDL_Surface* sf = SDL_CreateSurface(n * 8, 8, SDL_PIXELFORMAT_ARGB8888);
        if (!sf) return false;
        SDL_Renderer* sw = SDL_CreateSoftwareRenderer(sf);
        if (!sw) {
            SDL_DestroySurface(sf);
            return false;
        }
        SDL_SetRenderDrawColor(sw, 0, 0, 0, 0);
        SDL_RenderClear(sw);
        SDL_SetRenderDrawColor(sw, 255, 255, 255, 255);
        for (int i = 0; i < n; ++i) {
            const char c[2] = {char(32 + i), 0};
            SDL_RenderDebugText(sw, float(i * 8), 0, c);
        }
        SDL_RenderPresent(sw);
        SDL_DestroyRenderer(sw);
        r->debugFont = g2_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, n * 8, 8);
        if (r->debugFont) {
            g2_UpdateTexture(r->debugFont, nullptr, sf->pixels, sf->pitch);
            r->debugFont->blend = SDL_BLENDMODE_BLEND;
            r->debugFont->scale = SDL_SCALEMODE_NEAREST;
        }
        SDL_DestroySurface(sf);
        if (!r->debugFont) return false;
    }
    G2Texture* f = r->debugFont;
    f->cr = r->dr, f->cg = r->dg, f->cb = r->db, f->ca = r->da;
    float cx = x;
    Uint32 ch;
    while ((ch = SDL_StepUTF8(&s, nullptr)) != 0) {
        if (ch > 32 && ch < 127) {
            const SDL_FRect src{float((ch - 32) * 8), 0, 8, 8};
            const SDL_FPoint p[4] = {{cx, y}, {cx + 8, y}, {cx + 8, y + 8}, {cx, y + 8}};
            texQuad(r, f, &src, p, false, false);
        }
        cx += 8;
    }
    return true;
}

SDL_Surface* g2_RenderReadPixels(G2Renderer* r, const SDL_Rect* rect) {
    if (!r->gpu) return SDL_RenderReadPixels(r->sdl, rect);
    ensureBack(r);
    ReadBack rb;
    rb.t = cur(r);
    SDL_Rect rc = rect ? *rect : SDL_Rect{0, 0, rb.t->w, rb.t->h};
    const int x0 = std::max(0, rc.x), y0 = std::max(0, rc.y);
    const int x1 = std::min(rb.t->w, rc.x + rc.w), y1 = std::min(rb.t->h, rc.y + rc.h);
    rb.rect = {x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0)};
    flush(r, false, &rb);
    return rb.out;
}

bool g2_RenderPresent(G2Renderer* r) {
    if (!r->gpu) return SDL_RenderPresent(r->sdl);
    ensureBack(r);
    flush(r, true, nullptr);
    if (r->paceNs) {   // vsync over MAILBOX: no faster than the display shows
        const Uint64 now = SDL_GetTicksNS();
        if (r->nextNs > now) SDL_DelayPrecise(r->nextNs - now);
        r->nextNs = std::max(r->nextNs + r->paceNs, SDL_GetTicksNS());
    }
    r->last = r->stats;
    r->stats = {};
    return true;
}

// ==========================================================================================
// LR-194 step 2: depth and static meshes (GPU back end only)

bool g2_HasDepth(G2Renderer* r) { return r && r->gpu && r->depth; }

void g2_SetDrawDepth(G2Renderer* r, float z) {
    if (r) r->dz = std::clamp(z, 0.0f, 1.0f);
}

G2Mesh* g2_CreateMesh(G2Renderer* r, const G2MeshVertex* v, int n) {
    if (!r || !r->gpu || !v || n <= 0) return nullptr;
    auto* m = new G2Mesh();
    m->r = r;
    m->n = std::uint32_t(n - n % 3);
    const std::size_t bytes = std::size_t(m->n) * sizeof(G2MeshVertex);
    SDL_GPUBufferCreateInfo bi{SDL_GPU_BUFFERUSAGE_VERTEX, std::uint32_t(bytes), 0};
    m->buf = SDL_CreateGPUBuffer(r->dev, &bi);
    if (!m->buf) {
        delete m;
        return nullptr;
    }
    const std::size_t off = r->staging.size();
    r->staging.resize(off + align16(bytes));
    std::memcpy(r->staging.data() + off, v, bytes);
    r->meshUps.push_back({m, off, bytes});
    return m;
}

void g2_DestroyMesh(G2Mesh* m) {
    if (!m) return;
    G2Renderer* r = m->r;
    for (auto it = r->meshUps.begin(); it != r->meshUps.end();)
        it = it->m == m ? r->meshUps.erase(it) : std::next(it);
    r->deadMeshes.push_back(m);   // a draw of this frame may still use it
}

bool g2_DrawMesh(G2Renderer* r, G2Mesh* m, G2Texture* t, float ox, float oy, float od, float kz) {
    if (!r || !r->gpu || !m || !m->buf || m->n == 0 || r->target) return false;
    if (r->rec) r->rec->bad = true;
    ensureBack(r);
    Cmd c;
    c.kind = Kind::Mesh;
    c.target = &r->back;
    c.mesh = m;
    c.tex[0] = t;
    c.smp[0] = std::uint8_t(samplerOf(t, false));
    c.slots = 1;
    c.blend = std::uint8_t(blendIndex(t ? t->blend : SDL_BLENDMODE_NONE));
    c.clipOn = r->back.clipOn;
    c.clip = r->back.clip;
    c.shift[0] = ox, c.shift[1] = oy, c.shift[2] = od, c.shift[3] = kz;
    r->cmds.push_back(c);
    return true;
}

// ==========================================================================================
// LR-194 step 3: programs - a vertex shader of the client's over a buffer of its own, instanced or not,
// drawn on the frame with the depth buffer (the grass)

G2Mesh* g2_CreateBuffer(G2Renderer* r, const void* data, std::size_t bytes) {
    if (!r || !r->gpu || !data || bytes == 0) return nullptr;
    auto* m = new G2Mesh();
    m->r = r;
    m->n = 0;
    SDL_GPUBufferCreateInfo bi{SDL_GPU_BUFFERUSAGE_VERTEX, std::uint32_t(bytes), 0};
    m->buf = SDL_CreateGPUBuffer(r->dev, &bi);
    if (!m->buf) {
        delete m;
        return nullptr;
    }
    const std::size_t off = r->staging.size();
    r->staging.resize(off + align16(bytes));
    std::memcpy(r->staging.data() + off, data, bytes);
    r->meshUps.push_back({m, off, bytes});
    return m;
}

SDL_GPUGraphicsPipeline* programPipe(G2Renderer* r, G2Program* p, SDL_GPUTextureFormat fmt, bool depth, int b) {
    const G2ProgramDesc& d = p->desc;
    SDL_GPUGraphicsPipelineCreateInfo pi{};
    pi.vertex_shader = p->vs;
    pi.fragment_shader = d.cutout || d.depthOnly ? r->cfs : r->fs;
    SDL_GPUVertexBufferDescription vb{};
    vb.slot = 0;
    vb.pitch = std::uint32_t(d.stride);
    vb.input_rate = d.perInstance ? SDL_GPU_VERTEXINPUTRATE_INSTANCE : SDL_GPU_VERTEXINPUTRATE_VERTEX;
    SDL_GPUVertexAttribute at[8]{};
    for (int i = 0; i < d.numAttrs && i < 8; ++i) at[i] = {std::uint32_t(d.attrs[i].location), 0, d.attrs[i].format, std::uint32_t(d.attrs[i].offset)};
    pi.vertex_input_state.vertex_buffer_descriptions = &vb;
    pi.vertex_input_state.num_vertex_buffers = 1;
    pi.vertex_input_state.vertex_attributes = at;
    pi.vertex_input_state.num_vertex_attributes = std::uint32_t(std::min(d.numAttrs, 8));
    pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    pi.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    pi.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    pi.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    SDL_GPUColorTargetDescription ct{};
    ct.format = fmt;
    ct.blend_state = blendState(b);
    if (d.depthOnly) ct.blend_state.enable_color_write_mask = true, ct.blend_state.color_write_mask = 0;
    pi.target_info.color_target_descriptions = &ct;
    pi.target_info.num_color_targets = 1;
    if (depth) {
        pi.target_info.has_depth_stencil_target = true;
        pi.target_info.depth_stencil_format = r->depthFmt;
        pi.depth_stencil_state.enable_depth_test = true;
        pi.depth_stencil_state.enable_depth_write = d.cutout || d.depthOnly;
        pi.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
    }
    SDL_GPUGraphicsPipeline* g = SDL_CreateGPUGraphicsPipeline(r->dev, &pi);
    if (!g) std::cerr << "gpu2d: program pipeline: " << SDL_GetError() << "\n";
    return g;
}

// the program's pipeline for a pass: on the frame with its depth, or on a texture target without one
SDL_GPUGraphicsPipeline* programFor(G2Renderer* r, G2Program* p, SDL_GPUTextureFormat fmt, bool depth, int b) {
    if (depth) return p->p[b];
    if (p->desc.depthOnly) return nullptr;
    for (auto& f : p->flat)
        if (f.fmt == fmt) {
            if (!f.tried[b]) f.tried[b] = true, f.p[b] = programPipe(r, p, fmt, false, b);
            return f.p[b];
        }
    G2Program::Flat f{fmt, {}, {}};
    f.tried[b] = true, f.p[b] = programPipe(r, p, fmt, false, b);
    p->flat.push_back(f);
    return f.p[b];
}

G2Program* g2_CreateProgram(G2Renderer* r, const G2ProgramDesc& d) {
    if (!r || !r->gpu || !d.vertexSpv || !r->depthFmt) return nullptr;
    auto* p = new G2Program();
    p->r = r;
    p->desc = d;
    SDL_GPUShaderCreateInfo si{};
    si.code = d.vertexSpv, si.code_size = d.vertexSize;
    si.entrypoint = "main";
    si.format = SDL_GPU_SHADERFORMAT_SPIRV;
    si.stage = SDL_GPU_SHADERSTAGE_VERTEX;
    si.num_uniform_buffers = 1;
    p->vs = SDL_CreateGPUShader(r->dev, &si);
    if (!p->vs) {
        std::cerr << "gpu2d: program shader: " << SDL_GetError() << "\n";
        delete p;
        return nullptr;
    }
    for (int b = 0; b < kBlends; ++b) p->p[b] = programPipe(r, p, r->back.gfmt, true, b);
    r->programs.push_back(p);
    return p;
}

bool g2_DrawProgram(G2Renderer* r, G2Program* p, G2Mesh* buf, int vertices, int instances, G2Texture* t, const void* uniforms, int bytes) {
    if (!r || !r->gpu || !p || !buf || vertices <= 0 || instances <= 0 || (!r->target && !r->depth)) return false;
    if (r->rec) r->rec->bad = true;
    ensureBack(r);
    Cmd c;
    c.kind = Kind::Program;
    c.target = cur(r);   // the frame (with its depth) or a texture target
    c.prog = p;
    c.mesh = buf;
    c.verts = std::uint32_t(vertices), c.instances = std::uint32_t(instances);
    c.tex[0] = t;
    c.smp[0] = std::uint8_t(samplerOf(t, false));
    c.slots = 1;
    c.blend = std::uint8_t(blendIndex(t ? t->blend : SDL_BLENDMODE_NONE));
    c.uoff = r->ublob.size();
    c.ubytes = std::size_t(std::max(0, bytes));
    r->ublob.insert(r->ublob.end(), static_cast<const std::uint8_t*>(uniforms), static_cast<const std::uint8_t*>(uniforms) + c.ubytes);
    r->cmds.push_back(c);
    return true;
}

// ==========================================================================================
// LR-194 step 4: recordings - what the client draws of a still thing (a roof, a wall) kept on the GPU once and
// drawn again shifted with the camera, at the depth of the moment, instead of building its vertices each frame

bool g2_BeginRecord(G2Renderer* r) {
    if (!r || !r->gpu || r->rec || r->target) return false;
    r->rec = new G2Rec();
    r->rec->r = r;
    return true;
}

G2Rec* g2_EndRecord(G2Renderer* r) {
    if (!r || !r->rec) return nullptr;
    G2Rec* rc = r->rec;
    r->rec = nullptr;
    if (rc->bad || rc->v.empty()) {
        delete rc;
        return nullptr;
    }
    rc->mesh = g2_CreateBuffer(r, rc->v.data(), rc->v.size() * sizeof(V));
    std::vector<V>().swap(rc->v);
    if (!rc->mesh) {
        delete rc;
        return nullptr;
    }
    rc->gen = r->texGen;
    for (const G2Rec::Seg& sg : rc->segs)
        for (int i = 0; i < sg.slots; ++i)
            if (sg.tex[i]) ++r->recTex[sg.tex[i]];
    return rc;
}

bool g2_DrawRecord(G2Renderer* r, G2Rec* rc, float dx, float dy) {
    if (!r || !rc || !rc->mesh || rc->r != r || rc->gen != r->texGen || r->target || r->rec) return false;
    ensureBack(r);
    for (const G2Rec::Seg& sg : rc->segs) {
        Cmd c;
        c.kind = Kind::Replay;
        c.target = &r->back;
        std::copy(sg.tex, sg.tex + kSlots, c.tex);
        std::copy(sg.smp, sg.smp + kSlots, c.smp);
        c.slots = sg.slots;
        c.blend = sg.blend;
        c.clipOn = r->back.clipOn;
        c.clip = r->back.clip;
        c.first = sg.first, c.count = sg.count;
        c.mesh = rc->mesh;
        c.shift[0] = dx * r->sx, c.shift[1] = dy * r->sy, c.shift[2] = r->dz, c.shift[3] = 1;
        r->cmds.push_back(c);
    }
    return true;
}

void g2_DestroyRecord(G2Rec* rc) {
    if (!rc) return;
    G2Renderer* r = rc->r;
    if (r->rec == rc) r->rec = nullptr;
    for (const G2Rec::Seg& sg : rc->segs)
        for (int i = 0; i < sg.slots; ++i)
            if (const auto it = sg.tex[i] ? r->recTex.find(sg.tex[i]) : r->recTex.end(); it != r->recTex.end() && --it->second <= 0) r->recTex.erase(it);
    g2_DestroyMesh(rc->mesh);
    delete rc;
}

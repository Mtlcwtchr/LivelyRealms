#pragma once
// LR-194: the 2D client's own renderer on SDL_GPU (Vulkan), with the functions of SDL_Renderer.
//
// The client draws through SDL_Render* calls in about 230 places; gpu2d_redirect.hpp (force-included
// into lr_game_2d) turns each of them into the g2_* function of the same shape here, so the client
// moves to the GPU without its drawing code changing. Inside there are two back ends:
//  - GPU: commands of a frame go to one list, vertices to one buffer; neighbouring draws with the same
//    target, texture, sampler, blend and clip become one draw call. Uploads keep their place in the order.
//  - SDL: every call goes on to a real SDL_Renderer, as before. Chosen by LR_2D_RENDER=sdl, by
//    SDL_RENDER_DRIVER=software (cloud frames), or by itself when no Vulkan device can be made.
// gpu2d.cpp itself is built without the redirect (G2_IMPL).

#include <SDL3/SDL.h>

#include <cstddef>

struct G2Renderer;
struct G2Texture;

G2Renderer* g2_CreateRenderer(SDL_Window* window, const char* name);
G2Renderer* g2_CreateSoftwareRenderer(SDL_Surface* surface);
void g2_DestroyRenderer(G2Renderer* r);
const char* g2_GetRendererName(G2Renderer* r);
bool g2_SetRenderVSync(G2Renderer* r, int vsync);
bool g2_GetRenderOutputSize(G2Renderer* r, int* w, int* h);
bool g2_SetRenderScale(G2Renderer* r, float sx, float sy);
bool g2_GetRenderScale(G2Renderer* r, float* sx, float* sy);

G2Texture* g2_CreateTexture(G2Renderer* r, SDL_PixelFormat format, SDL_TextureAccess access, int w, int h);
G2Texture* g2_CreateTextureFromSurface(G2Renderer* r, SDL_Surface* surface);
void g2_DestroyTexture(G2Texture* t);
bool g2_UpdateTexture(G2Texture* t, const SDL_Rect* rect, const void* pixels, int pitch);
bool g2_GetTextureSize(G2Texture* t, float* w, float* h);
bool g2_SetTextureBlendMode(G2Texture* t, SDL_BlendMode mode);
bool g2_GetTextureBlendMode(G2Texture* t, SDL_BlendMode* mode);
bool g2_SetTextureScaleMode(G2Texture* t, SDL_ScaleMode mode);
bool g2_GetTextureScaleMode(G2Texture* t, SDL_ScaleMode* mode);
bool g2_SetTextureColorMod(G2Texture* t, Uint8 r, Uint8 g, Uint8 b);
bool g2_SetTextureColorModFloat(G2Texture* t, float r, float g, float b);
bool g2_GetTextureColorModFloat(G2Texture* t, float* r, float* g, float* b);
bool g2_SetTextureAlphaMod(G2Texture* t, Uint8 a);
bool g2_SetTextureAlphaModFloat(G2Texture* t, float a);
bool g2_GetTextureAlphaModFloat(G2Texture* t, float* a);

bool g2_SetRenderTarget(G2Renderer* r, G2Texture* t);
G2Texture* g2_GetRenderTarget(G2Renderer* r);
bool g2_SetRenderDrawColor(G2Renderer* r, Uint8 cr, Uint8 cg, Uint8 cb, Uint8 ca);
bool g2_SetRenderDrawColorFloat(G2Renderer* r, float cr, float cg, float cb, float ca);
bool g2_GetRenderDrawColor(G2Renderer* r, Uint8* cr, Uint8* cg, Uint8* cb, Uint8* ca);
bool g2_GetRenderDrawColorFloat(G2Renderer* r, float* cr, float* cg, float* cb, float* ca);
bool g2_SetRenderDrawBlendMode(G2Renderer* r, SDL_BlendMode mode);
bool g2_GetRenderDrawBlendMode(G2Renderer* r, SDL_BlendMode* mode);
bool g2_SetRenderClipRect(G2Renderer* r, const SDL_Rect* rect);
bool g2_GetRenderClipRect(G2Renderer* r, SDL_Rect* rect);
bool g2_RenderClipEnabled(G2Renderer* r);

bool g2_RenderClear(G2Renderer* r);
bool g2_RenderGeometry(G2Renderer* r, G2Texture* t, const SDL_Vertex* v, int nv, const int* idx, int ni);
bool g2_RenderTexture(G2Renderer* r, G2Texture* t, const SDL_FRect* src, const SDL_FRect* dst);
bool g2_RenderTextureRotated(G2Renderer* r, G2Texture* t, const SDL_FRect* src, const SDL_FRect* dst, double angle,
                             const SDL_FPoint* center, SDL_FlipMode flip);
bool g2_RenderTextureTiled(G2Renderer* r, G2Texture* t, const SDL_FRect* src, float scale, const SDL_FRect* dst);
bool g2_RenderFillRect(G2Renderer* r, const SDL_FRect* rect);
bool g2_RenderFillRects(G2Renderer* r, const SDL_FRect* rects, int n);
bool g2_RenderRect(G2Renderer* r, const SDL_FRect* rect);
bool g2_RenderRects(G2Renderer* r, const SDL_FRect* rects, int n);
bool g2_RenderLine(G2Renderer* r, float x1, float y1, float x2, float y2);
bool g2_RenderLines(G2Renderer* r, const SDL_FPoint* pts, int n);
bool g2_RenderPoint(G2Renderer* r, float x, float y);
bool g2_RenderDebugText(G2Renderer* r, float x, float y, const char* s);
SDL_Surface* g2_RenderReadPixels(G2Renderer* r, const SDL_Rect* rect);
bool g2_RenderPresent(G2Renderer* r);

// --- Not in SDL_Renderer (the GPU back end only; on the SDL one they do nothing / return false) ---

// LR-194 step 2: the frame has a depth buffer. Sprites drawn to the frame test against it at the depth set
// here (0 = in front of everything, the default; 1 = the farthest) and do not write it; meshes write it.
struct G2Mesh;
bool g2_HasDepth(G2Renderer* r);
void g2_SetDrawDepth(G2Renderer* r, float z);
// A static triangle list kept on the GPU (the ground of a chunk): x, y in pixels with the camera at the
// origin, d the depth (nearer = larger), the colour multiplies the texture.
struct G2MeshVertex {
    float x, y, d;
    SDL_FColor color;
    float u, v;
};
G2Mesh* g2_CreateMesh(G2Renderer* r, const G2MeshVertex* v, int n);
void g2_DestroyMesh(G2Mesh* m);
// Draws the mesh on the frame shifted by (ox, oy), its depth z = 0.5 - (d + od) * kz, testing and writing it.
bool g2_DrawMesh(G2Renderer* r, G2Mesh* m, G2Texture* t, float ox, float oy, float od, float kz);

// LR-194 step 3: a vertex shader of the client's (SPIR-V, uniforms in set 1 binding 0, outputs as sprite.vert:
// colour, uv, flat slot) over a buffer of the client's, on the frame with the depth buffer. `cutout`: the
// fragment drops see-through pixels and writes the depth (the grass); otherwise it only tests it.
struct G2Program;
struct G2Attr {
    int location;
    SDL_GPUVertexElementFormat format;
    int offset;
};
struct G2ProgramDesc {
    const unsigned char* vertexSpv = nullptr;
    std::size_t vertexSize = 0;
    int stride = 0;
    bool perInstance = false;   // the buffer advances per instance (the vertex index picks the corner)
    G2Attr attrs[8] = {};
    int numAttrs = 0;
    bool cutout = false;
    bool depthOnly = false;   // writes only the depth of the solid pixels (a pass after the colour one)
};
G2Mesh* g2_CreateBuffer(G2Renderer* r, const void* data, std::size_t bytes);   // freed by g2_DestroyMesh
G2Program* g2_CreateProgram(G2Renderer* r, const G2ProgramDesc& desc);           // lives as long as the renderer
bool g2_DrawProgram(G2Renderer* r, G2Program* p, G2Mesh* buf, int vertices, int instances, G2Texture* t, const void* uniforms, int bytes);

// LR-194 step 4: a recording - the draws between g2_BeginRecord and g2_EndRecord (drawn as usual, on the frame)
// kept on the GPU, to be drawn again shifted by (dx, dy) at the depth set now (g2_SetDrawDepth). Null when they
// could not be kept (another target, a clip, a mesh, the SDL back end); g2_DrawRecord false: draw them anew.
struct G2Rec;
bool g2_BeginRecord(G2Renderer* r);
G2Rec* g2_EndRecord(G2Renderer* r);
bool g2_DrawRecord(G2Renderer* r, G2Rec* rec, float dx, float dy);
void g2_DestroyRecord(G2Rec* rec);

// What the GPU layer did in the last frame (LR_2D_PROFILE).
struct G2Stats {
    int draws = 0, passes = 0, uploads = 0, vertices = 0, commands = 0;
};
G2Stats g2_LastFrameStats(G2Renderer* r);
bool g2_IsGpu(G2Renderer* r);

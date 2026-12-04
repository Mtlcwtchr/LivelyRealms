#pragma once
// LR-194: force-included into every source of lr_game_2d (see CMakeLists.txt): after SDL's own header
// the renderer's names point at the GPU layer (gpu2d.hpp). gpu2d.cpp is built with G2_IMPL and sees
// SDL as it is. A new SDL_Render* call in the client needs its line here and its g2_* function.
#include <SDL3/SDL.h>
#if !defined(G2_IMPL)
#include "gpu2d.hpp"

#define SDL_Renderer G2Renderer
#define SDL_Texture G2Texture

#define SDL_CreateRenderer g2_CreateRenderer
#define SDL_CreateSoftwareRenderer g2_CreateSoftwareRenderer
#define SDL_DestroyRenderer g2_DestroyRenderer
#define SDL_GetRendererName g2_GetRendererName
#define SDL_SetRenderVSync g2_SetRenderVSync
#define SDL_GetRenderOutputSize g2_GetRenderOutputSize
#define SDL_GetCurrentRenderOutputSize g2_GetRenderOutputSize
#define SDL_SetRenderScale g2_SetRenderScale
#define SDL_GetRenderScale g2_GetRenderScale

#define SDL_CreateTexture g2_CreateTexture
#define SDL_CreateTextureFromSurface g2_CreateTextureFromSurface
#define SDL_DestroyTexture g2_DestroyTexture
#define SDL_UpdateTexture g2_UpdateTexture
#define SDL_GetTextureSize g2_GetTextureSize
#define SDL_SetTextureBlendMode g2_SetTextureBlendMode
#define SDL_GetTextureBlendMode g2_GetTextureBlendMode
#define SDL_SetTextureScaleMode g2_SetTextureScaleMode
#define SDL_GetTextureScaleMode g2_GetTextureScaleMode
#define SDL_SetTextureColorMod g2_SetTextureColorMod
#define SDL_SetTextureColorModFloat g2_SetTextureColorModFloat
#define SDL_GetTextureColorModFloat g2_GetTextureColorModFloat
#define SDL_SetTextureAlphaMod g2_SetTextureAlphaMod
#define SDL_SetTextureAlphaModFloat g2_SetTextureAlphaModFloat
#define SDL_GetTextureAlphaModFloat g2_GetTextureAlphaModFloat

#define SDL_SetRenderTarget g2_SetRenderTarget
#define SDL_GetRenderTarget g2_GetRenderTarget
#define SDL_SetRenderDrawColor g2_SetRenderDrawColor
#define SDL_SetRenderDrawColorFloat g2_SetRenderDrawColorFloat
#define SDL_GetRenderDrawColor g2_GetRenderDrawColor
#define SDL_GetRenderDrawColorFloat g2_GetRenderDrawColorFloat
#define SDL_SetRenderDrawBlendMode g2_SetRenderDrawBlendMode
#define SDL_GetRenderDrawBlendMode g2_GetRenderDrawBlendMode
#define SDL_SetRenderClipRect g2_SetRenderClipRect
#define SDL_GetRenderClipRect g2_GetRenderClipRect
#define SDL_RenderClipEnabled g2_RenderClipEnabled

#define SDL_RenderClear g2_RenderClear
#define SDL_RenderGeometry g2_RenderGeometry
#define SDL_RenderTexture g2_RenderTexture
#define SDL_RenderTextureRotated g2_RenderTextureRotated
#define SDL_RenderTextureTiled g2_RenderTextureTiled
#define SDL_RenderFillRect g2_RenderFillRect
#define SDL_RenderFillRects g2_RenderFillRects
#define SDL_RenderRect g2_RenderRect
#define SDL_RenderRects g2_RenderRects
#define SDL_RenderLine g2_RenderLine
#define SDL_RenderLines g2_RenderLines
#define SDL_RenderPoint g2_RenderPoint
#define SDL_RenderDebugText g2_RenderDebugText
#define SDL_RenderReadPixels g2_RenderReadPixels
#define SDL_RenderPresent g2_RenderPresent
#endif

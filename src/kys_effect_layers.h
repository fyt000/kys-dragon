#pragma once
#include "kys_environment.h"
#include "kys_render_stats.h"

namespace kysppc
{
// Checked once per SDL renderer. The shadow pass needs a true maximum
// across fighters, while glow, color tint and rain are independent.
struct RendererBlends
{
    static const SDL_BlendMode coverage, subtractShade, maskAlpha, tintShadow, screen;
    SDL_BlendMode strongest = SDL_BLENDMODE_INVALID;
    bool tint = false, glow = false, shadows = false;

    RendererBlends(SDL_Renderer* renderer, RenderStats& stats);
};

// Only allocated on drivers missing a blend operation. Rasterize a clipped
// effect layer, keeping the terrain and the composed frame on the device.
class EffectLayers
{
public:
    bool contacts(SDL_Renderer* renderer, RenderStats& stats, Environment& light, const EnvironmentOptions& settings,
        const Environment::GpuBattleContacts& data, float sx, float sy);
    bool accent(SDL_Renderer* renderer, RenderStats& stats, const SpriteDraw& sprite, bool sparks,
        std::span<const SDL_Vertex> geometry, float sx, float sy);
    bool lamps(SDL_Renderer* renderer, RenderStats& stats, const NightLights& lights, SDL_Rect view,
        std::span<const SDL_Vertex> geometry);

private:
    SurfaceHandle pixels;
    TextureHandle texture;
    enum class Blend
    {
        Alpha,
        Screen
    };
    template <class Paint>
    bool draw(SDL_Renderer* renderer, RenderStats& stats, SDL_Rect area, Blend blend, Paint paint);
};
}

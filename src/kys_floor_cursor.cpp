#include "kys_floor_cursor.h"
#include <cmath>

namespace kysppc
{
namespace
{
constexpr SDL_FColor coral{ .92f, .56f, .40f, .72f };
// Reimagined uses 36x18 and 32x16 half-extents at twice Dragon's scale.
constexpr float inner = 8.f / 9.f;
}

bool FloorCursor::draw(SDL_Renderer* renderer, SDL_Rect dst) const
{
    const auto vertex = [&](float x, float y)
    {
        const SDL_FPoint uv{ .5f + .5f * x, .5f + .5f * y };
        return SDL_Vertex{ { dst.x + uv.x * dst.w, dst.y + uv.y * dst.h }, coral, uv };
    };
    const SDL_Vertex vertices[]{ vertex(0, -1), vertex(1, 0), vertex(0, 1), vertex(-1, 0), vertex(0, -inner),
        vertex(inner, 0), vertex(0, inner), vertex(-inner, 0) };
    constexpr int indices[]{ 0, 1, 5, 0, 5, 4, 1, 2, 6, 1, 6, 5, 2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7 };
    SDL_BlendMode previous;
    SDL_GetRenderDrawBlendMode(renderer, &previous);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    const bool ok = SDL_RenderGeometry(renderer, nullptr, vertices, 8, indices, 24);
    SDL_SetRenderDrawBlendMode(renderer, previous);
    return ok;
}

void FloorCursor::draw(SDL_Surface* target, SDL_Rect dst, SDL_Rect clip) const
{
    // Software frames and captures use the same two diamond boundaries.
    SDL_Rect area;
    if (!SDL_GetRectIntersection(&dst, &clip, &area)) return;
    for (int y = area.y; y < area.y + area.h; ++y)
    {
        const float v = (y - dst.y + .5f) / dst.h;
        auto* row = static_cast<Uint32*>(target->pixels) + y * (target->pitch / 4);
        for (int x = area.x; x < area.x + area.w; ++x)
        {
            const float u = (x - dst.x + .5f) / dst.w;
            const float d = std::abs(2 * u - 1) + std::abs(2 * v - 1);
            if (d > 1 || d < inner) continue;
            const auto channel = [&](int shift, float value)
            {
                return Uint32(((row[x] >> shift) & 255) * (1 - coral.a) + value * 255 * coral.a + .5f) << shift;
            };
            row[x] = 0xff000000u | channel(16, coral.r) | channel(8, coral.g) | channel(0, coral.b);
        }
    }
}
}

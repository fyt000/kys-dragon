#include "kys_draw.h"
#include <kys/map_effects/pixels.hpp>
#include "kys_content.h"
#include "kys_gui_renderer.h"
#include "kys_gui_resources.h"

#include <algorithm>
#include <cmath>

namespace kysppc
{

WorldMapOverview::WorldMapOverview(int width, int height)
{
    scale = std::max(0.01f, std::min((width - 106.0f) / (2 * world::last), (height - 92.0f) / world::last));
    originX = width / 2.0f;
    originY = (height - world::last * scale) / 2.0f;
}

TPosition WorldMapOverview::screenPosition(int x, int y) const
{ return { (int)std::lround(originX + (y - x) * scale), (int)std::lround(originY + (x + y) * scale / 2) }; }

TPosition WorldMapOverview::mapPosition(float x, float y) const
{
    float difference = (x - originX) / scale;
    float sum = (y - originY) * 2 / scale;
    return { (int)std::lround((sum - difference) / 2), (int)std::lround((sum + difference) / 2) };
}

void WorldMapOverview::draw(GuiRenderer& renderer) const
{
    // Only the markers change as the player moves. Keep the static terrain
    // in one reusable texture, with transparent margins over the glass.
    auto& image = renderer.gui->surfaces.overview;
    const SDL_Rect bounds{ 50, 44, renderer.screenWidth() - 100, renderer.screenHeight() - 88 };
    auto draw = [&]
    {
        renderer.gui->presenter.picture({ image, { }, { 0, 0, bounds.w, bounds.h } }, bounds);
    };
    if (image && image->w == bounds.w && image->h == bounds.h) return draw();
    image.reset(SDL_CreateSurface(bounds.w, bounds.h, SDL_PIXELFORMAT_ARGB8888), SDL_DestroySurface);
    if (!image) return;
    renderer.ensureMapTiles(MapKind::World);
    // The overview is a single raster layer. Decode each terrain color once,
    // independently of the full-size sprite's offsets and clipping.
    std::vector<uint32_t> colors(renderer.gui->mSprites.size(), 0);
    auto terrainColor = [&](int num)
    {
        if (num < 0 || num >= int(colors.size())) { return uint32_t{ 0xff000000 }; }
        auto& color = colors[num];
        if (color) { return color; }
        color = 0xff000000;
        const auto& sprite = renderer.gui->mSprites[num];
        int index = sprite.hd && sprite.hd->world ? sprite.hd->world->overviewIndex : -1;
        if (index < 0 && sprite.surface)
        {
            const auto first = std::ranges::find(sprite.coverage, 1);
            if (first != sprite.coverage.end())
            {
                const auto i = first - sprite.coverage.begin();
                auto* row
                    = static_cast<uint8_t*>(sprite.surface->pixels) + (i / sprite.surface->w) * sprite.surface->pitch;
                index = row[i % sprite.surface->w];
            }
        }
        const auto& palette = renderer.animation.palette.lit();
        if (unsigned(index) >= palette.size()) return color;
        const auto [r, g, b] = palette[index];
        // Mix the saturated palette toward paper and faded indigo.
        const int luma = (r * 3 + g * 6 + b) / 10;
        if (b > r + 16 && b > g + 16)
            color |= (45 + luma) << 16 | (59 + luma) << 8 | (83 + luma);
        else
            color |= (r + 2 * luma + 58) << 16 | (g + 2 * luma + 42) << 8 | (b + 2 * luma + 30);
        return color;
    };
    for (int y = 0; y < image->h; y++)
    {
        auto* row = maps::argbRow(image.get(), y);
        for (int x = 0; x < image->w; x++)
        {
            auto tile = mapPosition(float(x + bounds.x), float(y + bounds.y));
            if (world::valid(tile.x, tile.y))
            {
                row[x] = terrainColor(mapPicture::decode(renderer.view.content.earth[tile.x][tile.y]));
            }
        }
    }
    draw();
}

int calBlock(int x, int y) { return scene::depth(x, y); }

}    // namespace kysppc

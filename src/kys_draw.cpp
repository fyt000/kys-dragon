#include "kys_draw.h"
#include "kys_content.h"
#include "kys_gui_renderer.h"
#include "kys_gui_resources.h"

#include <algorithm>
#include <cmath>

namespace kysppc
{

WorldMapOverview::WorldMapOverview(int width, int height)
{
    scale = std::max(0.01f, std::min((width - 106.0f) / 958.0f, (height - 92.0f) / 479.0f));
    originX = width / 2.0f;
    originY = (height - 479 * scale) / 2.0f;
}

TPosition WorldMapOverview::screenPosition(int x, int y) const
{
    return { (int)std::lround(originX + (y - x) * scale),
        (int)std::lround(originY + (x + y) * scale / 2) };
}

TPosition WorldMapOverview::mapPosition(float x, float y) const
{
    float difference = (x - originX) / scale;
    float sum = (y - originY) * 2 / scale;
    return { (int)std::lround((sum - difference) / 2),
        (int)std::lround((sum + difference) / 2) };
}

void WorldMapOverview::draw(GuiRenderer& renderer) const
{
    // Only the markers change as the player moves. Keep the static terrain
    // in one reusable texture, with transparent margins over the glass.
    auto& image = renderer.gui->surfaces().overview;
    const SDL_Rect bounds{50, 44, renderer.screenWidth() - 100, renderer.screenHeight() - 88};
    auto draw = [&] { renderer.gui->presenter.picture({image, {}, {0, 0, bounds.w, bounds.h}}, bounds); };
    if (image && image->w == bounds.w && image->h == bounds.h) return draw();
    image.reset(SDL_CreateSurface(bounds.w, bounds.h, SDL_PIXELFORMAT_ARGB8888), SDL_DestroySurface);
    if (!image) return;
    renderer.ensureMapTiles(MapTiles::World);
    // The overview is a single raster layer. Decode each terrain color once,
    // independently of the full-size sprite's offsets and clipping.
    std::vector<uint32_t> colors(renderer.gui->mSprites.size(), 0);
    auto terrainColor = [&](int num)
    {
        if (num < 0 || num >= int(colors.size()))
        {
            return uint32_t{ 0xff000000 };
        }
        auto& color = colors[num];
        if (color)
        {
            return color;
        }
        color = 0xff000000;
        const auto& sprite = renderer.gui->mSprites[num];
        int index = sprite.hd && sprite.hd->world ? sprite.hd->world->overviewIndex : -1;
        if (index < 0 && sprite.surface)
        {
            const auto first = std::ranges::find(sprite.coverage, 1);
            if (first != sprite.coverage.end())
            {
                const auto i = first - sprite.coverage.begin();
                auto* row = static_cast<uint8_t*>(sprite.surface->pixels) + (i / sprite.surface->w) * sprite.surface->pitch;
                index = row[i % sprite.surface->w];
            }
        }
        if (unsigned(index) >= 256) return color;
        const auto* rgb = &renderer.gui->aCol1[index * 3];
        // Mix the saturated palette toward paper and faded indigo.
        const int luma = (rgb[0] * 3 + rgb[1] * 6 + rgb[2]) / 10;
        if (rgb[2] > rgb[0] + 16 && rgb[2] > rgb[1] + 16)
            color |= (45 + luma) << 16 | (59 + luma) << 8 | (83 + luma);
        else
            color |= (rgb[0] + 2 * luma + 58) << 16 | (rgb[1] + 2 * luma + 42) << 8 | (rgb[2] + 2 * luma + 30);
        return color;
    };
    for (int y = 0; y < image->h; y++)
    {
        auto* row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(image->pixels) + y * image->pitch);
        for (int x = 0; x < image->w; x++)
        {
            auto tile = mapPosition(float(x + bounds.x), float(y + bounds.y));
            if (tile.x >= 0 && tile.x < 480 && tile.y >= 0 && tile.y < 480)
            {
                row[x] = terrainColor(renderer.view.content.earth[tile.x][tile.y] / 2);
            }
        }
    }
    draw();
}

int calBlock(int x, int y)
{
    return 128 * (x + y) + y;
}

} // namespace kysppc

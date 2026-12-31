#include "kys_presenter.h"
#include "kys_gui_resources.h"
#include "kys_gui_preferences.h"
#include "kys_audio.h"
#include "kys_hd_pack.h"
#include "kys_sprite.h"
#include "kys_travel_camera.h"
#include "kys_map_overlap.h"
#include "kys_content_io.h"
#include "test_support.h"
#include "kys_backend.h"
#include "kys_content.h"
#include "kys_view.h"
#include "mods/dragon_fighters.h"
#include "mods/mod.h"
#include <SDL3_image/SDL_image.h>
#include <filesystem>
#include <fstream>
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <span>
#include <stdexcept>
#include <vector>

using namespace kysppc;

uint32_t pixel(SDL_Surface* s, int x, int y)
{ return reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(s->pixels) + y * s->pitch)[x]; }

SurfaceHandle surface(int w, int h)
{
    SurfaceHandle s;
    s = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
    UNSCOPED_INFO("Surface allocation");
    REQUIRE(bool(s));
    return s;
}

// Test oracle retained from the Pascal decoder's byte-by-byte state machine.
// This does not call decodeSprites or executeSprite.
void reference(std::span<const uint8_t> bytes, SDL_Surface* target, const SpriteDraw& draw)
{
    int16_t header[4];
    std::memcpy(header, bytes.data(), 8);
    if (header[0] <= 1 && header[1] <= 1) { return; }
    size_t cursor = 8;
    int total = 0, pixelDepth = 0, currentDepth = 0;
    for (int iy = 1; iy <= header[1]; ++iy)
    {
        int length = bytes[cursor++], column = 1, state = 0;
        for (int entry = 0; entry < length; ++entry)
        {
            int byte = bytes[cursor++];
            if (state == 0)
            {
                column += byte;
                state = 1;
            }
            else if (state == 1) { state = 2 + byte; }
            else if (state > 2)
            {
                --state;
                int x = column - header[2] + draw.x, y = iy - header[3] + draw.y;
                if (x >= 0 && y >= 0 && x < target->w && y < target->h && x >= draw.clip.x && y >= draw.clip.y
                    && x < draw.clip.x + draw.clip.w && y < draw.clip.y + draw.clip.h)
                {
                    uint8_t rgb[3];
                    for (int c = 0; c < 3; ++c) { rgb[c] = draw.palette[byte * 3 + c] * (4 + draw.shadow); }
                    if (draw.mixAlpha)
                    {
                        for (int c = 0; c < 3; ++c)
                        {
                            rgb[c] = (draw.mixAlpha * (draw.mixColor >> (16 - c * 8) & 255)
                                         + (100 - draw.mixAlpha) * rgb[c])
                                / 100;
                        }
                    }
                    bool occluded = true;
                    if (draw.alpha && draw.blocks)
                    {
                        int bx = x + draw.blockX, by = y + draw.blockY;
                        if (bx >= 0 && bx < draw.blockWidth && by >= 0 && by < draw.blockHeight)
                        {
                            pixelDepth = draw.blocks[by * draw.blockWidth + bx];
                            currentDepth = draw.depth;
                            occluded = pixelDepth >= currentDepth;
                        }
                    }
                    int alpha = occluded ? (draw.alpha < 100 ? draw.alpha : 0) : (draw.alpha >> 8 & 255);
                    if (alpha > 0 && alpha <= 100)
                    {
                        for (int c = 0; c < 3; ++c)
                        {
                            rgb[c]
                                = (alpha * (pixel(target, x, y) >> (16 - c * 8) & 255) + (100 - alpha) * rgb[c]) / 100;
                        }
                    }
                    if (draw.alpha < 100 || pixelDepth <= currentDepth)
                    {
                        auto* row
                            = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(target->pixels) + y * target->pitch);
                        row[x] = 0xff000000u | rgb[0] << 16 | rgb[1] << 8 | rgb[2];
                        if (draw.totalPixels > 0 && ++total >= draw.totalPixels) { return; }
                    }
                }
                ++column;
                if (state == 2) { state = 0; }
            }
        }
    }
}

void equal(SDL_Surface* a, SDL_Surface* b)
{
    for (int y = 0; y < a->h; ++y)
    {
        for (int x = 0; x < a->w; ++x)
        {
            UNSCOPED_INFO("Sprite pixels differ from the Pascal reference");
            REQUIRE(pixel(a, x, y) == pixel(b, x, y));
        }
    }
}

TEST_CASE("Classic sprites project and blend the expected pixels", "[rendering]")
{
    ResourceHandle<SDL_Palette, SDL_DestroyPalette> palette;
    palette = SDL_CreatePalette(256);
    std::vector<uint8_t> bytes = { 64, 0, 4, 0, 3, 0, 2, 0 };
    for (int row = 0; row < 4; ++row)
    {
        bytes.push_back(66);
        bytes.push_back(0);
        bytes.push_back(64);
        for (int c = 0; c < 64; ++c) { bytes.push_back(row * 64 + c); }
    }
    std::vector<int> offsets = { int(bytes.size()) };
    auto sprites = decodeSprites(offsets, bytes, palette);
    UNSCOPED_INFO("Decoded sprites use INDEX8");
    REQUIRE(sprites[0].surface->format == SDL_PIXELFORMAT_INDEX8);
    UNSCOPED_INFO("Sprites share the renderer palette");
    REQUIRE(SDL_GetSurfacePalette(sprites[0].surface) == palette.get());
    UNSCOPED_INFO("All 256 color indices remain opaque");
    REQUIRE(std::count(sprites[0].coverage.begin(), sprites[0].coverage.end(), 1) == 256);
    auto actual = surface(72, 12), expected = surface(72, 12);
    SpriteDraw draw;
    draw.sprite = &sprites[0];
    draw.x = 4;
    draw.y = 4;
    draw.clip = { 0, 0, 72, 12 };
    for (int i = 0; i < 768; ++i) { draw.palette[i] = (i * 13) % 64; }
    std::vector<int16_t> blocks(72 * 12);
    for (int x = 0; x < 72; ++x)
    {
        for (int y = 0; y < 12; ++y) { blocks[y * 72 + x] = x % 3 == 0 ? 100 : 0; }
    }
    for (int alpha : { 0, 25, 75, 100, 75 + (30 << 8) })
    {
        for (int shadow : { -2, 0, 2 })
        {
            for (int tint : { 0, 35 })
            {
                for (int budget : { 0, 7 })
                {
                    SDL_FillSurfaceRect(actual, nullptr, 0xff315a72);
                    SDL_FillSurfaceRect(expected, nullptr, 0xff315a72);
                    draw.alpha = alpha;
                    draw.shadow = shadow;
                    draw.mixAlpha = tint;
                    draw.mixColor = 0xffad7145;
                    draw.totalPixels = budget;
                    draw.blocks = blocks.data();
                    draw.blockWidth = 72;
                    draw.blockHeight = 12;
                    draw.depth = 50;
                    executeSprite(draw, actual);
                    reference(bytes, expected, draw);
                    equal(actual, expected);
                }
            }
        }
    }
    draw.blocks = nullptr;
    draw.alpha = 0;
    draw.shadow = 0;
    draw.mixAlpha = 0;
    draw.totalPixels = 0;
    draw.clip = { 10, 4, 11, 2 };
    SDL_FillSurfaceRect(actual, nullptr, 0xff315a72);
    SDL_FillSurfaceRect(expected, nullptr, 0xff315a72);
    executeSprite(draw, actual);
    reference(bytes, expected, draw);
    equal(actual, expected);
    auto changed = draw;
    changed.palette[0] = 63;
    changed.clip = { 0, 0, 72, 12 };
    executeSprite(changed, actual);
    UNSCOPED_INFO("Palette changes recolor an already decoded sprite");
    REQUIRE(pixel(actual, 2, 3) != pixel(expected, 2, 3));
    bool rejected = false;
    try
    {
        decodeSprites(std::vector<int>{ int(bytes.size() + 1) }, bytes, palette);
    } catch (const std::runtime_error&) { rejected = true; }
    UNSCOPED_INFO("Truncated sprite groups must fail before accessing memory");
    REQUIRE(rejected);
    std::vector<uint8_t> gaps = { 4, 0, 2, 0, 0, 0, 0, 0, 4, 1, 2, 0, 255, 0 };
    auto transparent = decodeSprites(std::vector<int>{ int(gaps.size()) }, gaps, palette);
    UNSCOPED_INFO("Transparent gaps are independent of color 0 and 255");
    REQUIRE((transparent[0].coverage[0] == 0 && transparent[0].coverage[1] == 1 && transparent[0].coverage[2] == 1
        && transparent[0].coverage[4] == 0));
    Presenter presenter;
    SurfaceHandle screen = surface(72, 12);
    presenter.bindTarget(screen);
    presenter.fill(screen, nullptr, 0xff111111);
    draw.clip = { 0, 0, 72, 12 };
    presenter.sprite(draw, screen);
    auto image = surface(2, 2);
    SDL_FillSurfaceRect(image, nullptr, 0xffff0000);
    SDL_SetSurfaceBlendMode(image, SDL_BLENDMODE_NONE);
    SDL_Rect destination{ 2, 3, 2, 2 };
    presenter.blit(image, nullptr, screen, &destination);
    SDL_SetSurfaceColorMod(image, 0, 255, 0);    // A later mutation must not alter an earlier command.
    UNSCOPED_INFO("Building commands does not write target pixels");
    REQUIRE((presenter.commandCount() == 3 && pixel(screen, 2, 3) == 0));
    presenter.execute(screen);
    UNSCOPED_INFO("Queue order, captured modulation and one-shot execution");
    REQUIRE((presenter.commandCount() == 0 && pixel(screen, 2, 3) == 0xffff0000));
    presenter.execute(screen);
    UNSCOPED_INFO("Executing an empty queue does not replay a frame");
    REQUIRE(pixel(screen, 2, 3) == 0xffff0000);
    const std::vector<uint8_t> pngSignature{ 137, 80, 78, 71, 13, 10, 26, 10 };
    auto raster = decodeSprites(std::vector<int>{ 8 }, pngSignature, palette,
        [](const char*, int) -> SDL_Surface*
        {
            auto* image = SDL_CreateSurface(2, 2, SDL_PIXELFORMAT_ARGB8888);
            auto* first = static_cast<uint32_t*>(image->pixels);
            first[0] = 0xffff0000;
            first[1] = 0;
            auto* second = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(image->pixels) + image->pitch);
            second[0] = 0x800000ff;
            second[1] = 0xff00ff00;
            return image;
        });
    UNSCOPED_INFO("PNG records keep their original color format");
    REQUIRE(raster[0].surface->format == SDL_PIXELFORMAT_ARGB8888);
    auto rasterTarget = surface(8, 8);
    SDL_FillSurfaceRect(rasterTarget, nullptr, 0xff204060);
    SpriteDraw rasterDraw;
    rasterDraw.sprite = &raster[0];
    rasterDraw.x = 3;
    rasterDraw.y = 2;
    rasterDraw.clip = { 0, 0, 8, 8 };
    executeSprite(rasterDraw, rasterTarget);
    UNSCOPED_INFO("PNG placement is zero based and transparent pixels retain the background");
    REQUIRE((pixel(rasterTarget, 3, 2) == 0xffff0000 && pixel(rasterTarget, 4, 2) == 0xff204060
        && pixel(rasterTarget, 4, 3) == 0xff00ff00));
    UNSCOPED_INFO("PNG alpha blends the original RGB values without palette conversion");
    REQUIRE(pixel(rasterTarget, 3, 3) == 0xff0f1faf);
}

TEST_CASE("HD replacements preserve source placement and coverage", "[rendering]")
{
    auto image = surface(4, 2);
    SDL_FillSurfaceRect(image, nullptr, 0x000000ff);
    SDL_Rect first{ 0, 0, 1, 1 }, second{ 2, 0, 2, 2 };
    SDL_FillSurfaceRect(image, &first, 0xffff0000);
    SDL_FillSurfaceRect(image, &second, 0xff00ff00);
    auto reduced = halfSizeArgb(image);
    UNSCOPED_INFO("A transparent blue gutter must not tint a red edge");
    REQUIRE((reduced && pixel(reduced.get(), 0, 0) == 0x40ff0000));
    UNSCOPED_INFO("Half size preserves an opaque frame");
    REQUIRE(pixel(reduced.get(), 1, 0) == 0xff00ff00);
    auto odd = surface(3, 2);
    UNSCOPED_INFO("A mip cannot split the last column");
    REQUIRE(!halfSizeArgb(odd));

    auto target = surface(8, 8);
    SDL_FillSurfaceRect(target, nullptr, 0xff010203);
    SpriteDraw draw;
    draw.hd = { reduced, { }, { 1, 0, 1, 1 }, 1, 1, 1 };
    draw.x = draw.y = 2;
    draw.clip = { 0, 0, 4, 4 };
    draw.terrain = true;
    draw.depth = 51;
    std::array<int16_t, 64> blocks{ };
    draw.blocks = blocks.data();
    draw.blockHeight = draw.blockWidth = 8;
    draw.blockScale = 2;
    draw.hd.occlusion.reset(SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_ARGB8888), SDL_DestroySurface);
    SDL_FillSurfaceRect(draw.hd.occlusion.get(), nullptr, 0xff000000);
    executeSprite(draw, target, 2, 2);
    UNSCOPED_INFO("Atlas selection and scaled pivot");
    REQUIRE(
        (pixel(target, 2, 2) == 0xff00ff00 && pixel(target, 3, 3) == 0xff00ff00 && pixel(target, 4, 3) == 0xff010203));
    UNSCOPED_INFO("A black mask must not write depth");
    REQUIRE(blocks[2 * 8 + 2] == 0);
    SDL_FillSurfaceRect(draw.hd.occlusion.get(), nullptr, 0xffffffff);
    SDL_Rect clip{ 2, 3, 1, 1 };
    SDL_SetSurfaceClipRect(target, &clip);
    executeSprite(draw, target, 2, 2);
    UNSCOPED_INFO("HD occlusion must respect physical clip coordinates and row-major depth");
    REQUIRE((blocks[3 * 8 + 2] == 51 && std::count(blocks.begin(), blocks.end(), 51) == 1));
}

TEST_CASE("World zoom is independent of output resolution", "[rendering]")
{
    // Same physical frame on the direct renderer, the cached page path
    // with overlays, and SDL's single-texture path with just the cursor.
    auto screen = surface(80, 45), output = surface(160, 90), page = surface(128, 72);
    RendererHandle renderer;
    renderer = SDL_CreateSoftwareRenderer(output);
    UNSCOPED_INFO("World view software renderer");
    REQUIRE(bool(renderer));
    Presenter presenter;
    presenter.bindTarget(screen);
    SDL_FillSurfaceRect(page, nullptr, 0xff000000);
    const SDL_Point extent{ 64, 36 };
    SpriteDraw sprite;
    sprite.clip = { 0, 0, 80, 45 };
    sprite.hd.image.reset(SDL_CreateSurface(8, 8, SDL_PIXELFORMAT_ARGB8888), SDL_DestroySurface);
    SDL_FillSurfaceRect(sprite.hd.image.get(), nullptr, 0xffffffff);
    sprite.hd.scale = 2;
    sprite.hd.source = { 0, 0, 8, 8 };
    sprite.x = 8;
    sprite.y = 4;
    sprite.alpha = 50;
    const auto coral = [&](int x, int y)
    {
        const auto c = pixel(output, x, y);
        return std::abs(int(c >> 16 & 255) - 169) <= 3 && std::abs(int(c >> 8 & 255) - 103) <= 3
            && std::abs(int(c & 255) - 73) <= 3;
    };
    for (int pass = 0; pass < 3; ++pass)
    {
        presenter.stats.begin(renderer);
        if (pass == 0)
            presenter.fill(screen, nullptr, 0xff000000);
        else
            presenter.mapPage(page, { 0, 0, 128, 72 }, page, { 0, 0, 8, 8 }, { 0, 0, 8, 8 });
        if (pass != 2) presenter.sprite(sprite, screen, extent);
        presenter.mapCursor({ 36, 20 }, extent);
        const SDL_Rect hud{ 68, 40, 2, 2 };
        if (pass != 2) presenter.fill(screen, &hud, 0xff00ffff);
        UNSCOPED_INFO("Show world cursor");
        REQUIRE((presenter.present(renderer) && SDL_RenderPresent(renderer)));
        UNSCOPED_INFO("Texture composition is independent of the SDL driver");
        REQUIRE((!presenter.stats.hardware() && presenter.stats.path == (pass ? "page" : "layers")
            && presenter.stats.fallback.empty()));
        UNSCOPED_INFO("Coral cursor tips should follow the projected cell at fractional zoom");
        REQUIRE((coral(48, 50) && coral(131, 50) && coral(90, 29) && coral(90, 71)));
        UNSCOPED_INFO("The narrow ring stays inside the tile without a dark outer stroke");
        REQUIRE((pixel(output, 44, 50) == 0xff000000 && pixel(output, 52, 50) == 0xff000000));
        UNSCOPED_INFO("The cursor leaves the tile center and surrounding terrain visible");
        REQUIRE((pixel(output, 90, 50) == 0xff000000 && pixel(output, 50, 30) == 0xff000000));
        if (pass != 2)
        {
            UNSCOPED_INFO("Map sprites should scale with the visible tiles");
            REQUIRE(((pixel(output, 20, 10) & 255) > 96 && (pixel(output, 29, 19) & 255) > 96
                && !(pixel(output, 19, 10) & 255) && !(pixel(output, 30, 19) & 255)));
            UNSCOPED_INFO("A zoomed world must leave the UI at native scale");
            REQUIRE((pixel(output, 136, 80) == 0xff00ffff && pixel(output, 140, 80) == 0xff000000));
        }
    }
    UNSCOPED_INFO("The cursor stays out of the cached map during transitions");
    REQUIRE((presenter.repeatFrame(renderer) && SDL_RenderPresent(renderer) && pixel(output, 90, 29) == 0xff000000));
    presenter.fill(screen, nullptr, 0xff000000);
    presenter.mapCursor({ 0, 22 });
    UNSCOPED_INFO("A clipped scene cursor returns to native tile scale after world zoom");
    REQUIRE((presenter.present(renderer) && SDL_RenderPresent(renderer) && coral(34, 44) && !coral(41, 44)));
    sprite.x = 38;
    sprite.y = 12;
    sprite.alpha = 100;
    for (bool cached : { false, true })
    {
        if (cached)
            presenter.mapPage(page, { 0, 0, 128, 72 }, nullptr, { }, { });
        else
            presenter.fill(screen, nullptr, 0xff000000);
        presenter.sprite(sprite, screen);
        presenter.mapCursor({ 40, 22 });
        UNSCOPED_INFO("Show cursor over a white sprite");
        REQUIRE((presenter.present(renderer) && SDL_RenderPresent(renderer)));
        const auto tip = pixel(output, 80, 27);
        UNSCOPED_INFO("The complete cursor blends over sprites and terrain at the same opacity");
        REQUIRE((std::abs(int(tip >> 16 & 255) - 240) <= 3 && std::abs(int(tip >> 8 & 255) - 174) <= 3
            && std::abs(int(tip & 255) - 145) <= 3 && coral(46, 44) && coral(113, 44) && coral(80, 60)));
    }
    presenter.shutdown();
}

TEST_CASE("World texture uploads preserve cached content", "[rendering]")
{
    // Compare a moving crop against the source after every upload. Both
    // axes reverse, the actor changes size, and the same page is relit.
    auto screen = surface(32, 18), output = surface(32, 18), page = surface(80, 48), patch = surface(14, 12);
    RendererHandle renderer;
    renderer = SDL_CreateSoftwareRenderer(output);
    UNSCOPED_INFO("World upload software renderer");
    REQUIRE(bool(renderer));
    Presenter presenter;
    presenter.bindTarget(screen);
    for (int y = 0; y < page->h; ++y)
        for (int x = 0; x < page->w; ++x)
            static_cast<Uint32*>(page->pixels)[y * page->pitch / 4 + x] = 0xff001100u | (x << 16) | y;
    int frame = 0;
    for (SDL_Point p :
        { SDL_Point{ 0, 0 }, { 7, 4 }, { 13, 1 }, { 11, 10 }, { 2, 3 }, { 48, 30 }, { 44, 28 }, { 44, 28 } })
    {
        ++frame;
        const SDL_Rect view{ p.x, p.y, 32, 18 };
        const SDL_Rect dest{ 12 - frame % 3, 5, 5 + frame % 4, 7 };
        const SDL_Rect src{ 2, 3, dest.w, dest.h };
        SDL_FillSurfaceRect(patch, nullptr, 0xff008800u + frame);
        if (frame == 7) SDL_FillSurfaceRect(page, nullptr, 0xff224455);
        presenter.mapPage(page, view, patch, src, dest, frame < 7 ? 1 : 2);
        UNSCOPED_INFO("Present moving crop");
        REQUIRE((presenter.present(renderer) && SDL_RenderPresent(renderer)));
        const auto compare = [&]
        {
            for (int y = 0; y < view.h; ++y)
                for (int x = 0; x < view.w; ++x)
                {
                    SDL_Point at{ x, y };
                    const auto expected = SDL_PointInRect(&at, &dest) ?
                        pixel(patch, src.x + x - dest.x, src.y + y - dest.y) :
                        pixel(page, x + p.x, y + p.y);
                    UNSCOPED_INFO("New strips, relight, or old actor restoration differ");
                    REQUIRE(pixel(output, x, y) == expected);
                }
        };
        compare();
        SDL_FillSurfaceRect(output, nullptr, 0);
        UNSCOPED_INFO("Repeat the exact world crop");
        REQUIRE((presenter.repeatFrame(renderer) && SDL_RenderPresent(renderer)));
        compare();
        if (frame == 4)
        {
            UNSCOPED_INFO("Hold a cropped page for travel");
            REQUIRE(presenter.holdFrame());
            presenter.fill(screen, nullptr, 0xff443322);
            UNSCOPED_INFO("Show a room behind a held crop");
            REQUIRE(presenter.present(renderer));
            presenter.blendHeldFrame(renderer, 255);
            UNSCOPED_INFO("Blend the exact crop");
            REQUIRE(SDL_RenderPresent(renderer));
            compare();
            presenter.releaseFrame();
        }
    }
    presenter.shutdown();
}

TEST_CASE("Dirty regions cover all changed pixels", "[rendering]")
{
    MapDamage damage;
    damage.add({ 0, 0, 8, 6 });
    damage.add({ 50, 45, 9, 12 });
    damage.add({ 2, 3, 8, 5 });
    UNSCOPED_INFO("Distant events must retain separate color and depth clips");
    REQUIRE(damage.clips().size() == 2);
    const SDL_Point between{ 31, 20 };
    for (const auto& r : damage.clips())
    {
        UNSCOPED_INFO("Independent events repainted the gap between them");
        REQUIRE((!SDL_PointInRect(&between, &r)));
    }

    // The first union reaches a third clip only via its new corner.
    MapDamage corner({ 2, 0, 3, 2 });
    corner.add({ 0, 0, 1, 1 });
    corner.add({ 0, 1, 3, 2 });
    UNSCOPED_INFO("A union cannot intersect an earlier clip");
    REQUIRE(corner.clips().size() == 1);

    MapDamage partial({ 7, 3, 10, 12 });
    partial.add({ 30, 0, 5, 4 });
    MapDamage next;
    next.inherit(partial, 8, { 3, 5, 30, 15 }, 6, -2);
    const SDL_Rect expected{ 3, 10, 8, 7 };
    UNSCOPED_INFO("A turn must translate and crop only the unpainted rows");
    REQUIRE((next.clips().size() == 1 && SDL_RectsEqual(&next.clips()[0], &expected)));

    // More events than available clip slots may cover extra pixels,
    // but each dirty pixel still has to be redrawn exactly once.
    for (int i = 0; i < 29; ++i) damage.add({ i * 13, (i % 4) * 12, 7, 7 });
    const auto all = damage.clips();
    for (size_t i = 0; i < all.size(); ++i)
        for (size_t j = 0; j < i; ++j)
        {
            UNSCOPED_INFO("A translucent tile would be blended twice");
            REQUIRE((!SDL_HasRectIntersection(&all[i], &all[j])));
        }
    for (int i = 0; i < 29; ++i)
        for (int offset : { 0, 6 })
        {
            const SDL_Point pt{ i * 13 + offset, (i % 4) * 12 + offset };
            UNSCOPED_INFO("A full set of clips dropped an animated event");
            REQUIRE((std::ranges::any_of(all,
                [&](const SDL_Rect& r)
                {
                    return SDL_PointInRect(&pt, &r);
                })));
        }
}

TEST_CASE("Wide map pages keep the camera inside the cache", "[rendering]")
{
    // At 4x the view is 3200 texels wide. The full margin can cross a
    // 4096-wide texture on either side without resizing the visible crop.
    // With 3202 pixels including the filter border, a 1 Mi-pixel upload
    // ends at row 327. Place the cropped actor across that boundary.
    auto screen = surface(800, 85), output = surface(3200, 340), page = surface(4208, 342), actor = surface(12, 10);
    RendererHandle renderer;
    renderer = SDL_CreateSoftwareRenderer(output);
    UNSCOPED_INFO("Wide page software renderer");
    REQUIRE(bool(renderer));
    UNSCOPED_INFO("Simulate a 4096-texel renderer limit");
    REQUIRE(
        SDL_SetNumberProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 4096));
    Presenter p;
    p.bindTarget(screen);
    SDL_FillSurfaceRect(actor, nullptr, 0xff0000ff);
    const SDL_Rect crop{ 2, 3, 8, 6 };
    SDL_FillSurfaceRect(actor, &crop, 0xffdd6633);
    for (int y = 0; y < page->h; ++y)
        for (int x = 0; x < page->w; ++x)
            static_cast<Uint32*>(page->pixels)[y * page->pitch / 4 + x] = 0xff000000u | (y << 16) | x;
    const auto show = [&](int x, uint64_t revision)
    {
        const SDL_Rect view{ x, 1, 3200, 340 }, dst{ 1596, 323, 8, 6 };
        p.stats.begin(renderer);
        p.mapPage(page, view, actor, crop, dst, revision);
        UNSCOPED_INFO("Rebase a scrolling texture");
        REQUIRE((p.present(renderer) && SDL_RenderPresent(renderer)));
        for (int v = 0; v < view.h; ++v)
            for (int u = 0; u < view.w; ++u)
            {
                const SDL_Point pt{ u, v };
                const Uint32 expected = SDL_PointInRect(&pt, &dst) ? 0xffdd6633 : pixel(page, x + u, 1 + v);
                UNSCOPED_INFO("A texture rebase lost the map origin or actor");
                REQUIRE(pixel(output, u, v) == expected);
            }
    };
    for (int x : { 504, 894, 896, 1008, 880, 112, 110, 0, 950 }) show(x, 42);

    // Turn across the texture boundary before the predicted crop finishes.
    const SDL_Rect next{ 10, 1, 3200, 340 };
    p.stageMapPage(page, next, 43);
    show(950, 42);
    UNSCOPED_INFO("The wide crop should need more than one upload slice");
    REQUIRE(!p.pageStaged(43));
    show(next.x, 43);
    UNSCOPED_INFO("Preserve the staged rows during a partial handoff");
    REQUIRE(p.stats.uploadBytes < next.w * next.h * 4u);
    for (int slice = 0; slice < 4 && !p.pageStaged(44); ++slice)
    {
        p.stageMapPage(page, next, 44);
        show(next.x, 43);
    }
    UNSCOPED_INFO("Finish the next crop in the recycled texture");
    REQUIRE(p.pageStaged(44));
    show(next.x, 44);
    UNSCOPED_INFO("Upload only the new actor on a completed page");
    REQUIRE(p.stats.uploadBytes == crop.w * crop.h * 4u);
    p.shutdown();
}

TEST_CASE("Map labels scale with the viewport", "[rendering]")
{
    auto screen = surface(80, 45), page = surface(160, 90), output = surface(197, 111), reference = surface(197, 111);
    SDL_FillSurfaceRect(page, nullptr, 0xff366999);
    SDL_SetSurfaceBlendMode(page, SDL_BLENDMODE_NONE);
    RendererHandle renderer;
    renderer = SDL_CreateSoftwareRenderer(output);
    UNSCOPED_INFO("Map label software renderer");
    REQUIRE(bool(renderer));
    Presenter p;
    p.bindTarget(screen);
    const auto labels = [&]
    {
        p.mapPage(page, { 0, 0, 160, 90 }, page, { 0, 0, 2, 2 }, { 0, 0, 2, 2 }, 1);
        p.rectangle({ -7, 5, 35, 25 }, 0, 0xffdcd0ae, 50, true);
        p.rectangle({ 42, 29, 48, 22 }, 0x563421, 0xffbfa184, 75, true);
    };
    labels();
    p.execute(reference);
    const auto compare = [&]
    {
        UNSCOPED_INFO("Present labelled map");
        REQUIRE(SDL_RenderPresent(renderer));
        for (int y = 0; y < output->h; ++y)
            for (int x = 0; x < output->w; ++x)
                for (int shift : { 0, 8, 16 })
                {
                    UNSCOPED_INFO("Clipped label, corner or opacity differs from the software compositor");
                    REQUIRE(
                        (std::abs(int(pixel(output, x, y) >> shift & 255) - int(pixel(reference, x, y) >> shift & 255))
                            <= 2));
                }
    };
    labels();
    UNSCOPED_INFO("Map with clipped labels");
    REQUIRE(p.present(renderer));
    compare();
    SDL_FillSurfaceRect(output, nullptr, 0);
    UNSCOPED_INFO("Repeat labels with their map");
    REQUIRE(p.repeatFrame(renderer));
    compare();
    UNSCOPED_INFO("Hold labelled map");
    REQUIRE(p.holdFrame());
    p.fill(screen, nullptr, 0xffdd0033);
    UNSCOPED_INFO("Draw the destination beneath the labels");
    REQUIRE(p.present(renderer));
    p.blendHeldFrame(renderer, 255);
    compare();
    p.releaseFrame();
    UNSCOPED_INFO("Releasing a map must also release its labels");
    REQUIRE((p.repeatFrame(renderer) && SDL_RenderPresent(renderer) && pixel(output, 10, 23) == 0xffdd0033));
    p.shutdown();
}

TEST_CASE("Acrylic panels preserve background and alpha", "[rendering]")
{
    const ui::List list{ 28, 76, 88, 10, 31, 10 };
    for (int i = 0; i < list.rows; ++i)
    {
        const auto row = list.row(i);
        UNSCOPED_INFO("Menu hit follows the row");
        REQUIRE((list.hit(row.x, row.y) == i && list.hit(row.x + row.w - 1, row.y + row.h - .1f) == i));
    }
    UNSCOPED_INFO("Ignore menu borders");
    REQUIRE((list.hit(45, 85) == -1 && list.hit(45, 396) == -1 && list.hit(116, 90) == -1));

    auto screen = surface(320, 180), page = surface(640, 360), out = surface(640, 360), cpu = surface(640, 360);
    SDL_SetSurfaceBlendMode(page, SDL_BLENDMODE_NONE);
    RendererHandle renderer;
    renderer = SDL_CreateSoftwareRenderer(out);
    UNSCOPED_INFO("Acrylic test renderer");
    REQUIRE(bool(renderer));
    Presenter p;
    p.bindTarget(screen);
    HdSample bust;
    bust.image = { SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_ARGB8888), SDL_DestroySurface };
    bust.source = { 4, 4, 8, 8 };
    SDL_FillSurfaceRect(bust.image.get(), nullptr, 0xff408099);
    SDL_FillSurfaceRect(bust.image.get(), &bust.source, 0xff994020);
    const SDL_Rect transparent{ 4, 4, 3, 3 };
    SDL_FillSurfaceRect(bust.image.get(), &transparent, 0);
    const auto overlays = [&](bool blit, int revision)
    {
        const SDL_Rect viewport{ 0, 0, screen->w, screen->h };
        if (blit)
            p.blitScaled(page, nullptr, screen, &viewport, true, revision);
        else
            p.mapPage(page, { 0, 0, 640, 360 }, nullptr, { }, { }, revision);
        const SDL_Rect clip{ 15, 10, 110, 160 };
        SDL_SetSurfaceClipRect(screen, &clip);
        p.panel({ 4, 20, 110, 140 }, ui::Panel::Window);
        SDL_SetSurfaceClipRect(screen, nullptr);
        const SDL_Rect cover{ 0, 50, 320, 130 };
        p.fill(screen, &cover, 0xff802010);
        p.panel({ 155, 20, 150, 140 }, ui::Panel::Window);
        p.panel({ 228, 30, 66, 60 }, ui::Panel::Portrait);
        p.picture(bust, { 245, 44, 32, 32 });
        p.panel({ 14, 40, 90, 40 }, ui::Panel::Focus);
        p.panel({ 20, 100, 60, 28 }, ui::Panel::Caption);
        p.panel({ 84, 104, 12, 14 }, ui::Panel::SkillMark);
        p.panel({ 98, 104, 36, 18 }, ui::Panel::Aim);
        p.panel({ 8, 132, 36, 18 }, ui::Panel::Reach, ui::NW | ui::NE | ui::SW);
        p.panel({ 26, 141, 36, 18 }, ui::Panel::Reach, ui::NE | ui::SE | ui::SW);
        p.panel({ 66, 132, 36, 18 }, ui::Panel::Effect);
        p.panel({ 106, 132, 36, 18 }, ui::Panel::Trace, ui::NE | ui::SW | ui::SE);
        p.panel({ 140, 137, 10, 11 }, ui::Panel::Hit);
    };
    for (const bool blit : { false, true })
    {
        Uint32 before = 0;
        for (int revision : { 1, 2 })
        {
            const Uint32 color = revision == 1 ? 0xff2449df : 0xffedce89;
            SDL_FillSurfaceRect(page, nullptr, color);
            // One blur texel at this output density. A translucent fill
            // alone would leave a hard transition at x = 448.
            const SDL_Rect stripe{ 448, 0, 16, page->h };
            SDL_FillSurfaceRect(page, &stripe, 0xffffead3);
            overlays(blit, revision);
            p.execute(cpu);
            overlays(blit, revision);
            UNSCOPED_INFO("Draw the same UI over streamed and cached maps");
            REQUIRE((p.present(renderer) && SDL_RenderPresent(renderer)));
            if (!blit)
            {
                UNSCOPED_INFO("Acrylic must keep the GPU map path active");
                REQUIRE(p.canStagePage());
            }
            UNSCOPED_INFO("Restore clip and target after acrylic");
            REQUIRE((!SDL_RenderClipEnabled(renderer) && !SDL_GetRenderTarget(renderer)));
            for (auto* image : { cpu.get(), out.get() })
            {
                UNSCOPED_INFO("Clip the glass to the UI command");
                REQUIRE((pixel(image, 12, 72) == color && pixel(image, 74, 72) != color));
                UNSCOPED_INFO("Panel clip does not leak into subsequent commands");
                REQUIRE(pixel(image, 12, 120) == 0xff802010);
                UNSCOPED_INFO("Battle reticle has transparent corners");
                REQUIRE((pixel(image, 232, 226) != 0xff802010 && pixel(image, 198, 209) == 0xff802010));
                const auto green = [&](int x, int y)
                {
                    return (pixel(image, x, y) >> 8) & 255;
                };
                UNSCOPED_INFO("The skill marker has a bright core, translucent halo and clear corners");
                REQUIRE((green(180, 222) > 210 && green(180, 213) > 32 && pixel(image, 168, 208) == 0xff802010));
                UNSCOPED_INFO("Keep the ground visible inside the bright targeting ring");
                REQUIRE((green(232, 226) < 55 && green(232, 241) > 180));
                UNSCOPED_INFO("Show the step and the outside edge, leave the shared edge clear");
                REQUIRE((green(52, 282) > 125 && green(34, 274) > 95 && green(70, 288) < 80));
                UNSCOPED_INFO("Join adjacent cells without a gap or a double border");
                REQUIRE((green(70, 291) > 34 && green(70, 291) < 80));
                UNSCOPED_INFO("Sword traces have a fine core, area attacks a light wash");
                REQUIRE((green(248, 282) > 150 && green(168, 282) < 90));
                UNSCOPED_INFO("Field tiles stay inside their projected footprint");
                REQUIRE((pixel(image, 214, 266) == 0xff802010 && pixel(image, 135, 266) == 0xff802010));
                UNSCOPED_INFO("Mark affected fighters without filling the marker corners");
                REQUIRE(((pixel(image, 290, 285) & 0xffffff) == 0xd54e32 && pixel(image, 281, 275) == 0xff802010));
                const auto red = [&](int x, int y)
                {
                    return (pixel(image, x, y) >> 16) & 255;
                };
                UNSCOPED_INFO("The enemy diamond tip partially covers both pixels on its centreline");
                REQUIRE(
                    (red(289, 275) < red(289, 274) && red(289, 274) < red(288, 274) && red(289, 274) == red(290, 274)));
                UNSCOPED_INFO("Transparent portrait details reveal softly lit, smoked glass");
                REQUIRE((green(500, 97) > 40 && green(500, 97) < 140 && green(500, 97) > green(480, 158)));
                UNSCOPED_INFO("Keep the selected portrait region sharp");
                REQUIRE(((pixel(image, 520, 120) & 0xffffff) == 0x994020));
                UNSCOPED_INFO("Tint the map through glass");
                REQUIRE(pixel(image, 410, 170) != color);
                if (revision == 1)
                {
                    UNSCOPED_INFO("Second panel must sample the original blue map");
                    REQUIRE(((pixel(image, 410, 170) & 255) > 50));
                    UNSCOPED_INFO("Glass must diffuse the edge of a bright stripe");
                    REQUIRE((red(410, 220) < red(444, 220) && red(444, 220) < red(455, 220)));
                }
            }
            for (int shift : { 0, 8, 16 })
            {
                UNSCOPED_INFO("Acrylic tint must match in captured and presented frames");
                REQUIRE((std::abs(int(pixel(cpu, 410, 170) >> shift & 255) - int(pixel(out, 410, 170) >> shift & 255))
                    <= 4));
            }
            UNSCOPED_INFO("Refresh backdrop on a new page");
            REQUIRE(pixel(out, 410, 170) != before);
            UNSCOPED_INFO("Do not modify map pixels");
            REQUIRE(pixel(page, 410, 170) == color);
            before = pixel(out, 410, 170);
        }
    }
    p.shutdown();
}

TEST_CASE("Scene transitions preserve frame order", "[rendering]")
{
    auto screen = surface(32, 24), output = surface(64, 48);
    RendererHandle renderer;
    renderer = SDL_CreateSoftwareRenderer(output);
    UNSCOPED_INFO("software renderer for travel transitions");
    REQUIRE(bool(renderer));
    Presenter p;
    p.bindTarget(screen);
    UNSCOPED_INFO("no stale frame on first draw");
    REQUIRE((!p.holdFrame() && !p.repeatFrame(renderer)));
    auto submit = [&](Uint32 color)
    {
        p.fill(screen, nullptr, color);
        UNSCOPED_INFO("upload a new map");
        REQUIRE(p.present(renderer));
    };
    const auto read = [&]()
    {
        UNSCOPED_INFO("present map transition");
        REQUIRE(SDL_RenderPresent(renderer));
        return pixel(output, 32, 24) & 0xffffffu;
    };
    submit(0xffff0000);
    UNSCOPED_INFO("hold the last visible scene only once");
    REQUIRE((read() == 0xff0000 && p.holdFrame() && !p.holdFrame()));
    submit(0xff0000ff);
    p.blendHeldFrame(renderer, 255);
    UNSCOPED_INFO("destination stays hidden until the first blended frame");
    REQUIRE(read() == 0xff0000);
    unsigned previous = 255;
    for (Uint8 opacity : { 248, 220, 172, 128, 84, 35, 8, 0 })
    {
        UNSCOPED_INFO("reuse the destination without redrawing terrain");
        REQUIRE(p.repeatFrame(renderer));
        p.blendHeldFrame(renderer, opacity);
        const unsigned color = read(), red = color >> 16, blue = color & 255;
        UNSCOPED_INFO("room-to-room transition is monotonic without flashes or dark frames");
        REQUIRE((red < previous && std::abs(int(red) - opacity) <= 2 && red + blue >= 252 && !(color & 0xff00)));
        previous = red;
    }
    p.releaseFrame();
    UNSCOPED_INFO("the next trip uses the new room");
    REQUIRE((previous == 0 && p.holdFrame()));
    auto world = surface(64, 48);
    SDL_FillSurfaceRect(world, nullptr, 0xff00ff00);
    p.mapPage(world, { 0, 0, 64, 48 }, world, { 0, 0, 4, 4 }, { 0, 0, 4, 4 });
    UNSCOPED_INFO("world map destination");
    REQUIRE(p.present(renderer));
    p.blendHeldFrame(renderer, 255);
    UNSCOPED_INFO("the scene stays visible over the world");
    REQUIRE(read() == 0xff);
    p.releaseFrame();
    UNSCOPED_INFO("world stays visible after release");
    REQUIRE((p.repeatFrame(renderer) && read() == 0xff00 && p.holdFrame()));
    submit(0xffff0000);
    p.blendHeldFrame(renderer, 255);
    UNSCOPED_INFO("the world stays visible on entering a scene");
    REQUIRE(read() == 0xff00);
    p.releaseFrame();
    UNSCOPED_INFO("no residual modulation on return");
    REQUIRE((p.repeatFrame(renderer) && read() == 0xff0000));
    p.shutdown();
    UNSCOPED_INFO("shutdown forgets the last frame");
    REQUIRE(!p.holdFrame());
}

TEST_CASE("Fades blend frames at both endpoints", "[rendering]")
{
    Presenter presenter;
    auto screen = surface(202, 81);
    presenter.bindTarget(screen);
    auto output = surface(404, 162);
    const SDL_Rect clip{ 13, 3, 176, 73 };
    SDL_SetSurfaceClipRect(screen, &clip);
    for (int opacity : { 0, 20, 40, 50, 60, 80, 100 })
    {
        SDL_FillSurfaceRect(output, nullptr, 0x685379bdu);
        presenter.rectangle({ 0, 0, 202, 81 }, 0, 0, opacity, false);
        presenter.execute(output);
        const unsigned keep = 255 - opacity * 255 / 100;
        const auto expected
            = 0xff000000u | ((0x53 * keep / 255) << 16) | ((0x79 * keep / 255) << 8) | (0xbd * keep / 255);
        for (int y = 0; y < output->h; ++y)
            for (int x = 0; x < output->w; ++x)
            {
                const bool covered = x >= 26 && x < 378 && y >= 6 && y < 152;
                UNSCOPED_INFO("Black fade must preserve scaling, clipping, opacity and rounding");
                REQUIRE((pixel(output, x, y) == (covered ? expected : 0x685379bdu)));
            }
    }
}

TEST_CASE("Tile batches preserve layer order", "[rendering]")
{
    TileBatch batch;
    for (float scale : { 1.6f, 2.f, 2.4f, 3.f, 3.2f, 4.f, 4.8f, 6.f, 1.71f })
    {
        const int density = scale <= 2 ? 2 : 4;
        const int w = int(800 * scale), h = int(126 * scale);
        auto serial = surface(w, h), striped = surface(w, h);
        const SDL_Rect clip{ 2, 3, w - 5, h - 8 };
        std::vector<int16_t> a(w * h), b(w * h);
        SpriteDraw d;
        d.hd.scale = density;
        d.hd.source = { 0, 0, 36 * density, 24 * density };
        auto page = [&](int width)
        {
            std::shared_ptr<SDL_Surface> s(
                SDL_CreateSurface(width, 24 * density, SDL_PIXELFORMAT_ARGB8888), SDL_DestroySurface);
            UNSCOPED_INFO("Allocate test page");
            REQUIRE(bool(s));
            for (int y = 0; y < s->h; ++y)
            {
                auto* row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(s->pixels) + s->pitch * y);
                for (int x = 0; x < s->w; ++x)
                    row[x] = (uint32_t(x + 53 * y) * 0x739ac77bu) | ((x + y) % 11 < 7 ? 0xff000000u : 0u);
            }
            return s;
        };
        d.hd.image = page(72 * density);
        auto mask = page(36 * density);
        d.terrain = true;
        d.blockWidth = w;
        d.blockHeight = h;
        d.clip = { 1, 0, 796, 126 };
        // Exercise the warmed cache, shifted phase, cropped edges, alternate
        // atlas cells, soft alpha and independent row-major depth writes.
        for (int pass = 0; pass < 3; ++pass)
        {
            for (SDL_Surface* s : { serial.get(), striped.get() })
            {
                SDL_SetSurfaceClipRect(s, nullptr);
                SDL_FillSurfaceRect(s, nullptr, 0xff0a1a30);
                SDL_SetSurfaceClipRect(s, &clip);
            }
            for (int i = 0; i < 355; ++i)
            {
                d.hd.occlusion = (i % 3) ? mask : nullptr;
                d.hd.source.x = (i % 2) * 36 * density;
                d.x = (i * 13 + pass) % 823 - 19;
                d.y = (i * 29 + pass) % 141 - 16;
                d.depth = i + 7;
                d.depthOnly = i % 19 == 0;
                d.blocks = a.data();
                executeSprite(d, serial, scale, scale);
                d.blocks = b.data();
                batch.add(d, striped, clip, scale, scale);
            }
            if (pass == 1)
                for (int start = 0; start < h; start += 47)
                    batch.flushRows(scale, scale, start, std::min(h, start + 47));
            else
                batch.flush(scale, scale);
            UNSCOPED_INFO("Ordered bands changed HD colors");
            REQUIRE(!std::memcmp(serial->pixels, striped->pixels, h * serial->pitch));
            UNSCOPED_INFO("Ordered bands changed occlusion");
            REQUIRE(a == b);
        }
    }
}

TEST_CASE("Color accents respect the original sprite mask", "[rendering]")
{
    auto target = surface(64, 64);
    SpriteDraw draw;
    draw.hd.image.reset(SDL_CreateSurface(2, 2, SDL_PIXELFORMAT_ARGB8888), SDL_DestroySurface);
    SDL_FillSurfaceRect(draw.hd.image.get(), nullptr, 0);
    draw.hd.source = { 0, 0, 2, 2 };
    draw.clip = { 0, 0, 32, 32 };
    draw.x = draw.y = 16;
    draw.blockWidth = draw.blockHeight = 64;
    draw.blockScale = 2;
    std::array<int16_t, 4096> blocks{ };
    for (int y = 0; y < 64; ++y) std::fill_n(blocks.begin() + y * 64, 32, 2);
    draw.blocks = blocks.data();
    draw.depth = 1;
    const auto before = blocks;
    EffectAccent light{ 0, 0, 10, 200, 12, 3, 9, 0xffcc44, 9 };
    draw.accent = &light;
    auto paint = [&]
    {
        SDL_FillSurfaceRect(target, nullptr, 0xff000000);
        executeSprite(draw, target, 2, 2);
        return pixel(target, 32, 32);
    };
    auto shown = paint();
    UNSCOPED_INFO("Random-access effect light is repeatable");
    REQUIRE((shown != 0xff000000 && shown == paint()));
    UNSCOPED_INFO("Light stops at foreground depth and never owns it");
    REQUIRE((pixel(target, 31, 32) == 0xff000000 && blocks == before));
    light.motes = 99;
    UNSCOPED_INFO("Invalid optional particle count falls back to the unlit sprite");
    REQUIRE(paint() == 0xff000000);
    light.motes = 12;
    draw.clip.w = 16;
    UNSCOPED_INFO("Light respects the sprite clip");
    REQUIRE(paint() == 0xff000000);
    std::vector<SDL_Vertex> vertices;
    std::vector<int> indices;
    accentGeometry(draw, false, { 0, 0, 32, 32 }, 2, 2, vertices, indices);
    UNSCOPED_INFO("The clipped side is completely behind a wall");
    REQUIRE(indices.empty());
    draw.clip.w = 32;
    for (bool sparks : { false, true })
    {
        accentGeometry(draw, sparks, { 0, 0, 32, 32 }, 2, 2, vertices, indices);
        UNSCOPED_INFO("Missing visible GPU effect geometry");
        REQUIRE(!indices.empty());
        for (const auto& v : vertices)
        {
            UNSCOPED_INFO("Particle geometry crossed the foreground wall");
            REQUIRE((v.position.x >= 32 && v.position.x <= 64 && v.tex_coord.x >= 0 && v.tex_coord.x <= 1));
        }
    }
    light.motes = 33;
    accentGeometry(draw, true, { 0, 0, 32, 32 }, 2, 2, vertices, indices);
    UNSCOPED_INFO("Reject corrupt GPU particle counts");
    REQUIRE(indices.empty());
}

TEST_CASE("Tinting preserves the software fallback", "[rendering]")
{
    // SDL's software renderer supports page textures but lacks the custom
    // alpha blend used to build a fighter's reusable coverage mask.
    auto screen = surface(32, 24), page = surface(64, 48), output = surface(64, 48), expected = surface(64, 48);
    SDL_FillSurfaceRect(page, nullptr, 0xff182432);
    RendererHandle renderer;
    renderer = SDL_CreateSoftwareRenderer(output);
    Presenter p;
    p.bindTarget(screen);
    SpriteDraw actor;
    actor.hd.image.reset(SDL_CreateSurface(8, 8, SDL_PIXELFORMAT_ARGB8888), SDL_DestroySurface);
    SDL_FillSurfaceRect(actor.hd.image.get(), nullptr, 0xffba4411);
    actor.hd.source = { 0, 0, 8, 8 };
    actor.hd.scale = 2;
    actor.clip = { 0, 0, 32, 24 };
    actor.x = 12;
    actor.y = 8;
    actor.mixColor = 0xff122559;
    for (int tint : { 23, 34, 0 })
    {
        actor.mixAlpha = tint;
        SDL_FillSurfaceRect(expected, nullptr, 0xff182432);
        executeSprite(actor, expected, 2, 2);
        p.mapPage(page, { 0, 0, 64, 48 }, nullptr, { }, { }, 1);
        p.sprite(actor, screen);
        UNSCOPED_INFO("Unsupported tint blend must keep the page resident");
        REQUIRE((renderer && p.present(renderer) && p.canStagePage() && SDL_RenderPresent(renderer)));
        UNSCOPED_INFO("Fallback tint must match the reference");
        REQUIRE(pixel(output, 26, 18) == pixel(expected, 26, 18));
    }
    p.shutdown();
}

// Set KYS_TEST_RENDERER to exercise a hardware backend on machines with a display.
void acceleratedEffects(const char* driver)
{
    UNSCOPED_INFO("Video initialization failed");
    REQUIRE(SDL_InitSubSystem(SDL_INIT_VIDEO));

    struct Video
    {
        ~Video() { SDL_QuitSubSystem(SDL_INIT_VIDEO); }
    } video;

    WindowHandle window;
    window = SDL_CreateWindow("KYS effects regression", 128, 96, SDL_WINDOW_HIDDEN);
    RendererHandle renderer;
    renderer = SDL_CreateRenderer(window, driver);
    if (!renderer) throw std::runtime_error(SDL_GetError());
    auto screen = surface(64, 48), page = surface(128, 96), reference = surface(128, 96);
    SDL_FillSurfaceRect(page, nullptr, 0xff182432);
    SDL_FillSurfaceRect(reference, nullptr, 0xff182432);
    Presenter p;
    p.bindTarget(screen);
    std::vector<int16_t> blocks(128 * 96);
    for (int y = 0; y < 96; ++y) std::fill_n(blocks.data() + y * 128 + 40, 24, 10);
    const EffectAccent accent{ 0, 0, 14, 170, 12, 4, 12, 0x87ddff, 1 };
    SpriteDraw s;
    s.x = 32;
    s.y = 24;
    s.depth = 5;
    s.accent = &accent;
    s.hd.image.reset(SDL_CreateSurface(8, 8, SDL_PIXELFORMAT_ARGB8888), SDL_DestroySurface);
    SDL_FillSurfaceRect(s.hd.image.get(), nullptr, 0xffba4411);
    s.hd.source = { 0, 0, 8, 8 };
    s.hd.scale = 2;
    s.clip = { 0, 0, 64, 48 };
    s.blockScale = 2;
    s.blockWidth = 128;
    s.blockHeight = 96;
    s.blocks = blocks.data();
    NightLights lamps;
    lamps.strips.push_back({ { 2, 5, 14, 14 }, 9, 12, 7, 128 });
    const SDL_Rect view{ 0, 0, 64, 48 };
    lamps.paint(reference, view);
    executeSprite(s, reference, 2, 2);
    SpriteDraw actor = s;
    actor.accent = nullptr;
    actor.x = 50;
    actor.mixColor = 0xff122559;
    actor.mixAlpha = 23;
    executeSprite(actor, reference, 2, 2);
    auto verify = [&](SDL_Surface* capture = nullptr)
    {
        SurfaceHandle raw, shot;
        if (!capture) raw = SDL_RenderReadPixels(renderer, nullptr);
        shot = SDL_ConvertSurface(capture ? capture : raw.get(), SDL_PIXELFORMAT_ARGB8888);
        UNSCOPED_INFO("Read accelerated frame");
        REQUIRE((shot && shot->w == 128 && shot->h == 96));
        int maxDiff = 0;
        for (int y = 0; y < 96; ++y)
            for (int x = 0; x < 128; ++x)
            {
                auto a = pixel(reference, x, y), b = pixel(shot, x, y);
                for (int shift : { 0, 8, 16 })
                    maxDiff = std::max(maxDiff, std::abs(int((a >> shift) & 255) - int((b >> shift) & 255)));
            }
        std::cout << SDL_GetRendererName(renderer) << " maximum lighting difference: " << maxDiff << '\n';
        UNSCOPED_INFO("Hardware effects differ from the reference");
        REQUIRE(maxDiff <= 8);
    };
    p.mapPage(page, { 0, 0, 128, 96 }, nullptr, { }, { }, 1, { }, 0, nullptr, &lamps, view);
    p.sprite(s, screen);
    p.sprite(actor, screen);
    SurfaceHandle capture;
    UNSCOPED_INFO("Particle frame fell back to software");
    REQUIRE((p.drawAccelerated(renderer, 128, 96, &capture) && p.canStagePage()));
    verify(capture);
    UNSCOPED_INFO("Replay the composed battle frame");
    REQUIRE(p.repeatFrame(renderer));
    verify();
    // A map with only deferred lighting normally skips the render target.
    // Dissolving to another scene must retain exactly one copy of its lights.
    SDL_FillSurfaceRect(reference, nullptr, 0xff182432);
    lamps.paint(reference, view);
    p.mapPage(page, { 0, 0, 128, 96 }, nullptr, { }, { }, 1, { }, 0, nullptr, &lamps, view);
    UNSCOPED_INFO("Present a lit night map");
    REQUIRE((p.present(renderer) && p.canStagePage()));
    verify();
    UNSCOPED_INFO("Freeze a night map for a transition");
    REQUIRE(p.holdFrame());
    p.mapPage(page, { 0, 0, 128, 96 }, nullptr, { }, { }, 2);
    UNSCOPED_INFO("Present the next scene");
    REQUIRE(p.present(renderer));
    p.blendHeldFrame(renderer, 255);
    verify();
    p.releaseFrame();
    SDL_FillSurfaceRect(reference, nullptr, 0xff182432);
    UNSCOPED_INFO("Drop the old glow on the next scene");
    REQUIRE(p.repeatFrame(renderer));
    verify();
    // A transparent corner cannot exempt the other three texels of the
    // same logical sprite pixel from the foreground's depth test.
    s.hd.image.reset(SDL_CreateSurface(8, 8, SDL_PIXELFORMAT_ARGB8888), SDL_DestroySurface);
    SDL_FillSurfaceRect(s.hd.image.get(), nullptr, 0xffba4411);
    const SDL_Rect corner{ 0, 0, 1, 1 };
    SDL_FillSurfaceRect(s.hd.image.get(), &corner, 0);
    s.alpha = 100;
    blocks[49 * 128 + 65] = 10;
    executeSprite(s, reference, 2, 2);
    p.mapPage(page, { 0, 0, 128, 96 }, nullptr, { }, { }, 2);
    p.sprite(s, screen);
    UNSCOPED_INFO("Present a partially occluded HD effect");
    REQUIRE((p.present(renderer) && p.canStagePage()));
    verify();
    p.blitScaled(page, nullptr, screen, &view, true, 1);
    p.sprite(s, screen);
    UNSCOPED_INFO("Capture an accented sprite over a cached battle background");
    REQUIRE((p.drawAccelerated(renderer, 128, 96, &capture) && !p.canStagePage()));
    verify(capture);

    // The two halves share an opaque diagonal. Filtering each half before
    // composition would show the black background along that diagonal.
    p.stats.begin(renderer);
    p.fill(screen, nullptr, 0);
    for (bool upper : { false, true })
    {
        SpriteDraw tile;
        tile.clip = view;
        tile.hd.image.reset(SDL_CreateSurface(100, 80, SDL_PIXELFORMAT_ARGB8888), SDL_DestroySurface);
        tile.hd.source = { 0, 0, 100, 80 };
        tile.hd.scale = 2;
        for (int y = 0; y < 80; ++y)
        {
            const SDL_Rect row{ upper ? y : 0, y, upper ? 100 - y : y, 1 };
            SDL_FillSurfaceRect(tile.hd.image.get(), &row, 0xff182432);
        }
        p.sprite(tile, screen, { 50, 40 });
    }
    p.finishWorldTiles({ 100, 80 });
    const SDL_Rect label{ 7, 9, 5, 3 }, pixels{ 14, 18, 10, 6 };
    p.fill(screen, &label, 0xffcc7722);
    SDL_FillSurfaceRect(reference, nullptr, 0xff182432);
    SDL_FillSurfaceRect(reference, &pixels, 0xffcc7722);
    UNSCOPED_INFO("Capture a scaled world with a full-resolution label");
    REQUIRE((p.drawAccelerated(renderer, 128, 96, &capture)));
    UNSCOPED_INFO("The two terrain sprites share one atlas submission");
    REQUIRE((p.stats.quads == 2 && (!p.stats.hardware() || p.stats.batches == 1)));
    verify(capture);
    p.stats.begin(renderer);
    p.rectangle(view, 0xff182432, 0, 100, false);
    p.fill(screen, &label, 0xffcc7722);
    UNSCOPED_INFO("UI needs no cached background upload");
    REQUIRE((p.drawAccelerated(renderer, 128, 96, &capture)
        && p.stats.hardware() == (std::string_view(driver) != SDL_SOFTWARE_RENDERER) && p.stats.path == "layers"
        && !p.stats.uploadBytes && p.stats.readbackBytes == 128 * 96 * 4));
    verify(capture);
    p.shutdown();
}

TEST_CASE("Local artwork packs override matching records only", "[rendering]")
{
    namespace fs = std::filesystem;
    dragon_test::Scratch scratch;
    const auto& root = scratch.dir;

    fs::create_directories(root / "art/test");
    fs::create_directory(root / "scene");
    const std::vector<uint8_t> bytes{ 1, 2, 3 };
    const std::vector<int> ends{ 1, 2, 3 };
    const auto crc = SDL_crc32(0, bytes.data() + 1, 1);
    std::ofstream(root / "pack.json") << R"({"version":1,"logicalTile":[36,18],"banks":{"scene":2}})";
    std::ofstream(root / "scene/index.json")
        << R"({"version":1,"bank":"scene","sprites":[{"id":1,"x":0,"y":0,"scale":2,"image":"art/test/base.png","source":)"
        << crc << R"(},{"id":2,"x":0,"y":0,"scale":2,"image":"art/test/other.png","source":0}]})";
    auto base = surface(2, 2);
    SDL_FillSurfaceRect(base, nullptr, 0xff804020);
    UNSCOPED_INFO("Write the base fixture");
    REQUIRE(IMG_SavePNG(base, (root / "art/test/base.png").string().c_str()));
    auto variant = surface(4, 2);
    SDL_FillSurfaceRect(variant, nullptr, 0xff555555);
    SDL_Rect right{ 2, 0, 2, 2 };
    SDL_FillSurfaceRect(variant, &right, 0xff20aa60);
    UNSCOPED_INFO("Write the alternate fixture");
    REQUIRE(IMG_SavePNG(variant, (root / "art/test/choice.png").string().c_str()));

    HdPack pack;
    pack.open("", root.string());
    SpriteGroup group(3);
    pack.bind("scene", ends, bytes, group);
    UNSCOPED_INFO("Check the original bank and record CRC before replacing");
    REQUIRE((group[1].hd && !group[2].hd));
    std::vector<uint8_t> compact{ 0, 0, 0, 0, 'K', 'H', 'D', '1', 0, 0, 0, 0 };
    std::memcpy(compact.data() + 8, &crc, sizeof(crc));
    const std::vector<int> compactEnds{ 0, 12, 12 };
    auto packed = decodeSprites(compactEnds, compact, nullptr);
    pack.bind("scene", compactEnds, compact, packed);
    UNSCOPED_INFO("A compact archive binds the verified HD picture without a classic surface");
    REQUIRE((!packed[1].surface && packed[1].hd && pack.sample(packed[1]).image));
    compact[8] ^= 1;
    SpriteGroup stale(3);
    pack.bind("scene", compactEnds, compact, stale);
    UNSCOPED_INFO("A compact archive still checks the source signature");
    REQUIRE(!stale[1].hd);
    HdTileset sheet;
    sheet.id = 1;
    sheet.layer = scene::Building;
    sheet.cols = 2;
    sheet.rows = 1;
    sheet.art = *group[1].hd;
    sheet.art.image = "art/test/choice.png";
    sheet.art.width = 4;
    sheet.art.height = 2;
    HdRule rule;
    rule.match = { { 1, scene::Building }, { 1, scene::Ground, -1, 0 } };
    rule.phaseX = true;
    sheet.rules.push_back(rule);
    int16_t tiles[6][64][64]{ };
    tiles[1][1][1] = tiles[0][0][1] = 2;
    TerrainCache cache;
    cache.configure(8, 8, 2);
    pack.setDensity(cache.density);
    auto* ground = cache.ground();
    std::array<uint8_t, 768> palette{ };
    auto run = [&](DrawLayer layer)
    {
        cache.begin(false);
        cache.add({ &group[1], 2, 18, 12, false, true, layer });
        cache.selectTiles(std::span{ &sheet, 1 }, group, tiles, 2, 0, MapKind::Scene);
        cache.finish();
        const auto src = cache.render(pack, MapKind::Scene, palette.data(), { 0, 16, 8, 8 }, { 2, 0 });
        return pixel(ground, src.x + 4, src.y + 4);
    };
    cache.begin(false);
    cache.add({ &group[1], 2, 18, 12, false, true, DrawLayer::Building });
    cache.finish();
    const auto view = cache.render(pack, MapKind::Scene, palette.data(), { 0, 16, 8, 8 }, { 2, 0 }, nullptr, true);
    const auto offset = (view.y + 4) * ground->w + view.x + 4;
    UNSCOPED_INFO("GPU terrain needs only the exact depth grid");
    REQUIRE((!ground->pixels && cache.depth()[offset] == 12));
    cache.ensureColor();
    UNSCOPED_INFO("Software fallback reuses the resolved tiles");
    REQUIRE((pixel(ground, view.x + 4, view.y + 4) == 0xff804020 && cache.depth()[offset] == 12));
    UNSCOPED_INFO("Use the connected picture on the correct layer");
    REQUIRE(run(DrawLayer::Building) == 0xff20aa60);
    cache.begin(false);
    cache.add({ &group[1], 2, 18, 12, false, true, DrawLayer::Building });
    cache.addEvent(4, 2, 18, 15);
    cache.selectTiles(std::span{ &sheet, 1 }, group, tiles, 2, 0, MapKind::Scene);
    cache.finish();
    const auto layout = cache.layoutRevision();
    scene::EventTable objects{ };
    auto eventFrame = [&](int word)
    {
        objects[4][scene::EventPicture] = int16_t(word);
        cache.updateEvents(group, objects);
        const auto src = cache.render(pack, MapKind::Scene, palette.data(), { 0, 16, 8, 8 }, { 2, 0 });
        return pixel(ground, src.x + 4, src.y + 4);
    };
    UNSCOPED_INFO("Hidden event leaves the connected base visible");
    REQUIRE(eventFrame(0) == 0xff20aa60);
    UNSCOPED_INFO("Appearing event keeps its diagonal layer");
    REQUIRE(eventFrame(2) == 0xff804020);
    const auto frame = cache.revision();
    UNSCOPED_INFO("Same picture needs no animation rebuild");
    REQUIRE((eventFrame(3) == 0xff804020 && frame == cache.revision()));
    UNSCOPED_INFO("Hidden event restores the connected picture");
    REQUIRE((eventFrame(-1) == 0xff20aa60 && frame != cache.revision()));
    UNSCOPED_INFO("Invalid frame leaves terrain intact");
    REQUIRE((eventFrame(30000) == 0xff20aa60 && layout == cache.layoutRevision()));
    UNSCOPED_INFO("Dynamic events do not inherit a scenery replacement");
    REQUIRE(run(DrawLayer::Event) == 0xff804020);
    UNSCOPED_INFO("Mounted artwork must retain its own sprite");
    REQUIRE(run(DrawLayer::Mounted) == 0xff804020);
    sheet.layer = scene::Ground;
    tiles[scene::Ground][1][1] = 2;
    UNSCOPED_INFO("A connected floor replacement must skip raised ground");
    REQUIRE((run(DrawLayer::Ground) == 0xff20aa60 && run(DrawLayer::RaisedGround) == 0xff804020));
    sheet.layer = scene::Building;
    tiles[4][0][1] = 1;
    UNSCOPED_INFO("Ignore elevated neighbors");
    REQUIRE(run(DrawLayer::Building) == 0xff804020);
    tiles[4][0][1] = 0;
    sheet.rules[0].row = 1;
    UNSCOPED_INFO("Invalid atlas region falls back to base");
    REQUIRE(run(DrawLayer::Building) == 0xff804020);
    sheet.rules[0].row = 0;
    sheet.art.image = "art/test/missing.png";
    UNSCOPED_INFO("Missing optional page falls back to base");
    REQUIRE(run(DrawLayer::Building) == 0xff804020);

    // Two roots may store a different PNG at the same relative path.
    const auto overlay = root / "fighters";
    fs::create_directories(overlay / "fight/8");
    fs::create_directories(overlay / "art/test");
    fs::create_directories(overlay / "battle");
    fs::create_directories(overlay / "eft");
    std::ofstream(overlay / "pack.json")
        << R"({"version":1,"logicalTile":[36,18],"banks":{"fight/8":1,"battle":1,"eft":1}})";
    for (std::string bank : { "fight/8", "battle", "eft" })
        std::ofstream(overlay / bank / "index.json")
            << R"({"version":1,"bank":")" << bank
            << R"(","sprites":[{"id":1,"x":0,"y":0,"scale":2,"image":"art/test/base.png","packIndex":55,)"
               R"("fighters":{"feng-qingyang":{"x":7,"y":12,"scale":2,"image":"art/test/sword.png","feet":[[1,2]],"packIndex":55}},)"
               R"("source":)"
            << crc << "}]}";
    SDL_FillSurfaceRect(base, nullptr, 0xff123456);
    UNSCOPED_INFO("Write overlay page");
    REQUIRE(IMG_SavePNG(base, (overlay / "art/test/base.png").string().c_str()));
    SDL_FillSurfaceRect(base, nullptr, 0xffabcdef);
    UNSCOPED_INFO("Write alternate fighter page");
    REQUIRE(IMG_SavePNG(base, (overlay / "art/test/sword.png").string().c_str()));
    SDL_FillSurfaceRect(base, nullptr, 0xff123456);
    HdPack layers;
    layers.open("", root.string(), { overlay.string(), overlay.string(), CombatArtwork::VfxExtras::Required }, 2, 3);
    SpriteGroup scene(3), fight(3), battle(3), vfx(3);
    layers.bind("scene", ends, bytes, scene);
    layers.bind("fight/8", ends, bytes, fight);
    layers.bind("battle", ends, bytes, battle);
    layers.bind("eft", ends, bytes, vfx);
    UNSCOPED_INFO("Fighter WMP pack cannot overwrite scenery below the stance range");
    REQUIRE(!battle[1].hd);
    auto plain = layers.sample(scene[1]), actor = layers.sample(fight[1]), flash = layers.sample(vfx[1]);
    UNSCOPED_INFO("The loader owns the art root and isolates overlay and base cache paths");
    REQUIRE((plain.image && actor.image && flash.image && pixel(plain.image.get(), 0, 0) == 0xff804020
        && pixel(actor.image.get(), 0, 0) == 0xff123456 && pixel(flash.image.get(), 0, 0) == 0xff123456));
    SpriteGroup changed(3);
    layers.bind("fight/8", ends, { 1, 9, 3 }, changed);
    UNSCOPED_INFO("Stale fighter CRC preserves a mod's original action");
    REQUIRE(!changed[1].hd);

    std::ofstream(overlay / "pack.json") << R"({"version":1,"logicalTile":[36,18],"banks":{"battle":1}})";
    HdPack standing;
    standing.open((root / "no-base").string() + "/", std::nullopt, { overlay.string() }, 1, 2);
    SpriteGroup idle(3);
    standing.bind("battle", ends, bytes, idle);
    UNSCOPED_INFO("WMP stances can be mounted independently");
    REQUIRE((standing.enabled() && !standing.hasBase() && idle[1].hd));
    BattleActorImage feng{ };
    feng.actor.rnum = feng.role.HeadNum = 140;
    feng.role.AmiFrameNum[2] = 10;
    std::memcpy(feng.role.Name, "\xad\xb7\xb2\x4d\xb4\xad\0\0\0", sizeof feng.role.Name);
    const auto sword = mods::dragonFighterVariant(feng);
    UNSCOPED_INFO("Recognize the original R140 snapshot");
    REQUIRE(sword == "feng-qingyang");
    for (auto& byte : feng.role.Name)
    {
        byte ^= 1;
        UNSCOPED_INFO("Check all ten name bytes");
        REQUIRE(mods::dragonFighterVariant(feng).empty());
        byte ^= 1;
    }
    auto other = feng;
    other.actor.rnum = 111;
    UNSCOPED_INFO("Never give R111 the R140 sword");
    REQUIRE(mods::dragonFighterVariant(other).empty());
    other = feng;
    other.role.HeadNum = 111;
    UNSCOPED_INFO("Respect a mod's changed head");
    REQUIRE(mods::dragonFighterVariant(other).empty());
    other = feng;
    other.role.AmiFrameNum[2] = 9;
    UNSCOPED_INFO("Respect a mod's changed action length");
    REQUIRE(mods::dragonFighterVariant(other).empty());
    auto verifySword = [&](HdPack& hd, const CachedSprite& sprite)
    {
        const auto* pose = sprite.hd->fighter(sword);
        UNSCOPED_INFO("The sword inherits the CRC and has its own foot contacts");
        REQUIRE((pose && pose->source == crc && pose->id == 1 && pose->feet && pose->feet->size() == 1));
        auto sample = hd.sample(*pose);
        UNSCOPED_INFO("Use the fighter pack's own root and alternate pivot");
        REQUIRE((sample.image && sample.x == 7 && sample.y == 12 && pixel(sample.image.get(), 0, 0) == 0xffabcdef));
        UNSCOPED_INFO("Drawing the sword must leave the shared polearm intact");
        REQUIRE((!sprite.hd->fighter({ }) && pixel(hd.sample(sprite).image.get(), 0, 0) == 0xff123456));
    };
    verifySword(layers, fight[1]);
    verifySword(standing, idle[1]);
    const auto mod = root.string() + "/";
    HdPack installed;
    installed.open(mod, std::nullopt, { }, 1, 2);
    SpriteGroup installedIdle(3), noEffects(3);
    installed.bind("battle", ends, bytes, installedIdle);
    installed.bind("eft", ends, bytes, noEffects);
    UNSCOPED_INFO("Auto-discover installed stances independently of EFT");
    REQUIRE((installedIdle[1].hd && !noEffects[1].hd));
    verifySword(installed, installedIdle[1]);
    bool rejected = false;
    try
    {
        HdPack invalid;
        invalid.open("", root.string(), { overlay.string() }, 2, 3);
    } catch (const std::runtime_error&) { rejected = true; }
    UNSCOPED_INFO("An unrelated WMP tile does not constitute a fighter pack");
    REQUIRE(rejected);
    HdPack unrelated;
    unrelated.open(mod, std::nullopt, { }, 2, 3);
    UNSCOPED_INFO("Ignore an unrelated optional WMP pack");
    REQUIRE(!unrelated.enabled());
    std::ofstream(overlay / "pack.json")
        << R"({"version":1,"logicalTile":[36,18],"banks":{"fight/8":1,"battle":1,"eft":1}})";
    HdPack automaticCast;
    automaticCast.open(mod, std::nullopt);
    SpriteGroup installedFight(3), noEft(3);
    automaticCast.bind("fight/8", ends, bytes, installedFight);
    automaticCast.bind("eft", ends, bytes, noEft);
    UNSCOPED_INFO("Only fighter banks are mounted from the installed cast");
    REQUIRE((installedFight[1].hd && !noEft[1].hd));
    verifySword(automaticCast, installedFight[1]);
    HdPack classicCast;
    classicCast.open(mod, std::string{ });
    UNSCOPED_INFO("Classic mode bypasses the installed cast");
    REQUIRE(!classicCast.enabled());

    const auto portraits = root / "portraits";
    fs::create_directories(portraits / "head");
    fs::create_directories(portraits / "art/test");
    std::ofstream(portraits / "pack.json") << R"({"version":1,"logicalTile":[36,18],"banks":{"head":1}})";
    std::ofstream(portraits / "head/index.json")
        << R"({"version":1,"bank":"head","sprites":[{"id":1,"x":0,"y":1,"scale":2,"width":2,"height":2,)"
           R"("image":"art/test/base.png","portraits":{"ninja":"art/test/face.png","large":"art/test/large.png",)"
           R"("missing":"art/test/missing.png","escape":"art/test/../../../art/test/base.png"},"source":)"
        << crc << "}]}";
    UNSCOPED_INFO("Write portrait");
    REQUIRE(IMG_SavePNG(base, (portraits / "art/test/base.png").string().c_str()));
    UNSCOPED_INFO("Write oversized portrait");
    REQUIRE(IMG_SavePNG(variant, (portraits / "art/test/large.png").string().c_str()));
    SDL_FillSurfaceRect(base, nullptr, 0xff765432);
    UNSCOPED_INFO("Write named portrait");
    REQUIRE(IMG_SavePNG(base, (portraits / "art/test/face.png").string().c_str()));
    auto verifyFaces = [&](HdPack& hd)
    {
        hd.setDensity(2);
        SpriteGroup heads(3);
        hd.bind("head", ends, bytes, heads);
        UNSCOPED_INFO("Attach a head bank by its original index");
        REQUIRE((heads[1].hd && !heads[0].hd));
        auto original = hd.sample(heads[1]);
        auto face = hd.sample(*heads[1].hd, 0, 0, false, "ninja");
        UNSCOPED_INFO("A role variant shares the numbered geometry but has its own artwork");
        REQUIRE((original.image && face.image && pixel(original.image.get(), 0, 0) == 0xff123456
            && pixel(face.image.get(), 0, 0) == 0xff765432 && face.scale == 2 && face.y == 1));
        for (auto key : { "unknown", "missing", "escape", "large" })
        {
            UNSCOPED_INFO("Refuse an invalid portrait and leave fallback to the caller");
            REQUIRE(!hd.sample(*heads[1].hd, 0, 0, false, key).image);
        }
        SpriteGroup stale(3);
        hd.bind("head", ends, { 1, 9, 3 }, stale);
        UNSCOPED_INFO("A changed hdgrp record disables its numbered and alternate faces together");
        REQUIRE(!stale[1].hd);
    };
    HdPack automatic;
    automatic.open(mod, std::nullopt);
    UNSCOPED_INFO("Auto-mount a standalone portrait directory");
    REQUIRE((automatic.enabled() && !automatic.hasBase()));
    verifyFaces(automatic);
    HdPack explicitBase;
    explicitBase.open(mod, root.string());
    SpriteGroup noHeads(3), noCast(3);
    explicitBase.bind("head", ends, bytes, noHeads);
    explicitBase.bind("fight/8", ends, bytes, noCast);
    UNSCOPED_INFO("Explicit HD selection suppresses automatic portrait and fighter discovery");
    REQUIRE((!noHeads[1].hd && !noCast[1].hd));
    CombatArtwork selection;
    selection.portraits = portraits.string();
    HdPack explicitFaces;
    explicitFaces.open(mod, root.string(), selection);
    verifyFaces(explicitFaces);
    rejected = false;
    try
    {
        selection.validate(std::string{ });
    } catch (const std::runtime_error&) { rejected = true; }
    UNSCOPED_INFO("Classic mode must reject explicit portrait art");
    REQUIRE(rejected);
    rejected = false;
    selection.portraits = root.string();
    try
    {
        HdPack wrongBank;
        wrongBank.open(mod, std::nullopt, selection);
    } catch (const std::runtime_error&) { rejected = true; }
    UNSCOPED_INFO("An explicit portrait pack needs a head bank");
    REQUIRE(rejected);

    // Auto-mount <mod>/fighters and <mod>/vfx by default, matching portraits.
    const auto autoFighters = root / "fighters", autoVfx = root / "vfx";
    fs::create_directories(autoFighters / "fight/8");
    fs::create_directories(autoFighters / "art/test");
    fs::create_directories(autoVfx / "eft");
    fs::create_directories(autoVfx / "art/test");
    std::ofstream(autoFighters / "pack.json") << R"({"version":1,"logicalTile":[36,18],"banks":{"fight/8":1}})";
    std::ofstream(autoFighters / "fight/8/index.json")
        << R"({"version":1,"bank":"fight/8","sprites":[{"id":1,"x":0,"y":0,"scale":2,"image":"art/test/base.png","source":)"
        << crc << "}]}";
    std::ofstream(autoVfx / "pack.json") << R"({"version":1,"logicalTile":[36,18],"banks":{"eft":1}})";
    std::ofstream(autoVfx / "eft/index.json")
        << R"({"version":1,"bank":"eft","sprites":[{"id":1,"x":0,"y":0,"scale":2,"image":"art/test/base.png","source":)"
        << crc << "}]}";
    UNSCOPED_INFO("Write fighter png");
    REQUIRE(IMG_SavePNG(base, (autoFighters / "art/test/base.png").string().c_str()));
    UNSCOPED_INFO("Write vfx png");
    REQUIRE(IMG_SavePNG(base, (autoVfx / "art/test/base.png").string().c_str()));
    HdPack autoCombat;
    autoCombat.open(mod, std::nullopt);
    SpriteGroup autoF(3), autoE(3);
    autoCombat.bind("fight/8", ends, bytes, autoF);
    autoCombat.bind("eft", ends, bytes, autoE);
    UNSCOPED_INFO("Auto-mount <mod>/fighters and <mod>/vfx by default");
    REQUIRE((autoF[1].hd && autoE[1].hd));
    CombatArtwork suppressed;
    suppressed.noFighters = true;
    suppressed.noVfx = true;
    HdPack noCombat;
    noCombat.open(mod, std::nullopt, suppressed);
    SpriteGroup noF(3), noE(3);
    noCombat.bind("fight/8", ends, bytes, noF);
    noCombat.bind("eft", ends, bytes, noE);
    UNSCOPED_INFO("--no-fighters and --no-vfx suppress automatic combat packs");
    REQUIRE((!noF[1].hd && !noE[1].hd));

    // Combined base pack: --no-fighters/--no-vfx suppress combat banks & fighter stances while keeping terrain.
    const auto combined = root / "combined";
    fs::create_directories(combined / "battle");
    fs::create_directories(combined / "fight/8");
    fs::create_directories(combined / "eft");
    fs::create_directories(combined / "art/test");
    std::ofstream(combined / "pack.json")
        << R"({"version":1,"logicalTile":[36,18],"banks":{"battle":2,"fight/8":1,"eft":1}})";
    std::ofstream(combined / "battle/index.json")
        << R"({"version":1,"bank":"battle","sprites":[{"id":0,"x":0,"y":0,"scale":2,"image":"art/test/base.png","source":)"
        << crc << R"(},{"id":1,"x":0,"y":0,"scale":2,"image":"art/test/base.png","source":)" << crc << "}]}";
    std::ofstream(combined / "fight/8/index.json")
        << R"({"version":1,"bank":"fight/8","sprites":[{"id":1,"x":0,"y":0,"scale":2,"image":"art/test/base.png","source":)"
        << crc << "}]}";
    std::ofstream(combined / "eft/index.json")
        << R"({"version":1,"bank":"eft","sprites":[{"id":1,"x":0,"y":0,"scale":2,"image":"art/test/base.png","source":)"
        << crc << "}]}";
    UNSCOPED_INFO("Write combined png");
    REQUIRE(IMG_SavePNG(base, (combined / "art/test/base.png").string().c_str()));
    HdPack filteredBase;
    filteredBase.open(mod, combined.string(), suppressed, 1, 2);
    SpriteGroup baseBattle(3), baseF(3), baseE(3);
    const std::vector<int> twoEnds{ 1, 2, 3 };
    const std::vector<uint8_t> twoBytes{ 2, 2, 3 };
    filteredBase.bind("battle", twoEnds, twoBytes, baseBattle);
    filteredBase.bind("fight/8", ends, bytes, baseF);
    filteredBase.bind("eft", ends, bytes, baseE);
    UNSCOPED_INFO("--no-fighters and --no-vfx disable combat categories in combined base packs while keeping terrain");
    REQUIRE((baseBattle[0].hd && !baseBattle[1].hd && !baseF[1].hd && !baseE[1].hd));
    suppressed.extras = CombatArtwork::VfxExtras::Required;
    rejected = false;
    try
    {
        suppressed.validate(std::nullopt);
    } catch (const std::runtime_error&) { rejected = true; }
    UNSCOPED_INFO("--no-vfx cannot be combined with --vfx-extras");
    REQUIRE(rejected);

    // Separate <mod>/fighters and <mod>/vfx override matching records in a combined <mod>/hd pack.
    const auto combinedMod = root / "combined-mod";
    fs::create_directories(combinedMod / "hd/fight/8");
    fs::create_directories(combinedMod / "hd/eft");
    fs::create_directories(combinedMod / "hd/art/test");
    fs::create_directories(combinedMod / "fighters/fight/8");
    fs::create_directories(combinedMod / "fighters/art/test");
    fs::create_directories(combinedMod / "vfx/eft");
    fs::create_directories(combinedMod / "vfx/art/test");
    std::ofstream(combinedMod / "hd/pack.json")
        << R"({"version":1,"logicalTile":[36,18],"banks":{"fight/8":1,"eft":1}})";
    std::ofstream(combinedMod / "hd/fight/8/index.json")
        << R"({"version":1,"bank":"fight/8","sprites":[{"id":1,"x":0,"y":0,"scale":2,"image":"art/test/base.png","source":)"
        << crc << "}]}";
    std::ofstream(combinedMod / "hd/eft/index.json")
        << R"({"version":1,"bank":"eft","sprites":[{"id":1,"x":0,"y":0,"scale":2,"image":"art/test/base.png","source":)"
        << crc << "}]}";
    std::ofstream(combinedMod / "fighters/pack.json") << R"({"version":1,"logicalTile":[36,18],"banks":{"fight/8":1}})";
    std::ofstream(combinedMod / "fighters/fight/8/index.json")
        << R"({"version":1,"bank":"fight/8","sprites":[{"id":1,"x":0,"y":0,"scale":2,"image":"art/test/over.png","source":)"
        << crc << "}]}";
    std::ofstream(combinedMod / "vfx/pack.json") << R"({"version":1,"logicalTile":[36,18],"banks":{"eft":1}})";
    std::ofstream(combinedMod / "vfx/eft/index.json")
        << R"({"version":1,"bank":"eft","sprites":[{"id":1,"x":0,"y":0,"scale":2,"image":"art/test/over.png","source":)"
        << crc << "}]}";
    UNSCOPED_INFO("Write combined base png");
    REQUIRE(IMG_SavePNG(base, (combinedMod / "hd/art/test/base.png").string().c_str()));
    SDL_FillSurfaceRect(base, nullptr, 0xff112233);
    UNSCOPED_INFO("Write fighter override png");
    REQUIRE(IMG_SavePNG(base, (combinedMod / "fighters/art/test/over.png").string().c_str()));
    UNSCOPED_INFO("Write vfx override png");
    REQUIRE(IMG_SavePNG(base, (combinedMod / "vfx/art/test/over.png").string().c_str()));
    HdPack prec;
    prec.open(combinedMod.string() + "/", std::nullopt);
    SpriteGroup pf(3), pe(3);
    prec.bind("fight/8", ends, bytes, pf);
    prec.bind("eft", ends, bytes, pe);
    auto pfs = prec.sample(pf[1]), pes = prec.sample(pe[1]);
    UNSCOPED_INFO("Installed <mod>/fighters and <mod>/vfx override matching records in a combined <mod>/hd pack");
    REQUIRE((pfs.image && pes.image && pixel(pfs.image.get(), 0, 0) == 0xff112233
        && pixel(pes.image.get(), 0, 0) == 0xff112233));
}

TEST_CASE("Dragon hidden weapons select the matching throw", "[rendering]")
{
    TRole role{ };
    role.HeadNum = 93;
    role.AmiFrameNum[1] = 10;
    role.Magic[0] = 11;
    const auto& mod = mods::dragon();
    UNSCOPED_INFO("Black blood needle uses the island ninja throw");
    REQUIRE((mod.hiddenWeaponAnimation(497, role, 35) == 1 && mod.hiddenWeaponAnimation(515, role, 35) == 1));
    UNSCOPED_INFO("Other owners and weapons retain their own animations");
    REQUIRE((mod.hiddenWeaponAnimation(93, role, 35) == 0 && mod.hiddenWeaponAnimation(497, role, 36) == 0));
    role.AmiFrameNum[0] = 3;
    UNSCOPED_INFO("Never override an authored utility action");
    REQUIRE(mod.hiddenWeaponAnimation(497, role, 35) == 0);
    role.AmiFrameNum[0] = 0;
    role.AmiFrameNum[1] = 8;
    UNSCOPED_INFO("Leave other R layouts alone");
    REQUIRE(mod.hiddenWeaponAnimation(497, role, 35) == 0);
}

// Optional integration test for the locally supplied Dragon archives.
TEST_CASE("Dragon battle sprites use their registered foot pivots", "[.][rendering][integration]")
{
    const auto path = std::filesystem::path(dragon_test::requireGame(dragon_test::gameDirectory()));
    std::vector<int> ends;
    std::vector<uint8_t> bytes;
    UNSCOPED_INFO("Need Dragon battle pictures");
    REQUIRE(loadIdxGrp((path / "resource/wdx").string(), (path / "resource/wmp").string(), ends, bytes) > 0);
    constexpr int first = 2553, limit = 3501;
    SpriteGroup idle(ends.size());
    mods::alignDragonFighters("battle", ends, bytes, idle, first, limit);
    UNSCOPED_INFO("Only the four registered WMP fighter ranges should move");
    REQUIRE((std::count_if(idle.begin(), idle.end(),
                 [](const auto& s)
                 {
                     return s.anchorY != 0;
                 })
        == 16));
    for (int head : { 93, 217, 218, 219 })
    {
        auto file = (path / "fight" / (head == 93 ? "fight093" : "fight" + std::to_string(head))).string();
        UNSCOPED_INFO("Need Dragon fight pictures");
        REQUIRE(loadIdxGrp(file + ".idx", file + ".grp", ends, bytes) > 0);
        const auto bank = "fight/" + std::to_string(head);
        SpriteGroup fight(ends.size());
        mods::alignDragonFighters(bank, ends, bytes, fight, first, limit);
        for (size_t i = 0; i < ends.size(); ++i)
        {
            const auto* img = bytes.data() + (i ? ends[i - 1] : 0);
            int16_t size[2];
            std::memcpy(size, img, sizeof(size));
            UNSCOPED_INFO("Missing or invalid Dragon foot pivot");
            REQUIRE((fight[i].anchorX > 0 && fight[i].anchorX <= size[0] && fight[i].anchorY > 0
                && fight[i].anchorY <= size[1]));
        }
        for (int face = 0; face < 4; ++face)
        {
            const auto& a = idle.at(first + head * 4 + face);
            const auto& b = fight.at(face * ends.size() / 4);
            UNSCOPED_INFO("WMP and first fight pose disagree");
            REQUIRE((a.anchorX == b.anchorX && a.anchorY == b.anchorY));
        }
        bytes.at(4) ^= 1;
        SpriteGroup changed(ends.size());
        mods::alignDragonFighters(bank, ends, bytes, changed, first, limit);
        UNSCOPED_INFO("A changed legacy pivot must disable only that picture's correction");
        REQUIRE((!changed[0].anchorX && !changed[0].anchorY && changed[1].anchorX == fight[1].anchorX));
    }
    UNSCOPED_INFO("Swordsman stance needs a one-based RLE ground point");
    REQUIRE((idle[first + 4 * 217 + 1].anchorX == 27 && idle[first + 4 * 217 + 1].anchorY == 53));
}

TEST_CASE("Travel cameras follow map movement", "[rendering]")
{
    for (bool hd : { false, true })
    {
        const auto initial = defaultWorldZoom(hd);
        UNSCOPED_INFO("Only HD starts at Standard");
        REQUIRE((initial == (hd ? WorldZoom::Standard : WorldZoom::Wide)));
        UNSCOPED_INFO("World zoom advances one preset and stops at either end");
        REQUIRE((adjustWorldZoom(WorldZoom::Wide, -1, initial) == WorldZoom::Wide
            && adjustWorldZoom(WorldZoom::Wide, 1, initial) == WorldZoom::Standard
            && adjustWorldZoom(WorldZoom::Standard, 1, initial) == WorldZoom::Close
            && adjustWorldZoom(WorldZoom::Close, 1, initial) == WorldZoom::Close));
        for (auto zoom : { WorldZoom::Wide, WorldZoom::Standard, WorldZoom::Close })
        {
            UNSCOPED_INFO("Reset restores the default for the loaded artwork");
            REQUIRE(adjustWorldZoom(zoom, 0, initial) == initial);
        }
    }
    for (auto zoom : { WorldZoom::Wide, WorldZoom::Standard, WorldZoom::Close })
    {
        WorldView view(zoom, 400, 225);
        const int w = zoom == WorldZoom::Wide ? 800 : zoom == WorldZoom::Standard ? 640 : 512;
        UNSCOPED_INFO("World view changes independently of output resolution");
        REQUIRE((view.width == w && view.height * 16 == w * 9));
        for (TPosition pan : { TPosition{ }, TPosition{ -11, 5 }, TPosition{ 14, -7 } })
            for (int i = -12; i <= 12; ++i)
                for (int j = -12; j <= 12; ++j)
                {
                    auto p = view.onScreen({ 401 + (j - i) * 18 + pan.x, 218 + (i + j) * 9 + pan.y });
                    auto tile = view.tileAt(float(p.x), float(p.y), pan, 235, 358);
                    UNSCOPED_INFO("Panning must preserve world picks in all quadrants");
                    REQUIRE((tile.x == 235 + i && tile.y == 358 + j));
                }
        for (int sx : { -1, 1 })
            for (int sy : { -1, 1 })
                for (float offset : { -.125f, .125f })
                {
                    // Just inside and outside each sloping edge, with a pan
                    // and a tile above the player on both map axes.
                    const TPosition pan{ -11, 5 };
                    const float dx = 1 + pan.x + 18 + sx * 9;
                    const float dy = -7 + pan.y - 45 + sy * (4.5f + offset);
                    const auto tile = view.tileAt(400 + dx * 800 / w, 225 + dy * 450 / view.height, pan, 235, 358);
                    const int step = offset > 0 ? sy : 0;
                    UNSCOPED_INFO("All zoom levels must switch world tiles at the painted edge");
                    REQUIRE((tile.x == 232 + (sx != sy ? step : 0) && tile.y == 356 + (sx == sy ? step : 0)));
                }
    }
    {
        int16_t height[64][64]{ };
        const TPosition pan{ 5, -3 };
        const auto pick = [&](float dx, float dy)
        {
            return sceneTileAt(401 + pan.x + dx, 218 + pan.y + dy, { 400, 225 }, pan, 32, 32, height);
        };
        for (int sx : { -1, 1 })
            for (int sy : { -1, 1 })
                for (float offset : { -.125f, .125f })
                {
                    const auto tile = pick(sx * 9, sy * (4.5f + offset));
                    const int step = offset > 0 ? sy : 0;
                    UNSCOPED_INFO("Scene picking must cross either negative edge without an extra tile of travel");
                    REQUIRE((tile.x == 32 + (sx != sy ? step : 0) && tile.y == 32 + (sx == sy ? step : 0)));
                }
        height[33][33] = 18;
        auto tile = pick(0, 0);
        UNSCOPED_INFO("A raised floor covers the lower tile behind it");
        REQUIRE((tile.x == 33 && tile.y == 33));
        height[32][32] = 27;
        tile = pick(-18, 9);
        UNSCOPED_INFO("Standing on stairs must not lift the pointer over flat ground");
        REQUIRE((tile.x == 33 && tile.y == 32));
        tile = pick(0, -27);
        UNSCOPED_INFO("Pick the elevated floor at the player's feet");
        REQUIRE((tile.x == 32 && tile.y == 32));
        tile = pick(0, -36);
        UNSCOPED_INFO("An exact upper vertex belongs to the nearer floor");
        REQUIRE((tile.x == 32 && tile.y == 32));
        UNSCOPED_INFO("Points beyond the scene must stay outside the map");
        REQUIRE(pick(0, -640).x < 0);
    }
    // One step of jitter at a turn should not discard a page that
    // covers the complete walk. Exercise both directions and axes.
    for (int sign : { -1, 1 })
        for (bool horizontal : { false, true })
        {
            PageTurns turns;
            const auto step = [&](int i)
            {
                return horizontal ? turns.step(20 + i * sign, 33, 6) : turns.step(33, 20 + i * sign, 6);
            };
            step(0);
            for (int i = 1; i <= 11; ++i) step(i);
            const auto entry = step(9);    // two steps before the next presentation
            UNSCOPED_INFO("The initial turn keeps an extra step beyond the first leg");
            REQUIRE((entry && (horizontal ? entry->x : entry->y) == 20 + 6 * sign));
            for (int i = 8; i >= 0; i -= 2)
            {
                UNSCOPED_INFO("Late frames keep the route");
                REQUIRE(step(i).has_value());
            }
            UNSCOPED_INFO("Teleport resets the entry leg");
            REQUIRE(!step(10));
            step(11);
            for (int i = 10; i >= 0; --i) step(i);
            for (int end : { 12, 11, 12 })
            {
                for (int i = 1; i <= end; ++i)
                {
                    const auto center = step(i);
                    UNSCOPED_INFO("The same page covers both turns even if a leg is one tile shorter");
                    REQUIRE((center && (horizontal ? center->x : center->y) == 20 + 6 * sign));
                }
                for (int i = end - 1; i >= 0; --i)
                {
                    UNSCOPED_INFO("Return trip must keep the page");
                    REQUIRE(step(i).has_value());
                }
            }
            UNSCOPED_INFO("Leave a short route when the camera crosses its margin");
            REQUIRE(!step(-1));
            UNSCOPED_INFO("A jump forgets previous turns");
            REQUIRE(!step(10));
        }
    // A walk can outgrow its first estimate. Use both observed turns
    // to cover a wider stretch, then retain its centre through late frames.
    PageTurns turns;
    for (int y = 9; y <= 21; ++y) turns.step(31, y, 7);
    const auto initialCenter = turns.step(31, 20, 7);
    UNSCOPED_INFO("First turn establishes midpoint between entry and first turn");
    REQUIRE((initialCenter && initialCenter->x == 31 && initialCenter->y == 15));
    // Approaching y=8 while turn=21 still has 1 step of slack shifts centre to 14
    // so both y=7 and y=21 stay covered without jumping to a full-lead page.
    UNSCOPED_INFO("Do not extend before crossing the midpoint");
    REQUIRE(!turns.extend(31, 18, 0, -1, 7));
    const auto ext = turns.extend(31, 12, 0, -1, 7);
    UNSCOPED_INFO("Short-route extension covers both ends when slack remains");
    REQUIRE((ext && ext->x == 31 && ext->y == 14));
    for (int y = 19; y >= 7; --y) turns.step(31, y, 7);
    const auto fullRoute = turns.step(31, 8, 7);
    UNSCOPED_INFO("A longer return leg must establish the new shared centre");
    REQUIRE((fullRoute && fullRoute->x == 31 && fullRoute->y == 14));
    UNSCOPED_INFO("A full 14-step route has no remaining slack to shift");
    REQUIRE(!turns.extend(31, 18, 0, 1, 7));
    for (int y : { 11, 13, 17, 21, 20, 18, 13, 8, 7, 9, 12, 15, 19, 20, 17, 14, 11, 8 })
    {
        const auto center = turns.step(31, y, 7);
        UNSCOPED_INFO("A longer return leg must establish the new shared centre");
        REQUIRE((center && center->x == 31 && center->y == 14));
    }
    UNSCOPED_INFO("Walking past a shared route releases the centre");
    REQUIRE(!turns.step(31, 6, 7));
    UNSCOPED_INFO("No extension once the shared route is released");
    REQUIRE(!turns.extend(31, 6, 0, -1, 7));

    // The cooperative WebGL build has an extra stride of guard space.
    // Alternate one step beyond either end of a fourteen-step route.
    PageTurns cooperative;
    for (int x = 12; x <= 26; ++x) cooperative.step(x, 31, 8);
    for (int leg = 0; leg < 4; ++leg)
        for (int i = leg ? 1 : 2; i <= 16; ++i)
        {
            const int x = leg % 2 ? 11 + i : 27 - i;
            const auto anchor = cooperative.step(x, 31, 8);
            UNSCOPED_INFO("One-stride overruns retain the cooperative page");
            REQUIRE((anchor && anchor->x == 19 && anchor->y == 31));
        }

    // Sustained straight travel never establishes a short-route anchor or extension.
    PageTurns straight;
    for (int y = 10; y <= 35; ++y)
    {
        UNSCOPED_INFO("Straight travel keeps normal lead prediction");
        REQUIRE(!straight.step(31, y, 7));
        UNSCOPED_INFO("Straight travel never uses short-route extension");
        REQUIRE(!straight.extend(31, y, 0, 1, 7));
    }

    PageTurns corner;
    for (int x = 20; x <= 30; ++x) corner.step(x, 20, 7);
    const auto pivot = corner.step(29, 21, 7);
    UNSCOPED_INFO("A late frame around a corner still counts as a turn");
    REQUIRE((pivot && pivot->x == 25 && pivot->y == 20));
    // Walking along an L-turn with slack toward +y shifts the centre cleanly while keeping (30,20) covered.
    const auto lExt = corner.extend(25, 22, 0, 1, 7);
    UNSCOPED_INFO("L-turn extension preserves the prior turn within radius");
    REQUIRE((lExt && lExt->x == 25 && lExt->y == 22));
    for (auto [x, y] : std::array<TPosition, 4>{ { { 27, 23 }, { 25, 24 }, { 23, 24 }, { 22, 24 } } })
    {
        const auto same = corner.step(x, y, 7);
        UNSCOPED_INFO("Keep a working centre across a diagonal presentation");
        REQUIRE((same && same->x == 25 && same->y == 20));
    }
    UNSCOPED_INFO("A diagonal beyond the isometric margin must release the centre");
    REQUIRE(!corner.step(21, 24, 7));
    TravelCamera c;
    UNSCOPED_INFO("A stationary camera must not request extra frames");
    REQUIRE(!c.advance(400));
    c.step(0, 1, 0, 20, false);
    UNSCOPED_INFO("First presented frame advances half a stride");
    REQUIRE((c.advance(500) && c.shift().x == 9 && c.shift().y == 5));
    UNSCOPED_INFO("Camera settles on the exact tile");
    REQUIRE((c.advance(516) && c.shift().x == 0 && c.shift().y == 0));
    UNSCOPED_INFO("No drift at the end of a stride");
    REQUIRE(!c.advance(533));
    c.step(1, 0, 6, 20, true);
    UNSCOPED_INFO("Stairs and camera move together");
    REQUIRE((c.advance(600) && c.shift().x < 0 && c.shift().x > -18 && c.heightOffset() > 0));
    const auto before = c.shift();
    c.step(-1, 0, -6, 20, false);
    UNSCOPED_INFO("Reversing starts at the displayed position");
    REQUIRE((c.advance(616) && c.shift().x == std::lround((before.x + 18) * .5)));
    UNSCOPED_INFO("A late frame settles all axes");
    REQUIRE((c.advance(1000) && !c.shift().x && !c.shift().y && !c.heightOffset()));
    c.step(0, 1, 0, 20, false);
    c.advance(1016);
    c.step(4, 0, 0, 20, false);
    UNSCOPED_INFO("Teleports do not scroll through the map");
    REQUIRE((!c.advance(1033) && !c.shift().x && !c.shift().y));
}

TEST_CASE("Standing poses keep their map anchors", "[rendering]")
{
    namespace fs = std::filesystem;
    dragon_test::Scratch scratch;
    const auto& root = scratch.dir;
    fs::create_directories(root / "resource");
    fs::create_directories(root / "fight");
    fs::create_directories(root / "fighters/battle");
    fs::create_directories(root / "fighters/art/test");
    std::string palette(768, '\0');
    for (int i = 1; i <= 4; ++i) palette[i * 3 + 1] = char(i * 12);
    std::ofstream(root / "resource/mmap.col", std::ios::binary) << palette;
    auto write = [&](const char* file, const auto& data)
    {
        std::ofstream(root / file, std::ios::binary)
            .write(reinterpret_cast<const char*>(data.data()), data.size() * sizeof(data[0]));
    };
    // Head 0 has a valid pose, a missing page, a 1x1 placeholder and an empty slot.
    // Head 1 has a standing pose but no fight archive.
    write("resource/wdx", std::array<int32_t, 6>{ 0, 12, 24, 33, 33, 45 });
    std::ofstream(root / "resource/wmp", std::ios::binary)
        .write("\0\0\0\0KHD1\x0a\0\0\0", 12)
        .write("\0\0\0\0KHD1\x0b\0\0\0", 12)
        .write("\1\0\1\0\0\0\0\0\0", 9)
        .write("\0\0\0\0KHD1\x0c\0\0\0", 12);
    std::ofstream(root / "fighters/pack.json") << R"({"version":1,"logicalTile":[36,18],"banks":{"battle":3}})";
    std::ofstream(root / "fighters/battle/index.json") << R"({"version":1,"bank":"battle","sprites":[
        {"id":1,"source":10,"x":0,"y":0,"scale":1,"image":"art/test/pose.png"},
        {"id":2,"source":11,"x":0,"y":0,"scale":1,"image":"art/test/missing.png"},
        {"id":5,"source":12,"x":0,"y":0,"scale":1,"image":"art/test/pose.png"}]})";
    auto pose = surface(2, 2);
    SDL_FillSurfaceRect(pose, nullptr, 0xffff0000);
    UNSCOPED_INFO("write standing pose");
    REQUIRE(IMG_SavePNG(pose, (root / "fighters/art/test/pose.png").string().c_str()));
    // Only the opening frame of each two-frame direction is populated.
    write("fight/fight000.idx", std::array<int32_t, 8>{ 18, 18, 36, 36, 54, 54, 72, 72 });
    std::vector<uint8_t> frames;
    for (uint8_t color = 1; color <= 4; ++color)
        frames.insert(frames.end(), { 2, 0, 2, 0, 1, 0, 1, 0, 4, 0, 2, color, color, 4, 0, 2, color, color });
    write("fight/fight000.grp", frames);

    Game game;
    const auto view = game.view();
    auto content = std::make_unique<GameContent>();
    content->appPath = root.string() + "/";
    content->beginBattleRolePic = 1;
    GuiPreferences preferences;
    preferences.resolutionX = 800;
    preferences.resolutionY = 450;
    GuiDisplayState display;
    GuiAnimationState animation;
    AudioPlayer audio;
    GuiRenderer render({ view.state, *content }, display, animation, preferences, audio);
    render.loadInterfaceAssets();
    render.initializeSurfaces();
    BattleSceneImage start;
    start.actors.resize(2);
    start.actors[0].role.AmiFrameNum[2] = 2;
    start.actors[1].role.HeadNum = 1;
    render.prepareBattleAssets(start);
    SurfaceHandle output;
    auto capture = [&](int head, int face)
    {
        auto background = render.background(
            [&]
            {
                render.drawBattleActorImage(start.actors[head], 1, 1, 1, 1, face);
            });
        UNSCOPED_INFO("Surface-only capture must report software rendering");
        REQUIRE(render.captureFrame(output) == "cpu");
        return pixel(output, preferences.centerX, preferences.centerY) & 0xffffff;
    };
    UNSCOPED_INFO("standing pose works without a fight archive");
    REQUIRE(capture(1, 0) == 0xff0000);
    UNSCOPED_INFO("zero-height standing pose takes priority over action frames");
    REQUIRE(capture(0, 0) == 0xff0000);
    UNSCOPED_INFO("missing compact standing art falls back to the first action in the same direction");
    REQUIRE(capture(0, 1) == 0x006000);
    UNSCOPED_INFO("skip placeholder and empty poses");
    REQUIRE((capture(0, 2) == 0x009000 && capture(0, 3) == 0x00c000));
    UNSCOPED_INFO("invalid directions cannot borrow another head's pose");
    REQUIRE((capture(0, 4) == 0 && capture(1, -1) == 0));
    content->itemBeginPic = 1;
    UNSCOPED_INFO("never use an item as a standing pose");
    REQUIRE(capture(0, 0) == 0x003000);
    content->itemBeginPic = 6;
    content->beginBattleRolePic = -3;
    UNSCOPED_INFO("negative stance base cannot select unrelated WMP art");
    REQUIRE(capture(1, 0) == 0);
}

TEST_CASE("Frame counters report elapsed frames", "[rendering]")
{
    auto output = surface(800, 450);
    RendererHandle renderer;
    renderer = SDL_CreateSoftwareRenderer(output);
    UNSCOPED_INFO("FPS renderer");
    REQUIRE(bool(renderer));
    FpsCounter fps;
    fps.draw(renderer, 0);
    fps.frames = 30;
    fps.draw(renderer, 499);
    UNSCOPED_INFO("Wait for a full FPS sample");
    REQUIRE((fps.label == "-- FPS" && fps.frames == 30));
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    fps.draw(renderer, 500);
    UNSCOPED_INFO("Count presented frames per half second");
    REQUIRE((fps.label == "60 FPS" && fps.frames == 0));
    UNSCOPED_INFO("Present FPS overlay");
    REQUIRE(SDL_RenderPresent(renderer));
    int lit = 0;
    for (int y = 0; y < output->h; ++y)
        for (int x = 0; x < output->w; ++x)
            if ((pixel(output, x, y) & 0xffffff) != 0)
            {
                UNSCOPED_INFO("FPS stays in the top left");
                REQUIRE((x < 70 && y < 24));
                if ((pixel(output, x, y) & 0xff0000) > 0x800000) ++lit;
            }
    UNSCOPED_INFO("FPS text is visible on a dark frame");
    REQUIRE(lit > 0);
    fps.frames = 15;
    fps.draw(renderer, 1250);
    UNSCOPED_INFO("Use actual elapsed time for late frames");
    REQUIRE(fps.label == "20 FPS");
}

TEST_CASE("Dragon title artwork respects its layout", "[rendering]")
{
    auto screen = surface(800, 450), output = surface(800, 450);
    RendererHandle renderer;
    renderer = SDL_CreateSoftwareRenderer(output);
    UNSCOPED_INFO("Title renderer");
    REQUIRE(bool(renderer));
    Presenter presenter;
    presenter.bindTarget(screen);
    auto cover
        = std::shared_ptr<SDL_Surface>(SDL_CreateSurface(640, 400, SDL_PIXELFORMAT_ARGB8888), SDL_DestroySurface);
    UNSCOPED_INFO("Title texture");
    REQUIRE(bool(cover));
    SDL_FillSurfaceRect(cover.get(), nullptr, 0xff000000);
    const SDL_Rect lettering{ 310, 50, 260, 35 }, brow{ 455, 178, 50, 5 };
    for (auto r : { lettering, brow }) SDL_FillSurfaceRect(cover.get(), &r, 0xffffffff);
    auto draw = [&](uint64_t time)
    {
        presenter.titleCover(cover, { 80, 25, 640, 400 }, time);
        const SDL_Rect menu{ 150, 270, 120, 40 };
        presenter.fill(screen, &menu, 0xff123456);
        UNSCOPED_INFO("Present animated title");
        REQUIRE(presenter.present(renderer));
        SDL_RenderPresent(renderer);
        UNSCOPED_INFO("Letterbox and menu stay in place");
        REQUIRE((pixel(output, 5, 5) == 0xff000000 && pixel(output, 170, 290) == 0xff123456));
        std::vector<uint32_t> pixels;
        for (int y = 0; y < 450; ++y)
            for (int x = 0; x < 800; ++x) pixels.push_back(pixel(output, x, y));
        return pixels;
    };
    const auto a = draw(0), b = draw(3000);
    UNSCOPED_INFO("Title motion is timed and loops exactly");
    REQUIRE((a != b && a == draw(12000)));
    UNSCOPED_INFO("Calligraphy stays still");
    REQUIRE(std::equal(a.begin(), a.begin() + 800 * 115, b.begin()));
    UNSCOPED_INFO("Pupil lights up");
    REQUIRE(((b[213 * 800 + 559] & 0xff0000) > (a[213 * 800 + 559] & 0xff0000)));
}

TEST_CASE("Accelerated effects match the software renderer", "[.][rendering][gpu]")
{
    const auto* driver = SDL_getenv("KYS_TEST_RENDERER");
    if (!driver || !*driver) SKIP("Set KYS_TEST_RENDERER to select a video driver");
    acceleratedEffects(driver);
}

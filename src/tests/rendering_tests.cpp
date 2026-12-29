#include "kys_presenter.h"
#include "kys_hd_pack.h"
#include "kys_sprite.h"
#include "kys_travel_camera.h"
#include "kys_content_io.h"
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

void check(bool condition, const char* message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}
uint32_t pixel(SDL_Surface* s, int x, int y) { return reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(s->pixels) + y * s->pitch)[x]; }
SurfaceHandle surface(int w, int h)
{
    SurfaceHandle s;
    s = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
    check(bool(s), "Surface allocation");
    return s;
}
// Test oracle retained from the Pascal decoder's byte-by-byte state machine.
// This does not call decodeSprites or executeSprite.
void reference(std::span<const uint8_t> bytes, SDL_Surface* target, const SpriteDraw& draw)
{
    int16_t header[4];
    std::memcpy(header, bytes.data(), 8);
    if (header[0] <= 1 && header[1] <= 1)
    {
        return;
    }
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
            else if (state == 1)
            {
                state = 2 + byte;
            }
            else if (state > 2)
            {
                --state;
                int x = column - header[2] + draw.x, y = iy - header[3] + draw.y;
                if (x >= 0 && y >= 0 && x < target->w && y < target->h && x >= draw.clip.x && y >= draw.clip.y && x < draw.clip.x + draw.clip.w && y < draw.clip.y + draw.clip.h)
                {
                    uint8_t rgb[3];
                    for (int c = 0; c < 3; ++c)
                    {
                        rgb[c] = draw.palette[byte * 3 + c] * (4 + draw.shadow);
                    }
                    if (draw.mixAlpha)
                    {
                        for (int c = 0; c < 3; ++c)
                        {
                            rgb[c] = (draw.mixAlpha * (draw.mixColor >> (16 - c * 8) & 255) + (100 - draw.mixAlpha) * rgb[c]) / 100;
                        }
                    }
                    bool occluded = true;
                    if (draw.alpha && draw.blocks)
                    {
                        int bx = x + draw.blockX, by = y + draw.blockY;
                        if (bx >= 0 && bx < draw.blockWidth && by >= 0 && by < draw.blockHeight)
                        {
                            pixelDepth = draw.blocks[bx * draw.blockHeight + by];
                            currentDepth = draw.depth;
                            occluded = pixelDepth >= currentDepth;
                        }
                    }
                    int alpha = occluded ? (draw.alpha < 100 ? draw.alpha : 0) : (draw.alpha >> 8 & 255);
                    if (alpha > 0 && alpha <= 100)
                    {
                        for (int c = 0; c < 3; ++c)
                        {
                            rgb[c] = (alpha * (pixel(target, x, y) >> (16 - c * 8) & 255) + (100 - alpha) * rgb[c]) / 100;
                        }
                    }
                    if (draw.alpha < 100 || pixelDepth <= currentDepth)
                    {
                        auto* row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(target->pixels) + y * target->pitch);
                        row[x] = 0xff000000u | rgb[0] << 16 | rgb[1] << 8 | rgb[2];
                        if (draw.totalPixels > 0 && ++total >= draw.totalPixels)
                        {
                            return;
                        }
                    }
                }
                ++column;
                if (state == 2)
                {
                    state = 0;
                }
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
            check(pixel(a, x, y) == pixel(b, x, y), "Sprite pixels differ from the Pascal reference");
        }
    }
}
void pixelTests()
{
    ResourceHandle<SDL_Palette, SDL_DestroyPalette> palette;
    palette = SDL_CreatePalette(256);
    std::vector<uint8_t> bytes = { 64, 0, 4, 0, 3, 0, 2, 0 };
    for (int row = 0; row < 4; ++row)
    {
        bytes.push_back(66);
        bytes.push_back(0);
        bytes.push_back(64);
        for (int c = 0; c < 64; ++c)
        {
            bytes.push_back(row * 64 + c);
        }
    }
    std::vector<int> offsets = { int(bytes.size()) };
    auto sprites = decodeSprites(offsets, bytes, palette);
    check(sprites[0].surface->format == SDL_PIXELFORMAT_INDEX8, "Decoded sprites use INDEX8");
    check(SDL_GetSurfacePalette(sprites[0].surface) == palette.get(), "Sprites share the renderer palette");
    check(std::count(sprites[0].coverage.begin(), sprites[0].coverage.end(), 1) == 256, "All 256 color indices remain opaque");
    auto actual = surface(72, 12), expected = surface(72, 12);
    SpriteDraw draw;
    draw.sprite = &sprites[0];
    draw.x = 4;
    draw.y = 4;
    draw.clip = { 0, 0, 72, 12 };
    for (int i = 0; i < 768; ++i)
    {
        draw.palette[i] = (i * 13) % 64;
    }
    std::vector<int16_t> blocks(72 * 12);
    for (int x = 0; x < 72; ++x)
    {
        for (int y = 0; y < 12; ++y)
        {
            blocks[x * 12 + y] = x % 3 == 0 ? 100 : 0;
        }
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
    check(pixel(actual, 2, 3) != pixel(expected, 2, 3), "Palette changes recolor an already decoded sprite");
    bool rejected = false;
    try
    {
        decodeSprites(std::vector<int>{ int(bytes.size() + 1) }, bytes, palette);
    } catch (const std::runtime_error&) { rejected = true; }
    check(rejected, "Truncated sprite groups must fail before accessing memory");
    std::vector<uint8_t> gaps = { 4, 0, 2, 0, 0, 0, 0, 0, 4, 1, 2, 0, 255, 0 };
    auto transparent = decodeSprites(std::vector<int>{ int(gaps.size()) }, gaps, palette);
    check(transparent[0].coverage[0] == 0 && transparent[0].coverage[1] == 1 && transparent[0].coverage[2] == 1 && transparent[0].coverage[4] == 0, "Transparent gaps are independent of color 0 and 255");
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
    check(presenter.commandCount() == 3 && pixel(screen, 2, 3) == 0, "Building commands does not write target pixels");
    presenter.execute(screen);
    check(presenter.commandCount() == 0 && pixel(screen, 2, 3) == 0xffff0000, "Queue order, captured modulation and one-shot execution");
    presenter.execute(screen);
    check(pixel(screen, 2, 3) == 0xffff0000, "Executing an empty queue does not replay a frame");
    const std::vector<uint8_t> pngSignature{ 137, 80, 78, 71, 13, 10, 26, 10 };
    auto raster = decodeSprites(std::vector<int>{ 8 }, pngSignature, palette, [](const char*, int) -> SDL_Surface*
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
    check(raster[0].surface->format == SDL_PIXELFORMAT_ARGB8888, "PNG records keep their original color format");
    auto rasterTarget = surface(8, 8);
    SDL_FillSurfaceRect(rasterTarget, nullptr, 0xff204060);
    SpriteDraw rasterDraw;
    rasterDraw.sprite = &raster[0];
    rasterDraw.x = 3;
    rasterDraw.y = 2;
    rasterDraw.clip = { 0, 0, 8, 8 };
    executeSprite(rasterDraw, rasterTarget);
    check(pixel(rasterTarget, 3, 2) == 0xffff0000 && pixel(rasterTarget, 4, 2) == 0xff204060 && pixel(rasterTarget, 4, 3) == 0xff00ff00,
        "PNG placement is zero based and transparent pixels retain the background");
    check(pixel(rasterTarget, 3, 3) == 0xff0f1faf, "PNG alpha blends the original RGB values without palette conversion");
}
void replacementPixels()
{
    auto image = surface(4, 2);
    SDL_FillSurfaceRect(image, nullptr, 0x000000ff);
    SDL_Rect first{0, 0, 1, 1}, second{2, 0, 2, 2};
    SDL_FillSurfaceRect(image, &first, 0xffff0000);
    SDL_FillSurfaceRect(image, &second, 0xff00ff00);
    auto reduced = halfSizeArgb(image);
    check(reduced && pixel(reduced.get(), 0, 0) == 0x40ff0000, "A transparent blue gutter must not tint a red edge");
    check(pixel(reduced.get(), 1, 0) == 0xff00ff00, "Half size preserves an opaque frame");
    auto odd = surface(3, 2);
    check(!halfSizeArgb(odd), "A mip cannot split the last column");

    auto target = surface(8, 8);
    SDL_FillSurfaceRect(target, nullptr, 0xff010203);
    SpriteDraw draw;
    draw.hd = {reduced, {}, {1,0,1,1}, 1, 1, 1};
    draw.x = draw.y = 2;
    draw.clip = {0,0,4,4};
    draw.terrain = true;
    draw.depth = 51;
    std::array<int16_t,64> blocks{};
    draw.blocks = blocks.data();
    draw.blockHeight = draw.blockWidth = 8;
    draw.blockScale = 2;
    draw.hd.occlusion.reset(SDL_CreateSurface(1,1,SDL_PIXELFORMAT_ARGB8888),SDL_DestroySurface);
    SDL_FillSurfaceRect(draw.hd.occlusion.get(), nullptr, 0xff000000);
    executeSprite(draw,target,2,2);
    check(pixel(target, 2, 2) == 0xff00ff00 && pixel(target, 3, 3) == 0xff00ff00 &&
          pixel(target, 4, 3) == 0xff010203, "Atlas selection and scaled pivot");
    check(blocks[2*8+2] == 0, "A black mask must not write depth");
    SDL_FillSurfaceRect(draw.hd.occlusion.get(), nullptr, 0xffffffff);
    SDL_Rect clip{2,3,1,1};
    SDL_SetSurfaceClipRect(target, &clip);
    executeSprite(draw,target,2,2);
    check(blocks[2*8+3] == 51 && std::count(blocks.begin(), blocks.end(), 51) == 1,
          "HD occlusion must respect physical clip coordinates and column-major depth");
}

void worldViewportTests()
{
    // Same physical frame on the direct renderer, the cached page path
    // with overlays, and SDL's single-texture path with just the cursor.
    auto screen=surface(80,45), output=surface(160,90), page=surface(128,72);
    RendererHandle renderer;
    renderer=SDL_CreateSoftwareRenderer(output);
    check(bool(renderer),"World view software renderer");
    Presenter presenter;
    presenter.bindTarget(screen);
    SDL_FillSurfaceRect(page,nullptr,0xff000000);
    const SDL_Point extent{64,36};
    SpriteDraw cursor;
    cursor.clip={0,0,80,45};
    cursor.hd.image.reset(SDL_CreateSurface(8,8,SDL_PIXELFORMAT_ARGB8888),SDL_DestroySurface);
    SDL_FillSurfaceRect(cursor.hd.image.get(),nullptr,0xffffffff);
    cursor.hd.scale=2;
    cursor.hd.source={0,0,8,8};
    cursor.x=40; cursor.y=24; cursor.alpha=50;
    for (int pass=0; pass<3; ++pass)
    {
        if (pass==0) presenter.fill(screen,nullptr,0xff000000);
        else presenter.world(page,{0,0,128,72},page,{0,0,8,8},{0,0,8,8});
        presenter.sprite(cursor,screen,extent);
        const SDL_Rect hud{68,40,2,2};
        if (pass!=2) presenter.fill(screen,&hud,0xff00ffff);
        check(presenter.present(renderer) && SDL_RenderPresent(renderer),"Show world cursor");
        check((pixel(output,100,60)&255)>96 && (pixel(output,109,69)&255)>96 &&
              !(pixel(output,99,60)&255) && !(pixel(output,110,69)&255),
              "Map cursor should scale with the visible tiles");
        if (pass!=2)
            check(pixel(output,136,80)==0xff00ffff && pixel(output,140,80)==0xff000000,
                  "A zoomed world must leave the UI at native scale");
    }
    presenter.shutdown();
}

void transitionTests()
{
    auto screen=surface(32,24), output=surface(64,48);
    RendererHandle renderer;
    renderer=SDL_CreateSoftwareRenderer(output);
    check(bool(renderer), "software renderer for travel transitions");
    Presenter p;
    p.bindTarget(screen);
    check(!p.holdFrame() && !p.repeatFrame(renderer), "no stale frame on first draw");
    auto submit=[&](Uint32 color) {
        p.fill(screen,nullptr,color);
        check(p.present(renderer), "upload a new map");
    };
    const auto read=[&]() {
        check(SDL_RenderPresent(renderer), "present map transition");
        return pixel(output,32,24)&0xffffffu;
    };
    submit(0xffff0000);
    check(read()==0xff0000 && p.holdFrame() && !p.holdFrame(), "hold the last visible scene only once");
    submit(0xff0000ff);
    p.blendHeldFrame(renderer,255);
    check(read()==0xff0000,"destination stays hidden until the first blended frame");
    unsigned previous=255;
    for (Uint8 opacity : {248,220,172,128,84,35,8,0})
    {
        check(p.repeatFrame(renderer), "reuse the destination without redrawing terrain");
        p.blendHeldFrame(renderer,opacity);
        const unsigned color=read(), red=color>>16, blue=color&255;
        check(red<previous && std::abs(int(red)-opacity)<=2 && red+blue>=252 && !(color&0xff00),
              "room-to-room transition is monotonic without flashes or dark frames");
        previous=red;
    }
    p.releaseFrame();
    check(previous==0 && p.holdFrame(),"the next trip uses the new room");
    auto world=surface(64,48);
    SDL_FillSurfaceRect(world,nullptr,0xff00ff00);
    p.world(world,{0,0,64,48},world,{0,0,4,4},{0,0,4,4});
    check(p.present(renderer),"world map destination");
    p.blendHeldFrame(renderer,255);
    check(read()==0xff,"the scene stays visible over the world");
    p.releaseFrame();
    check(p.repeatFrame(renderer) && read()==0xff00 && p.holdFrame(),"world stays visible after release");
    submit(0xffff0000);
    p.blendHeldFrame(renderer,255);
    check(read()==0xff00,"the world stays visible on entering a scene");
    p.releaseFrame();
    check(p.repeatFrame(renderer) && read()==0xff0000, "no residual modulation on return");
    p.shutdown();
    check(!p.holdFrame(), "shutdown forgets the last frame");
}

void fadeTests()
{
    Presenter presenter;
    auto screen = surface(202, 81);
    presenter.bindTarget(screen);
    auto output = surface(404, 162);
    const SDL_Rect clip{13, 3, 176, 73};
    SDL_SetSurfaceClipRect(screen, &clip);
    for (int opacity : {0, 20, 40, 50, 60, 80, 100})
    {
        SDL_FillSurfaceRect(output, nullptr, 0x685379bdu);
        presenter.rectangle({0, 0, 202, 81}, 0, 0, opacity, false);
        presenter.execute(output);
        const unsigned keep = 255 - opacity * 255 / 100;
        const auto expected = 0xff000000u | ((0x53 * keep / 255) << 16) |
                              ((0x79 * keep / 255) << 8) | (0xbd * keep / 255);
        for (int y = 0; y < output->h; ++y)
            for (int x = 0; x < output->w; ++x)
            {
                const bool covered = x >= 26 && x < 378 && y >= 6 && y < 152;
                check(pixel(output, x, y) == (covered ? expected : 0x685379bdu),
                      "Black fade must preserve scaling, clipping, opacity and rounding");
            }
    }
}

void tileBatchTests()
{
    TileBatch batch;
    for (float scale : {1.6f,2.f,2.4f,3.f,3.2f,4.f,4.8f,1.71f})
    {
        const int density=scale<=2 ? 2 : 4;
        const int w=int(800*scale), h=int(126*scale);
        auto serial=surface(w,h), striped=surface(w,h);
        const SDL_Rect clip{2,3,w-5,h-8};
        std::vector<int16_t> a(w*h),b(w*h);
        SpriteDraw d;
        d.hd.scale=density;
        d.hd.source={0,0,36*density,24*density};
        auto page=[&](int width) {
            std::shared_ptr<SDL_Surface> s(SDL_CreateSurface(width,24*density,SDL_PIXELFORMAT_ARGB8888),SDL_DestroySurface);
            check(bool(s),"Allocate test page");
            for (int y=0;y<s->h;++y)
            {
                auto* row=reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(s->pixels)+s->pitch*y);
                for (int x=0;x<s->w;++x)
                    row[x]=(uint32_t(x+53*y)*0x739ac77bu) | ((x+y)%11<7 ? 0xff000000u : 0u);
            }
            return s;
        };
        d.hd.image=page(72*density);
        auto mask=page(36*density);
        d.terrain=true;
        d.blockWidth=w;
        d.blockHeight=h;
        d.clip={1,0,796,126};
        // Exercise the warmed cache, shifted phase, cropped edges, alternate
        // atlas cells, soft alpha and independent column-major depth writes.
        for (int pass=0;pass<3;++pass)
        {
            for (SDL_Surface* s : {serial.get(),striped.get()})
            {
                SDL_SetSurfaceClipRect(s,nullptr);
                SDL_FillSurfaceRect(s,nullptr,0xff0a1a30);
                SDL_SetSurfaceClipRect(s,&clip);
            }
            for (int i=0;i<355;++i)
            {
                d.hd.occlusion=(i%3) ? mask : nullptr;
                d.hd.source.x=(i%2)*36*density;
                d.x=(i*13+pass)%823-19;
                d.y=(i*29+pass)%141-16;
                d.depth=i+7;
                d.depthOnly=i%19==0;
                d.blocks=a.data();
                executeSprite(d,serial,scale,scale);
                d.blocks=b.data();
                batch.add(d,striped,clip,scale,scale);
            }
            batch.flush(scale,scale);
            check(!std::memcmp(serial->pixels,striped->pixels,h*serial->pitch),"Ordered bands changed HD colors");
            check(a==b,"Ordered bands changed occlusion");
        }
    }
}

void accentTests()
{
    auto target = surface(64,64);
    SpriteDraw draw;
    draw.hd.image.reset(SDL_CreateSurface(2,2,SDL_PIXELFORMAT_ARGB8888),SDL_DestroySurface);
    SDL_FillSurfaceRect(draw.hd.image.get(),nullptr,0);
    draw.hd.source={0,0,2,2};
    draw.clip={0,0,32,32};
    draw.x=draw.y=16;
    draw.blockWidth=draw.blockHeight=64;
    draw.blockScale=2;
    std::array<int16_t,4096> blocks{};
    std::fill_n(blocks.begin(),32*64,2);
    draw.blocks=blocks.data();
    draw.depth=1;
    const auto before=blocks;
    EffectAccent light{0,0,10,200,12,3,9,0xffcc44,9};
    draw.accent=&light;
    auto paint=[&] {
        SDL_FillSurfaceRect(target,nullptr,0xff000000);
        executeSprite(draw,target,2,2);
        return pixel(target,32,32);
    };
    auto shown=paint();
    check(shown!=0xff000000 && shown==paint(),"Random-access effect light is repeatable");
    check(pixel(target,31,32)==0xff000000 && blocks==before,"Light stops at foreground depth and never owns it");
    light.motes=99;
    check(paint()==0xff000000,"Invalid optional particle count falls back to the unlit sprite");
    light.motes=12;
    draw.clip.w=16;
    check(paint()==0xff000000,"Light respects the sprite clip");
}

void packTests()
{
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() / ("kys-hd-" + std::to_string(SDL_GetPerformanceCounter()));
    check(fs::create_directory(root), "Create isolated pack fixture");
    struct Fixture { fs::path path; ~Fixture() { std::error_code ec; fs::remove_all(path,ec); } } fixture{root};
    fs::create_directories(root / "art/test");
    fs::create_directory(root / "scene");
    const std::vector<uint8_t> bytes{1, 2, 3};
    const std::vector<int> ends{1, 2, 3};
    const auto crc = SDL_crc32(0, bytes.data() + 1, 1);
    std::ofstream(root / "pack.json") << R"({"version":1,"logicalTile":[36,18],"banks":{"scene":2}})";
    std::ofstream(root / "scene/index.json") << R"({"version":1,"bank":"scene","sprites":[{"id":1,"x":0,"y":0,"scale":2,"image":"art/test/base.png","source":)"
        << crc << R"(},{"id":2,"x":0,"y":0,"scale":2,"image":"art/test/other.png","source":0}]})";
    auto base = surface(2, 2);
    SDL_FillSurfaceRect(base, nullptr, 0xff804020);
    check(IMG_SavePNG(base,(root / "art/test/base.png").string().c_str()), "Write the base fixture");
    auto variant = surface(4,2);
    SDL_FillSurfaceRect(variant, nullptr, 0xff555555);
    SDL_Rect right{2,0,2,2};
    SDL_FillSurfaceRect(variant, &right, 0xff20aa60);
    check(IMG_SavePNG(variant,(root / "art/test/choice.png").string().c_str()), "Write the alternate fixture");

    HdPack pack;
    pack.open("",root.string());
    SpriteGroup group(3);
    pack.bind("scene",ends,bytes,group);
    check(group[1].hd && !group[2].hd, "Check the original bank and record CRC before replacing");
    HdTileset sheet;
    sheet.id = 1;
    sheet.layer = 1;
    sheet.cols = 2;
    sheet.rows = 1;
    sheet.art = *group[1].hd;
    sheet.art.image = "art/test/choice.png";
    sheet.art.width = 4;
    sheet.art.height = 2;
    HdRule rule;
    rule.match = {{1,1},{1,0,-1,0}};
    rule.phaseX = true;
    sheet.rules.push_back(rule);
    int16_t tiles[6][64][64]{};
    tiles[1][1][1] = tiles[0][0][1] = 2;
    HdMapCache cache;
    cache.configure(8,8,16);
    pack.setDensity(cache.density);
    auto ground = surface(cache.width*2,cache.height*2);
    std::vector<int16_t> depth(ground->w*ground->h);
    std::array<uint8_t,768> palette{};
    auto run = [&](int layer) {
        cache.begin(false);
        cache.add({&group[1], 2, 18, 12, false, true, layer});
        cache.selectTiles(std::span{&sheet,1},group,tiles,2,0,true);
        cache.finish();
        const auto src = cache.render(pack,ground,nullptr,depth.data(),palette.data(),{0,16,8,8},2,0);
        return pixel(ground,src.x+4,src.y+4);
    };
    check(run(1) == 0xff20aa60, "Use the connected picture on the correct layer");
    check(run(-1) == 0xff804020, "Dynamic events do not inherit a scenery replacement");
    tiles[4][0][1] = 1;
    check(run(1) == 0xff804020, "Ignore elevated neighbors");
    tiles[4][0][1] = 0;
    sheet.rules[0].row = 1;
    check(run(1) == 0xff804020, "Invalid atlas region falls back to base");
    sheet.rules[0].row = 0;
    sheet.art.image = "art/test/missing.png";
    check(run(1) == 0xff804020, "Missing optional page falls back to base");

    // Two roots may store a different PNG at the same relative path.
    const auto overlay=root/"combat";
    fs::create_directories(overlay/"fight/8");
    fs::create_directories(overlay/"art/test");
    fs::create_directories(overlay/"battle");
    fs::create_directories(overlay/"eft");
    std::ofstream(overlay/"pack.json") << R"({"version":1,"logicalTile":[36,18],"banks":{"fight/8":1,"battle":1,"eft":1}})";
    for (std::string bank : {"fight/8","battle","eft"})
        std::ofstream(overlay/bank/"index.json") << R"({"version":1,"bank":")" << bank <<
            R"(","sprites":[{"id":1,"x":0,"y":0,"scale":2,"image":"art/test/base.png","packIndex":55,"source":)" << crc << "}]}";
    SDL_FillSurfaceRect(base,nullptr,0xff123456);
    check(IMG_SavePNG(base,(overlay/"art/test/base.png").string().c_str()),"Write overlay page");
    HdPack layers;
    layers.open("",root.string(),{overlay.string(),overlay.string(),true},2,3);
    SpriteGroup scene(3),fight(3),battle(3),vfx(3);
    layers.bind("scene",ends,bytes,scene);
    layers.bind("fight/8",ends,bytes,fight);
    layers.bind("battle",ends,bytes,battle);
    layers.bind("eft",ends,bytes,vfx);
    check(!battle[1].hd,"Fighter WMP pack cannot overwrite scenery below the stance range");
    auto plain=layers.sample(scene[1]), actor=layers.sample(fight[1]), flash=layers.sample(vfx[1]);
    check(plain.image && actor.image && flash.image && pixel(plain.image.get(),0,0)==0xff804020 &&
          pixel(actor.image.get(),0,0)==0xff123456 && pixel(flash.image.get(),0,0)==0xff123456,
          "The loader owns the art root and isolates overlay and base cache paths");
    SpriteGroup changed(3);
    layers.bind("fight/8",ends,{1,9,3},changed);
    check(!changed[1].hd,"Stale fighter CRC preserves a mod's original action");

    std::ofstream(overlay/"pack.json") << R"({"version":1,"logicalTile":[36,18],"banks":{"battle":1}})";
    HdPack standing;
    standing.open((root/"no-base").string()+"/",std::nullopt,{overlay.string()},1,2);
    SpriteGroup idle(3);
    standing.bind("battle",ends,bytes,idle);
    check(standing.enabled() && !standing.hasBase() && idle[1].hd,"WMP stances can be mounted independently");
    bool rejected=false;
    try
    {
        HdPack invalid;
        invalid.open("",root.string(),{overlay.string()},2,3);
    }
    catch (const std::runtime_error&) { rejected=true; }
    check(rejected,"An unrelated WMP tile does not constitute a fighter pack");

    const auto portraits = root/"portraits";
    fs::create_directories(portraits/"head");
    fs::create_directories(portraits/"art/test");
    std::ofstream(portraits/"pack.json") << R"({"version":1,"logicalTile":[36,18],"banks":{"head":1}})";
    std::ofstream(portraits/"head/index.json") <<
        R"({"version":1,"bank":"head","sprites":[{"id":1,"x":0,"y":1,"scale":2,"width":2,"height":2,)"
        R"("image":"art/test/base.png","portraits":{"ninja":"art/test/face.png","large":"art/test/large.png",)"
        R"("missing":"art/test/missing.png","escape":"art/test/../../../art/test/base.png"},"source":)"
        << crc << "}]}";
    check(IMG_SavePNG(base, (portraits/"art/test/base.png").string().c_str()), "Write portrait");
    check(IMG_SavePNG(variant, (portraits/"art/test/large.png").string().c_str()), "Write oversized portrait");
    SDL_FillSurfaceRect(base, nullptr, 0xff765432);
    check(IMG_SavePNG(base, (portraits/"art/test/face.png").string().c_str()), "Write named portrait");
    auto verifyFaces = [&](HdPack& hd) {
        hd.setDensity(2);
        SpriteGroup heads(3);
        hd.bind("head", ends, bytes, heads);
        check(heads[1].hd && !heads[0].hd, "Attach a head bank by its original index");
        auto original = hd.sample(heads[1]);
        auto face = hd.sample(*heads[1].hd, 0, 0, false, "ninja");
        check(original.image && face.image && pixel(original.image.get(),0,0)==0xff123456
              && pixel(face.image.get(),0,0)==0xff765432 && face.scale==2 && face.y==1,
              "A role variant shares the numbered geometry but has its own artwork");
        for (auto key : {"unknown", "missing", "escape", "large"})
            check(!hd.sample(*heads[1].hd, 0, 0, false, key).image,
                  "Refuse an invalid portrait and leave fallback to the caller");
        SpriteGroup stale(3);
        hd.bind("head", ends, {1,9,3}, stale);
        check(!stale[1].hd, "A changed hdgrp record disables its numbered and alternate faces together");
    };
    const auto mod = root.string()+"/";
    HdPack automatic;
    automatic.open(mod, std::nullopt);
    check(automatic.enabled() && !automatic.hasBase(), "Auto-mount a standalone portrait directory");
    verifyFaces(automatic);
    HdPack explicitBase;
    explicitBase.open(mod, root.string());
    SpriteGroup noHeads(3);
    explicitBase.bind("head", ends, bytes, noHeads);
    check(!noHeads[1].hd, "Explicit HD selection suppresses automatic portrait discovery");
    CombatArtwork selection;
    selection.portraits = portraits.string();
    HdPack explicitFaces;
    explicitFaces.open(mod, root.string(), selection);
    verifyFaces(explicitFaces);
    rejected = false;
    try { selection.validate(std::string{}); }
    catch (const std::runtime_error&) { rejected=true; }
    check(rejected, "Classic mode must reject explicit portrait art");
    rejected = false;
    selection.portraits = root.string();
    try { HdPack wrongBank; wrongBank.open(mod, std::nullopt, selection); }
    catch (const std::runtime_error&) { rejected=true; }
    check(rejected, "An explicit portrait pack needs a head bank");
}

void dragonHiddenWeapon()
{
    TRole role{};
    role.HeadNum = 93;
    role.AmiFrameNum[1] = 10;
    role.Magic[0] = 11;
    const auto& mod = mods::dragon();
    check(mod.hiddenWeaponAnimation(497, role, 35)==1 && mod.hiddenWeaponAnimation(515, role, 35)==1,
          "Black blood needle uses the island ninja throw");
    check(mod.hiddenWeaponAnimation(93, role, 35)==0 && mod.hiddenWeaponAnimation(497, role, 36)==0,
          "Other owners and weapons retain their own animations");
    role.AmiFrameNum[0] = 3;
    check(mod.hiddenWeaponAnimation(497, role, 35)==0, "Never override an authored utility action");
    role.AmiFrameNum[0] = 0;
    role.AmiFrameNum[1] = 8;
    check(mod.hiddenWeaponAnimation(497, role, 35)==0, "Leave other R layouts alone");
}

// Optional integration test for the locally supplied Dragon archives.
void dragonFootPivots()
{
    const char* game = std::getenv("KYS_GAME");
    if (!game || !*game) return;
    const auto path = std::filesystem::path(game);
    std::vector<int> ends;
    std::vector<uint8_t> bytes;
    check(loadIdxGrp((path/"resource/wdx").string(), (path/"resource/wmp").string(), ends, bytes)>0,
          "Need Dragon battle pictures");
    constexpr int first = 2553, limit = 3501;
    SpriteGroup idle(ends.size());
    mods::alignDragonFighters("battle", ends, bytes, idle, first, limit);
    check(std::count_if(idle.begin(),idle.end(),[](const auto& s){ return s.anchorY != 0; }) == 16,
          "Only the four registered WMP fighter ranges should move");
    for (int head : {93, 217, 218, 219})
    {
        auto file = (path/"fight"/(head==93 ? "fight093" : "fight"+std::to_string(head))).string();
        check(loadIdxGrp(file+".idx", file+".grp", ends, bytes)>0,"Need Dragon fight pictures");
        const auto bank = "fight/"+std::to_string(head);
        SpriteGroup fight(ends.size());
        mods::alignDragonFighters(bank, ends, bytes, fight, first, limit);
        for (size_t i = 0; i < ends.size(); ++i)
        {
            const auto* img = bytes.data() + (i ? ends[i-1] : 0);
            int16_t size[2];
            std::memcpy(size, img, sizeof(size));
            check(fight[i].anchorX > 0 && fight[i].anchorX <= size[0] &&
                  fight[i].anchorY > 0 && fight[i].anchorY <= size[1], "Missing or invalid Dragon foot pivot");
        }
        for (int face = 0; face < 4; ++face)
        {
            const auto& a = idle.at(first+head*4+face);
            const auto& b = fight.at(face*ends.size()/4);
            check(a.anchorX == b.anchorX && a.anchorY == b.anchorY,"WMP and first fight pose disagree");
        }
        bytes.at(4) ^= 1;
        SpriteGroup changed(ends.size());
        mods::alignDragonFighters(bank, ends, bytes, changed, first, limit);
        check(!changed[0].anchorX && !changed[0].anchorY && changed[1].anchorX == fight[1].anchorX,
              "A changed legacy pivot must disable only that picture's correction");
    }
    check(idle[first+4*217+1].anchorX == 27 && idle[first+4*217+1].anchorY == 53,
          "Swordsman stance needs a one-based RLE ground point");
}

void travelCameraTests()
{
    for (bool hd : {false,true})
    {
        const auto initial=defaultWorldZoom(hd);
        check(initial==(hd ? WorldZoom::Standard : WorldZoom::Wide), "Only HD starts at Standard");
        check(adjustWorldZoom(WorldZoom::Wide,-1,initial)==WorldZoom::Wide &&
              adjustWorldZoom(WorldZoom::Wide,1,initial)==WorldZoom::Standard &&
              adjustWorldZoom(WorldZoom::Standard,1,initial)==WorldZoom::Close &&
              adjustWorldZoom(WorldZoom::Close,1,initial)==WorldZoom::Close,
              "World zoom advances one preset and stops at either end");
        for (auto zoom : {WorldZoom::Wide,WorldZoom::Standard,WorldZoom::Close})
            check(adjustWorldZoom(zoom,0,initial)==initial, "Reset restores the default for the loaded artwork");
    }
    for (auto zoom : {WorldZoom::Wide,WorldZoom::Standard,WorldZoom::Close})
    {
        WorldView view(zoom,400,225);
        const int w=zoom==WorldZoom::Wide ? 800 : zoom==WorldZoom::Standard ? 640 : 512;
        check(view.width==w && view.height*16==w*9, "World view changes independently of output resolution");
        for (TPosition pan : {TPosition{},TPosition{-11,5},TPosition{14,-7}})
            for (int i=-12; i<=12; ++i)
                for (int j=-12; j<=12; ++j)
                {
                    auto p=view.onScreen({400+(j-i)*18+pan.x,225+(i+j)*9+pan.y});
                    auto tile=view.tileAt(float(p.x),float(p.y),pan,235,358);
                    check(tile.x==235+i && tile.y==358+j,"Panning must preserve world picks in all quadrants");
                }
    }
    TravelCamera c;
    check(!c.advance(400), "A stationary camera must not request extra frames");
    c.step(0,1,0,20,false);
    check(c.advance(500) && c.shift().x==9 && c.shift().y==5, "First presented frame advances half a stride");
    check(c.advance(516) && c.shift().x==0 && c.shift().y==0, "Camera settles on the exact tile");
    check(!c.advance(533), "No drift at the end of a stride");
    c.step(1,0,6,20,true);
    check(c.advance(600) && c.shift().x<0 && c.shift().x>-18 && c.heightOffset()>0, "Stairs and camera move together");
    const auto before=c.shift();
    c.step(-1,0,-6,20,false);
    check(c.advance(616) && c.shift().x==std::lround((before.x+18)*.5), "Reversing starts at the displayed position");
    check(c.advance(1000) && !c.shift().x && !c.shift().y && !c.heightOffset(), "A late frame settles all axes");
    c.step(0,1,0,20,false);
    c.advance(1016);
    c.step(4,0,0,20,false);
    check(!c.advance(1033) && !c.shift().x && !c.shift().y, "Teleports do not scroll through the map");
}

int main()
{
    try
    {
        pixelTests();
        replacementPixels();
        accentTests();
        fadeTests();
        transitionTests();
        worldViewportTests();
        tileBatchTests();
        travelCameraTests();
        packTests();
        dragonHiddenWeapon();
        dragonFootPivots();
        std::cout << "Rendering pixel and frame-command checks passed\n";
        return 0;
    } catch (const std::exception& e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}

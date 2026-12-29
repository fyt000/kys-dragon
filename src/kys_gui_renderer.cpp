#include "kys_gui_renderer.h"
#include "kys_gui_resources.h"
#include "kys_content.h"
#include "kys_content_io.h"
#include "kys_draw.h"
#include "kys_frontend.h"
#include "kys_gui_utils.h"
#include "kys_main.h"
#include "kys_presentation.h"
#include "mods/mod.h"
#include "mods/dragon_fighters.h"
#include "filefunc.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <format>
#include <numbers>
#include <stdexcept>
#include <type_traits>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

namespace kysppc
{

GuiRenderer::GuiRenderer(GameView source, GuiDisplayState& display, GuiAnimationState& clock, GuiPreferences& settings, AudioPlayer& player) : display(display), preferences(settings), audio(player), view(source), animation(clock), gui(std::make_unique<Data>()) { }
GuiRenderer::~GuiRenderer() = default;

SceneImage GuiRenderer::sceneImage() const
{
    auto image = captureSceneImage(view.state);
    if (animation.sceneIdle) image.step = 0;
    // Ambient animation is a display clock. The script-defined current/start/end
    // pictures stay authoritative; rendering never advances those record words.
    for (auto& object : image.objects)
    {
        const int first = object[7], last = object[6];
        if (first < last)
        {
            const unsigned frames = (last - first) / 2 + 1;
            const unsigned initial = object[5] >= first && object[5] <= last ? (object[5] - first) / 2 : 0;
            object[5] = first + 2 * ((initial + animation.ambientFrame) % frames);
        }
    }
    return image;
}

void GuiRenderer::clearBattlePortraits()
{
    gui->presenter.clear(gui->surfaces().screen);
    gui->progressHeads.clear();
    for (auto& group : gui->fSprites)
    {
        group.clear();
    }
    gui->mapDirty = true;
}
const SurfaceResources& GuiRenderer::surfaces() const { return gui->surfaces(); }
bool GuiRenderer::blit(SDL_Surface* from, const SDL_Rect* source, SDL_Surface* to, SDL_Rect* destination)
{ return gui->presenter.blit(from, source, to, destination); }
void GuiRenderer::startTextInput(const SDL_Rect& area) { SDL_StartTextInput(gui->window); SDL_SetTextInputArea(gui->window, &area, 0); }
void GuiRenderer::stopTextInput() { SDL_StopTextInput(gui->window); }

int GuiRenderer::screenWidth()
{
    return gui->surfaces().screen ? gui->surfaces().screen->w : preferences.centerX * 2;
}

int GuiRenderer::screenHeight()
{
    return gui->surfaces().screen ? gui->surfaces().screen->h : preferences.centerY * 2;
}

void GuiRenderer::applyRenderScale()
{
    gui->presenter.setScaleMode(preferences.smooth == 0 ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR);
}

bool GuiRenderer::beginMapTransition()
{
    animation.camera.reset();
    if (!gui->renderer || display.background || display.layers.empty() || !gui->presenter.holdFrame())
    {
        requestFrame();
        return false;
    }
    gui->travelLayer=display.layers.back().id;
    gui->travelStart.reset();
    return true;
}

bool GuiRenderer::mapTransitionActive() const { return gui->travelLayer!=0; }

void GuiRenderer::endMapTransition()
{
    gui->presenter.releaseFrame();
    gui->travelLayer=0;
    gui->travelStart.reset();
}

void GuiRenderer::presentFrame()
{
    if (display.painting || !gui->renderer || !gui->surfaces().screen)
    {
        return;
    }
#ifdef __EMSCRIPTEN__
    const double frameStart = emscripten_get_now();
#endif
    audio.poll();
    if (mapTransitionActive())
    {
        // A new modal (including the quit prompt) always takes priority.
        if (display.layers.empty() || display.layers.back().id!=gui->travelLayer || display.background)
            endMapTransition();
        requestFrame();
    }
    if (display.background || view.state.control.location >= 2) animation.camera.reset();
    if (animation.camera.advance(SDL_GetTicks())) requestFrame();
    if (!display.frameRequested && !display.background && view.state.control.location <= 2 &&
        !preferences.environment.fixedTime && gui->scrolling && gui->map.active())
        requestFrame();
    if (!display.frameRequested) return;
    display.frameRequested = false;
    // The outgoing image remains on the display while the destination
    // loads. Render that destination once, then dissolve on the GPU.
    if (!gui->travelStart || !gui->presenter.repeatFrame(gui->renderer))
    {
        if (gui->hd.enabled()) ensureTerrainResolution();
        repaint();
        if (!gui->presenter.present(gui->renderer))
        {
            endMapTransition();
            return;
        }
    }
    if (mapTransitionActive())
    {
        const auto now=SDL_GetTicks();
        if (!gui->travelStart) gui->travelStart=now;
        // About twelve frames at 60 Hz, with no brightness jump at either
        // endpoint. Starting the clock here excludes the first map load.
        constexpr double durationMs=200.;
        const double t=std::min(1.,double(now-*gui->travelStart)/durationMs);
        const double reveal=t*t*(3-2*t);
        gui->presenter.blendHeldFrame(gui->renderer,Uint8(std::lround(255*(1-reveal))));
        if (t>=1.) endMapTransition();
    }
    SDL_RenderPresent(gui->renderer);
    gui->hd.trim();
#ifdef __EMSCRIPTEN__
    EM_ASM({ Module.gamePresented($0); }, emscripten_get_now() - frameStart);
#endif
}

void GuiRenderer::transBlackScreen()
{

    drawRectangleWithoutFrame(gui->surfaces().screen, 0, 0, preferences.centerX * 2, preferences.centerY * 2, 0, 50);
}

void GuiRenderer::resizeWindow(int w, int h)
{
    endMapTransition();
    auto& gui = *this->gui;
    preferences.resolutionX = w;
    preferences.resolutionY = h;
}

void GuiRenderer::switchFullscreen()
{
    if (!gui->window)
    {
        return;
    }
    bool targetFullscreen = (preferences.fullscreen == 0);
    SDL_SetWindowFullscreen(gui->window, targetFullscreen);

    uint64_t flags = SDL_GetWindowFlags(gui->window);
    preferences.fullscreen = (flags & SDL_WINDOW_FULLSCREEN) ? 1 : 0;
    SDL_GetWindowSize(gui->window, &preferences.resolutionX, &preferences.resolutionY);
    requestFrame();
}

void GuiRenderer::displayImage(const char* fileName, int x, int y)
{

    std::string name(fileName);
    auto [entry, inserted] = gui->surfaces().images.try_emplace(name);
    if (inserted)
    {
        entry->second = loadSurfaceFromFile(checkFileName(view, name));
    }
    SDL_Surface* img = entry->second;
    if (!img)
    {
        return;
    }
    if (x < 0)
    {
        x = preferences.centerX - img->w / 2;
    }
    if (y < 0)
    {
        y = preferences.centerY - img->h / 2;
    }
    SDL_Rect dst = { x, y, img->w, img->h };
    blit(img, nullptr, gui->surfaces().screen, &dst);
}

uint32_t GuiRenderer::colColor(uint8_t num)
{

    if (num * 3 + 2 >= 768)
    {
        return 0;
    }
    return SDL_MapRGB(SDL_GetPixelFormatDetails(gui->surfaces().screen->format),
        SDL_GetSurfacePalette(gui->surfaces().screen),
        gui->aCol[num * 3] * 4, gui->aCol[num * 3 + 1] * 4, gui->aCol[num * 3 + 2] * 4);
}

void GuiRenderer::drawRectangle(SDL_Surface* sur, int x, int y, int w, int h,
    int colorin, uint32_t colorframe, int alpha)
{

    if (!sur)
    {
        return;
    }
    gui->presenter.rectangle({ x, y, w + 1, h + 1 }, colorin, colorframe, alpha, true);
}

void GuiRenderer::drawRectangleWithoutFrame(SDL_Surface* sur, int x, int y, int w, int h, uint32_t color, int alpha)
{
    if (sur)
    {
        gui->presenter.rectangle({ x, y, w, h }, color, 0, alpha, false);
    }
}

// ---- RLE8绘图 ----

bool GuiRenderer::judgeInScreen(int px, int py, int w, int h, int xs, int ys)
{
    auto& gui = *this->gui;
    return (px + w > 0 && px - xs < screenWidth() && py + h > 0 && py - ys < screenHeight());
}

bool GuiRenderer::judgeInScreen(int px, int py, int w, int h, int xs, int ys,
    int xx, int yy, int xw, int yh)
{
    auto& gui = *this->gui;
    return (px + w > xx && px < xx + xw && py + h > yy && py < yy + yh);
}

void GuiRenderer::drawSprite(const char* palette, int num, int px, int py,
    const SpriteGroup& pictures, const char* area, SDL_Surface* target, int shadow)
{
    drawSprite(palette, num, px, py, pictures, area, target, shadow, 0);
}
void GuiRenderer::drawSprite(const char* palette, int num, int px, int py,
    const SpriteGroup& pictures, const char* area, SDL_Surface* target, int shadow, int alpha)
{
    drawSprite(palette, num, px, py, pictures, area, target, shadow, alpha, nullptr, nullptr, 0, 0, 0, 0, 0);
}
int GuiRenderer::drawSprite(const char* palette, int num, int px, int py,
    const SpriteGroup& pictures, const char* area, SDL_Surface* target, int shadow, int alpha,
    char* blocks, const char* position, int widthW, int heightW,
    int depth, uint32_t mixColor, int mixAlpha, int totalPixels, SDL_Point viewport, std::string_view fighter)
{
    if (num < 0 || num >= int(pictures.size()))
    {
        return 0;
    }
    if (!target)
    {
        target = gui->surfaces().screen;
    }
    if (!target)
    {
        return 0;
    }
    if (gui->hd.hasBase() && (target == gui->surfaces().mapGround || target == gui->surfaces().mapBuildings))
    {
        const bool building = target == gui->surfaces().mapBuildings;
        gui->terrain.add({&pictures[num], px, py, depth, building, blocks != nullptr, building ? 1 : 0});
        return 0;
    }
    SpriteDraw draw;
    draw.sprite = &pictures[num];
    draw.x = px;
    draw.y = py;
    if (viewport.x)
    {
        // Keep px/py in the original projection for selecting map variants.
        // The actor stays at the pivot while the ground and cursor pan.
        const bool actor=px==preferences.centerX && py==preferences.centerY &&
            &pictures==&gui->mSprites && num==worldActorPicture();
        const auto pan=actor ? TPosition{} : cameraShift();
        draw.x+=viewport.x/2-preferences.centerX+pan.x;
        draw.y+=viewport.y/2-preferences.centerY+pan.y;
    }
    draw.clip = area ? *reinterpret_cast<const SDL_Rect*>(area) : SDL_Rect{ 0, 0, target->w, target->h };
    draw.shadow = shadow;
    draw.alpha = alpha;
    draw.depth = depth;
    draw.mixColor = mixColor;
    draw.mixAlpha = mixAlpha;
    draw.totalPixels = totalPixels;
    draw.blocks = reinterpret_cast<const int16_t*>(blocks);
    if (position)
    {
        const auto& p = *reinterpret_cast<const TPosition*>(position);
        draw.blockX = p.x;
        draw.blockY = p.y;
    }
    draw.terrain = target != gui->surfaces().screen;
    draw.blockWidth = draw.terrain ? target->w : widthW;
    draw.blockHeight = draw.terrain ? target->h : heightW;
    if (gui->hd.hasBase() || draw.sprite->hd)
    {
        const bool battleScroll = gui->scrolling && view.state.control.location == 2;
        if (blocks && !draw.terrain && battleScroll)
        {
            const auto depthInfo = gui->map.battleDepth();
            if (depthInfo.blocks)
            {
                draw.blocks = depthInfo.blocks;
                draw.blockScale = depthInfo.scale;
                draw.blockWidth = depthInfo.width;
                draw.blockHeight = depthInfo.height;
                draw.blockX = depthInfo.offset.x;
                draw.blockY = depthInfo.offset.y;
            }
        }
        else if (blocks && !draw.terrain && gui->hd.hasBase())
        {
            draw.blockScale = gui->terrain.density;
            draw.blockWidth = gui->surfaces().mapGround->w;
            draw.blockHeight = gui->surfaces().mapGround->h;
        }
        const bool world = &pictures == &gui->mSprites;
        const auto dx = px - preferences.centerX, dy = py - preferences.centerY;
        const auto x = (2 * dy - dx) / 36 + (world ? view.state.exploration.worldX : battleCamera.x);
        const auto y = (2 * dy + dx) / 36 + (world ? view.state.exploration.worldY : battleCamera.y);
        const auto* alternate = draw.sprite->hd ? draw.sprite->hd->fighter(fighter) : nullptr;
        if (alternate) draw.hd = gui->hd.sample(*alternate);
        if (!draw.hd.image)
        {
            alternate = nullptr;
            draw.hd = gui->hd.sample(*draw.sprite, x, y, world || &pictures == &gui->wSprites);
        }
        if (world && gui->environment.collectingWorld())
            gui->environment.place(draw);
        if (&pictures == &gui->sSprites && draw.blocks && !draw.terrain && gui->environment.active())
            gui->environment.player(draw);
        if (draw.blocks && !draw.terrain && draw.hd.image && draw.sprite->hd)
        {
            const auto& art = alternate ? *alternate : *draw.sprite->hd;
            if (preferences.environment.battles() && art.feet)
            {
                if (battleScroll) gui->map.addBattleFighter(draw, *art.feet);
                else gui->environment.fighter(draw, *art.feet);
            }
            if (&pictures == &gui->eSprites && preferences.combat.extras && art.accent)
                draw.accent = &*art.accent;
        }
    }
    if (!draw.hd.image)
    {
        const auto* base=draw.sprite->surface.get();
        if (!base || (base->format==SDL_PIXELFORMAT_INDEX8 && base->w<=1 && base->h<=1)) return 0;
        std::memcpy(draw.palette.data(), palette, draw.palette.size());
    }
    const int height = draw.hd.image ? draw.hd.y : 0;
    gui->presenter.sprite(std::move(draw), target, viewport);
    return height;
}

TPosition GuiRenderer::getPositionOnScreen(int x, int y, int centerX, int centerY)
{
    auto& gui = *this->gui;
    TPosition p;
    p.x = -(x - centerX) * 18 + (y - centerY) * 18 + preferences.centerX;
    p.y = (x - centerX) * 9 + (y - centerY) * 9 + preferences.centerY;
    return p;
}

// ---- 文字绘制 ----

TTF_Font* GuiRenderer::chineseGlyphFont(uint32_t codepoint)
{
    // A BOM in the opening text has no visible glyph in either font.
    if (codepoint != 0xFEFF && !TTF_FontHasGlyph(gui->chineseFont, codepoint))
    {
        if (!gui->fullChineseFontAttempted)
        {
            gui->fullChineseFontAttempted = true;
            gui->fullChineseFont = TTF_OpenFont(checkFileName(view, "resource/chinese-full.ttf").c_str(), preferences.chineseFontSize);
        }
        if (gui->fullChineseFont) return gui->fullChineseFont;
    }
    return gui->chineseFont;
}

void GuiRenderer::drawText(const std::string& word, int xPos, int yPos, uint32_t color)
{

    SDL_Surface* sur = gui->surfaces().screen;
    if (!sur || word.empty())
    {
        return;
    }
    initialFonts();
    if (!gui->chineseFont)
    {
        return;
    }
    std::string text = word;
    if (preferences.simple == 1)
    {
        text = conversion.toSimplified(view, text);
    }

    uint8_t r, g, b;
    SDL_GetRGB(color, SDL_GetPixelFormatDetails(sur->format), SDL_GetSurfacePalette(sur), &r, &g, &b);

    for (size_t i = 0; i < text.size();)
    {
        const uint8_t c = text[i];
        const size_t count = c < 128 ? 1 : c < 0xe0 ? 2 :
            c < 0xf0                                ? 3 :
                                                      4;
        if (i + count > text.size())
        {
            break;
        }
        if (c > 32)
        {
            uint32_t codepoint = c & (count == 1 ? 127 : count == 2 ? 31 :
                                         count == 3                 ? 15 :
                                                                      7);
            for (size_t j = 1; j < count; ++j)
            {
                codepoint = (codepoint << 6) | (text[i + j] & 63);
            }
            const auto glyph = text.substr(i, count);
            gui->presenter.glyph(c < 128 ? gui->englishFont.get() : chineseGlyphFont(codepoint), glyph.c_str(), xPos, yPos + (c < 128 ? 2 : 0), { r, g, b, 255 });
        }
        xPos += count >= 3 ? 20 : 10;
        i += count;
    }
}

void GuiRenderer::drawEngText(const std::string& word, int xPos, int yPos, uint32_t color)
{

    drawText(word, xPos, yPos + 2, color);
}

void GuiRenderer::drawShadowText(const std::string& word, int xPos, int yPos, uint32_t color1, uint32_t color2)
{

    drawText(word, xPos + 1, yPos, color2);
    drawText(word, xPos, yPos, color1);
}

void GuiRenderer::drawEngShadowText(const std::string& word, int xPos, int yPos, uint32_t color1, uint32_t color2)
{

    drawShadowText(word, xPos, yPos, color1, color2);
}

void GuiRenderer::drawBig5Text(const char* str, int xPos, int yPos, uint32_t color)
{

    std::string utf8 = cp950toutf8(str);
    drawText(utf8, xPos, yPos, color);
}

void GuiRenderer::drawBig5ShadowText(const char* word, int xPos, int yPos, uint32_t color1, uint32_t color2)
{

    std::string utf8 = cp950toutf8(word);
    drawText(utf8, xPos + 1, yPos, color2);
    drawText(utf8, xPos, yPos, color1);
}

void GuiRenderer::drawTextWithRectNoUpdate(const std::string& word, int x, int y, int w, uint32_t color1, uint32_t color2)
{

    if (w < 0)
    {
        w = drawLength(word) * 10 + 7;
    }
    drawRectangle(gui->surfaces().screen, x, y, w, 28, 0, colColor(0xFF), 50);
    drawShadowText(word, x + 3, y + 3, color1, color2);
}

static SpriteGroup loadSprites(const std::string& index, const std::string& group, SDL_Palette* palette,
    HdPack* hd = nullptr, const std::string& bank = {}, int firstStance = -1, int stanceEnd = -1)
{
    std::vector<int> offsets;
    std::vector<uint8_t> bytes;
    loadIdxGrp(index, group, offsets, bytes);
    auto sprites = decodeSprites(offsets, bytes, palette, loadSurfaceFromMem);
    if (bank == "battle" || bank.starts_with("fight/"))
        mods::alignDragonFighters(bank, offsets, bytes, sprites, firstStance, stanceEnd);
    if (hd) hd->bind(bank, offsets, bytes, sprites);
    return sprites;
}

void GuiRenderer::readTiles()
{
    gui->palette = SDL_CreatePalette(256);
    SDL_Color colors[256];
    for (int i = 0; i < 256; ++i)
    {
        colors[i] = { uint8_t(gui->aCol[i * 3] * 4), uint8_t(gui->aCol[i * 3 + 1] * 4), uint8_t(gui->aCol[i * 3 + 2] * 4), 255 };
    }
    SDL_SetPaletteColors(gui->palette, colors, 0, 256);
    const auto path = view.content.appPath;
    gui->titleSprites = loadSprites(path + "resource/title.idx", path + "resource/title.grp", gui->palette);
    // Cloud creation needs the count before world sprites are first drawn.
    gui->cPicAmount = int(readBinaryVector<int>(path + "resource/cloud.idx").size());
}

void GuiRenderer::ensureMapTiles(MapTiles tiles)
{
    const auto path = view.content.appPath;
    switch (tiles)
    {
    case MapTiles::World:
        if (gui->mSprites.empty())
        {
            gui->mSprites = loadSprites(path + "resource/mmap.idx", path + "resource/mmap.grp", gui->palette, &gui->hd, "world");
        }
        if (gui->cSprites.empty())
        {
            gui->cSprites = loadSprites(path + "resource/cloud.idx", path + "resource/cloud.grp", gui->palette, &gui->hd, "cloud");
        }
        gui->mPicAmount = int(gui->mSprites.size());
        gui->cPicAmount = int(gui->cSprites.size());
        break;
    case MapTiles::Scene:
        if (gui->sSprites.empty())
        {
            gui->sSprites = loadSprites(path + "resource/sdx", path + "resource/smp", gui->palette, &gui->hd, "scene");
        }
        gui->sPicAmount = int(gui->sSprites.size());
        break;
    case MapTiles::Battle:
        if (gui->wSprites.empty())
        {
            gui->wSprites = loadSprites(path + "resource/wdx", path + "resource/wmp", gui->palette, &gui->hd,
                "battle", view.content.beginBattleRolePic, view.content.itemBeginPic);
        }
        gui->bPicAmount = int(gui->wSprites.size());
        break;
    }
}
int GuiRenderer::ensurePortraits()
{
    if (gui->hSprites.empty())
    {
        const auto path = view.content.appPath + "resource/hdgrp";
        std::vector<int> ends;
        std::vector<uint8_t> bytes;
        loadIdxGrp(path + ".idx", path + ".grp", ends, bytes);
        gui->hSprites = decodeSprites(ends, bytes, gui->palette, loadSurfaceFromMem);
        gui->hd.bind("head", ends, bytes, gui->hSprites);
        // Only use Dragon's special classic fallbacks for the corresponding
        // original records. Custom portraits in another hdgrp take precedence.
        auto matches = [&](size_t id, uint32_t crc) {
            if (id >= ends.size()) return false;
            const int start = id ? ends[id-1] : 0, end = ends[id];
            return start >= 0 && end > start && size_t(end) <= bytes.size()
                && SDL_crc32(0, bytes.data()+start, end-start) == crc;
        };
        auto looseMatches = [&](int id, uint32_t crc) {
            const auto image = readBinaryVector<uint8_t>(std::format("{}head/{}.png", view.content.appPath, id));
            return !image.empty() && SDL_crc32(0, image.data(), image.size()) == crc;
        };
        // Never borrow or suppress a modder's replacement loose PNG.
        gui->packedNinja = matches(93, 2954808100u) && looseMatches(93, 0xe47a7040u);
        const bool youJu = looseMatches(111, 0xdefc5e0bu);
        gui->looseYouJu = youJu && matches(140, 2424905194u) && looseMatches(140, 0x448d5c87u);
        gui->packedInnkeeper = youJu && matches(111, 4014190679u);
    }
    return int(gui->hSprites.size());
}
void GuiRenderer::ensureEffects()
{
    if (gui->eSprites.empty())
    {
        gui->eSprites = loadSprites(view.content.appPath + "resource/eft.idx", view.content.appPath + "resource/eft.grp", gui->palette, &gui->hd, "eft");
    }
    gui->ePicAmount = int(gui->eSprites.size());
}

void GuiRenderer::initialFonts()
{
    if (gui->chineseFont)
    {
        return;
    }
    gui->chineseFont = TTF_OpenFont(checkFileName(view, preferences.chineseFontPath).c_str(), preferences.chineseFontSize);
    gui->englishFont = TTF_OpenFont(checkFileName(view, preferences.englishFontPath).c_str(), preferences.englishFontSize);
    SDL_Color white = { 255, 255, 255, 255 };
    SurfacePtr textOwner(TTF_RenderText_Solid(gui->chineseFont, " ", 1, white), SurfaceDeleter{ });
    SDL_Surface* text = textOwner.get();
    if (text)
    {
        preferences.chineseFontSpaceWidth = text->w;
    }
}

void GuiRenderer::cloudCreateOnSide(int num)
{
    auto& gui = *this->gui;
    if (num < 0 || num >= preferences.cloudAmount)
    {
        return;
    }
    if ((int)gui.cloud.size() <= num)
    {
        gui.cloud.resize(num + 1);
    }
    gui.cloud[num].Picnum = visualRandom() % std::max(1, gui.cPicAmount);
    gui.cloud[num].Shadow = 0;
    gui.cloud[num].Alpha = 10 + visualRandom() % 50;
    gui.cloud[num].mixColor = (uint32_t)(visualRandom() % 256) + ((uint32_t)(visualRandom() % 256) << 8)
        + ((uint32_t)(visualRandom() % 256) << 16) + ((uint32_t)(visualRandom() % 256) << 24);
    gui.cloud[num].mixAlpha = 10 + visualRandom() % 50;
    gui.cloud[num].Positionx = 0;
    gui.cloud[num].Positiony = visualRandom() % 8640;
    gui.cloud[num].Speedx = 1 + visualRandom() % 3;
    gui.cloud[num].Speedy = 0;
}

void GuiRenderer::cloudCreate(int num)
{
    auto& gui = *this->gui;
    cloudCreateOnSide(num);
    if (num >= 0 && num < (int)gui.cloud.size())
    {
        gui.cloud[num].Positionx = visualRandom() % 17280;
    }
}

void GuiRenderer::changeCol()
{

    uint32_t now = SDL_GetTicks();
    if (preferences.nightEffect == 1)
    {
        preferences.nowTime += 0.3;
        if (preferences.nowTime > 1440)
        {
            preferences.nowTime = 0;
        }
        double p = preferences.nowTime / 1440.0;
        if (p > 0.5)
        {
            p = 1.0 - p;
        }
        double p0 = 0.6 + p;
        double p1 = 0.6 + p;
        double p2 = 1.0 - 0.4 / 1.3 + p / 1.3;
        for (int i = 0; i < 256; i++)
        {
            int b = i * 3;
            gui->aCol1[b] = (uint8_t)std::min((int)(gui->aCol2[b] * p0), 63);
            gui->aCol1[b + 1] = (uint8_t)std::min((int)(gui->aCol2[b + 1] * p1), 63);
            gui->aCol1[b + 2] = (uint8_t)std::min((int)(gui->aCol2[b + 2] * p2), 63);
        }
        memcpy(gui->aCol, gui->aCol1, 768);
    }

    int add0 = 0xE0;
    int len = 8;
    int a = now / 200 % len;
    memcpy(gui->aCol + add0 * 3 + a * 3, gui->aCol1 + add0 * 3, (len - a) * 3);
    memcpy(gui->aCol + add0 * 3, gui->aCol1 + add0 * 3 + (len - a) * 3, a * 3);

    add0 = 0xF4;
    len = 9;
    a = now / 200 % len;
    memcpy(gui->aCol + add0 * 3 + a * 3, gui->aCol1 + add0 * 3, (len - a) * 3);
    memcpy(gui->aCol + add0 * 3, gui->aCol1 + add0 * 3 + (len - a) * 3, a * 3);
    refreshPalette();
}

void GuiRenderer::refreshPalette()
{
    if (!gui->palette)
    {
        return;
    }
    SDL_Color colors[256];
    for (int i = 0; i < 256; ++i)
    {
        colors[i] = { uint8_t(gui->aCol[i * 3] * 4), uint8_t(gui->aCol[i * 3 + 1] * 4), uint8_t(gui->aCol[i * 3 + 2] * 4), 255 };
    }
    if (std::memcmp(colors, gui->palette->colors, sizeof(colors)) == 0)
    {
        return;
    }
    SDL_SetPaletteColors(gui->palette, colors, 0, 256);
    if (!gui->hd.hasBase() || gui->terrain.usesPalette) gui->mapDirty = true;
    gui->environment.paletteChanged();
}

void GuiRenderer::invalidateMap()
{
    gui->environment.invalidate();
    gui->map.reset();
    gui->scrolling=false;
    gui->presenter.clear(gui->surfaces().screen);
    gui->mapDirty = true;
}

void GuiRenderer::tic()
{
    auto& gui = *this->gui;
    gui.timerStart = SDL_GetTicksNS();
}

void GuiRenderer::toc()
{
    auto& gui = *this->gui;
    uint64_t now = SDL_GetTicksNS();
    kyslog("toc: %llu ms", (unsigned long long)(now - gui.timerStart) / 1000000);
}

void GuiRenderer::prepareBattleMap(const BattleSceneImage& scene)
{
    if (scene.terrain)
    {
        if (!gui->battleSnapshotPrepared || gui->mapDirty || gui->activeScene >= 0)
        {
            initialBFieldImage(*scene.terrain);
            gui->displayedBattleMap = -1;
            gui->battleSnapshotPrepared = true;
        }
    }
    else if (scene.map >= 0 && (gui->displayedBattleMap != scene.map || gui->mapDirty || gui->activeScene >= 0))
    {
        const int offset = scene.map ? view.content.battleFieldOffsets.at(scene.map - 1) / 2 : 0;
        BattleMapImage map;
        if (offset < 0 || size_t(offset) + sizeof(map) / 2 > view.content.battleFields.size())
        {
            return;
        }
        std::memcpy(map.tiles, view.content.battleFields.data() + offset, sizeof(map.tiles));
        initialBFieldImage(map);
        gui->displayedBattleMap = scene.map;
    }
}

void GuiRenderer::beginBattlePresentation() { gui->battleSnapshotPrepared = false; }
void GuiRenderer::endBattlePresentation()
{
    // Snapshot terrain is valid only for the presentation that supplied it.
    if (gui->battleSnapshotPrepared) gui->mapDirty = true;
    gui->battleSnapshotPrepared = false;
}

void GuiRenderer::advanceSceneAnimation()
{
    ++animation.ambientFrame;
    gui->sceneAnimationDirty |= preferences.sceneAnimationMode != 0;
    changeCol();
}

void GuiRenderer::prepareBattleAssets(const BattleStartedEvent& started)
{
    gui->presenter.clear(gui->surfaces().screen);
    // Captures prepare successive action and effect snapshots. Keep only
    // banks shared by the current roster instead of decoding them per event.
    std::array<bool, std::extent_v<decltype(gui->fSprites)>> used{};
    gui->progressHeads.clear();
    if (started.progress) gui->progressHeads.reserve(started.scene.actors.size());
    for (size_t actor = 0; actor < started.scene.actors.size(); ++actor)
    {
        const auto& image = started.scene.actors[actor];
        const int head = image.role.HeadNum;
        if (started.progress)
            gui->progressHeads.emplace_back(head, view.content.portraitVariant(image.actor.rnum, image.role));
        // Only the original HeadNum selects a fight archive.
        if (head < 0 || head >= int(std::size(gui->fSprites))) continue;
        used[head] = true;
        if (gui->fSprites[head].empty())
        {
            const auto path = std::format("{}fight/fight{:03d}", view.content.appPath, head);
            gui->fSprites[head] = loadSprites(path + ".idx", path + ".grp", gui->palette, &gui->hd, "fight/" + std::to_string(head));
        }
        gui->hd.prefetchGroup(gui->fSprites[head]);
    }
    for (size_t i=0; i<used.size(); ++i)
        if (!used[i]) gui->fSprites[i].clear();
    ensureEffects();
    gui->hd.prefetchGroup(gui->eSprites);
}

void GuiRenderer::initializeWindow()
{
    gui->initializeVideo();

    // 初始化视频
    srand((unsigned)time(nullptr));
    const auto screenFlag = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    gui->window = SDL_CreateWindow(preferences.title.c_str(), preferences.resolutionX, preferences.resolutionY, screenFlag);
    if (!gui->window) throw std::runtime_error(SDL_GetError());
    if (preferences.cellPhone == 1)
    {
        SDL_SetWindowFullscreen(gui->window, true);
        preferences.fullscreen = 1;
    }
    else if (preferences.fullscreen != 0)
    {
        SDL_SetWindowFullscreen(gui->window, true);
        preferences.fullscreen = 1;
    }
    SDL_GetWindowSize(gui->window, &preferences.resolutionX, &preferences.resolutionY);
    kyslog(std::format("Window size: {}x{}", preferences.resolutionX, preferences.resolutionY).c_str());

    const char* rendererName = "direct3d";
#ifdef _WIN32
    if (preferences.rendererDriverIndex == 1)
    {
        rendererName = "opengl";
    }
    if (preferences.rendererDriverIndex == 2)
    {
        rendererName = "software";
    }
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "direct3d,direct3d12,direct3d11,opengl,software");
#elif defined(__EMSCRIPTEN__)
    rendererName = "opengles2";
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengles2,software");
#else
    rendererName = "opengles2";
    if (preferences.rendererDriverIndex == 1)
    {
        rendererName = "opengl";
    }
    if (preferences.rendererDriverIndex == 2)
    {
        rendererName = "software";
    }
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengles2,opengl,software");
#endif
    gui->renderer = SDL_CreateRenderer(gui->window, rendererName);
    if (!gui->renderer) throw std::runtime_error(SDL_GetError());
    initializeSurfaces();
}

void GuiRenderer::initializeSurfaces()
{
    gui->initializeFonts();
    gui->mutex = SDL_CreateMutex();
    if (!gui->mutex) throw std::runtime_error(SDL_GetError());
    gui->surfaces().screen = SDL_CreateSurface(preferences.centerX * 2, preferences.centerY * 2,
        SDL_GetPixelFormatForMasks(32, rMask, gMask, bMask, aMask));
    if (!gui->surfaces().screen) throw std::runtime_error(SDL_GetError());
    applyRenderScale();
    gui->imageWidth = (36 * 32 + preferences.centerX) * 2;
    gui->imageHeight = (18 * 32 + preferences.centerY) * 2;
    ensureTerrainResolution();
}

void GuiRenderer::ensureTerrainResolution()
{
    int w = gui->imageWidth, h = gui->imageHeight;
    if (gui->hd.enabled())
    {
        int outputWidth = preferences.resolutionX, outputHeight = preferences.resolutionY;
        if (gui->renderer) SDL_GetRenderOutputSize(gui->renderer, &outputWidth, &outputHeight);
        outputWidth = std::max(outputWidth, outputHeight * screenWidth() / screenHeight());
        const auto next = std::clamp((outputWidth + screenWidth()-1)/screenWidth(), 2, 4);
        gui->hd.setDensity(next);
        // A standalone combat pack still filters its sprites for the display.
        // Keep the classic map dimensions and 1:1 depth coordinates in that case.
        if (gui->surfaces().mapGround && (!gui->hd.hasBase() || next == gui->terrain.density)) return;
        if (gui->hd.hasBase())
        {
            invalidateMap();
            gui->surfaces().mapBuildings.reset();
            gui->terrain.configure(screenWidth(), screenHeight(), outputWidth);
            w = gui->terrain.width * gui->terrain.density;
            h = gui->terrain.height * gui->terrain.density;
        }
    }
    gui->surfaces().mapGround = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
    if (!gui->surfaces().mapGround)
    {
        throw std::runtime_error(SDL_GetError());
    }
    gui->blockImg.resize(size_t(w) * h, 0);
}

void GuiRenderer::captureFrame(SDL_Surface* output)
{
    SDL_FillSurfaceRect(output, nullptr, 0xff000000);
    repaint();
    gui->presenter.execute(output);
    gui->hd.trim();
}

void GuiRenderer::updateEnvironment(std::string notice)
{
    const bool active = gui->environment.active();
    gui->environment.setOptions(preferences.environment);
    gui->map.reset();
    gui->scrolling=false;
    if (active != gui->environment.active()) invalidateMap();
    if (!notice.empty())
    {
        display.environmentNotice = std::move(notice);
        display.environmentNoticeUntil = SDL_GetTicks() + 1600;
    }
    requestFrame();
}

Weather GuiRenderer::currentWeather() const
{
    return gui->scrolling && view.state.control.location<=2 ? gui->map.weather() : gui->environment.weather();
}

void GuiRenderer::loadVirtualKeys()
{
    gui->surfaces().virtualKeyU = loadSurfaceFromFile(checkFileName(view, "resource/u.png"));
    gui->surfaces().virtualKeyD = loadSurfaceFromFile(checkFileName(view, "resource/d.png"));
    gui->surfaces().virtualKeyL = loadSurfaceFromFile(checkFileName(view, "resource/l.png"));
    gui->surfaces().virtualKeyR = loadSurfaceFromFile(checkFileName(view, "resource/r.png"));
    gui->surfaces().virtualKeyA = loadSurfaceFromFile(checkFileName(view, "resource/a.png"));
    gui->surfaces().virtualKeyB = loadSurfaceFromFile(checkFileName(view, "resource/b.png"));
}

void GuiRenderer::loadInterfaceAssets()
{
    gui->hd.open(view.content.appPath, preferences.artwork, preferences.combat,
                 view.content.beginBattleRolePic, view.content.itemBeginPic);
    preferences.environment.discover(view.content.appPath, gui->hd.hasBase());
    gui->environment.open(preferences.environment);
    constexpr size_t paletteByteCount = 256 * 3;
    readFileInto(std::as_writable_bytes(std::span{gui->aCol}.first(paletteByteCount)), view.content.appPath + "resource/mmap.col");
    memcpy(gui->aCol1, gui->aCol, 768);
    memcpy(gui->aCol2, gui->aCol, 768);

    gui->surfaces().itemSurface.resize(999);

    readTiles();
}

void GuiRenderer::advanceClouds()
{
    for (int i = 0; i < preferences.cloudAmount && i < (int)gui->cloud.size(); i++)
    {
        gui->cloud[i].Positionx += gui->cloud[i].Speedx;
        gui->cloud[i].Positiony += gui->cloud[i].Speedy;
        if (gui->cloud[i].Positionx > 17279 || gui->cloud[i].Positionx < 0 || gui->cloud[i].Positiony > 8639 || gui->cloud[i].Positiony < 0)
        {
            cloudCreateOnSide(i);
        }
    }

}

void GuiRenderer::writePalette(const PaletteWriteEvent& cue)
{
        if (cue.offset >= 0 && cue.offset + 1 < sizeof(gui->aCol))
            for (auto* palette : {gui->aCol, gui->aCol1, gui->aCol2})
                std::memcpy(palette + cue.offset, &cue.value, sizeof(uint16_t));
        refreshPalette();
}

// ---- 贴图绘制包装 ----

void GuiRenderer::drawTitlePic(int num, int px, int py)
{

    if (const char* menuImage = mods::active(view).titleMenuImage(); menuImage && num >= 0 && num <= 3)
    {
        auto& labels = gui->surfaces().titleLabels;
        if (!labels) labels = loadSurfaceFromFile(checkFileName(view, menuImage));
        if (labels && labels->h % 3 == 0)
        {
            SDL_SetSurfaceBlendMode(labels, SDL_BLENDMODE_BLEND);
            SDL_SetSurfaceColorMod(labels, num == 0 ? 195 : 255, num == 0 ? 73 : 115, num == 0 ? 53 : 77);
            for (int row = num == 0 ? 0 : num - 1; row < (num == 0 ? 3 : num); ++row)
            {
                SDL_Rect source = { 0, row * labels->h / 3, labels->w, labels->h / 3 };
                SDL_Rect target = { px, py + (num == 0 ? row * 20 : 0), 84, 20 };
                gui->presenter.blitScaled(labels, &source, gui->surfaces().screen, &target);
            }
            return;
        }
    }
    // 主标题图使用 smp 贴图
    if (num < 0 || num >= int(gui->titleSprites.size()))
    {
        return;
    }
    drawSprite((const char*)gui->aCol, num, px, py, gui->titleSprites,
        nullptr, nullptr, 0, 0);
}

void GuiRenderer::drawMPic(int num, int px, int py)
{

    drawMPic(num, px, py, 0, 0, 0, 0);
}

void GuiRenderer::drawMPic(int num, int px, int py, int shadow, int alpha, uint32_t mixColor, int mixAlpha)
{

    drawMPic(num, px, py, shadow, alpha, mixColor, mixAlpha, 0);
}

void GuiRenderer::drawMPic(int num, int px, int py, int shadow, int alpha, uint32_t mixColor, int mixAlpha, int totalpix)
{

    ensureMapTiles(MapTiles::World);
    if (num < 0 || num >= gui->mPicAmount)
    {
        return;
    }
    drawSprite((const char*)gui->aCol, num, px, py, gui->mSprites,
        nullptr, nullptr, shadow, alpha,
        nullptr, nullptr, 0, 0, 4096, mixColor, mixAlpha, totalpix);
}

void GuiRenderer::drawSPic(int num, int px, int py, int xx, int yy, int xw, int yh)
{

    drawSPic(num, px, py, xx, yy, xw, yh, 0, 0, 0, 0);
}

void GuiRenderer::drawSPic(int num, int px, int py, int xx, int yy, int xw, int yh, int shadow, int alpha)
{

    drawSPic(num, px, py, xx, yy, xw, yh, shadow, alpha, 0, 0);
}

void GuiRenderer::drawSPic(int num, int px, int py, int xx, int yy, int xw, int yh, int shadow, int alpha, uint32_t mixColor, int mixAlpha)
{

    ensureMapTiles(MapTiles::Scene);
    if (num < 0 || num >= gui->sPicAmount)
    {
        return;
    }
    drawSprite((const char*)gui->aCol, num, px, py, gui->sSprites,
        nullptr, gui->surfaces().screen,
        shadow, alpha, nullptr, nullptr, 0, 0, 0, mixColor, mixAlpha);
}

void GuiRenderer::drawSPic(int num, int px, int py, int shadow, int alpha, int depth, uint32_t mixColor, int mixAlpha)
{

    ensureMapTiles(MapTiles::Scene);
    if (num < 0 || num >= gui->sPicAmount)
    {
        return;
    }
    if (num == 1941)
    {
        num = 0;
        py -= 50;
    }
    drawSprite((const char*)gui->aCol, num, px, py, gui->sSprites,
        nullptr, nullptr, shadow, alpha,
        (char*)gui->blockImg.data(), (const char*)&gui->blockScreen,
        gui->imageWidth, gui->imageHeight, depth, mixColor, mixAlpha);
}

void GuiRenderer::initialSPic(int num, int px, int py, SDL_Surface* img,
    char* blockW, int depth, uint32_t mixColor, int mixAlpha)
{

    ensureMapTiles(MapTiles::Scene);
    if (num < 0 || num >= gui->sPicAmount)
    {
        return;
    }
    drawSprite((const char*)gui->aCol, num, px, py, gui->sSprites,
        nullptr, img,
        0, 0, blockW, nullptr, 0, 0, depth, mixColor, mixAlpha);
}

// 带裁剪区域的InitialSPic - 匹配Pascal版 InitialSPic(num, px, py, x, y, w, h, needBlock, depth, temp)
void GuiRenderer::initialSPic(int num, int px, int py, int areaX, int areaY, int areaW, int areaH,
    int needBlock, int depth, int layer)
{

    ensureMapTiles(MapTiles::Scene);
    if (num < 0 || num >= gui->sPicAmount)
    {
        return;
    }
    SDL_Surface* pImg = gui->surfaces().mapGround;
    char* pBlock = (char*)gui->blockImg.data();
    if (!pImg)
    {
        return;
    }
    if (areaX + areaW > gui->imageWidth)
    {
        areaW = gui->imageWidth - areaX - 1;
    }
    if (areaY + areaH > gui->imageHeight)
    {
        areaH = gui->imageHeight - areaY - 1;
    }
    SDL_Rect area = { areaX, areaY, areaW, areaH };
    if (num == 1941)
    {
        num = 0;
        py -= 50;
    }
    if (gui->hd.hasBase())
    {
        gui->terrain.add({&gui->sSprites[num], px, py, depth, false, needBlock != 0, layer});
        return;
    }
    if (needBlock != 0)
    {
        drawSprite((const char*)gui->aCol, num, px, py, gui->sSprites,
            (const char*)&area, pImg,
            0, 0, pBlock, nullptr, 0, 0, depth, 0, 0);
    }
    else
    {
        drawSprite((const char*)gui->aCol, num, px, py, gui->sSprites,
            (const char*)&area, pImg,
            0);
    }
}

SDL_Surface* GuiRenderer::loosePortrait(int num)
{
    auto [it, fresh] = gui->surfaces().headSurface.try_emplace(num);
    if (fresh)
    {
        const auto path = std::format("{}head/{}.png", view.content.appPath, num);
        if (filefunc::fileExist(path)) it->second = loadSurfaceFromFile(path);
    }
    return it->second.get();
}

void GuiRenderer::drawRolePortrait(int id, const TRole& role, int px, int py)
{
    drawHeadPic(role.HeadNum, px, py, view.content.portraitVariant(id, role));
}

void GuiRenderer::drawHeadPic(int num, int px, int py, std::string_view variant)
{
    SDL_Surface* target = gui->surfaces().screen;
    if (num < 0 || !target) return;
    const auto* sprite = num < ensurePortraits() ? &gui->hSprites[num] : nullptr;
    auto draw = [&](HdSample hd) {
        SpriteDraw command;
        command.sprite = sprite;
        command.hd = std::move(hd);
        command.x = px;
        command.y = py;
        command.clip = {0, 0, target->w, target->h};
        if (!command.hd.image) std::memcpy(command.palette.data(), gui->aCol1, command.palette.size());
        gui->presenter.sprite(std::move(command), target);
    };
    auto blitLoose = [&](int id) {
        SDL_Surface* image = loosePortrait(id);
        if (!image) return false;
        SDL_Rect dest = {px, py - 60, image->w, image->h};
        return blit(image, nullptr, target, &dest);
    };

    if (!variant.empty())
    {
        if (sprite && sprite->hd)
        {
            auto hd = gui->hd.sample(*sprite->hd, 0, 0, false, variant);
            if (hd.image) return draw(std::move(hd));
        }
        // DOS 93 is a ninja. The loose 93.png depicts 李沅芷. Conversely
        // only the loose 111.png depicts 游駒, the packed 111 is an innkeeper.
        if (variant == "ninja" && num == 93 && gui->packedNinja && sprite && sprite->surface)
            return draw({});
        if (variant == "you-ju" && num == 140 && gui->looseYouJu && blitLoose(111)) return;
    }
    // Literal script requests and unmatched roles retain numbered lookup.
    if (sprite && sprite->hd)
    {
        auto hd = gui->hd.sample(*sprite);
        if (hd.image) return draw(std::move(hd));
    }
    // H111 is an innkeeper in hdgrp and in script 1002. The shipped loose
    // file belongs to R111, whose physical fight archive is actually H140.
    if (num == 111 && gui->packedInnkeeper && view.content.dialoguePortraits && sprite && sprite->surface)
        return draw({});
    if (!blitLoose(num) && sprite && sprite->surface) draw({});
}

void GuiRenderer::drawIPic(int num, int px, int py)
{

    drawIPic(num, px, py, 0, 0, 0, 0);
}

void GuiRenderer::drawIPic(int num, int px, int py, int shadow, int alpha, uint32_t mixColor, int mixAlpha)
{

    if (num < 0)
    {
        return;
    }
    std::string str = view.content.appPath + "item/" + std::to_string(num) + ".png";
    if (filefunc::fileExist(str))
    {
        auto& cache = gui->surfaces().itemSurface;
        if (size_t(num) >= cache.size())
        {
            cache.resize(size_t(num) + 1);
        }
        if (!cache[num])
        {
            cache[num] = loadSurfaceFromFile(str);
        }
        SDL_Surface* image = cache[num];
        if (image)
        {
            SDL_Rect dest = { px, py, image->w, image->h };
            blit(image, nullptr, gui->surfaces().screen, &dest);
        }
    }
    else
    {
        drawMPic(view.content.itemBeginPic + num, px, py, shadow, alpha, mixColor, mixAlpha);
    }
}

void GuiRenderer::drawBPic(int num, int px, int py, int shadow)
{

    drawBPic(num, px, py, shadow, 0, 0, 0, 0);
}

void GuiRenderer::drawBPic(int num, int px, int py, int shadow, int alpha)
{

    drawBPic(num, px, py, shadow, alpha, 0, 0, 0);
}

void GuiRenderer::drawBPic(int num, int px, int py, int shadow, int alpha, uint32_t mixColor, int mixAlpha)
{

    drawBPic(num, px, py, shadow, alpha, 0, mixColor, mixAlpha);
}

void GuiRenderer::drawBPic(int num, int px, int py, int shadow, int alpha, int depth, uint32_t mixColor, int mixAlpha)
{

    ensureMapTiles(MapTiles::Battle);
    // 战斗图使用 WIdx/WPic (wdx/wmp), 严格按Pascal版
    if (num <= 0 || num >= gui->bPicAmount)
    {
        return;
    }
    drawSprite((const char*)gui->aCol, num, px, py, gui->wSprites,
        nullptr, nullptr,
        shadow, alpha,
        (char*)gui->blockImg.data(), (const char*)&gui->blockScreen,
        gui->imageWidth, gui->imageHeight,
        depth, mixColor, mixAlpha);
}

void GuiRenderer::initialBPic(int num, int px, int py, SDL_Surface* img,
    char* blockW, int depth, uint32_t mixColor, int mixAlpha)
{

    ensureMapTiles(MapTiles::Battle);
    if (num <= 0 || num >= gui->bPicAmount)
    {
        return;
    }
    drawSprite((const char*)gui->aCol, num, px, py, gui->wSprites,
        nullptr, img,
        0, 0, blockW, nullptr, 0, 0, depth, mixColor, mixAlpha);
}

void GuiRenderer::drawEPic(int num, int px, int py)
{

    ensureEffects();
    if (num < 0 || num >= gui->ePicAmount)
    {
        return;
    }
    drawSprite((const char*)gui->aCol, num, px, py, gui->eSprites,
        nullptr, nullptr, 0, 0);
}

void GuiRenderer::drawEPic(int num, int px, int py, int shadow, int alpha, int depth, uint32_t mixColor, int mixAlpha)
{

    ensureEffects();
    if (num < 0 || num >= gui->ePicAmount)
    {
        return;
    }
    drawSprite((const char*)gui->aCol, num, px, py, gui->eSprites,
        nullptr, gui->surfaces().screen,
        shadow, alpha,
        (char*)gui->blockImg.data(), (const char*)&gui->blockScreen,
        gui->imageWidth, gui->imageHeight,
        depth, mixColor, mixAlpha);
}

int GuiRenderer::drawFighter(const BattleActorImage& image, int num, TPosition pos, int alpha, int depth,
                             uint32_t mixColor, int mixAlpha, bool wmp)
{
    const int head = image.role.HeadNum;
    if (wmp)
    {
        ensureMapTiles(MapTiles::Battle);
        if (num <= 0 || num >= gui->bPicAmount) return 0;
    }
    else if (size_t(head) >= std::size(gui->fSprites)) return 0;
    return drawSprite((const char*)gui->aCol, num, pos.x, pos.y, wmp ? gui->wSprites : gui->fSprites[head],
        nullptr, gui->surfaces().screen, 0, alpha,
        (char*)gui->blockImg.data(), (const char*)&gui->blockScreen,
        gui->imageWidth, gui->imageHeight,
        depth, mixColor, mixAlpha, 0, {}, mods::dragonFighterVariant(image));
}

void GuiRenderer::drawCPic(int num, int px, int py, int shadow, int alpha)
{

    if (num < 0 || num >= gui->cPicAmount)
    {
        return;
    }
    drawSprite((const char*)gui->aCol, num, px, py, gui->cSprites,
        nullptr, nullptr, shadow, alpha);
}

void GuiRenderer::drawCPic(int num, int px, int py, int shadow, int alpha, uint32_t mixColor, int mixAlpha)
{

    if (num < 0 || num >= gui->cPicAmount)
    {
        return;
    }
    const auto extent=worldView();
    drawSprite((const char*)gui->aCol, num, px, py, gui->cSprites,
        nullptr, nullptr, shadow, alpha,
        nullptr, nullptr, 0, 0, 0, mixColor, mixAlpha,0,{extent.width,extent.height});
}

// ---- 主绘制调度 ----

void GuiRenderer::redraw()
{
    gui->presenter.clear(gui->surfaces().screen);

    switch (view.state.control.location)
    {
    case 0: drawMMap(); break;
    case 1: drawScene(); break;
    case 2: drawBField(); break;
    case 3:
        gui->presenter.fill(gui->surfaces().screen, nullptr, 0xff000000);
        displayImage("resource/open.png", preferences.openPicPosition.x, preferences.openPicPosition.y);
        drawVirtualKey();
        break;
    case 4:
        gui->presenter.fill(gui->surfaces().screen, nullptr, 0xff000000);
        displayImage("resource/dead.png", preferences.openPicPosition.x, preferences.openPicPosition.y);
        break;
    }
}

void GuiRenderer::repaint()
{
    if (display.painting)
    {
        return;
    }
    display.painting = true;
    struct Reset
    {
        GuiDisplayState& s;
        ~Reset() { s.painting = false; }
    } reset{ display };
    gui->presenter.clear(gui->surfaces().screen);
    if (display.background)
    {
        display.background();
    }
    else
    {
        redraw();
        // Only keyboard changes set a notice. Keep it behind script text and
        // menus, and out of native captures and scripted background frames.
        const int location = view.state.control.location;
        if ((location == 0 || location == 1 || (location==2 && preferences.environment.battles())) &&
            SDL_GetTicks() < display.environmentNoticeUntil)
        {
            const auto& text = display.environmentNotice;
            const int width = drawLength(text) * 10 + 20;
            const int x = (screenWidth() - width) / 2;
            drawRectangleWithoutFrame(gui->surfaces().screen, x, 12, width, 30, 0x101b21, 78);
            drawShadowText(text, x+10, 16, 0xffe6b3, 0x0a1013);
        }
    }
    paintScriptOverlays();
    for (const auto& layer : display.layers)
    {
        layer.paint();
    }
}

void GuiRenderer::paintScriptOverlays()
{
    for (const auto& overlay : display.script)
    {
        std::visit([&](const auto& cue)
            {
                using T = std::decay_t<decltype(cue)>;
                if constexpr (std::is_same_v<T, ScriptTextEvent>)
                {
                    drawShadowText(cue.text, cue.x, cue.y, colColor(cue.foreground), colColor(cue.background));
                }
                else if constexpr (std::is_same_v<T, ScriptRectangleEvent>)
                {
                    drawRectangle(gui->surfaces().screen, cue.x, cue.y, cue.width, cue.height, 0, colColor(255), 50);
                }
                else
                {
                    if (cue.kind == 0)
                    {
                        if (cue.world)
                        {
                            drawMPic(cue.picture / 2, cue.x, cue.y);
                        }
                        else
                        {
                            drawSPic(cue.picture / 2, cue.x, cue.y, 0, 0, screenWidth(), screenHeight());
                        }
                    }
                    else if (cue.kind == 1)
                    {
                        drawHeadPic(cue.picture, cue.x, cue.y);
                    }
                    else if (cue.kind == 2)
                    {
                        displayImage(std::format("{}pic/{}.png", view.content.appPath, cue.picture).c_str(), cue.x, cue.y);
                    }
                }
            },
            overlay);
    }
}

int GuiRenderer::worldActorPicture() const
{
    const auto& travel = view.state.exploration;
    if (travel.inShip != 0)
        return 3715 + travel.worldFacing * 4 + (animation.mainMapStep + 1) / 2;
    if (animation.mainMapStill != 0)
        return 2528 + travel.worldFacing * 6 + animation.mainMapStep;
    return 2501 + travel.worldFacing * 7 + animation.mainMapStep;
}

WorldView GuiRenderer::worldView() const
{
    const auto zoom=preferences.worldZoom.value_or(defaultWorldZoom(gui->hd.hasBase()));
    return {zoom,preferences.centerX,preferences.centerY};
}

void GuiRenderer::zoomWorld(int direction)
{
    if (view.state.control.location!=0 || mapTransitionActive()) return;
    const auto initial=defaultWorldZoom(gui->hd.hasBase());
    const auto current=preferences.worldZoom.value_or(initial);
    const auto next=adjustWorldZoom(current,direction,initial);
    if (next==current) return;
    preferences.worldZoom=next;
    requestFrame();
}

void GuiRenderer::drawWorldSprite(int num, TPosition position, int alpha)
{
    const auto extent=worldView();
    drawSprite((const char*)gui->aCol,num,position.x,position.y,gui->mSprites,
        nullptr,nullptr,0,alpha,nullptr,nullptr,0,0,4096,0,0,0,{extent.width,extent.height});
}

// Match the 2x material grid to a whole number of art pixels on both
// maps. SDL scales the composited crop just once at the display boundary.
static int mapScale(int width,int height,int w,int h)
{
    return width>2*w || height>2*h ? 4 : 2;
}

void GuiRenderer::drawMMap()
{
    ensureMapTiles(MapTiles::World);
    if (!gui->surfaces().screen) return;
    const auto& pos=view.state.exploration;
    const auto pan=cameraShift();
    const auto extent=worldView();
    const int w=extent.width, h=extent.height;
    int width=preferences.resolutionX, height=preferences.resolutionY;
    if (gui->renderer) SDL_GetRenderOutputSize(gui->renderer,&width,&height);
    // The zoomed map may need a sharper mip than menus or scene terrain.
    const int density=mapScale(width,height,w,h);
    if (gui->hd.hasBase()) gui->hd.setDensity(density);
    gui->scrolling=gui->renderer && !preferences.bigPngTile && gui->environment.active() &&
        gui->map.drawWorld(view.content,gui->mSprites,gui->hd,gui->environment,preferences.environment,
                        gui->presenter,pos.worldX,pos.worldY,worldActorPicture(),pan,
                        w,h,density);
    if (!gui->scrolling)
    {
        gui->environment.beginWorld(w,h,pos.worldX,pos.worldY,worldActorPicture(),pan.x,pan.y);
        if (auto* cached=gui->environment.worldBackdrop(width,height))
        {
            const SDL_Rect viewport{0,0,screenWidth(),screenHeight()};
            gui->presenter.blitScaled(cached,nullptr,gui->surfaces().screen,&viewport);
        }
        else drawWorldTiles();
        gui->environment.finishMap();
        gui->presenter.environment(gui->environment,{w,h});
    }
    if (gui->hd.hasBase()) gui->hd.setDensity(gui->terrain.density);
    drawWorldLabels();
    if (!gui->environment.active()) drawClouds();
    drawVirtualKey();
}

void GuiRenderer::drawWorldTiles()
{
    gui->presenter.fill(gui->surfaces().screen,nullptr,0);
    const auto& pos=view.state.exploration;
    const int cx=pos.worldX, cy=pos.worldY;
    const auto extent=worldView();
    const auto tiles=worldPlacements(view.content,gui->mSprites,cx,cy,extent.width,extent.height,
                                     worldActorPicture(),preferences.bigPngTile==0);
    gui->hd.prefetchWorld(gui->mSprites,tiles);
    for (const auto& tile : tiles)
    {
        const auto p=getPositionOnScreen(tile.x,tile.y,cx,cy);
        drawWorldSprite(tile.b,p);
    }
}

void GuiRenderer::drawWorldLabels()
{
    if (preferences.showSubsceneName != 0)
    {
        for (int snum = 0; snum < view.state.campaign.sceneAmount; snum++)
        {
            int sx = view.state.campaign.scenes[snum].MainEntranceX1;
            int sy = view.state.campaign.scenes[snum].MainEntranceY1;
            if (sx < 0 || sx >= 480 || sy < 0 || sy >= 480)
            {
                continue;
            }

            TPosition pos = getPositionOnScreen(sx, sy, view.state.exploration.worldX, view.state.exploration.worldY);
            std::string name = cp950toutf8(view.state.campaign.scenes[snum].Name, sizeof(view.state.campaign.scenes[snum].Name));
            if (drawLength(name) <= 0)
            {
                continue;
            }
            int nameWidth = drawLength(name) * 10 + 7;
            const auto pan = cameraShift();
            const auto anchor=worldView().onScreen({pos.x+18+pan.x,pos.y+pan.y});
            int nameX = anchor.x - nameWidth / 2;
            int nameY = anchor.y - 26;

            if (nameX + nameWidth < 0 || nameX >= preferences.centerX * 2 || nameY + 28 < 0 || nameY >= preferences.centerY * 2)
            {
                continue;
            }

            drawTextWithRectNoUpdate(name, nameX, nameY, nameWidth, colColor(5), colColor(7));
        }
    }
}

// ---- 场景绘制 ----

TPosition GuiRenderer::calPosOnImage(int x, int y)
{
    auto& gui = *this->gui;
    TPosition p;
    p.x = -x * 18 + y * 18 + gui.imageWidth / 2;
    p.y = x * 9 + y * 9 + 9 + preferences.centerY;
    return p;
}

TPosition GuiRenderer::calLtPosOnImageByCenter(int cx, int cy)
{
    auto& gui = *this->gui;
    TPosition p;
    p.x = -cx * 18 + cy * 18 + gui.imageWidth / 2 - preferences.centerX;
    p.y = cx * 9 + cy * 9 + 9;
    return p;
}

void GuiRenderer::drawScene()
{
    drawScene(sceneImage());
}

void GuiRenderer::drawSceneView(const SceneImage& image)
{
    // A capture viewpoint has no player. Keep the real events and terrain,
    // including the same ordering and clipping used by scripted cameras.
    initialScene(image, 0);
    drawSceneWithoutRole(image.cameraX, image.cameraY);
    gui->presenter.environment(gui->environment);
}

uint32_t GuiRenderer::sceneDepthCrc() const
{
    // Captures have always serialized depth by column. Keep that contract
    // while the hot color and depth loops both walk consecutive rows.
    const auto& map=gui->surfaces().mapGround;
    if (!map) return 0;
    std::vector<int16_t> column(map->h);
    uint32_t crc=0;
    for (int x=0;x<map->w;++x)
    {
        for (int y=0;y<map->h;++y) column[y]=gui->blockImg[y*map->w+x];
        crc=SDL_crc32(crc,column.data(),column.size()*sizeof(int16_t));
    }
    return crc;
}

void GuiRenderer::drawScene(const SceneImage& image)
{
    if (gui->activeScene != image.scene || gui->mapDirty)
    {
        initialScene(image, 0);
    }
    else if (gui->sceneAnimationDirty)
    {
        initialScene(image, 1);
    }

    gui->scrolling=false;
    if (image.event < 0)
    {
        const auto pan = cameraShift();
        if (gui->renderer && !preferences.bigPngTile && gui->hd.hasBase() && gui->environment.active())
        {
            const int w=screenWidth(), h=screenHeight();
            int width=preferences.resolutionX, height=preferences.resolutionY;
            SDL_GetRenderOutputSize(gui->renderer,&width,&height);
            const int density=mapScale(width,height,w,h);
            const int pic=view.content.beginWalkPic+image.face*7+image.step;
            const int rise=image.tiles[4][image.x][image.y]-animation.camera.heightOffset();
            gui->presenter.clear(gui->surfaces().screen);
            gui->hd.setDensity(density);
            gui->scrolling=gui->map.drawScene(gui->terrain,gui->sSprites,gui->hd,gui->environment,
                preferences.environment,gui->presenter,{gui->imageWidth/2,preferences.centerY+9},gui->aCol,
                image.x,image.y,pic,calBlock(image.x,image.y),rise,pan,w,h,density);
            gui->hd.setDensity(gui->terrain.density);
            if (gui->scrolling)
            {
                drawVirtualKey();
                return;
            }
        }
        const auto lt = calLtPosOnImageByCenter(image.x, image.y);
        loadScenePart(lt.x-pan.x, lt.y-pan.y);
        drawRoleOnScene(image, image.x, image.y);
    }
    else
    {
        drawSceneWithoutRole(image.cameraX, image.cameraY);
        if (image.objects[image.event][10] == image.x && image.objects[image.event][9] == image.y)
        {
            if (image.objects[image.event][5] <= 0)
            {
                drawRoleOnScene(image, image.cameraX, image.cameraY);
            }
        }
        else
        {
            drawRoleOnScene(image, image.cameraX, image.cameraY);
        }
    }
    gui->presenter.environment(gui->environment);
    drawVirtualKey();
}

void GuiRenderer::drawSceneWithoutRole()
{

    drawSceneWithoutRole(view.state.exploration.sceneX, view.state.exploration.sceneY);
}

void GuiRenderer::drawSceneWithoutRole(int cx, int cy)
{
    if (!gui->surfaces().mapGround)
    {
        return;
    }
    TPosition lt = calLtPosOnImageByCenter(cx, cy);
    loadScenePart(lt.x, lt.y);
}

void GuiRenderer::drawRoleOnScene()
{

    drawRoleOnScene(view.state.exploration.sceneX, view.state.exploration.sceneY);
}

void GuiRenderer::drawRoleOnScene(int cx, int cy)
{
    drawRoleOnScene(sceneImage(), cx, cy);
}

void GuiRenderer::drawRoleOnScene(const SceneImage& image, int cx, int cy)
{

    TPosition pos = getPositionOnScreen(image.x, image.y, cx, cy);
    int pic = image.event < 0 ? view.content.beginWalkPic + image.face * 7 + image.step : image.picture;
    if (pic <= 0)
    {
        pic = view.content.beginWalkPic + image.face * 7 + image.step;
    }
    const int foot = pos.y - image.tiles[4][image.x][image.y]
        + (image.event < 0 ? animation.camera.heightOffset() : 0);
    const int depth = calBlock(image.x, image.y);
    int alpha = 100;
    if (gui->hd.hasBase() && image.event < 0 && size_t(pic) < gui->sSprites.size() && gui->sSprites[pic].hd)
    {
        const auto& map=gui->surfaces().mapGround;
        alpha=sceneActorAlpha(pos.x+gui->blockScreen.x,foot+gui->blockScreen.y,depth,
                              gui->blockImg.data(),map->w,map->h,gui->terrain.density);
    }
    drawSPic(pic, pos.x, foot, 0, alpha, depth, 0, 0);
}

void GuiRenderer::initialScene()
{

    initialScene(0);
}

void GuiRenderer::initialScene(int onlyvisible)
{
    initialScene(sceneImage(), onlyvisible);
}

void GuiRenderer::initialScene(const SceneImage& image, int onlyvisible)
{
    if (!gui->surfaces().mapGround)
    {
        return;
    }

    ensureMapTiles(MapTiles::Scene);
    SDL_LockMutex(gui->mutex);
    preferences.loadingScene = true;

    // The travel fade, entry caption and walk loop can all request the
    // same scene. Compare the actual tiles, including heights and event
    // locations, before reusing the connected layout across those requests.
    const bool valid=image.scene>=0 && !gui->mapDirty && gui->activeScene==image.scene;
    const bool reuse=gui->hd.hasBase() && valid &&
        gui->sceneExpansion==preferences.expandGround && gui->sceneAnimationMode==preferences.sceneAnimationMode &&
        std::memcmp(gui->sceneTiles,image.tiles,sizeof(image.tiles))==0;
    if (!valid || gui->hd.hasBase()) onlyvisible=0;
    gui->activeScene = image.scene;
    gui->displayedBattleMap = -1;
    gui->mapDirty = false;
    gui->sceneAnimationDirty = false;
    gui->battleSnapshotPrepared = false;
    if (reuse)
    {
        // Ambient animation and scripted picture sequences change event
        // frames only. The connected terrain and its elevations are intact.
        gui->terrain.updateEvents(gui->sSprites,image.objects);
        preferences.loadingScene = false;
        SDL_UnlockMutex(gui->mutex);
        return;
    }
    int x1 = 0, y1 = 0, w = gui->imageWidth, h = gui->imageHeight;

    if (onlyvisible != 0)
    {
        TPosition lt;
        if (image.event >= 0)
        {
            lt = calLtPosOnImageByCenter(image.cameraX, image.cameraY);
        }
        else
        {
            lt = calLtPosOnImageByCenter(image.x, image.y);
        }
        x1 = lt.x;
        y1 = lt.y;
        w = screenWidth();
        h = screenHeight();
    }

    // Rebuild the changed region from terrain, including cleared pixels and
    // depth. Repainting over the previous object leaves ghosts when it moves.
    SDL_Rect bounds{ 0, 0, gui->imageWidth, gui->imageHeight }, region{ x1, y1, w, h };
    SDL_GetRectIntersection(&bounds, &region, &region);
    if (gui->hd.hasBase()) gui->terrain.begin(false);
    else
    {
        SDL_SetSurfaceClipRect(gui->surfaces().mapGround, &region);
        gui->presenter.fill(gui->surfaces().mapGround, &region, 0xff000000);
        for (int y=region.y; y<region.y+region.h; ++y)
            std::fill_n(gui->blockImg.begin()+y*gui->imageWidth+region.x,region.w,0);
    }
    expandGroundOnImg(gui->surfaces().mapGround, image.tiles, true);

    // HD expansion already collected the non-raised ground once. Keep the
    // original second pass in classic mode, including its exact depth writes.
    const bool needGround = !gui->hd.hasBase() || preferences.expandGround == 0;
    for (int i1 = 0; needGround && i1 < 64; i1++)
    {
        for (int i2 = 0; i2 < 64; i2++)
        {
            if (image.scene >= 0 && image.tiles[4][i1][i2] <= 0)
            {
                int num = image.tiles[0][i1][i2] / 2;
                if (num > 0)
                {
                    TPosition pos = calPosOnImage(i1, i2);
                    initialSPic(num, pos.x, pos.y, x1, y1, w, h, 1, 0);
                }
            }
        }
    }

    // 按对角线顺序绘制建筑层（保证正确遮挡）
    for (int mini = 0; mini < 64; mini++)
    {
        initialSceneOnePosition(image, mini, mini, x1, y1, w, h, calBlock(mini, mini));
        for (int maxi = mini + 1; maxi < 64; maxi++)
        {
            initialSceneOnePosition(image, maxi, mini, x1, y1, w, h, calBlock(maxi, mini));
            initialSceneOnePosition(image, mini, maxi, x1, y1, w, h, calBlock(mini, maxi));
        }
    }

    if (gui->hd.hasBase())
    {
        std::memcpy(gui->sceneTiles,image.tiles,sizeof(image.tiles));
        gui->sceneExpansion=preferences.expandGround;
        gui->sceneAnimationMode=preferences.sceneAnimationMode;
        gui->terrain.selectTiles(gui->hd.tilesets("scene"), gui->sSprites, image.tiles,
                                 gui->imageWidth / 2, preferences.centerY + 9, true);
        gui->environment.layout(image.tiles, gui->sSprites);
        gui->terrain.finish();
        gui->terrain.updateEvents(gui->sSprites,image.objects);
    }
    else SDL_SetSurfaceClipRect(gui->surfaces().mapGround, nullptr);
    preferences.loadingScene = false;
    SDL_UnlockMutex(gui->mutex);
}

// 匹配Pascal版: InitialSceneOnePosition(i1, i2, x1, y1, w, h, depth, temp)
void GuiRenderer::initialSceneOnePosition(int x, int y, int x1, int y1, int w, int h, int depth)
{
    initialSceneOnePosition(sceneImage(), x, y, x1, y1, w, h, depth);
}

void GuiRenderer::initialSceneOnePosition(const SceneImage& image, int x, int y, int x1, int y1, int w, int h, int depth)
{

    if (image.scene < 0)
    {
        return;
    }
    TPosition pos = calPosOnImage(x, y);

    // 地面层（当 SData[4] > 0 时也在此绘制）
    if (image.tiles[4][x][y] > 0)
    {
        int num = image.tiles[0][x][y] / 2;
        initialSPic(num, pos.x, pos.y, x1, y1, w, h, 1, depth, -1);
    }

    // 建筑层1 (偏移 SData[4])
    if (image.tiles[1][x][y] > 0)
    {
        int num = image.tiles[1][x][y] / 2;
        initialSPic(num, pos.x, pos.y - image.tiles[4][x][y], x1, y1, w, h, 1, depth,
                    image.tiles[4][x][y] == 0 ? 1 : -1);
    }

    // 建筑层2 (偏移 SData[5])
    if (image.tiles[2][x][y] > 0)
    {
        int num = image.tiles[2][x][y] / 2;
        initialSPic(num, pos.x, pos.y - image.tiles[5][x][y], x1, y1, w, h, 1, depth, -1);
    }

    // 事件图 (偏移 SData[4])
    if (preferences.sceneAnimationMode==2 && image.tiles[3][x][y] >= 0 && image.tiles[3][x][y] < 200)
    {
        const int event=image.tiles[3][x][y], py=pos.y-image.tiles[4][x][y];
        if (gui->hd.hasBase()) gui->terrain.addEvent(event,pos.x,py,depth);
        else if (const int num=image.objects[event][5]/2; num>0)
            initialSPic(num,pos.x,py,x1,y1,w,h,1,depth,-1);
    }
}

void GuiRenderer::expandGroundOnImg(SDL_Surface* img)
{
    if (view.state.control.location == 1 && view.state.exploration.currentScene >= 0)
        expandGroundOnImg(img, view.state.campaign.sceneTiles[view.state.exploration.currentScene], true);
    else if (view.state.control.location == 2)
        expandGroundOnImg(img, view.state.battle.battleField, false);
}

void GuiRenderer::expandGroundOnImg(SDL_Surface* img, const int16_t (*tiles)[64][64], bool sceneMode)
{

    if (preferences.expandGround == 0 || !img)
    {
        return;
    }

    // A cave is a cutaway. Extending its floor through the ceiling can
    // produce isolated triangles at the edge of the camera. Require the
    // original black SMP/WMP 0 and a majority of covered void cells. This
    // also protects the unlit HD view and leaves ordinary open maps alone.
    const auto& ground=tiles[0];
    int covered=0;
    for (int x = 0; x <= 63; x++)
    {
        for (int y = 0; y <= 63; y++)
        {
            gui->extendedGround[x][y] = ground[x][y];
            if (!ground[x][y] && tiles[1][x][y]>1) ++covered;
        }
    }

    bool cutaway=false;
    if (gui->hd.hasBase() && covered>64*64/2)
    {
        ensureMapTiles(sceneMode ? MapTiles::Scene : MapTiles::Battle);
        const auto& group=sceneMode ? gui->sSprites : gui->wSprites;
        cutaway=!group.empty() && group[0].hd && group[0].hd->source==752343475u;
    }

    for (int radius = 1; !cutaway && radius <= 31; radius++)
    {
        int left = 31 - radius;
        int right = 32 + radius;
        int top = 31 - radius;
        int bottom = 32 + radius;
        for (int y = top + 1; y < bottom; y++)
        {
            if (gui->extendedGround[left][y] <= 0)
            {
                gui->extendedGround[left][y] = gui->extendedGround[left + 1][y];
            }
            if (gui->extendedGround[right][y] <= 0)
            {
                gui->extendedGround[right][y] = gui->extendedGround[right - 1][y];
            }
        }
        for (int x = left + 1; x < right; x++)
        {
            if (gui->extendedGround[x][top] <= 0)
            {
                gui->extendedGround[x][top] = gui->extendedGround[x][top + 1];
            }
            if (gui->extendedGround[x][bottom] <= 0)
            {
                gui->extendedGround[x][bottom] = gui->extendedGround[x][bottom - 1];
            }
        }
        if (gui->extendedGround[left][top] <= 0)
        {
            gui->extendedGround[left][top] = gui->extendedGround[left + 1][top] > 0 ? gui->extendedGround[left + 1][top] : gui->extendedGround[left][top + 1];
        }
        if (gui->extendedGround[right][top] <= 0)
        {
            gui->extendedGround[right][top] = gui->extendedGround[right - 1][top] > 0 ? gui->extendedGround[right - 1][top] : gui->extendedGround[right][top + 1];
        }
        if (gui->extendedGround[left][bottom] <= 0)
        {
            gui->extendedGround[left][bottom] = gui->extendedGround[left + 1][bottom] > 0 ? gui->extendedGround[left + 1][bottom] : gui->extendedGround[left][bottom - 1];
        }
        if (gui->extendedGround[right][bottom] <= 0)
        {
            gui->extendedGround[right][bottom] = gui->extendedGround[right - 1][bottom] > 0 ? gui->extendedGround[right - 1][bottom] : gui->extendedGround[right][bottom - 1];
        }
    }

    // Clamp only the material lookup. The visual apron has no actors, events,
    // collision cells or depth writes outside the original 64x64 map.
    const int pad = gui->hd.hasBase() && !cutaway ? gui->terrain.width / 72 + gui->terrain.height / 36 + 2 : 0;
    for (int x = -pad; x <= 63 + pad; x++)
    {
        for (int y = -pad; y <= 63 + pad; y++)
        {
            TPosition pos = calPosOnImage(x, y);
            int num = gui->extendedGround[std::clamp(x, 0, 63)][std::clamp(y, 0, 63)] / 2;
            if (cutaway && num<=0)
            {
                // The ceiling is drawn 50 logical pixels above its foot.
                // Preserve the short floor return underneath an overhang
                // (three diagonal steps = 54 pixels), never a repeated
                // carpet or a ray of copies to the edge of the map.
                for (int i=x; !num && i<=std::min(x+3,63); ++i)
                    for (int j=y; !num && j<=std::min(y+3,63); ++j)
                        if (ground[i][j]>1) num=ground[i][j]/2;
                if (num<=0) continue;
            }
            if (sceneMode)
            {
                initialSPic(num, pos.x, pos.y, img, nullptr, 0);
            }
            else if (!sceneMode)
            {
                initialBPic(num, pos.x, pos.y, img, nullptr, 0);
            }
        }
    }
}

void GuiRenderer::loadScenePart(int x1, int y1)
{
    if (!gui->surfaces().mapGround || !gui->surfaces().screen)
    {
        return;
    }
    gui->presenter.clear(gui->surfaces().screen);
    blitTerrain(x1, y1, false);
}

void GuiRenderer::blitTerrain(int x, int y, bool battle, bool buildings, bool needEnv)
{
    SDL_Rect src = { x, y, screenWidth(), screenHeight() };
    SDL_Rect dst = { 0, 0, src.w, src.h };
    auto& surfaces = gui->surfaces();
    int density = 1;
    uint64_t cacheKey = 0;
    if (gui->hd.hasBase())
    {
        src = gui->terrain.render(gui->hd, surfaces.mapGround, battle ? surfaces.mapBuildings.get() : nullptr,
            gui->blockImg.data(), gui->aCol, src, gui->imageWidth / 2, preferences.centerY + 9,
            needEnv && (!battle || preferences.environment.battles()) && gui->environment.active() ? &gui->environment : nullptr);
        density = gui->terrain.density;
        cacheKey = gui->terrain.surfaceRevision();
    }
    gui->blockScreen.x = src.x / density;
    gui->blockScreen.y = src.y / density;
    gui->presenter.blitScaled(buildings ? surfaces.mapBuildings.get() : surfaces.mapGround.get(), &src, surfaces.screen, &dst, gui->hd.hasBase(), cacheKey);
}

// ---- 战场绘制 ----

// 严格按Pascal版: 遍历64x64地图, 按坐标顺序绘制角色以保证遮挡正确
void GuiRenderer::drawBField(int needProgress)
{

    drawBfieldWithoutRole();
    for (int i1 = 0; i1 <= 63; i1++)
    {
        for (int i2 = 0; i2 <= 63; i2++)
        {
            if (view.state.battle.battleField[2][i1][i2] >= 0 && view.state.battle.battleRoles[view.state.battle.battleField[2][i1][i2]].Dead == 0)
            {
                drawRoleOnBfield(i1, i2);
            }
        }
    }
    if (needProgress == 1)
    {
        drawProgress();
    }
    drawVirtualKey();
}

void GuiRenderer::drawBfieldWithoutRole()
{
    if (gui->activeScene >= 0 || gui->mapDirty)
    {
        initialBFieldImage();
    }

    if (!gui->surfaces().mapGround)
    {
        return;
    }
    loadBfieldPart(view.state.battle.battleCursorX, view.state.battle.battleCursorY);
}

// 严格按Pascal版: 按地图坐标(x,y)绘制角色, 包含depth遮挡
void GuiRenderer::drawRoleOnBfield(int x, int y, uint32_t mixColor, int mixAlpha, int alpha_)
{
    if (view.state.battle.battleField[2][x][y] < 0) return;
    const auto actor = view.state.battle.battleRoles[view.state.battle.battleField[2][x][y]];
    drawBattleActorImage({actor, view.state.campaign.roles[actor.rnum]}, x, y, view.state.battle.battleCursorX, view.state.battle.battleCursorY,
        actor.Face, mixColor, mixAlpha, alpha_);
}

void GuiRenderer::drawBattleActorImage(const BattleActorImage& image, int x, int y, int cameraX, int cameraY,
    int face, uint32_t mixColor, int mixAlpha, int alpha_, bool aiming)
{
    TPosition pos = getPositionOnScreen(x, y, cameraX, cameraY);
    int depth = calBlock(x, y);
    int headnum = image.role.HeadNum;
    const bool wmp = preferences.wmp4Pic != 0;
    int num = wmp ? view.content.beginBattleRolePic + headnum * 4 + face : 0;
    if (!wmp)
    {
        for (int i = 0; i < 5; i++)
        {
            if (image.role.AmiFrameNum[i] > 0)
            {
                num = face * image.role.AmiFrameNum[i];
                break;
            }
        }
    }
    const int height = drawFighter(image, num, pos, alpha_, depth, mixColor, mixAlpha, wmp);
    const int hpOffset = std::max(52, height + 8);
    if (preferences.showBattleHp != 0)
    {
        // HP bar above head
        int maxHP = image.role.MaxHP;
        int curHP = image.role.CurrentHP;
        if (maxHP > 0)
        {
            int hpAlpha = aiming ? 100 : 100 - mixAlpha;
            if (hpAlpha > 0)
            {
                int bx = pos.x - 10, by = pos.y - hpOffset;
                drawRectangleWithoutFrame(gui->surfaces().screen, bx, by, 20, 4, 0, hpAlpha);
                int fw = 20 * curHP / maxHP;
                if (fw < 0)
                {
                    fw = 0;
                }
                if (fw > 20)
                {
                    fw = 20;
                }
                if (fw > 0)
                {
                    uint32_t bc = (image.actor.Team == 0) ? colColor(0x30) : colColor(0x14);
                    drawRectangleWithoutFrame(gui->surfaces().screen, bx, by, fw, 4, bc, hpAlpha);
                }
            }
        }
    }
}

void GuiRenderer::initialBFieldImage()
{
    BattleMapImage map;
    std::memcpy(map.tiles, view.state.battle.battleField, sizeof(map.tiles));
    initialBFieldImage(map);
}

void GuiRenderer::initialBFieldImage(const BattleMapImage& map)
{
    if (!gui->surfaces().mapGround)
    {
        return;
    }
    if (!gui->surfaces().mapBuildings)
    {
        const auto& ground = gui->surfaces().mapGround;
        gui->surfaces().mapBuildings = SDL_CreateSurface(ground->w, ground->h, SDL_PIXELFORMAT_ARGB8888);
        if (!gui->surfaces().mapBuildings) throw std::runtime_error(SDL_GetError());
    }
    gui->activeScene = -1;
    gui->mapDirty = false;
    gui->battleSnapshotPrepared = false;
    if (gui->hd.hasBase()) gui->terrain.begin(false);
    else
    {
        gui->presenter.fill(gui->surfaces().mapGround, nullptr, 0);
        gui->presenter.fill(gui->surfaces().mapBuildings, nullptr, SDL_MapSurfaceRGBA(gui->surfaces().mapBuildings, 0, 0, 0, 1));
        // Pascal: FillChar($FF) → 每个 int16_t = -1, 表示"无建筑"(最小深度)
        memset(gui->blockImg.data(), 0xFF, gui->blockImg.size() * sizeof(int16_t));
    }
    expandGroundOnImg(gui->surfaces().mapGround, map.tiles, false);

    // Pascal: diagonal order for sumi=0..126, i1=63 downto 0, i2=sumi-i1
    for (int sumi = 0; sumi <= 126; sumi++)
    {
        for (int i1 = 63; i1 >= 0; i1--)
        {
            int i2 = sumi - i1;
            if (i2 >= 0 && i2 <= 63)
            {
                initialBFieldPosition(map, i1, i2);
            }
        }
    }
    if (gui->hd.hasBase())
    {
        gui->terrain.selectTiles(gui->hd.tilesets("battle"), gui->wSprites, map.tiles,
                              gui->imageWidth / 2, preferences.centerY + 9, false);
        if (preferences.environment.battles()) gui->environment.layout(map.tiles,gui->wSprites,true);
        gui->terrain.finish();
    }
}

void GuiRenderer::initialBFieldPosition(const BattleMapImage& map, int x, int y)
{

    TPosition pos = calPosOnImage(x, y);
    int groundPic = map.tiles[0][x][y] / 2;
    if (preferences.expandGround == 0 && groundPic > 0)
    {
        initialBPic(groundPic, pos.x, pos.y, gui->surfaces().mapGround, nullptr, 0);
    }

    int buildPic = map.tiles[1][x][y] / 2;
    if (buildPic > 0)
    {
        // Pascal: depth = CalBlock(i1, i2), 与DrawRoleOnBfield中角色depth同一尺度
        int depth = calBlock(x, y);
        // Pascal: buildings go to ImgBBuild (needBlock=1)
        initialBPic(buildPic, pos.x, pos.y, gui->surfaces().mapBuildings,
            (char*)gui->blockImg.data(), depth);
    }
}

void GuiRenderer::loadBfieldPart(int cx, int cy, int noBuild)
{
    battleCamera.x = cx;
    battleCamera.y = cy;
    gui->scrolling = false;
    if (!gui->surfaces().mapGround || !gui->surfaces().screen)
    {
        return;
    }
    if (noBuild == 0 && gui->renderer && !preferences.bigPngTile &&
        gui->hd.hasBase() && preferences.environment.battles() && gui->environment.active())
    {
        const int w = screenWidth(), h = screenHeight();
        int width = preferences.resolutionX, height = preferences.resolutionY;
        SDL_GetRenderOutputSize(gui->renderer, &width, &height);
        const int density = mapScale(width, height, w, h);
        gui->presenter.clear(gui->surfaces().screen);
        gui->hd.setDensity(density);
        gui->scrolling = gui->map.drawBattle(gui->terrain, gui->wSprites, gui->hd, gui->environment,
            preferences.environment, gui->presenter, {gui->imageWidth / 2, preferences.centerY + 9},
            gui->aCol, cx, cy, w, h, density);
        gui->hd.setDensity(gui->terrain.density);
        if (gui->scrolling) return;
    }
    TPosition lt = calLtPosOnImageByCenter(cx, cy);
    gui->presenter.clear(gui->surfaces().screen);
    blitTerrain(lt.x, lt.y, true, false, noBuild == 0);
    if (noBuild == 0)
    {
        loadBFieldPart2(lt.x, lt.y, 0);
        // Both terrain planes are complete. Keep sprites, HP, targeting,
        // delayed effect cells and progress bars outside the weather pass.
        if (preferences.environment.battles()) gui->presenter.environment(gui->environment);
    }
}

void GuiRenderer::loadBFieldPart2(int x, int y, int alpha)
{
    if (!gui->surfaces().mapBuildings || !gui->surfaces().screen)
    {
        return;
    }
    SDL_SetSurfaceAlphaMod(gui->surfaces().mapBuildings, 255 - alpha * 255 / 100);
    blitTerrain(x, y, true, true, alpha == 0);
}

void GuiRenderer::drawBattleCursor(const GuiBattleAim& request, int aimX, int aimY)
{

    const auto effect = buildBattleEffectMask(view.state, request.originX, request.originY, aimX, aimY,
        request.area, request.range, request.radius);
    const int step = request.area == 1 || request.area == 2 ? -1 : request.range;
    // Pascal: LoadBfieldPart(x, y, 1) — ground only, no buildings
    TPosition lt = calLtPosOnImageByCenter(request.originX, request.originY);
    int x = lt.x, y = lt.y;
    loadBfieldPart(request.originX, request.originY, 1);
    // Dim the entire screen
    transBlackScreen();
    // Draw ground tiles: BField[4]>0 gets shadow=1 (highlight), BField[3]>=0 in step range gets shadow=0
    for (int i1 = 0; i1 <= 63; i1++)
    {
        for (int i2 = 0; i2 <= 63; i2++)
        {
            if (view.state.battle.battleField[0][i1][i2] > 0)
            {
                TPosition pos = getPositionOnScreen(i1, i2, request.originX, request.originY);
                if (effect.cells[i1][i2] > 0)
                {
                    drawBPic(view.state.battle.battleField[0][i1][i2] / 2, pos.x, pos.y, 1);
                }
                else if (request.selection.distance[i1][i2] >= 0 && abs(i1 - request.originX) + abs(i2 - request.originY) <= step)
                {
                    drawBPic(view.state.battle.battleField[0][i1][i2] / 2, pos.x, pos.y, 0);
                }
            }
        }
    }
    // Overlay building layer with alpha
    loadBFieldPart2(x, y, 35);
    // Draw roles with highlight for enemies in BField[4] area
    for (int i1 = 0; i1 <= 63; i1++)
    {
        for (int i2 = 0; i2 <= 63; i2++)
        {
            int bnum2 = view.state.battle.battleField[2][i1][i2];
            if (bnum2 >= 0 && view.state.battle.battleRoles[bnum2].Dead == 0)
            {
                uint32_t mixcolor = 0;
                int mixalpha = 0;
                if (view.state.battle.battleRoles[bnum2].Team != view.state.battle.battleRoles[request.actor].Team && effect.cells[i1][i2] > 0)
                {
                    mixcolor = 0xFFFFFFFF;
                    mixalpha = 20;
                }
                const auto& actor = view.state.battle.battleRoles[bnum2];
                drawBattleActorImage({actor, view.state.campaign.roles[actor.rnum]}, i1, i2,
                                     request.originX, request.originY, actor.Face, mixcolor, mixalpha, 75, true);
            }
        }
    }
    drawProgress();
    drawVirtualKey();
}

// ---- 云、进度条、虚拟按键 ----

void GuiRenderer::drawClouds()
{

    for (int i = 0; i < preferences.cloudAmount && i < (int)gui->cloud.size(); i++)
    {
        if (gui->cloud[i].Picnum >= 0 && gui->cloud[i].Picnum < gui->cPicAmount)
        {
            int x = gui->cloud[i].Positionx - (-view.state.exploration.worldX * 18 + view.state.exploration.worldY * 18 + 8640 - preferences.centerX);
            int y = gui->cloud[i].Positiony - (view.state.exploration.worldX * 9 + view.state.exploration.worldY * 9 + 9 - preferences.centerY);
            drawCPic(gui->cloud[i].Picnum, x, y, gui->cloud[i].Shadow, gui->cloud[i].Alpha,
                gui->cloud[i].mixColor, gui->cloud[i].mixAlpha);
        }
    }
}

void GuiRenderer::drawProgress()
{
    drawProgress({view.state.battle.battleRoles, static_cast<size_t>(view.state.battle.battleRoleCount)});
}

void GuiRenderer::drawProgress(std::span<const TBattleRole> actors)
{
    drawProgress(actors, view.state.campaign.semiRealTime == 1);
}

void GuiRenderer::drawProgress(std::span<const TBattleRole> actors, bool progressMode)
{

    // 绘制半即时制进度条 - 匹配Pascal版
    if (!progressMode)
    {
        return;
    }
    int x = 50;
    int y = preferences.centerY * 2 - 80;
    drawRectangleWithoutFrame(gui->surfaces().screen, 0, preferences.centerY * 2 - 50, preferences.centerX * 2, 50, 0, 50);
    if (gui->progressHeads.size() == actors.size() && !actors.empty())
    {
        std::vector<int> range(static_cast<int>(actors.size())), p(static_cast<int>(actors.size()));
        for (int i = 0; i < static_cast<int>(actors.size()); i++)
        {
            range[i] = i;
            p[i] = actors[i].RealProgress * 500 / 10000;
        }
        // 冒泡排序: 按进度从高到低
        for (int i = 0; i < static_cast<int>(actors.size()) - 1; i++)
        {
            for (int j = i + 1; j < static_cast<int>(actors.size()); j++)
            {
                if (p[i] <= p[j])
                {
                    std::swap(p[i], p[j]);
                    std::swap(range[i], range[j]);
                }
            }
        }
        for (int i = 0; i < static_cast<int>(actors.size()); i++)
        {
            if (actors[range[i]].Dead == 0)
            {
                const int bhead = actors[range[i]].BHead;
                if (bhead >= 0 && bhead < int(gui->progressHeads.size()))
                {
                    const auto& [head, variant] = gui->progressHeads[bhead];
                    drawHeadPic(head, p[i] + x, y + 60, variant);
                }
            }
        }
    }
}

void GuiRenderer::drawVirtualKey()
{
    // Virtual-key drawing is disabled.
}

} // namespace kysppc

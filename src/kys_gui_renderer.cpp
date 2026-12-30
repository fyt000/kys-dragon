#include "kys_gui_renderer.h"
#include "kys_bands.h"
#include "kys_gui_resources.h"
#include "kys_content.h"
#include "kys_content_io.h"
#include "kys_draw.h"
#include "kys_frontend.h"
#include "kys_gui_utils.h"
#include "kys_main.h"
#include "kys_presentation.h"
#include "kys_queries.h"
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
#include <optional>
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

bool GuiRenderer::mapTransitionTimedOut(uint64_t requestedAt) const
{
    // Give slow, sliced loads their own watchdog. The 200 ms dissolve
    // gets its full duration even after a long first terrain upload.
    const auto now=SDL_GetTicks();
    return gui->travelStart ? now-*gui->travelStart>=400 : now-requestedAt>=5000;
}

void GuiRenderer::endMapTransition()
{
    if (gui->waitingForWorld) requestFrame();
    gui->presenter.releaseFrame();
    gui->travelLayer=0;
    gui->waitingForWorld=false;
    gui->travelStart.reset();
}

void FpsCounter::draw(SDL_Renderer* renderer, uint64_t now)
{
    if (!sampleStart) sampleStart = now;
    const auto elapsed = now - *sampleStart;
    if (elapsed >= 500)
    {
        label = std::format("{} FPS", std::lround(frames * 1000.0 / elapsed));
        sampleStart = now;
        frames = 0;
    }

    int height = 0;
    SDL_GetRenderOutputSize(renderer, nullptr, &height);
    const float scale = std::max(1.f, std::round(height / 450.f));
    const SDL_FRect box{4, 4, 8.f + SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE * float(label.size()), 14};
    float sx, sy;
    SDL_Color color;
    SDL_BlendMode blend;
    SDL_GetRenderScale(renderer, &sx, &sy);
    SDL_GetRenderDrawColor(renderer, &color.r, &color.g, &color.b, &color.a);
    SDL_GetRenderDrawBlendMode(renderer, &blend);
    SDL_SetRenderScale(renderer, scale, scale);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, 24, 20, 25, 180);
    SDL_RenderFillRect(renderer, &box);
    SDL_SetRenderDrawColor(renderer, 255, 241, 217, 255);
    SDL_RenderDebugText(renderer, box.x + 4, box.y + 3, label.c_str());
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    SDL_SetRenderDrawBlendMode(renderer, blend);
    SDL_SetRenderScale(renderer, sx, sy);
}

void GuiRenderer::presentFrame()
{
    if (display.painting || !gui->renderer || !gui->surfaces().screen)
    {
        return;
    }
#ifdef __EMSCRIPTEN__
    const double frameStart = emscripten_get_now();
    // Wake stationary UI once on a source change or after a failed read's cooldown.
    if (EM_ASM_INT({ return Module.artworkRefreshDue() ? 1 : 0; })) requestFrame();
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
    if (!display.background && view.state.control.location == 3 && gui->surfaces().titleCover &&
        !preferences.environment.fixedTime && SDL_GetTicks() >= gui->nextTitleFrame)
        requestFrame();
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
        // Leave the last presented frame untouched. The active transition
        // requests another draw on the next tick, including on WebGL.
        if (gui->waitingForWorld) return;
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
    // Keep the live overlay out of cached transitions and offline captures.
    gui->fps.draw(gui->renderer, SDL_GetTicks());
    if (SDL_RenderPresent(gui->renderer)) ++gui->fps.frames;
    gui->hd.trim();
#ifdef __EMSCRIPTEN__
    EM_ASM({ Module.gamePresented($0); }, emscripten_get_now() - frameStart);
#endif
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
        // The actor stays at the pivot while the ground pans.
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
                draw.coarseBlocks = depthInfo.coarseBlocks;
                draw.blockScale = depthInfo.scale;
                draw.blockWidth = depthInfo.width;
                draw.blockHeight = depthInfo.height;
                draw.coarseWidth = depthInfo.coarseWidth;
                draw.coarseHeight = depthInfo.coarseHeight;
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
            if (&pictures == &gui->eSprites)
            {
                if (preferences.combat.extras && art.accent) draw.accent = &*art.accent;
                if (preferences.environment.battles())
                {
                    if (battleScroll) gui->map.addBattleEffect(draw);
                    else gui->environment.battleEffect(draw);
                }
            }
        }
    }
    if (!draw.hd.image)
    {
        const auto* base=draw.sprite->surface.get();
        if (!base || (base->format==SDL_PIXELFORMAT_INDEX8 && base->w<=1 && base->h<=1)) return 0;
        std::memcpy(draw.palette.data(), palette, draw.palette.size());
    }
    const int height = draw.hd.image ? draw.hd.y : 0;
    if (gui->environment.active() && !draw.terrain &&
        ((&pictures==&gui->mSprites && viewport.x && depth!=INT_MIN) ||
         (&pictures==&gui->sSprites && draw.blocks)))
        gui->directForeground.push_back(draw);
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

void GuiRenderer::panel(SDL_Rect box, ui::Panel style) { gui->presenter.panel(box, style); }
void GuiRenderer::fill(SDL_Rect box, Uint32 color, int opacity)
{
    if (box.w > 0 && box.h > 0) gui->presenter.rectangle(box, color, 0, opacity, false);
}

void GuiRenderer::label(const std::string& text, SDL_Rect box, Uint32 color, int size, ui::Align align)
{
    const int cells = drawLength(text);
    if (cells <= 0 || box.w <= 0 || box.h <= 0) return;
    size = std::clamp(std::min(size, 2 * box.w / cells), 1, box.h);
    const int spare = box.w - (cells * size + 1) / 2;
    const int x = box.x + (align == ui::Align::Center ? spare / 2 : align == ui::Align::Right ? spare : 0);
    textCells(text, x, box.y + (box.h - size) / 2, color, size);
}

void GuiRenderer::list(const ui::List& layout, std::span<const std::string> options, int active, int size,
                       std::span<const Uint32> colors)
{
    panel(layout.bounds());
    for (int i = 0; i < layout.rows && i < int(options.size()); ++i)
    {
        auto box = layout.row(i);
        if (i == active) panel(box, ui::Panel::Focus);
        box.x += 5;
        box.w -= 10;
        const auto color = i < int(colors.size()) ? colors[i] : ui::ivory;
        label(options[i], box, i == active ? ui::light : color, size,
              layout.w < 150 ? ui::Align::Center : ui::Align::Left);
    }
}

void GuiRenderer::drawText(const std::string& word, int xPos, int yPos, uint32_t color)
{
    textCells(word, xPos, yPos, color, 0);
}

void GuiRenderer::textCells(const std::string& word, int xPos, int yPos, Uint32 color, int size)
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

    int cells = 0;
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
            // The brush font's figures fit half a cell but M and W span a
            // full one. Keep Latin words and keypad labels monospaced.
            const bool letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
            const bool latin = c < 128 && (!size || letter || !TTF_FontHasGlyph(gui->chineseFont, codepoint));
            auto* font = latin ? gui->englishFont.get() : chineseGlyphFont(codepoint);
            const int x = xPos + cells * (size ? size : 20) / 2;
            if (font) gui->presenter.glyph(font, glyph.c_str(), x, yPos + (latin ? 2 : 0), {r,g,b,255}, float(size));
        }
        cells += count >= 3 ? 2 : 1;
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

void GuiRenderer::caption(const std::string& text, int x, int y, int width)
{
    panel({x, y, width, 28}, ui::Panel::Caption);
    label(text, {x + 5, y, width - 10, 28}, ui::ivory, 18, ui::Align::Center);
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

void GuiRenderer::prefetchPortraits(int head)
{
    if (usesAssetBundles() && canReadAhead()) preparePortraits(head);
}

ArtworkStatus GuiRenderer::preparePortraits(int head)
{
    gui->hd.prefetchPortrait(head);
    if (gui->headIndexLoaded) return ArtworkStatus::Ready;
    // The first portrait checks the archive plus three loose overrides.
    // Fetch those packs together while the player chooses a command.
    const auto& root = view.content.appPath;
    return requestAssetFiles(root + "resource/hdgrp.idx\n" + root + "resource/hdgrp.grp\n" +
                             root + "head/93.png\n" + root + "head/111.png\n" + root + "head/140.png");
}

void GuiRenderer::prefetchInventory(std::span<const int> slots)
{
    if (!usesAssetBundles() || !gui->hd.hasBase() || !canReadAhead()) return;
    // Inventory pictures share the world bank. Never open it just for a hint.
    if (slots.empty() || gui->mSprites.empty()) return;
    std::vector<TBuildInfo> tiles(slots.size());
    for (size_t i = 0; i < slots.size(); ++i)
        tiles[i].b = view.content.itemBeginPic + view.state.campaign.inventory[slots[i]].Number;
    gui->hd.prefetchWorld(gui->mSprites, tiles);
}

int GuiRenderer::ensurePortraits()
{
    if (!gui->headIndexLoaded)
    {
        const auto path = view.content.appPath + "resource/hdgrp";
        auto& ends = gui->headEnds;
        auto& bytes = gui->headBytes;
        loadIdxGrp(path + ".idx", path + ".grp", ends, bytes);
        // Binding HD faces needs only the original records and their CRCs.
        // Keep the packed bytes and decode individual classic faces on use.
        if (!ends.empty() && (ends.front() < 0 || size_t(ends.back()) > bytes.size() ||
                             !std::is_sorted(ends.begin(), ends.end())))
            throw std::runtime_error("Invalid portrait group offset");
        gui->hSprites.resize(ends.size());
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
        gui->headIndexLoaded = true;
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

void GuiRenderer::resetMapVisit()
{
    invalidateMap();
    gui->environment.leaveScene();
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

    const char* rendererName = nullptr;
#ifdef _WIN32
    if (preferences.rendererDriverIndex == 1)
    {
        rendererName = "opengl";
    }
    if (preferences.rendererDriverIndex == 2)
    {
        rendererName = "software";
    }
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "direct3d11,direct3d12,opengl,software");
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
    if (const char* chosen = SDL_GetRendererName(gui->renderer))
        kyslog(std::format("Renderer: {}", chosen).c_str());
    initializeSurfaces();
}

int GuiRenderer::displayRefreshRate() const
{
    if (gui && gui->window)
    {
        if (const auto displayId = SDL_GetDisplayForWindow(gui->window))
        {
            if (const auto* mode = SDL_GetCurrentDisplayMode(displayId); mode && mode->refresh_rate > 0.f)
                return std::clamp(int(std::lround(mode->refresh_rate)), 60, 240);
        }
    }
    return 60;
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
    gui->looseItems = filefunc::pathExist(view.content.appPath + "item");
    gui->hd.open(view.content.appPath, preferences.artwork, preferences.combat,
                 view.content.beginBattleRolePic, view.content.itemBeginPic);
    preferences.environment.discover(view.content.appPath, gui->hd.hasBase());
    gui->environment.open(preferences.environment);
    constexpr size_t paletteByteCount = 256 * 3;
    readFileInto(std::as_writable_bytes(std::span{gui->aCol}.first(paletteByteCount)), view.content.appPath + "resource/mmap.col");
    memcpy(gui->aCol1, gui->aCol, 768);
    memcpy(gui->aCol2, gui->aCol, 768);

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
    gui->surfaces().classicHeads.clear();
    gui->surfaces().overview.reset();
    refreshPalette();
}

// ---- 贴图绘制包装 ----

void GuiRenderer::drawTitleMenu(const ui::List& layout, int active)
{
    // Keep the original lettering, including the mod's own brush shapes.
    auto& cache = gui->surfaces();
    auto& labels = cache.titleLabels;
    if (!cache.titleLabelsLoaded)
    {
        if (const char* name = mods::active(view).titleMenuImage())
            labels.reset(loadSurfaceFromFile(checkFileName(view, name)), SDL_DestroySurface);
        cache.titleLabelsLoaded = true;
    }
    panel(layout.bounds());
    panel(layout.row(active), ui::Panel::Focus);
    if (labels && labels->h % 3 == 0)
    {
        for (int i = 0; i < 3; ++i)
        {
            const auto row = layout.row(i);
            const SDL_Rect src{0, i * labels->h / 3, labels->w, labels->h / 3};
            const SDL_Rect dst{row.x + (row.w - 100) / 2, row.y + (row.h - 24) / 2, 100, 24};
            gui->presenter.picture({labels, {}, src}, dst, i == active ? ui::light : ui::ivory);
        }
    }
    else
    {
        const char* options[]{"重新開始", "載入進度", "離開遊戲"};
        for (int i = 0; i < 3; ++i)
            label(options[i], layout.row(i), i == active ? ui::light : ui::ivory, 21, ui::Align::Center);
    }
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

// Hold a reference for cachedHdTexture, including loose images without an
// HD pack. Check the file system once, never on every inventory repaint.
static const std::shared_ptr<SDL_Surface>& looseImage(std::map<int, std::shared_ptr<SDL_Surface>>& cache,
    const std::string& path, const char* folder, int num)
{
    auto [it, fresh] = cache.try_emplace(num);
    if (fresh)
    {
        const auto file = std::format("{}{}/{}.png", path, folder, num);
        if (filefunc::fileExist(file)) it->second.reset(loadSurfaceFromFile(file), SDL_DestroySurface);
    }
    return it->second;
}

void GuiRenderer::drawRolePortrait(int id, const TRole& role, int px, int py)
{
    drawHeadPic(role.HeadNum, px, py, view.content.portraitVariant(id, role));
}

void GuiRenderer::drawHeadPic(int num, int px, int py, std::string_view variant)
{
    headPicture(num, px, py, variant, nullptr);
}

void GuiRenderer::rolePortrait(int id, const TRole& role, SDL_Rect box)
{
    portrait(role.HeadNum, box, view.content.portraitVariant(id, role));
}

void GuiRenderer::portrait(int num, SDL_Rect box, std::string_view variant)
{
    if (num < 0) return;
    panel(box, ui::Panel::Portrait);
    const int border = box.w < 60 ? 2 : 5;
    SDL_Rect inner{box.x + border, box.y + border, box.w - 2 * border, box.h - 2 * border};
    // Enlarged busts use the highest installed mip even at 720p.
    const int density = gui->hd.density();
    if (box.w > 60) gui->hd.setDensity(4);
    headPicture(num, box.x + (box.w - 60) / 2, box.y + (box.h + 60) / 2, variant, &inner);
    gui->hd.setDensity(density);
}

void GuiRenderer::artworkIndicator(SDL_Rect box, ArtworkStatus status)
{
    const int x = box.x + box.w / 2, y = box.y + box.h / 2;
    if (status == ArtworkStatus::Failed)
    {
        fill({x - 5, y - 1, 10, 2}, ui::muted);
        return;
    }
    const int radius = std::clamp(std::min(box.w, box.h) / 5, 6, 13);
    const int dot = radius / 4 + 1;
    const int phase = int(SDL_GetTicks() / 70 % 12);
    for (int i = 0; i < 12; ++i)
    {
        const double angle = (phase - i) * std::numbers::pi / 6;
        fill({x + int(std::lround(radius * std::cos(angle))) - dot / 2,
              y + int(std::lround(radius * std::sin(angle))) - dot / 2, dot, dot}, ui::light, 100 - 7 * i);
    }
    // A stationary menu or dialogue otherwise repaints only on input.
    display.frameRequested = true;
}

void GuiRenderer::headPicture(int num, int px, int py, std::string_view variant, const SDL_Rect* box)
{
    SDL_Surface* target = gui->surfaces().screen;
    if (num < 0 || !target) return;
    const SDL_Rect bounds = box ? *box : SDL_Rect{px, py - 60, 60, 60};
    if (usesAssetBundles() && !gui->headIndexLoaded)
    {
        const auto status = preparePortraits(num);
        if (status != ArtworkStatus::Ready) return artworkIndicator(bounds, status);
    }
    auto* sprite = num < ensurePortraits() ? &gui->hSprites[num] : nullptr;
    auto packed = [&] {
        if (!sprite) return false;
        if (sprite->surface) return true;
        const int first = num ? gui->headEnds[num - 1] : 0;
        const int length = gui->headEnds[num] - first;
        if (!length) return false;
        const auto record = std::span{gui->headBytes}.subspan(first, length);
        auto decoded = decodeSprites({&length, 1}, record, gui->palette, loadSurfaceFromMem);
        decoded.front().hd = sprite->hd;
        *sprite = std::move(decoded.front());
        return bool(sprite->surface);
    };
    auto draw = [&](HdSample hd) {
        if (box && hd.image) return gui->presenter.picture(hd, *box);
        SpriteDraw command;
        command.sprite = sprite;
        command.hd = std::move(hd);
        command.x = px;
        command.y = py;
        command.clip = {0, 0, target->w, target->h};
        if (!command.hd.image) std::memcpy(command.palette.data(), gui->aCol1, command.palette.size());
        if (box && sprite && sprite->surface)
        {
            // Rasterize packed DOS coverage once, so a 60px portrait also
            // fills the enlarged matte when no HD replacement is installed.
            auto& image = gui->surfaces().classicHeads[num];
            if (!image)
            {
                image.reset(SDL_CreateSurface(60, 60, SDL_PIXELFORMAT_ARGB8888), SDL_DestroySurface);
                if (!image) return;
                command.x = 0;
                command.y = 60;
                command.clip = {0, 0, 60, 60};
                executeSprite(command, image.get(), 1, 1, true);
            }
            return gui->presenter.picture({image, {}, {0, 0, 60, 60}}, *box);
        }
        gui->presenter.sprite(std::move(command), target);
    };
    auto blitLoose = [&](int id) {
        if (usesAssetBundles() && !gui->surfaces().headSurface.contains(id))
        {
            const auto status = requestAssetFiles(std::format("{}head/{}.png", view.content.appPath, id));
            if (status == ArtworkStatus::Failed) return false;
            if (status == ArtworkStatus::Loading)
            {
                artworkIndicator(bounds, status);
                return true;
            }
        }
        const auto& image = looseImage(gui->surfaces().headSurface, view.content.appPath, "head", id);
        if (!image) return false;
        const SDL_Rect dest = box ? *box : SDL_Rect{px, py - 60, image->w, image->h};
        gui->presenter.picture({image, {}, {0, 0, image->w, image->h}}, dest);
        return true;
    };

    auto drawHd = [&](std::string_view key) {
        if (!sprite || !sprite->hd) return false;
        const auto status = gui->hd.prepareUiImage(*sprite->hd, key);
        if (status == ArtworkStatus::Failed) return false;
        if (status == ArtworkStatus::Loading)
        {
            artworkIndicator(bounds, status);
            return true;
        }
        auto hd = gui->hd.sample(*sprite->hd, 0, 0, false, key);
        if (!hd.image) return false;
        draw(std::move(hd));
        return true;
    };
    if (!variant.empty())
    {
        if (drawHd(variant)) return;
        // DOS 93 is a ninja. The loose 93.png depicts 李沅芷. Conversely
        // only the loose 111.png depicts 游駒, the packed 111 is an innkeeper.
        if (variant == "ninja" && num == 93 && gui->packedNinja && packed())
            return draw({});
        if (variant == "you-ju" && num == 140 && gui->looseYouJu && blitLoose(111)) return;
    }
    // Literal script requests and unmatched roles retain numbered lookup.
    if (drawHd({})) return;
    // H111 is an innkeeper in hdgrp and in script 1002. The shipped loose
    // file belongs to R111, whose physical fight archive is actually H140.
    if (num == 111 && gui->packedInnkeeper && view.content.dialoguePortraits && packed())
        return draw({});
    if (!blitLoose(num) && packed()) draw({});
}

void GuiRenderer::drawIPic(int num, int px, int py, Uint64* decodeDeadline)
{
    if (num < 0) return;
    const SDL_Rect bounds{px, py, 40, 40};
    if (gui->looseItems)
    {
        auto& cache = gui->surfaces().itemSurface;
        const auto status = usesAssetBundles() && !cache.contains(num)
            ? requestAssetFiles(std::format("{}item/{}.png", view.content.appPath, num)) : ArtworkStatus::Ready;
        if (status == ArtworkStatus::Loading) return artworkIndicator(bounds, status);
        if (status == ArtworkStatus::Ready)
        {
            const auto& image = looseImage(cache, view.content.appPath, "item", num);
            if (image)
            {
                gui->presenter.picture({image, {}, {0, 0, image->w, image->h}}, {px, py, image->w, image->h});
                return;
            }
        }
    }
    const int id = view.content.itemBeginPic + num;
    if (usesAssetBundles() && gui->mSprites.empty())
    {
        // An item reward can arrive indoors before the first world draw.
        const auto& root = view.content.appPath;
        const auto status = requestAssetFiles(root + "resource/mmap.idx\n" + root + "resource/mmap.grp\n" +
                                              root + "resource/cloud.idx\n" + root + "resource/cloud.grp");
        if (status != ArtworkStatus::Ready) return artworkIndicator(bounds, status);
        ensureMapTiles(MapTiles::World);
    }
    if (usesAssetBundles() && size_t(id) < gui->mSprites.size())
    {
        const auto& sprite = gui->mSprites[id];
        Uint64 single = 0;
        const auto status = sprite.hd ? gui->hd.prepareUiImage(*sprite.hd, {}, decodeDeadline ? decodeDeadline : &single)
                                      : ArtworkStatus::Ready;
        if (status == ArtworkStatus::Loading) return artworkIndicator(bounds, status);
        if (status == ArtworkStatus::Failed)
        {
            SpriteDraw draw;
            draw.sprite = &sprite;
            draw.x = px;
            draw.y = py;
            draw.clip = {0, 0, screenWidth(), screenHeight()};
            std::memcpy(draw.palette.data(), gui->aCol, draw.palette.size());
            gui->presenter.sprite(std::move(draw), gui->surfaces().screen);
            return;
        }
    }
    drawMPic(id, px, py);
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
    {
        // Keep the HD cover at source resolution until the final screen blit.
        auto& cover = gui->surfaces().titleCover;
        auto& title = gui->surfaces().titleBackdrop;
        if (!cover && !title)
            cover.reset(loadSurfaceFromFile(checkFileName(view, "resource/open.webp")), SDL_DestroySurface);
        if (cover)
        {
            const SDL_Rect dst{(screenWidth() - 640) / 2, (screenHeight() - 400) / 2, 640, 400};
            const auto now = SDL_GetTicks();
            const int step = std::max(4, 1000 / displayRefreshRate());
            gui->nextTitleFrame = now + uint64_t(step);
            gui->presenter.titleCover(cover, dst, preferences.environment.fixedTime.value_or(now));
            drawVirtualKey();
            break;
        }
        if (!title)
        {
            title = SDL_CreateSurface(screenWidth(), screenHeight(), SDL_PIXELFORMAT_ARGB8888);
            if (!title) break;
            SDL_FillSurfaceRect(title, nullptr, 0xff000000);
            SurfaceHandle image;
            image = loadSurfaceFromFile(checkFileName(view, "resource/open.png"));
            if (image)
            {
                auto pos = preferences.openPicPosition;
                if (pos.x < 0) pos.x = (title->w - image->w) / 2;
                if (pos.y < 0) pos.y = (title->h - image->h) / 2;
                const SDL_Rect dst{pos.x, pos.y, image->w, image->h};
                SDL_SetSurfaceColorMod(image, 255, 239, 211);
                SDL_BlitSurface(image, nullptr, title, &dst);
            }
            SDL_SetSurfaceBlendMode(title, SDL_BLENDMODE_NONE);
        }
        gui->presenter.blitScaled(title, nullptr, gui->surfaces().screen, nullptr, true, 1);
        drawVirtualKey();
        break;
    }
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
    gui->waitingForWorld=false;
    gui->presenter.clear(gui->surfaces().screen);
    if (display.background)
    {
        display.background();
    }
    else
    {
        redraw();
        if (gui->waitingForWorld) return;
        // Only keyboard changes set a notice. Keep it behind script text and
        // menus, and out of native captures and scripted background frames.
        const int location = view.state.control.location;
        if ((location == 0 || location == 1 || (location==2 && preferences.environment.battles())) &&
            SDL_GetTicks() < display.environmentNoticeUntil)
        {
            const auto& text = display.environmentNotice;
            const int width = drawLength(text) * 10 + 20;
            const int x = (screenWidth() - width) / 2;
            panel({x, 12, width, 30}, ui::Panel::Caption);
            label(text, {x + 8, 12, width - 16, 30}, ui::ivory, 18, ui::Align::Center);
        }
    }
    paintScriptOverlays();
    for (const auto& layer : display.layers)
    {
        if (!layer.floor) layer.paint();
    }
}

void GuiRenderer::paintFloor()
{
    for (const auto& layer : display.layers)
        if (layer.floor) layer.paint();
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
                    panel({cue.x, cue.y, cue.width + 1, cue.height + 1}, ui::Panel::Caption);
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

TPosition GuiRenderer::mapTileAt(float px, float py) const
{
    const auto& pos = view.state.exploration;
    if (onWorldMap())
        return worldView().tileAt(px, py, cameraShift(), pos.worldX, pos.worldY);
    return sceneTileAt(px, py, {preferences.centerX, preferences.centerY}, cameraShift(),
                       pos.sceneX, pos.sceneY, view.state.campaign.sceneTiles[pos.currentScene][4]);
}

void GuiRenderer::drawMapCursor(TPosition tile)
{
    const auto& pos = view.state.exploration;
    const bool world = onWorldMap();
    if (!world && (unsigned(tile.x) >= 64 || unsigned(tile.y) >= 64)) return;
    auto position = getPositionOnScreen(tile.x, tile.y, world ? pos.worldX : pos.sceneX,
                                        world ? pos.worldY : pos.sceneY);
    const int rise = world ? 0 : view.state.campaign.sceneTiles[pos.currentScene][4][tile.x][tile.y];
    position.y -= rise;
    const auto pan = cameraShift();
    SDL_Point center{position.x + pan.x + groundCenter.x, position.y + pan.y + groundCenter.y}, viewport{};
    if (world)
    {
        const auto extent = worldView();
        center.x += extent.width / 2 - extent.center.x;
        center.y += extent.height / 2 - extent.center.y;
        viewport = {extent.width, extent.height};
    }
    auto& cursor = gui->presenter.mapCursor(center, viewport);
    const int depth = world ? 0 : calBlock(tile.x,tile.y);
    if (gui->scrolling)
    {
        gui->map.coverCursor(cursor,depth,rise>0);
        return;
    }
    if (!world)
    {
        const auto& map = gui->surfaces().mapGround;
        // Flat ground writes zero. Raised ground shares the cell's depth.
        cursor.coverDepth(gui->blockImg.data(),map->w,map->h,gui->hd.hasBase() ? gui->terrain.density : 1,
                          gui->blockScreen.x,gui->blockScreen.y,rise>0 ? depth : std::max(0,depth-1));
    }
    if (gui->environment.active())
        for (const auto& item : gui->directForeground)
            cursor.cover(item.sprite,item.hd,item.x,item.y);
}

// Match the 2x material grid to a whole number of art pixels on both
// maps. SDL scales the composited crop just once at the display boundary.
// On low-core, single-threaded, or WebGL hosts avoid the 4x supersampling
// cliff at 1080p where 4x software rasterization quadruples CPU and upload cost.
static int mapScale(int width,int height,int w,int h)
{
#if defined(KYS_SINGLE_THREADED) || defined(__EMSCRIPTEN__)
    if (width<=1920 && height<=1080) return 2;
#else
    if (width<=1920 && height<=1080 && availableHardwareCores()<=2) return 2;
#endif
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
    gui->map.setOverlayOpen(!display.layers.empty());
    auto result=MapScroll::WorldDraw::Fallback;
    if (gui->renderer && !preferences.bigPngTile && gui->environment.active())
        result=gui->map.drawWorld(view.content,gui->mSprites,gui->hd,gui->environment,preferences.environment,
                                  gui->presenter,pos.worldX,pos.worldY,worldActorPicture(),pan,
                                  w,h,density,mapTransitionActive() && !gui->travelStart);
    gui->scrolling=result==MapScroll::WorldDraw::Ready;
    if (result==MapScroll::WorldDraw::Pending)
    {
        if (gui->hd.hasBase()) gui->hd.setDensity(gui->terrain.density);
        gui->waitingForWorld=true;
        return;
    }
    // Returning through the same door is a new visit even if the terrain
    // is still cached. Direct rendering records its sky during paint().
    gui->activeScene=-1;
    if (gui->scrolling && preferences.environment.weather==Weather::Auto && !preferences.environment.fixedTime)
        gui->environment.leaveScene(gui->map.forecast());
    else gui->environment.leaveScene();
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
    if (gui->scrolling || gui->environment.active()) paintFloor();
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
                                     worldActorPicture(),preferences.bigPngTile==0,0,0,
                                     gui->environment.active() ? &gui->environment : nullptr);
    gui->hd.prefetchWorld(gui->mSprites,tiles);
    gui->directForeground.clear();
    bool floorPending = !gui->environment.active();
    for (const auto& tile : tiles)
    {
        if (floorPending && tile.c!=INT_MIN)
        {
            paintFloor();
            floorPending=false;
        }
        const auto p=getPositionOnScreen(tile.x,tile.y,cx,cy);
        drawSprite((const char*)gui->aCol,tile.b,p.x,p.y,gui->mSprites,
            nullptr,nullptr,0,0,nullptr,nullptr,0,0,tile.c,0,0,0,{extent.width,extent.height});
    }
    if (floorPending) paintFloor();
}

void GuiRenderer::drawWorldLabels()
{
    if (!preferences.showSubsceneName) return;
    const auto pan = cameraShift();
    const auto extent = worldView();
    const auto& pos = view.state.exploration;
    for (int i = 0; i < view.state.campaign.sceneAmount; ++i)
    {
        const auto& scene = view.state.campaign.scenes[i];
        const int sx = scene.MainEntranceX1, sy = scene.MainEntranceY1;
        if (unsigned(sx) >= 480 || unsigned(sy) >= 480) continue;
        const auto p = getPositionOnScreen(sx, sy, pos.worldX, pos.worldY);
        const auto a = extent.onScreen({p.x + 18 + pan.x, p.y + pan.y});
        // The fixed-width name field holds at most five full-width glyphs.
        // Cull before converting potentially hundreds of offscreen names.
        if (a.x < -60 || a.x >= screenWidth() + 60 || a.y < -2 || a.y >= screenHeight() + 26) continue;
        const auto name = cp950toutf8(scene.Name, sizeof(scene.Name));
        const int length = drawLength(name);
        if (length <= 0) continue;
        const int width = length * 9 + 16;
        caption(name, a.x - width / 2, a.y - 26, width);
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
    // Dialogue and scripted cameras use the same resident page as walking.
    // An event at the player's tile may already supply the character art.
    const bool scripted = image.event >= 0;
    const bool replaced = scripted && size_t(image.event) < std::size(image.objects) &&
        image.objects[image.event][10] == image.x && image.objects[image.event][9] == image.y &&
        image.objects[image.event][5] > 0;
    const int cx = scripted ? image.cameraX : image.x, cy = scripted ? image.cameraY : image.y;
    const auto pan = scripted ? TPosition{} : cameraShift();
    if (gui->renderer && !preferences.bigPngTile && gui->hd.hasBase() && gui->environment.active())
    {
        const int w = screenWidth(), h = screenHeight();
        int width = preferences.resolutionX, height = preferences.resolutionY;
        SDL_GetRenderOutputSize(gui->renderer, &width, &height);
        const int density = mapScale(width, height, w, h);
        const int pic = scripted && image.picture > 0 ? image.picture : view.content.beginWalkPic + image.face * 7 + image.step;
        const int rise = image.tiles[4][image.x][image.y] - (scripted ? 0 : animation.camera.heightOffset());
        std::optional<TPosition> actor;
        if (scripted) actor = TPosition{image.x, image.y};
        gui->presenter.clear(gui->surfaces().screen);
        gui->hd.setDensity(density);
        gui->map.setOverlayOpen(!display.layers.empty());
        gui->scrolling = gui->map.drawScene(gui->terrain, gui->sSprites, gui->hd, gui->environment,
            preferences.environment, gui->presenter, {gui->imageWidth / 2, preferences.centerY + 9}, gui->aCol,
            cx, cy, replaced ? -1 : pic, calBlock(image.x, image.y), rise, pan, w, h, density, actor);
        gui->hd.setDensity(gui->terrain.density);
        if (gui->scrolling)
        {
            paintFloor();
            drawVirtualKey();
            return;
        }
    }
    const auto lt = calLtPosOnImageByCenter(cx, cy);
    loadScenePart(lt.x - pan.x, lt.y - pan.y);
    gui->directForeground.clear();
    if (!gui->environment.active()) paintFloor();
    if (!replaced) drawRoleOnScene(image, cx, cy);
    gui->presenter.environment(gui->environment);
    // Lighting can replace water pixels entirely. Apply the ring after
    // lighting, using the original actor silhouette to retain floor depth.
    if (gui->environment.active()) paintFloor();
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
    const auto groundMode=expandGroundOnImg(gui->surfaces().mapGround, image.tiles, true);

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
        gui->environment.layout(image.tiles, gui->sSprites,false,groundMode,image.scene);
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
        int elevation=image.tiles[5][x][y], layer=-1, offset=0;
        const int support=image.tiles[1][x][y]/2;
        if (support>0 && support<gui->sPicAmount && num<gui->sPicAmount &&
            gui->environment.wallHanging(gui->sSprites[support].hd,gui->sSprites[num].hd))
        {
            // Tall framed art already includes its hanging height in the HD
            // pivot. Register every piece to the same elevated wall footing.
            const auto& art=*gui->sSprites[num].hd;
            if (art.height>=30*art.scale)
            {
                elevation=std::min(elevation,image.tiles[4][x][y]+7);
                // Center the narrow calligraphy between the carved vents,
                // following the wall's 1:2 slope.
                const auto wall=gui->sSprites[support].hd->source;
                if (art.source==318095596u && (wall==870652597u || wall==969655964u))
                {
                    // Use the preceding bay so the next tile cannot overpaint the frame.
                    offset=-14;
                    elevation=image.tiles[4][x][y]+11;
                }
            }
            layer=2;
        }
        initialSPic(num, pos.x+offset, pos.y - elevation, x1, y1, w, h, 1, depth, layer);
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

GroundMode GuiRenderer::expandGroundOnImg(SDL_Surface* img, const int16_t (*tiles)[64][64], bool sceneMode)
{

    if (preferences.expandGround == 0 || !img)
    {
        return GroundMode::Disabled;
    }

    const auto& ground=tiles[0];
    if (gui->hd.hasBase()) ensureMapTiles(sceneMode ? MapTiles::Scene : MapTiles::Battle);
    const auto& group=sceneMode ? gui->sSprites : gui->wSprites;
    const bool blackBase=gui->hd.hasBase() && !group.empty() && group[0].hd && group[0].hd->source==752343475u;
    const auto mode=expandGroundTiles(tiles,gui->extendedGround,blackBase);
    const bool cutaway=mode!=GroundMode::Open;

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
                if (mode!=GroundMode::Ceiling) continue;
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
    return mode;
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

void GuiRenderer::blitTerrain(int x, int y, bool battle, bool buildings)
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
            (!battle || preferences.environment.battles()) && gui->environment.active() ? &gui->environment : nullptr);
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
    int face, uint32_t mixColor, int mixAlpha, int alpha_, bool marked)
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
    if (marked)
        panel({pos.x - 5, pos.y - hpOffset - (preferences.showBattleHp ? 13 : 7), 10, 11}, ui::Panel::Hit);
    if (preferences.showBattleHp != 0)
    {
        // HP bar above head
        int maxHP = image.role.MaxHP;
        int curHP = image.role.CurrentHP;
        if (maxHP > 0)
        {
            int hpAlpha = 100 - mixAlpha;
            if (hpAlpha > 0)
            {
                const int bx = pos.x - 13, by = pos.y - hpOffset;
                const int fw = curHP <= 0 ? 0 : std::clamp(24 * curHP / maxHP, 1, 24);
                fill({bx, by, 26, 5}, ui::coal, hpAlpha * 9 / 10);
                fill({bx + 1, by + 1, fw, 3}, image.actor.Team == 0 ? 0x99c8df : 0xef8469, hpAlpha);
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
    const auto groundMode=expandGroundOnImg(gui->surfaces().mapGround, map.tiles, false);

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
        if (preferences.environment.battles()) gui->environment.layout(map.tiles,gui->wSprites,true,groundMode);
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

void GuiRenderer::loadBfieldPart(int cx, int cy)
{
    battleCamera.x = cx;
    battleCamera.y = cy;
    gui->scrolling = false;
    if (!gui->surfaces().mapGround || !gui->surfaces().screen)
    {
        return;
    }
    if (gui->renderer && !preferences.bigPngTile &&
        gui->hd.hasBase() && preferences.environment.battles() && gui->environment.active())
    {
        const int w = screenWidth(), h = screenHeight();
        int width = preferences.resolutionX, height = preferences.resolutionY;
        SDL_GetRenderOutputSize(gui->renderer, &width, &height);
        const int density = mapScale(width, height, w, h);
        gui->presenter.clear(gui->surfaces().screen);
        gui->hd.setDensity(density);
        gui->map.setOverlayOpen(!display.layers.empty());
        gui->scrolling = gui->map.drawBattle(gui->terrain, gui->wSprites, gui->hd, gui->environment,
            preferences.environment, gui->presenter, {gui->imageWidth / 2, preferences.centerY + 9},
            gui->aCol, cx, cy, w, h, density);
        gui->hd.setDensity(gui->terrain.density);
        if (gui->scrolling) return;
    }
    TPosition lt = calLtPosOnImageByCenter(cx, cy);
    gui->presenter.clear(gui->surfaces().screen);
    blitTerrain(lt.x, lt.y, true);
    blitTerrain(lt.x, lt.y, true, true);
    if (preferences.environment.battles()) gui->presenter.environment(gui->environment);
}

int GuiRenderer::drawBattleCursor(const GuiBattleAim& request, int aimX, int aimY)
{
    const auto effect = buildBattleEffectMask(view.state, request.originX, request.originY, aimX, aimY,
        request.area, request.range, request.radius);
    // The tile at the caster's feet connects the traces but never gains
    // an arrowhead. All affected actors come from the rule mask below.
    const bool trace = request.area == 1 || request.area == 2;
    const auto origin = [&](int x, int y) { return x == request.originX && y == request.originY; };
    const auto zone = [&](int x, int y) -> std::optional<ui::Panel> {
        if (unsigned(x) >= 64 || unsigned(y) >= 64 || view.state.battle.battleField[0][x][y] <= 0)
            return {};
        if (trace && (origin(x, y) || effect.cells[x][y])) return ui::Panel::Trace;
        if (request.area == 3 && effect.cells[x][y]) return ui::Panel::Effect;
        if (!trace && request.selectable(x, y)) return ui::Panel::Reach;
        return {};
    };
    loadBfieldPart(request.originX, request.originY);
    fill({0, 0, screenWidth(), screenHeight()}, ui::coal, 26);
    for (int x = 0; x < 64; ++x)
    {
        for (int y = 0; y < 64; ++y)
        {
            const auto style = zone(x, y);
            if (!style || (trace && origin(x, y))) continue;
            const auto p = getPositionOnScreen(x, y, request.originX, request.originY);
            if (p.x < -18 || p.x >= screenWidth() + 18 || p.y < -9 || p.y >= screenHeight() + 9) continue;
            const SDL_Rect tile{p.x - 18, p.y - 9, 36, 18};
            if (request.area == 3 && request.selectable(x, y))
            {
                // Let selectable centres show through the affected area.
                // Only the actual attack boundary receives an outline.
                gui->presenter.panel(tile, ui::Panel::Reach, 0);
                if (*style == ui::Panel::Reach) continue;
            }
            Uint8 edges = 0;
            if (zone(x, y - 1) != style) edges |= ui::NW;
            if (zone(x - 1, y) != style) edges |= ui::NE;
            if (zone(x, y + 1) != style) edges |= ui::SE;
            if (zone(x + 1, y) != style) edges |= ui::SW;
            gui->presenter.panel(tile, *style, edges);
        }
    }
    // A cross is always centred on the caster, even while inspecting a foe.
    const auto cursor = getPositionOnScreen(request.area == 2 ? request.originX : aimX,
        request.area == 2 ? request.originY : aimY, request.originX, request.originY);
    panel({cursor.x - 22, cursor.y - 11, 44, 22}, ui::Panel::Aim);
    // Keep fighters in their original colours and on the untinted sprite path.
    const bool offensive = request.action == BattleAction::Attack || request.action == BattleAction::Poison ||
                           request.action == BattleAction::Item;
    int targets = 0;
    for (int i1 = 0; i1 <= 63; i1++)
    {
        for (int i2 = 0; i2 <= 63; i2++)
        {
            int bnum2 = view.state.battle.battleField[2][i1][i2];
            if (bnum2 >= 0 && view.state.battle.battleRoles[bnum2].Dead == 0)
            {
                const auto& actor = view.state.battle.battleRoles[bnum2];
                const bool marked = offensive && actor.Team != view.state.battle.battleRoles[request.actor].Team && effect.cells[i1][i2] > 0;
                if (marked) ++targets;
                drawBattleActorImage({actor, view.state.campaign.roles[actor.rnum]}, i1, i2,
                                     request.originX, request.originY, actor.Face, 0, 0, 75, marked);
            }
        }
    }
    drawProgress();
    drawVirtualKey();
    return targets;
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

    if (!progressMode || gui->progressHeads.size() != actors.size() || actors.empty()) return;

    // Keep the turn order and 0..10000 scale visible between the menus.
    // Draw the actor nearest the next turn last if portraits overlap.
    constexpr int left = 139, span = 522, side = 36;
    const int y = screenHeight() - 59;
    panel({left - 9, y, span + 18, 49}, ui::Panel::Caption);
    fill({left + 5, y + 24, span - 10, 1}, ui::rule, 60);
    for (int i = 1; i < 10; ++i)
        fill({left + i * span / 10, y + 22, 1, 5}, ui::rule, 75);

    std::vector<const TBattleRole*> order;
    order.reserve(actors.size());
    for (const auto& actor : actors)
        if (!actor.Dead && unsigned(actor.BHead) < gui->progressHeads.size()) order.push_back(&actor);
    std::stable_sort(order.begin(), order.end(), [](const auto* a, const auto* b) {
        return a->RealProgress < b->RealProgress;
    });
    for (const auto* actor : order)
    {
        const int x = left + std::clamp(int(actor->RealProgress), 0, 10000) * (span - side) / 10000;
        const auto& [head, variant] = gui->progressHeads[actor->BHead];
        portrait(head, {x, y + 6, side, side}, variant);
        fill({x + 4, y + 41, side - 8, 2}, actor->Team == 0 ? ui::yin : ui::wounded);
    }
}

void GuiRenderer::drawVirtualKey()
{
    // Virtual-key drawing is disabled.
}

} // namespace kysppc

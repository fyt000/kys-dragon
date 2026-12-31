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

GuiRenderer::GuiRenderer(GameView source, GuiDisplayState& display, GuiAnimationState& clock, GuiPreferences& settings,
    AudioPlayer& player) :
    display(display),
    preferences(settings),
    audio(player),
    view(source),
    animation(clock),
    gui(std::make_unique<Data>())
{
}

GuiRenderer::~GuiRenderer() = default;

SceneImage GuiRenderer::sceneImage() const
{
    auto image = captureSceneImage(view.state);
    if (animation.sceneIdle) image.step = 0;
    // Ambient animation is a display clock. The script-defined current/start/end
    // pictures stay authoritative; rendering never advances those record words.
    for (auto& object : image.objects)
    {
        const int first = object[scene::EventFirstFrame], last = object[scene::EventLastFrame];
        if (first < last)
        {
            auto& picture = object[scene::EventPicture];
            const unsigned frames = (last - first) / 2 + 1;
            const unsigned initial = picture >= first && picture <= last ? (picture - first) / 2 : 0;
            picture = first + 2 * ((initial + animation.ambientFrame) % frames);
        }
    }
    return image;
}

void GuiRenderer::clearBattlePortraits()
{
    gui->presenter.clear(gui->surfaces().screen);
    gui->progressHeads.clear();
    for (auto& group : gui->fSprites) { group.clear(); }
    gui->mapDirty = true;
}

const SurfaceResources& GuiRenderer::surfaces() const { return gui->surfaces(); }

bool GuiRenderer::blit(SDL_Surface* from, const SDL_Rect* source, SDL_Surface* to, SDL_Rect* destination)
{ return gui->presenter.blit(from, source, to, destination); }

void GuiRenderer::startTextInput(const SDL_Rect& area)
{
    SDL_StartTextInput(gui->window);
    SDL_SetTextInputArea(gui->window, &area, 0);
}

void GuiRenderer::stopTextInput() { SDL_StopTextInput(gui->window); }

int GuiRenderer::screenWidth() { return gui->surfaces().screen ? gui->surfaces().screen->w : preferences.centerX * 2; }

int GuiRenderer::screenHeight() { return gui->surfaces().screen ? gui->surfaces().screen->h : preferences.centerY * 2; }

void GuiRenderer::applyRenderScale()
{ gui->presenter.setScaleMode(preferences.smooth == 0 ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR); }

bool GuiRenderer::beginMapTransition()
{
    animation.camera.reset();
    if (!gui->renderer || display.background || display.layers.empty() || !gui->presenter.holdFrame())
    {
        requestFrame();
        return false;
    }
    gui->travelLayer = display.layers.back().id;
    gui->travelStart.reset();
    return true;
}

bool GuiRenderer::mapTransitionActive() const { return gui->travelLayer != 0; }

bool GuiRenderer::mapTransitionTimedOut(uint64_t requestedAt) const
{
    // Give slow, sliced loads their own watchdog. The 200 ms dissolve
    // gets its full duration even after a long first terrain upload.
    const auto now = SDL_GetTicks();
    return gui->travelStart ? now - *gui->travelStart >= 400 : now - requestedAt >= 5000;
}

void GuiRenderer::endMapTransition()
{
    if (gui->waitingForWorld) requestFrame();
    gui->presenter.releaseFrame();
    gui->travelLayer = 0;
    gui->waitingForWorld = false;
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
    const SDL_FRect box{ 4, 4, 8.f + SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE * float(label.size()), 14 };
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
    if (display.painting || !gui->renderer || !gui->surfaces().screen) { return; }
#ifdef __EMSCRIPTEN__
    const double frameStart = emscripten_get_now();
    // Wake stationary UI once on a source change or after a failed read's cooldown.
    if (EM_ASM_INT({ return Module.artworkRefreshDue() ? 1 : 0; })) requestFrame();
#endif
    audio.poll();
    if (mapTransitionActive())
    {
        // A new modal (including the quit prompt) always takes priority.
        if (display.layers.empty() || display.layers.back().id != gui->travelLayer || display.background)
            endMapTransition();
        requestFrame();
    }
    if (display.background || view.state.control.location >= 2) animation.camera.reset();
    if (animation.camera.advance(SDL_GetTicks())) requestFrame();
    if (!display.background && view.state.control.location == 3 && gui->surfaces().titleCover
        && !preferences.environment.fixedTime && SDL_GetTicks() >= gui->nextTitleFrame)
        requestFrame();
    if (!display.frameRequested && !display.background && view.state.control.location <= 2
        && !preferences.environment.fixedTime && gui->scrolling && gui->map.active())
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
        static const bool trace = SDL_GetHintBoolean("KYS_RENDER_STATS", false);
        if (trace) SDL_Log("Render %s", renderStats().json().c_str());
    }
    if (mapTransitionActive())
    {
        const auto now = SDL_GetTicks();
        if (!gui->travelStart) gui->travelStart = now;
        // About twelve frames at 60 Hz, with no brightness jump at either
        // endpoint. Starting the clock here excludes the first map load.
        constexpr double durationMs = 200.;
        const double t = std::min(1., double(now - *gui->travelStart) / durationMs);
        const double reveal = t * t * (3 - 2 * t);
        gui->presenter.blendHeldFrame(gui->renderer, Uint8(std::lround(255 * (1 - reveal))));
        if (t >= 1.) endMapTransition();
    }
    // Keep the live overlay out of cached transitions and offline captures.
    if (preferences.showFps)
        gui->fps.draw(gui->renderer, SDL_GetTicks());
    else if (gui->fps.sampleStart)
        gui->fps = { };
    if (SDL_RenderPresent(gui->renderer) && preferences.showFps) ++gui->fps.frames;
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
    if (!gui->window) { return; }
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
    if (inserted) { entry->second = loadSurfaceFromFile(checkFileName(view, name)); }
    SDL_Surface* img = entry->second;
    if (!img) { return; }
    if (x < 0) { x = preferences.centerX - img->w / 2; }
    if (y < 0) { y = preferences.centerY - img->h / 2; }
    SDL_Rect dst = { x, y, img->w, img->h };
    blit(img, nullptr, gui->surfaces().screen, &dst);
}

uint32_t GuiRenderer::colColor(uint8_t num)
{
    if (num * 3 + 2 >= 768) { return 0; }
    return SDL_MapRGB(SDL_GetPixelFormatDetails(gui->surfaces().screen->format),
        SDL_GetSurfacePalette(gui->surfaces().screen), gui->aCol[num * 3] * 4, gui->aCol[num * 3 + 1] * 4,
        gui->aCol[num * 3 + 2] * 4);
}

void GuiRenderer::drawRectangleWithoutFrame(SDL_Surface* sur, int x, int y, int w, int h, uint32_t color, int alpha)
{
    if (sur) { gui->presenter.rectangle({ x, y, w, h }, color, 0, alpha, false); }
}

struct GuiRenderer::SpriteOptions
{
    bool useDepth = false;
    int depth = 0;
    int alpha = 0;
    uint32_t mixColor = 0;
    int mixAlpha = 0;
    SDL_Point viewport{ };
    std::string_view fighter{ };
};

std::optional<int> GuiRenderer::drawSprite(
    const SpriteGroup& pictures, int num, int px, int py, const SpriteOptions& options)
{
    if (num < 0 || num >= int(pictures.size())) { return std::nullopt; }
    SDL_Surface* target = gui->surfaces().screen;
    const auto viewport = options.viewport;
    if (!target) { return std::nullopt; }
    SpriteDraw draw;
    draw.sprite = &pictures[num];
    draw.x = px;
    draw.y = py;
    if (viewport.x)
    {
        // Keep px/py in the original projection for selecting map variants.
        // The actor stays at the pivot while the ground pans.
        const bool actor = px == preferences.centerX && py == preferences.centerY && &pictures == &gui->mSprites
            && num == worldActorPicture();
        const auto pan = actor ? TPosition{ } : cameraShift();
        draw.x += viewport.x / 2 - preferences.centerX + pan.x;
        draw.y += viewport.y / 2 - preferences.centerY + pan.y;
    }
    draw.clip = { 0, 0, target->w, target->h };
    draw.alpha = options.alpha;
    draw.depth = options.depth;
    draw.mixColor = options.mixColor;
    draw.mixAlpha = options.mixAlpha;
    // A queued battle can still be on screen after the campaign has returned
    // to a scene. Depth and contact lighting belong to the displayed page.
    const auto depth = options.useDepth && gui->scrolling ? gui->map.battleDepth() : MapScroll::BattleDepth{ };
    if (depth.blocks)
    {
        draw.blocks = depth.blocks;
        draw.coarseBlocks = depth.coarseBlocks;
        draw.blockScale = depth.scale;
        draw.blockWidth = depth.width;
        draw.blockHeight = depth.height;
        draw.coarseWidth = depth.coarseWidth;
        draw.coarseHeight = depth.coarseHeight;
        draw.blockX = depth.offset.x;
        draw.blockY = depth.offset.y;
    }
    else if (options.useDepth)
    {
        draw.blocks = gui->terrain.depth();
        // A standalone pose can be requested before the first map. Its
        // visible pixels use the same fade as an unobstructed fighter.
        if (!draw.blocks) draw.alpha = draw.fade(false);
        draw.blockX = gui->blockScreen.x;
        draw.blockY = gui->blockScreen.y;
        draw.blockScale = gui->terrain.density;
        draw.blockWidth = gui->terrain.ground()->w;
        draw.blockHeight = gui->terrain.ground()->h;
    }
    if (gui->hd.hasBase() || draw.sprite->hd)
    {
        const bool world = &pictures == &gui->mSprites;
        const auto dx = px - preferences.centerX, dy = py - preferences.centerY;
        const auto [i, j] = iso::cell(dx, dy);
        const auto x = i + (world ? view.state.exploration.worldX : battleCamera.x);
        const auto y = j + (world ? view.state.exploration.worldY : battleCamera.y);
        const auto* alternate = draw.sprite->hd ? draw.sprite->hd->fighter(options.fighter) : nullptr;
        if (alternate) draw.hd = gui->hd.sample(*alternate);
        if (!draw.hd.image)
        {
            alternate = nullptr;
            draw.hd = gui->hd.sample(*draw.sprite, x, y, world || &pictures == &gui->wSprites);
        }
        if (world && gui->environment.collectingWorld()) gui->environment.place(draw);
        if (&pictures == &gui->sSprites && draw.blocks && gui->environment.active()) gui->environment.player(draw);
        if (draw.blocks && draw.hd.image && draw.sprite->hd)
        {
            const auto& art = alternate ? *alternate : *draw.sprite->hd;
            if (preferences.environment.battles() && art.feet)
            {
                if (depth.blocks)
                    gui->map.addBattleFighter(draw, *art.feet);
                else
                    gui->environment.fighter(draw, *art.feet);
            }
            if (&pictures == &gui->eSprites && art.accent)
            {
                if (preferences.combat.extras != CombatArtwork::VfxExtras::Disabled) draw.accent = &*art.accent;
                if (preferences.environment.battles())
                {
                    if (depth.blocks)
                        gui->map.addBattleEffect(draw.x, draw.y, *art.accent);
                    else
                        gui->environment.battleEffect(draw.x, draw.y, *art.accent);
                }
            }
        }
    }
    if (!draw.hd.image)
    {
        const auto* base = draw.sprite->surface.get();
        if (!base || (base->format == SDL_PIXELFORMAT_INDEX8 && base->w <= 1 && base->h <= 1)) return std::nullopt;
        std::memcpy(draw.palette.data(), gui->aCol, draw.palette.size());
    }
    const int height = draw.hd.image ? draw.hd.y : 0;
    gui->presenter.sprite(std::move(draw), target, viewport);
    return height;
}

TPosition GuiRenderer::getPositionOnScreen(int x, int y, int centerX, int centerY)
{
    auto& gui = *this->gui;
    TPosition p;
    p.x = iso::x(x - centerX, y - centerY) + preferences.centerX;
    p.y = iso::y(x - centerX, y - centerY) + preferences.centerY;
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
            gui->fullChineseFont
                = TTF_OpenFont(checkFileName(view, "resource/chinese-full.ttf").c_str(), preferences.chineseFontSize);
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

void GuiRenderer::list(
    const ui::List& layout, std::span<const std::string> options, int active, int size, std::span<const Uint32> colors)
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
{ textCells(word, xPos, yPos, color, 0); }

void GuiRenderer::textCells(const std::string& word, int xPos, int yPos, Uint32 color, int size)
{
    SDL_Surface* sur = gui->surfaces().screen;
    if (!sur || word.empty()) { return; }
    initialFonts();
    if (!gui->chineseFont) { return; }
    std::string text = word;
    if (preferences.simple == 1) { text = conversion.toSimplified(view, text); }

    uint8_t r, g, b;
    SDL_GetRGB(color, SDL_GetPixelFormatDetails(sur->format), SDL_GetSurfacePalette(sur), &r, &g, &b);

    int cells = 0;
    for (size_t i = 0; i < text.size();)
    {
        const uint8_t c = text[i];
        const size_t count = c < 128 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
        if (i + count > text.size()) { break; }
        if (c > 32)
        {
            uint32_t codepoint = c & (count == 1 ? 127 : count == 2 ? 31 : count == 3 ? 15 : 7);
            for (size_t j = 1; j < count; ++j) { codepoint = (codepoint << 6) | (text[i + j] & scene::last); }
            const auto glyph = text.substr(i, count);
            // The brush font's figures fit half a cell but M and W span a
            // full one. Keep Latin words and keypad labels monospaced.
            const bool letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
            const bool latin = c < 128 && (!size || letter || !TTF_FontHasGlyph(gui->chineseFont, codepoint));
            auto* font = latin ? gui->englishFont.get() : chineseGlyphFont(codepoint);
            const int x = xPos + cells * (size ? size : 20) / 2;
            if (font)
                gui->presenter.glyph(font, glyph.c_str(), x, yPos + (latin ? 2 : 0), { r, g, b, 255 }, float(size));
        }
        cells += count >= 3 ? 2 : 1;
        i += count;
    }
}

void GuiRenderer::drawEngText(const std::string& word, int xPos, int yPos, uint32_t color)
{ drawText(word, xPos, yPos + 2, color); }

void GuiRenderer::drawShadowText(const std::string& word, int xPos, int yPos, uint32_t color1, uint32_t color2)
{
    drawText(word, xPos + 1, yPos, color2);
    drawText(word, xPos, yPos, color1);
}

void GuiRenderer::caption(const std::string& text, int x, int y, int width)
{
    panel({ x, y, width, 28 }, ui::Panel::Caption);
    label(text, { x + 5, y, width - 10, 28 }, ui::ivory, 18, ui::Align::Center);
}

static SpriteGroup loadSprites(const std::string& index, const std::string& group, SDL_Palette* palette, HdPack& hd,
    const std::string& bank, int firstStance = -1, int stanceEnd = -1)
{
    std::vector<int> offsets;
    std::vector<uint8_t> bytes;
    loadIdxGrp(index, group, offsets, bytes);
    auto sprites = decodeSprites(offsets, bytes, palette, loadSurfaceFromMem);
    if (bank == "battle" || bank.starts_with("fight/"))
        mods::alignDragonFighters(bank, offsets, bytes, sprites, firstStance, stanceEnd);
    hd.bind(bank, offsets, bytes, sprites);
    return sprites;
}

void GuiRenderer::readTiles()
{
    gui->palette = SDL_CreatePalette(256);
    SDL_Color colors[256];
    for (int i = 0; i < 256; ++i)
    {
        colors[i] = { uint8_t(gui->aCol[i * 3] * 4), uint8_t(gui->aCol[i * 3 + 1] * 4),
            uint8_t(gui->aCol[i * 3 + 2] * 4), 255 };
    }
    SDL_SetPaletteColors(gui->palette, colors, 0, 256);
}

void GuiRenderer::ensureMapTiles(MapKind tiles)
{
    const auto path = view.content.appPath;
    switch (tiles)
    {
    case MapKind::World:
        if (gui->mSprites.empty())
        {
            gui->mSprites
                = loadSprites(path + "resource/mmap.idx", path + "resource/mmap.grp", gui->palette, gui->hd, "world");
        }
        break;
    case MapKind::Scene:
        if (gui->sSprites.empty())
        {
            gui->sSprites = loadSprites(path + "resource/sdx", path + "resource/smp", gui->palette, gui->hd, "scene");
        }
        break;
    case MapKind::Battle:
        if (gui->wSprites.empty())
        {
            gui->wSprites = loadSprites(path + "resource/wdx", path + "resource/wmp", gui->palette, gui->hd, "battle",
                view.content.beginBattleRolePic, view.content.itemBeginPic);
        }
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
    return requestAssetFiles(root + "resource/hdgrp.idx\n" + root + "resource/hdgrp.grp\n" + root + "head/93.png\n"
        + root + "head/111.png\n" + root + "head/140.png");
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
        if (!ends.empty()
            && (ends.front() < 0 || size_t(ends.back()) > bytes.size() || !std::is_sorted(ends.begin(), ends.end())))
            throw std::runtime_error("Invalid portrait group offset");
        gui->hSprites.resize(ends.size());
        gui->hd.bind("head", ends, bytes, gui->hSprites);
        // Only use Dragon's special classic fallbacks for the corresponding
        // original records. Custom portraits in another hdgrp take precedence.
        auto matches = [&](size_t id, uint32_t crc)
        {
            if (id >= ends.size()) return false;
            const int start = id ? ends[id - 1] : 0, end = ends[id];
            return start >= 0 && end > start && size_t(end) <= bytes.size()
                && SDL_crc32(0, bytes.data() + start, end - start) == crc;
        };
        auto looseMatches = [&](int id, uint32_t crc)
        {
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
        gui->eSprites = loadSprites(view.content.appPath + "resource/eft.idx",
            view.content.appPath + "resource/eft.grp", gui->palette, gui->hd, "eft");
    }
}

void GuiRenderer::initialFonts()
{
    if (gui->chineseFont) { return; }
    gui->chineseFont
        = TTF_OpenFont(checkFileName(view, preferences.chineseFontPath).c_str(), preferences.chineseFontSize);
    gui->englishFont
        = TTF_OpenFont(checkFileName(view, preferences.englishFontPath).c_str(), preferences.englishFontSize);
}

void GuiRenderer::changeCol()
{
    uint32_t now = SDL_GetTicks();
    if (preferences.nightEffect == 1)
    {
        preferences.nowTime += 0.3;
        if (preferences.nowTime > 1440) { preferences.nowTime = 0; }
        double p = preferences.nowTime / 1440.0;
        if (p > 0.5) { p = 1.0 - p; }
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
    if (!gui->palette) { return; }
    SDL_Color colors[256];
    for (int i = 0; i < 256; ++i)
    {
        colors[i] = { uint8_t(gui->aCol[i * 3] * 4), uint8_t(gui->aCol[i * 3 + 1] * 4),
            uint8_t(gui->aCol[i * 3 + 2] * 4), 255 };
    }
    if (std::memcmp(colors, gui->palette->colors, sizeof(colors)) == 0) { return; }
    SDL_SetPaletteColors(gui->palette, colors, 0, 256);
    if (!gui->hd.hasBase() || gui->terrain.usesPalette) gui->mapDirty = true;
    gui->environment.paletteChanged();
}

void GuiRenderer::invalidateMap()
{
    gui->environment.invalidate();
    gui->map.reset();
    gui->scrolling = false;
    gui->presenter.clear(gui->surfaces().screen);
    gui->mapDirty = true;
}

void GuiRenderer::resetMapVisit()
{
    invalidateMap();
    gui->environment.leaveScene();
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
        const auto layout = view.content.battleLayout(scene.map);
        if (layout.empty()) return;
        BattleMapImage map;
        std::memcpy(map.tiles, layout.data(), layout.size_bytes());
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

static int standingPoseIndex(const GameContent& content, int head, int face)
{
    if (head < 0 || face < 0 || face >= 4 || content.beginBattleRolePic < 0) return -1;
    const auto id = int64_t(content.beginBattleRolePic) + int64_t(head) * 4 + face;
    return id > 0 && id < content.itemBeginPic ? int(id) : -1;
}

void GuiRenderer::prepareBattleAssets(const BattleSceneImage& scene)
{
    gui->presenter.clear(gui->surfaces().screen);
    if (usesAssetBundles() && canReadAhead())
    {
        ensureMapTiles(MapKind::Battle);
        std::vector<const HdRecord*> poses;
        for (const auto& image : scene.actors)
        {
            const auto variant = mods::dragonFighterVariant(image);
            for (int face = 0; face < 4; ++face)
            {
                const int id = standingPoseIndex(view.content, image.role.HeadNum, face);
                if (size_t(id) >= gui->wSprites.size()) continue;
                if (const auto* pose = gui->wSprites[id].hd)
                {
                    const auto* alternate = pose->fighter(variant);
                    poses.push_back(alternate ? alternate : pose);
                }
            }
        }
        gui->hd.prefetchPoses(poses);
    }
    // Captures prepare successive action and effect snapshots. Keep only
    // banks shared by the current roster instead of decoding them per event.
    std::array<bool, std::extent_v<decltype(gui->fSprites)>> used{ };
    gui->progressHeads.clear();
    if (scene.progress) gui->progressHeads.reserve(scene.actors.size());
    for (const auto& image : scene.actors)
    {
        const int head = image.role.HeadNum;
        if (scene.progress)
            gui->progressHeads.emplace_back(head, view.content.portraitVariant(image.actor.rnum, image.role));
        // Only the original HeadNum selects a fight archive.
        if (head < 0 || head >= int(std::size(gui->fSprites))) continue;
        used[head] = true;
        if (gui->fSprites[head].empty())
        {
            const auto path = std::format("{}fight/fight{:03d}", view.content.appPath, head);
            gui->fSprites[head]
                = loadSprites(path + ".idx", path + ".grp", gui->palette, gui->hd, "fight/" + std::to_string(head));
        }
        gui->hd.prefetchGroup(gui->fSprites[head]);
    }
    for (size_t i = 0; i < used.size(); ++i)
        if (!used[i]) gui->fSprites[i].clear();
    ensureEffects();
    gui->hd.prefetchGroup(gui->eSprites);
}

void GuiRenderer::initializeWindow()
{
    if (!gui->initializeVideo()) throw std::runtime_error(SDL_GetError());

    // 初始化视频
    srand((unsigned)time(nullptr));
    const auto screenFlag = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    gui->window
        = SDL_CreateWindow(preferences.title.c_str(), preferences.resolutionX, preferences.resolutionY, screenFlag);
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
    if (preferences.rendererDriverIndex == 1) { rendererName = "opengl"; }
    if (preferences.rendererDriverIndex == 2) { rendererName = "software"; }
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "direct3d11,direct3d12,opengl,software");
#elif defined(__EMSCRIPTEN__)
    rendererName = "opengles2";
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengles2,software");
#else
    rendererName = "opengles2";
    if (preferences.rendererDriverIndex == 1) { rendererName = "opengl"; }
    if (preferences.rendererDriverIndex == 2) { rendererName = "software"; }
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengles2,opengl,software");
#endif
    gui->renderer = SDL_CreateRenderer(gui->window, rendererName);
    if (!gui->renderer) throw std::runtime_error(SDL_GetError());
    if (const char* chosen = SDL_GetRendererName(gui->renderer)) kyslog(std::format("Renderer: {}", chosen).c_str());
    initializeSurfaces();
}

void GuiRenderer::initializeCapture(CaptureRenderer mode)
{
    gui->captureRenderer = mode;
    const bool accelerated = mode != CaptureRenderer::Cpu && initializeCaptureRenderer();
    if (mode == CaptureRenderer::Gpu && !accelerated)
        throw std::runtime_error(std::format("Cannot initialize GPU capture: {}", SDL_GetError()));
    initializeSurfaces();
    initialFonts();
}

bool GuiRenderer::initializeCaptureRenderer()
{
    if (!gui->initializeVideo()) return false;
    const int w = preferences.resolutionX, h = preferences.resolutionY;
    WindowHandle window;
    window = SDL_CreateWindow("KYS capture", w, h, SDL_WINDOW_HIDDEN);
    if (!window) return false;
    RendererHandle renderer;
    renderer = SDL_CreateRenderer(window, nullptr);
    if (!renderer) return false;
    const char* name = SDL_GetRendererName(renderer);
    if (!name || std::string_view(name) == SDL_SOFTWARE_RENDERER)
        return SDL_SetError("No accelerated SDL renderer available");
    int width, height;
    if (!SDL_GetRenderOutputSize(renderer, &width, &height)) return false;
    if (width != w || height != h) return SDL_SetError("Capture output is %dx%d, expected %dx%d", width, height, w, h);
    gui->window = std::move(window);
    gui->renderer = std::move(renderer);
    return true;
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
    gui->presenter.stats.begin(gui->renderer);
    preferences.environment.gpuLayers = renderStats().hardware() && gui->hd.hasBase();
    gui->initializeFonts();
    gui->mutex = SDL_CreateMutex();
    if (!gui->mutex) throw std::runtime_error(SDL_GetError());
    gui->surfaces().screen = SDL_CreateSurface(
        preferences.centerX * 2, preferences.centerY * 2, SDL_GetPixelFormatForMasks(32, rMask, gMask, bMask, aMask));
    if (!gui->surfaces().screen) throw std::runtime_error(SDL_GetError());
    applyRenderScale();
    gui->imageWidth = (iso::stepX * scene::side + preferences.centerX) * 2;
    gui->imageHeight = (iso::stepY * scene::side + preferences.centerY) * 2;
    ensureTerrainResolution();
}

void GuiRenderer::ensureTerrainResolution()
{
    if (gui->hd.enabled())
    {
        int outputWidth = preferences.resolutionX, outputHeight = preferences.resolutionY;
        if (gui->renderer) SDL_GetRenderOutputSize(gui->renderer, &outputWidth, &outputHeight);
        outputWidth = std::max(outputWidth, outputHeight * screenWidth() / screenHeight());
        int next = std::clamp((outputWidth + screenWidth() - 1) / screenWidth(), 2, 4);
        if (gui->renderer && gui->hd.hasBase())
        {
            const int limit = gui->presenter.maxTextureSide(gui->renderer);
            next = std::min(next, std::max(2, (limit - 2) / std::max(screenWidth(), screenHeight())));
        }
        gui->hd.setDensity(next);
        // A standalone combat pack still filters its sprites for the display.
        // Keep the classic map dimensions and 1:1 depth coordinates in that case.
        if (gui->hd.hasBase())
        {
            if (gui->terrain.ground() && next == gui->terrain.density) return;
            invalidateMap();
            gui->terrain.configure(screenWidth(), screenHeight(), next);
            return;
        }
    }
    if (!gui->terrain.ground()) gui->terrain.configure(gui->imageWidth, gui->imageHeight, 1);
}

void GuiRenderer::setCaptureTime(uint64_t timeMs)
{
    // MapScroll can relight a fixed-time page without rebuilding its tiles.
    auto& sky = preferences.environment;
    if (sky.fixedTime == timeMs) return;
    sky.fixedTime = timeMs;
    gui->environment.setOptions(sky);
}

const RenderStats& GuiRenderer::renderStats() const { return gui->presenter.stats; }

std::string_view GuiRenderer::captureFrame(SurfaceHandle& output)
{
    const int w = preferences.resolutionX, h = preferences.resolutionY;
    if (gui->renderer) SDL_PumpEvents();
    repaint();
    std::string_view backend = "cpu";
    if (gui->renderer && gui->presenter.drawAccelerated(gui->renderer, w, h, &output))
        backend = SDL_GetRendererName(gui->renderer);
    else
    {
        if (gui->captureRenderer == CaptureRenderer::Gpu)
            throw std::runtime_error(std::format("GPU capture failed ({})", renderStats().fallback));
        if (!gui->renderer && gui->captureRenderer == CaptureRenderer::Auto)
            gui->presenter.stats.fallback = "no-accelerator";
        if (!output || output->w != w || output->h != h || output->format != SDL_PIXELFORMAT_ARGB8888)
            output = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
        if (!output) throw std::runtime_error(SDL_GetError());
        SDL_FillSurfaceRect(output, nullptr, 0xff000000);
        gui->presenter.execute(output);
    }
    gui->hd.trim();
    return backend;
}

void GuiRenderer::updateEnvironment(std::string notice)
{
    const bool active = gui->environment.active();
    gui->environment.setOptions(preferences.environment);
    gui->map.reset();
    gui->scrolling = false;
    if (active != gui->environment.active()) invalidateMap();
    if (!notice.empty())
    {
        display.environmentNotice = std::move(notice);
        display.environmentNoticeUntil = SDL_GetTicks() + 1600;
    }
    requestFrame();
}

Weather GuiRenderer::currentWeather() const
{ return gui->scrolling && view.state.control.location <= 2 ? gui->map.weather() : gui->environment.weather(); }

void GuiRenderer::loadInterfaceAssets()
{
    gui->looseItems = filefunc::pathExist(view.content.appPath + "item");
    gui->hd.open(view.content.appPath, preferences.artwork, preferences.combat, view.content.beginBattleRolePic,
        view.content.itemBeginPic);
    preferences.environment.discover(view.content.appPath, gui->hd.hasBase());
    // Discover the kit at startup, but keep its images off the web title path.
    environmentPending = true;
    if (!usesAssetBundles()) ensureEnvironment();
    constexpr size_t paletteByteCount = 256 * 3;
    readFileInto(std::as_writable_bytes(std::span{ gui->aCol }.first(paletteByteCount)),
        view.content.appPath + "resource/mmap.col");
    memcpy(gui->aCol1, gui->aCol, 768);
    memcpy(gui->aCol2, gui->aCol, 768);

    readTiles();
}

void GuiRenderer::ensureEnvironment()
{
    if (!environmentPending) return;
#ifdef __EMSCRIPTEN__
    if (!preferences.environment.directory.empty()) EM_ASM({ Module.prepareMap(); });
#endif
    gui->environment.open(preferences.environment);
    environmentPending = false;
}

void GuiRenderer::writePalette(const PaletteWriteEvent& cue)
{
    if (cue.offset >= 0 && cue.offset + 1 < sizeof(gui->aCol))
        for (auto* palette : { gui->aCol, gui->aCol1, gui->aCol2 })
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
            const SDL_Rect src{ 0, i * labels->h / 3, labels->w, labels->h / 3 };
            const SDL_Rect dst{ row.x + (row.w - 100) / 2, row.y + (row.h - 24) / 2, 100, 24 };
            gui->presenter.picture({ labels, { }, src }, dst, i == active ? ui::light : ui::ivory);
        }
    }
    else
    {
        const char* options[]{ "重新開始", "載入進度", "離開遊戲" };
        for (int i = 0; i < 3; ++i)
            label(options[i], layout.row(i), i == active ? ui::light : ui::ivory, 21, ui::Align::Center);
    }
}

void GuiRenderer::drawMPic(int num, int px, int py)
{
    ensureMapTiles(MapKind::World);
    drawSprite(gui->mSprites, num, px, py, { .depth = 4096 });
}

void GuiRenderer::drawSceneActor(int num, int px, int py, int alpha, int depth)
{
    ensureMapTiles(MapKind::Scene);
    if (size_t(num) >= gui->sSprites.size()) { return; }
    if (num == scene::ceilingMarker)
    {
        num = 0;
        py -= scene::ceilingLift;
    }
    drawSprite(gui->sSprites, num, px, py, { .useDepth = true, .depth = depth, .alpha = alpha });
}

void GuiRenderer::addSceneTile(int num, int px, int py, int depth, DrawLayer layer, int shiftedCell)
{
    if (size_t(num) >= gui->sSprites.size()) return;
    if (num == scene::ceilingMarker)
    {
        num = 0;
        py -= scene::ceilingLift;
    }
    TerrainCache::Placement tile{ &gui->sSprites[num], px, py, depth, false, layer != DrawLayer::Ground, layer };
    tile.shiftedCell = shiftedCell;
    gui->terrain.add(tile);
}

// Hold a reference for cachedHdTexture, including loose images without an
// HD pack. Check the file system once, never on every inventory repaint.
static const std::shared_ptr<SDL_Surface>& looseImage(
    std::map<int, std::shared_ptr<SDL_Surface>>& cache, const std::string& path, const char* folder, int num)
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
{ drawHeadPic(role.HeadNum, px, py, view.content.portraitVariant(id, role)); }

void GuiRenderer::drawHeadPic(int num, int px, int py, std::string_view variant)
{ headPicture(num, px, py, variant, nullptr); }

void GuiRenderer::rolePortrait(int id, const TRole& role, SDL_Rect box)
{ portrait(role.HeadNum, box, view.content.portraitVariant(id, role)); }

void GuiRenderer::portrait(int num, SDL_Rect box, std::string_view variant)
{
    if (num < 0) return;
    panel(box, ui::Panel::Portrait);
    const int border = box.w < 60 ? 2 : 5;
    SDL_Rect inner{ box.x + border, box.y + border, box.w - 2 * border, box.h - 2 * border };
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
        fill({ x - 5, y - 1, 10, 2 }, ui::muted);
        return;
    }
    const int radius = std::clamp(std::min(box.w, box.h) / 5, 6, 13);
    const int dot = radius / 4 + 1;
    const int phase = int(SDL_GetTicks() / 70 % 12);
    for (int i = 0; i < 12; ++i)
    {
        const double angle = (phase - i) * std::numbers::pi / 6;
        fill({ x + int(std::lround(radius * std::cos(angle))) - dot / 2,
                 y + int(std::lround(radius * std::sin(angle))) - dot / 2, dot, dot },
            ui::light, 100 - 7 * i);
    }
    // A stationary menu or dialogue otherwise repaints only on input.
    display.frameRequested = true;
}

void GuiRenderer::headPicture(int num, int px, int py, std::string_view variant, const SDL_Rect* box)
{
    SDL_Surface* target = gui->surfaces().screen;
    if (num < 0 || !target) return;
    const SDL_Rect bounds = box ? *box : SDL_Rect{ px, py - 60, 60, 60 };
    if (usesAssetBundles() && !gui->headIndexLoaded)
    {
        const auto status = preparePortraits(num);
        if (status != ArtworkStatus::Ready) return artworkIndicator(bounds, status);
    }
    auto* sprite = num < ensurePortraits() ? &gui->hSprites[num] : nullptr;
    auto packed = [&]
    {
        if (!sprite) return false;
        if (sprite->surface) return true;
        const int first = num ? gui->headEnds[num - 1] : 0;
        const int length = gui->headEnds[num] - first;
        if (!length) return false;
        const auto record = std::span{ gui->headBytes }.subspan(first, length);
        auto decoded = decodeSprites({ &length, 1 }, record, gui->palette, loadSurfaceFromMem);
        decoded.front().hd = sprite->hd;
        *sprite = std::move(decoded.front());
        return bool(sprite->surface);
    };
    auto draw = [&](HdSample hd)
    {
        if (box && hd.image) return gui->presenter.picture(hd, *box);
        SpriteDraw command;
        command.sprite = sprite;
        command.hd = std::move(hd);
        command.x = px;
        command.y = py;
        command.clip = { 0, 0, target->w, target->h };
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
                command.clip = { 0, 0, 60, 60 };
                executeSprite(command, image.get(), 1, 1, true);
            }
            return gui->presenter.picture({ image, { }, { 0, 0, 60, 60 } }, *box);
        }
        gui->presenter.sprite(std::move(command), target);
    };
    auto blitLoose = [&](int id)
    {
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
        const SDL_Rect dest = box ? *box : SDL_Rect{ px, py - 60, image->w, image->h };
        gui->presenter.picture({ image, { }, { 0, 0, image->w, image->h } }, dest);
        return true;
    };

    auto drawHd = [&](std::string_view key)
    {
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
        if (variant == "ninja" && num == 93 && gui->packedNinja && packed()) return draw({ });
        if (variant == "you-ju" && num == 140 && gui->looseYouJu && blitLoose(111)) return;
    }
    // Literal script requests and unmatched roles retain numbered lookup.
    if (drawHd({ })) return;
    // H111 is an innkeeper in hdgrp and in script 1002. The shipped loose
    // file belongs to R111, whose physical fight archive is actually H140.
    if (num == 111 && gui->packedInnkeeper && view.content.dialoguePortraits && packed()) return draw({ });
    if (blitLoose(num)) return;
    if (packed()) return draw({ });
    if (usesAssetBundles() && sprite && sprite->hd) artworkIndicator(bounds, ArtworkStatus::Failed);
}

void GuiRenderer::drawIPic(int num, int px, int py, Uint64* decodeDeadline)
{
    if (num < 0) return;
    const SDL_Rect bounds{ px, py, 40, 40 };
    if (gui->looseItems)
    {
        auto& cache = gui->surfaces().itemSurface;
        const auto status = usesAssetBundles() && !cache.contains(num) ?
            requestAssetFiles(std::format("{}item/{}.png", view.content.appPath, num)) :
            ArtworkStatus::Ready;
        if (status == ArtworkStatus::Loading) return artworkIndicator(bounds, status);
        if (status == ArtworkStatus::Ready)
        {
            const auto& image = looseImage(cache, view.content.appPath, "item", num);
            if (image)
            {
                gui->presenter.picture({ image, { }, { 0, 0, image->w, image->h } }, { px, py, image->w, image->h });
                return;
            }
        }
    }
    const int id = view.content.itemBeginPic + num;
    if (usesAssetBundles() && gui->mSprites.empty())
    {
        // An item reward can arrive indoors before the first world draw.
        const auto& root = view.content.appPath;
        const auto status = requestAssetFiles(root + "resource/mmap.idx\n" + root + "resource/mmap.grp");
        if (status != ArtworkStatus::Ready) return artworkIndicator(bounds, status);
        ensureMapTiles(MapKind::World);
    }
    if (usesAssetBundles() && size_t(id) < gui->mSprites.size())
    {
        const auto& sprite = gui->mSprites[id];
        Uint64 single = 0;
        const auto status = sprite.hd ?
            gui->hd.prepareUiImage(*sprite.hd, { }, decodeDeadline ? decodeDeadline : &single) :
            ArtworkStatus::Ready;
        if (status == ArtworkStatus::Loading) return artworkIndicator(bounds, status);
        if (status == ArtworkStatus::Failed)
        {
            if (!sprite.surface) return artworkIndicator(bounds, status);
            SpriteDraw draw;
            draw.sprite = &sprite;
            draw.x = px;
            draw.y = py;
            draw.clip = { 0, 0, screenWidth(), screenHeight() };
            std::memcpy(draw.palette.data(), gui->aCol, draw.palette.size());
            gui->presenter.sprite(std::move(draw), gui->surfaces().screen);
            return;
        }
    }
    drawMPic(id, px, py);
}

void GuiRenderer::drawEPic(int num, int px, int py, int depth)
{
    ensureEffects();
    drawSprite(gui->eSprites, num, px, py, { .useDepth = true, .depth = depth, .alpha = 25 });
}

int GuiRenderer::drawFighter(
    const BattleActorImage& image, int num, TPosition pos, int alpha, int depth, uint32_t mixColor, int mixAlpha)
{
    const int head = image.role.HeadNum;
    if (size_t(head) >= std::size(gui->fSprites)) return 0;
    return drawSprite(gui->fSprites[head], num, pos.x, pos.y,
        { .useDepth = true,
            .depth = depth,
            .alpha = alpha,
            .mixColor = mixColor,
            .mixAlpha = mixAlpha,
            .fighter = mods::dragonFighterVariant(image) })
        .value_or(0);
}

// ---- 主绘制调度 ----

void GuiRenderer::redraw()
{
    gui->presenter.clear(gui->surfaces().screen);

    switch (view.state.control.location)
    {
    case 0: drawMMap(); break;
    case 1: drawScene(); break;
    case 2:
        if (gui->activeScene >= 0 || gui->mapDirty) initialBFieldImage();
        if (!gui->terrain.ground()) break;
        loadBfieldPart(view.state.battle.battleCursorX, view.state.battle.battleCursorY);
        drawBattleActors();
        break;
    case 3:
    {
        // Keep the HD cover at source resolution until the final screen blit.
        auto& cover = gui->surfaces().titleCover;
        auto& title = gui->surfaces().titleBackdrop;
        if (!cover && !title)
            cover.reset(loadSurfaceFromFile(checkFileName(view, "resource/open.webp")), SDL_DestroySurface);
        if (cover)
        {
            const SDL_Rect dst{ (screenWidth() - 640) / 2, (screenHeight() - 400) / 2, 640, 400 };
            const auto now = SDL_GetTicks();
            const int step = std::max(4, 1000 / displayRefreshRate());
            gui->nextTitleFrame = now + uint64_t(step);
            gui->presenter.titleCover(cover, dst, preferences.environment.fixedTime.value_or(now));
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
                const SDL_Rect dst{ pos.x, pos.y, image->w, image->h };
                SDL_SetSurfaceColorMod(image, 255, 239, 211);
                SDL_BlitSurface(image, nullptr, title, &dst);
            }
            SDL_SetSurfaceBlendMode(title, SDL_BLENDMODE_NONE);
        }
        gui->presenter.blitScaled(title, nullptr, gui->surfaces().screen, nullptr, true, 1);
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
    if (display.painting) { return; }
    display.painting = true;

    struct Reset
    {
        GuiDisplayState& s;

        ~Reset() { s.painting = false; }
    } reset{ display };

    gui->presenter.stats.begin(gui->renderer);
    gui->waitingForWorld = false;
    gui->presenter.clear(gui->surfaces().screen);
    if (display.background) { display.background(); }
    else
    {
        redraw();
        if (gui->waitingForWorld) return;
        // Only keyboard changes set a notice. Keep it behind script text and
        // menus, and out of native captures and scripted background frames.
        const int location = view.state.control.location;
        if ((location == 0 || location == 1 || (location == 2 && preferences.environment.battles()))
            && SDL_GetTicks() < display.environmentNoticeUntil)
        {
            const auto& text = display.environmentNotice;
            const int width = drawLength(text) * 10 + 20;
            const int x = (screenWidth() - width) / 2;
            panel({ x, 12, width, 30 }, ui::Panel::Caption);
            label(text, { x + 8, 12, width - 16, 30 }, ui::ivory, 18, ui::Align::Center);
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
        std::visit(
            [&](const auto& cue)
            {
                using T = std::decay_t<decltype(cue)>;
                if constexpr (std::is_same_v<T, ScriptTextEvent>)
                {
                    drawShadowText(cue.text, cue.x, cue.y, colColor(cue.foreground), colColor(cue.background));
                }
                else if constexpr (std::is_same_v<T, ScriptRectangleEvent>)
                {
                    panel({ cue.x, cue.y, cue.width + 1, cue.height + 1 }, ui::Panel::Caption);
                }
                else
                {
                    if (cue.kind == 0)
                    {
                        if (cue.world) { drawMPic(cue.picture / 2, cue.x, cue.y); }
                        else
                        {
                            ensureMapTiles(MapKind::Scene);
                            drawSprite(gui->sSprites, cue.picture / 2, cue.x, cue.y, { });
                        }
                    }
                    else if (cue.kind == 1) { drawHeadPic(cue.picture, cue.x, cue.y); }
                    else if (cue.kind == 2)
                    {
                        displayImage(
                            std::format("{}pic/{}.png", view.content.appPath, cue.picture).c_str(), cue.x, cue.y);
                    }
                }
            },
            overlay);
    }
}

int GuiRenderer::worldActorPicture() const
{
    const auto& travel = view.state.exploration;
    if (travel.inShip != 0) return 3715 + travel.worldFacing * 4 + (animation.mainMapStep + 1) / 2;
    if (animation.mainMapStill != 0) return 2528 + travel.worldFacing * 6 + animation.mainMapStep;
    return 2501 + travel.worldFacing * 7 + animation.mainMapStep;
}

WorldView GuiRenderer::worldView() const
{
    const auto zoom = preferences.worldZoom.value_or(defaultWorldZoom(gui->hd.hasBase()));
    return { zoom, preferences.centerX, preferences.centerY };
}

void GuiRenderer::zoomWorld(int direction)
{
    if (view.state.control.location != 0 || mapTransitionActive()) return;
    const auto initial = defaultWorldZoom(gui->hd.hasBase());
    const auto current = preferences.worldZoom.value_or(initial);
    const auto next = adjustWorldZoom(current, direction, initial);
    if (next == current) return;
    preferences.worldZoom = next;
    requestFrame();
}

TPosition GuiRenderer::mapTileAt(float px, float py) const
{
    const auto& pos = view.state.exploration;
    if (onWorldMap()) return worldView().tileAt(px, py, cameraShift(), pos.worldX, pos.worldY);
    return sceneTileAt(px, py, { preferences.centerX, preferences.centerY }, cameraShift(), pos.sceneX, pos.sceneY,
        view.state.campaign.sceneTiles[pos.currentScene][scene::Elevation]);
}

void GuiRenderer::drawMapCursor(TPosition tile)
{
    const auto& pos = view.state.exploration;
    const bool world = onWorldMap();
    if (!world && !scene::valid(tile.x, tile.y)) return;
    auto position
        = getPositionOnScreen(tile.x, tile.y, world ? pos.worldX : pos.sceneX, world ? pos.worldY : pos.sceneY);
    const int rise = world ? 0 : view.state.campaign.sceneTiles[pos.currentScene][scene::Elevation][tile.x][tile.y];
    position.y -= rise;
    const auto pan = cameraShift();
    SDL_Point center{ position.x + pan.x + groundCenter.x, position.y + pan.y + groundCenter.y }, viewport{ };
    if (world)
    {
        const auto extent = worldView();
        center.x += extent.width / 2 - extent.center.x;
        center.y += extent.height / 2 - extent.center.y;
        viewport = { extent.width, extent.height };
    }
    gui->presenter.mapCursor(center, viewport);
}

// Match the 2x material grid to a whole number of art pixels on both
// maps. SDL scales the composited crop just once at the display boundary.
// On low-core, single-threaded, or WebGL hosts avoid the 4x supersampling
// cliff at 1080p where 4x software rasterization quadruples CPU and upload cost.
int GuiRenderer::mapScale(int width, int height, int w, int h)
{
    if (width <= 2 * w && height <= 2 * h) return 2;
    // The streamed crop needs a texel on each side for linear filtering.
    if (gui->renderer && 4 * std::max(w, h) + 2 > gui->presenter.maxTextureSide(gui->renderer)) return 2;
    if (!preferences.environment.fixedTime && gui->environment.active() && gui->map.reduceTerrainDensity()) return 2;
#if defined(KYS_SINGLE_THREADED) || defined(__EMSCRIPTEN__)
    if (width <= 1920 && height <= 1080) return 2;
#else
    if (width <= 1920 && height <= 1080 && availableHardwareCores() <= 2) return 2;
#endif
    return 4;
}

void GuiRenderer::drawMMap()
{
    ensureEnvironment();
    ensureMapTiles(MapKind::World);
    if (!gui->surfaces().screen) return;
    const auto& pos = view.state.exploration;
    const auto pan = cameraShift();
    const auto extent = worldView();
    const int w = extent.width, h = extent.height;
    int width = preferences.resolutionX, height = preferences.resolutionY;
    if (gui->renderer) SDL_GetRenderOutputSize(gui->renderer, &width, &height);
    // The zoomed map may need a sharper mip than menus or scene terrain.
    const int density = mapScale(width, height, w, h);
    if (gui->hd.hasBase()) gui->hd.setDensity(density);
    gui->map.setOverlayOpen(display.hasOverlay());
    auto result = MapScroll::WorldDraw::Fallback;
    if (gui->renderer && gui->environment.active())
        result = gui->map.drawWorld(view.content, gui->mSprites, gui->hd, gui->environment, preferences.environment,
            gui->presenter, pos.worldX, pos.worldY, worldActorPicture(), pan, w, h, density,
            mapTransitionActive() && !gui->travelStart);
    gui->scrolling = result == MapScroll::WorldDraw::Ready;
    if (result == MapScroll::WorldDraw::Pending)
    {
        if (gui->hd.hasBase()) gui->hd.setDensity(gui->terrain.density);
        gui->waitingForWorld = true;
        return;
    }
    // Returning through the same door is a new visit even if the terrain
    // is still cached. Direct rendering records its sky during paint().
    gui->activeScene = -1;
    if (gui->scrolling && preferences.environment.weather == Weather::Auto && !preferences.environment.fixedTime)
        gui->environment.leaveScene(gui->map.forecast());
    else
        gui->environment.leaveScene();
    if (!gui->scrolling)
    {
        gui->environment.beginWorld(w, h, pos.worldX, pos.worldY, worldActorPicture(), pan.x, pan.y);
        if (auto* cached = gui->environment.worldBackdrop(width, height))
        {
            const SDL_Rect viewport{ 0, 0, screenWidth(), screenHeight() };
            gui->presenter.blitScaled(cached, nullptr, gui->surfaces().screen, &viewport);
        }
        else
            drawWorldTiles();
        gui->environment.finishMap();
        gui->presenter.environment(gui->environment, { w, h });
    }
    paintFloor();
    if (gui->hd.hasBase()) gui->hd.setDensity(gui->terrain.density);
    drawWorldLabels();
}

void GuiRenderer::drawWorldTiles()
{
    gui->presenter.fill(gui->surfaces().screen, nullptr, 0);
    const auto& pos = view.state.exploration;
    const int cx = pos.worldX, cy = pos.worldY;
    const auto extent = worldView();
    const auto tiles = worldPlacements(view.content, gui->mSprites, cx, cy, extent.width, extent.height,
        worldActorPicture(), true, 0, 0, gui->environment.active() ? &gui->environment : nullptr);
    gui->hd.prefetchWorld(gui->mSprites, tiles);
    for (const auto& tile : tiles)
    {
        const auto p = getPositionOnScreen(tile.x, tile.y, cx, cy);
        drawSprite(gui->mSprites, tile.b, p.x, p.y, { .depth = tile.c, .viewport = { extent.width, extent.height } });
    }
    if (gui->renderer && !gui->environment.active())
    {
        const bool hd = gui->hd.hasBase();
        const int density = hd ? gui->hd.density() : 1;
        gui->presenter.finishWorldTiles(
            { extent.width * density, extent.height * density }, hd ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
    }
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
        if (unsigned(sx) >= world::side || unsigned(sy) >= world::side) continue;
        const auto p = getPositionOnScreen(sx, sy, pos.worldX, pos.worldY);
        const auto a = extent.onScreen({ p.x + iso::stepX + pan.x, p.y + pan.y });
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
    p.x = iso::x(x, y) + gui.imageWidth / 2;
    p.y = iso::y(x, y) + iso::stepY + preferences.centerY;
    return p;
}

TPosition GuiRenderer::calLtPosOnImageByCenter(int cx, int cy)
{
    auto& gui = *this->gui;
    TPosition p;
    p.x = iso::x(cx, cy) + gui.imageWidth / 2 - preferences.centerX;
    p.y = iso::y(cx, cy) + iso::stepY;
    return p;
}

void GuiRenderer::drawScene() { drawScene(sceneImage()); }

int GuiRenderer::mapDensity(MapView mode)
{
    // Compare identical depth samples with the unlit preview at any output size.
    if (mode == MapView::Preview) return gui->terrain.density;
    int width = preferences.resolutionX, height = preferences.resolutionY;
    SDL_GetRenderOutputSize(gui->renderer, &width, &height);
    return mapScale(width, height, screenWidth(), screenHeight());
}

uint32_t GuiRenderer::sceneDepthCrc() const
{
    // Captures have always serialized depth by column. Keep that contract
    // while the hot color and depth loops both walk consecutive rows.
    const auto& map = gui->terrain.ground();
    if (!map) return 0;
    const auto [depth, stride] = gui->scrolling ? gui->map.previewDepth(map->w, map->h) :
                                                  std::pair<const int16_t*, int>{ gui->terrain.depth(), map->w };
    if (!depth) return 0;
    std::vector<int16_t> column(map->h);
    uint32_t crc = 0;
    for (int x = 0; x < map->w; ++x)
    {
        for (int y = 0; y < map->h; ++y) column[y] = depth[y * stride + x];
        crc = SDL_crc32(crc, column.data(), column.size() * sizeof(int16_t));
    }
    return crc;
}

void GuiRenderer::drawScene(const SceneImage& image, MapView mode)
{
    const bool preview = mode == MapView::Preview;
    if (preview || gui->activeScene != image.scene || gui->mapDirty || gui->sceneAnimationDirty) initialScene(image);

    gui->scrolling = false;
    // Dialogue and scripted cameras use the same resident page as walking.
    // An event at the player's tile may already supply the character art.
    const bool scripted = preview || image.event >= 0;
    const bool hidePlayer = preview
        || (size_t(image.event) < std::size(image.objects) && image.objects[image.event][scene::EventX] == image.x
            && image.objects[image.event][scene::EventY] == image.y
            && image.objects[image.event][scene::EventPicture] > 0);
    const int cx = scripted ? image.cameraX : image.x, cy = scripted ? image.cameraY : image.y;
    const auto pan = scripted ? TPosition{ } : cameraShift();
    if (gui->renderer && gui->hd.hasBase() && gui->environment.active())
    {
        const int w = screenWidth(), h = screenHeight();
        const int density = mapDensity(mode);
        const int pic
            = scripted && image.picture > 0 ? image.picture : view.content.beginWalkPic + image.face * 7 + image.step;
        const int rise
            = image.tiles[scene::Elevation][image.x][image.y] - (scripted ? 0 : animation.camera.heightOffset());
        std::optional<TPosition> actor;
        if (scripted) actor = TPosition{ image.x, image.y };
        gui->presenter.clear(gui->surfaces().screen);
        gui->hd.setDensity(density);
        gui->map.setOverlayOpen(display.hasOverlay());
        gui->scrolling = gui->map.drawScene(gui->terrain, gui->sSprites, gui->hd, gui->environment,
            preferences.environment, gui->presenter, { gui->imageWidth / 2, preferences.centerY + iso::stepY },
            gui->aCol, cx, cy, hidePlayer ? -1 : pic, calBlock(image.x, image.y), rise, pan, w, h, density, actor);
        gui->hd.setDensity(gui->terrain.density);
        if (gui->scrolling)
        {
            paintFloor();
            return;
        }
    }
    const auto lt = calLtPosOnImageByCenter(cx, cy);
    blitTerrain(lt.x - pan.x, lt.y - pan.y, false);
    if (!hidePlayer) drawRoleOnScene(image, cx, cy);
    gui->presenter.environment(gui->environment);
    paintFloor();
}

void GuiRenderer::drawRoleOnScene(const SceneImage& image, int cx, int cy)
{
    TPosition pos = getPositionOnScreen(image.x, image.y, cx, cy);
    int pic = image.event < 0 ? view.content.beginWalkPic + image.face * 7 + image.step : image.picture;
    if (pic <= 0) { pic = view.content.beginWalkPic + image.face * 7 + image.step; }
    const int foot = pos.y - image.tiles[scene::Elevation][image.x][image.y]
        + (image.event < 0 ? animation.camera.heightOffset() : 0);
    const int depth = calBlock(image.x, image.y);
    int alpha = 100;
    if (gui->hd.hasBase() && image.event < 0 && size_t(pic) < gui->sSprites.size() && gui->sSprites[pic].hd)
    {
        const auto& map = gui->terrain.ground();
        alpha = sceneActorAlpha(pos.x + gui->blockScreen.x, foot + gui->blockScreen.y, depth, gui->terrain.depth(),
            map->w, map->h, gui->terrain.density);
    }
    drawSceneActor(pic, pos.x, foot, alpha, depth);
}

void GuiRenderer::initialScene() { initialScene(sceneImage()); }

void GuiRenderer::initialScene(const SceneImage& image)
{
    if (!gui->terrain.ground()) { return; }

    ensureEnvironment();
    ensureMapTiles(MapKind::Scene);
    SDL_LockMutex(gui->mutex);
    preferences.loadingScene = true;

    // The travel fade, entry caption and walk loop can all request the
    // same scene. Compare the actual tiles, including heights and event
    // locations, before reusing the connected layout across those requests.
    const bool valid = image.scene >= 0 && !gui->mapDirty && gui->activeScene == image.scene;
    const bool reuse = valid && gui->sceneExpansion == preferences.expandGround
        && gui->sceneAnimationMode == preferences.sceneAnimationMode
        && std::memcmp(gui->sceneTiles, image.tiles, sizeof(image.tiles)) == 0;
    gui->activeScene = image.scene;
    gui->displayedBattleMap = -1;
    gui->mapDirty = false;
    gui->sceneAnimationDirty = false;
    gui->battleSnapshotPrepared = false;
    if (reuse)
    {
        // Ambient animation and scripted picture sequences change event
        // frames only. The connected terrain and its elevations are intact.
        gui->terrain.updateEvents(gui->sSprites, image.objects);
        preferences.loadingScene = false;
        SDL_UnlockMutex(gui->mutex);
        return;
    }
    gui->terrain.begin(false);
    const auto groundMode = addGround(image.tiles, MapKind::Scene);

    // HD expansion already collected the non-raised ground once. Keep the
    // original second pass in classic mode. Level ground starts at depth 0.
    const bool needGround = !gui->hd.hasBase() || preferences.expandGround == 0;
    for (int i1 = 0; needGround && i1 < scene::side; i1++)
    {
        for (int i2 = 0; i2 < scene::side; i2++)
        {
            if (image.scene >= 0 && image.tiles[scene::Elevation][i1][i2] <= 0)
            {
                int num = image.tiles[scene::Ground][i1][i2] / 2;
                if (num > 0)
                {
                    TPosition pos = calPosOnImage(i1, i2);
                    addSceneTile(num, pos.x, pos.y, 0);
                }
            }
        }
    }

    // 按对角线顺序绘制建筑层（保证正确遮挡）
    for (int mini = 0; mini < scene::side; mini++)
    {
        addSceneCell(image, mini, mini);
        for (int maxi = mini + 1; maxi < scene::side; maxi++)
        {
            addSceneCell(image, maxi, mini);
            addSceneCell(image, mini, maxi);
        }
    }

    std::memcpy(gui->sceneTiles, image.tiles, sizeof(image.tiles));
    gui->sceneExpansion = preferences.expandGround;
    gui->sceneAnimationMode = preferences.sceneAnimationMode;
    if (gui->hd.hasBase())
        gui->terrain.selectTiles(gui->hd.tilesets("scene"), gui->sSprites, image.tiles, gui->imageWidth / 2,
            preferences.centerY + iso::stepY, MapKind::Scene);
    if (gui->environment.active())
        gui->environment.layout(image.tiles, gui->sSprites, MapKind::Scene, groundMode, image.scene);
    gui->terrain.finish();
    gui->terrain.updateEvents(gui->sSprites, image.objects);
    preferences.loadingScene = false;
    SDL_UnlockMutex(gui->mutex);
}

// 匹配Pascal版: InitialSceneOnePosition(i1, i2, depth, temp)
void GuiRenderer::addSceneCell(const SceneImage& image, int x, int y)
{
    if (image.scene < 0) { return; }
    const int depth = calBlock(x, y);
    TPosition pos = calPosOnImage(x, y);

    // 抬高的地面随建筑层绘制。
    if (image.tiles[scene::Elevation][x][y] > 0)
    {
        int num = image.tiles[scene::Ground][x][y] / 2;
        addSceneTile(num, pos.x, pos.y, depth, DrawLayer::RaisedGround);
    }

    // 建筑层1
    if (image.tiles[scene::Building][x][y] > 0)
    {
        int num = image.tiles[scene::Building][x][y] / 2;
        const int elevation = image.tiles[scene::Elevation][x][y];
        addSceneTile(num, pos.x, pos.y - elevation, depth, DrawLayer::Building, elevation ? scene::index(x, y) : -1);
    }

    // 建筑层2
    if (image.tiles[scene::Upper][x][y] > 0)
    {
        const int num = image.tiles[scene::Upper][x][y] / 2;
        const int elevation = image.tiles[scene::UpperElevation][x][y];
        const int support = image.tiles[scene::Building][x][y] / 2;
        const bool mounted = support > 0 && size_t(support) < gui->sSprites.size() && size_t(num) < gui->sSprites.size()
            && gui->environment.wallHanging(gui->sSprites[support].hd, gui->sSprites[num].hd);
        addSceneTile(
            num, pos.x, pos.y - elevation, depth, mounted ? DrawLayer::Mounted : DrawLayer::Upper, scene::index(x, y));
    }

    // 事件图沿用第一层建筑的高度。
    const int event = image.tiles[scene::Event][x][y];
    if (preferences.sceneAnimationMode == 2 && size_t(event) < std::size(image.objects))
        gui->terrain.addEvent(event, pos.x, pos.y - image.tiles[scene::Elevation][x][y], depth);
}

GroundMode GuiRenderer::addGround(const scene::Grid* tiles, MapKind kind)
{
    if (preferences.expandGround == 0) { return GroundMode::Disabled; }

    const auto& ground = tiles[scene::Ground];
    ensureMapTiles(kind);
    const bool sceneMode = kind == MapKind::Scene;
    const auto& group = sceneMode ? gui->sSprites : gui->wSprites;
    const bool blackBase = gui->hd.hasBase() && !group.empty() && group[0].hd && group[0].hd->source == 752343475u;
    const auto mode = expandGroundTiles(tiles, gui->extendedGround, blackBase);
    const bool cutaway = mode != GroundMode::Open;

    // Clamp only the material lookup. The visual apron has no actors, events,
    // collision cells or depth writes outside the original 64x64 map.
    const int pad = gui->hd.hasBase() && !cutaway ?
        gui->terrain.width / (2 * iso::tileWidth) + gui->terrain.height / (2 * iso::tileHeight) + 2 :
        0;
    for (int x = -pad; x <= scene::last + pad; x++)
    {
        for (int y = -pad; y <= scene::last + pad; y++)
        {
            TPosition pos = calPosOnImage(x, y);
            int num = gui->extendedGround[std::clamp(x, 0, scene::last)][std::clamp(y, 0, scene::last)] / 2;
            if (cutaway && num <= 0)
            {
                if (mode != GroundMode::Ceiling) continue;
                // The ceiling is drawn 50 logical pixels above its foot.
                // Preserve the short floor return underneath an overhang
                // (three diagonal steps = 54 pixels), never a repeated
                // carpet or a ray of copies to the edge of the map.
                for (int i = x; !num && i <= std::min(x + 3, scene::last); ++i)
                    for (int j = y; !num && j <= std::min(y + 3, scene::last); ++j)
                        if (ground[i][j] > 1) num = ground[i][j] / 2;
                if (num <= 0) continue;
            }
            if ((sceneMode || num > 0) && size_t(num) < group.size())
                gui->terrain.add({ &group[num], pos.x, pos.y, 0, false, false });
        }
    }
    return mode;
}

void GuiRenderer::blitTerrain(int x, int y, bool battle)
{
    gui->presenter.clear(gui->surfaces().screen);
    const SDL_Rect view{ x, y, screenWidth(), screenHeight() };
    const SDL_Point origin{ gui->imageWidth / 2, preferences.centerY + iso::stepY };
    const bool lit = gui->environment.active() && (!battle || preferences.environment.battles());
    RasterTimer timer{ gui->presenter.stats.rasterNs };
    const auto src = gui->terrain.render(gui->hd, battle ? MapKind::Battle : MapKind::Scene, gui->aCol, view, origin,
        lit ? &gui->environment : nullptr, renderStats().hardware());
    gui->blockScreen = { src.x / gui->terrain.density, src.y / gui->terrain.density };
    gui->presenter.terrain(gui->terrain, src);
}

// ---- 战场绘制 ----

// Keep the original map traversal order for both ordinary turns and aiming.
int GuiRenderer::drawBattleActors(const BattleEffectMask* hitArea, int ownTeam)
{
    const auto& battle = view.state.battle;
    int targets = 0;
    for (int x = 0; x < scene::side; ++x)
        for (int y = 0; y < scene::side; ++y)
        {
            const int id = battle.actorAt(x, y);
            if (id < 0 || battle.battleRoles[id].Dead) continue;
            const auto& actor = battle.battleRoles[id];
            const bool marked = hitArea && actor.Team != ownTeam && hitArea->cells[x][y] > 0;
            if (marked) ++targets;
            drawBattleActorImage({ actor, view.state.campaign.roles[actor.rnum] }, x, y, battleCamera.x, battleCamera.y,
                actor.Face, 0, 0, 75, marked);
        }
    drawProgress();
    return targets;
}

void GuiRenderer::drawBattleSnapshot(const BattleSceneImage& scene, const BattleFrame& frame)
{
    const int moving = frame.movement ? frame.movement->actor : -1;
    const TPosition camera
        = frame.movement ? frame.movement->path[frame.step] : TPosition{ scene.cameraX, scene.cameraY };
    prepareBattleMap(scene);
    loadBfieldPart(camera.x, camera.y);

    // Merge two ordered lists. At a shared tile the actor precedes its effect.
    // Movement changes one actor's sort key without changing the saved scene.
    struct Placement
    {
        int x, y, actor;
    };

    std::vector<Placement> order;
    order.reserve(scene.actors.size());
    for (int id = 0; id < int(scene.actors.size()); ++id)
    {
        const auto& actor = scene.actors[id].actor;
        if (actor.Dead) continue;
        order.push_back({ id == moving ? camera.x : actor.X, id == moving ? camera.y : actor.Y, id });
    }
    std::ranges::sort(order, { },
        [](const Placement& p)
        {
            return scene::index(p.x, p.y);
        });

    const auto* effect = frame.effect;
    std::span<const BattleEffectCell> cells;
    if (effect) cells = effect->cells;
    auto effectsBefore = [&](int next)
    {
        while (!cells.empty() && scene::index(cells.front().x, cells.front().y) < next)
        {
            const auto [x, y, delay] = cells.front();
            cells = cells.subspan(1);
            const int tick = frame.effectTick + frame.timeline.minimumDelay - delay;
            if (tick < 0 || tick >= view.content.effectList[effect->effect]) continue;
            const auto pos = getPositionOnScreen(x, y, camera.x, camera.y);
            drawEPic(frame.timeline.first + tick, pos.x, pos.y, calBlock(x, y));
        }
    };
    for (const auto [x, y, id] : order)
    {
        effectsBefore(scene::index(x, y));
        const auto& image = scene.actors[id];
        const auto& actor = image.actor;
        int mix = 0;
        if (!cells.empty() && cells.front().x == x && cells.front().y == y)
        {
            const bool ally = actor.Team == scene.actors[effect->actor].actor.Team;
            if (effect->forTeam ? ally : !ally) mix = 10 + visualRandom() % 40;
        }
        const bool action = id == frame.actionActor && frame.actionFrame >= 0;
        if (action || (effect && id == effect->actor && actor.Pic > 0))
        {
            const auto pos = getPositionOnScreen(x, y, camera.x, camera.y);
            drawFighter(
                image, action ? frame.actionFrame : actor.Pic, pos, 75, calBlock(x, y), action ? 0 : 0xFFFFFFFF, mix);
        }
        else
        {
            const int face = id == moving ? frame.movement->faceAt(frame.step) : actor.Face;
            const int fade = image.role.CurrentHP <= 0 ? frame.fade : 0;
            drawBattleActorImage(
                image, x, y, camera.x, camera.y, face, fade ? 0 : 0xFFFFFFFF, fade ? fade : mix, fade * 256 + 75);
        }
    }
    effectsBefore(scene::cells);
    drawProgress(&scene);
}

int GuiRenderer::drawStandingFighter(
    const BattleActorImage& image, int face, TPosition pos, int alpha, int depth, uint32_t mixColor, int mixAlpha)
{
    // Some Dragon roles have all four standing poses but no fight archive.
    ensureMapTiles(MapKind::Battle);
    if (face < 0 || face >= 4) return 0;
    const int stance = standingPoseIndex(view.content, image.role.HeadNum, face);
    if (stance >= 0)
    {
        const auto height = drawSprite(gui->wSprites, stance, pos.x, pos.y,
            { .useDepth = true,
                .depth = depth,
                .alpha = alpha,
                .mixColor = mixColor,
                .mixAlpha = mixAlpha,
                .fighter = mods::dragonFighterVariant(image) });
        if (height) return *height;
    }
    int frame = 0;
    for (int count : image.role.AmiFrameNum)
        if (count > 0)
        {
            frame = face * count;
            break;
        }
    return drawFighter(image, frame, pos, alpha, depth, mixColor, mixAlpha);
}

void GuiRenderer::drawBattleActorImage(const BattleActorImage& image, int x, int y, int cameraX, int cameraY, int face,
    uint32_t mixColor, int mixAlpha, int alpha_, bool marked)
{
    TPosition pos = getPositionOnScreen(x, y, cameraX, cameraY);
    const int height = drawStandingFighter(image, face, pos, alpha_, calBlock(x, y), mixColor, mixAlpha);
    const int hpOffset = std::max(52, height + 8);
    if (marked) panel({ pos.x - 5, pos.y - hpOffset - (preferences.showBattleHp ? 13 : 7), 10, 11 }, ui::Panel::Hit);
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
                fill({ bx, by, 26, 5 }, ui::coal, hpAlpha * 9 / 10);
                fill({ bx + 1, by + 1, fw, 3 }, image.actor.Team == 0 ? 0x99c8df : 0xef8469, hpAlpha);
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
    ensureEnvironment();
    if (!gui->terrain.ground()) { return; }
    gui->activeScene = -1;
    gui->mapDirty = false;
    gui->battleSnapshotPrepared = false;
    ensureMapTiles(MapKind::Battle);
    gui->terrain.begin(false);
    const auto groundMode = addGround(map.tiles, MapKind::Battle);

    // Pascal: diagonal order for sumi=0..126, i1=63 downto 0, i2=sumi-i1
    for (int sumi = 0; sumi <= 2 * scene::last; sumi++)
    {
        for (int i1 = scene::last; i1 >= 0; i1--)
        {
            int i2 = sumi - i1;
            if (i2 >= 0 && i2 <= scene::last) { addBattleCell(map, i1, i2); }
        }
    }
    if (gui->hd.hasBase())
        gui->terrain.selectTiles(gui->hd.tilesets("battle"), gui->wSprites, map.tiles, gui->imageWidth / 2,
            preferences.centerY + iso::stepY, MapKind::Battle);
    if (gui->environment.active() && preferences.environment.battles())
        gui->environment.layout(map.tiles, gui->wSprites, MapKind::Battle, groundMode);
    gui->terrain.finish();
}

void GuiRenderer::addBattleCell(const BattleMapImage& map, int x, int y)
{
    const auto pos = calPosOnImage(x, y);
    const int ground = map.tiles[scene::Ground][x][y] / 2;
    if (!preferences.expandGround && ground > 0 && size_t(ground) < gui->wSprites.size())
        gui->terrain.add({ &gui->wSprites[ground], pos.x, pos.y, 0, false, false });

    const int building = map.tiles[scene::Building][x][y] / 2;
    if (building > 0 && size_t(building) < gui->wSprites.size())
        gui->terrain.add({ &gui->wSprites[building], pos.x, pos.y, calBlock(x, y), true, true, DrawLayer::Building });
}

void GuiRenderer::loadBfieldPart(int cx, int cy, MapView mode)
{
    battleCamera.x = cx;
    battleCamera.y = cy;
    gui->scrolling = false;
    if (!gui->terrain.ground() || !gui->surfaces().screen) { return; }
    if (gui->renderer && gui->hd.hasBase() && preferences.environment.battles() && gui->environment.active())
    {
        const int w = screenWidth(), h = screenHeight();
        const int density = mapDensity(mode);
        gui->presenter.clear(gui->surfaces().screen);
        gui->hd.setDensity(density);
        gui->map.setOverlayOpen(display.hasOverlay());
        gui->scrolling = gui->map.drawBattle(gui->terrain, gui->wSprites, gui->hd, gui->environment,
            preferences.environment, gui->presenter, { gui->imageWidth / 2, preferences.centerY + iso::stepY },
            gui->aCol, cx, cy, w, h, density);
        gui->hd.setDensity(gui->terrain.density);
        if (gui->scrolling) return;
    }
    TPosition lt = calLtPosOnImageByCenter(cx, cy);
    blitTerrain(lt.x, lt.y, true);
    if (preferences.environment.battles()) gui->presenter.environment(gui->environment);
}

int GuiRenderer::drawBattleCursor(const GuiBattleAim& request, int aimX, int aimY)
{
    const auto effect = buildBattleEffectMask(
        view.state, request.originX, request.originY, aimX, aimY, request.area, request.range, request.radius);
    // The tile at the caster's feet connects the traces but never gains
    // an arrowhead. All affected actors come from the rule mask below.
    const bool trace = request.area == 1 || request.area == 2;
    const auto origin = [&](int x, int y)
    {
        return x == request.originX && y == request.originY;
    };
    const auto zone = [&](int x, int y) -> std::optional<ui::Panel>
    {
        if (!scene::valid(x, y) || view.state.battle.battleField[scene::Ground][x][y] <= 0) return { };
        if (trace && (origin(x, y) || effect.cells[x][y])) return ui::Panel::Trace;
        if (request.area == 3 && effect.cells[x][y]) return ui::Panel::Effect;
        if (!trace && request.selectable(x, y)) return ui::Panel::Reach;
        return { };
    };
    loadBfieldPart(request.originX, request.originY);
    fill({ 0, 0, screenWidth(), screenHeight() }, ui::coal, 26);
    for (int x = 0; x < scene::side; ++x)
    {
        for (int y = 0; y < scene::side; ++y)
        {
            const auto style = zone(x, y);
            if (!style || (trace && origin(x, y))) continue;
            const auto p = getPositionOnScreen(x, y, request.originX, request.originY);
            if (p.x < -iso::stepX || p.x >= screenWidth() + iso::stepX || p.y < -iso::stepY
                || p.y >= screenHeight() + iso::stepY)
                continue;
            const SDL_Rect tile{ p.x - iso::stepX, p.y - iso::stepY, iso::tileWidth, iso::tileHeight };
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
    panel({ cursor.x - 22, cursor.y - 11, 44, 22 }, ui::Panel::Aim);
    // Keep fighters in their original colours and on the untinted sprite path.
    const bool offensive = request.action == BattleAction::Attack || request.action == BattleAction::Poison
        || request.action == BattleAction::Item;
    return offensive ? drawBattleActors(&effect, view.state.battle.battleRoles[request.actor].Team) :
                       drawBattleActors();
}

// ---- 进度条、虚拟按键 ----

void GuiRenderer::drawProgress(const BattleSceneImage* scene)
{
    if (scene ? !scene->progress : view.state.campaign.semiRealTime != 1) return;
    const size_t count = scene ? scene->actors.size() : view.state.battle.battleRoleCount;
    if (!count || gui->progressHeads.size() != count) return;

    // Keep the turn order and 0..10000 scale visible between the menus.
    // Draw the actor nearest the next turn last if portraits overlap.
    constexpr int left = 139, span = 522, side = 36;
    const int y = screenHeight() - 59;
    panel({ left - 9, y, span + 18, 49 }, ui::Panel::Caption);
    fill({ left + 5, y + 24, span - 10, 1 }, ui::rule, 60);
    for (int i = 1; i < 10; ++i) fill({ left + i * span / 10, y + 22, 1, 5 }, ui::rule, 75);

    std::vector<const TBattleRole*> order;
    order.reserve(count);
    for (size_t i = 0; i < count; ++i)
    {
        const auto& actor = scene ? scene->actors[i].actor : view.state.battle.battleRoles[i];
        if (!actor.Dead && unsigned(actor.BHead) < gui->progressHeads.size()) order.push_back(&actor);
    }
    std::stable_sort(order.begin(), order.end(),
        [](const auto* a, const auto* b)
        {
            return a->RealProgress < b->RealProgress;
        });
    for (const auto* actor : order)
    {
        const int x = left + std::clamp(int(actor->RealProgress), 0, 10000) * (span - side) / 10000;
        const auto& [head, variant] = gui->progressHeads[actor->BHead];
        portrait(head, { x, y + 6, side, side }, variant);
        fill({ x + 4, y + 41, side - 8, 2 }, actor->Team == 0 ? ui::yin : ui::wounded);
    }
}

}    // namespace kysppc

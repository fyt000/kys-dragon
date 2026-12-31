#include "kys_presenter.h"
#include "kys_floor_cursor.h"
#include "kys_acrylic.h"
#include "kys_bands.h"
#include "kys_environment.h"
#include "kys_gui_resources.h"
#include "kys_title_dragon.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <list>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <variant>

namespace kysppc
{
struct Presenter::Impl
{
    const SurfaceHandle* screen = nullptr;
    SDL_ScaleMode scaleMode = SDL_SCALEMODE_NEAREST;

    struct Blit
    {
        SDL_Surface* image;
        SDL_Rect source;
        SDL_BlendMode blend;
        SDL_Color modulation;
        SDL_ScaleMode mode;
        uint64_t cacheKey{ };
        std::shared_ptr<SDL_Surface> art;
        std::optional<uint64_t> titleTime;
    };

    struct Glyph
    {
        TTF_Font* font;
        std::string text;
        SDL_Color color;
        float size{ };
    };

    struct Rectangle
    {
        Uint32 inside, frame;
        int alpha;
        bool framed;
    };

    struct MapPage
    {
        SDL_Surface* page;
        SDL_Rect view;
        SDL_Surface* patch;
        SDL_Rect source, destination;
        uint64_t revision;
        SDL_Color sky;
        uint64_t patchRevision{ };
        RainLayer rain;
        const NightLights* lights{ };
        SDL_Rect lightView{ };
        CaveLayer cave;
    };

    struct Command
    {
        SDL_Rect destination, clip;
        std::variant<Blit, Glyph, Rectangle, ui::PanelDraw, FloorCursor, Uint32, SpriteDraw, Environment*, MapPage>
            operation;
        SDL_Point viewport{ };    // Zoomed map extent. Empty uses the UI dimensions.
    };

    std::vector<Command> commands;
    TextureHandle accentTexture;
    TextureHandle nightTexture;
    std::vector<SDL_Vertex> nightVertices;
    std::vector<int> nightIndices;
    TextureHandle rainTexture;
    std::vector<SDL_Vertex> rainVertices;
    std::vector<int> rainIndices;
    std::vector<SDL_Vertex> caveVertices;
    std::vector<int> caveIndices;
    TileBatch tiles;
    std::unique_ptr<TitleDragon> dragon;

    struct SizedFont
    {
        FontHandle font;
        uint64_t used{ };
    };

    std::map<std::pair<TTF_Font*, int>, SizedFont> fonts;
    uint64_t fontUseTick{ };

    struct GlyphKey
    {
        TTF_Font* font{ };
        int size{ };
        std::string text;
    };

    struct GlyphKeyView
    {
        TTF_Font* font{ };
        int size{ };
        std::string_view text;
    };

    struct GlyphKeyLess
    {
        using is_transparent = void;

        static auto tieKey(const GlyphKey& k)
        { return std::tuple<TTF_Font*, int, std::string_view>(k.font, k.size, k.text); }

        static auto tieKey(const GlyphKeyView& k)
        { return std::tuple<TTF_Font*, int, std::string_view>(k.font, k.size, k.text); }

        template <class A, class B> bool operator()(const A& a, const B& b) const { return tieKey(a) < tieKey(b); }
    };

    std::list<GlyphKey> recentGlyphs;

    struct GlyphImage
    {
        SurfaceHandle image;
        TextureHandle texture;
        std::list<GlyphKey>::iterator recent;

        size_t bytes() const { return image ? size_t(image->pitch) * image->h : 0; }
    };

    std::map<GlyphKey, GlyphImage, GlyphKeyLess> glyphs;
    size_t glyphBytes{ };

    struct FrameKey
    {
        int w{ }, h{ };
        Uint32 inside{ }, frame{ };
        int alpha{ };
        auto operator<=>(const FrameKey&) const = default;
    };

    std::map<FrameKey, TextureHandle> framePanels;
    Acrylic acrylic;

    struct HdTexture
    {
        std::weak_ptr<SDL_Surface> owner;
        TextureHandle texture;
        uint64_t used{ };
        TextureHandle coverage;
        bool coverageTried{ };
    };

    std::unordered_map<SDL_Surface*, HdTexture> hdTextures;
    bool coverageUnsupported{ };
    uint64_t hdUseTick{ };

    struct TintedKey
    {
        SDL_Surface* image{ };
        int x{ }, y{ }, w{ }, h{ };
        uint32_t mixColor{ };
        int mixAlpha{ }, shadow{ };
        bool operator==(const TintedKey&) const = default;
    };

    struct TintedKeyHash
    {
        size_t operator()(const TintedKey& k) const noexcept
        {
            uint64_t h = 14695981039346656037ull;
            auto mix = [&](uint64_t v)
            {
                h ^= v;
                h *= 1099511628211ull;
            };
            mix(reinterpret_cast<uintptr_t>(k.image));
            mix(uint64_t(uint32_t(k.x)) | (uint64_t(uint32_t(k.y)) << 32));
            mix(uint64_t(uint32_t(k.w)) | (uint64_t(uint32_t(k.h)) << 32));
            mix(uint64_t(k.mixColor) | (uint64_t(uint32_t(k.mixAlpha)) << 32));
            mix(uint64_t(uint32_t(k.shadow)));
            return size_t(h);
        }
    };

    std::unordered_map<TintedKey, HdTexture, TintedKeyHash> tintedHdTextures;
    uint64_t tintedUseTick{ };

    struct IndexedKey
    {
        uint64_t spriteId{ };
        uint64_t paletteHash{ };
        uint32_t mixColor{ };
        int mixAlpha{ }, shadow{ };
        bool operator==(const IndexedKey&) const = default;
    };

    struct IndexedKeyHash
    {
        size_t operator()(const IndexedKey& k) const noexcept
        {
            uint64_t h = 14695981039346656037ull;
            auto mix = [&](uint64_t v)
            {
                h ^= v;
                h *= 1099511628211ull;
            };
            mix(k.spriteId);
            mix(k.paletteHash);
            mix(uint64_t(k.mixColor) | (uint64_t(uint32_t(k.mixAlpha)) << 32));
            mix(uint64_t(uint32_t(k.shadow)));
            return size_t(h);
        }
    };

    struct IndexedTexture
    {
        TextureHandle texture;
        uint64_t used{ };
    };

    std::unordered_map<IndexedKey, IndexedTexture, IndexedKeyHash> indexedTextures;
    uint64_t indexedUseTick{ };

    struct GpuContactState
    {
        TextureHandle softRadial;
        TextureHandle target;
        TextureHandle groundMask, sunMask, reflectMask;
        uint64_t terrainId{ };
        int viewX{ }, viewY{ }, w{ }, h{ }, rain{ };
        bool reflections{ }, hasReflective{ }, masksValid{ };
        std::vector<uint32_t> maskBufG, maskBufS, maskBufR;
        std::vector<SDL_Vertex> verts;
        std::vector<int> idx;
    } gpuContacts;

    struct CachedBlit
    {
        SDL_Surface* image{ };
        uint64_t key{ };
        SDL_Rect source{ };
        SDL_ScaleMode mode = SDL_SCALEMODE_LINEAR;
        TextureHandle texture;
    };

    std::array<CachedBlit, 2> cachedBlits;
    SurfaceHandle spriteScratch;
    TextureHandle spriteLinear, spriteNearest;
    TextureHandle composed;
    ResourceHandle<SDL_Surface, SDL_DestroySurface> output;
    TextureHandle texture, pageTexture, stagingTexture;
    TextureHandle held;
    TextureHandle* last = nullptr;
    TextureHandle* heldSlot = nullptr;
    uint64_t uploadedRevision{ }, uploadedPatchRevision{ }, stagingRevision{ }, stagingFailedRevision{ };
    SDL_Rect uploaded{ }, previousActor{ }, stagingUploaded{ }, stagingTarget{ };
    SDL_Point textureOrigin{ }, stagingOrigin{ };
    int textureLimit{ }, stagingRowsDone{ }, stagingSliceRows{ };
    bool stagingReady{ }, gpuActive{ };

    struct StagePage
    {
        SDL_Surface* page{ };
        SDL_Rect view{ };
        uint64_t revision{ };
    } stageRequest{ };

    struct BattleContacts
    {
        Environment* light{ };
        EnvironmentOptions settings{ };
        int scale{ };
    } battleContacts{ };

    SDL_FRect pageView{ }, heldView{ };
    SDL_Color pageSky{ }, heldSky{ };
    std::vector<Uint32> upload;

    // The texture stays in page coordinates. Assemble only the changed
    // rectangle into tightly packed rows (GLES otherwise repacks each
    // pitched update). Restore the old actor from the immutable lit page.
    bool updatePage(const MapPage& map, SDL_Rect area, SDL_Rect actor)
    {
        if (area.w <= 0 || area.h <= 0) return true;
        // Keep the staging buffer bounded even for a 4x scene. Narrow
        // pan strips and the traveller still fit in a single update.
        const int rows = std::min(area.h, std::max(1, 1024 * 1024 / area.w));
        const auto size = size_t(area.w) * rows;
        if (upload.size() < size) upload.resize(size);
        SDL_Rect part{ };
        if (!SDL_GetRectIntersection(&actor, &area, &part)) part = { };
        for (int first = area.y; first < area.y + area.h; first += rows)
        {
            const int count = std::min(rows, area.y + area.h - first);
            for (int y = first; y < first + count; ++y)
            {
                auto* dst = upload.data() + (y - first) * area.w;
                auto* src = static_cast<const Uint8*>(map.page->pixels) + y * map.page->pitch + area.x * 4;
                std::memcpy(dst, src, area.w * 4);
                if (y >= part.y && y < part.y + part.h)
                {
                    const auto* patch = static_cast<const Uint8*>(map.patch->pixels)
                        + (map.source.y + y - actor.y) * map.patch->pitch + (map.source.x + part.x - actor.x) * 4;
                    std::memcpy(dst + part.x - area.x, patch, part.w * 4);
                }
            }
            const SDL_Rect strip{ area.x - textureOrigin.x, first - textureOrigin.y, area.w, count };
            if (!SDL_UpdateTexture(pageTexture, &strip, upload.data(), area.w * 4)) return false;
        }
        return true;
    }

    bool streamPage(SDL_Renderer* renderer, const MapPage& map)
    {
        const auto& view = map.view;
        const auto& dest = map.destination;
        const SDL_Rect actor{ view.x + dest.x, view.y + dest.y, dest.w, dest.h };
        const SDL_Rect page{ 0, 0, map.page->w, map.page->h };
        // One texel of margin for the linear filter on larger displays.
        const SDL_Rect padded{ view.x - 1, view.y - 1, view.w + 2, view.h + 2 };
        SDL_Rect visible, overlap;
        if (!SDL_GetRectIntersection(&padded, &page, &visible)) return false;
        // A 4x page can exceed a 4096-wide texture even though its visible
        // crop fits. Keep an overlapping window. Rebase only at its edges.
        if (!textureLimit)
        {
            const auto props = SDL_GetRendererProperties(renderer);
            textureLimit = int(SDL_GetNumberProperty(props, SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 4096));
            if (textureLimit <= 0) textureLimit = 4096;
        }
        const int w = std::min(page.w, textureLimit), h = std::min(page.h, textureLimit);
        if (visible.w > w || visible.h > h) return false;
        if (stagingRevision && stagingRevision == map.revision && stagingTexture && stagingTexture->w == w
            && stagingTexture->h == h)
        {
            std::swap(pageTexture, stagingTexture);
            uploadedRevision = stagingRevision;
            uploadedPatchRevision = 0;
            uploaded = stagingUploaded;
            textureOrigin = stagingOrigin;
            previousActor = { };
            stagingRevision = 0;
            stagingUploaded = { };
            stagingReady = false;
        }
        if (!pageTexture || pageTexture->w != w || pageTexture->h != h)
        {
            uploadedRevision = 0;
            uploadedPatchRevision = 0;
            textureOrigin = { };
            pageTexture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
            if (!pageTexture) return false;
            SDL_SetTextureScaleMode(pageTexture, SDL_SCALEMODE_LINEAR);
            SDL_SetTextureBlendMode(pageTexture, SDL_BLENDMODE_NONE);
        }
        if (visible.x < textureOrigin.x || visible.x + visible.w > textureOrigin.x + w || visible.y < textureOrigin.y
            || visible.y + visible.h > textureOrigin.y + h)
        {
            textureOrigin = { std::clamp(visible.x - (w - visible.w) / 2, 0, page.w - w),
                std::clamp(visible.y - (h - visible.h) / 2, 0, page.h - h) };
            uploadedRevision = 0;
            uploadedPatchRevision = 0;
        }
        const auto old = std::exchange(uploadedRevision, 0);
        if (old && old == map.revision && SDL_GetRectIntersection(&uploaded, &visible, &overlap))
        {
            // A pan exposes two strips. In the overlap only the old and
            // new traveller footprints can differ, including occluders.
            const int right = overlap.x + overlap.w, bottom = overlap.y + overlap.h;
            const bool patchSame = map.patchRevision != 0 && map.patchRevision == uploadedPatchRevision
                && SDL_RectsEqual(&previousActor, &actor);
            SDL_Rect both, dirty;
            SDL_GetRectUnion(&previousActor, &actor, &both);
            if (!updatePage(map, { visible.x, visible.y, visible.w, overlap.y - visible.y }, actor)
                || !updatePage(map, { visible.x, bottom, visible.w, visible.y + visible.h - bottom }, actor)
                || !updatePage(map, { visible.x, overlap.y, overlap.x - visible.x, overlap.h }, actor)
                || !updatePage(map, { right, overlap.y, visible.x + visible.w - right, overlap.h }, actor)
                || (!patchSame && SDL_GetRectIntersection(&both, &overlap, &dirty) && !updatePage(map, dirty, actor)))
                return false;
        }
        else if (!updatePage(map, visible, actor))
            return false;
        uploadedRevision = map.revision;
        uploadedPatchRevision = map.patchRevision;
        uploaded = visible;
        previousActor = actor;
        pageView = { float(view.x - textureOrigin.x), float(view.y - textureOrigin.y), float(view.w), float(view.h) };
        return true;
    }

    void advanceStaging(SDL_Renderer* renderer)
    {
        const auto req = std::exchange(stageRequest, { });
        if (!req.page || !req.revision || req.revision == uploadedRevision || req.revision == stagingFailedRevision
            || !textureLimit)
            return;
        const SDL_Rect page{ 0, 0, req.page->w, req.page->h };
        const SDL_Rect padded{ req.view.x - 1, req.view.y - 1, req.view.w + 2, req.view.h + 2 };
        SDL_Rect visible;
        if (!SDL_GetRectIntersection(&padded, &page, &visible))
        {
            stagingFailedRevision = req.revision;
            return;
        }
        const int w = std::min(page.w, textureLimit), h = std::min(page.h, textureLimit);
        if (visible.w > w || visible.h > h)
        {
            stagingFailedRevision = req.revision;
            return;
        }
        if (!stagingTexture || stagingTexture->w != w || stagingTexture->h != h)
        {
            stagingRevision = 0;
            stagingUploaded = { };
            stagingReady = false;
            stagingTexture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
            if (!stagingTexture)
            {
                stagingFailedRevision = req.revision;
                return;
            }
            SDL_SetTextureScaleMode(stagingTexture, SDL_SCALEMODE_LINEAR);
            SDL_SetTextureBlendMode(stagingTexture, SDL_BLENDMODE_NONE);
        }
        if (stagingRevision != req.revision || visible.x < stagingOrigin.x
            || visible.x + visible.w > stagingOrigin.x + w || visible.y < stagingOrigin.y
            || visible.y + visible.h > stagingOrigin.y + h)
        {
            stagingRevision = req.revision;
            stagingOrigin = { std::clamp(visible.x - (w - visible.w) / 2, 0, page.w - w),
                std::clamp(visible.y - (h - visible.h) / 2, 0, page.h - h) };
            stagingTarget = visible;
            stagingRowsDone = 0;
            stagingUploaded = { };
            stagingReady = false;
            // Split evenly into ~3 MiB slices so each frame's upload stays
            // bounded and balanced while keeping strips >= 128 rows tall.
            constexpr int budgetPixels = 768 * 1024;
            const int slices = std::max(1, (stagingTarget.w * stagingTarget.h + budgetPixels - 1) / budgetPixels);
            stagingSliceRows = std::max(1, (stagingTarget.h + slices - 1) / slices);
        }
        if (stagingReady) return;
        const int count = std::min(stagingSliceRows, stagingTarget.h - stagingRowsDone);
        if (count > 0)
        {
            const int first = stagingTarget.y + stagingRowsDone;
            const SDL_Rect strip{ stagingTarget.x - stagingOrigin.x, first - stagingOrigin.y, stagingTarget.w, count };
#ifdef __EMSCRIPTEN__
            const auto size = size_t(stagingTarget.w) * count;
            if (upload.size() < size) upload.resize(size);
            for (int y = 0; y < count; ++y)
            {
                const auto* src
                    = static_cast<const Uint8*>(req.page->pixels) + (first + y) * req.page->pitch + stagingTarget.x * 4;
                std::memcpy(upload.data() + size_t(y) * stagingTarget.w, src, size_t(stagingTarget.w) * 4);
            }
            const bool updated = SDL_UpdateTexture(stagingTexture, &strip, upload.data(), stagingTarget.w * 4);
#else
            const auto* src
                = static_cast<const Uint8*>(req.page->pixels) + first * req.page->pitch + stagingTarget.x * 4;
            const bool updated = SDL_UpdateTexture(stagingTexture, &strip, src, req.page->pitch);
#endif
            if (!updated)
            {
                stagingFailedRevision = req.revision;
                stagingRevision = 0;
                stagingUploaded = { };
                return;
            }
            stagingRowsDone += count;
            stagingUploaded = { stagingTarget.x, stagingTarget.y, stagingTarget.w, stagingRowsDone };
        }
        if (stagingRowsDone >= stagingTarget.h) stagingReady = true;
    }

    void clearText()
    {
        glyphs.clear();
        recentGlyphs.clear();
        glyphBytes = 0;
        fonts.clear();
    }

    GlyphImage& glyphImage(const Glyph& draw, float sy)
    {
        const float logicalSize = draw.size > 0 ? draw.size : TTF_GetFontSize(draw.font);
        const int size = std::max(1, int(std::lround(logicalSize * sy)));
        auto it = glyphs.find(GlyphKeyView{ draw.font, size, draw.text });
        bool fresh = false;
        if (it == glyphs.end())
        {
            it = glyphs.emplace(GlyphKey{ draw.font, size, draw.text }, GlyphImage{ }).first;
            fresh = true;
        }
        auto& cached = it->second;
        if (fresh)
        {
            recentGlyphs.push_front(it->first);
            cached.recent = recentGlyphs.begin();
        }
        else
            recentGlyphs.splice(recentGlyphs.begin(), recentGlyphs, cached.recent);
        if (!cached.image)
        {
            auto& face = fonts[{ draw.font, size }];
            face.used = ++fontUseTick;
            auto& font = face.font;
            if (!font)
            {
                if (fonts.size() > 48)
                    fonts.erase(std::min_element(fonts.begin(), fonts.end(),
                        [](const auto& a, const auto& b)
                        {
                            return a.second.used < b.second.used;
                        }));
                font = TTF_CopyFont(draw.font);
                if (font && !TTF_SetFontSize(font, float(size))) font.reset();
            }
            if (font)
                cached.image
                    = TTF_RenderText_Blended(font, draw.text.c_str(), draw.text.size(), { 255, 255, 255, 255 });
            // An extended story or repeated resizes can visit thousands of
            // glyphs. Bound the backing pixels and keep the current UI hot.
            glyphBytes += cached.bytes();
            while (glyphs.size() > 1 && (glyphs.size() > 1536 || glyphBytes > 24 * 1024 * 1024))
            {
                const auto victim = glyphs.find(recentGlyphs.back());
                glyphBytes -= victim->second.bytes();
                glyphs.erase(victim);
                recentGlyphs.pop_back();
            }
        }
        return cached;
    }

    // Shared by the software compositor and the small, unscaled label
    // texture. The frame has clipped corners and a diagonal opacity ramp.
    static std::optional<Uint32> ink(const Rectangle& draw, SDL_Rect rect, int x, int y)
    {
        const int w = rect.w - 1, h = rect.h - 1;
        const int corner = std::min({ x + y, w - x + y, x + h - y, w - x + h - y });
        if (draw.framed && corner < 4) return std::nullopt;
        const bool frame = draw.framed && (!x || !y || x == w || y == h || corner == 4);
        const auto color = frame ? draw.frame : draw.inside;
        const auto alpha = frame ?
            int(250 - std::abs(double(x) / std::max(1, w) + double(y) / std::max(1, h) - 1) * 150) :
            draw.alpha * 255 / 100;
        return (Uint32(alpha) << 24) | (color & 0xffffffu);
    }

    static bool spriteOccluded(const SpriteDraw& d, SDL_Rect bounds)
    {
        if (!d.blocks) return false;
        const int left = bounds.x, top = bounds.y;
        const int right = left + bounds.w, bottom = top + bounds.h;
        const int x0 = std::max(0, (std::max(d.clip.x, left) + d.blockX) * d.blockScale);
        const int x1 = std::min(d.blockWidth, (std::min(d.clip.x + d.clip.w, right) + d.blockX) * d.blockScale);
        const int y0 = std::max(0, (std::max(d.clip.y, top) + d.blockY) * d.blockScale);
        const int y1 = std::min(d.blockHeight, (std::min(d.clip.y + d.clip.h, bottom) + d.blockY) * d.blockScale);
        if (x0 >= x1 || y0 >= y1) return false;

        // Exact pixel coverage check avoids false-positive CPU fallbacks when
        // transparent sprite corners overlap nearby walls or scenery.
        const auto opaqueAt = [&](int bx, int by) -> bool
        {
            if (d.hd.image)
            {
                const auto& h = d.hd;
                // Project the entire depth sample into the sprite. Rounding
                // to a logical pixel first drops subpixel occluders at 2x/4x.
                const int dx = (bx - (left + d.blockX) * d.blockScale) * h.scale;
                const int dy = (by - (top + d.blockY) * d.blockScale) * h.scale;
                const int endU = (dx + h.scale + d.blockScale - 1) / d.blockScale;
                const int endV = (dy + h.scale + d.blockScale - 1) / d.blockScale;
                for (int v = dy / d.blockScale; v < endV; ++v)
                {
                    const auto* px = reinterpret_cast<const uint32_t*>(
                                         static_cast<const Uint8*>(h.image->pixels) + (h.source.y + v) * h.image->pitch)
                        + h.source.x;
                    for (int u = dx / d.blockScale; u < endU; ++u)
                        if (px[u] >> 24) return true;
                }
                return false;
            }
            if (d.sprite && d.sprite->surface)
            {
                const auto& sp = *d.sprite;
                const int ix = bx / d.blockScale - d.blockX - left, iy = by / d.blockScale - d.blockY - top;
                if (unsigned(ix) >= unsigned(sp.surface->w) || unsigned(iy) >= unsigned(sp.surface->h)) return false;
                return sp.coverage[size_t(iy) * sp.surface->w + ix] != 0;
            }
            return true;
        };

        if (d.coarseBlocks && d.coarseWidth > 0 && d.coarseHeight > 0)
        {
            const int cx0 = x0 >> 4, cx1 = (x1 - 1) >> 4;
            const int cy0 = y0 >> 4, cy1 = (y1 - 1) >> 4;
            for (int cy = cy0; cy <= cy1; ++cy)
            {
                const auto* crow = d.coarseBlocks + size_t(cy) * d.coarseWidth;
                const int fy0 = std::max(y0, cy << 4), fy1 = std::min(y1, (cy + 1) << 4);
                for (int cx = cx0; cx <= cx1; ++cx)
                {
                    if (crow[cx] < d.depth) continue;
                    const int fx0 = std::max(x0, cx << 4), fx1 = std::min(x1, (cx + 1) << 4);
                    for (int y = fy0; y < fy1; ++y)
                    {
                        const auto* row = d.blocks + size_t(y) * d.blockWidth;
                        for (int x = fx0; x < fx1; ++x)
                            if (row[x] >= d.depth && opaqueAt(x, y)) return true;
                    }
                }
            }
            return false;
        }
        for (int y = y0; y < y1; ++y)
        {
            const auto* row = d.blocks + size_t(y) * d.blockWidth;
            for (int x = x0; x < x1; ++x)
                if (row[x] >= d.depth && opaqueAt(x, y)) return true;
        }
        return false;
    }

    SDL_Texture* cachedHdTexture(SDL_Renderer* renderer, const std::shared_ptr<SDL_Surface>& image)
    {
        ++hdUseTick;
        if (auto it = hdTextures.find(image.get()); it != hdTextures.end())
        {
            if (it->second.owner.lock() == image)
            {
                it->second.used = hdUseTick;
                return it->second.texture.get();
            }
            hdTextures.erase(it);
        }
        if (hdTextures.size() >= 256)
        {
            std::erase_if(hdTextures,
                [](const auto& kv)
                {
                    return kv.second.owner.expired();
                });
            if (hdTextures.size() >= 256)
            {
                auto oldest = std::min_element(hdTextures.begin(), hdTextures.end(),
                    [](const auto& a, const auto& b)
                    {
                        return a.second.used < b.second.used;
                    });
                hdTextures.erase(oldest);
            }
        }
        TextureHandle tex;
        tex = SDL_CreateTextureFromSurface(renderer, image.get());
        if (!tex) return nullptr;
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
        auto [it, _] = hdTextures.insert_or_assign(image.get(), HdTexture{ image, std::move(tex), hdUseTick });
        return it->second.texture.get();
    }

    // The night tint changes through the cycle. Reuse the same coverage for
    // every light level instead of recoloring and uploading a new CPU surface.
    // Only fall back to a tinted texture before touching the parent target.
    // A failed draw after that point must discard the partially drawn frame.
    std::optional<bool> drawLitSprite(SDL_Renderer* renderer, const HdDraw& draw, SDL_FRect dst, Uint8 opacity)
    {
        if (coverageUnsupported) return std::nullopt;
        const auto& h = draw.hd;
        auto* art = cachedHdTexture(renderer, h.image);
        if (!art) return std::nullopt;
        auto& entry = hdTextures.at(h.image.get());
        auto& mask = entry.coverage;
        if (!mask)
        {
            if (entry.coverageTried) return std::nullopt;
            entry.coverageTried = true;
            TextureHandle alpha;
            alpha = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, art->w, art->h);
            if (!alpha) return std::nullopt;
            auto* parent = SDL_GetRenderTarget(renderer);
            if (!SDL_SetRenderTarget(renderer, alpha)) return std::nullopt;
            // Keep white RGB, copy only the sprite's original alpha.
            const auto coverage = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE,
                SDL_BLENDOPERATION_ADD, SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ZERO, SDL_BLENDOPERATION_ADD);
            coverageUnsupported = !SDL_SetTextureBlendMode(art, coverage);
            const bool drawn = !coverageUnsupported && SDL_SetRenderDrawColor(renderer, 255, 255, 255, 0)
                && SDL_RenderClear(renderer) && SDL_SetTextureAlphaMod(art, 255)
                && SDL_RenderTexture(renderer, art, nullptr, nullptr);
            const bool restored = SDL_SetTextureBlendMode(art, SDL_BLENDMODE_BLEND);
            if (!SDL_SetRenderTarget(renderer, parent) || !restored) return false;
            if (!drawn || !SDL_SetTextureBlendMode(alpha, SDL_BLENDMODE_ADD)
                || !SDL_SetTextureScaleMode(alpha, SDL_SCALEMODE_LINEAR))
                return std::nullopt;
            mask = std::move(alpha);
        }
        const auto& r = h.source;
        const SDL_FRect src{ float(r.x), float(r.y), float(r.w), float(r.h) };
        const Uint8 weight = Uint8((255 * (100 - draw.mixAlpha) + 50) / 100);
        const auto tint = draw.mixColor;
        return SDL_SetTextureColorMod(art, weight, weight, weight) && SDL_SetTextureAlphaMod(art, opacity)
            && SDL_RenderTexture(renderer, art, &src, &dst)
            && SDL_SetTextureColorMod(mask, Uint8(tint >> 16), Uint8(tint >> 8), Uint8(tint))
            && SDL_SetTextureAlphaMod(mask, Uint8((opacity * draw.mixAlpha + 50) / 100))
            && SDL_RenderTexture(renderer, mask, &src, &dst);
    }

    SDL_Texture* cachedTintedHdTexture(
        SDL_Renderer* renderer, const HdSample& h, uint32_t mixColor, int mixAlpha, int shadow)
    {
        ++tintedUseTick;
        const TintedKey key{ h.image.get(), h.source.x, h.source.y, h.source.w, h.source.h, mixColor, mixAlpha,
            shadow };
        if (auto it = tintedHdTextures.find(key); it != tintedHdTextures.end())
        {
            if (it->second.owner.lock() == h.image)
            {
                it->second.used = tintedUseTick;
                return it->second.texture.get();
            }
            tintedHdTextures.erase(it);
        }
        if (tintedHdTextures.size() >= 128)
        {
            std::erase_if(tintedHdTextures,
                [](const auto& kv)
                {
                    return kv.second.owner.expired();
                });
            if (tintedHdTextures.size() >= 128)
            {
                auto oldest = std::min_element(tintedHdTextures.begin(), tintedHdTextures.end(),
                    [](const auto& a, const auto& b)
                    {
                        return a.second.used < b.second.used;
                    });
                tintedHdTextures.erase(oldest);
            }
        }
        const int w = h.source.w, ht = h.source.h;
        if (w <= 0 || ht <= 0) return nullptr;
        const size_t count = size_t(w) * ht;
        if (upload.size() < count) upload.resize(count);
        const int mr = int(mixColor >> 16 & 255), mg = int(mixColor >> 8 & 255), mb = int(mixColor & 255);
        const int invMix = 100 - mixAlpha;
        const int sMul = 4 + shadow;
        for (int y = 0; y < ht; ++y)
        {
            const auto* src = reinterpret_cast<const uint32_t*>(
                                  static_cast<const Uint8*>(h.image->pixels) + (h.source.y + y) * h.image->pitch)
                + h.source.x;
            auto* dst = upload.data() + size_t(y) * w;
            for (int x = 0; x < w; ++x)
            {
                const uint32_t c = src[x];
                const uint32_t a = c & 0xff000000u;
                if (!a)
                {
                    dst[x] = 0;
                    continue;
                }
                int r = int(c >> 16 & 255) * sMul / 4;
                int g = int(c >> 8 & 255) * sMul / 4;
                int b = int(c & 255) * sMul / 4;
                r = std::clamp((mixAlpha * mr + invMix * r) / 100, 0, 255);
                g = std::clamp((mixAlpha * mg + invMix * g) / 100, 0, 255);
                b = std::clamp((mixAlpha * mb + invMix * b) / 100, 0, 255);
                dst[x] = a | (uint32_t(r) << 16) | (uint32_t(g) << 8) | uint32_t(b);
            }
        }
        TextureHandle tex;
        tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, ht);
        if (!tex) return nullptr;
        const SDL_Rect area{ 0, 0, w, ht };
        if (!SDL_UpdateTexture(tex, &area, upload.data(), w * 4)) return nullptr;
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
        auto [it, _] = tintedHdTextures.insert_or_assign(key, HdTexture{ h.image, std::move(tex), tintedUseTick });
        return it->second.texture.get();
    }

    static uint64_t hashPalette(const std::array<uint8_t, 768>& pal)
    {
        uint64_t h = 14695981039346656037ull;
        for (size_t i = 0; i < pal.size(); i += 8)
        {
            uint64_t word;
            std::memcpy(&word, pal.data() + i, sizeof(word));
            h ^= word;
            h *= 1099511628211ull;
        }
        return h;
    }

    SDL_Texture* cachedIndexedTexture(SDL_Renderer* renderer, const SpriteDraw& d)
    {
        const auto& sp = *d.sprite;
        const int w = sp.surface->w, ht = sp.surface->h;
        if (w <= 0 || ht <= 0 || !sp.id) return nullptr;
        ++indexedUseTick;
        const IndexedKey key{ sp.id, hashPalette(d.palette), d.mixColor, d.mixAlpha, d.shadow };
        if (auto it = indexedTextures.find(key); it != indexedTextures.end())
        {
            it->second.used = indexedUseTick;
            return it->second.texture.get();
        }
        if (indexedTextures.size() >= 128)
        {
            auto oldest = std::min_element(indexedTextures.begin(), indexedTextures.end(),
                [](const auto& a, const auto& b)
                {
                    return a.second.used < b.second.used;
                });
            indexedTextures.erase(oldest);
        }
        SurfaceHandle tmp;
        tmp = SDL_CreateSurface(w, ht, SDL_PIXELFORMAT_ARGB8888);
        if (!tmp) return nullptr;
        SDL_FillSurfaceRect(tmp, nullptr, 0);
        SpriteDraw local = d;
        const bool indexed = sp.surface->format == SDL_PIXELFORMAT_INDEX8;
        local.x = sp.anchorX - (indexed ? 1 : 0);
        local.y = sp.anchorY - (indexed ? 1 : 0);
        local.clip = { 0, 0, w, ht };
        local.alpha = 0;
        local.blocks = nullptr;
        executeSprite(local, tmp, 1.f, 1.f, true);
        TextureHandle tex;
        tex = SDL_CreateTextureFromSurface(renderer, tmp);
        if (!tex) return nullptr;
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
        auto [it, _] = indexedTextures.insert_or_assign(key, IndexedTexture{ std::move(tex), indexedUseTick });
        return it->second.texture.get();
    }

    bool ensureScratch(SDL_Renderer* renderer, int w, int h, bool linear, TextureHandle*& outTex)
    {
        if (!spriteScratch || spriteScratch->w < w || spriteScratch->h < h)
        {
            const int sw = spriteScratch ? std::max(spriteScratch->w, w) : std::max(w, 128);
            const int sh = spriteScratch ? std::max(spriteScratch->h, h) : std::max(h, 128);
            spriteScratch = SDL_CreateSurface(sw, sh, SDL_PIXELFORMAT_ARGB8888);
            if (!spriteScratch) return false;
            SDL_SetSurfaceBlendMode(spriteScratch, SDL_BLENDMODE_NONE);
        }
        auto& tex = linear ? spriteLinear : spriteNearest;
        if (!tex || tex->w < w || tex->h < h)
        {
            const int tw = tex ? std::max(tex->w, w) : std::max(w, 128);
            const int th = tex ? std::max(tex->h, h) : std::max(h, 128);
#ifdef __EMSCRIPTEN__
            constexpr auto access = SDL_TEXTUREACCESS_STATIC;
#else
            constexpr auto access = SDL_TEXTUREACCESS_STREAMING;
#endif
            tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, access, tw, th);
            if (!tex) return false;
            SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(tex, linear ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
        }
        outTex = &tex;
        return true;
    }

    bool uploadAndDrawScratch(SDL_Renderer* renderer, TextureHandle& tex, int w, int h, const SDL_FRect& dst,
        SDL_BlendMode blend = SDL_BLENDMODE_BLEND, SDL_Color mod = { 255, 255, 255, 255 })
    {
        const SDL_Rect area{ 0, 0, w, h };
#ifdef __EMSCRIPTEN__
        const size_t count = size_t(w) * h;
        if (upload.size() < count) upload.resize(count);
        for (int y = 0; y < h; ++y)
        {
            const auto* src = static_cast<const Uint8*>(spriteScratch->pixels) + y * spriteScratch->pitch;
            std::memcpy(upload.data() + size_t(y) * w, src, size_t(w) * 4);
        }
        if (!SDL_UpdateTexture(tex, &area, upload.data(), w * 4)) return false;
#else
        if (!SDL_UpdateTexture(tex, &area, spriteScratch->pixels, spriteScratch->pitch)) return false;
#endif
        SDL_SetTextureBlendMode(tex, blend);
        SDL_SetTextureColorMod(tex, mod.r, mod.g, mod.b);
        SDL_SetTextureAlphaMod(tex, mod.a);
        const SDL_FRect src{ 0, 0, float(w), float(h) };
        return SDL_RenderTexture(renderer, tex, &src, &dst);
    }

    SDL_Texture* cachedBlitTexture(SDL_Renderer* renderer, const Blit& draw)
    {
        if (!draw.cacheKey || !draw.image || draw.source.w <= 0 || draw.source.h <= 0) return nullptr;
        CachedBlit* slot = nullptr;
        for (auto& entry : cachedBlits)
            if (entry.image == draw.image)
            {
                slot = &entry;
                break;
            }
        if (!slot)
        {
            for (auto& entry : cachedBlits)
                if (!entry.image)
                {
                    slot = &entry;
                    break;
                }
        }
        if (!slot) slot = &cachedBlits[0];
        if (slot->image == draw.image && slot->key == draw.cacheKey && SDL_RectsEqual(&slot->source, &draw.source)
            && slot->mode == draw.mode && slot->texture)
            return slot->texture;
        if (!slot->texture || slot->texture->w != draw.source.w || slot->texture->h != draw.source.h)
        {
            TextureHandle tex;
            tex = SDL_CreateTexture(
                renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, draw.source.w, draw.source.h);
            if (!tex) return nullptr;
            slot->texture = std::move(tex);
        }
        SDL_SetTextureScaleMode(slot->texture, draw.mode);
        const size_t count = size_t(draw.source.w) * draw.source.h;
        if (upload.size() < count) upload.resize(count);
        for (int y = 0; y < draw.source.h; ++y)
        {
            const auto* src = static_cast<const Uint8*>(draw.image->pixels) + (draw.source.y + y) * draw.image->pitch
                + draw.source.x * 4;
            std::memcpy(upload.data() + size_t(y) * draw.source.w, src, size_t(draw.source.w) * 4);
        }
        const SDL_Rect area{ 0, 0, draw.source.w, draw.source.h };
        if (!SDL_UpdateTexture(slot->texture, &area, upload.data(), draw.source.w * 4)) return nullptr;
        slot->image = draw.image;
        slot->key = draw.cacheKey;
        slot->source = draw.source;
        slot->mode = draw.mode;
        return slot->texture;
    }

    bool ensureSoftRadial(SDL_Renderer* renderer)
    {
        if (gpuContacts.softRadial) return true;
        constexpr int S = 64;
        std::vector<uint32_t> px(size_t(S) * S);
        for (int y = 0; y < S; ++y)
        {
            const float v = (y + .5f) / (S * .5f) - 1.f;
            for (int x = 0; x < S; ++x)
            {
                const float u = (x + .5f) / (S * .5f) - 1.f;
                const float f = std::max(0.f, 1.f - u * u - v * v);
                const uint32_t a = uint32_t(std::clamp(int(std::lround(f * f * 255.f)), 0, 255));
                px[size_t(y) * S + x] = (a << 24) | 0x00ffffffu;
            }
        }
        gpuContacts.softRadial = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, S, S);
        if (!gpuContacts.softRadial) return false;
        const SDL_Rect area{ 0, 0, S, S };
        if (!SDL_UpdateTexture(gpuContacts.softRadial, &area, px.data(), S * 4)) return false;
        SDL_SetTextureBlendMode(gpuContacts.softRadial, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(gpuContacts.softRadial, SDL_SCALEMODE_LINEAR);
        return true;
    }

    bool drawBattleContacts(SDL_Renderer* renderer, const MapPage& map, SDL_Rect frame, float sx, float sy)
    {
        if (!battleContacts.light || !battleContacts.light->hasFighters() || !map.page) return true;
        const auto data = battleContacts.light->gpuBattleContacts(battleContacts.settings);
        if (data.fighters.empty() && data.pools.empty()) return true;
        if (!ensureSoftRadial(renderer)) return false;

        auto& g = gpuContacts;
        if (!g.target || g.target->w != frame.w || g.target->h != frame.h)
        {
            g.target
                = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, frame.w, frame.h);
            if (!g.target) return false;
            SDL_SetTextureScaleMode(g.target, SDL_SCALEMODE_LINEAR);
        }
        const bool needMasks = !g.masksValid || g.terrainId != data.terrainId || g.viewX != data.viewX
            || g.viewY != data.viewY || g.w != frame.w || g.h != frame.h || g.rain != data.rain
            || g.reflections != data.reflections;
        if (needMasks)
        {
            if (!battleContacts.light->buildBattleContactMasks({ 0, 0, frame.w, frame.h }, battleContacts.settings,
                    g.maskBufG, g.maskBufS, g.maskBufR, g.hasReflective))
                return false;
            auto uploadMask = [&](TextureHandle& tex, const std::vector<uint32_t>& buf)
            {
                if (!tex || tex->w != frame.w || tex->h != frame.h)
                {
                    tex = SDL_CreateTexture(
                        renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, frame.w, frame.h);
                    if (!tex) return false;
                    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
                }
                const SDL_Rect area{ 0, 0, frame.w, frame.h };
                return SDL_UpdateTexture(tex, &area, buf.data(), frame.w * 4);
            };
            if (!uploadMask(g.groundMask, g.maskBufG) || !uploadMask(g.sunMask, g.maskBufS)) return false;
            if (g.hasReflective && !uploadMask(g.reflectMask, g.maskBufR)) return false;
            g.terrainId = data.terrainId;
            g.viewX = data.viewX;
            g.viewY = data.viewY;
            g.w = frame.w;
            g.h = frame.h;
            g.rain = data.rain;
            g.reflections = data.reflections;
            g.masksValid = true;
        }

        // The shadow pass needs MAX. Leave the queued page intact for the
        // software compositor if the driver cannot union alpha coverage.
        SDL_BlendMode strongest = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE,
            SDL_BLENDOPERATION_MAXIMUM, SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_MAXIMUM);
        const SDL_BlendMode subtractShade = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE,
            SDL_BLENDOPERATION_REV_SUBTRACT, SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_REV_SUBTRACT);
        const SDL_BlendMode tintShadow = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ZERO,
            SDL_BLENDOPERATION_ADD, SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
        if (!data.fighters.empty())
        {
            if (!SDL_SetTextureBlendMode(g.softRadial, strongest))
            {
                // GLES3 has core MAX, even when SDL gates color MAX on the
                // GLES2 extension. Only alpha matters until the tint pass.
                int major{ };
                if (std::string_view(SDL_GetRendererName(renderer)) != "opengles2"
                    || !SDL_GL_GetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, &major) || major < 3)
                    return false;
                strongest = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE,
                    SDL_BLENDOPERATION_ADD, SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_MAXIMUM);
                if (!SDL_SetTextureBlendMode(g.softRadial, strongest)) return false;
            }
            SDL_SetTextureBlendMode(g.softRadial, SDL_BLENDMODE_BLEND);
            if (data.sun && !SDL_SetTextureBlendMode(g.sunMask, subtractShade)) return false;
        }

        // premulOver produces premultiplied RGBA in g.target; maskAlpha scales both RGB & A by mask alpha;
        // screenBlend implements exact screenLight(dst, src) = dst + (1 - dst) * src.
        const SDL_BlendMode premulOver = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_SRC_ALPHA,
            SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD, SDL_BLENDFACTOR_ONE,
            SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
        const SDL_BlendMode maskAlpha = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_SRC_ALPHA,
            SDL_BLENDOPERATION_ADD, SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
        const SDL_BlendMode screenBlend
            = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_COLOR,
                SDL_BLENDOPERATION_ADD, SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);

        auto* parentTarget = SDL_GetRenderTarget(renderer);
        const SDL_FRect fullDst{ 0.f, 0.f, frame.w * sx, frame.h * sy };
        auto clearMaskTarget = [&]() -> bool
        {
            if (!SDL_SetRenderTarget(renderer, g.target)) return false;
            SDL_SetRenderClipRect(renderer, nullptr);
            SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
            return SDL_RenderClear(renderer);
        };
        auto finishMaskPass = [&](TextureHandle& maskTex, SDL_BlendMode compositeMode, Uint8 alpha = 255) -> bool
        {
            const bool masked
                = SDL_SetTextureBlendMode(maskTex, compositeMode == SDL_BLENDMODE_BLEND ? tintShadow : maskAlpha)
                && SDL_RenderTexture(renderer, maskTex, nullptr, nullptr);
            if (!SDL_SetRenderTarget(renderer, parentTarget) || !masked
                || !SDL_SetTextureBlendMode(g.target, compositeMode))
                return false;
            SDL_SetTextureColorMod(g.target, 255, 255, 255);
            SDL_SetTextureAlphaMod(g.target, alpha);
            return SDL_RenderTexture(renderer, g.target, nullptr, &fullDst);
        };
        auto shadowGeometry = [&](SDL_Texture* texture)
        {
            if (g.idx.empty()) return true;
            const bool ok = SDL_SetTextureBlendMode(texture, strongest)
                && SDL_RenderGeometry(
                    renderer, texture, g.verts.data(), int(g.verts.size()), g.idx.data(), int(g.idx.size()));
            SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
            if (!ok) SDL_SetRenderTarget(renderer, parentTarget);
            return ok;
        };

        auto pushQuad = [&](float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, float u0,
                            float v0, float u1, float v1, SDL_FColor cTop, SDL_FColor cBot)
        {
            const int base = int(g.verts.size());
            g.verts.push_back({ { x0, y0 }, cTop, { u0, v0 } });
            g.verts.push_back({ { x1, y1 }, cTop, { u1, v0 } });
            g.verts.push_back({ { x2, y2 }, cBot, { u1, v1 } });
            g.verts.push_back({ { x3, y3 }, cBot, { u0, v1 } });
            g.idx.insert(g.idx.end(), { base, base + 1, base + 2, base, base + 2, base + 3 });
        };

        // Pass 1: Fighter reflections on water, polished floor, damp cave floor, or rain-slick paving.
        if (data.reflections && g.hasReflective && !data.fighters.empty())
        {
            if (!clearMaskTarget())
            {
                SDL_SetRenderTarget(renderer, parentTarget);
                return false;
            }
            for (const auto& f : data.fighters)
            {
                if (!f.image.image) continue;
                auto* tex = cachedHdTexture(renderer, f.image.image);
                if (!tex)
                {
                    SDL_SetRenderTarget(renderer, parentTarget);
                    return false;
                }
                const float invW = 1.f / tex->w, invH = 1.f / tex->h;
                const float u0 = f.image.source.x * invW, u1 = (f.image.source.x + f.image.source.w) * invW;
                const float v0 = f.image.source.y * invH, v1 = (f.image.source.y + f.image.source.h) * invH;
                const float left = float(f.x - f.image.x);
                const float w = float(f.image.source.w) / f.image.scale;
                const float h = float(f.image.source.h) / f.image.scale;
                const float footY = float(f.y) + (f.count == 2 ? (f.feet[0][1] + f.feet[1][1]) * .5f : f.feet[0][1]);
                const float dropH = std::min(h, 66.f);
                g.verts.clear();
                g.idx.clear();
                pushQuad(left, footY, left + w, footY, left + w, footY + dropH, left, footY + dropH, u0, v1, u1, v0,
                    { 1.f, 1.f, 1.f, 0.95f }, { 1.f, 1.f, 1.f, 0.0f });
                SDL_SetTextureBlendMode(tex, premulOver);
                const bool ok = SDL_RenderGeometry(
                    renderer, tex, g.verts.data(), int(g.verts.size()), g.idx.data(), int(g.idx.size()));
                SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
                if (!ok)
                {
                    SDL_SetRenderTarget(renderer, parentTarget);
                    return false;
                }
            }
            if (!finishMaskPass(g.reflectMask, SDL_BLENDMODE_BLEND_PREMULTIPLIED)) return false;
        }

        // Pass 2: Filter the projected silhouette at logical resolution before
        // applying the receiver mask. Keep the soles sharp and soften the tip.
        if (data.sun > 0 && !data.fighters.empty())
        {
            if (!clearMaskTarget())
            {
                SDL_SetRenderTarget(renderer, parentTarget);
                return false;
            }
            for (const auto& f : data.fighters)
            {
                if (!f.image.image) continue;
                auto* tex = cachedHdTexture(renderer, f.image.image);
                if (!tex)
                {
                    SDL_SetRenderTarget(renderer, parentTarget);
                    return false;
                }
                g.verts.clear();
                g.idx.clear();
                f.appendShadow(data.bearing, g.verts, g.idx);
                if (!shadowGeometry(tex)) return false;
            }
            g.verts.clear();
            g.idx.clear();
            for (const auto& f : data.fighters) f.appendShadow(data.bearing, g.verts, g.idx, true);
            if (!shadowGeometry(g.softRadial)) return false;
            if (!SDL_RenderTexture(renderer, g.sunMask, nullptr, nullptr))
            {
                SDL_SetRenderTarget(renderer, parentTarget);
                return false;
            }
            if (!finishMaskPass(g.groundMask, SDL_BLENDMODE_BLEND, data.castOpacity)) return false;
        }

        // Pass 3: Soft body + sole contact AO ellipses (batched into one SDL_RenderGeometry call).
        if (!data.fighters.empty())
        {
            if (!clearMaskTarget())
            {
                SDL_SetRenderTarget(renderer, parentTarget);
                return false;
            }
            const float diffuse = 1.f - data.sun / 255.f;
            const float bodyW = 21.f + 6.f * diffuse, bodyR = 7.f + 4.f * diffuse;
            const float soleW = 7.f + 1.5f * diffuse, soleR = 2.8f + 1.4f * diffuse;
            g.verts.clear();
            g.idx.clear();
            for (const auto& f : data.fighters)
            {
                const float bodyA = std::clamp((f.count ? 55.f + 62.f * diffuse : 34.f) / 255.f, 0.f, 0.65f);
                const SDL_FColor bodyCol{ 15.f / 255.f, 21.f / 255.f, 32.f / 255.f, bodyA };
                const float cx = float(f.x) + (f.count == 2 ? (f.feet[0][0] + f.feet[1][0]) * .5f : f.feet[0][0]);
                const float cy = float(f.y) + (f.count == 2 ? (f.feet[0][1] + f.feet[1][1]) * .5f : f.feet[0][1]);
                pushQuad(cx - bodyW, cy - bodyR, cx + bodyW, cy - bodyR, cx + bodyW, cy + bodyR, cx - bodyW, cy + bodyR,
                    0.f, 0.f, 1.f, 1.f, bodyCol, bodyCol);
                const SDL_FColor soleCol{ 15.f / 255.f, 21.f / 255.f, 32.f / 255.f, 115.f / 255.f };
                for (int i = 0; i < f.count; ++i)
                {
                    const float fx = float(f.x) + f.feet[i][0], fy = float(f.y) + f.feet[i][1];
                    pushQuad(fx - soleW, fy - soleR, fx + soleW, fy - soleR, fx + soleW, fy + soleR, fx - soleW,
                        fy + soleR, 0.f, 0.f, 1.f, 1.f, soleCol, soleCol);
                }
            }
            if (!shadowGeometry(g.softRadial) || !finishMaskPass(g.groundMask, SDL_BLENDMODE_BLEND)) return false;
        }

        // Pass 4: Spell light pools (batched GPU screen blend masked by receiving ground).
        if (!data.pools.empty())
        {
            if (!clearMaskTarget())
            {
                SDL_SetRenderTarget(renderer, parentTarget);
                return false;
            }
            g.verts.clear();
            g.idx.clear();
            for (const auto& p : data.pools)
            {
                const float strength = float(p.power * (180 - data.sun / 3 + data.haze / 3)) / 65536.f;
                const SDL_FColor col{ std::clamp(((p.color >> 16) & 255) / 255.f * strength, 0.f, 1.f),
                    std::clamp(((p.color >> 8) & 255) / 255.f * strength, 0.f, 1.f),
                    std::clamp((p.color & 255) / 255.f * strength, 0.f, 1.f), 1.f };
                const float rx = float(p.radius), ry = rx * .5f;
                const float cx = float(p.x), cy = float(p.y);
                pushQuad(cx - rx, cy - ry, cx + rx, cy - ry, cx + rx, cy + ry, cx - rx, cy + ry, 0.f, 0.f, 1.f, 1.f,
                    col, col);
            }
            SDL_SetTextureBlendMode(g.softRadial, SDL_BLENDMODE_ADD);
            const bool ok = SDL_RenderGeometry(
                renderer, g.softRadial, g.verts.data(), int(g.verts.size()), g.idx.data(), int(g.idx.size()));
            SDL_SetTextureBlendMode(g.softRadial, SDL_BLENDMODE_BLEND);
            if (!ok)
            {
                SDL_SetRenderTarget(renderer, parentTarget);
                return false;
            }
            if (!finishMaskPass(g.groundMask, screenBlend)) return false;
        }
        return true;
    }

    static bool ensureLightTexture(SDL_Renderer* renderer, TextureHandle& dest, bool halo)
    {
        if (!dest)
        {
            // Cubic falloff for sparks, quartic for window and lamp halos.
            // Vertex colors supply the intensity and tint of each source.
            constexpr int size = 128;
            std::vector<Uint32> pixels(size * size);
            for (int y = 0; y < size; ++y)
                for (int x = 0; x < size; ++x)
                {
                    const float u = (2 * x + 1) / float(size) - 1, v = (2 * y + 1) / float(size) - 1;
                    const float f = std::max(0.f, 1 - u * u - v * v);
                    pixels[y * size + x]
                        = 0xff000000u | Uint32(std::lround(f * f * f * (halo ? f : 1.f) * 255)) * 0x010101u;
                }
            const auto screenLight
                = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_COLOR,
                    SDL_BLENDOPERATION_ADD, SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);
            TextureHandle texture;
            texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, size, size);
            if (!texture || !SDL_SetTextureBlendMode(texture, screenLight)
                || !SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR)
                || !SDL_UpdateTexture(texture, nullptr, pixels.data(), size * 4))
                return false;
            dest = std::move(texture);
        }
        return true;
    }

    bool drawAccent(SDL_Renderer* renderer, const SpriteDraw& d, bool sparks, SDL_Rect frame, float sx, float sy)
    {
        auto& g = gpuContacts;
        accentGeometry(d, sparks, frame, sx, sy, g.verts, g.idx);
        return g.idx.empty()
            || (ensureLightTexture(renderer, accentTexture, false)
                && SDL_RenderGeometry(
                    renderer, accentTexture, g.verts.data(), int(g.verts.size()), g.idx.data(), int(g.idx.size())));
    }

    bool drawSpriteOverlay(SDL_Renderer* renderer, const SpriteDraw& d, SDL_Rect frame, float sx, float sy)
    {
        if (d.hd.image && d.accent)
        {
            // The scratch path also calls executeSprite. Remove the accent
            // there so its visible portions are never composited twice.
            auto body = d;
            body.accent = nullptr;
            return drawAccent(renderer, d, false, frame, sx, sy) && drawSpriteOverlay(renderer, body, frame, sx, sy)
                && drawAccent(renderer, d, true, frame, sx, sy);
        }
        if (d.hd.image)
        {
            const auto& h = d.hd;
            const int left = d.x - h.x, top = d.y - h.y;
            const SDL_Rect bounds{ left, top, h.source.w / h.scale, h.source.h / h.scale };
            const bool clipCovers = d.clip.x <= bounds.x && d.clip.y <= bounds.y
                && d.clip.x + d.clip.w >= bounds.x + bounds.w && d.clip.y + d.clip.h >= bounds.y + bounds.h;
            if (clipCovers && !d.totalPixels && !spriteOccluded(d, bounds))
            {
                const int fade = !d.blocks ? (d.alpha < 100 ? d.alpha : 0) : ((d.alpha >> 8) & 255);
                const auto opacity = Uint8(std::clamp(255 * (100 - fade) / 100, 0, 255));
                const SDL_FRect dst{ left * sx, top * sy, float(h.source.w) * sx / h.scale,
                    float(h.source.h) * sy / h.scale };
                if (!d.shadow && d.mixAlpha > 0 && d.mixAlpha <= 100)
                {
                    if (auto drawn = drawLitSprite(renderer, d, dst, opacity)) return *drawn;
                }
                if (!d.mixAlpha && !d.shadow)
                {
                    auto* tex = cachedHdTexture(renderer, h.image);
                    if (!tex) return false;
                    SDL_SetTextureAlphaMod(tex, opacity);
                    SDL_SetTextureColorMod(tex, 255, 255, 255);
                    const SDL_FRect src{ float(h.source.x), float(h.source.y), float(h.source.w), float(h.source.h) };
                    return SDL_RenderTexture(renderer, tex, &src, &dst);
                }
                auto* tex = cachedTintedHdTexture(renderer, h, d.mixColor, d.mixAlpha, d.shadow);
                if (!tex) return false;
                SDL_SetTextureAlphaMod(tex, opacity);
                SDL_SetTextureColorMod(tex, 255, 255, 255);
                return SDL_RenderTexture(renderer, tex, nullptr, &dst);
            }
            SDL_Rect vis, clipped;
            if (!SDL_GetRectIntersection(&bounds, &d.clip, &vis) || !SDL_GetRectIntersection(&vis, &frame, &clipped))
                return true;
            const int s = h.scale, pw = clipped.w * s, ph = clipped.h * s;
            TextureHandle* tex = nullptr;
            if (!ensureScratch(renderer, pw, ph, true, tex)) return false;
            const SDL_Rect clear{ 0, 0, pw, ph };
            SDL_SetSurfaceClipRect(spriteScratch, &clear);
            SDL_FillSurfaceRect(spriteScratch, &clear, 0);
            SpriteDraw local = d;
            local.x -= clipped.x;
            local.y -= clipped.y;
            local.clip = { 0, 0, clipped.w, clipped.h };
            if (local.blocks)
            {
                local.blockX += clipped.x;
                local.blockY += clipped.y;
            }
            executeSprite(local, spriteScratch, float(s), float(s), true);
            SDL_SetSurfaceClipRect(spriteScratch, nullptr);
            const auto out = scaled(clipped, sx, sy);
            const SDL_FRect dst{ float(out.x), float(out.y), float(out.w), float(out.h) };
            return uploadAndDrawScratch(renderer, *tex, pw, ph, dst);
        }
        if (!d.sprite || !d.sprite->surface) return true;
        const auto& sp = *d.sprite;
        const bool indexed = sp.surface->format == SDL_PIXELFORMAT_INDEX8;
        if (indexed && sp.surface->w <= 1 && sp.surface->h <= 1) return true;
        const int left = d.x - sp.anchorX + (indexed ? 1 : 0), top = d.y - sp.anchorY + (indexed ? 1 : 0);
        const SDL_Rect bounds{ left, top, sp.surface->w, sp.surface->h };
        const bool clipCovers = d.clip.x <= bounds.x && d.clip.y <= bounds.y
            && d.clip.x + d.clip.w >= bounds.x + bounds.w && d.clip.y + d.clip.h >= bounds.y + bounds.h
            && frame.x <= bounds.x && frame.y <= bounds.y && frame.x + frame.w >= bounds.x + bounds.w
            && frame.y + frame.h >= bounds.y + bounds.h;
        if (clipCovers && sp.id && !d.totalPixels && !d.accent && !spriteOccluded(d, bounds))
        {
            auto* tex = cachedIndexedTexture(renderer, d);
            if (!tex) return false;
            const int fade = !d.blocks ? (d.alpha < 100 ? d.alpha : 0) : ((d.alpha >> 8) & 255);
            SDL_SetTextureAlphaMod(tex, Uint8(std::clamp(255 * (100 - fade) / 100, 0, 255)));
            SDL_SetTextureColorMod(tex, 255, 255, 255);
            const auto out = scaled(bounds, sx, sy);
            const SDL_FRect dst{ float(out.x), float(out.y), float(out.w), float(out.h) };
            return SDL_RenderTexture(renderer, tex, nullptr, &dst);
        }
        SDL_Rect vis, clipped;
        if (!SDL_GetRectIntersection(&bounds, &d.clip, &vis) || !SDL_GetRectIntersection(&vis, &frame, &clipped))
            return true;
        const int pw = clipped.w, ph = clipped.h;
        TextureHandle* tex = nullptr;
        if (!ensureScratch(renderer, pw, ph, false, tex)) return false;
        const SDL_Rect clear{ 0, 0, pw, ph };
        SDL_SetSurfaceClipRect(spriteScratch, &clear);
        SDL_FillSurfaceRect(spriteScratch, &clear, 0);
        SpriteDraw local = d;
        local.x -= clipped.x;
        local.y -= clipped.y;
        local.clip = { 0, 0, clipped.w, clipped.h };
        if (local.blocks)
        {
            local.blockX += clipped.x;
            local.blockY += clipped.y;
        }
        executeSprite(local, spriteScratch, 1.f, 1.f, true);
        SDL_SetSurfaceClipRect(spriteScratch, nullptr);
        const auto out = scaled(clipped, sx, sy);
        const SDL_FRect dst{ float(out.x), float(out.y), float(out.w), float(out.h) };
        return uploadAndDrawScratch(renderer, *tex, pw, ph, dst);
    }

    bool overlays(SDL_Renderer* renderer, size_t end, SDL_Rect frame, int width, int height)
    {
        acrylic.beginFrame();
        const float uiX = float(width) / frame.w, uiY = float(height) / frame.h;
        bool clipped = false;
        for (size_t i = 1; i < end; ++i)
        {
            const auto& command = commands[i];
            const bool fullClip = SDL_RectsEqual(&command.clip, &frame);
            if (!fullClip)
            {
                const auto clip = scaled(command.clip, uiX, uiY);
                SDL_SetRenderClipRect(renderer, &clip);
                clipped = true;
            }
            else if (clipped)
            {
                SDL_SetRenderClipRect(renderer, nullptr);
                clipped = false;
            }
            const float sx = command.viewport.x ? float(width) / command.viewport.x : uiX;
            const float sy = command.viewport.y ? float(height) / command.viewport.y : uiY;
            const auto dst = scaled(command.destination, sx, sy);
            SDL_FRect rect{ float(dst.x), float(dst.y), float(dst.w), float(dst.h) };
            if (const auto* text = std::get_if<Glyph>(&command.operation))
            {
                auto& glyph = glyphImage(*text, sy);
                if (!glyph.image) continue;
                if (!glyph.texture) glyph.texture = SDL_CreateTextureFromSurface(renderer, glyph.image);
                if (!glyph.texture)
                {
                    if (clipped) SDL_SetRenderClipRect(renderer, nullptr);
                    return false;
                }
                const auto c = text->color;
                SDL_SetTextureColorMod(glyph.texture, c.r, c.g, c.b);
                SDL_SetTextureAlphaMod(glyph.texture, c.a);
                rect.w = float(glyph.image->w);
                rect.h = float(glyph.image->h);
                if (!SDL_RenderTexture(renderer, glyph.texture, nullptr, &rect))
                {
                    if (clipped) SDL_SetRenderClipRect(renderer, nullptr);
                    return false;
                }
            }
            else if (const auto* cursor = std::get_if<FloorCursor>(&command.operation))
            {
                if (!cursor->draw(renderer, dst))
                {
                    if (clipped) SDL_SetRenderClipRect(renderer, nullptr);
                    return false;
                }
            }
            else if (const auto* style = std::get_if<ui::PanelDraw>(&command.operation))
            {
                if (!acrylic.draw(renderer, frame, dst, scaled(command.clip, uiX, uiY), *style))
                {
                    if (clipped) SDL_SetRenderClipRect(renderer, nullptr);
                    return false;
                }
            }
            else if (const auto* panel = std::get_if<Rectangle>(&command.operation))
            {
                if (dst.w <= 0 || dst.h <= 0) continue;
                if (!panel->framed)
                {
                    const Uint8 a = Uint8(std::clamp(panel->alpha * 255 / 100, 0, 255));
                    SDL_SetRenderDrawBlendMode(renderer, a == 255 ? SDL_BLENDMODE_NONE : SDL_BLENDMODE_BLEND);
                    SDL_SetRenderDrawColor(renderer, Uint8(panel->inside >> 16 & 255), Uint8(panel->inside >> 8 & 255),
                        Uint8(panel->inside & 255), a);
                    if (!SDL_RenderFillRect(renderer, &rect))
                    {
                        if (clipped) SDL_SetRenderClipRect(renderer, nullptr);
                        return false;
                    }
                    continue;
                }
                const FrameKey key{ dst.w, dst.h, panel->inside, panel->frame, panel->alpha };
                auto it = framePanels.find(key);
                if (it == framePanels.end())
                {
                    if (framePanels.size() >= 32) framePanels.clear();
                    TextureHandle tex;
                    tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, dst.w, dst.h);
                    if (!tex)
                    {
                        if (clipped) SDL_SetRenderClipRect(renderer, nullptr);
                        return false;
                    }
                    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
                    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
                    const size_t count = size_t(dst.w) * dst.h;
                    if (upload.size() < count) upload.resize(count);
                    for (int y = 0; y < dst.h; ++y)
                        for (int x = 0; x < dst.w; ++x)
                            upload[y * dst.w + x]
                                = ink(*panel, command.destination, int(x / sx), int(y / sy)).value_or(0);
                    const SDL_Rect area{ 0, 0, dst.w, dst.h };
                    if (!SDL_UpdateTexture(tex, &area, upload.data(), dst.w * 4))
                    {
                        if (clipped) SDL_SetRenderClipRect(renderer, nullptr);
                        return false;
                    }
                    it = framePanels.emplace(key, std::move(tex)).first;
                }
                if (!SDL_RenderTexture(renderer, it->second, nullptr, &rect))
                {
                    if (clipped) SDL_SetRenderClipRect(renderer, nullptr);
                    return false;
                }
            }
            else if (const auto* color = std::get_if<Uint32>(&command.operation))
            {
                if (dst.w <= 0 || dst.h <= 0) continue;
                SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
                SDL_SetRenderDrawColor(
                    renderer, Uint8(*color >> 16 & 255), Uint8(*color >> 8 & 255), Uint8(*color & 255), 255);
                if (!SDL_RenderFillRect(renderer, &rect))
                {
                    if (clipped) SDL_SetRenderClipRect(renderer, nullptr);
                    return false;
                }
            }
            else if (const auto* draw = std::get_if<Blit>(&command.operation))
            {
                if (draw->source.w <= 0 || draw->source.h <= 0 || dst.w <= 0 || dst.h <= 0) continue;
                if (draw->art)
                {
                    auto* texture = cachedHdTexture(renderer, draw->art);
                    if (!texture)
                    {
                        if (clipped) SDL_SetRenderClipRect(renderer, nullptr);
                        return false;
                    }
                    const auto& area = draw->source;
                    const SDL_FRect src{ float(area.x), float(area.y), float(area.w), float(area.h) };
                    SDL_SetTextureColorMod(texture, draw->modulation.r, draw->modulation.g, draw->modulation.b);
                    SDL_SetTextureAlphaMod(texture, 255);
                    if (!SDL_RenderTexture(renderer, texture, &src, &rect))
                    {
                        if (clipped) SDL_SetRenderClipRect(renderer, nullptr);
                        return false;
                    }
                    continue;
                }
                if (draw->cacheKey)
                {
                    auto* cached = cachedBlitTexture(renderer, *draw);
                    if (!cached)
                    {
                        if (clipped) SDL_SetRenderClipRect(renderer, nullptr);
                        return false;
                    }
                    SDL_SetTextureBlendMode(cached, draw->blend);
                    SDL_SetTextureColorMod(cached, draw->modulation.r, draw->modulation.g, draw->modulation.b);
                    SDL_SetTextureAlphaMod(cached, draw->modulation.a);
                    if (!SDL_RenderTexture(renderer, cached, nullptr, &rect))
                    {
                        if (clipped) SDL_SetRenderClipRect(renderer, nullptr);
                        return false;
                    }
                    continue;
                }
                TextureHandle* tex = nullptr;
                const bool linear = draw->mode == SDL_SCALEMODE_LINEAR;
                if (!ensureScratch(renderer, draw->source.w, draw->source.h, linear, tex))
                {
                    if (clipped) SDL_SetRenderClipRect(renderer, nullptr);
                    return false;
                }
                const SDL_Rect dst0{ 0, 0, draw->source.w, draw->source.h };
                SDL_BlendMode oldBlend;
                SDL_Color oldMod;
                SDL_GetSurfaceBlendMode(draw->image, &oldBlend);
                SDL_GetSurfaceColorMod(draw->image, &oldMod.r, &oldMod.g, &oldMod.b);
                SDL_GetSurfaceAlphaMod(draw->image, &oldMod.a);
                SDL_SetSurfaceBlendMode(draw->image, SDL_BLENDMODE_NONE);
                SDL_SetSurfaceColorMod(draw->image, 255, 255, 255);
                SDL_SetSurfaceAlphaMod(draw->image, 255);
                SDL_SetSurfaceClipRect(spriteScratch, nullptr);
                const bool blitted = SDL_BlitSurface(draw->image, &draw->source, spriteScratch, &dst0);
                SDL_SetSurfaceBlendMode(draw->image, oldBlend);
                SDL_SetSurfaceColorMod(draw->image, oldMod.r, oldMod.g, oldMod.b);
                SDL_SetSurfaceAlphaMod(draw->image, oldMod.a);
                if (!blitted
                    || !uploadAndDrawScratch(
                        renderer, *tex, draw->source.w, draw->source.h, rect, draw->blend, draw->modulation))
                {
                    if (clipped) SDL_SetRenderClipRect(renderer, nullptr);
                    return false;
                }
            }
            else if (const auto* sprite = std::get_if<SpriteDraw>(&command.operation))
            {
                const SDL_Rect clipFrame
                    = command.viewport.x ? SDL_Rect{ 0, 0, command.viewport.x, command.viewport.y } : frame;
                if (!drawSpriteOverlay(renderer, *sprite, clipFrame, sx, sy))
                {
                    if (clipped) SDL_SetRenderClipRect(renderer, nullptr);
                    return false;
                }
            }
            else
            {
                if (clipped) SDL_SetRenderClipRect(renderer, nullptr);
                return false;
            }
        }
        if (clipped) SDL_SetRenderClipRect(renderer, nullptr);
        return true;
    }

    // One small vertex strip over the visible map. Keep the resident
    // page texture untouched, even while the camera moves every frame.
    static bool horizon(SDL_Renderer* renderer, SDL_Color sky, Uint8 opacity = 255)
    {
        if (!sky.a) return true;
        int w, h;
        if (!SDL_GetCurrentRenderOutputSize(renderer, &w, &h)) return false;
        constexpr int bands = 16;
        SDL_Vertex vertices[(bands + 1) * 2]{ };
        int indices[bands * 6];
        for (int i = 0; i <= bands; ++i)
        {
            const float d = 1 - float(i) / bands;
            const SDL_FColor color{ sky.r / 255.f, sky.g / 255.f, sky.b / 255.f,
                sky.a * opacity / (255.f * 255.f) * d * d * (3 - 2 * d) };
            for (int j = 0; j < 2; ++j) vertices[2 * i + j] = { { float(j * w), h * .31f * i / bands }, color, { } };
            if (i < bands)
            {
                const int n = 2 * i;
                const int quad[] = { n, n + 1, n + 2, n + 2, n + 1, n + 3 };
                std::copy_n(quad, 6, indices + 6 * i);
            }
        }
        SDL_BlendMode previous;
        if (!SDL_GetRenderDrawBlendMode(renderer, &previous)
            || !SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND))
            return false;
        const bool ok = SDL_RenderGeometry(renderer, nullptr, vertices, (bands + 1) * 2, indices, bands * 6);
        SDL_SetRenderDrawBlendMode(renderer, previous);
        return ok;
    }

    bool drawPage(SDL_Renderer* renderer)
    {
        if (!SDL_RenderTexture(renderer, pageTexture, &pageView, nullptr)) return false;
        // Match the software pass, where lamp halos precede the moving cave light.
        if (!nightIndices.empty()
            && !SDL_RenderGeometry(renderer, nightTexture, nightVertices.data(), int(nightVertices.size()),
                nightIndices.data(), int(nightIndices.size())))
            return false;
        if (!caveIndices.empty())
        {
            SDL_BlendMode previous;
            if (!SDL_GetRenderDrawBlendMode(renderer, &previous)
                || !SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_ADD))
                return false;
            const bool ok = SDL_RenderGeometry(renderer, nullptr, caveVertices.data(), int(caveVertices.size()),
                caveIndices.data(), int(caveIndices.size()));
            if (!SDL_SetRenderDrawBlendMode(renderer, previous) || !ok) return false;
        }
        return (rainIndices.empty()
                   || SDL_RenderGeometry(renderer, rainTexture, rainVertices.data(), int(rainVertices.size()),
                       rainIndices.data(), int(rainIndices.size())))
            && horizon(renderer, pageSky);
    }

    bool ensureComposed(SDL_Renderer* renderer, int width, int height)
    {
        if (composed && composed->w == width && composed->h == height) return true;
        composed = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, width, height);
        if (!composed) return false;
        SDL_SetTextureBlendMode(composed, SDL_BLENDMODE_NONE);
        SDL_SetTextureScaleMode(composed, SDL_SCALEMODE_LINEAR);
        framePanels.clear();
        return true;
    }

    // Filter a single contiguous image at artwork density. This avoids
    // independently rounded patch edges on fractional-sized displays.
    bool presentPage(SDL_Renderer* renderer, const MapPage& map, int width, int height)
    {
        const auto frame = commands.front().destination;
        const auto full = [&](const SDL_Rect& r)
        {
            return SDL_RectsEqual(&r, &frame);
        };
        if (!full(commands.front().clip)) return false;
        int light = 255;
        auto end = commands.size();
        const FloorCursor* cursor = nullptr;
        const bool hasContacts = battleContacts.light && battleContacts.light->hasFighters();
        if (end > 1 && !hasContacts)
        {
            const auto& overlay = commands.back();
            if (const auto* fade = std::get_if<Rectangle>(&overlay.operation);
                end == 2 && full(overlay.clip) && fade && !fade->framed && !fade->inside && full(overlay.destination))
            {
                light = 255 - fade->alpha * 255 / 100;
                --end;
            }
            else if (const auto* floor = std::get_if<FloorCursor>(&overlay.operation); full(overlay.clip) && floor)
            {
                cursor = floor;
                --end;
            }
        }
        for (size_t i = 1; i < end; ++i)
        {
            const auto& c = commands[i];
            if (std::holds_alternative<Environment*>(c.operation) || std::holds_alternative<MapPage>(c.operation))
                return false;
        }
        if (!streamPage(renderer, map)) return false;
        advanceStaging(renderer);
        SDL_SetTextureColorMod(pageTexture, Uint8(light), Uint8(light), Uint8(light));
        pageSky = map.sky;
        if (light != 255)
        {
            pageSky.r = Uint8(pageSky.r * light / 255);
            pageSky.g = Uint8(pageSky.g * light / 255);
            pageSky.b = Uint8(pageSky.b * light / 255);
        }
        nightIndices.clear();
        if (map.lights)
        {
            if (!ensureLightTexture(renderer, nightTexture, true)) return false;
            map.lights->geometry(map.lightView, width, height, light, nightVertices, nightIndices);
        }
        rainIndices.clear();
        caveIndices.clear();
        if (map.cave.field) map.cave.geometry(width, height, light, caveVertices, caveIndices);
        if (map.rain.terrain)
        {
            if (!rainTexture) rainTexture = RainLayer::createTexture(renderer);
            if (!rainTexture) return false;
            map.rain.geometry(width, height, light, rainVertices, rainIndices);
        }
        if (end > 1 || hasContacts)
        {
            if (!ensureComposed(renderer, width, height)) return false;
            auto* previous = SDL_GetRenderTarget(renderer);
            if (!SDL_SetRenderTarget(renderer, composed)) return false;
            const bool drawn = drawPage(renderer)
                && drawBattleContacts(renderer, map, frame, float(width) / frame.w, float(height) / frame.h)
                && overlays(renderer, end, frame, width, height);
            if (!SDL_SetRenderTarget(renderer, previous) || !drawn
                || !SDL_RenderTexture(renderer, composed, nullptr, nullptr))
                return false;
            last = &composed;
        }
        else
        {
            if (!drawPage(renderer)) return false;
            last = &pageTexture;
        }
        if (!cursor) return true;
        const auto extent = commands.back().viewport;
        const float sx = float(width) / (extent.x ? extent.x : frame.w);
        const float sy = float(height) / (extent.y ? extent.y : frame.h);
        return cursor->draw(renderer, scaled(cursor->bounds, sx, sy));
    }

    // GPU-accelerated path for cached terrain blits (battle targeting cursor
    // and unlit HD maps): upload ground/buildings once per cache revision and
    // render dim, highlights, sprites, and HUD directly on the GPU.
    bool presentBlit(SDL_Renderer* renderer, const Blit& base, int width, int height)
    {
        if ((!base.cacheKey && !base.titleTime) || !base.image || base.source.w <= 0 || base.source.h <= 0)
            return false;
        const SDL_Rect frame{ 0, 0, screen->get()->w, screen->get()->h };
        if (!SDL_RectsEqual(&commands.front().clip, &frame)
            || (!base.titleTime && !SDL_RectsEqual(&commands.front().destination, &frame)))
            return false;
        for (size_t i = 1; i < commands.size(); ++i)
        {
            const auto& c = commands[i];
            if (std::holds_alternative<Environment*>(c.operation) || std::holds_alternative<MapPage>(c.operation))
                return false;
        }
        auto* baseTex = base.titleTime ? cachedHdTexture(renderer, base.art) : cachedBlitTexture(renderer, base);
        if (!baseTex) return false;
        SDL_SetTextureBlendMode(baseTex, SDL_BLENDMODE_NONE);
        SDL_SetTextureColorMod(baseTex, base.modulation.r, base.modulation.g, base.modulation.b);
        SDL_SetTextureAlphaMod(baseTex, base.modulation.a);
        if (!ensureComposed(renderer, width, height)) return false;
        auto* previous = SDL_GetRenderTarget(renderer);
        if (!SDL_SetRenderTarget(renderer, composed)) return false;
        bool drawn;
        if (base.titleTime)
        {
            if (!dragon) dragon = std::make_unique<TitleDragon>();
            const auto dst = scaled(commands.front().destination, float(width) / frame.w, float(height) / frame.h);
            drawn = SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer)
                && dragon->draw(renderer, baseTex, dst, *base.titleTime);
        }
        else
            drawn = SDL_RenderTexture(renderer, baseTex, nullptr, nullptr);
        drawn = drawn && overlays(renderer, commands.size(), frame, width, height);
        if (!SDL_SetRenderTarget(renderer, previous) || !drawn
            || !SDL_RenderTexture(renderer, composed, nullptr, nullptr))
            return false;
        last = &composed;
        return true;
    }

    SDL_Rect bounds() const
    {
        SDL_Rect r;
        SDL_GetSurfaceClipRect(screen->get(), &r);
        return r;
    }

    static SDL_Rect scaled(SDL_Rect r, float sx, float sy)
    {
        int x = std::lround(r.x * sx), y = std::lround(r.y * sy);
        return { x, y, int(std::lround((r.x + r.w) * sx)) - x, int(std::lround((r.y + r.h) * sy)) - y };
    }

    void execute(SDL_Surface* target)
    {
        acrylic.beginFrame();
        const float uiX = float(target->w) / screen->get()->w, uiY = float(target->h) / screen->get()->h;
        float sx = uiX, sy = uiY;
        SDL_Point extent{ };
        for (const auto& command : commands)
        {
            // A frame can contain map tiles, a fade, UI and a map cursor.
            // The clip always belongs to the screen, even for a zoomed map.
            if (extent.x != command.viewport.x || extent.y != command.viewport.y)
            {
                tiles.flush(sx, sy);
                extent = command.viewport;
                sx = extent.x ? float(target->w) / extent.x : uiX;
                sy = extent.y ? float(target->h) / extent.y : uiY;
            }
            SDL_Rect clip = scaled(command.clip, uiX, uiY);
            if (const auto* draw = std::get_if<SpriteDraw>(&command.operation);
                draw && draw->hd.image && !draw->totalPixels && !draw->accent)
            {
                tiles.add(*draw, target, clip, sx, sy);
                continue;
            }
            tiles.flush(sx, sy);
            SDL_Rect dst = scaled(command.destination, sx, sy);
            SDL_SetSurfaceClipRect(target, &clip);
            if (const auto* draw = std::get_if<Blit>(&command.operation))
            {
                if (draw->titleTime) SDL_FillSurfaceRect(target, nullptr, 0xff000000);
                SDL_BlendMode blend;
                SDL_Color modulation;
                SDL_GetSurfaceBlendMode(draw->image, &blend);
                SDL_GetSurfaceColorMod(draw->image, &modulation.r, &modulation.g, &modulation.b);
                SDL_GetSurfaceAlphaMod(draw->image, &modulation.a);
                SDL_SetSurfaceBlendMode(draw->image, draw->blend);
                SDL_SetSurfaceColorMod(draw->image, draw->modulation.r, draw->modulation.g, draw->modulation.b);
                SDL_SetSurfaceAlphaMod(draw->image, draw->modulation.a);
                SDL_BlitSurfaceScaled(draw->image, &draw->source, target, &dst, draw->mode);
                SDL_SetSurfaceBlendMode(draw->image, blend);
                SDL_SetSurfaceColorMod(draw->image, modulation.r, modulation.g, modulation.b);
                SDL_SetSurfaceAlphaMod(draw->image, modulation.a);
            }
            else if (const auto* map = std::get_if<MapPage>(&command.operation))
            {
                SDL_BlitSurfaceScaled(map->page, &map->view, target, &dst, SDL_SCALEMODE_LINEAR);
                if (map->patch && map->source.w > 0 && map->source.h > 0)
                {
                    const auto patch
                        = scaled(map->destination, float(target->w) / map->view.w, float(target->h) / map->view.h);
                    SDL_BlitSurfaceScaled(map->patch, &map->source, target, &patch, SDL_SCALEMODE_LINEAR);
                }
                if (map->lights) map->lights->paint(target, map->lightView);
                if (map->cave.field) map->cave.paint(target);
                if (map->rain.terrain) map->rain.paint(target);
                if (map->sky.a) Environment::paintHorizon(target, map->sky);
                if (battleContacts.light && battleContacts.light->hasFighters())
                {
                    const SDL_Rect box{ 0, 0, target->w, target->h };
                    SDL_Rect clipped;
                    if (SDL_GetRectIntersection(&clip, &box, &clipped))
                        battleContacts.light->paintContacts(
                            target, uiX, uiY, battleContacts.settings, clipped, { 0, 0 });
                }
            }
            else if (const auto* draw = std::get_if<Glyph>(&command.operation))
            {
                auto& image = glyphImage(*draw, sy).image;
                if (image)
                {
                    SDL_SetSurfaceColorMod(image, draw->color.r, draw->color.g, draw->color.b);
                    SDL_SetSurfaceAlphaMod(image, draw->color.a);
                    SDL_BlitSurface(image, nullptr, target, &dst);
                }
            }
            else if (const auto* draw = std::get_if<SpriteDraw>(&command.operation))
            {
                executeSprite(*draw, target, sx, sy);
            }
            else if (auto* effect = std::get_if<Environment*>(&command.operation)) { (*effect)->paint(target, sx, sy); }
            else if (const auto* color = std::get_if<Uint32>(&command.operation))
            {
                SDL_FillSurfaceRect(target, &dst, *color);
            }
            else if (const auto* cursor = std::get_if<FloorCursor>(&command.operation))
            {
                cursor->draw(target, dst, clip);
            }
            else if (const auto* style = std::get_if<ui::PanelDraw>(&command.operation))
            {
                acrylic.draw(target, { 0, 0, screen->get()->w, screen->get()->h }, dst, clip, *style);
            }
            else if (const auto* draw = std::get_if<Rectangle>(&command.operation))
            {
                SDL_Rect region, targetBounds{ 0, 0, target->w, target->h };
                if (!SDL_GetRectIntersection(&dst, &clip, &region)
                    || !SDL_GetRectIntersection(&region, &targetBounds, &region))
                {
                    continue;
                }
                // A black screen fade has no frame geometry. Use the same
                // integer blend as the general path in independent row bands.
                if (!draw->framed && !draw->inside && region.w >= 256 && region.h >= 64)
                {
                    const unsigned keep = 255 - draw->alpha * 255 / 100;
                    if (!keep)
                        SDL_FillSurfaceRect(target, &region, 0xff000000u);
                    else
                        rasterBands(region.h, 32,
                            [&](int first, int last)
                            {
                                for (int y = region.y + first; y < region.y + last; ++y)
                                {
                                    auto* row = reinterpret_cast<Uint32*>(
                                        static_cast<Uint8*>(target->pixels) + y * target->pitch);
                                    for (int x = region.x; x < region.x + region.w; ++x)
                                    {
                                        const Uint32 old = row[x];
                                        Uint32 mixed = 0xff000000u;
                                        for (int shift : { 0, 8, 16 })
                                            mixed |= ((old >> shift & 255) * keep / 255) << shift;
                                        row[x] = mixed;
                                    }
                                }
                            });
                    continue;
                }
                for (int y = region.y; y < region.y + region.h; ++y)
                {
                    auto* row = reinterpret_cast<Uint32*>(static_cast<Uint8*>(target->pixels) + y * target->pitch);
                    for (int x = region.x; x < region.x + region.w; ++x)
                    {
                        int ix = int((x - dst.x) / sx), iy = int((y - dst.y) / sy);
                        const auto sample = ink(*draw, command.destination, ix, iy);
                        if (!sample) continue;
                        const auto color = *sample;
                        const int alpha = int(color >> 24);
                        Uint32 old = row[x], mixed = 0xff000000u;
                        for (int shift : { 0, 8, 16 })
                        {
                            mixed |= (((color >> shift & 255) * alpha + (old >> shift & 255) * (255 - alpha)) / 255)
                                << shift;
                        }
                        row[x] = mixed;
                    }
                }
            }
        }
        tiles.flush(sx, sy);
        SDL_SetSurfaceClipRect(target, nullptr);
        commands.clear();
        stageRequest = { };
        battleContacts = { };
    }
};

Presenter::Presenter() : impl_(std::make_unique<Impl>()) { }

Presenter::~Presenter() = default;

void Presenter::setScaleMode(SDL_ScaleMode mode) { impl_->scaleMode = mode; }

void Presenter::bindTarget(const SurfaceHandle& screen) { impl_->screen = &screen; }

bool Presenter::blitScaled(SDL_Surface* source, const SDL_Rect* sourceRect, SDL_Surface* target,
    const SDL_Rect* targetRect, bool filterArt, uint64_t cacheKey)
{
    if (!source || !target) { return false; }
    if (!impl_->screen || target != impl_->screen->get())
    {
        return SDL_BlitSurfaceScaled(
            source, sourceRect, target, targetRect, filterArt ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
    }
    SDL_Rect src = sourceRect ? *sourceRect : SDL_Rect{ 0, 0, source->w, source->h };
    SDL_Rect dst = targetRect ? *targetRect : SDL_Rect{ 0, 0, src.w, src.h };
    SDL_BlendMode blend;
    SDL_Color mod;
    SDL_GetSurfaceBlendMode(source, &blend);
    SDL_GetSurfaceColorMod(source, &mod.r, &mod.g, &mod.b);
    SDL_GetSurfaceAlphaMod(source, &mod.a);
    impl_->commands.push_back({ dst, impl_->bounds(),
        Impl::Blit{ source, src, blend, mod, filterArt ? SDL_SCALEMODE_LINEAR : impl_->scaleMode, cacheKey } });
    return true;
}

bool Presenter::blit(SDL_Surface* source, const SDL_Rect* sourceRect, SDL_Surface* target, SDL_Rect* targetRect)
{
    if (!source) { return false; }
    SDL_Rect dst{ targetRect ? targetRect->x : 0, targetRect ? targetRect->y : 0,
        sourceRect ? sourceRect->w : source->w, sourceRect ? sourceRect->h : source->h };
    return blitScaled(source, sourceRect, target, &dst);
}

bool Presenter::fill(SDL_Surface* target, const SDL_Rect* rect, Uint32 color)
{
    if (!impl_->screen || target != impl_->screen->get()) { return SDL_FillSurfaceRect(target, rect, color); }
    SDL_Rect dst = rect ? *rect : SDL_Rect{ 0, 0, target->w, target->h };
    impl_->commands.push_back({ dst, impl_->bounds(), color });
    return true;
}

void Presenter::rectangle(SDL_Rect rect, Uint32 inside, Uint32 frame, int alpha, bool framed)
{ impl_->commands.push_back({ rect, impl_->bounds(), Impl::Rectangle{ inside, frame, alpha, framed } }); }

void Presenter::panel(SDL_Rect rect, ui::Panel style, Uint8 edges)
{ impl_->commands.push_back({ rect, impl_->bounds(), ui::PanelDraw{ style, edges } }); }

void Presenter::mapCursor(SDL_Point center, SDL_Point viewport)
{
    FloorCursor cursor(center);
    impl_->commands.push_back({ cursor.bounds, impl_->bounds(), cursor, viewport });
}

void Presenter::picture(const HdSample& art, SDL_Rect rect, Uint32 color)
{
    if (!art.image) return;
    impl_->commands.push_back({ rect, impl_->bounds(),
        Impl::Blit{ art.image.get(), art.source, SDL_BLENDMODE_BLEND,
            { Uint8(color >> 16), Uint8(color >> 8), Uint8(color), 255 }, SDL_SCALEMODE_LINEAR, 0, art.image } });
}

void Presenter::titleCover(const std::shared_ptr<SDL_Surface>& image, SDL_Rect rect, uint64_t timeMs)
{
    impl_->commands.push_back({ rect, impl_->bounds(),
        Impl::Blit{ image.get(), { 0, 0, image->w, image->h }, SDL_BLENDMODE_NONE, { 255, 239, 211, 255 },
            SDL_SCALEMODE_LINEAR, 0, image, timeMs } });
}

void Presenter::environment(Environment& effect, SDL_Point viewport)
{
    if (effect.active()) impl_->commands.push_back({ { }, impl_->bounds(), &effect, viewport });
}

void Presenter::mapPage(SDL_Surface* page, SDL_Rect view, SDL_Surface* patch, SDL_Rect source, SDL_Rect destination,
    uint64_t revision, SDL_Color sky, uint64_t patchRevision, const RainLayer* rain, const NightLights* lights,
    SDL_Rect lightView, const CaveLayer* cave)
{
    const SDL_Rect screen{ 0, 0, impl_->screen->get()->w, impl_->screen->get()->h };
    impl_->commands.push_back({ screen, impl_->bounds(),
        Impl::MapPage{ page, view, patch, source, destination, revision, sky, patchRevision,
            rain ? *rain : RainLayer{ }, lights, lightView, cave ? *cave : CaveLayer{ } } });
}

void Presenter::setBattleContacts(Environment* light, const EnvironmentOptions& settings, int scale)
{ impl_->battleContacts = { light, settings, scale }; }

void Presenter::stageMapPage(SDL_Surface* page, SDL_Rect view, uint64_t revision)
{ impl_->stageRequest = { page, view, revision }; }

bool Presenter::canStagePage(uint64_t revision) const
{ return impl_->gpuActive && (!revision || impl_->stagingFailedRevision != revision); }

bool Presenter::pageStaged(uint64_t revision) const
{ return revision && impl_->stagingRevision == revision && impl_->stagingReady; }

void Presenter::sprite(SpriteDraw draw, SDL_Surface* target, SDL_Point viewport)
{
    if (!impl_->screen || target != impl_->screen->get())
    {
        executeSprite(draw, target);
        return;
    }
    impl_->commands.push_back({ { }, impl_->bounds(), std::move(draw), viewport });
}

void Presenter::glyph(TTF_Font* font, const char* text, int x, int y, SDL_Color color, float size)
{ impl_->commands.push_back({ { x, y, 0, 0 }, impl_->bounds(), Impl::Glyph{ font, text, color, size } }); }

void Presenter::clear(SDL_Surface* target)
{
    if (impl_->screen && target == impl_->screen->get())
    {
        impl_->commands.clear();
        impl_->stageRequest = { };
        impl_->battleContacts = { };
    }
}

void Presenter::shutdown()
{
    impl_->accentTexture.reset();
    impl_->nightTexture.reset();
    impl_->nightIndices.clear();
    impl_->caveIndices.clear();
    impl_->rainTexture.reset();
    impl_->last = nullptr;
    impl_->heldSlot = nullptr;
    impl_->held.reset();
    impl_->commands.clear();
    impl_->clearText();
    impl_->framePanels.clear();
    impl_->acrylic = { };
    impl_->hdTextures.clear();
    impl_->coverageUnsupported = false;
    impl_->tintedHdTextures.clear();
    impl_->indexedTextures.clear();
    impl_->gpuContacts = { };
    for (auto& entry : impl_->cachedBlits) entry = { };
    impl_->spriteScratch.reset();
    impl_->spriteLinear.reset();
    impl_->spriteNearest.reset();
    impl_->texture.reset();
    impl_->pageTexture.reset();
    impl_->stagingTexture.reset();
    impl_->composed.reset();
    impl_->uploadedRevision = 0;
    impl_->uploadedPatchRevision = 0;
    impl_->stagingRevision = 0;
    impl_->stagingFailedRevision = 0;
    impl_->stagingUploaded = { };
    impl_->stagingReady = false;
    impl_->gpuActive = false;
    impl_->stageRequest = { };
    impl_->battleContacts = { };
    impl_->textureLimit = 0;
    std::vector<Uint32>{ }.swap(impl_->upload);
    impl_->output.reset();
}

void Presenter::execute(SDL_Surface* target) { impl_->execute(target); }

size_t Presenter::commandCount() const { return impl_->commands.size(); }

bool Presenter::holdFrame()
{
    // Move ownership of the last submitted texture. This works for both
    // kinds of map, including a room-to-room jump, without GPU readback.
    if (!impl_->last || !*impl_->last || impl_->held) return false;
    // Only a dissolve needs a frozen copy of the atmosphere. During normal travel
    // draw the batch straight over the resident page without a target switch.
    if (impl_->last == &impl_->pageTexture
        && (!impl_->rainIndices.empty() || !impl_->nightIndices.empty() || !impl_->caveIndices.empty()))
    {
        auto* renderer = SDL_GetRendererFromTexture(impl_->pageTexture);
        int w, h;
        if (!renderer || !SDL_GetRenderOutputSize(renderer, &w, &h) || !impl_->ensureComposed(renderer, w, h))
            return false;
        auto* previous = SDL_GetRenderTarget(renderer);
        if (!SDL_SetRenderTarget(renderer, impl_->composed)) return false;
        const bool drawn = impl_->drawPage(renderer);
        if (!SDL_SetRenderTarget(renderer, previous) || !drawn) return false;
        impl_->last = &impl_->composed;
    }
    impl_->heldSlot = impl_->last;
    impl_->heldView = impl_->pageView;
    impl_->heldSky = impl_->pageSky;
    impl_->held = std::move(*impl_->last);
    impl_->last = nullptr;
    impl_->stagingRevision = 0;
    impl_->stagingUploaded = { };
    impl_->stagingReady = false;
    impl_->stageRequest = { };
    SDL_SetTextureBlendMode(impl_->held, SDL_BLENDMODE_BLEND);
    return true;
}

bool Presenter::repeatFrame(SDL_Renderer* renderer)
{
    if (impl_->last == &impl_->pageTexture) return impl_->drawPage(renderer);
    return impl_->last && *impl_->last && SDL_RenderTexture(renderer, *impl_->last, nullptr, nullptr);
}

void Presenter::blendHeldFrame(SDL_Renderer* renderer, Uint8 opacity)
{
    if (!impl_->held || !opacity) return;
    SDL_SetTextureAlphaMod(impl_->held, opacity);
    const auto* view = impl_->heldSlot == &impl_->pageTexture ? &impl_->heldView : nullptr;
    SDL_RenderTexture(renderer, impl_->held, view, nullptr);
    if (view) Impl::horizon(renderer, impl_->heldSky, opacity);
}

void Presenter::releaseFrame()
{
    if (!impl_->held) return;
    // Reuse the old allocation on a return trip, unless the destination
    // already replaced it (for example, two consecutive interiors).
    if (!*impl_->heldSlot)
    {
        SDL_SetTextureAlphaMod(impl_->held, 255);
        SDL_SetTextureBlendMode(impl_->held, SDL_BLENDMODE_NONE);
        *impl_->heldSlot = std::move(impl_->held);
    }
    else
        impl_->held.reset();
    impl_->heldSlot = nullptr;
}

bool Presenter::present(SDL_Renderer* renderer)
{
    if (impl_->commands.empty()) { return false; }
    int w, h;
    if (!SDL_GetRenderOutputSize(renderer, &w, &h) || w <= 0 || h <= 0) { return false; }
    impl_->gpuActive = false;
    if (const auto* map = std::get_if<Impl::MapPage>(&impl_->commands.front().operation);
        map && impl_->presentPage(renderer, *map, w, h))
    {
        impl_->gpuActive = true;
        impl_->commands.clear();
        impl_->battleContacts = { };
        return true;
    }
    if (const auto* base = std::get_if<Impl::Blit>(&impl_->commands.front().operation);
        base && impl_->presentBlit(renderer, *base, w, h))
    {
        impl_->commands.clear();
        impl_->battleContacts = { };
        return true;
    }
    if (!impl_->output || !impl_->texture || impl_->output->w != w || impl_->output->h != h)
    {
        impl_->output = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
        impl_->texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
        if (!impl_->output || !impl_->texture) { return false; }
        SDL_SetTextureBlendMode(impl_->texture, SDL_BLENDMODE_NONE);
        impl_->clearText();
    }
    impl_->execute(impl_->output);
    if (!SDL_UpdateTexture(impl_->texture, nullptr, impl_->output->pixels, impl_->output->pitch)
        || !SDL_RenderTexture(renderer, impl_->texture, nullptr, nullptr))
        return false;
    impl_->last = &impl_->texture;
    return true;
}
}    //namespace kysppc

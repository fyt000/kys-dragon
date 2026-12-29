#include "kys_presenter.h"
#include "kys_bands.h"
#include "kys_environment.h"
#include "kys_gui_resources.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <string>
#include <tuple>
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
    };
    struct Glyph
    {
        TTF_Font* font;
        std::string text;
        SDL_Color color;
    };
    struct Rectangle
    {
        Uint32 inside, frame;
        int alpha;
        bool framed;
    };
    struct World
    {
        SDL_Surface* page;
        SDL_Rect view;
        SDL_Surface* patch;
        SDL_Rect source, destination;
    };
    struct Command
    {
        SDL_Rect destination, clip;
        std::variant<Blit, Glyph, Rectangle, Uint32, SpriteDraw, Environment*, World> operation;
        SDL_Point viewport{}; // Zoomed map extent. Empty uses the UI dimensions.
    };
    std::vector<Command> commands;
    TileBatch tiles;
    std::map<std::pair<TTF_Font*, int>, FontHandle> fonts;
    std::map<std::tuple<TTF_Font*, int, std::string>, ResourceHandle<SDL_Surface, SDL_DestroySurface>> glyphs;
    ResourceHandle<SDL_Surface, SDL_DestroySurface> output;
    TextureHandle texture, worldTexture, cursorTexture;
    TextureHandle held;
    TextureHandle* last = nullptr;
    TextureHandle* heldSlot = nullptr;
    std::weak_ptr<SDL_Surface> cursorPage;

    // Stream one contiguous image at artwork density. The patch is opaque
    // and includes all occluders. Filtering once across this join avoids
    // two independently rounded edges on fractional-sized displays.
    bool presentWorld(SDL_Renderer* renderer, const World& world, int width, int height)
    {
        if (commands.size()>2) return false;
        const SpriteDraw* cursor=nullptr;
        const auto frame=commands.front().destination;
        const auto full=[&](const SDL_Rect& r) { return SDL_RectsEqual(&r,&frame); };
        if (!full(commands.front().clip)) return false;
        int light=255;
        if (commands.size()==2)
        {
            const auto& overlay=commands.back();
            if (!full(overlay.clip)) return false;
            if (const auto* fade=std::get_if<Rectangle>(&overlay.operation);
                fade && !fade->framed && !fade->inside && full(overlay.destination))
                light=255-fade->alpha*255/100;
            else
            {
                cursor=std::get_if<SpriteDraw>(&overlay.operation);
                if (!cursor || !cursor->hd.image || cursor->blocks || cursor->shadow || cursor->alpha!=50 ||
                    cursor->totalPixels || cursor->mixAlpha || cursor->accent || !full(cursor->clip)) return false;
                if (!cursorTexture || cursorPage.lock()!=cursor->hd.image)
                {
                    cursorTexture=SDL_CreateTextureFromSurface(renderer,cursor->hd.image.get());
                    if (!cursorTexture) return false;
                    SDL_SetTextureAlphaMod(cursorTexture,127);
                    SDL_SetTextureBlendMode(cursorTexture,SDL_BLENDMODE_BLEND);
                    SDL_SetTextureScaleMode(cursorTexture,SDL_SCALEMODE_LINEAR);
                    cursorPage=cursor->hd.image;
                }
            }
        }
        const auto& view=world.view;
        const auto& dest=world.destination;
        if (!worldTexture || worldTexture->w!=view.w || worldTexture->h!=view.h)
        {
            worldTexture=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,view.w,view.h);
            if (!worldTexture) return false;
            SDL_SetTextureScaleMode(worldTexture,SDL_SCALEMODE_LINEAR);
            SDL_SetTextureBlendMode(worldTexture,SDL_BLENDMODE_NONE);
        }
        void* pixels;
        int pitch;
        if (!SDL_LockTexture(worldTexture,nullptr,&pixels,&pitch)) return false;
        rasterBands(view.h,64,[&](int first,int end) {
            for (int y=first; y<end; ++y)
            {
                auto* dst=static_cast<uint8_t*>(pixels)+y*pitch;
                const auto* src=static_cast<const uint8_t*>(world.page->pixels)+(view.y+y)*world.page->pitch+view.x*4;
                std::memcpy(dst,src,view.w*4);
                if (y>=dest.y && y<dest.y+dest.h)
                {
                    const auto* patch=static_cast<const uint8_t*>(world.patch->pixels)
                        +(world.source.y+y-dest.y)*world.patch->pitch+world.source.x*4;
                    std::memcpy(dst+dest.x*4,patch,dest.w*4);
                }
            }
        });
        SDL_UnlockTexture(worldTexture);
        SDL_SetTextureColorMod(worldTexture,Uint8(light),Uint8(light),Uint8(light));
        if (!SDL_RenderTexture(renderer,worldTexture,nullptr,nullptr)) return false;
        if (!cursor) return true;
        const auto& h=cursor->hd;
        const auto extent=commands.back().viewport;
        const float sx=float(width)/(extent.x ? extent.x : frame.w);
        const float sy=float(height)/(extent.y ? extent.y : frame.h);
        const SDL_FRect src{float(h.source.x),float(h.source.y),float(h.source.w),float(h.source.h)};
        const SDL_FRect dst{(cursor->x-h.x)*sx,(cursor->y-h.y)*sy,src.w*sx/h.scale,src.h*sy/h.scale};
        return SDL_RenderTexture(renderer,cursorTexture,&src,&dst);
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
        const float uiX = float(target->w) / screen->get()->w, uiY = float(target->h) / screen->get()->h;
        float sx=uiX, sy=uiY;
        SDL_Point extent{};
        for (const auto& command : commands)
        {
            // A frame can contain map tiles, a fade, UI and a world cursor.
            // The clip always belongs to the screen, even for a zoomed map.
            if (extent.x!=command.viewport.x || extent.y!=command.viewport.y)
            {
                tiles.flush(sx,sy);
                extent=command.viewport;
                sx=extent.x ? float(target->w)/extent.x : uiX;
                sy=extent.y ? float(target->h)/extent.y : uiY;
            }
            SDL_Rect clip = scaled(command.clip, uiX, uiY);
            if (const auto* draw=std::get_if<SpriteDraw>(&command.operation);
                draw && draw->hd.image && !draw->totalPixels && !draw->accent)
            {
                tiles.add(*draw,target,clip,sx,sy);
                continue;
            }
            tiles.flush(sx,sy);
            SDL_Rect dst = scaled(command.destination, sx, sy);
            SDL_SetSurfaceClipRect(target, &clip);
            if (const auto* draw = std::get_if<Blit>(&command.operation))
            {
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
            else if (const auto* world = std::get_if<World>(&command.operation))
            {
                // Menus, script overlays and capture surfaces still use the
                // normal physical-resolution presenter and its original UI.
                SDL_BlitSurfaceScaled(world->page,&world->view,target,&dst,SDL_SCALEMODE_LINEAR);
                const auto patch=scaled(world->destination,float(target->w)/world->view.w,float(target->h)/world->view.h);
                SDL_BlitSurfaceScaled(world->patch,&world->source,target,&patch,SDL_SCALEMODE_LINEAR);
            }
            else if (const auto* draw = std::get_if<Glyph>(&command.operation))
            {
                const int size = std::max(1, int(std::lround(TTF_GetFontSize(draw->font) * sy)));
                auto& image = glyphs[{ draw->font, size, draw->text }];
                if (!image)
                {
                    auto& font = fonts[{ draw->font, size }];
                    if (!font)
                    {
                        font = TTF_CopyFont(draw->font);
                        if (!font || !TTF_SetFontSize(font, float(size)))
                        {
                            continue;
                        }
                    }
                    image = TTF_RenderText_Blended(font, draw->text.c_str(), draw->text.size(), { 255, 255, 255, 255 });
                }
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
            else if (auto* effect = std::get_if<Environment*>(&command.operation))
            {
                (*effect)->paint(target, sx, sy);
            }
            else if (const auto* color = std::get_if<Uint32>(&command.operation))
            {
                SDL_FillSurfaceRect(target, &dst, *color);
            }
            else if (const auto* draw = std::get_if<Rectangle>(&command.operation))
            {
                SDL_Rect region, targetBounds{ 0, 0, target->w, target->h };
                if (!SDL_GetRectIntersection(&dst, &clip, &region) || !SDL_GetRectIntersection(&region, &targetBounds, &region))
                {
                    continue;
                }
                // A black screen fade has no frame geometry. Use the same
                // integer blend as the general path in independent row bands.
                if (!draw->framed && !draw->inside && region.w >= 256 && region.h >= 64)
                {
                    const unsigned keep = 255 - draw->alpha * 255 / 100;
                    if (!keep) SDL_FillSurfaceRect(target, &region, 0xff000000u);
                    else rasterBands(region.h, 32, [&](int first, int last) {
                        for (int y = region.y + first; y < region.y + last; ++y)
                        {
                            auto* row = reinterpret_cast<Uint32*>(static_cast<Uint8*>(target->pixels) + y * target->pitch);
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
                        int w = command.destination.w - 1, h = command.destination.h - 1;
                        int l1 = ix + iy, l2 = w - ix + iy, l3 = ix + h - iy, l4 = w - ix + h - iy;
                        if (draw->framed && std::min({ l1, l2, l3, l4 }) < 4)
                        {
                            continue;
                        }
                        Uint32 color = draw->inside;
                        int alpha = draw->alpha * 255 / 100;
                        if (draw->framed && (ix == 0 || iy == 0 || ix == w || iy == h || std::min({ l1, l2, l3, l4 }) == 4))
                        {
                            color = draw->frame;
                            alpha = int(250 - std::abs(double(ix) / std::max(1, w) + double(iy) / std::max(1, h) - 1) * 150);
                        }
                        Uint32 old = row[x], mixed = 0xff000000u;
                        for (int shift : { 0, 8, 16 })
                        {
                            mixed |= (((color >> shift & 255) * alpha + (old >> shift & 255) * (255 - alpha)) / 255) << shift;
                        }
                        row[x] = mixed;
                    }
                }
            }
        }
        tiles.flush(sx,sy);
        SDL_SetSurfaceClipRect(target, nullptr);
        commands.clear();
    }
};
Presenter::Presenter() : impl_(std::make_unique<Impl>()) { }
Presenter::~Presenter() = default;
void Presenter::setScaleMode(SDL_ScaleMode mode) { impl_->scaleMode = mode; }
void Presenter::bindTarget(const SurfaceHandle& screen) { impl_->screen = &screen; }
bool Presenter::blitScaled(SDL_Surface* source, const SDL_Rect* sourceRect, SDL_Surface* target,
                           const SDL_Rect* targetRect, bool filterArt)
{
    if (!source || !target)
    {
        return false;
    }
    if (!impl_->screen || target != impl_->screen->get())
    {
        return SDL_BlitSurfaceScaled(source, sourceRect, target, targetRect, filterArt ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
    }
    SDL_Rect src = sourceRect ? *sourceRect : SDL_Rect{ 0, 0, source->w, source->h };
    SDL_Rect dst = targetRect ? *targetRect : SDL_Rect{ 0, 0, src.w, src.h };
    SDL_BlendMode blend;
    SDL_Color mod;
    SDL_GetSurfaceBlendMode(source, &blend);
    SDL_GetSurfaceColorMod(source, &mod.r, &mod.g, &mod.b);
    SDL_GetSurfaceAlphaMod(source, &mod.a);
    impl_->commands.push_back({ dst, impl_->bounds(), Impl::Blit{ source, src, blend, mod, filterArt ? SDL_SCALEMODE_LINEAR : impl_->scaleMode } });
    return true;
}
bool Presenter::blit(SDL_Surface* source, const SDL_Rect* sourceRect, SDL_Surface* target, SDL_Rect* targetRect)
{
    if (!source)
    {
        return false;
    }
    SDL_Rect dst{ targetRect ? targetRect->x : 0, targetRect ? targetRect->y : 0, sourceRect ? sourceRect->w : source->w, sourceRect ? sourceRect->h : source->h };
    return blitScaled(source, sourceRect, target, &dst);
}
bool Presenter::fill(SDL_Surface* target, const SDL_Rect* rect, Uint32 color)
{
    if (!impl_->screen || target != impl_->screen->get())
    {
        return SDL_FillSurfaceRect(target, rect, color);
    }
    SDL_Rect dst = rect ? *rect : SDL_Rect{ 0, 0, target->w, target->h };
    impl_->commands.push_back({ dst, impl_->bounds(), color });
    return true;
}
void Presenter::rectangle(SDL_Rect rect, Uint32 inside, Uint32 frame, int alpha, bool framed)
{ impl_->commands.push_back({ rect, impl_->bounds(), Impl::Rectangle{ inside, frame, alpha, framed } }); }
void Presenter::environment(Environment& effect, SDL_Point viewport)
{
    if (effect.active()) impl_->commands.push_back({ {}, impl_->bounds(), &effect, viewport });
}
void Presenter::world(SDL_Surface* page, SDL_Rect view, SDL_Surface* patch, SDL_Rect source, SDL_Rect destination)
{
    const SDL_Rect screen{0,0,impl_->screen->get()->w,impl_->screen->get()->h};
    impl_->commands.push_back({screen,impl_->bounds(),Impl::World{page,view,patch,source,destination}});
}
void Presenter::sprite(SpriteDraw draw, SDL_Surface* target, SDL_Point viewport)
{
    if (!impl_->screen || target != impl_->screen->get())
    {
        executeSprite(draw, target);
        return;
    }
    impl_->commands.push_back({ { }, impl_->bounds(), std::move(draw), viewport });
}
void Presenter::glyph(TTF_Font* font, const char* text, int x, int y, SDL_Color color)
{ impl_->commands.push_back({ { x, y, 0, 0 }, impl_->bounds(), Impl::Glyph{ font, text, color } }); }
void Presenter::clear(SDL_Surface* target)
{
    if (impl_->screen && target == impl_->screen->get())
    {
        impl_->commands.clear();
    }
}
void Presenter::shutdown()
{
    impl_->last=nullptr;
    impl_->heldSlot=nullptr;
    impl_->held.reset();
    impl_->commands.clear();
    impl_->glyphs.clear();
    impl_->fonts.clear();
    impl_->texture.reset();
    impl_->worldTexture.reset();
    impl_->cursorTexture.reset();
    impl_->cursorPage.reset();
    impl_->output.reset();
}
void Presenter::execute(SDL_Surface* target) { impl_->execute(target); }
size_t Presenter::commandCount() const { return impl_->commands.size(); }
bool Presenter::holdFrame()
{
    // Move ownership of the last submitted texture. This works for both
    // kinds of map, including a room-to-room jump, without GPU readback.
    if (!impl_->last || !*impl_->last || impl_->held) return false;
    impl_->heldSlot=impl_->last;
    impl_->held=std::move(*impl_->last);
    impl_->last=nullptr;
    SDL_SetTextureBlendMode(impl_->held,SDL_BLENDMODE_BLEND);
    return true;
}
bool Presenter::repeatFrame(SDL_Renderer* renderer)
{
    return impl_->last && *impl_->last && SDL_RenderTexture(renderer,*impl_->last,nullptr,nullptr);
}
void Presenter::blendHeldFrame(SDL_Renderer* renderer, Uint8 opacity)
{
    if (!impl_->held || !opacity) return;
    SDL_SetTextureAlphaMod(impl_->held,opacity);
    SDL_RenderTexture(renderer,impl_->held,nullptr,nullptr);
}
void Presenter::releaseFrame()
{
    if (!impl_->held) return;
    // Reuse the old allocation on a return trip, unless the destination
    // already replaced it (for example, two consecutive interiors).
    if (!*impl_->heldSlot)
    {
        SDL_SetTextureAlphaMod(impl_->held,255);
        SDL_SetTextureBlendMode(impl_->held,SDL_BLENDMODE_NONE);
        *impl_->heldSlot=std::move(impl_->held);
    }
    else impl_->held.reset();
    impl_->heldSlot=nullptr;
}
bool Presenter::present(SDL_Renderer* renderer)
{
    if (impl_->commands.empty())
    {
        return false;
    }
    int w, h;
    if (!SDL_GetRenderOutputSize(renderer, &w, &h) || w <= 0 || h <= 0)
    {
        return false;
    }
    if (const auto* world=std::get_if<Impl::World>(&impl_->commands.front().operation);
        world && impl_->presentWorld(renderer,*world,w,h))
    {
        impl_->last=&impl_->worldTexture;
        impl_->commands.clear();
        return true;
    }
    if (!impl_->output || !impl_->texture || impl_->output->w != w || impl_->output->h != h)
    {
        impl_->output = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
        impl_->texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
        if (!impl_->output || !impl_->texture)
        {
            return false;
        }
        SDL_SetTextureBlendMode(impl_->texture,SDL_BLENDMODE_NONE);
        impl_->glyphs.clear();
        impl_->fonts.clear();
    }
    impl_->execute(impl_->output);
    if (!SDL_UpdateTexture(impl_->texture, nullptr, impl_->output->pixels, impl_->output->pitch)
        || !SDL_RenderTexture(renderer, impl_->texture, nullptr, nullptr)) return false;
    impl_->last=&impl_->texture;
    return true;
}
}    //namespace kysppc

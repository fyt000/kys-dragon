#include "kys_presenter.h"
#include "kys_bands.h"
#include "kys_environment.h"
#include "kys_gui_resources.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <optional>
#include <string>
#include <tuple>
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
    struct MapPage
    {
        SDL_Surface* page;
        SDL_Rect view;
        SDL_Surface* patch;
        SDL_Rect source, destination;
        uint64_t revision;
    };
    struct Command
    {
        SDL_Rect destination, clip;
        std::variant<Blit, Glyph, Rectangle, Uint32, SpriteDraw, Environment*, MapPage> operation;
        SDL_Point viewport{}; // Zoomed map extent. Empty uses the UI dimensions.
    };
    std::vector<Command> commands;
    TileBatch tiles;
    std::map<std::pair<TTF_Font*, int>, FontHandle> fonts;
    struct GlyphImage { SurfaceHandle image; TextureHandle texture; };
    std::map<std::tuple<TTF_Font*, int, std::string>, GlyphImage> glyphs;
    TextureHandle composed, labelTexture;
    ResourceHandle<SDL_Surface, SDL_DestroySurface> output;
    TextureHandle texture, pageTexture, cursorTexture;
    TextureHandle held;
    TextureHandle* last = nullptr;
    TextureHandle* heldSlot = nullptr;
    std::weak_ptr<SDL_Surface> cursorPage;
    uint64_t uploadedRevision{};
    SDL_Rect uploaded{}, previousActor{};
    SDL_Point textureOrigin{};
    int textureLimit{};
    SDL_FRect pageView{}, heldView{};
    std::vector<Uint32> upload;

    // The texture stays in page coordinates. Assemble only the changed
    // rectangle into tightly packed rows (GLES otherwise repacks each
    // pitched update). Restore the old actor from the immutable lit page.
    bool updatePage(const MapPage& map, SDL_Rect area, SDL_Rect actor)
    {
        if (area.w<=0 || area.h<=0) return true;
        // Keep the staging buffer bounded even for a 4x scene. Narrow
        // pan strips and the traveller still fit in a single update.
        const int rows=std::min(area.h,std::max(1,1024*1024/area.w));
        const auto size=size_t(area.w)*rows;
        if (upload.size()<size) upload.resize(size);
        SDL_Rect part{};
        if (!SDL_GetRectIntersection(&actor,&area,&part)) part={};
        for (int first=area.y;first<area.y+area.h;first+=rows)
        {
            const int count=std::min(rows,area.y+area.h-first);
            for (int y=first;y<first+count;++y)
            {
                auto* dst=upload.data()+(y-first)*area.w;
                auto* src=static_cast<const Uint8*>(map.page->pixels)+y*map.page->pitch+area.x*4;
                std::memcpy(dst,src,area.w*4);
                if (y>=part.y && y<part.y+part.h)
                {
                    const auto* patch=static_cast<const Uint8*>(map.patch->pixels)
                        +(map.source.y+y-actor.y)*map.patch->pitch+(map.source.x+part.x-actor.x)*4;
                    std::memcpy(dst+part.x-area.x,patch,part.w*4);
                }
            }
            const SDL_Rect strip{area.x-textureOrigin.x,first-textureOrigin.y,area.w,count};
            if (!SDL_UpdateTexture(pageTexture,&strip,upload.data(),area.w*4)) return false;
        }
        return true;
    }

    bool streamPage(SDL_Renderer* renderer, const MapPage& map)
    {
        const auto& view=map.view;
        const auto& dest=map.destination;
        const SDL_Rect actor{view.x+dest.x,view.y+dest.y,dest.w,dest.h};
        const SDL_Rect page{0,0,map.page->w,map.page->h};
        // One texel of margin for the linear filter on larger displays.
        const SDL_Rect padded{view.x-1,view.y-1,view.w+2,view.h+2};
        SDL_Rect visible,overlap;
        if (!SDL_GetRectIntersection(&padded,&page,&visible)) return false;
        // A 4x page can exceed a 4096-wide texture even though its visible
        // crop fits. Keep an overlapping window. Rebase only at its edges.
        if (!textureLimit)
        {
            const auto props=SDL_GetRendererProperties(renderer);
            textureLimit=int(SDL_GetNumberProperty(props,SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER,4096));
            if (textureLimit<=0) textureLimit=4096;
        }
        const int w=std::min(page.w,textureLimit),h=std::min(page.h,textureLimit);
        if (visible.w>w || visible.h>h) return false;
        if (!pageTexture || pageTexture->w!=w || pageTexture->h!=h)
        {
            uploadedRevision=0;
            textureOrigin={};
            pageTexture=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STATIC,w,h);
            if (!pageTexture) return false;
            SDL_SetTextureScaleMode(pageTexture,SDL_SCALEMODE_LINEAR);
            SDL_SetTextureBlendMode(pageTexture,SDL_BLENDMODE_NONE);
        }
        if (visible.x<textureOrigin.x || visible.x+visible.w>textureOrigin.x+w ||
            visible.y<textureOrigin.y || visible.y+visible.h>textureOrigin.y+h)
        {
            textureOrigin={std::clamp(visible.x-(w-visible.w)/2,0,page.w-w),
                           std::clamp(visible.y-(h-visible.h)/2,0,page.h-h)};
            uploadedRevision=0;
        }
        const auto old=std::exchange(uploadedRevision,0);
        if (old && old==map.revision && SDL_GetRectIntersection(&uploaded,&visible,&overlap))
        {
            // A pan exposes two strips. In the overlap only the old and
            // new traveller footprints can differ, including occluders.
            const int right=overlap.x+overlap.w, bottom=overlap.y+overlap.h;
            SDL_Rect both,dirty;
            SDL_GetRectUnion(&previousActor,&actor,&both);
            if (!updatePage(map,{visible.x,visible.y,visible.w,overlap.y-visible.y},actor) ||
                !updatePage(map,{visible.x,bottom,visible.w,visible.y+visible.h-bottom},actor) ||
                !updatePage(map,{visible.x,overlap.y,overlap.x-visible.x,overlap.h},actor) ||
                !updatePage(map,{right,overlap.y,visible.x+visible.w-right,overlap.h},actor) ||
                (SDL_GetRectIntersection(&both,&overlap,&dirty) && !updatePage(map,dirty,actor))) return false;
        }
        else if (!updatePage(map,visible,actor)) return false;
        uploadedRevision=map.revision;
        uploaded=visible;
        previousActor=actor;
        pageView={float(view.x-textureOrigin.x),float(view.y-textureOrigin.y),float(view.w),float(view.h)};
        return true;
    }

    GlyphImage& glyphImage(const Glyph& draw,float sy)
    {
        const int size=std::max(1,int(std::lround(TTF_GetFontSize(draw.font)*sy)));
        auto& cached=glyphs[{draw.font,size,draw.text}];
        if (!cached.image)
        {
            auto& font=fonts[{draw.font,size}];
            if (!font)
            {
                font=TTF_CopyFont(draw.font);
                if (!font || !TTF_SetFontSize(font,float(size))) return cached;
            }
            cached.image=TTF_RenderText_Blended(font,draw.text.c_str(),draw.text.size(),{255,255,255,255});
        }
        return cached;
    }

    // Shared by the software compositor and the small, unscaled label
    // texture. The frame has clipped corners and a diagonal opacity ramp.
    static std::optional<Uint32> ink(const Rectangle& draw,SDL_Rect rect,int x,int y)
    {
        const int w=rect.w-1, h=rect.h-1;
        const int corner=std::min({x+y,w-x+y,x+h-y,w-x+h-y});
        if (draw.framed && corner<4) return std::nullopt;
        const bool frame=draw.framed && (!x || !y || x==w || y==h || corner==4);
        const auto color=frame ? draw.frame : draw.inside;
        const auto alpha=frame ? int(250-std::abs(double(x)/std::max(1,w)+double(y)/std::max(1,h)-1)*150)
                               : draw.alpha*255/100;
        return (Uint32(alpha)<<24)|(color&0xffffffu);
    }

    bool labels(SDL_Renderer* renderer,size_t end,float sx,float sy)
    {
        for (size_t i=1;i<end;++i)
        {
            const auto& command=commands[i];
            const auto dst=scaled(command.destination,sx,sy);
            SDL_FRect rect{float(dst.x),float(dst.y),float(dst.w),float(dst.h)};
            if (const auto* text=std::get_if<Glyph>(&command.operation))
            {
                auto& glyph=glyphImage(*text,sy);
                if (!glyph.image) continue;
                if (!glyph.texture) glyph.texture=SDL_CreateTextureFromSurface(renderer,glyph.image);
                if (!glyph.texture) return false;
                const auto c=text->color;
                SDL_SetTextureColorMod(glyph.texture,c.r,c.g,c.b);
                SDL_SetTextureAlphaMod(glyph.texture,c.a);
                rect.w=float(glyph.image->w);
                rect.h=float(glyph.image->h);
                if (!SDL_RenderTexture(renderer,glyph.texture,nullptr,&rect)) return false;
            }
            else if (dst.w>0 && dst.h>0)
            {
                const auto& panel=std::get<Rectangle>(command.operation);
                if (!labelTexture || labelTexture->w<dst.w || labelTexture->h<dst.h)
                {
                    // Wide and tall panels can alternate in a single frame.
                    const int w=labelTexture ? std::max(labelTexture->w,dst.w) : dst.w;
                    const int h=labelTexture ? std::max(labelTexture->h,dst.h) : dst.h;
                    labelTexture=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STATIC,w,h);
                    if (!labelTexture) return false;
                    SDL_SetTextureBlendMode(labelTexture,SDL_BLENDMODE_BLEND);
                    SDL_SetTextureScaleMode(labelTexture,SDL_SCALEMODE_NEAREST);
                }
                const size_t count=size_t(dst.w)*dst.h;
                if (upload.size()<count) upload.resize(count);
                for (int y=0;y<dst.h;++y)
                    for (int x=0;x<dst.w;++x)
                        upload[y*dst.w+x]=ink(panel,command.destination,int(x/sx),int(y/sy)).value_or(0);
                const SDL_Rect area{0,0,dst.w,dst.h};
                const SDL_FRect src{0,0,rect.w,rect.h};
                if (!SDL_UpdateTexture(labelTexture,&area,upload.data(),dst.w*4) ||
                    !SDL_RenderTexture(renderer,labelTexture,&src,&rect)) return false;
            }
        }
        return true;
    }

    // Filter a single contiguous image at artwork density. This avoids
    // independently rounded patch edges on fractional-sized displays.
    bool presentPage(SDL_Renderer* renderer, const MapPage& map, int width, int height)
    {
        const auto frame=commands.front().destination;
        const auto full=[&](const SDL_Rect& r) { return SDL_RectsEqual(&r,&frame); };
        if (!full(commands.front().clip)) return false;
        int light=255;
        auto end=commands.size();
        const SpriteDraw* cursor=nullptr;
        if (end>1)
        {
            const auto& overlay=commands.back();
            if (!full(overlay.clip)) return false;
            if (const auto* fade=std::get_if<Rectangle>(&overlay.operation);
                end==2 && fade && !fade->framed && !fade->inside && full(overlay.destination))
            {
                light=255-fade->alpha*255/100;
                --end;
            }
            else if ((cursor=std::get_if<SpriteDraw>(&overlay.operation)))
            {
                if (!cursor->hd.image || cursor->blocks || cursor->shadow || cursor->alpha!=50 ||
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
                --end;
            }
        }
        // Keep the page resident under location captions. Composing them
        // into a target also preserves the complete image for travel fades.
        for (size_t i=1;i<end;++i)
        {
            const auto& c=commands[i];
            if (!full(c.clip) || c.viewport.x || c.viewport.y) return false;
            if (std::holds_alternative<Glyph>(c.operation)) continue;
            const auto* r=std::get_if<Rectangle>(&c.operation);
            if (!r || !r->framed || c.destination.w>frame.w || c.destination.h>frame.h) return false;
        }
        if (!streamPage(renderer,map)) return false;
        SDL_SetTextureColorMod(pageTexture,Uint8(light),Uint8(light),Uint8(light));
        if (end>1)
        {
            if (!composed || composed->w!=width || composed->h!=height)
            {
                composed=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_TARGET,width,height);
                if (!composed) return false;
                SDL_SetTextureBlendMode(composed,SDL_BLENDMODE_NONE);
            }
            auto* previous=SDL_GetRenderTarget(renderer);
            if (!SDL_SetRenderTarget(renderer,composed)) return false;
            const bool drawn=SDL_RenderTexture(renderer,pageTexture,&pageView,nullptr) &&
                             labels(renderer,end,float(width)/frame.w,float(height)/frame.h);
            if (!SDL_SetRenderTarget(renderer,previous) || !drawn ||
                !SDL_RenderTexture(renderer,composed,nullptr,nullptr)) return false;
            last=&composed;
        }
        else
        {
            if (!SDL_RenderTexture(renderer,pageTexture,&pageView,nullptr)) return false;
            last=&pageTexture;
        }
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
            // A frame can contain map tiles, a fade, UI and a map cursor.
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
            else if (const auto* map = std::get_if<MapPage>(&command.operation))
            {
                // Menus, script overlays and capture surfaces still use the
                // normal physical-resolution presenter and its original UI.
                SDL_BlitSurfaceScaled(map->page,&map->view,target,&dst,SDL_SCALEMODE_LINEAR);
                const auto patch=scaled(map->destination,float(target->w)/map->view.w,float(target->h)/map->view.h);
                SDL_BlitSurfaceScaled(map->patch,&map->source,target,&patch,SDL_SCALEMODE_LINEAR);
            }
            else if (const auto* draw = std::get_if<Glyph>(&command.operation))
            {
                auto& image=glyphImage(*draw,sy).image;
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
                        const auto sample=ink(*draw,command.destination,ix,iy);
                        if (!sample) continue;
                        const auto color=*sample;
                        const int alpha=int(color>>24);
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
void Presenter::mapPage(SDL_Surface* page, SDL_Rect view, SDL_Surface* patch, SDL_Rect source, SDL_Rect destination,
                      uint64_t revision)
{
    const SDL_Rect screen{0,0,impl_->screen->get()->w,impl_->screen->get()->h};
    impl_->commands.push_back({screen,impl_->bounds(),Impl::MapPage{page,view,patch,source,destination,revision}});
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
    impl_->pageTexture.reset();
    impl_->labelTexture.reset();
    impl_->composed.reset();
    impl_->uploadedRevision=0;
    impl_->textureLimit=0;
    std::vector<Uint32>{}.swap(impl_->upload);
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
    impl_->heldView=impl_->pageView;
    impl_->held=std::move(*impl_->last);
    impl_->last=nullptr;
    SDL_SetTextureBlendMode(impl_->held,SDL_BLENDMODE_BLEND);
    return true;
}
bool Presenter::repeatFrame(SDL_Renderer* renderer)
{
    const auto* view=impl_->last==&impl_->pageTexture ? &impl_->pageView : nullptr;
    return impl_->last && *impl_->last && SDL_RenderTexture(renderer,*impl_->last,view,nullptr);
}
void Presenter::blendHeldFrame(SDL_Renderer* renderer, Uint8 opacity)
{
    if (!impl_->held || !opacity) return;
    SDL_SetTextureAlphaMod(impl_->held,opacity);
    const auto* view=impl_->heldSlot==&impl_->pageTexture ? &impl_->heldView : nullptr;
    SDL_RenderTexture(renderer,impl_->held,view,nullptr);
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
    if (const auto* map=std::get_if<Impl::MapPage>(&impl_->commands.front().operation);
        map && impl_->presentPage(renderer,*map,w,h))
    {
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

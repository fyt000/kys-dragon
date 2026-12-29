#include "kys_world.h"
#include "kys_bands.h"
#include "kys_content.h"
#include "kys_gui_utils.h"
#include "kys_hd_pack.h"
#include "kys_presenter.h"
#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>
#ifndef __EMSCRIPTEN__
#include <future>
#endif

namespace kysppc
{
namespace
{
constexpr int groundDepth = std::numeric_limits<int>::min();
int actorDepth(int x,int y) { return (x+y)*1024+y; }
}

std::vector<TBuildInfo> worldPlacements(const GameContent& content, const SpriteGroup& sprites,
    int cx, int cy, int width, int height, int actor, bool ground, int marginX, int marginY)
{
    std::vector<TBuildInfo> result, buildings;
    const int across=width/72+3+marginX, rows=height/18+2+marginY;
    // Equal depth keys swap in the original partition. A shorter input
    // can reverse two visible trees. Retain the wide camera's sort keys
    // but omit offscreen ground, decoding and draw calls at closer zooms.
    const int sortAcross=std::max(width,800)/72+3+marginX;
    const int sortRows=std::max(height,450)/18+2+marginY;
    result.reserve((2*rows+16)*(2*across+1));
    for (int sum=-sortRows; sum<=sortRows+15; ++sum)
        for (int i=-sortAcross; i<=sortAcross; ++i)
        {
            const bool visible=sum>=-rows && sum<=rows+15 && std::abs(i)<=across;
            const int x=cx+i+sum/2, y=cy-i+(sum-sum/2);
            if (unsigned(x)>=480 || unsigned(y)>=480)
            {
                if (visible) result.push_back({groundDepth,0,x,y});
                continue;
            }
            if (visible && ground)
            {
                result.push_back({groundDepth,content.earth[x][y]/2,x,y});
                if (content.surface[x][y]>0)
                    result.push_back({groundDepth,content.surface[x][y]/2,x,y});
            }
            const bool player=actor>=0 && x==cx && y==cy;
            const int id=player ? actor : content.building[x][y]/2;
            if (id<=0 || size_t(id)>=sprites.size() || !sprites[id].surface) continue;
            const auto& sprite=sprites[id];
            const int depth=player ? actorDepth(x,y) :
                (x+y-(sprite.surface->w+35)/36-(sprite.anchorY-sprite.surface->h+1)/9)*1024+y;
            buildings.push_back({depth,visible ? id : 0,x,y});
        }
    quickSortB(buildings.data(),0,int(buildings.size())-1);
    for (const auto& building : buildings)
        if (building.b) result.push_back(building);
    return result;
}

#ifndef __EMSCRIPTEN__
namespace
{
// Keep six steps on every side. After two steps, prepare a new page
// one tile farther along the direction of travel. The remaining four
// steps cover both a relight already in flight and a new terrain pass.
constexpr int padX=108, padY=54;
struct Layout
{
    int x{}, y{};
    SDL_Rect bounds;
    std::vector<HdDraw> draws;
    bool contains(SDL_Rect r, int x=0, int y=0) const
    {
        return r.x>=bounds.x+x && r.y>=bounds.y+y &&
               r.x+r.w<=bounds.x+bounds.w-x && r.y+r.h<=bounds.y+bounds.h-y;
    }
};

std::shared_ptr<const Layout> collect(const GameContent& content, const SpriteGroup& sprites,
    HdPack& art, int cx, int cy, int width, int height)
{
    auto page=std::make_shared<Layout>();
    page->x=cx;
    page->y=cy;
    auto& b=page->bounds;
    b.w=width+padX*2;
    b.h=height+padY*2;
    b.x=(cy-cx)*18-b.w/2;
    b.y=(cx+cy)*9-b.h/2;
    const auto list=worldPlacements(content,sprites,cx,cy,width,height,-1,true,3+padX/36,3+padY/9);
    page->draws.reserve(list.size());
    for (const auto& [depth,id,x,y] : list)
    {
        if (size_t(id)>=sprites.size()) continue;
        const auto& sprite=sprites[id];
        HdDraw d;
        d.sprite=&sprite;
        d.x=(y-x)*18;
        d.y=(x+y)*9;
        d.depth=depth;
        const auto* rec=sprite.hd;
        if (rec && rec->width && rec->height && depth==groundDepth)
        {
            // Include mixed material banks, bridges and overhanging rocks.
            const int w=rec->width/rec->scale, h=rec->height/rec->scale;
            if (d.x-rec->x-h>b.x+b.w || d.x-rec->x+w+h<b.x ||
                d.y-rec->y>b.y+b.h || d.y-rec->y+3*h<b.y) continue;
        }
        d.hd=art.sample(sprite,x,y,true);
        if (!d.hd.image)
        {
            if (!sprite.surface || (sprite.surface->format==SDL_PIXELFORMAT_INDEX8 &&
                sprite.surface->w<=1 && sprite.surface->h<=1)) continue;
            // A mod with palette-backed art needs the synchronous palette path.
            return {};
        }
        page->draws.push_back(std::move(d));
    }
    return page;
}

void allocate(SurfaceHandle& surface,int w,int h)
{
    if (surface && surface->w==w && surface->h==h) return;
    surface=SDL_CreateSurface(w,h,SDL_PIXELFORMAT_ARGB8888);
    if (!surface) throw std::runtime_error(SDL_GetError());
    SDL_SetSurfaceBlendMode(surface,SDL_BLENDMODE_NONE);
}

struct Raster
{
    Environment light;
    TileBatch batch;
    SurfaceHandle surface;

    // Rasterize exactly the same ordered stamps for the static terrain and
    // the cropped patch around the moving actor (including its reflection).
    void build(const Layout& page, SDL_Rect area, int scale, const EnvironmentOptions& settings,
               const HdDraw* actor=nullptr)
    {
        allocate(surface,area.w*scale,area.h*scale);
        SDL_FillSurfaceRect(surface,nullptr,0);
        const SDL_Rect clip{0,0,surface->w,surface->h};
        light.beginWorldArea(area,settings);
        const auto stamp=[&](HdDraw d) {
            d.x-=area.x;
            d.y-=area.y;
            d.clip={0,0,area.w,area.h};
            batch.add(d,surface,clip,float(scale),float(scale));
            light.place(d);
        };
        bool inserted=false;
        for (const auto& tile : page.draws)
        {
            if (actor)
            {
                if (!inserted && tile.depth>actor->depth)
                {
                    stamp(*actor);
                    inserted=true;
                }
                const auto& h=tile.hd;
                const int left=tile.x-h.x, top=tile.y-h.y;
                const int w=h.source.w/h.scale, height=h.source.h/h.scale;
                const int halo=tile.depth==groundDepth ? 8 : std::max(height,80);
                if (left-halo>area.x+area.w || left+w+halo<area.x ||
                    top-halo>area.y+area.h || top+height+2*halo<area.y) continue;
            }
            stamp(tile);
        }
        if (actor && !inserted) stamp(*actor);
        batch.flush(float(scale),float(scale));
        light.endWorld();
    }
};

struct Frame
{
    std::shared_ptr<const Layout> page;
    SDL_Rect view{};
    EnvironmentOptions settings;
    Weather weather{};
    SurfaceHandle pixels;
};
}

struct WorldScroll::Impl
{
    Raster background, patch;
    std::shared_ptr<const Layout> prepared;
    Frame front, next;
    int scale;
    uint64_t submitted{};
    std::future<void> pending;

    Impl(const Environment& kit, int scale) : scale(scale)
    {
        background.light.shareKit(kit);
        patch.light.shareKit(kit);
    }

    // The single in-flight job owns the back buffer. It never touches the
    // front frame, the game, the SDL renderer/window, or the HD file cache.
    void bake()
    {
        const auto& page=*next.page;
        if (prepared!=next.page || !background.light.reusableWorld(next.settings))
        {
            background.build(page,page.bounds,scale,next.settings);
            prepared=next.page;
        }
        auto* src=background.surface.get();
        allocate(next.pixels,src->w,src->h);
        rasterBands(src->h,48,[&](int first,int last) {
            for (int y=first; y<last; ++y)
                std::memcpy(static_cast<uint8_t*>(next.pixels->pixels)+y*next.pixels->pitch,
                            static_cast<const uint8_t*>(src->pixels)+y*src->pitch,src->w*4);
        });
        next.weather=background.light.shadeWorld(next.pixels,scale,next.view,page.bounds,next.settings);
    }

    void receive(SDL_Rect view)
    {
        pending.get();
        // Reversing can take the camera back outside a predicted page.
        // Keep the current one if the newly finished page would clip it.
        if (next.page->contains(view)) std::swap(front,next);
    }

    bool prepare(const GameContent& content, const SpriteGroup& sprites, HdPack& art,
                 const EnvironmentOptions& settings, SDL_Rect view, int cx, int cy)
    {
        const auto now=SDL_GetTicks();
        if (pending.valid() && (pending.wait_for(std::chrono::seconds(0))==std::future_status::ready ||
            !front.page->contains(view))) receive(view);
        if (pending.valid()) return true;
        const bool visible=front.page && front.page->contains(view);
        const bool preload=!visible || !front.page->contains(view,padX*2/3,padY*2/3);
        if (!preload && (settings.fixedTime || now-submitted<32)) return true;
        if (visible && preload)
        {
            const int dx=cx-front.page->x, dy=cy-front.page->y;
            if (std::abs(dx)>std::abs(dy)) cx=std::clamp(cx+(dx<0 ? -1 : 1),0,479);
            else if (dy) cy=std::clamp(cy+(dy<0 ? -1 : 1),0,479);
        }
        next.page=preload ? collect(content,sprites,art,cx,cy,view.w,view.h) : front.page;
        if (!next.page) return false;
        next.view=view;
        next.settings=settings;
        next.settings.fixedTime=settings.fixedTime.value_or(now);
        // The texture can sit frozen throughout a scene visit and a
        // dissolve. Resume its waves one tick later instead of jumping
        // ahead by the whole absence. Keep daylight and fixed captures
        // independent of this presentation-only pause.
        if (visible && !settings.fixedTime)
        {
            const auto& last=front.settings;
            const auto elapsed=now-submitted;
            next.settings.motionTime=last.motionTime.value_or(*last.fixedTime)+(elapsed>=150 ? 33 : elapsed);
        }
        submitted=now;
        if (!visible)
        {
            bake();
            std::swap(front,next);
        }
        else pending=std::async(std::launch::async,[this] {
            BackgroundRaster budget;
            bake();
        });
        return true;
    }

    bool draw(Presenter& presenter, SDL_Rect view, HdDraw actor)
    {
        // Keep the complete patch on the same lighting clock as the page.
        // The guard provides the coast metric, shadows and reflected taps
        // outside the part actually copied to the screen.
        const auto& h=actor.hd;
        const int w=h.source.w/h.scale, height=h.source.h/h.scale;
        const int rx=std::max(std::abs(h.x),std::abs(w-h.x))+height+8;
        const int ry=std::max(std::abs(h.y),std::abs(2*height-h.y))+8;
        // The texture upload copies whole rows, including the reflection.
        // A custom pivot must never address pixels outside a close view.
        if (rx>view.w/2 || ry>view.h/2) return false;
        // Open water uses up to 119 material samples of shoreline distance
        // with a |dx| + 2|dy| metric at two samples per logical pixel.
        constexpr int guardX=64, guardY=32;
        const SDL_Rect area{actor.x-rx-guardX,actor.y-ry-guardY,2*(rx+guardX),2*(ry+guardY)};
        auto settings=front.settings;
        settings.weather=front.weather;
        patch.build(*front.page,area,scale,settings,&actor);
        const SDL_Rect clip{guardX*scale,guardY*scale,2*rx*scale,2*ry*scale};
        SDL_SetSurfaceClipRect(patch.surface,&clip);
        const auto& b=front.page->bounds;
        patch.light.shadeWorld(patch.surface,scale,front.view,b,settings);
        SDL_SetSurfaceClipRect(patch.surface,nullptr);
        const SDL_Rect src{(view.x-b.x)*scale,(view.y-b.y)*scale,view.w*scale,view.h*scale};
        const SDL_Rect dst{(view.w/2-rx)*scale,(view.h/2-ry)*scale,clip.w,clip.h};
        presenter.world(front.pixels,src,patch.surface,clip,dst);
        return true;
    }
};
#else
struct WorldScroll::Impl {};
#endif

WorldScroll::WorldScroll() = default;
WorldScroll::~WorldScroll() = default;
void WorldScroll::reset() { impl.reset(); }
Weather WorldScroll::weather() const
{
#ifndef __EMSCRIPTEN__
    if (impl && impl->front.page) return impl->front.weather;
#endif
    return Weather::Auto;
}

bool WorldScroll::draw(const GameContent& content, const SpriteGroup& sprites, HdPack& art,
                       const Environment& environment, const EnvironmentOptions& settings,
                       Presenter& presenter, int cx, int cy, int actor, TPosition shift, int width, int height, int scale)
{
#ifndef __EMSCRIPTEN__
    if (!environment.active() || size_t(actor)>=sprites.size() || unsigned(cx)>=480 || unsigned(cy)>=480 ||
        content.building[cx][cy]>0 || width<512 || height<288) return false;
    HdDraw player;
    player.sprite=&sprites[actor];
    player.hd=art.sample(*player.sprite,cx,cy,true);
    if (!player.hd.image || player.hd.source.w/player.hd.scale>80 || player.hd.source.h/player.hd.scale>60 ||
        player.hd.x < -16 || player.hd.x>80 || player.hd.y < -16 || player.hd.y>80) return false;
    player.x=(cy-cx)*18-shift.x;
    player.y=(cx+cy)*9-shift.y;
    player.depth=actorDepth(cx,cy);
    const SDL_Rect view{player.x-width/2,player.y-height/2,width,height};
    // An outstanding page may still cover a narrower view, but its
    // lighting, weather and prefetch margins belong to the old camera.
    if (!impl || impl->scale!=scale || impl->front.view.w!=width || impl->front.view.h!=height)
        impl=std::make_unique<Impl>(environment,scale);
    if (!impl->prepare(content,sprites,art,settings,view,cx,cy)) return false;
    return impl->draw(presenter,view,std::move(player));
#else
    return false;
#endif
}
} // namespace kysppc

// Self-contained fixture for the native optional biome layer. No game archives.
#include "kys_environment.h"
#include "kys_hd_pack.h"
#include "kys_presenter.h"
#include "kys_world.h"
#include "kys_content.h"
#include <SDL3_image/SDL_image.h>
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace kysppc;
namespace fs = std::filesystem;

namespace
{
void require(bool value, const char* message)
{
    if (!value) throw std::runtime_error(message);
}
template<class Function>
void rejects(Function test)
{
    try { test(); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error("Invalid biome input was accepted");
}

using Image = std::shared_ptr<SDL_Surface>;
Image image(int w, int h, uint32_t color)
{
    Image s(SDL_CreateSurface(w,h,SDL_PIXELFORMAT_ARGB8888),SDL_DestroySurface);
    require(s && SDL_FillSurfaceRect(s.get(),nullptr,color), "Surface allocation");
    return s;
}
uint32_t& pixel(SDL_Surface* surface, int x, int y)
{
    auto* bytes=static_cast<uint8_t*>(surface->pixels);
    return reinterpret_cast<uint32_t*>(bytes+y*surface->pitch)[x];
}
std::vector<uint32_t> pixels(SDL_Surface* surface)
{
    std::vector<uint32_t> result;
    for (int y=0; y<surface->h; ++y)
        result.insert(result.end(),&pixel(surface,0,y),&pixel(surface,0,y)+surface->w);
    return result;
}

struct Kit
{
    const fs::path root=fs::temp_directory_path()/("dragon-weather-"+std::to_string(SDL_GetPerformanceCounter()));
    EnvironmentOptions options;
    std::string manifest;
    void save(const std::string& name, const Image& src)
    {
        require(IMG_SavePNG(src.get(),(root/(name+".png")).string().c_str()),"Writing synthetic texture");
    }
    void write(const std::string& body) { std::ofstream(root/"biome.json")<<body; }
    void mask(bool valid=true)
    {
        auto src=image(2048,2,0xff050505u);
        for (int i=0; i<16; ++i) pixel(src.get(),i,1)=0xff000000u+0x010101u*i;
        if (!valid) pixel(src.get(),5,1)=0xff040404u;
        save("masks",src);
    }
    Kit()
    {
        require(fs::create_directory(root),"Creating temporary biome fixture");
        options.directory=root.string();
        options.fixedTime=1300;
        mask();
        save("rims",image(1152,432,0xff918478));
        save("lotus",image(1120,784,0xff559544));
        auto relief=image(2048,40,0xff000000);
        for (int y=0; y<40; ++y)
            for (int x=0; x<60; ++x)
                pixel(relief.get(),x,y)=x<20 ? 0xff00ff00 : x<40 ? 0xff800000 : 0xff0000ff;
        save("relief",relief);
        for (const char* name : {"meadow","dunes","powder","waves","canopy","cloud","glints","mist",
                                 "ridges","frost","foam","puddles","accents"})
            save(name,image(512,512,0xff758193));
        std::string codes="0";
        for (int i=1; i<=255; ++i)
        {
            if (((i&16) && (i&5)) || ((i&32) && (i&9)) ||
                ((i&64) && (i&6)) || ((i&128) && (i&10))) continue;
            codes+=","+std::to_string(i);
        }
        const std::string records=R"([{"id":1,"kind":4,"source":1,"pond":true},
            {"id":2,"kind":12,"source":2},{"id":3,"kind":7,"source":3},
            {"id":4,"kind":1,"source":4},{"id":5,"kind":11,"source":5,"aquatic":true},
            {"id":6,"kind":9,"source":6},{"id":7,"kind":3,"source":7}])";
        const std::string world=records.substr(0,records.size()-1)+R"(,
            {"id":8,"kind":11,"source":8,"relief":[0,0,60,40]},
            {"id":9,"kind":11,"source":9,"settlement":true,"lights":[[10,5]]},
            {"id":12,"kind":14,"source":12,"bridge":true},
            {"id":13,"kind":14,"source":13},
            {"id":14,"kind":11,"source":14,"dune":true},
            {"id":15,"kind":11,"source":15,"flat":true}])";
        const std::string scene=records.substr(0,records.size()-1)+R"(,
            {"id":10,"kind":11,"source":10,"radius":30,"power":118},
            {"id":11,"kind":11,"source":11,"radius":30,"sconce":true},
            {"id":0,"kind":0,"source":0},{"id":16,"kind":8,"source":16},
            {"id":17,"kind":8,"source":17},{"id":18,"kind":7,"source":18},
            {"id":19,"kind":8,"source":19},
            {"id":20,"kind":9,"source":20,"window":true},
            {"id":21,"kind":9,"source":21,"window":true}])";
        manifest=R"({"version":1,"tile":[36,18],"lotusPivot":[19,25],"materials":["none","grass","sand",
          "snow","water","soil","paving","floor","cave","wall","tree","object","person","rock","road","lily"],
          "rims":[)"+codes+R"(],"world":)"+world+R"(,"scene":)"+scene+"}";
        write(manifest);
    }
    ~Kit()
    {
        std::error_code ec;
        fs::remove_all(root,ec);
    }
};

struct Picture
{
    HdRecord record;
    CachedSprite sprite;
    SpriteDraw draw;
    Picture(int id, int x, int y, int w, int h, uint32_t color=0xff5e6f42)
    {
        record.id=id;
        record.source=id;
        record.x=record.y=0;
        record.width=w*2;
        record.height=h*2;
        record.scale=2;
        sprite.hd=&record;
        draw.sprite=&sprite;
        draw.hd={image(w*2,h*2,color),nullptr,{0,0,w*2,h*2},0,0,2};
        draw.clip={0,0,80,45};
        draw.x=x;
        draw.y=y;
    }
};

constexpr uint32_t base=0xff3a617e;
std::vector<uint32_t> paint(Environment& env, const SDL_Rect* clip=nullptr)
{
    auto out=image(160,90,base);
    SDL_SetSurfaceClipRect(out.get(),clip);
    env.paint(out.get(),2,2);
    return pixels(out.get());
}

void parser()
{
    EnvironmentOptions options;
    std::string args[]={"--biomes","folder","--light","cycle","--weather","rain","--no-details",
                        "--no-reflections","--at-ms","0"};
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(a.data());
    for (int i=0; i<int(argv.size()); ++i)
        require(options.parse(i,int(argv.size()),argv.data()),"Recognize environment arguments");
    options.validate();
    require(options.fixedTime==0 && !options.details && !options.reflections &&
        options.light==Sunlight::Cycle && options.weather==Weather::Rain,"Parse all options");
    options.directory.clear();
    rejects([&] { options.validate(); });
    for (std::string input : {"-1","4.2","86400001",""})
    {
        int i=0;
        std::array<char*,2> bad{args[8].data(),input.data()};
        rejects([&] { options.parse(i,2,bad.data()); });
    }
    int i=0;
    rejects([&] { options.parse(i,1,argv.data()); });
}

void discovery(const Kit& kit)
{
    EnvironmentOptions options;
    const auto game=kit.root.string();
    options.discover(game,true);
    require(options.directory.empty() && !options.battles(),"A game without a kit must still load");
    const auto installed=kit.root/"biomes";
    fs::create_directory(installed);
    std::ofstream(installed/"biome.json")<<kit.manifest;
    options.discover(game,false);
    require(options.directory.empty(),"Classic and missing base packs must bypass a staged kit");
    options.discover(game,true);
    require(options.battles() && fs::path(options.directory)==installed,"Installed kit covers battles");
    options.battleLighting=false;
    require(!options.battles(),"Battle opt-out");
    options=kit.options;
    options.discover(game,true);
    require(options.directory==game && options.battles(),"Explicit kit takes priority");
    rejects([&]{ options.discover(game,false); });
    options={};
    options.enabled=false;
    options.discover(game,true);
    require(options.directory.empty(),"Plain HD must bypass a staged kit");
}

void invalidKits(Kit& kit)
{
    Environment env;
    for (auto [before,after] : std::array<std::pair<std::string,std::string>,18>{{
            {"36,18","32,16"}, {"0,1,2","0,1,1"}, {"0,1,2","0,17,2"},
            {R"("id":2)",R"("id":1)"}, {R"("kind":12)",R"("kind":16)"},
            {R"("kind":12)",R"("kind":12,"mask":[0,1,4,1])"},
            {"0,0,60,40","1990,0,60,40"},{"0,0,60,40","0,1,60,40"},
            {"0,0,60,40","0,0,0,40"},{"[[10,5]]","[[10,513]]"},
            {R"("power":118)",R"("power":256)"},{R"("sconce":true)",R"("sconce":true,"lantern":1)"},
            {R"("bridge":true)",R"("flat":true)"},{R"("flat":true)",R"("bridge":true)"},
            {R"("dune":true)",R"("iceBank":true)"},{R"("sconce":true)",R"("dune":true)"},
            {"[[10,5]]","[]"},{R"("settlement":true)",R"("settlement":false)"}}})
    {
        auto changed=kit.manifest;
        changed.replace(changed.find(before),before.size(),after);
        kit.write(changed);
        rejects([&] { env.open(kit.options); });
    }
    kit.write(kit.manifest);
    kit.mask(false);
    rejects([&] { env.open(kit.options); });
    kit.mask();
}

void reflectionsAndTime(Kit& kit)
{
    Environment env;
    auto options=kit.options;
    options.details=false;
    env.open(options);
    Picture lake(1,0,0,80,45), actor(2,25,8,25,15,0xffc93321), grass(4,34,22,7,22);
    env.beginScene(80,45,0,0);
    for (auto* pic : {&lake,&actor,&grass}) env.place(pic->draw);
    env.beginView(0,0);
    auto wet=paint(env);
    require(wet==paint(env),"A fixed clock must reproduce every pixel");
    options.reflections=false;
    env.setOptions(options);
    auto dry=paint(env);
    int changes=0;
    for (int i=0; i<int(wet.size()); ++i)
    {
        if (wet[i]==dry[i]) continue;
        ++changes;
        int x=i%160, y=i/160;
        // A ripple can displace a reflected foot sideways onto adjoining
        // water. Test the exact occupied rectangles at the final draw order.
        const bool onActor=x>=50 && x<100 && y>=16 && y<46;
        const bool onGrass=x>=68 && x<82 && y>=44 && y<88;
        require(!onActor && !onGrass && y>=45,"Mirror escaped the water or overwrote grass");
    }
    require(changes>200,"Actor must appear in the water");
    SDL_Rect clip{12,7,52,40};
    const auto clipped=paint(env,&clip);
    for (int i=0; i<int(dry.size()); ++i)
    {
        const int x=i%160, y=i/160;
        const bool inside=x>=12 && x<64 && y>=7 && y<47;
        require(clipped[i]==(inside ? dry[i] : base),"Effect escaped the presenter clip");
    }
    options.weather=Weather::Rain;
    env.setOptions(options);
    const auto rain=paint(env);
    options.fixedTime=1510;
    env.setOptions(options);
    require(paint(env)!=rain,"Rain must move");
    options.enabled=false;
    env.setOptions(options);
    require(paint(env)==std::vector<uint32_t>(160*90,base),"Switching the layer off changes no pixels");
}

void scrollingWater(Kit& kit)
{
    auto waves=image(512,512,base);
    for (int y=0; y<512; ++y)
        for (int x=0; x<512; ++x)
            pixel(waves.get(),x,y)=0xff000000u+((x*13+y*19)%144+65)*256;
    kit.save("waves",waves);
    auto options=kit.options;
    options.weather=Weather::Clear;
    options.light=Sunlight::Night;
    Environment page, patch;
    page.open(options);
    patch.shareKit(page);
    const SDL_Rect canvas{-112,290,144,94}, view{-80,315,80,45}, area{-71,320,50,30};
    Picture sea(1,0,0,144,94);
    auto paintArea=[&](Environment& env,SDL_Rect bounds) {
        env.beginWorldArea(bounds,options);
        sea.draw.x=canvas.x-bounds.x;
        sea.draw.y=canvas.y-bounds.y;
        env.place(sea.draw);
        env.endWorld();
        auto out=image(bounds.w*2,bounds.h*2,base);
        require(env.shadeWorld(out.get(),2,view,canvas,options)==options.weather,"Explicit world weather");
        return pixels(out.get());
    };
    const auto original=paintArea(page,canvas);
    auto comparePatch=[&] {
        const auto full=paintArea(page,canvas), part=paintArea(patch,area);
        for (int y=0; y<area.h*2; ++y)
            for (int x=0; x<area.w*2; ++x)
                require(part[y*area.w*2+x]==full[(y+2*(area.y-canvas.y))*canvas.w*2+x+2*(area.x-canvas.x)],
                        "A cropped water pass must have the same waves and moon path as its background");
        return full;
    };
    require(comparePatch()==original,"Frozen clock reproduces the world scroll");
    const auto waveTime=options.fixedTime;
    options.fixedTime=3100;
    require(comparePatch()!=original,"Water must move even with clear weather and a stationary camera");
    options.motionTime=waveTime;
    require(comparePatch()==original,"A paused map must resume at its visible wave phase");
    options.motionTime.reset();
    require(page.reusableWorld(options),"The same terrain can be relit without loading more art");
    options.light=Sunlight::Day;
    require(!page.reusableWorld(options),"Changing the sun bearing invalidates the shadow layout");
    kit.save("waves",image(512,512,0xff758193));
}

void worldDepthTies()
{
    auto content=std::make_unique<GameContent>();
    SpriteGroup sprites(5);
    for (int id=1; id<=4; ++id)
    {
        sprites[id].surface=SDL_CreateSurface(id*36,18,SDL_PIXELFORMAT_ARGB8888);
        sprites[id].anchorY=17;
    }
    // These two objects have the same depth. The distant marker changes
    // their partition order even when the camera cannot see its pixels.
    content->building[88][88]=2;
    content->building[101][100]=4;
    content->building[102][100]=6;
    for (int width : {800,640,512})
    {
        const auto draws=worldPlacements(*content,sprites,100,100,width,width*9/16,4,false);
        const size_t start=width==800 ? 1 : 0;
        require(draws.size()==start+3 && draws[start].b==2 && draws[start+1].b==3 && draws[start+2].b==4,
                "Culling must preserve the original depth tie order");
    }
}

void worldTravel(Kit& kit)
{
#ifndef __EMSCRIPTEN__
    std::ofstream(kit.root/"pack.json")<<R"({"version":1,"logicalTile":[36,18],"banks":{"world":3}})";
    fs::create_directories(kit.root/"art"/"travel");
    HdPack art;
    art.open("",kit.root.string());
    Picture sea(1,0,0,36,18,base), person(2,0,0,20,32,0xffdc2929), wall(6,0,0,4,36,0xff1e52df);
    SpriteGroup sprites(3);
    auto make=[&](int slot,Picture& p,int x,int y) {
        auto& s=sprites[slot];
        s.hd=&p.record;
        s.anchorX=p.record.x=x;
        s.anchorY=p.record.y=y;
        s.surface=SDL_CreateSurface(p.record.width/2,p.record.height/2,SDL_PIXELFORMAT_ARGB8888);
        const auto name="art/travel/"+std::to_string(slot);
        p.record.image=name+".png";
        kit.save(name,p.draw.hd.image);
    };
    make(0,sea,18,9);
    make(1,person,10,30);
    make(2,wall,2,36);
    auto content=std::make_unique<GameContent>();
    content->building[101][101]=4;
    auto settings=kit.options;
    settings.weather=Weather::Clear;
    Environment env;
    env.open(settings);
    Presenter presenter;
    SurfaceHandle screen;
    screen=SDL_CreateSurface(512,320,SDL_PIXELFORMAT_ARGB8888);
    presenter.bindTarget(screen);
    WorldScroll scroll;
    auto draw=[&](int x,int y,TPosition shift) {
        auto surface=image(1024,640,0);
        require(scroll.draw(*content,sprites,art,env,settings,presenter,x,y,1,shift,512,320,2),"Padded map render");
        presenter.execute(surface.get());
        return surface;
    };
    auto first=draw(100,100,{});
    require(scroll.weather()==Weather::Clear,"Weather is available from the displayed frame");
    // Blue foreground covers the middle of the red traveller, whose
    // shoulder is still visible. Replay the entire map for a pixel oracle.
    auto full=image(1024,640,0);
    env.beginWorld(512,320,100,100,1);
    for (const auto& tile : worldPlacements(*content,sprites,100,100,512,320,1,true))
    {
        SpriteDraw d;
        d.sprite=&sprites[tile.b];
        d.hd=art.sample(*d.sprite,tile.x,tile.y,true);
        d.x=256+(tile.y-tile.x)*18;
        d.y=160+(tile.x+tile.y-200)*9;
        d.clip={0,0,512,320};
        env.place(d);
        executeSprite(d,full.get(),2,2);
    }
    env.endWorld();
    env.paint(full.get(),2,2);
    require(pixels(first.get())==pixels(full.get()),"Cached actor, wall, shadow, and shore must match a full redraw");
    auto red=[](uint32_t c) { return (c>>16 & 255)>(c&255); };
    require(red(pixel(first.get(),500,300)) && !red(pixel(first.get(),512,300)),"Foreground depth at the traveller");
    auto mid=draw(100,101,{9,5});
    require(red(pixel(mid.get(),512,300)),"The wall must move away from the centered traveller");
    draw(100,104,{}); // Schedule another page while the old one still covers the viewport.
    auto reverse=draw(100,96,{});
    auto returned=draw(100,100,{});
    require(pixels(returned.get())==pixels(first.get()),"Returning across a pending page must restore the full scene");
    auto changeView=[&](int w,int h) {
        auto frame=image(2*w,2*h,0);
        require(scroll.draw(*content,sprites,art,env,settings,presenter,100,100,1,{},w,h,2),
                "Keep the fast renderer at every world zoom");
        presenter.execute(frame.get());
        return frame;
    };
    auto wide=changeView(800,450);
    auto close=changeView(512,288);
    for (int y=0; y<close->h; ++y)
        for (int x=0; x<close->w; ++x)
            require(pixel(close.get(),x,y)==pixel(wide.get(),x+288,y+162),
                    "Zoom must preserve map-space texture, occlusion and pivot");
    require(pixels(draw(100,100,{}).get())==pixels(first.get()),"Restore the old camera after zooming");
    scroll.reset();
    auto reference=draw(100,96,{});
    require(pixels(reference.get())==pixels(reverse.get()),"A direction reversal cannot reveal a clipped page");
    draw(100,100,{});
    draw(80,90,{});   // A jump must never display the pending page.
    scroll.reset();
    sprites[0].hd=nullptr;
    require(!scroll.draw(*content,sprites,art,env,settings,presenter,100,100,1,{},512,320,2),
            "A missing replacement must use the ordinary fallback renderer");
#endif
}

void ownership(Kit& kit)
{
    Environment env;
    auto options=kit.options;
    env.open(options);
    Picture lake(1,0,0,80,45), stale(3,4,6,14,9), wall(6,28,8,20,20), player(2,28,8,20,20);
    stale.record.source=77;
    CachedSprite fallback;
    fallback.surface=SDL_CreateSurface(2,2,SDL_PIXELFORMAT_INDEX8);
    fallback.coverage={1,0,0,1};
    SpriteDraw legacy;
    legacy.sprite=&fallback;
    legacy.x=legacy.y=1;
    env.beginScene(80,45,0,0);
    env.place(lake.draw);
    env.place(stale.draw);
    env.place(legacy);
    env.place(wall.draw);
    env.beginView(0,0);
    auto terrain=paint(env);
    require(terrain[16*160+10]==base,"Stale source must shield underlying water");
    require(terrain[4*160+4]==base && terrain[4*160+6]!=base,"Preserve original indexed coverage");
    std::vector<int16_t> blocks(160*90,0);
    for (int x=52; x<76; ++x) std::fill_n(blocks.data()+90*x,90,120);
    const auto original=blocks;
    auto& draw=player.draw;
    draw.blocks=blocks.data();
    draw.blockScale=2;
    draw.blockWidth=160;
    draw.blockHeight=90;
    draw.depth=100;
    draw.alpha=100;
    env.player(draw);
    auto standing=paint(env);
    require(standing[34*160+60]==terrain[34*160+60],"An occluded player displaced the wall");
    require(standing[34*160+88]!=terrain[34*160+88],"Wall tint leaked onto a visible player");
    require(blocks==original,"Environment mutated the scene block map");
    require(terrain==paint(env),"Moving actor left a persistent mark");
    // A changed day angle invalidates cached shadows. A new weather clock
    // alone must not change the original placements.
    options.light=Sunlight::Cycle;
    options.fixedTime=120000;
    env.setOptions(options);
    require(!env.hasScene(),"Shadow projection must follow the daylight cycle");
}

void detailsAndWorld(Kit& kit)
{
    auto options=kit.options;
    Environment env;
    env.open(options);
    Picture lake(1,0,0,80,45), plant(5,30,20,8,7), snow(7,0,0,80,45);
    SpriteGroup sprites(2);
    sprites[1].hd=&lake.record;
    int16_t tiles[6][64][64]{};
    tiles[0][4][8]=2;
    env.layout(tiles,sprites);
    env.beginScene(80,45,0,0);
    env.place(lake.draw);
    auto replacement=env.place(plant.draw,4,8,1);
    require(replacement.image && replacement.source.x==640 && replacement.source.y==112,"Wrong lotus arrangement");
    require(!env.place(plant.draw,4,9,1).image,"A dry tile unexpectedly grew a lotus");
    require(!env.place(plant.draw,4,8,-1).image,"An elevated event was replaced");
    options.details=false;
    env.setOptions(options);
    env.beginScene(80,45,0,0);
    require(!env.place(plant.draw,4,8,1).image,"Disabling details must restore the original plant");
    env.beginView(0,0);
    env.beginWorld(80,45,13,14,2501);
    require(env.collectingWorld(),"World must replace the scene");
    env.place(snow.draw);
    env.endWorld();
    require(env.weather()==Weather::Snow,"Snow cover must drive automatic weather");
    paint(env);
    env.beginWorld(80,45,13,14,2501);
    require(!env.collectingWorld() && env.worldBackdrop(160,90),"Warm viewport cache miss");
    require(!env.worldBackdrop(320,180),"Cached frame must have the correct output dimensions");
    env.beginWorld(80,45,13,14,2502);
    require(env.collectingWorld() && !env.worldBackdrop(160,90),"Actor change must invalidate the backdrop");
    env.place(snow.draw);
    env.endWorld();
    env.beginWorld(80,45,13,15,2502);
    require(env.collectingWorld(),"Camera movement must invalidate the backdrop");
}

void toggleCachedLotus(Kit& kit)
{
    // No replanning of placements or camera move between the three draws.
    std::ofstream(kit.root/"pack.json")<<R"({"version":1,"logicalTile":[36,18],"banks":{"scene":2}})";
    fs::create_directories(kit.root/"art"/"fixture");
    Picture pond(1,0,0,36,18), plant(5,0,0,8,7);
    plant.record.image="art/fixture/plant.png";
    kit.save("art/fixture/plant",plant.draw.hd.image);
    HdPack hd;
    hd.open("",kit.root.string());
    Environment env;
    env.open(kit.options);
    SpriteGroup sprites(2);
    sprites[1].hd=&pond.record;
    int16_t tiles[6][64][64]{};
    tiles[0][0][0]=2;
    env.layout(tiles,sprites);
    HdMapCache cache;
    cache.configure(80,45,160);
    cache.begin(false);
    cache.add({&plant.sprite,0,0,42,false,true,1});
    cache.finish();
    auto ground=image(cache.width*2,cache.height*2,base);
    std::vector<int16_t> blocks(ground->w*ground->h);
    std::array<uint8_t,768> palette{};
    auto render=[&](Environment* layer) {
        cache.render(hd,ground.get(),nullptr,blocks.data(),palette.data(),{-40,-22,80,45},0,0,layer);
        return pixels(ground.get());
    };
    auto original=render(nullptr);
    const auto depth=blocks;
    require(std::count(depth.begin(),depth.end(),42)==16*14,"Original footprint for test plant");
    require(render(&env)!=original && blocks==depth,"Lotus must change color but preserve original depth");
    auto options=kit.options;
    options.enabled=false;
    env.setOptions(options);
    require(render(nullptr)==original && blocks==depth,"Disabling the kit must restore every cached pixel");
    options.enabled=true;
    options.details=false;
    env.setOptions(options);
    require(render(&env)==original && blocks==depth,"Disabling artwork must restore the original plant");
}

void worldRelief(Kit& kit)
{
    Environment env;
    auto options=kit.options;
    options.light=Sunlight::Night;
    options.details=false;
    options.weather=Weather::Clear;
    env.open(options);
    Picture grass(4,0,0,80,45,base), feature(8,20,10,30,20), village(9,20,10,30,20);
    auto render=[&](Picture& pic) {
        env.invalidate();
        env.beginWorld(80,45,13,14,2501);
        env.place(grass.draw);
        env.place(pic.draw);
        env.endWorld();
        return paint(env);
    };
    const auto first=render(feature);
    require(first==render(feature),"Relief must be repeatable on a cold draw");
    require(first[32*160+65]!=first[32*160+50],"Raised edge and ground must respond differently");
    require(first[32*160+85]!=first[32*160+65],"Water in a landmark has its own light response");
    const auto lit=render(village);
    const auto center=lit[31*160+61];
    require(((center>>16)&255)>200 && ((center>>8)&255)>100,"Pivot-relative windows must emit amber light");
    feature.record.width+=2;
    require(render(feature)[32*160+65]==base,"Mismatched relief must protect the visible replacement");
}

void bridgeShadow(Kit& kit)
{
    Environment env;
    auto options=kit.options;
    options.details=false;
    options.weather=Weather::Clear;
    env.open(options);
    Picture river(1,0,0,80,45), deck(12,6,14,55,6), road(13,6,14,55,6), bank(4,45,0,35,45);
    auto render=[&](Picture& surface) {
        env.invalidate();
        env.beginWorld(80,45,13,14,2501);
        for (auto* p : {&river,&surface,&bank}) env.place(p->draw);
        env.endWorld();
        return paint(env);
    };
    const auto crossing=render(deck), plain=render(road);
    int changes=0;
    for (int i=0; i<int(crossing.size()); ++i)
    {
        if (crossing[i]==plain[i]) continue;
        const int x=i%160, y=i/160;
        require(x<90 && y>=40 && y<52,"Bridge shadow reached its deck, the bank or distant water");
        ++changes;
    }
    require(changes>100,"The bridge must shade water below its planks");
}

void wallLighting(Kit& kit)
{
    Environment env;
    auto options=kit.options;
    options.light=Sunlight::Night;
    env.open(options);
    Picture left(6,0,0,40,45), right(6,40,0,40,45), rack(10,38,22,1,1), torch(11,38,22,1,1);
    auto render=[&](Picture* light) {
        env.beginScene(80,45,0,0);
        env.place(left.draw);
        if (light) env.place(light->draw);
        env.place(right.draw);
        env.beginView(0,0);
        return paint(env);
    };
    const auto dark=render(nullptr), candles=render(&rack), mounted=render(&torch);
    const int behind=44*160+72, front=44*160+88;
    require(candles[behind]!=dark[behind],"Candle rack must cast on the wall behind it");
    require(candles[front]==dark[front],"An opaque foreground wall must block an interior flame");
    require(mounted[front]!=dark[front],"Mounted torch must illuminate adjoining wall pieces");
}

void interiors(Kit& kit)
{
    Environment env;
    auto options=kit.options;
    const auto path=kit.root/"interiors.json";
    auto manifest=[&](std::string_view list) {
        std::ofstream(path)<<R"({"version":1,"scene":[)"<<list<<"]}";
    };
    manifest(R"({"id":3,"source":3,"finish":"stone"})");
    rejects([&] { env.open(options); });
    kit.save("embers",image(512,512,0xff962023));
    for (const auto* name : {"slate","ochre","crag"}) kit.save(name,image(512,512,0xff454d56));
    for (std::string_view bad : {
            R"({"id":16,"source":15,"finish":"slate"})",
            R"({"id":16,"source":16,"finish":"stone"})",
            R"({"id":16,"source":16,"finish":"unknown"})",
            R"({"id":16,"source":16,"finish":"hotRock"})",
            R"({"id":20,"source":20,"finish":"paper","slope":0})",
            R"({"id":6,"source":6,"finish":"paper","slope":1})",
            R"({"id":3,"source":3,"finish":"wood"},{"id":3,"source":3,"finish":"carpet"})"})
    {
        manifest(bad);
        rejects([&] { env.open(options); });
    }
    manifest(R"({"id":3,"source":3,"finish":"stone"},
                {"id":16,"source":16,"finish":"slate"},
                {"id":17,"source":17,"finish":"slateFace"},
                {"id":18,"source":18,"finish":"hearth"},
                {"id":19,"source":19,"finish":"ochre"},
                {"id":20,"source":20,"finish":"paper","slope":1},
                {"id":21,"source":21,"finish":"paper","slope":-1})");
    env.open(options);
    Picture zero(0,0,0,1,1), room(3,0,0,80,45), slate(16,0,0,88,45), face(17,40,0,40,45),
            rug(18,0,0,40,45), amber(19,0,0,80,45), left(20,40,10,1,1), right(21,40,10,1,1),
            black(17,45,0,6,45,0xff000000), partition(6,0,0,1,1);
    SpriteGroup sprites(22);
    for (auto* p : {&zero,&room,&slate,&face,&rug,&amber,&left,&right,&partition})
        sprites[p->record.id].hd=&p->record;
    int16_t tiles[6][64][64]{};
    tiles[0][1][1]=32;
    tiles[0][2][1]=tiles[0][2][2]=36;
    tiles[1][0][1]=34;
    auto render=[&](int layer=0,bool battle=false) {
        env.layout(tiles,sprites,battle);
        env.beginScene(80,45,0,0);
        env.place(rug.draw,2,1,layer);
        env.place(face.draw,0,1,1);
        env.place(black.draw,0,1,1);
        env.beginView(0,0);
        return paint(env);
    };
    const auto hot=render();
    const int center=160*45+40, rim=160*45+85;
    require(hot==paint(env),"Static clock and occlusion must be deterministic");
    require(hot==render(0,true),"A matching WMP record must reuse the SMP treatment");
    require(hot[center]!=render(-1)[center],"An event cannot become a thermal patch");
    require(hot[160*45+94]==base,"A black ceiling must not catch thermal light");
    tiles[0][2][3]=6;
    const auto carpet=render();
    require(hot[center]!=carpet[center] && hot[rim]!=carpet[rim],"Mixed edge must disable heat on the entire patch");
    tiles[0][2][3]=0;
    tiles[4][2][1]=4;
    require(render()[center]==carpet[center],"An elevated floor cannot become hot rock");
    require(render(0,true)==hot,"WMP must never read the SMP height layer");
    tiles[4][2][1]=0;
    slate.record.source=25;
    require(render()[center]==carpet[center],"A stale slate record must not start a fire");
    slate.record.source=16;
    options.fixedTime=700;
    env.setOptions(options);
    require(render()!=hot,"The crust and its spill must respond to presentation time");
    options.details=false;
    options.fixedTime=kit.options.fixedTime;
    env.setOptions(options);
    require(render()[center]==carpet[center],"Details off must restore the original floor");

    // A square of open cave centered at (32,32) projects to (0,569).
    // The original map stays fixed as the cached viewport is translated.
    for (auto& layer : tiles)
        for (auto& line : layer) std::fill_n(line,64,0);
    for (int i=29; i<=35; ++i)
        for (int j=29; j<=35; ++j) tiles[0][i][j]=32;
    auto chamber=[&](bool exposed,int dx,bool divider=false) {
        tiles[1][28][32]=exposed ? 34 : 12;
        env.layout(tiles,sprites);
        env.beginScene(80+dx,45,-40-dx,547);
        // The uniform floor fills both cache sizes. Exposing an empty
        // strip on the left would introduce an unrelated contact shadow.
        black.draw.x=dx+45;
        require(!env.place(slate.draw,32,32,0).image,"A real cave floor must survive void clipping");
        env.place(black.draw,32,32,1);
        Picture ceiling(17,0,12,88,3,0xff000000);
        if (divider) env.place(ceiling.draw,32,32,1);
        env.beginView(dx,0);
        return paint(env);
    };
    const auto closed=chamber(false,0), open=chamber(true,0);
    require(open!=closed,"A natural cave opening must light the chamber");
    require(open==chamber(true,8),"A cache translation must not move a cave opening");
    for (int y=0; y<90; ++y)
        for (int x=90; x<102; ++x)
            require(open[y*160+x]==base,"A shaft must not touch the black part of a cliff");
    const auto divided=chamber(true,0,true), dark=chamber(false,0,true);
    require(std::equal(divided.begin(),divided.begin()+160*24,dark.begin()),
            "A hidden shaft must not reappear in a passage beyond the ceiling");
    require(divided!=dark,"A ceiling beyond the opening must leave the local light intact");
    options.details=true;
    env.setOptions(options);
    require(chamber(true,0)==chamber(true,8),"Texture and motes must stay anchored to the chamber");

    for (auto& line : tiles[0]) std::fill_n(line,64,6);
    auto project=[&](Picture& panel,bool blocked) {
        tiles[1][1][1]=int16_t(panel.record.id*2);
        tiles[1][2][1]=tiles[1][1][2]=blocked ? 12 : 0;
        env.layout(tiles,sprites);
        env.beginScene(80,45,-40,8);
        env.place(room.draw,1,1,0);
        env.place(panel.draw,1,1,1);
        env.beginView(0,0);
        return paint(env);
    };
    for (auto* panel : {&left,&right})
    {
        const auto open=project(*panel,false), closed=project(*panel,true);
        int changes=0;
        for (int n=0; n<int(open.size()); ++n)
            if (open[n]!=closed[n])
            {
                require(panel==&left ? n%160<94 : n%160>=66,"Window cast through the wrong wall plane");
                ++changes;
            }
        require(changes>100,"A partition must block the beam from a registered window");
    }
}
}

int main()
{
    try
    {
        parser();
        Kit kit;
        discovery(kit);
        invalidKits(kit);
        reflectionsAndTime(kit);
        scrollingWater(kit);
        worldDepthTies();
        worldTravel(kit);
        ownership(kit);
        detailsAndWorld(kit);
        toggleCachedLotus(kit);
        worldRelief(kit);
        bridgeShadow(kit);
        wallLighting(kit);
        interiors(kit);
        return 0;
    }
    catch (const std::exception& e)
    {
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}

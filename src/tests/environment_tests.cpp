// Self-contained fixture for the native optional biome layer. No game archives.
#include "kys_environment.h"
#include "kys_hd_pack.h"
#include "kys_presenter.h"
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
            {"id":11,"kind":11,"source":11,"radius":30,"sconce":true}])";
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
}

int main()
{
    try
    {
        parser();
        Kit kit;
        invalidKits(kit);
        reflectionsAndTime(kit);
        ownership(kit);
        detailsAndWorld(kit);
        toggleCachedLotus(kit);
        worldRelief(kit);
        bridgeShadow(kit);
        wallLighting(kit);
        return 0;
    }
    catch (const std::exception& e)
    {
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}

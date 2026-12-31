// Self-contained fixture for the native optional biome layer. No game archives.
#include "kys_environment.h"
#include "kys_hd_pack.h"
#include "kys_interiors.h"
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

template <class Function> void rejects(Function test)
{
    try
    {
        test();
    } catch (const std::runtime_error&) { return; }
    throw std::runtime_error("Invalid biome input was accepted");
}

using Image = std::shared_ptr<SDL_Surface>;

Image image(int w, int h, uint32_t color)
{
    Image s(SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888), SDL_DestroySurface);
    require(s && SDL_FillSurfaceRect(s.get(), nullptr, color), "Surface allocation");
    return s;
}

uint32_t& pixel(SDL_Surface* surface, int x, int y)
{
    auto* bytes = static_cast<uint8_t*>(surface->pixels);
    return reinterpret_cast<uint32_t*>(bytes + y * surface->pitch)[x];
}

std::vector<uint32_t> pixels(SDL_Surface* surface)
{
    std::vector<uint32_t> result;
    for (int y = 0; y < surface->h; ++y)
        result.insert(result.end(), &pixel(surface, 0, y), &pixel(surface, 0, y) + surface->w);
    return result;
}

struct Kit
{
    const fs::path root = fs::temp_directory_path() / ("dragon-weather-" + std::to_string(SDL_GetPerformanceCounter()));
    EnvironmentOptions options;
    std::string manifest;

    void save(const std::string& name, const Image& src)
    { require(IMG_SavePNG(src.get(), (root / (name + ".png")).string().c_str()), "Writing synthetic texture"); }

    void write(const std::string& body) { std::ofstream(root / "biome.json") << body; }

    void surfaces(std::string_view scene, std::string_view world = { })
    {
        std::ofstream(root / "surfaces.json")
            << R"({"version":1,"density":2,"scene":[)" << scene << R"(],"world":[)" << world << "]}";
    }

    void mask(bool valid = true)
    {
        auto src = image(2048, 2, 0xff050505u);
        for (int i = 0; i < 16; ++i) pixel(src.get(), i, 1) = 0xff000000u + 0x010101u * i;
        if (!valid) pixel(src.get(), 5, 1) = 0xff040404u;
        save("masks", src);
    }

    Kit()
    {
        require(fs::create_directory(root), "Creating temporary biome fixture");
        options.directory = root.string();
        // Weather and terrain comparisons need a fixed shadow direction as time advances.
        options.light = Sunlight::Golden;
        options.fixedTime = 1300;
        mask();
        save("rims", image(1152, 432, 0xff918478));
        save("lotus", image(1120, 784, 0xff559544));
        auto relief = image(2048, 40, 0xff000000);
        for (int y = 0; y < 40; ++y)
            for (int x = 0; x < 60; ++x)
                pixel(relief.get(), x, y) = x < 20 ? 0xff00ff00 : x < 40 ? 0xff800000 : 0xff0000ff;
        save("relief", relief);
        for (const char* name : { "meadow", "dunes", "powder", "waves", "canopy", "cloud", "glints", "mist", "ridges",
                 "frost", "foam", "puddles", "accents" })
            save(name, image(512, 512, 0xff758193));
        std::string codes = "0";
        for (int i = 1; i <= 255; ++i)
        {
            if (((i & 16) && (i & 5)) || ((i & 32) && (i & 9)) || ((i & 64) && (i & 6)) || ((i & 128) && (i & 10)))
                continue;
            codes += "," + std::to_string(i);
        }
        const std::string records = R"([{"id":1,"kind":4,"source":1,"pond":true},
            {"id":2,"kind":12,"source":2},{"id":3,"kind":7,"source":3},
            {"id":4,"kind":1,"source":4},{"id":5,"kind":11,"source":5,"aquatic":true},
            {"id":22,"kind":2,"source":22},{"id":23,"kind":4,"source":23},
            {"id":6,"kind":9,"source":6},{"id":7,"kind":3,"source":7}])";
        const std::string world = records.substr(0, records.size() - 1) + R"(,
            {"id":0,"kind":4,"source":0},
            {"id":25,"kind":10,"source":25},
            {"id":8,"kind":11,"source":8,"relief":[0,0,60,40]},
            {"id":9,"kind":11,"source":9,"settlement":true,"lights":[[10,5]]},
            {"id":12,"kind":14,"source":12,"bridge":true},
            {"id":13,"kind":14,"source":13},
            {"id":14,"kind":11,"source":14,"dune":true},
            {"id":15,"kind":11,"source":15,"flat":true}])";
        const std::string scene = records.substr(0, records.size() - 1) + R"(,
            {"id":10,"kind":11,"source":10,"radius":30,"power":118},
            {"id":11,"kind":11,"source":11,"radius":30,"sconce":true},
            {"id":0,"kind":0,"source":0},{"id":16,"kind":8,"source":16},
            {"id":17,"kind":8,"source":17},{"id":18,"kind":7,"source":18},
            {"id":19,"kind":8,"source":19},
            {"id":25,"kind":10,"source":25},
            {"id":26,"kind":6,"source":26},{"id":27,"kind":5,"source":27},
            {"id":20,"kind":9,"source":20,"window":true},
            {"id":21,"kind":9,"source":21,"window":true}])";
        manifest = R"({"version":1,"tile":[36,18],"lotusPivot":[19,25],"materials":["none","grass","sand",
          "snow","water","soil","paving","floor","cave","wall","tree","object","person","rock","road","lily"],
          "rims":[)"
            + codes + R"(],"world":)" + world + R"(,"scene":)" + scene + "}";
        write(manifest);
    }

    ~Kit()
    {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
};

struct Picture
{
    HdRecord record;
    CachedSprite sprite;
    SpriteDraw draw;

    Picture(int id, int x, int y, int w, int h, uint32_t color = 0xff5e6f42)
    {
        record.id = id;
        record.source = id;
        record.x = record.y = 0;
        record.width = w * 2;
        record.height = h * 2;
        record.scale = 2;
        sprite.hd = &record;
        draw.sprite = &sprite;
        draw.hd = { image(w * 2, h * 2, color), nullptr, { 0, 0, w * 2, h * 2 }, 0, 0, 2 };
        draw.clip = { 0, 0, 80, 45 };
        draw.x = x;
        draw.y = y;
    }
};

constexpr uint32_t base = 0xff3a617e;

std::vector<uint32_t> paint(Environment& env, const SDL_Rect* clip = nullptr)
{
    auto out = image(160, 90, base);
    SDL_SetSurfaceClipRect(out.get(), clip);
    env.paint(out.get(), 2, 2);
    return pixels(out.get());
}

void parser()
{
    EnvironmentOptions options;
    std::string args[] = { "--biomes", "folder", "--light", "cycle", "--weather", "rain", "--no-details",
        "--no-reflections", "--at-ms", "0" };
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(a.data());
    EnvironmentOptions standalone;
    standalone.validate();
    int at = 2;
    require(standalone.parse(at, int(argv.size()), argv.data()), "Parse an explicit day/night cycle");
    rejects(
        [&]
        {
            standalone.validate();
        });
    for (int i = 0; i < int(argv.size()); ++i)
        require(options.parse(i, int(argv.size()), argv.data()), "Recognize environment arguments");
    options.validate();
    require(options.fixedTime == 0 && !options.details && !options.reflections && options.light == Sunlight::Cycle
            && options.weather == Weather::Rain,
        "Parse all options");
    std::string storm = "storm";
    std::array<char*, 2> flags{ args[4].data(), storm.data() };
    int index = 0;
    require(options.parse(index, 2, flags.data()) && options.weather == Weather::Storm
            && weatherName(options.weather) == "storm",
        "Storm must round-trip through CLI and capture metadata");
    options.directory.clear();
    rejects(
        [&]
        {
            options.validate();
        });
    for (std::string input : { "-1", "4.2", "86400001", "" })
    {
        int i = 0;
        std::array<char*, 2> bad{ args[8].data(), input.data() };
        rejects(
            [&]
            {
                options.parse(i, 2, bad.data());
            });
    }
    int i = 0;
    rejects(
        [&]
        {
            options.parse(i, 1, argv.data());
        });
}

void discovery(const Kit& kit)
{
    EnvironmentOptions options;
    require(options.light == Sunlight::Cycle, "Start with the day/night cycle");
    const auto game = kit.root.string();
    options.discover(game, true);
    require(options.directory.empty() && !options.battles(), "A game without a kit must still load");
    const auto installed = kit.root / "biomes";
    fs::create_directory(installed);
    std::ofstream(installed / "biome.json") << kit.manifest;
    options.discover(game, false);
    require(options.directory.empty(), "Classic and missing base packs must bypass a staged kit");
    options.discover(game, true);
    require(options.battles() && fs::path(options.directory) == installed, "Installed kit covers battles");
    options.battleLighting = false;
    require(!options.battles(), "Battle opt-out");
    options = kit.options;
    options.discover(game, true);
    require(options.directory == game && options.battles(), "Explicit kit takes priority");
    rejects(
        [&]
        {
            options.discover(game, false);
        });
    options = { };
    options.enabled = false;
    options.discover(game, true);
    require(options.directory.empty(), "Plain HD must bypass a staged kit");
}

void invalidKits(Kit& kit)
{
    Environment env;
    for (auto [before, after] :
        std::array<std::pair<std::string, std::string>, 18>{ { { "36,18", "32,16" }, { "0,1,2", "0,1,1" },
            { "0,1,2", "0,17,2" }, { R"("id":2)", R"("id":1)" }, { R"("kind":12)", R"("kind":16)" },
            { R"("kind":12)", R"("kind":12,"mask":[0,1,4,1])" }, { "0,0,60,40", "1990,0,60,40" },
            { "0,0,60,40", "0,1,60,40" }, { "0,0,60,40", "0,0,0,40" }, { "[[10,5]]", "[[10,513]]" },
            { R"("power":118)", R"("power":256)" }, { R"("sconce":true)", R"("sconce":true,"lantern":1)" },
            { R"("bridge":true)", R"("flat":true)" }, { R"("flat":true)", R"("bridge":true)" },
            { R"("dune":true)", R"("iceBank":true)" }, { R"("sconce":true)", R"("dune":true)" }, { "[[10,5]]", "[]" },
            { R"("settlement":true)", R"("settlement":false)" } } })
    {
        auto changed = kit.manifest;
        changed.replace(changed.find(before), before.size(), after);
        kit.write(changed);
        rejects(
            [&]
            {
                env.open(kit.options);
            });
    }
    kit.write(kit.manifest);
    kit.mask(false);
    rejects(
        [&]
        {
            env.open(kit.options);
        });
    kit.mask();
}

void reflectionsAndTime(Kit& kit)
{
    Environment env;
    auto options = kit.options;
    options.details = false;
    env.open(options);
    Picture lake(1, 0, 0, 80, 45), actor(2, 25, 8, 25, 15, 0xffc93321), grass(4, 34, 22, 7, 22);
    env.beginScene(80, 45, 0, 0);
    for (auto* pic : { &lake, &actor, &grass }) env.place(pic->draw);
    env.beginView(0, 0);
    auto wet = paint(env);
    require(wet == paint(env), "A fixed clock must reproduce every pixel");
    options.reflections = false;
    env.setOptions(options);
    auto dry = paint(env);
    int changes = 0;
    for (int i = 0; i < int(wet.size()); ++i)
    {
        if (wet[i] == dry[i]) continue;
        ++changes;
        int x = i % 160, y = i / 160;
        // A ripple can displace a reflected foot sideways onto adjoining
        // water. Test the exact occupied rectangles at the final draw order.
        const bool onActor = x >= 50 && x < 100 && y >= 16 && y < 46;
        const bool onGrass = x >= 68 && x < 82 && y >= 44 && y < 88;
        require(!onActor && !onGrass && y >= 45, "Mirror escaped the water or overwrote grass");
    }
    require(changes > 200, "Actor must appear in the water");
    SDL_Rect clip{ 12, 7, 52, 40 };
    const auto clipped = paint(env, &clip);
    for (int i = 0; i < int(dry.size()); ++i)
    {
        const int x = i % 160, y = i / 160;
        const bool inside = x >= 12 && x < 64 && y >= 7 && y < 47;
        require(clipped[i] == (inside ? dry[i] : base), "Effect escaped the presenter clip");
    }
    options.weather = Weather::Rain;
    env.setOptions(options);
    const auto rain = paint(env);
    options.fixedTime = 1510;
    env.setOptions(options);
    require(paint(env) != rain, "Rain must move");
    options.enabled = false;
    env.setOptions(options);
    require(paint(env) == std::vector<uint32_t>(160 * 90, base), "Switching the layer off changes no pixels");
}

void forecasts(Kit& kit)
{
    auto options = kit.options;
    Environment env;
    env.open(options);
    const SDL_Rect area{ 0, 0, 80, 45 };
    auto out = image(160, 90, base);
    auto verify = [&](int id, Weather classic, std::initializer_list<Weather> allowed)
    {
        Picture tile(id, 0, 0, 80, 45);
        SpriteGroup sprites(2);
        sprites[1].hd = &tile.record;
        int16_t tiles[6][64][64]{ };
        tiles[id == 25 ? 1 : 0][32][32] = 2;
        env.layout(tiles, sprites);
        env.beginMapArea(area, options, MapKind::Scene);
        env.place(tile.draw);
        env.finishMap();
        options.fixedTime = 0;
        require(env.shadeMap(out.get(), 2, area, area, options) == classic, "Initial biome forecast");
        options.fixedTime = 239999;
        env.setOptions(options);
        require(env.weather() == classic, "Classic weather lasts four minutes");
        unsigned seen = 0, expected = 0;
        for (auto w : allowed) expected |= 1u << int(w);
        for (int i = 1; i < 180; ++i)
        {
            options.fixedTime = i * 240000;
            env.setOptions(options);
            auto w = env.weather();
            seen |= 1u << int(w);
            options.fixedTime = i * 240000 + 239999;
            env.setOptions(options);
            require(env.weather() == w && env.reusableMap(options), "Stable weather on resident terrain");
        }
        require(seen == expected, "Biome forecast must visit exactly its allowed weather set");
    };
    verify(7, Weather::Snow, { Weather::Snow, Weather::Clear });
    verify(22, Weather::Dust, { Weather::Dust, Weather::Clear });
    const auto temperate = { Weather::Clear, Weather::Rain, Weather::Storm, Weather::Mist };
    verify(25, Weather::Mist, temperate);
    verify(4, Weather::Clear, temperate);

    // Freeze storm motion over a matte lawn to isolate the bolt from rain.
    options.weather = Weather::Storm;
    options.motionTime = 2300;
    auto lawn = [&](int ms)
    {
        options.fixedTime = ms;
        auto frame = image(160, 90, base);
        env.shadeMap(frame.get(), 2, area, area, options);
        return pixels(frame.get());
    };
    options.weather = Weather::Auto;
    const auto clear = lawn(239999);
    require(lawn(240000) == clear && env.weather() == Weather::Rain,
        "Boundary reports the target but starts at the previous lighting");
    int lastRed = 256, lastDrops = -1;
    for (int ms : { 239999, 243000, 246000, 252000 })
    {
        auto frame = lawn(ms);
        int red = 255, drops = 0;
        for (auto c : frame)
        {
            red = std::min(red, int(c >> 16 & 255));
            drops += (c & 255) > 160;
        }
        require(red < lastRed && drops > lastDrops, "Sunlight and drizzle must progress monotonically");
        lastRed = red;
        lastDrops = drops;
    }
    const auto settled = lawn(252000);
    options.weather = Weather::Rain;
    require(lawn(2300) == settled, "Cross-fade must end at explicit rain");
    // A real strike falls 5711 ms into the thirteenth plains forecast.
    options.weather = Weather::Auto;
    options.fixedTime = 3125711;
    LightningPath gated;
    require(
        env.shadeMap(out.get(), 2, area, area, options, nullptr, nullptr, &gated) == Weather::Storm && gated.start == 0,
        "Storm must not flash in a half-clear sky");
    options.weather = Weather::Storm;
    env.shadeMap(out.get(), 2, area, area, options, nullptr, nullptr, &gated);
    require(gated.start > 0, "Gating fixture must coincide with an active strike");
    const auto idle = lawn(2300), peak = lawn(4500);
    int core = 0;
    for (size_t i = 0; i < peak.size(); ++i) core += int(peak[i] >> 16 & 255) - int(idle[i] >> 16 & 255) > 100;
    require(core > 30 && core < 600, "A narrow bright bolt must stand out from the gentle ambient pulse");

    // The fifth slot has a single fork, followed by a softer four-fork
    // strike. Replay both on a crop with no knowledge of the skyline.
    Picture actor(2, 0, 0, 4, 4);
    auto replay = [&](int ms, int forks)
    {
        options.fixedTime = ms;
        auto settings = options;
        env.resolveForecast(settings, area);
        auto page = image(160, 90, base);
        LightningPath path;
        env.shadeMap(page.get(), 2, area, area, settings, nullptr, nullptr, &path);
        int branches = 0;
        for (int i = 1; i <= 4; ++i) branches += path.stop[i] > 0;
        require(branches == forks, "Unexpected fork count or lightning during a fade");
        Environment crop;
        crop.shareKit(env);
        crop.copyMapArea(env, { 8, 3, 64, 38 });
        crop.finishMap();
        auto frame = image(128, 76, base);
        crop.shadePatch(frame.get(), 2, area, area, settings, nullptr, actor.draw, path);
        for (int y = 4; y < 72; ++y)
            for (int x = 4; x < 124; ++x)
                require(pixel(frame.get(), x, y) == pixel(page.get(), x + 16, y + 6),
                    "Cropped weather diverged from the published forecast");
        return path.start;
    };
    const float firstStrike = replay(72092, 1);
    require(replay(75574, 4) != firstStrike, "Secondary bolt must use a different strike seed");
    options.weather = Weather::Auto;
    replay(245000, 0);
    options.weather = Weather::Storm;
    options.fixedTime = 4500;

    // A roof spanning the frame cuts the trunk and any active forks. A
    // second roof at the skyline suppresses the bolt entirely, giving us
    // an ambient-only reference for the grass below the first roof.
    Picture grass(4, 0, 0, 80, 45), roof(3, 0, 8, 80, 3), ceiling(3, 0, 0, 80, 2);
    LightningPath bolt;
    auto courtyard = [&](bool enclosed, const SDL_Rect* clip = nullptr)
    {
        env.beginMapArea(area, options, MapKind::Scene);
        env.place(grass.draw);
        env.place(roof.draw);
        if (enclosed) env.place(ceiling.draw);
        env.finishMap();
        auto frame = image(160, 90, base);
        SDL_SetSurfaceClipRect(frame.get(), clip);
        env.shadeMap(frame.get(), 2, area, area, options, nullptr, nullptr, &bolt);
        require(enclosed ? bolt.start < 0 : bolt.start > 0 && bolt.stop[0] == 16,
            "Lightning must enter from open sky and stop at the first roof");
        return pixels(frame.get());
    };
    const SDL_Rect below{ 0, 24, 160, 66 };
    const auto closed = courtyard(true), clipped = courtyard(false, &below), full = courtyard(false);
    const auto first = below.y * 160;
    require(std::equal(full.begin() + first, full.end(), closed.begin() + first)
            && std::equal(full.begin() + first, full.end(), clipped.begin() + first),
        "A clipped strike reappeared below a sheltered band");

    Environment patch;
    patch.shareKit(env);
    patch.copyMapArea(env, { 0, 12, 80, 33 });
    patch.finishMap();
    auto crop = image(160, 66, base);
    patch.shadePatch(crop.get(), 2, area, area, options, nullptr, grass.draw, bolt);
    const auto part = pixels(crop.get());
    require(std::equal(part.begin() + 4 * 160, part.end(), full.begin() + first + 4 * 160),
        "Traveller crop lost the roof above its material grid");
}

void worldWeather(Kit& kit)
{
    Environment env;
    env.open(kit.options);
    const SDL_Rect view{ 0, 0, 80, 45 };
    Picture grass(4, 0, 0, 80, 45), snow(7, 0, 0, 80, 45), trees(25, 0, 0, 80, 45);
    auto sample = [&](Picture& tile, int ms, WorldWeather* travel = nullptr, Weather mode = Weather::Auto)
    {
        auto options = kit.options;
        options.fixedTime = ms;
        options.weather = mode;
        env.beginMapArea(view, options, MapKind::World);
        env.place(tile.draw);
        env.finishMap();
        env.resolveForecast(options, view, travel);
        return *options.pageForecast;
    };
    WorldWeather travel;
    require(sample(grass, 0, &travel).next == Weather::Clear, "Initial world weather");
    for (int i = 1; i <= 8; ++i)
        require(sample(i % 2 ? snow : grass, i * 400, &travel).weight(Weather::Clear) == 256,
            "Crossing a weather boundary repeatedly must keep the original sky");
    sample(snow, 4000, &travel);
    require(sample(snow, 5499, &travel).next == Weather::Clear && sample(snow, 5500, &travel).weight(Weather::Snow) == 0
            && sample(grass, 7000, &travel).weight(Weather::Snow) == 40,
        "A sustained biome change must fade in after a short delay");
    require(sample(grass, 8500, &travel).weight(Weather::Snow) == 128
            && sample(grass, 10000, &travel).weight(Weather::Snow) == 40
            && sample(grass, 11500, &travel).weight(Weather::Clear) == 256,
        "Returning during a fade must reverse it without a jump");
    require(sample(snow, 12000).weight(Weather::Snow) == 256
            && sample(snow, 12000, &travel, Weather::Rain).weight(Weather::Rain) == 256,
        "Capture and explicit weather must bypass travel history");
    require(sample(grass, 240000, &travel).next == Weather::Rain
            && sample(grass, 246000, &travel).weight(Weather::Rain) == 128
            && sample(trees, 252000, &travel).weight(Weather::Rain) == 256,
        "Scheduled rain must keep its calendar fade across forest edges");
    for (int i = 1; i <= 24; ++i)
    {
        const auto field = sample(grass, i * 240000).next, forest = sample(trees, i * 240000).next;
        require(field == forest || (field == Weather::Clear && forest == Weather::Mist),
            "A few world trees must never start or stop a storm");
    }
}

void sceneWeather(Kit& kit)
{
    auto live = kit.options;
    live.fixedTime.reset();
    Environment env;
    env.open(live);
    Picture grass(4, 0, 0, 270, 125), trees(25, 215, 0, 55, 125), snow(7, 0, 0, 80, 45), sand(22, 0, 0, 80, 45);
    SpriteGroup sprites(26);
    for (auto* p : { &grass, &trees, &snow, &sand }) sprites[p->record.id].hd = &p->record;
    int16_t tiles[6][64][64]{ };
    auto enter = [&](int ground, int scene = 1, bool battle = false)
    {
        for (auto& row : tiles[0]) std::ranges::fill(row, int16_t(ground * 2));
        env.layout(tiles, sprites, battle ? MapKind::Battle : MapKind::Scene, GroundMode::Open, scene);
        env.beginScene(270, 125, 0, 0);
        env.place(grass.draw);
        env.place(trees.draw);
        env.beginView(0, 0);
        return env.weather();
    };
    env.leaveScene({ Weather::Rain, Weather::Clear, 20 });
    require(enter(4) == Weather::Rain, "Entry must inherit the visible world sky during a fade");
    Environment page;
    page.shareKit(env, MapKind::Scene);
    page.beginMapArea({ 0, 0, 270, 125 }, live, MapKind::Scene);
    page.place(grass.draw);
    page.place(trees.draw);
    page.finishMap();
    // Five pixels move the tree line across the old 20% threshold.
    // Cross several calendar boundaries and revisit both sides.
    for (int i = 0; i < 10; ++i)
    {
        auto settings = live;
        settings.fixedTime = i * 245000;
        page.resolveForecast(settings, { i % 2 ? 5 : 0, 0, 260, 120 });
        require(settings.pageForecast->weight(Weather::Rain) == 256, "A camera or clock change replaced the entry sky");
    }
    require(enter(7) == Weather::Rain && enter(22, 1, true) == Weather::Rain && enter(4) == Weather::Rain,
        "Layout rebuilds, battle and return must retain the visit");
    auto manual = live;
    manual.weather = Weather::Clear;
    env.setOptions(manual);
    require(env.weather() == Weather::Clear, "Manual weather must override the visit");
    env.setOptions(live);
    require(env.weather() == Weather::Rain, "Returning to automatic weather must restore the visit");
    env.leaveScene({ Weather::Rain, Weather::Clear, 200 });
    require(enter(4) == Weather::Clear, "Re-entering the same scene must use the new outdoor weather");
    env.leaveScene(Weather::Storm);
    require(enter(7) == Weather::Snow && enter(22, 2) == Weather::Dust && enter(4, 3) == Weather::Storm,
        "Snow, desert and temperate scenes must adapt the same outdoor storm");
    env.leaveScene(Weather::Rain);
    require(enter(7) == Weather::Snow && enter(22, 2) == Weather::Clear, "Rain must adapt to snow and desert");
    env.leaveScene();
    for (int x = 0; x < 16; ++x) std::ranges::fill(tiles[1][x], int16_t(50));
    env.setOptions(kit.options);
    require(enter(4) == Weather::Mist, "Fallback climate must include trees outside the viewport");
    auto later = kit.options;
    later.fixedTime = 480000;
    env.setOptions(later);
    require(enter(4) == Weather::Mist, "A clock update cannot reroll the current visit");
    env.leaveScene();
    const auto rolled = enter(4);
    env.leaveScene();
    require(enter(4) == rolled, "The same scene and forecast period must reproduce without world history");
}

void scrollingWater(Kit& kit)
{
    auto waves = image(512, 512, base);
    for (int y = 0; y < 512; ++y)
        for (int x = 0; x < 512; ++x) pixel(waves.get(), x, y) = 0xff000000u + ((x * 13 + y * 19) % 144 + 65) * 256;
    kit.save("waves", waves);
    auto options = kit.options;
    options.weather = Weather::Clear;
    options.light = Sunlight::Night;
    Environment page, patch;
    page.open(options);
    patch.shareKit(page);
    const SDL_Rect canvas{ -112, 290, 144, 94 }, view{ -80, 315, 80, 45 }, area{ -71, 320, 50, 30 };
    Picture sea(1, 0, 0, 144, 94);
    auto paintArea = [&](Environment& env, SDL_Rect bounds)
    {
        env.beginMapArea(bounds, options, MapKind::World);
        sea.draw.x = canvas.x - bounds.x;
        sea.draw.y = canvas.y - bounds.y;
        env.place(sea.draw);
        env.finishMap();
        auto out = image(bounds.w * 2, bounds.h * 2, base);
        const auto expected = options.weather == Weather::Auto ? Weather::Rain : options.weather;
        require(env.shadeMap(out.get(), 2, view, canvas, options) == expected, "Resolved world weather");
        return pixels(out.get());
    };
    const auto original = paintArea(page, canvas);
    auto comparePatch = [&]
    {
        const auto full = paintArea(page, canvas), part = paintArea(patch, area);
        for (int y = 0; y < area.h * 2; ++y)
            for (int x = 0; x < area.w * 2; ++x)
                require(part[y * area.w * 2 + x]
                        == full[(y + 2 * (area.y - canvas.y)) * canvas.w * 2 + x + 2 * (area.x - canvas.x)],
                    "A cropped water pass must have the same waves and moon path as its background");
        return full;
    };
    require(comparePatch() == original, "Frozen clock reproduces the world scroll");
    const auto waveTime = options.fixedTime;
    options.fixedTime = 3100;
    require(comparePatch() != original, "Water must move even with clear weather and a stationary camera");
    options.motionTime = waveTime;
    require(comparePatch() == original, "A paused map must resume at its visible wave phase");
    options.motionTime.reset();
    require(page.reusableMap(options), "The same terrain can be relit without loading more art");
    options.weather = Weather::Mist;
    const auto mist = comparePatch();
    require(mist == comparePatch(), "Mist must be deterministic across page and cropped draws");
    options.weather = Weather::Storm;
    options.motionTime = 2300;
    auto strike = [&](int ms)
    {
        options.fixedTime = ms;
        require(page.reusableMap(options), "Lightning invalidated the terrain");
        return comparePatch();
    };
    auto brightness = [](const auto& pixels)
    {
        int sum = 0;
        for (auto c : pixels) sum += int(c & 255) + int(c >> 8 & 255) + int(c >> 16 & 255);
        return sum;
    };
    const auto idle = strike(2300), peak = strike(4500);
    require(peak == strike(4500) && idle == strike(4860), "Deterministic lightning and complete fade");
    require(brightness(peak) > brightness(strike(4620)) && brightness(strike(4620)) > brightness(strike(4580))
            && brightness(strike(4580)) > brightness(idle),
        "Two distinct lightning pulses");
    require(strike(30564) == idle && strike(33966) == idle, "Skipped slot must stay quiet");
    const auto nearby = strike(72092), distant = strike(75574);
    require(brightness(nearby) > brightness(distant) && brightness(distant) > brightness(idle)
            && nearby == strike(72092) && distant == strike(75574),
        "Reproducible distant strike after a stronger bolt");
    options.weather = Weather::Auto;
    options.fixedTime = 245000;
    const auto fading = comparePatch();
    require(fading == comparePatch() && fading != idle, "Mid-fade cropped weather must reproduce");
    options.weather = Weather::Rain;
    require(brightness(comparePatch()) > brightness(idle), "Storm darkens the rainy sky");
    options.weather = Weather::Storm;
    options.motionTime = 2600;
    require(comparePatch() != idle, "Storm streaks move between flashes");
    options.light = Sunlight::Day;
    require(!page.reusableMap(options), "Changing the sun bearing invalidates the shadow layout");
    kit.save("waves", image(512, 512, 0xff758193));
}

void atmosphere(Kit& kit)
{
    auto options = kit.options;
    options.light = Sunlight::Night;
    options.weather = Weather::Clear;
    Environment page, patch;
    page.open(options);
    patch.shareKit(page);
    Picture ground(3, 0, 0, 160, 90), village(9, 53, 9, 20, 12);
    const SDL_Rect canvas{ -80, 100, 160, 90 }, view{ -60, 108, 100, 70 };
    auto render = [&](bool details)
    {
        options.details = details;
        page.beginMapArea(canvas, options, MapKind::World);
        page.place(ground.draw);
        page.place(village.draw);
        page.finishMap();
        auto out = image(320, 180, base);
        page.shadeMap(out.get(), 2, view, canvas, options);
        return pixels(out.get());
    };
    const auto night = render(false);
    const auto full = render(true);
    require(full[28 * 320 + 126] != night[28 * 320 + 126], "A settlement must bloom at night with details enabled");
    NightLights lights;
    auto deferred = image(320, 180, base);
    page.shadeMap(deferred.get(), 2, view, canvas, options, nullptr, nullptr, nullptr, nullptr, &lights);
    require(!lights.strips.empty() && pixels(deferred.get()) != full, "Night bloom must leave the terrain raster");
    lights.paint(deferred.get(), canvas);
    require(pixels(deferred.get()) == full, "Deferred settlement lights must match the software night pass");
    for (int scale : { 3, 4 })
    {
        const SDL_Rect odd{ 60 * scale + 1, 11 * scale + 1, 6 * scale - 2, 6 * scale - 2 };
        auto expected = image(160 * scale, 90 * scale, base), actual = image(160 * scale, 90 * scale, base);
        SDL_SetSurfaceClipRect(expected.get(), &odd);
        SDL_SetSurfaceClipRect(actual.get(), &odd);
        page.shadeMap(expected.get(), scale, view, canvas, options);
        NightLights clipped;
        page.shadeMap(actual.get(), scale, view, canvas, options, nullptr, nullptr, nullptr, nullptr, &clipped);
        SDL_SetSurfaceClipRect(actual.get(), nullptr);
        clipped.paint(actual.get(), canvas);
        require(pixels(actual.get()) == pixels(expected.get()), "Night lights must respect partial material samples");
    }
    // The emitter center is just outside the crop. Its halo crosses the clip.
    // Leave the shadow filter's three material samples around the clip.
    const SDL_Rect crop{ -16, 103, 34, 36 }, clip{ 5, 3, 47, 48 };
    patch.copyMapArea(page, crop);
    patch.finishMap();
    auto part = image(crop.w * 2, crop.h * 2, base);
    SDL_SetSurfaceClipRect(part.get(), &clip);
    patch.shadeMap(part.get(), 2, view, canvas, options);
    for (int y = 0; y < part->h; ++y)
        for (int x = 0; x < part->w; ++x)
        {
            const SDL_Point point{ x, y };
            const auto expected = full[(y + 2 * (crop.y - canvas.y)) * 320 + x + 2 * (crop.x - canvas.x)];
            require(pixel(part.get(), x, y) == (SDL_PointInRect(&point, &clip) ? expected : base),
                "Cropped bloom must match the page inside the clip only");
        }
    auto out = image(320, 180, base), strips = image(320, 180, base);
    const auto sky = Environment::horizon(options);
    Environment::paintHorizon(out.get(), sky);
    require(pixel(out.get(), 0, 0) != base && pixel(out.get(), 0, 60) == base, "Horizon must fade before mid-screen");
    for (SDL_Rect band : { SDL_Rect{ 0, 0, 320, 21 }, { 0, 21, 320, 159 } })
    {
        SDL_SetSurfaceClipRect(strips.get(), &band);
        Environment::paintHorizon(strips.get(), sky);
    }
    require(pixels(out.get()) == pixels(strips.get()), "Horizon must be independent of clipping");

    // Exercise the presenter's resident page path, including a repeated
    // frame with no new terrain uploads and a traveller crossing the veil.
    auto terrain = image(352, 200, base), actor = image(32, 32, base), display = image(320, 180, 0);
    SurfaceHandle screen;
    screen = SDL_CreateSurface(320, 180, SDL_PIXELFORMAT_ARGB8888);
    RendererHandle renderer;
    renderer = SDL_CreateSoftwareRenderer(display.get());
    Presenter presenter;
    presenter.bindTarget(screen);
    presenter.mapPage(terrain.get(), { 12, 4, 320, 180 }, actor.get(), { 0, 0, 32, 32 }, { 100, 0, 32, 32 }, 1, sky);
    require(renderer && presenter.present(renderer) && SDL_RenderPresent(renderer), "Render the world horizon");
    const auto shown = pixels(display.get());
    require(shown[110] != base && shown[110] == shown[90] && shown[320 * 90] == base,
        "Horizon must cover the page and traveller once without a seam");
    SDL_FillSurfaceRect(display.get(), nullptr, 0);
    require(presenter.repeatFrame(renderer) && SDL_RenderPresent(renderer) && pixels(display.get()) == shown,
        "Repeating a resident world frame must preserve the horizon");

    // Present successive drops over the same texture revision. Shelter the
    // left half and override a strip on the right with the actor's mask.
    RainMask mask{ { 0, 0, 320, 180 }, std::vector<uint8_t>(320 * 180) };
    for (int y = 0; y < 180; ++y) std::fill_n(mask.exposure.data() + 320 * y + 160, 160, 255);
    RainMask cover{ { 240, 0, 32, 180 }, std::vector<uint8_t>(32 * 180) };
    auto shower = [&](uint64_t tick)
    {
        RainLayer rain{ &mask, &cover, mask.bounds, false, Weather::Rain, tick };
        presenter.mapPage(terrain.get(), { 12, 4, 320, 180 }, nullptr, { }, { }, 2, { }, 0, &rain);
        require(presenter.present(renderer) && SDL_RenderPresent(renderer), "Present rain over cached terrain");
        const auto result = pixels(display.get());
        for (int i = 0; i < 320 * 180; ++i)
            if (i % 320 < 160 || (i % 320 >= 240 && i % 320 < 272))
                require(result[i] == base, "Live rain crossed a sheltered pixel");
        return result;
    };
    const auto rainy = shower(2300);
    require(rainy != shower(2316) && rainy == shower(2300), "Rain must advance independently of terrain uploads");
    SDL_FillSurfaceRect(display.get(), nullptr, 0);
    require(presenter.repeatFrame(renderer) && SDL_RenderPresent(renderer) && pixels(display.get()) == rainy,
        "A repeated page must replay the same rain batch");
    require(presenter.holdFrame(), "Hold a rainy page for travel");
    shower(2350);
    presenter.blendHeldFrame(renderer, 255);
    require(SDL_RenderPresent(renderer) && pixels(display.get()) == rainy, "Dissolve must preserve the outgoing rain");
    presenter.releaseFrame();
    presenter.shutdown();
}

void ambientLife(Kit& kit)
{
    auto options = kit.options;
    options.light = Sunlight::Day;
    options.weather = Weather::Clear;
    Environment env;
    env.open(options);
    Picture red(25, 0, 0, 80, 45, 0xffbd342f), green(25, 0, 0, 80, 45, 0xff47823f);
    auto forest = [&](const Picture& tree)
    {
        env.beginScene(80, 45, 0, 0);
        env.place(tree.draw);
        env.beginView(0, 0);
        return paint(env);
    };
    const auto plain = forest(green);
    require(forest(red) == plain, "A red canopy alone must not produce petals");
    auto labelled = [&](std::string_view tags, const Picture& tree)
    {
        kit.surfaces(std::string(R"({"id":25,"source":25,)") + std::string(tags) + "}");
        env.open(options);
        return forest(tree);
    };
    const auto autumn = labelled(R"("family":"autumn")", green);
    const auto petals = labelled(R"("family":"blossoms","petals":true)", green);
    require(petals == forest(red) && petals != plain, "Petals must depend on the tag alone");
    require(autumn != plain && autumn != petals, "Autumn leaves must differ from blossom petals");
    fs::remove(kit.root / "surfaces.json");
    options.weather = Weather::Mist;
    env.setOptions(options);
    const auto mist = forest(red);
    require(mist == paint(env), "A fixed clock must reproduce wisps and petals");
    const SDL_Rect clip{ 23, 11, 79, 63 };
    const auto cropped = paint(env, &clip);
    for (int y = 0; y < 90; ++y)
        for (int x = 0; x < 160; ++x)
        {
            const SDL_Point point{ x, y };
            require(cropped[y * 160 + x] == (SDL_PointInRect(&point, &clip) ? mist[y * 160 + x] : base),
                "Clipping must preserve partial wisps and petal strokes");
        }
    options.fixedTime = 4400;
    env.setOptions(options);
    require(mist != paint(env), "Mist and petals must drift with the clock");
}

void groupedLighting(Kit& kit)
{
    // Every 2x2 block at 4x intentionally has four different colors.
    // Splitting at an odd column forces two independent scalar passes.
    auto options = kit.options;
    Environment env;
    env.open(options);
    const SDL_Rect view{ -46, 140, 80, 46 };
    Picture sea(1, 1, 0, 75, 46), meadow(4, 4, 1, 35, 40), snow(7, 54, 2, 17, 20), ridge(8, 5, 6, 30, 20),
        town(9, 14, 20, 7, 5), walker(2, 36, 8, 7, 16), bridge(12, 44, 24, 20, 7), dune(14, 9, 2, 8, 7);
    auto input = image(320, 184, 0), result = image(320, 184, 0), scalar = image(320, 184, 0),
         sliced = image(320, 184, 0);
    for (int y = 0; y < input->h; ++y)
        for (int x = 0; x < input->w; ++x)
            pixel(input.get(), x, y) = 0xff000000u | ((x * 370031u + y * 1723121u) & 0xffffffu);
    const auto unlit = pixels(input.get());
    for (auto light : { Sunlight::Day, Sunlight::Golden, Sunlight::Night, Sunlight::Cycle })
    {
        options.light = light;
        env.beginMapArea(view, options, MapKind::World);
        for (auto* pic : { &sea, &meadow, &snow, &ridge, &town, &walker, &bridge, &dune }) env.place(pic->draw);
        env.finishMap();
        for (auto weather :
            { Weather::Clear, Weather::Rain, Weather::Storm, Weather::Snow, Weather::Mist, Weather::Dust })
        {
            options.weather = weather;
            options.fixedTime = weather == Weather::Storm ? 4500 : 1300;
            env.shadeMap(result.get(), 4, view, view, options, input.get());
            for (SDL_Rect clip : { SDL_Rect{ 0, 0, 141, 184 }, { 141, 0, 179, 184 } })
            {
                SDL_SetSurfaceClipRect(scalar.get(), &clip);
                env.shadeMap(scalar.get(), 4, view, view, options, input.get());
            }
            require(pixels(result.get()) == pixels(scalar.get()), "Grouped light changed a full-resolution texel");
            // Exercise actual slice boundaries without depending on the
            // host's speed or a worker finishing before the next frame.
            SDL_FillSurfaceRect(sliced.get(), nullptr, 0);
            for (int y = 0; y < sliced->h; y += 32)
            {
                const SDL_Rect strip{ 0, y, sliced->w, std::min(32, sliced->h - y) };
                env.shadeMap(sliced.get(), 4, view, view, options, input.get(), &strip);
            }
            require(pixels(sliced.get()) == pixels(result.get()), "Light or particles differ across row slices");
            // Light a partial camera first and then grow it in four
            // directions. Particle strokes can cross every one of the joins.
            SDL_FillSurfaceRect(sliced.get(), nullptr, 0);
            for (SDL_Rect area : { SDL_Rect{ 26, 20, 250, 138 }, { 0, 0, 320, 20 }, { 0, 158, 320, 26 },
                     { 0, 20, 26, 138 }, { 276, 20, 44, 138 } })
            {
                SDL_SetSurfaceClipRect(sliced.get(), &area);
                for (int y = area.y; y < area.y + area.h; y += 32)
                {
                    SDL_Rect strip{ area.x, y, area.w, std::min(32, area.y + area.h - y) };
                    env.shadeMap(sliced.get(), 4, view, view, options, input.get(), &strip);
                }
            }
            SDL_SetSurfaceClipRect(sliced.get(), nullptr);
            require(pixels(sliced.get()) == pixels(result.get()), "A newly lit margin missed or repeated weather");
        }
    }
    require(pixels(input.get()) == unlit, "Relighting must leave the original art unchanged");
}

void scrollingMaterials(Kit& kit)
{
    auto options = kit.options;
    Environment rolling, reference;
    kit.surfaces({ }, R"({"id":6,"source":6,"family":"brick","size":[10,54],"sole":53,
                         "contact":[53,53,53,53,53,53,53,53,53,53]},
                        {"id":9,"source":9,"family":"village","size":[20,24],"sole":23,
                         "contact":[22,22,22,22,22,22,22,22,22,22,22,22,22,22,22,22,22,22,22,22]})");
    reference.open(options);
    fs::remove(kit.root / "surfaces.json");
    rolling.shareKit(reference);
    Picture sea(1, -500, -200, 630, 390), meadow(4, -100, -100, 66, 220), ridge(8, -61, 28, 30, 20),
        town(9, -62, 26, 10, 12), bridge(12, -44, 14, 53, 6), walker(2, -17, 8, 8, 27), dune(14, -56, 21, 60, 6),
        wall(6, -6, 12, 5, 27);
    std::vector<Picture*> layer{ &sea, &meadow, &ridge, &town, &bridge, &dune, &wall, &walker };
    auto begin = [&](Environment& env, SDL_Rect area, bool cache)
    {
        env.beginMapArea(area, options, MapKind::World, cache);
        for (const auto* p : layer)
        {
            auto d = p->draw;
            d.x -= area.x;
            d.y -= area.y;
            env.place(d);
        }
    };
    auto render = [&](Environment& env, SDL_Rect area, bool cache)
    {
        begin(env, area, cache);
        if (cache)
        {
            while (!env.rasterMapRows(7)) { }
            while (!env.finishMap(nullptr, 13)) { }
        }
        else
            env.finishMap();
        auto out = image(4 * area.w, 4 * area.h, base);
        env.shadeMap(out.get(), 4, area, area, options);
        return pixels(out.get());
    };
    for (auto sun : { Sunlight::Golden, Sunlight::Night })
    {
        options.light = sun;
        for (SDL_Point p : { SDL_Point{ -88, -11 }, { -70, -2 }, { -39, 8 }, { -66, 19 }, { -78, 10 }, { -78, -12 },
                 { -42, -12 }, { -6, 6 }, { -120, 10 } })
        {
            const SDL_Rect area{ p.x, p.y, 106, 73 };
            const auto a = render(reference, area, false), b = render(rolling, area, true);
            require(a == b, "Moving a material grid changed the coast, a light or a projected shadow");
        }
        // Same positions and source images, different foreground order.
        const SDL_Rect area{ -88, -11, 106, 73 };
        render(rolling, area, true);
        std::swap(layer[2], layer[3]);
        require(render(reference, area, false) == render(rolling, area, true),
            "Changed depth order must invalidate overlap");
        // Discard predicted moves before the first stamp, during material
        // rows, and while filtering. Include a second cancellation before
        // sliding again and a changed stamp in the unpainted lower rows.
        for (int rows : { 0, 1, 37, 85, 145, 146 })
        {
            begin(rolling, { -70, -2, 106, 73 }, true);
            if (rows) rolling.rasterMapRows(rows);
            if (rows == 146) rolling.finishMap(nullptr, 13);
            std::swap(layer[2], layer[3]);
            begin(rolling, { -52, 7, 106, 73 }, true);
            begin(rolling, { -83, 16, 106, 73 }, true);
            rolling.rasterMapRows(61);
            const SDL_Rect turn{ -95, -6, 106, 73 };
            require(render(reference, turn, false) == render(rolling, turn, true),
                "Cancelling a slide retained an incomplete light or shadow");
        }
    }
    // The rounded end can reach behind the caster on the sunward side.
    // Removing a narrow character must also clear that part of the mask.
    options.light = Sunlight::Golden;
    options.weather = Weather::Clear;
    Picture field(4, 0, 0, 106, 73), narrow(2, 46, 8, 3, 30);
    layer = { &field, &narrow };
    const SDL_Rect page{ 0, 0, 106, 73 };
    render(rolling, page, true);
    layer.pop_back();
    require(render(rolling, page, true) == render(reference, page, false),
        "Removing a character left the back of its oval on the cached map");
}

void shorelinePatch(Kit& kit)
{
    auto options = kit.options;
    options.light = Sunlight::Night;
    options.weather = Weather::Rain;
    Environment page, patch;
    page.open(options);
    patch.shareKit(page);
    const SDL_Rect canvas{ -142, -70, 240, 156 }, area{ -78, -22, 100, 66 };
    Picture sea(1, canvas.x, canvas.y, canvas.w, canvas.h), bank(4, canvas.x, canvas.y, 96, canvas.h),
        actor(2, -40, -8, 15, 18), bridge(12, -62, -11, 48, 6);
    bool dry = false;
    auto start = [&](Environment& env, SDL_Rect bounds, bool withActor)
    {
        env.beginMapArea(bounds, options, MapKind::World);
        for (const auto* p : { &sea, &bank, &bridge, &actor })
        {
            if (dry && p == &sea) continue;
            if (!withActor && p == &actor) continue;
            auto draw = p->draw;
            draw.x -= bounds.x;
            draw.y -= bounds.y;
            env.place(draw);
        }
    };
    start(page, canvas, false);
    page.finishMap();
    const auto coast = page.worldCoast();
    require(coast && patch.canReuseCoast(*coast, actor.draw, area), "A boat over water can reuse the static coast");
    auto beyond = area;
    beyond.x = canvas.x - 1;
    require(!patch.canReuseCoast(*coast, actor.draw, beyond), "A cropped grid cannot read outside the visible coast");
    Environment underlay;
    underlay.shareKit(page);
    bool rejected = false;
    try
    {
        underlay.copyMapArea(page, beyond);
    } catch (const std::out_of_range&) { rejected = true; }
    require(rejected, "An invalid actor crop must fail before copying any samples");
    const SDL_Rect crop{ area.x - 4, area.y - 4, area.w + 8, area.h + 8 };
    underlay.copyMapArea(page, crop);
    auto out = image(canvas.w * 4, canvas.h * 4, base);
    auto part = image(area.w * 4, area.h * 4, base);
    for (int x : { -40, -54, -67, -61 })
    {
        dry = x == -61;
        actor.draw.x = x;
        if (dry)
        {
            start(page, canvas, false);
            page.finishMap();
            underlay.copyMapArea(page, crop);
        }
        const auto field = dry ? page.worldCoast() : coast;
        require(field && patch.canReuseCoast(*field, actor.draw, area),
            "Dry and wet terrain must both support a cropped actor pass");
        // The next page is allowed to reuse its material buffers. The
        // distance plane held by the visible frame must remain immutable.
        start(page, canvas, true);
        page.finishMap();
        require(coast != page.worldCoast(), "Never overwrite the displayed coast");
        SDL_FillSurfaceRect(out.get(), nullptr, base);
        page.shadeMap(out.get(), 4, canvas, canvas, options);
        // Compare both the ordered replay and the published underlay to
        // a full pass after the source grid has already been overwritten.
        for (bool cached : { false, true })
        {
            if (cached)
            {
                auto draw = actor.draw;
                draw.x -= area.x;
                draw.y -= area.y;
                patch.beginWorldPatch(underlay, area, options, draw);
            }
            else
                start(patch, area, true);
            patch.finishMap(field.get());
            SDL_Rect clip{ 24, 24, part->w - 48, part->h - 48 };
            SDL_SetSurfaceClipRect(part.get(), &clip);
            SDL_FillSurfaceRect(part.get(), nullptr, base);
            patch.shadeMap(part.get(), 4, canvas, canvas, options);
            for (int y = clip.y; y < clip.y + clip.h; ++y)
                for (int u = clip.x; u < clip.x + clip.w; ++u)
                    require(pixel(part.get(), u, y)
                            == pixel(out.get(), u + 4 * (area.x - canvas.x), y + 4 * (area.y - canvas.y)),
                        "An actor crop must preserve coastal reflections, bridge shadows and rainfall");
        }
    }
}

void worldFoundations(Kit& kit)
{
    Environment env;
    env.open(kit.options);
    auto content = std::make_unique<GameContent>();
    SpriteGroup sprites(10);
    HdRecord records[10];
    for (int id : { 0, 1, 2, 4, 9 })
    {
        records[id].id = id;
        records[id].source = id;
        sprites[id].hd = &records[id];
        sprites[id].surface = SDL_CreateSurface(36, 18, SDL_PIXELFORMAT_INDEX8);
        sprites[id].anchorX = 18;
        sprites[id].anchorY = 17;
    }
    auto& mask = sprites[9].coverage;
    mask.assign(36 * 18, 1);
    content->building[100][100] = 18;
    content->earth[101][100] = 8;    // meadow next to blue filler
    auto& bx = content->buildX[100][100];
    auto& by = content->buildY[100][100];
    auto ground = [&]
    {
        return env.worldGround(*content, sprites, 100, 100);
    };
    require(ground() == 0, "Exposed water must remain water beside grass");
    bx = by = 100;
    require(ground() == 4 && content->earth[100][100] == 0, "Only the rendered foundation should inherit grass");
    content->earth[100][101] = 2;
    require(ground() == 0, "Keep a shoreline even when dry land is the first neighbor");
    content->earth[100][101] = 0;
    mask[9 * 36 + 18] = 0;
    require(ground() == 0, "An opening in the original landmark must stay open");
    mask[9 * 36 + 18] = 1;
    content->earth[100][100] = 2;
    require(ground() == 1, "Ordinary water must survive under a landmark");
    content->earth[100][100] = 0;
    content->earth[101][100] = 2;
    require(ground() == 0, "A water neighbor cannot provide dry ground");
    bx = by = 0;
    const auto classic = worldPlacements(*content, sprites, 100, 100, 640, 360, 2, false);
    const auto lit = worldPlacements(*content, sprites, 100, 100, 640, 360, 2, false, 0, 0, &env);
    require(classic.size() == 1 && classic.front().b == 2, "Preserve classic anchor replacement");
    require(lit.size() == 2 && lit.front().b == 9 && lit.back().b == 2, "Keep the landmark at a walkable anchor");

    // A compact KHD1 archive binds the HD records without allocating classic surfaces.
    for (int id : { 2, 9 })
    {
        sprites[id].surface.reset();
        sprites[id].coverage.clear();
        sprites[id].anchorX = sprites[id].anchorY = 0;
        records[id].scale = 4;
        records[id].width = 144;
        records[id].height = 72;
        records[id].x = 17;
        records[id].y = 16;
    }
    const auto packed = worldPlacements(*content, sprites, 100, 100, 640, 360, 2, false, 0, 0, &env);
    require(packed.size() == 2 && packed[0].b == 9 && packed[0].c == lit[0].c && packed[1].b == 2,
        "HD-only maps retain both the landmark and traveller at the same anchor");
    records[9].y = 25;
    const auto raised = worldPlacements(*content, sprites, 100, 100, 640, 360, -1, false);
    require(raised.size() == 1 && raised[0].c == lit[0].c - 1024, "Convert HD pivots to one-based depth keys");
    bx = by = 100;
    content->earth[101][100] = 8;
    records[9].world = std::make_shared<WorldTileInfo>();
    require(ground() == 0, "A compact landmark opening leaves the water exposed");
    records[9].world->coveredCells.push_back({ 0, 0 });
    require(ground() == 4, "Compact landmarks retain ground coverage without an RLE buffer");
}

void worldDepthTies()
{
    auto content = std::make_unique<GameContent>();
    SpriteGroup sprites(5);
    for (int id = 1; id <= 4; ++id)
    {
        sprites[id].surface = SDL_CreateSurface(id * 36, 18, SDL_PIXELFORMAT_ARGB8888);
        sprites[id].anchorY = 17;
    }
    // These two objects have the same depth. The distant marker changes
    // their partition order even when the camera cannot see its pixels.
    content->building[88][88] = 2;
    content->building[101][100] = 4;
    content->building[102][100] = 6;
    for (int width : { 800, 640, 512 })
    {
        const auto draws = worldPlacements(*content, sprites, 100, 100, width, width * 9 / 16, 4, false);
        const size_t start = width == 800 ? 1 : 0;
        require(draws.size() == start + 3 && draws[start].b == 2 && draws[start + 1].b == 3 && draws[start + 2].b == 4,
            "Culling must preserve the original depth tie order");
    }
}

void sceneTravel(Kit& kit)
{
    std::ofstream(kit.root / "pack.json") << R"({"version":1,"logicalTile":[36,18],"banks":{"scene":26}})";
    fs::create_directories(kit.root / "art" / "travel");
    HdPack art;
    art.open("", kit.root.string());
    Picture pool(1, 0, 0, 240, 190, base), player(2, 0, 0, 22, 39, 0xffb01d30);
    Picture sill(6, 0, 0, 7, 45, 0xff2961d2), lotus(5, 0, 0, 20, 18, 0xff0fa612);
    Picture trees(25, 0, 0, 180, 140);
    SpriteGroup sprites(26);
    for (auto* p : { &pool, &player, &sill, &lotus, &trees })
    {
        auto& r = p->record;
        auto& sprite = sprites[r.id];
        sprite.hd = &r;
        sprite.anchorX = r.x = r.width / 4;
        sprite.anchorY = r.y = r.id == 1 ? 95 : r.height / 2 - 2;
        sprite.surface = SDL_CreateSurface(r.width / 2, r.height / 2, SDL_PIXELFORMAT_ARGB8888);
        const auto name = "art/travel/scene" + std::to_string(r.id);
        r.image = name + ".png";
        kit.save(name, p->draw.hd.image);
    }
    auto options = kit.options;
    options.weather = Weather::Rain;
    Environment lighting;
    lighting.open(options);
    int16_t tiles[6][64][64]{ };
    tiles[0][32][32] = tiles[0][33][32] = 2;
    lighting.layout(tiles, sprites);
    constexpr int w = 512, h = 320, px = 108, py = 54;
    const TPosition origin{ 1552, 234 };
    const int cx = origin.x, cy = origin.y + 32 * 18;
    const SDL_Rect page{ -w / 2 - px, 32 * 18 - h / 2 - py, w + 2 * px, h + 2 * py };
    std::array<uint8_t, 768> palette{ };
    HdMapCache terrain;
    const auto update = [&](bool animate, int offset)
    {
        terrain.begin(animate);
        terrain.add({ &sprites[1], cx, cy, 0, false, false, DrawLayer::Ground });
        terrain.add({ &sprites[5], cx - 18, cy + 9, 3, false, true, DrawLayer::Building });
        terrain.add({ &sprites[6], cx + offset, cy, 12, false, true, DrawLayer::Building });
        terrain.finish();
    };
    update(false, 0);
    MapScroll scroll(false);
    Presenter presenter;
    SurfaceHandle screen;
    screen = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
    presenter.bindTarget(screen);
    const auto walk = [&](MapScroll& cache, int k, TPosition shift, int rise, int x, int y)
    {
        auto result = image(w * k, h * k, 0);
        require(cache.drawScene(terrain, sprites, art, lighting, options, presenter, origin, palette.data(), x, y, 2, 9,
                    rise, shift, w, h, k),
            "HD scene travel unavailable");
        presenter.execute(result.get());
        return pixels(result.get());
    };
    const auto draw = [&](int k, TPosition shift, int rise)
    {
        return walk(scroll, k, shift, rise, 32, 32);
    };
    // Draw the entire page with the actor in place, then crop it. Compare
    // every pixel against the small patch, including mirrored rain and
    // fractional occlusion around the shifted torso and lotus.
    const auto reference = [&](int k, TPosition shift, int rise, bool noPlayer = false, TPosition offset = { })
    {
        MapPlan plan;
        terrain.resolve(plan, art, page, origin.x, origin.y, palette.data(), true);
        auto full = image(page.w * k, page.h * k, 0);
        const SDL_Rect area{ 0, 0, full->w, full->h };
        std::vector<int16_t> blocks(size_t(area.w) * area.h);
        TileBatch batch;
        lighting.beginScene(page.w, page.h, page.x, page.y);
        plan.queue(batch, { full.get(), page, k, { &area, 1 }, blocks.data() }, &lighting);
        batch.flush(float(k), float(k));
        lighting.beginView(0, 0);
        SpriteDraw actor;
        actor.sprite = &sprites[2];
        actor.hd = art.sample(*actor.sprite);
        actor.x = w / 2 + px - shift.x + offset.x;
        actor.y = h / 2 + py - shift.y - rise + offset.y;
        actor.clip = { 0, 0, page.w, page.h };
        actor.blocks = blocks.data();
        actor.blockWidth = area.w;
        actor.blockHeight = area.h;
        actor.blockScale = k;
        actor.depth = 9;
        actor.alpha = sceneActorAlpha(actor.x, actor.y, 9, blocks.data(), area.w, area.h, k);
        require(actor.alpha == (shift.x || offset.x ? 100 : 42), "Scene wall must reveal only the covered torso");
        if (!noPlayer)
        {
            executeSprite(actor, full.get(), float(k), float(k));
            lighting.player(actor);
        }
        lighting.paint(full.get(), float(k), float(k));
        auto view = image(w * k, h * k, 0);
        const SDL_Rect crop{ (px - shift.x) * k, (py - shift.y) * k, w * k, h * k };
        SDL_SetSurfaceBlendMode(full.get(), SDL_BLENDMODE_NONE);
        require(SDL_BlitSurface(full.get(), &crop, view.get(), nullptr), "Crop scene reference");
        return pixels(view.get());
    };
    for (int k : { 2, 4 })
    {
        const auto first = draw(k, { }, 0);
        require(first == reference(k, { }, 0), "Scene player, wall and wet reflections differ from a full redraw");
        require(draw(k, { 9, 5 }, 7) == reference(k, { 9, 5 }, 7), "Raised scene actor or cropped weather differs");
        require(first == draw(k, { }, 0), "A moving player must restore the scene depth and material grid");
        const auto scripted = [&](int picture, TPosition position)
        {
            auto result = image(w * k, h * k, 0);
            require(scroll.drawScene(terrain, sprites, art, lighting, options, presenter, origin, palette.data(), 32,
                        32, picture, 9, 0, { }, w, h, k, position),
                "Scripted camera must retain the map");
            presenter.execute(result.get());
            return pixels(result.get());
        };
        require(scripted(2, { 32, 34 }) == reference(k, { }, 0, false, { 36, 18 }),
            "A scripted camera must preserve the off-centre player and shadows");
        const auto hidden = reference(k, { }, 0, true);
        require(scripted(-1, { 32, 32 }) == hidden && scripted(2, { 32, 55 }) == hidden,
            "A replaced or offscreen player leaves the scene intact");
        require(draw(k, { }, 0) == first, "Returning from a scripted camera restores the traveller");
    }
    // Change an event frame without moving the camera. Do not show a mix
    // of old and new masks during a cooperative repaint.
    auto old = draw(2, { }, 0);
    const auto previous = draw(2, { 9, 5 }, 7);
    update(true, 35);
    const auto revised = draw(2, { 9, 5 }, 7);
    int passes = 0;
    auto fresh = reference(2, { 9, 5 }, 7);
    auto current = revised;
    while (current != fresh && ++passes < 100)
    {
        require(current == previous, "An incomplete animated scene cannot be published");
        current = draw(2, { 9, 5 }, 7);
    }
    require(current == fresh, "Scene animation must reach the static and depth layers together");
    require(old != draw(2, { }, 0), "Animated scene object must leave no stale mask");
    // Force both raster buffers to slide in all directions. Shift the
    // foreground object between draws, including across the crop edge.
    int offset = -8;
    for (auto [x, y] : std::array<TPosition, 8>{
             { { 32, 40 }, { 24, 40 }, { 24, 32 }, { 32, 32 }, { 32, 24 }, { 40, 24 }, { 40, 32 }, { 32, 32 } } })
    {
        update(true, offset);
        MapScroll freshPage(false);
        require(walk(scroll, 2, { }, 3, x, y) == walk(freshPage, 2, { }, 3, x, y),
            "Scrolled scene, mask or character differs from a freshly rendered page");
        offset += 17;
    }
    update(false, 0);
    require(draw(2, { }, 0) == old, "Full invalidation must replace the scene immediately");

    // Force a page change into dense trees, rebuild the same scene, then
    // leave and come back through the same entrance under a different sky.
    const auto grove = [&]
    {
        terrain.begin(false);
        terrain.add({ &sprites[25], cx + 16 * 18, cy + 16 * 9 + 70, 0, false, false, DrawLayer::Building });
        terrain.finish();
    };
    options.fixedTime.reset();
    options.weather = Weather::Auto;
    lighting.setOptions(options);
    lighting.leaveScene(Weather::Clear);
    lighting.layout(tiles, sprites, MapKind::Scene, GroundMode::Open, 1);
    grove();
    draw(2, { }, 0);
    walk(scroll, 2, { }, 0, 32, 48);
    require(scroll.weather() == Weather::Clear, "Crossing a scene page must preserve the displayed sky");
    lighting.layout(tiles, sprites, MapKind::Scene, GroundMode::Open, 1);
    grove();
    walk(scroll, 2, { }, 0, 32, 48);
    require(scroll.weather() == Weather::Clear, "Rebuilding the same scene must preserve the displayed sky");
    lighting.leaveScene(Weather::Mist);
    lighting.layout(tiles, sprites, MapKind::Scene, GroundMode::Open, 1);
    grove();
    walk(scroll, 2, { }, 0, 32, 48);
    require(scroll.weather() == Weather::Mist, "Re-entry must inherit the new outdoor sky");
}

void battleTravel(Kit& kit)
{
    std::ofstream(kit.root / "pack.json") << R"({"version":1,"logicalTile":[36,18],"banks":{"battle":7}})";
    fs::create_directories(kit.root / "art" / "travel");
    HdPack art;
    art.open("", kit.root.string());
    Picture turf(1, 0, 0, 240, 190, base), fighter(2, 0, 0, 22, 39, 0xffb01d30);
    Picture wall(6, 0, 0, 10, 45, 0xff2961d2);
    SpriteGroup sprites(7);
    for (auto* p : { &turf, &fighter, &wall })
    {
        auto& r = p->record;
        auto& sprite = sprites[r.id];
        sprite.hd = &r;
        sprite.anchorX = r.x = r.width / 4;
        sprite.anchorY = r.y = r.id == 1 ? 95 : r.height / 2 - 2;
        if (r.id == 2) r.feet = std::vector<std::array<float, 2>>{ { -4.f, 0.f }, { 4.f, 0.f } };
        sprite.surface = SDL_CreateSurface(r.width / 2, r.height / 2, SDL_PIXELFORMAT_ARGB8888);
        const auto name = "art/travel/battle" + std::to_string(r.id);
        r.image = name + ".png";
        kit.save(name, p->draw.hd.image);
    }
    auto options = kit.options;
    options.weather = Weather::Clear;
    Environment lighting;
    lighting.open(options);
    int16_t tiles[6][64][64]{ };
    tiles[0][32][32] = tiles[0][33][32] = 2;
    lighting.layout(tiles, sprites, MapKind::Battle);
    constexpr int w = 512, h = 320, px = 108, py = 54;
    const TPosition origin{ 1552, 234 };
    const int cx = origin.x, cy = origin.y + 32 * 18;
    std::array<uint8_t, 768> palette{ };
    HdMapCache terrain;
    terrain.begin(false);
    terrain.add({ &sprites[1], cx, cy, 0, false, false, DrawLayer::Ground });
    terrain.add({ &sprites[6], cx + 4, cy + 2, 128, true, true, DrawLayer::Building });
    terrain.finish();
    MapScroll scroll(false);
    Presenter presenter;
    SurfaceHandle screen;
    screen = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
    presenter.bindTarget(screen);

    auto renderScroll = [&](int k, int camX, int camY, int fighterX, int fighterY, int depth, bool withContacts,
                            const EffectAccent* accent = nullptr)
    {
        presenter.clear(screen);
        require(scroll.drawBattle(
                    terrain, sprites, art, lighting, options, presenter, origin, palette.data(), camX, camY, w, h, k),
            "HD battle travel unavailable");
        const auto depthInfo = scroll.battleDepth();
        require(depthInfo.blocks && depthInfo.scale == k, "Battle scroll must expose full-page depth mask");
        SpriteDraw actor;
        actor.sprite = &sprites[2];
        actor.hd = art.sample(*actor.sprite);
        actor.x = fighterX;
        actor.y = fighterY;
        actor.clip = { 0, 0, w, h };
        actor.blocks = depthInfo.blocks;
        actor.blockWidth = depthInfo.width;
        actor.blockHeight = depthInfo.height;
        actor.blockScale = depthInfo.scale;
        actor.blockX = depthInfo.offset.x;
        actor.blockY = depthInfo.offset.y;
        actor.depth = depth;
        actor.alpha = 75;
        actor.accent = accent;
        if (withContacts) scroll.addBattleFighter(actor, *actor.sprite->hd->feet);
        if (accent) scroll.addBattleEffect(actor.x, actor.y, *accent);
        presenter.sprite(actor, screen);
        auto result = image(w * k, h * k, 0);
        presenter.execute(result.get());
        return pixels(result.get());
    };

    auto renderReference = [&](int k, int camX, int camY, int fighterX, int fighterY, int depth, bool withContacts,
                               const EffectAccent* accent = nullptr)
    {
        const SDL_Rect page{ (camY - camX) * 18 - w / 2 - px, (camX + camY) * 9 - h / 2 - py, w + 2 * px, h + 2 * py };
        MapPlan plan;
        terrain.resolve(plan, art, page, origin.x, origin.y, palette.data(), true);
        auto ground = image(page.w * k, page.h * k, 0);
        auto buildings = image(page.w * k, page.h * k, 0);
        const SDL_Rect area{ 0, 0, ground->w, ground->h };
        std::vector<int16_t> blocks(size_t(area.w) * area.h, -1);
        TileBatch batch;
        lighting.beginScene(page.w, page.h, page.x, page.y);
        plan.queue(batch, { ground.get(), page, k, { &area, 1 }, blocks.data(), buildings.get(), -1 }, &lighting);
        batch.flush(float(k), float(k));
        SDL_SetSurfaceBlendMode(buildings.get(), SDL_BLENDMODE_BLEND);
        require(SDL_BlitSurface(buildings.get(), nullptr, ground.get(), nullptr), "Composite battle buildings");
        lighting.beginView(0, 0);
        SpriteDraw actor;
        actor.sprite = &sprites[2];
        actor.hd = art.sample(*actor.sprite);
        actor.x = fighterX + px;
        actor.y = fighterY + py;
        actor.clip = { 0, 0, page.w, page.h };
        actor.blocks = blocks.data();
        actor.blockWidth = area.w;
        actor.blockHeight = area.h;
        actor.blockScale = k;
        actor.depth = depth;
        actor.alpha = 75;
        actor.accent = accent;
        lighting.clearFighters();
        if (withContacts) lighting.fighter(actor, *actor.sprite->hd->feet);
        if (accent) lighting.battleEffect(actor.x, actor.y, *accent);
        lighting.paint(ground.get(), float(k), float(k));
        executeSprite(actor, ground.get(), float(k), float(k));
        auto view = image(w * k, h * k, 0);
        const SDL_Rect crop{ px * k, py * k, w * k, h * k };
        SDL_SetSurfaceBlendMode(ground.get(), SDL_BLENDMODE_NONE);
        require(SDL_BlitSurface(ground.get(), &crop, view.get(), nullptr), "Crop battle reference");
        return pixels(view.get());
    };

    EffectAccent glow;
    glow.x = 0;
    glow.y = -8;
    glow.radius = 18;
    glow.strength = 160;
    glow.color = 0x44aaffu;
    glow.motes = 4;
    glow.age = 1;
    glow.duration = 6;
    glow.seed = 17;

    for (int k : { 2, 4 })
    {
        const auto noContacts = renderScroll(k, 32, 32, w / 2, h / 2, 200, false);
        const auto withContacts = renderScroll(k, 32, 32, w / 2, h / 2, 200, true);
        require(withContacts != noContacts, "Battle presenter execute() must apply fighter contact shadows");
        require(withContacts == renderReference(k, 32, 32, w / 2, h / 2, 200, true),
            "Battle scroll terrain + contacts + fighter must match full-page reference");
        require(renderScroll(k, 32, 32, w / 2, h / 2, 200, true, &glow)
                == renderReference(k, 32, 32, w / 2, h / 2, 200, true, &glow),
            "Battle scroll software fallback with VFX accent must preserve fighter contacts");
        require(renderScroll(k, 32, 32, w / 2 + 4, h / 2 + 2, 64, true)
                == renderReference(k, 32, 32, w / 2 + 4, h / 2 + 2, 64, true),
            "Battle scroll building occlusion must match full-page reference");
        require(renderScroll(k, 34, 31, w / 2 - 18, h / 2 - 9, 200, true)
                == renderReference(k, 34, 31, w / 2 - 18, h / 2 - 9, 200, true),
            "Panned battle scroll camera must match full-page reference");
    }

    options.weather = Weather::Storm;
    options.fixedTime = 4500;
    lighting.setOptions(options);
    for (int k : { 2, 4 })
    {
        scroll.reset();
        require(renderScroll(k, 32, 32, w / 2, h / 2, 200, true) == renderReference(k, 32, 32, w / 2, h / 2, 200, true),
            "Lightning must match across direct and resident battle terrain");
    }
    options = kit.options;
    options.weather = Weather::Clear;
    lighting.setOptions(options);

    // Interleaved ground + building placements (EXPAND_GROUND=0) must keep all
    // buildings above all ground tiles when flattened onto one battle surface.
    {
        Picture translucentWall(3, 0, 0, 20, 32, 0x802050d0);
        auto& wr = translucentWall.record;
        sprites[3].hd = &wr;
        sprites[3].anchorX = wr.x = wr.width / 4;
        sprites[3].anchorY = wr.y = wr.height / 2 - 2;
        sprites[3].surface = SDL_CreateSurface(wr.width / 2, wr.height / 2, SDL_PIXELFORMAT_ARGB8888);
        wr.image = "art/travel/battle3.png";
        kit.save("art/travel/battle3", translucentWall.draw.hd.image);
        HdMapCache interleaved, ordered, groundOnly;
        interleaved.begin(false);
        interleaved.add({ &sprites[1], cx, cy, 0, false, false, DrawLayer::Ground });
        interleaved.add({ &sprites[3], cx, cy, 64, true, true, DrawLayer::Building });
        // A later ground tile overlapping the earlier translucent building.
        interleaved.add({ &sprites[1], cx + 4, cy + 2, 0, false, false, DrawLayer::Ground });
        interleaved.finish();
        ordered.begin(false);
        ordered.add({ &sprites[1], cx, cy, 0, false, false, DrawLayer::Ground });
        ordered.add({ &sprites[1], cx + 4, cy + 2, 0, false, false, DrawLayer::Ground });
        ordered.add({ &sprites[3], cx, cy, 64, true, true, DrawLayer::Building });
        ordered.finish();
        groundOnly.begin(false);
        groundOnly.add({ &sprites[1], cx, cy, 0, false, false, DrawLayer::Ground });
        groundOnly.add({ &sprites[1], cx + 4, cy + 2, 0, false, false, DrawLayer::Ground });
        groundOnly.finish();
        const SDL_Rect area{ -w / 2, 32 * 18 - h / 2, w, h };
        MapPlan planFlat, planOrdered, planGround;
        interleaved.resolve(planFlat, art, area, origin.x, origin.y, palette.data(), true);
        ordered.resolve(planOrdered, art, area, origin.x, origin.y, palette.data(), true);
        groundOnly.resolve(planGround, art, area, origin.x, origin.y, palette.data(), true);
        auto flat = image(w * 2, h * 2, 0), ref = image(w * 2, h * 2, 0), ground = image(w * 2, h * 2, 0),
             buildings = image(w * 2, h * 2, 0);
        auto justGround = image(w * 2, h * 2, 0);
        const SDL_Rect clip{ 0, 0, w * 2, h * 2 };
        std::vector<int16_t> flatBlocks(size_t(w * 2) * h * 2, -1), ordBlocks(size_t(w * 2) * h * 2, -1),
            twoBlocks(size_t(w * 2) * h * 2, -1);
        TileBatch b1, b2, b3, b4;
        planFlat.queue(b1, { flat.get(), area, 2, { &clip, 1 }, flatBlocks.data(), nullptr, -1 }, nullptr);
        b1.flush(2.f, 2.f);
        planOrdered.queue(b2, { ref.get(), area, 2, { &clip, 1 }, ordBlocks.data(), nullptr, -1 }, nullptr);
        b2.flush(2.f, 2.f);
        planFlat.queue(b3, { ground.get(), area, 2, { &clip, 1 }, twoBlocks.data(), buildings.get(), -1 }, nullptr);
        b3.flush(2.f, 2.f);
        planGround.queue(b4, { justGround.get(), area, 2, { &clip, 1 }, nullptr, nullptr, -1 }, nullptr);
        b4.flush(2.f, 2.f);
        require(pixels(flat.get()) == pixels(ref.get()) && flatBlocks == ordBlocks && flatBlocks == twoBlocks
                && pixels(flat.get()) != pixels(justGround.get()),
            "Flattened battle plan must preserve ground-before-buildings order with EXPAND_GROUND=0");
    }

    // Verify Environment::paintContacts() matches full-frame Environment::paint()
    // fighter contacts bit-for-bit, including transitive 3-fighter box merging.
    for (int k : { 2, 4 })
    {
        const SDL_Rect page{ -w / 2 - px, 32 * 18 - h / 2 - py, w + 2 * px, h + 2 * py };
        MapPlan plan;
        terrain.resolve(plan, art, page, origin.x, origin.y, palette.data(), true);
        auto full = image(page.w * k, page.h * k, 0);
        const SDL_Rect area{ 0, 0, full->w, full->h };
        std::vector<int16_t> blocks(size_t(area.w) * area.h, -1);
        TileBatch batch;
        lighting.beginScene(page.w, page.h, page.x, page.y);
        plan.queue(batch, { full.get(), page, k, { &area, 1 }, blocks.data(), nullptr, -1 }, &lighting);
        batch.flush(float(k), float(k));
        auto litA = image(w * k, h * k, 0), litB = image(w * k, h * k, 0);
        const SDL_Rect crop{ px * k, py * k, w * k, h * k };
        SDL_SetSurfaceBlendMode(full.get(), SDL_BLENDMODE_NONE);
        require(SDL_BlitSurface(full.get(), &crop, litA.get(), nullptr), "Copy litA");
        require(SDL_BlitSurface(full.get(), &crop, litB.get(), nullptr), "Copy litB");
        lighting.beginView(px, py);
        lighting.paint(litA.get(), float(k), float(k));
        SpriteDraw a, b, c;
        a.sprite = b.sprite = c.sprite = &sprites[2];
        a.hd = b.hd = c.hd = art.sample(sprites[2]);
        // Fighter a and b are disjoint; fighter c overlaps both to require transitive merging.
        a.x = w / 2 - 55;
        a.y = h / 2;
        b.x = w / 2 + 55;
        b.y = h / 2;
        c.x = w / 2;
        c.y = h / 2;
        const auto& feet = *sprites[2].hd->feet;
        const int effectX = w / 2 - 34, effectY = h / 2;
        lighting.battleEffect(effectX, effectY, glow);
        require(lighting.hasFighters(), "An effect alone must schedule the contact pass");
        auto pool = image(w * k, h * k, 0);
        SDL_SetSurfaceBlendMode(litA.get(), SDL_BLENDMODE_NONE);
        require(SDL_BlitSurface(litA.get(), nullptr, pool.get(), nullptr), "Copy terrain for effect");
        lighting.paintContacts(pool.get(), float(k), float(k), options, { 0, 0, w * k, h * k });
        const int u = effectX * k, v = effectY * k;
        require((pixel(pool.get(), u, v) & 255) > (pixel(litA.get(), u, v) & 255),
            "A cyan effect must light its ground receiver");
        require(pixel(pool.get(), 0, 0) == pixel(litA.get(), 0, 0), "An effect must stay local");
        lighting.clearFighters();
        require(!lighting.hasFighters(), "Effect lights must expire with the contact queue");
        auto dark = glow;
        dark.strength = 0;
        lighting.battleEffect(effectX, effectY, dark);
        require(!lighting.hasFighters(), "A disabled accent must leave the ground unlit");
        lighting.battleEffect(effectX, effectY, glow);
        lighting.fighter(a, feet);
        lighting.fighter(b, feet);
        lighting.fighter(c, feet);
        lighting.paint(litB.get(), float(k), float(k));
        lighting.clearFighters();
        lighting.battleEffect(effectX, effectY, glow);
        lighting.fighter(a, feet);
        lighting.fighter(b, feet);
        lighting.fighter(c, feet);
        const auto boxes = lighting.fighterBounds({ 0, 0, w, h });
        require(boxes.size() == 1, "Transitively overlapping battle fighters must merge into one contact box");
        const auto box = boxes.front();
        auto patch = image(box.w * k, box.h * k, 0);
        const SDL_Rect src{ box.x * k, box.y * k, box.w * k, box.h * k };
        SDL_SetSurfaceBlendMode(litA.get(), SDL_BLENDMODE_NONE);
        require(SDL_BlitSurface(litA.get(), &src, patch.get(), nullptr), "Extract contact patch");
        lighting.paintContacts(
            patch.get(), float(k), float(k), options, { 0, 0, box.w * k, box.h * k }, { box.x, box.y });
        SDL_SetSurfaceBlendMode(patch.get(), SDL_BLENDMODE_NONE);
        require(SDL_BlitSurface(patch.get(), nullptr, litA.get(), &src), "Write contact patch");
        require(pixels(litA.get()) == pixels(litB.get()),
            "Battle paintContacts patch must match full-frame Environment::paint() bit-for-bit");
        lighting.clearFighters();
    }
}

void worldTravel(Kit& kit, bool backgroundJobs)
{
    std::ofstream(kit.root / "pack.json") << R"({"version":1,"logicalTile":[36,18],"banks":{"world":4}})";
    fs::create_directories(kit.root / "art" / "travel");
    HdPack art;
    art.open("", kit.root.string());
    Picture sea(1, 0, 0, 36, 18, base), person(2, 0, 0, 20, 32, 0xffdc2929), wall(6, 0, 0, 4, 36, 0xff1e52df);
    Picture meadow(4, 0, 0, 36, 18, 0xff42832e);
    SpriteGroup sprites(4);
    auto make = [&](int slot, Picture& p, int x, int y)
    {
        auto& s = sprites[slot];
        s.hd = &p.record;
        s.anchorX = p.record.x = x;
        s.anchorY = p.record.y = y;
        s.surface = SDL_CreateSurface(p.record.width / 2, p.record.height / 2, SDL_PIXELFORMAT_ARGB8888);
        const auto name = "art/travel/" + std::to_string(slot);
        p.record.image = name + ".png";
        kit.save(name, p.draw.hd.image);
    };
    make(0, sea, 18, 9);
    make(1, person, 10, 30);
    make(2, wall, 2, 36);
    make(3, meadow, 18, 9);
    auto content = std::make_unique<GameContent>();
    content->building[101][101] = 4;
    auto settings = kit.options;
    settings.weather = Weather::Clear;
    Environment env;
    env.open(settings);
    Presenter presenter;
    SurfaceHandle screen;
    screen = SDL_CreateSurface(512, 320, SDL_PIXELFORMAT_ARGB8888);
    presenter.bindTarget(screen);
    MapScroll scroll(backgroundJobs);
    using WorldDraw = MapScroll::WorldDraw;
    auto draw = [&](int x, int y, TPosition shift)
    {
        auto surface = image(1024, 640, 0);
        require(scroll.drawWorld(*content, sprites, art, env, settings, presenter, x, y, 1, shift, 512, 320, 2)
                == WorldDraw::Ready,
            "Padded map render");
        presenter.execute(surface.get());
        return surface;
    };
    auto first = draw(100, 100, { });
    require(scroll.weather() == Weather::Clear, "Weather is available from the displayed frame");
    // Blue foreground covers the middle of the red traveller, whose
    // shoulder is still visible. Replay the entire map for a pixel oracle.
    auto full = image(1024, 640, 0);
    env.beginWorld(512, 320, 100, 100, 1);
    for (const auto& tile : worldPlacements(*content, sprites, 100, 100, 512, 320, 1, true))
    {
        SpriteDraw d;
        d.sprite = &sprites[tile.b];
        d.hd = art.sample(*d.sprite, tile.x, tile.y, true);
        d.x = 256 + (tile.y - tile.x) * 18;
        d.y = 160 + (tile.x + tile.y - 200) * 9;
        d.clip = { 0, 0, 512, 320 };
        env.place(d);
        executeSprite(d, full.get(), 2, 2);
    }
    env.finishMap();
    env.paint(full.get(), 2, 2);
    require(
        pixels(first.get()) == pixels(full.get()), "Cached actor, wall, shadow, and shore must match a full redraw");
    auto red = [](uint32_t c)
    {
        return (c >> 16 & 255) > (c & 255);
    };
    require(
        red(pixel(first.get(), 500, 300)) && !red(pixel(first.get(), 512, 300)), "Foreground depth at the traveller");
    auto hovered = image(1024, 640, 0);
    require(scroll.drawWorld(*content, sprites, art, env, settings, presenter, 100, 100, 1, { }, 512, 320, 2)
            == WorldDraw::Ready,
        "Reuse the world page under a floor cursor");
    presenter.mapCursor({ 256, 153 });
    presenter.execute(hovered.get());
    require(pixel(hovered.get(), 500, 294) != pixel(first.get(), 500, 294)
            && pixel(hovered.get(), 512, 322) != pixel(first.get(), 512, 322)
            && pixel(hovered.get(), 478, 306) != pixel(first.get(), 478, 306),
        "The cursor remains visible over the traveller, the wall and open water");
    auto mid = draw(100, 101, { 9, 5 });
    require(red(pixel(mid.get(), 512, 300)), "The wall must move away from the centered traveller");
    draw(100, 104, { });    // Schedule another page while the old one still covers the viewport.
    auto reverse = draw(100, 96, { });
    auto returned = draw(100, 100, { });
    require(
        pixels(returned.get()) == pixels(first.get()), "Returning across a pending page must restore the full scene");
    auto changeView = [&](int w, int h)
    {
        auto frame = image(2 * w, 2 * h, 0);
        require(scroll.drawWorld(*content, sprites, art, env, settings, presenter, 100, 100, 1, { }, w, h, 2)
                == WorldDraw::Ready,
            "Keep the fast renderer at every world zoom");
        presenter.execute(frame.get());
        return frame;
    };
    // Compare map-space features in neutral daylight. The golden horizon
    // intentionally follows the display edge at each zoom.
    settings.light = Sunlight::Day;
    auto wide = changeView(800, 450);
    auto close = changeView(512, 288);
    for (int y = 0; y < close->h; ++y)
        for (int x = 0; x < close->w; ++x)
            require(pixel(close.get(), x, y) == pixel(wide.get(), x + 288, y + 162),
                "Zoom must preserve map-space texture, occlusion and pivot");
    settings.light = kit.options.light;
    require(pixels(draw(100, 100, { }).get()) == pixels(first.get()), "Restore the old camera after zooming");
    scroll.reset();
    auto reference = draw(100, 96, { });
    require(pixels(reference.get()) == pixels(reverse.get()), "A direction reversal cannot reveal a clipped page");
    draw(100, 100, { });
    draw(80, 90, { });    // A jump must never display the pending page.
    scroll.reset();

    // The dissolve repeats the first world frame. Simulate weather changing
    // indoors with a live lighting clock and deterministic particle motion.
    draw(100, 100, { });
    HdMapCache scene;
    scene.begin(false);
    scene.add({ &sprites[3], 0, 32 * 18, 0, false, false, DrawLayer::Ground });
    scene.finish();
    std::array<uint8_t, 768> palette{ };
    auto enterScene = [&]
    {
        require(scroll.drawScene(scene, sprites, art, env, settings, presenter, { }, palette.data(), 32, 32, 1, 9, 0,
                    { }, 512, 320, 2),
            "Enter a subscene from the world");
        presenter.execute(full.get());
    };
    auto stepReturn = [&](int x, int y)
    {
        return scroll.drawWorld(*content, sprites, art, env, settings, presenter, x, y, 1, { }, 512, 320, 2, true);
    };
    auto returnWorld = [&](int x, int y)
    {
        auto result = stepReturn(x, y);
        require(result == WorldDraw::Pending, "Return must defer the first world bake");
        const auto start = SDL_GetTicks();
        while (result == WorldDraw::Pending && SDL_GetTicks() - start < 5000)
        {
            require(!presenter.commandCount() && scroll.weather() == Weather::Auto,
                "No partial weather or terrain may replace the held scene");
            if (backgroundJobs) SDL_Delay(1);
            result = stepReturn(x, y);
        }
        require(result == WorldDraw::Ready, "Deferred world did not finish");
        auto surface = image(1024, 640, 0);
        presenter.execute(surface.get());
        return pixels(surface.get());
    };
    enterScene();
    settings.fixedTime.reset();
    settings.motionTime = kit.options.fixedTime;
    settings.weather = Weather::Rain;
    const auto arrival = returnWorld(100, 100);
    require(scroll.weather() == Weather::Rain, "First frame back from a subscene must use current weather");
    require(scroll.active(), "Stationary rain must keep requesting frames between relights");
    settings.motionTime = *kit.options.fixedTime + 16;
    require(arrival != pixels(draw(100, 100, { }).get()), "Rain stalled on a resident terrain page");
    settings.motionTime = kit.options.fixedTime;
    scroll.reset();
    require(arrival == pixels(draw(100, 100, { }).get()),
        "First world frame after a subscene must match a fresh rainy draw");

    // Seed the last visible motion time, then let the live clock resume it.
    // Neither time in battle nor time spent advancing the job should leak in.
    require(scroll.drawBattle(scene, sprites, art, env, settings, presenter, { }, palette.data(), 32, 32, 512, 320, 2),
        "Enter battle from the world");
    presenter.clear(screen);
    settings.motionTime.reset();
    const auto resumed = returnWorld(100, 100);
    scroll.reset();
    settings.motionTime = *kit.options.fixedTime + 33;
    require(resumed == pixels(draw(100, 100, { }).get()), "World particle phase jumped after battle");

    enterScene();
    const auto jumped = returnWorld(80, 90);
    scroll.reset();
    require(jumped == pixels(draw(80, 90, { }).get()), "A distant exit reused the previous world layout");
    enterScene();
    require(stepReturn(80, 90) == WorldDraw::Pending, "Start a return before resizing");
    const auto resized = changeView(512, 288);
    scroll.reset();
    require(pixels(resized.get()) == pixels(changeView(512, 288).get()), "Resize must discard a pending return");

    scroll.reset();
    settings = kit.options;
    settings.weather = Weather::Auto;
    settings.fixedTime = 239999;
    draw(100, 100, { });
    require(scroll.weather() == Weather::Clear, "Expected clear skies before entering the scene");
    enterScene();
    settings.fixedTime = 245000;
    const auto forecast = returnWorld(100, 100);
    require(scroll.weather() == Weather::Rain, "Automatic forecast did not advance during the scene visit");
    scroll.reset();
    require(forecast == pixels(draw(100, 100, { }).get()), "First frame must include the current forecast blend");
    enterScene();
    require(stepReturn(100, 100) == WorldDraw::Pending, "Start a return before interrupting the dissolve");
    require(forecast == pixels(draw(100, 100, { }).get()), "Interrupted dissolve must finish the same world job");
    scroll.reset();
    settings = kit.options;
    settings.weather = Weather::Clear;

    if (!backgroundJobs)
    {
        // Keep the visible weather and pixels coherent while a rainy page
        // is being drawn. No row of a partial bake should leak through.
        draw(100, 100, { });
        settings.weather = Weather::Rain;
        auto old = draw(100, 103, { });    // predict (100,104)
        require(scroll.weather() == Weather::Clear, "A submitted page cannot replace the frame being drawn");
        // A fast machine can finish within the submission budget and
        // publish at the first follow-up. Test coherence, not CPU speed.
        int passes = 0;
        for (; passes < 64; ++passes)
        {
            auto partial = draw(100, 103, { });
            if (scroll.weather() == Weather::Rain) break;
            require(scroll.weather() == Weather::Clear && pixels(partial.get()) == pixels(old.get()),
                "Only complete relights can be displayed");
        }
        require(passes < 64, "A sliced relight did not finish in 64 frames");
        auto rainy = draw(100, 104, { });
        require(scroll.weather() == Weather::Rain, "Publish the finished weather with its page");
        scroll.reset();
        require(pixels(rainy.get()) == pixels(draw(100, 104, { }).get()),
            "Sliced lighting and rain must match a single complete pass");
        scroll.reset();
        // Shift far enough to require an immediate full page. Different
        // land and water stripes make copying from the wrong row visible.
        for (int x = 45; x < 155; ++x)
            for (int y = 45; y < 155; ++y)
                if ((x * 7 + y * 3) % 11 < 5) content->earth[x][y] = 6;
        settings.weather = Weather::Clear;
        for (const auto delta : std::array<TPosition, 8>{
                 { { 8, 0 }, { -8, 0 }, { 0, 8 }, { 0, -8 }, { 4, 4 }, { -4, -4 }, { 4, -4 }, { -4, 4 } } })
        {
            draw(100, 100, { });
            auto moved = draw(100 + delta.x, 100 + delta.y, { });
            scroll.reset();
            auto clean = draw(100 + delta.x, 100 + delta.y, { });
            require(pixels(moved.get()) == pixels(clean.get()), "Scrolled strips differ from a fresh terrain page");
            scroll.reset();
        }
    }
    scroll.reset();
    settings.weather = Weather::Auto;
    settings.fixedTime = 239999;
    draw(100, 100, { });
    require(scroll.weather() == Weather::Clear, "Classic weather before the boundary");
    settings.fixedTime = 245000;
    const auto transition = draw(100, 100, { });
    require(scroll.weather() == Weather::Rain, "Stationary map must advance its forecast");
    scroll.reset();
    require(pixels(transition.get()) == pixels(draw(100, 100, { }).get()), "Relit forecast differs from fresh page");
    settings.weather = Weather::Storm;
    settings.fixedTime = 4500;
    const auto flash = draw(100, 100, { });
    scroll.reset();
    require(pixels(flash.get()) == pixels(draw(100, 100, { }).get()), "Resident lightning differs from fresh page");
    // Keep particle motion deterministic without disabling predictive
    // walking. Compare the first turn beyond each edge of a cold crop
    // to a complete page at the same clock and sun bearing.
    settings.light = Sunlight::Golden;
    settings.weather = Weather::Rain;
    settings.motionTime = kit.options.fixedTime;
    for (auto [dx, dy] : std::array<TPosition, 4>{ { { 3, 0 }, { -3, 0 }, { 0, 3 }, { 0, -3 } } })
    {
        scroll.reset();
        settings.fixedTime = kit.options.fixedTime;
        draw(100, 100, { });
        auto expected = draw(100 + dx, 100 + dy, { });
        scroll.reset();
        settings.fixedTime.reset();
        draw(100, 100, { });
        require(pixels(draw(100 + dx, 100 + dy, { }).get()) == pixels(expected.get()),
            "Crossing a partial page exposed an unlit pixel");
    }
    scroll.reset();
    sprites[0].hd = nullptr;
    require(scroll.drawWorld(*content, sprites, art, env, settings, presenter, 100, 100, 1, { }, 512, 320, 2)
            == WorldDraw::Fallback,
        "A missing replacement must use the ordinary fallback renderer");
}

void ownership(Kit& kit)
{
    Environment env;
    auto options = kit.options;
    env.open(options);
    Picture lake(1, 0, 0, 80, 45), stale(3, 4, 6, 14, 9), wall(6, 28, 8, 20, 20), player(2, 28, 8, 20, 20);
    stale.record.source = 77;
    CachedSprite fallback;
    fallback.surface = SDL_CreateSurface(2, 2, SDL_PIXELFORMAT_INDEX8);
    fallback.coverage = { 1, 0, 0, 1 };
    SpriteDraw legacy;
    legacy.sprite = &fallback;
    legacy.x = legacy.y = 1;
    env.beginScene(80, 45, 0, 0);
    env.place(lake.draw);
    env.place(stale.draw);
    env.place(legacy);
    env.place(wall.draw);
    env.beginView(0, 0);
    auto terrain = paint(env);
    require(terrain[16 * 160 + 10] == base, "Stale source must shield underlying water");
    require(terrain[4 * 160 + 4] == base && terrain[4 * 160 + 6] != base, "Preserve original indexed coverage");
    std::vector<int16_t> blocks(160 * 90, 0);
    for (int y = 0; y < 90; ++y) std::fill_n(blocks.data() + 160 * y + 52, 24, 120);
    const auto original = blocks;
    auto& draw = player.draw;
    draw.blocks = blocks.data();
    draw.blockScale = 2;
    draw.blockWidth = 160;
    draw.blockHeight = 90;
    draw.depth = 100;
    draw.alpha = 100;
    env.player(draw);
    auto standing = paint(env);
    require(standing[34 * 160 + 60] == terrain[34 * 160 + 60], "An occluded player displaced the wall");
    require(standing[34 * 160 + 88] != terrain[34 * 160 + 88], "Wall tint leaked onto a visible player");
    require(blocks == original, "Environment mutated the scene block map");
    require(terrain == paint(env), "Moving actor left a persistent mark");
    // A changed day angle invalidates cached shadows. A new weather clock
    // alone must not change the original placements.
    options.light = Sunlight::Cycle;
    options.fixedTime = 120000;
    env.setOptions(options);
    require(!env.hasScene(), "Shadow projection must follow the daylight cycle");
}

void detailsAndWorld(Kit& kit)
{
    auto options = kit.options;
    Environment env;
    env.open(options);
    Picture lake(1, 0, 0, 80, 45), plant(5, 30, 20, 8, 7), snow(7, 0, 0, 80, 45);
    SpriteGroup sprites(2);
    sprites[1].hd = &lake.record;
    int16_t tiles[6][64][64]{ };
    tiles[0][4][8] = 2;
    env.layout(tiles, sprites);
    env.beginScene(80, 45, 0, 0);
    env.place(lake.draw);
    auto replacement = env.place(plant.draw, 4, 8, DrawLayer::Building);
    require(replacement.image && replacement.source.x == 640 && replacement.source.y == 112, "Wrong lotus arrangement");
    require(!env.place(plant.draw, 4, 9, DrawLayer::Building).image, "A dry tile unexpectedly grew a lotus");
    require(!env.place(plant.draw, 4, 8, DrawLayer::Event).image, "An elevated event was replaced");
    options.details = false;
    env.setOptions(options);
    env.beginScene(80, 45, 0, 0);
    require(
        !env.place(plant.draw, 4, 8, DrawLayer::Building).image, "Disabling details must restore the original plant");
    env.beginView(0, 0);
    env.beginWorld(80, 45, 13, 14, 2501);
    require(env.collectingWorld(), "World must replace the scene");
    env.place(snow.draw);
    env.finishMap();
    require(env.weather() == Weather::Snow, "Snow cover must drive automatic weather");
    paint(env);
    env.beginWorld(80, 45, 13, 14, 2501);
    require(!env.collectingWorld() && env.worldBackdrop(160, 90), "Warm viewport cache miss");
    require(!env.worldBackdrop(320, 180), "Cached frame must have the correct output dimensions");
    env.beginWorld(80, 45, 13, 14, 2502);
    require(env.collectingWorld() && !env.worldBackdrop(160, 90), "Actor change must invalidate the backdrop");
    env.place(snow.draw);
    env.finishMap();
    env.beginWorld(80, 45, 13, 15, 2502);
    require(env.collectingWorld(), "Camera movement must invalidate the backdrop");
}

void toggleCachedLotus(Kit& kit)
{
    // No replanning of placements or camera move between the three draws.
    std::ofstream(kit.root / "pack.json") << R"({"version":1,"logicalTile":[36,18],"banks":{"scene":2}})";
    fs::create_directories(kit.root / "art" / "fixture");
    Picture pond(1, 0, 0, 36, 18), plant(5, 0, 0, 8, 7);
    plant.record.image = "art/fixture/plant.png";
    kit.save("art/fixture/plant", plant.draw.hd.image);
    HdPack hd;
    hd.open("", kit.root.string());
    Environment env;
    env.open(kit.options);
    SpriteGroup sprites(2);
    sprites[1].hd = &pond.record;
    int16_t tiles[6][64][64]{ };
    tiles[0][0][0] = 2;
    env.layout(tiles, sprites);
    HdMapCache cache;
    cache.configure(80, 45, 160);
    cache.begin(false);
    cache.add({ &plant.sprite, 0, 0, 42, false, true, DrawLayer::Building });
    cache.finish();
    auto ground = image(cache.width * 2, cache.height * 2, base);
    std::vector<int16_t> blocks(ground->w * ground->h);
    std::array<uint8_t, 768> palette{ };
    auto render = [&](Environment* layer)
    {
        cache.render(hd, ground.get(), nullptr, blocks.data(), palette.data(), { -40, -22, 80, 45 }, 0, 0, layer);
        return pixels(ground.get());
    };
    auto original = render(nullptr);
    const auto depth = blocks;
    require(std::count(depth.begin(), depth.end(), 42) == 16 * 14, "Original footprint for test plant");
    require(render(&env) != original && blocks == depth, "Lotus must change color but preserve original depth");
    auto options = kit.options;
    options.enabled = false;
    env.setOptions(options);
    require(render(nullptr) == original && blocks == depth, "Disabling the kit must restore every cached pixel");
    options.enabled = true;
    options.details = false;
    env.setOptions(options);
    require(render(&env) == original && blocks == depth, "Disabling artwork must restore the original plant");
}

void worldRelief(Kit& kit)
{
    Environment env;
    auto options = kit.options;
    options.light = Sunlight::Night;
    options.details = false;
    options.weather = Weather::Clear;
    env.open(options);
    Picture grass(4, 0, 0, 80, 45, base), feature(8, 20, 10, 30, 20), village(9, 20, 10, 30, 20);
    auto render = [&](Picture& pic)
    {
        env.invalidate();
        env.beginWorld(80, 45, 13, 14, 2501);
        env.place(grass.draw);
        env.place(pic.draw);
        env.finishMap();
        return paint(env);
    };
    const auto first = render(feature);
    require(first == render(feature), "Relief must be repeatable on a cold draw");
    require(first[32 * 160 + 65] != first[32 * 160 + 50], "Raised edge and ground must respond differently");
    require(first[32 * 160 + 85] != first[32 * 160 + 65], "Water in a landmark has its own light response");
    const auto lit = render(village);
    const auto center = lit[31 * 160 + 61];
    require(
        ((center >> 16) & 255) > 200 && ((center >> 8) & 255) > 100, "Pivot-relative windows must emit amber light");
    feature.record.width += 2;
    require(render(feature)[32 * 160 + 65] == base, "Mismatched relief must protect the visible replacement");
}

void bridgeShadow(Kit& kit)
{
    Environment env;
    auto options = kit.options;
    options.details = false;
    options.weather = Weather::Clear;
    env.open(options);
    Picture river(1, 0, 0, 80, 45), deck(12, 6, 14, 55, 6), road(13, 6, 14, 55, 6), bank(4, 45, 0, 35, 45);
    auto render = [&](Picture& surface)
    {
        env.invalidate();
        env.beginWorld(80, 45, 13, 14, 2501);
        for (auto* p : { &river, &surface, &bank }) env.place(p->draw);
        env.finishMap();
        return paint(env);
    };
    const auto crossing = render(deck), plain = render(road);
    int changes = 0;
    for (int i = 0; i < int(crossing.size()); ++i)
    {
        if (crossing[i] == plain[i]) continue;
        const int x = i % 160, y = i / 160;
        require(x < 90 && y >= 40 && y < 52, "Bridge shadow reached its deck, the bank or distant water");
        ++changes;
    }
    require(changes > 100, "The bridge must shade water below its planks");
}

void scenePlayerShadow(Kit& kit)
{
    auto options = kit.options;
    options.weather = Weather::Clear;
    options.reflections = false;
    Environment env;
    env.open(options);
    constexpr int w = 120, h = 90;
    Picture lawn(4, 0, 0, w, h), body(2, 68, 10, 16, 48, 0xffffffff);
    auto render = [&](bool player, bool npc)
    {
        env.beginScene(w, h, 0, 0);
        env.place(lawn.draw);
        if (npc) env.place(body.draw);
        env.beginView(0, 0);
        if (player) env.player(body.draw);
        auto out = image(w * 2, h * 2, base);
        env.paint(out.get(), 2, 2);
        return out;
    };
    auto clear = render(false, false), moving = render(true, false), stationary = render(false, true);
    // Across the middle of the golden-hour cast, the moving player should
    // have the same soft edge as a person baked into the terrain.
    int partial = 0;
    for (int x = 70; x < 133; ++x)
    {
        const auto red = [&](const Image& im)
        {
            return int(pixel(im.get(), x, 133) >> 16 & 255);
        };
        require(std::abs(red(moving) - red(stationary)) <= 3, "Scene player skipped the terrain shadow filter");
        const int shade = red(clear) - red(moving);
        if (shade > 2 && shade < 20) ++partial;
    }
    require(partial >= 4, "Scene player shadow needs a gradual edge");
}

void stanceContacts(Kit& kit)
{
    Environment env;
    auto options = kit.options;
    options.weather = Weather::Clear;
    options.reflections = false;
    env.open(options);
    int16_t tiles[2][64][64]{ };
    env.layout(tiles, { }, MapKind::Battle);
    constexpr int w = 240, h = 128, k = 4, x = 140, y = 36;
    Picture lawn(4, 0, 0, w, h), body(2, x, y, 48, 48, 0);
    lawn.draw.clip = { 0, 0, w, h };
    auto& im = body.draw.hd;
    im.x = 24;
    auto ink = [&](int u, int v, int width, int height)
    {
        SDL_Rect rect{ (u + im.x) * 2, (v + im.y) * 2, width * 2, height * 2 };
        require(SDL_FillSurfaceRect(im.image.get(), &rect, 0xffffffff), "Paint test silhouette");
    };
    using Foot = std::array<float, 2>;
    for (auto light : { Sunlight::Golden, Sunlight::Day, Sunlight::Night, Sunlight::Cycle })
    {
        options.light = light;
        env.setOptions(options);
        env.beginScene(w, h, 0, 0);
        env.place(lawn.draw);
        env.beginView(0, 0);
        auto terrain = image(w * k, h * k, base);
        env.paint(terrain.get(), k, k);
        auto render = [&](std::span<const Foot> feet, bool check = false)
        {
            env.clearFighters();
            auto actor = body.draw;
            env.fighter(actor, feet);
            auto out = image(w * k, h * k, 0xffffffff);
            env.paintContacts(out.get(), k, k, options, { 0, 0, w * k, h * k });
            if (check)
            {
                auto full = image(w * k, h * k, base);
                env.paint(full.get(), k, k);
                const auto box = env.fighterBounds({ 0, 0, w, h }).at(0);
                auto patch = image(box.w * k, box.h * k, 0);
                SDL_Rect src{ box.x * k, box.y * k, patch->w, patch->h };
                require(SDL_BlitSurface(terrain.get(), &src, patch.get(), nullptr), "Copy stance terrain");
                env.paintContacts(patch.get(), k, k, options, { 0, 0, patch->w, patch->h }, { box.x, box.y });
                auto expected = pixels(terrain.get());
                for (int j = 0; j < patch->h; ++j)
                    std::copy_n(&pixel(patch.get(), 0, j), patch->w, expected.begin() + (src.y + j) * w * k + src.x);
                require(expected == pixels(full.get()), "Cropped stance must match full battle lighting");
            }
            return out;
        };
        const bool sunny = light == Sunlight::Golden || light == Sunlight::Day;
        for (int facing : { -1, 1 })
        {
            im.y = 36;
            SDL_FillSurfaceRect(im.image.get(), nullptr, 0);
            const Foot front{ float(16 * facing), 6 }, back{ -front[0], -6 };
            const std::array<Foot, 2> feet{ back, front };
            auto blank = render(feet);
            for (auto foot : feet) ink(int(foot[0]) - 3, int(foot[1]) - 5, 6, 5);
            auto cast = render(feet, true);
            const auto data = env.gpuBattleContacts(options);
            std::vector<SDL_Vertex> vertices;
            std::vector<int> indices;
            data.fighters.at(0).appendShadow(data.bearing, vertices, indices);
            require(!indices.empty(), "Missing GPU stance geometry");
            for (const auto& foot : feet)
            {
                const float edge = foot[0] + (foot[0] < 0 ? 3.f : -3.f);
                require(std::ranges::any_of(vertices,
                            [&](const SDL_Vertex& v)
                            {
                                return v.position.x == x + edge && v.position.y == y + foot[1]
                                    && v.tex_coord.y == (im.y + foot[1]) / 48.f;
                            }),
                    "GPU shadow must project each shoe from its own sole");
            }
            float root = 0, tip = 0;
            for (const auto& v : vertices)
            {
                require(v.tex_coord.y <= 42.f / 48, "GPU cast projected below the feet");
                if (v.tex_coord.y == 0) tip = v.color.a;
                if (v.tex_coord.y == 42.f / 48) root = v.color.a;
            }
            require(tip > 0 && tip < root, "GPU shadow must fade towards the head");
            // The lower strip collapses at the rear shoe. The surviving
            // triangle must use the sole UV on either side of the stance.
            for (size_t i = 0; i < indices.size(); i += 3)
            {
                const auto p = vertices.at(indices[i]).position;
                const auto q = vertices.at(indices[i + 1]).position;
                const auto r = vertices.at(indices[i + 2]).position;
                if ((q.x - p.x) * (r.y - p.y) == (q.y - p.y) * (r.x - p.x)) continue;
                for (int j = 0; j < 3; ++j)
                {
                    const auto& v = vertices.at(indices[i + j]);
                    if (v.position.y == y + back[1])
                        require(v.tex_coord.y <= (im.y + back[1]) / 48.f, "GPU triangle sampled below the rear boot");
                }
            }
            if (sunny)
                for (auto foot : feet)
                    for (int edge : { -2, 0, 2 })
                    {
                        const int u = (x + int(foot[0]) + edge) * k, v = (y + int(foot[1])) * k;
                        require(pixel(cast.get(), u, v) < pixel(blank.get(), u, v), "Detached boot or pinched heel");
                        require(pixel(cast.get(), u, v - 1) == pixel(blank.get(), u, v - 1), "Boot cast toward sun");
                    }
            SDL_FillSurfaceRect(im.image.get(), nullptr, 0);
            const std::array<Foot, 1> single{ front };
            blank = render(single);
            ink(-20, 7, 40, 5);
            require(pixels(render(single).get()) == pixels(blank.get()), "Low blade projected above sole");
            ink(int(front[0]) - 3, 1, 6, 5);
            cast = render(single);
            // Sample just inside the shoe edge where cast and contact meet.
            const int u = (x + int(front[0]) + 2) * k, v = (y + 6) * k;
            if (sunny) require(pixel(cast.get(), u, v) < pixel(blank.get(), u, v), "Detached single support");
        }
        im.y = 123;
        SDL_FillSurfaceRect(im.image.get(), nullptr, 0);
        auto air = render({ });
        require(pixel(air.get(), x * k, y * k) != 0xffffffff, "Leap lost diffuse ground shade");
        ink(-6, -123, 12, 48);
        auto leap = render({ }, true);
        if (sunny)
        {
            const float bx = light == Sunlight::Day ? .25f : -1.f;
            const float by = light == Sunlight::Day ? .1875f : .375f;
            for (int height : { 0, 60, 80, 118 })
            {
                const int u = int((x + bx * height) * k), v = int((y + by * height) * k);
                require((pixel(leap.get(), u, v) < pixel(air.get(), u, v)) == (height >= 75),
                    "Airborne cast must preserve painted clearance and the high tip");
            }
        }
    }
}

void battleShadowCoverage(Kit& kit)
{
    Environment env;
    auto options = kit.options;
    options.weather = Weather::Clear;
    options.reflections = false;
    options.light = Sunlight::Golden;
    kit.surfaces(R"({"id":25,"source":25,"family":"evergreen","size":[120,132],"sole":131})");
    env.open(options);
    fs::remove(kit.root / "surfaces.json");
    int16_t tiles[2][64][64]{ };
    env.layout(tiles, { }, MapKind::Battle);
    constexpr int w = 160, h = 96;
    Picture lawn(4, 0, 0, w, h), tree(25, 86, -24, 60, 66), body(2, 100, 45, 32, 44), narrow(2, 100, 45, 8, 44);
    body.draw.hd.x = 16;
    narrow.draw.hd.x = 4;
    body.draw.hd.y = narrow.draw.hd.y = 44;
    const std::array<std::array<float, 2>, 1> feet{ { { 0, 0 } } };
    auto setup = [&](bool canopy)
    {
        env.beginScene(w, h, 0, 0);
        env.place(lawn.draw);
        if (canopy) env.place(tree.draw);
        env.beginView(0, 0);
    };
    auto render = [&](std::initializer_list<SpriteDraw> actors)
    {
        env.clearFighters();
        for (auto actor : actors) env.fighter(actor, feet);
        auto out = image(w, h, 0xffffffff);
        env.paintContacts(out.get(), 1, 1, options, { 0, 0, w, h });
        return pixels(out.get());
    };
    setup(false);
    auto other = body.draw;
    other.x += 5;
    const auto single = render({ body.draw }), shifted = render({ other });
    const auto both = render({ body.draw, other });
    require(single == render({ body.draw, body.draw }), "Duplicate fighter darkened its shadow or contact");
    require(both == render({ other, body.draw }), "Fighter shade changed with draw order");
    const int overlap = 54 * w + 76;
    require(single[overlap] != 0xffffffff && shifted[overlap] != 0xffffffff
            && both[overlap] == std::min(single[overlap], shifted[overlap]),
        "Casts must keep only the stronger shadow");
    const auto thin = render({ narrow.draw });
    require(thin[52 * w + 81] < thin[55 * w + 81] && thin[52 * w + 81] < thin[49 * w + 81],
        "Thin cast must have a soft core along the sun direction");
    require(thin == render({ narrow.draw, narrow.draw }), "Duplicate fallback oval stacked");
    const auto open = env.gpuBattleContacts(options);
    auto fighter = open.fighters.at(0);
    fighter.image = body.draw.hd;
    auto weights = [&](int width, int bearing)
    {
        fighter.image.source.w = width * 2;
        std::array<float, 2> alpha{ };
        for (int i = 0; i < 2; ++i)
        {
            std::vector<SDL_Vertex> vertices;
            std::vector<int> indices;
            fighter.appendShadow(bearing, vertices, indices, i == 1);
            for (const auto& v : vertices) alpha[i] = std::max(alpha[i], v.color.a);
            if (i && !vertices.empty())
                require((vertices[1].position.x - vertices[0].position.x) * bearing > 0,
                    "Fallback oval did not rotate with the sun");
        }
        return alpha;
    };
    for (int bearing : { -8, 8 })
    {
        const auto thinWeights = weights(8, bearing), partial = weights(12, bearing), wide = weights(32, bearing);
        require(thinWeights[0] == 0 && thinWeights[1] == 1 && partial[0] > 0 && partial[0] < 1 && partial[1] == 1
                && wide[0] == 1 && wide[1] == 0,
            "GPU silhouette-to-oval transition");
    }
    setup(true);
    const auto shaded = render({ body.draw });
    require(shaded[overlap] == 0xffffffff, "Fighter darkened a stronger tree shadow");
    require(shaded[45 * w + 100] != 0xffffffff, "Canopy shade erased the boot contact");
    require(env.gpuBattleContacts(options).terrainId != open.terrainId,
        "Changing terrain at the same camera must invalidate the GPU shadow mask");
    std::vector<uint32_t> ground, existing, reflections;
    bool reflective{ };
    require(env.buildBattleContactMasks({ 0, 0, w, h }, options, ground, existing, reflections, reflective)
            && (existing[overlap] >> 24) > 200 && (ground[45 * w + 100] >> 24) == 255,
        "GPU mask must preserve canopy coverage and allow ground contacts");
    const auto expectedMask = existing;
    env.beginMapArea({ 0, 0, w, h }, options, MapKind::Battle, true);
    env.place(lawn.draw);
    env.place(tree.draw);
    env.beginView(0, 0);
    require(render({ body.draw }) == shaded, "Scrolling battle used unfiltered terrain shade");
    require(env.buildBattleContactMasks({ 0, 0, w, h }, options, ground, existing, reflections, reflective)
            && existing == expectedMask,
        "GPU contact mask differs on a scrolling battle page");
}

void overcastContacts(Kit& kit)
{
    Environment env;
    auto options = kit.options;
    env.open(options);
    int16_t tiles[2][64][64]{ };
    env.layout(tiles, { }, MapKind::Battle);
    Picture lawn(4, 0, 0, 80, 45), body(2, 45, 18, 20, 32);
    body.draw.hd.x = 10;
    body.draw.hd.y = 31;
    const std::array<std::array<float, 2>, 2> feet{ { { -8, 0 }, { 8, 0 } } };
    auto render = [&](Weather weather)
    {
        options.weather = weather;
        env.setOptions(options);
        env.beginScene(80, 45, 0, 0);
        env.place(lawn.draw);
        env.beginView(0, 0);
        auto actor = body.draw;
        env.fighter(actor, feet);
        if (weather == Weather::Clear)
            require(actor.mixAlpha > 0 && actor.mixAlpha <= 10 && (actor.mixColor & 255) < (actor.mixColor >> 16 & 255),
                "Golden sunlight should only slightly warm the fighter");
        else
            require(actor.mixAlpha > 0 && actor.mixAlpha <= 12 && (actor.mixColor & 255) > (actor.mixColor >> 16 & 255),
                "Overcast fighters need a subtle cool tint");
        auto out = image(160, 90, 0xffffffff);
        env.paintContacts(out.get(), 2, 2, options, { 0, 0, 160, 90 });
        actor.mixAlpha = 51;
        actor.mixColor = 0xffcc0000;
        env.fighter(actor, feet);
        require(actor.mixAlpha == 51 && actor.mixColor == 0xffcc0000, "Weather replaced a hit flash");
        return out;
    };
    auto clear = render(Weather::Clear), mist = render(Weather::Mist), rain = render(Weather::Rain);
    require(
        pixel(mist.get(), 90, 28) < pixel(clear.get(), 90, 28) && pixel(rain.get(), 90, 28) < pixel(mist.get(), 90, 28),
        "Diffuse footprint must strengthen as sun fades");
    auto storm = render(Weather::Storm);
    require(pixel(storm.get(), 90, 28) <= pixel(rain.get(), 90, 28), "Storm lost diffuse contact shading");
    const auto cast = pixel(mist.get(), 42, 54) & 255;
    require(cast < 220 && cast > (pixel(clear.get(), 42, 54) & 255), "Mist lost the softened directional shadow");

    options.weather = Weather::Clear;
    options.light = Sunlight::Day;
    env.setOptions(options);
    env.beginScene(100, 45, 0, 0);
    Picture room(3, 60, 0, 40, 45);
    env.place(lawn.draw);
    env.place(room.draw);
    env.beginView(10, 0);
    auto actor = body.draw;
    env.fighter(actor, feet);
    require(!actor.mixAlpha, "Clear daylight must retain native colors outdoors");
    const std::array<std::array<float, 2>, 2> shifted{ { { 2, 0 }, { 10, 0 } } };
    env.fighter(actor, shifted);
    require(actor.mixAlpha > 0, "Room lookup must include the view offset and both feet");
    actor = body.draw;
    actor.x = -30;
    env.fighter(actor, feet);
    require(!actor.mixAlpha, "Off-map feet must not sample a neighboring row");
    options.light = Sunlight::Night;
    env.setOptions(options);
    actor = body.draw;
    env.fighter(actor, shifted);
    require(actor.mixAlpha == 23 && actor.mixColor == 0xff122559, "Room tint replaced night lighting");
}

void wallProjection(Kit& kit)
{
    Environment env;
    auto options = kit.options;
    options.weather = Weather::Clear;
    env.open(options);
    Picture lawn(4, 0, 0, 80, 45), wall(6, 40, -24, 18, 40, 0);
    auto render = [&](bool cap, bool gap)
    {
        for (int x = 0; x < biome::wallSpan; ++x)
            for (int y = 0; y < 80; ++y)
                pixel(wall.draw.hd.image.get(), x, y)
                    = y >= x / 2 + (cap ? std::max(0, 15 - x) : 0) && y <= 60 + x / 2 ? 0xffffffff : 0;
        env.beginScene(80, 45, 0, 0);
        env.place(lawn.draw);
        env.place(wall.draw);
        auto next = wall.draw;
        next.x += 18;
        next.y += 9;
        if (!gap) env.place(next);
        env.beginView(0, 0);
        return paint(env);
    };
    auto wallProfile = [&](int width, int start)
    {
        std::string contacts;
        for (int x = 0; x < width; ++x)
        {
            if (x) contacts += ',';
            const int u = x - start;
            contacts += std::to_string(u >= 0 && u < biome::wallSpan ? 60 + u / 2 : -1);
        }
        kit.surfaces(R"({"id":6,"source":6,"family":"brick","size":[)" + std::to_string(width)
            + R"(,80],"sole":77,"face":[)" + std::to_string(start) + R"(,60],"contact":[)" + contacts + "]}");
        env.open(options);
    };
    const auto unprofiled = render(false, false);
    wallProfile(biome::wallSpan, 0);
    auto straight = render(false, false), capped = render(true, false), gap = render(true, true);
    require(straight != unprofiled, "Wall geometry must come from the registered profile");
    int changed = 0;
    for (int y = 0; y < 90; ++y)
        for (int x = 0; x < 76; ++x)
        {
            const int i = y * 160 + x;
            require(straight[i] == capped[i], "A cap corner broke the straight wall shadow");
            changed += gap[i] != capped[i];
        }
    require(changed > 100, "A missing wall bay must open a gap in the shadow");

    // Wide roofed walls (like GARDEN 874) carry overhanging eaves and a rear
    // side return outside their 18x9 straight face. Neither may create darker
    // overlap bands across adjacent bays or phantom shadows behind the wall.
    wallProfile(60, 12);
    Picture roofed(6, 34, -24, 30, 40, 0);
    for (int x = 0; x < 60; ++x)
        for (int y = 0; y < 80; ++y)
        {
            const bool front = x >= 12 && x < 48 && y >= (x - 12) / 2 && y <= 60 + (x - 12) / 2;
            const bool eave = x < 12 && y >= 4 && y <= 14;
            const bool ret = x >= 48 && y >= 18 - (x - 48) / 2 && y <= 78 - (x - 48) / 2;
            pixel(roofed.draw.hd.image.get(), x, y) = front || eave || ret ? 0xffffffff : 0;
        }
    env.beginScene(80, 45, 0, 0);
    env.place(lawn.draw);
    env.place(roofed.draw);
    auto nextRoofed = roofed.draw;
    nextRoofed.x += 18;
    nextRoofed.y += 9;
    env.place(nextRoofed);
    env.beginView(0, 0);
    auto roofedOut = paint(env);
    for (int y = 0; y < 90; ++y)
        for (int x = 0; x < 68; ++x)
            require(roofedOut[y * 160 + x] == straight[y * 160 + x],
                "Overhanging eaves or return faces polluted the straight wall shadow");

    fs::remove(kit.root / "surfaces.json");
    env.open(options);
    Picture frame(5, 46, 5, 10, 22);
    frame.record.y = 28;
    require(!env.wallHanging(&wall.record, &frame.record, 4, 14), "A high anchor alone must not mount a prop");
    auto mounted = [&](bool show)
    {
        env.beginScene(80, 45, 0, 0);
        env.place(lawn.draw);
        Picture panel(6, 40, 0, 24, 34);
        env.place(panel.draw);
        if (show) env.place(frame.draw, 0, 0, DrawLayer::Mounted);
        env.beginView(0, 0);
        return paint(env);
    };
    require(mounted(false) == mounted(true), "Mounted art should inherit wall light and cast no floor shadow");
}

void wallLighting(Kit& kit)
{
    Environment env;
    auto options = kit.options;
    options.light = Sunlight::Night;
    env.open(options);
    Picture left(6, 0, 0, 40, 45), right(6, 40, 0, 40, 45), rack(10, 38, 22, 1, 1), torch(11, 38, 22, 1, 1);
    auto render = [&](Picture* light)
    {
        env.beginScene(80, 45, 0, 0);
        env.place(left.draw);
        if (light) env.place(light->draw);
        env.place(right.draw);
        env.beginView(0, 0);
        return paint(env);
    };
    const auto dark = render(nullptr), candles = render(&rack), mounted = render(&torch);
    const int behind = 44 * 160 + 72, front = 44 * 160 + 88;
    require(candles[behind] != dark[behind], "Candle rack must cast on the wall behind it");
    require(candles[front] == dark[front], "An opaque foreground wall must block an interior flame");
    require(mounted[front] != dark[front], "Mounted torch must illuminate adjoining wall pieces");

    // Adjacent animation frames can share an emitter. Moving it or
    // changing its power or mounting must still repaint the old halo.
    Environment rolling;
    rolling.shareKit(env, MapKind::Scene);
    Picture flicker(10, 38, 22, 2, 3, 0xff9a4121), moved(10, 22, 22, 2, 3, 0xff9a4121);
    auto page = [&](Environment& target, Picture& lamp, int x, bool reuse)
    {
        const SDL_Rect area{ x, 0, 80, 45 };
        target.beginMapArea(area, options, MapKind::Scene, reuse);
        int order = 0;
        for (const auto* p : { &left, &lamp, &right })
        {
            auto d = p->draw;
            d.x -= x;
            target.place(d, -1, -1, DrawLayer::Unspecified, order++);
        }
        while (!target.rasterMapRows(9)) { }
        while (!target.finishMap(nullptr, 13)) { }
        auto out = image(160, 90, base);
        target.shadeMap(out.get(), 2, area, area, options);
        return pixels(out.get());
    };
    auto compare = [&](Picture& lamp, int x)
    {
        auto fresh = page(env, lamp, x, false);
        require(page(rolling, lamp, x, true) == fresh, "An animated light left stale illumination on a rolling page");
        return fresh;
    };
    compare(rack, 0);
    compare(flicker, 0);
    const auto shifted = compare(rack, 3);
    const int nearOld = 44 * 160 + 60, beyondWall = 44 * 160 + 82;
    require(compare(moved, 3)[nearOld] != shifted[nearOld], "Moving the light must move the halo");
    compare(flicker, 3);
    require(compare(torch, 3)[beyondWall] != shifted[beyondWall], "Changing the light mounting must update its halo");
    // The traveller crosses the edge of the wall that blocks the rack.
    // Compare a separate terrain light batch with a single shaded patch.
    const SDL_Rect area{ 0, 0, 80, 45 };
    Picture actor(2, 35, 19, 10, 7);
    std::vector<int16_t> blocks(160 * 90);
    auto& draw = actor.draw;
    draw.blocks = blocks.data();
    draw.blockWidth = 160;
    draw.blockHeight = 90;
    draw.blockScale = 2;
    draw.depth = 1;
    Environment patch;
    patch.shareKit(env, MapKind::Scene);
    for (auto* lamp : { &torch, &rack })
    {
        compare(*lamp, 0);
        NightLights lamps;
        auto terrain = image(160, 90, base);
        env.shadeMap(terrain.get(), 2, area, area, options, nullptr, nullptr, nullptr, nullptr, &lamps);
        auto withActor = [&](bool deferred)
        {
            auto out = image(160, 90, base);
            executeSprite(draw, out.get(), 2, 2);
            patch.beginScenePatch(env, area, draw);
            patch.shadePatch(out.get(), 2, area, area, options, nullptr, draw, { }, nullptr, deferred);
            if (deferred)
            {
                const auto before = pixel(out.get(), 72, 44);
                lamps.paint(out.get(), area);
                require(pixel(out.get(), 72, 44) != before, "The flame must reach the traveller beside the wall");
            }
            return pixels(out.get());
        };
        require(withActor(true) == withActor(false), "Flame light across a traveller must match the shaded patch");
    }
}

void turfJoints(Kit& kit)
{
    auto options = kit.options;
    options.weather = Weather::Clear;
    options.light = Sunlight::Day;
    options.reflections = false;
    Environment fresh, rolling;
    fresh.open(options);
    rolling.shareKit(fresh, MapKind::Scene);
    Picture lawn(4, -30, -30, 150, 110);
    auto input = image(320, 180, 0xff988878);
    for (int y = 0; y < 180; ++y)
        for (int x = 0; x < 320; ++x) pixel(input.get(), x, y) += (x % 2) * 3 + (y % 2) * 0x700;
    auto page = [&](Environment& env, Picture& tile, int x, int y, bool reuse, bool grass)
    {
        const SDL_Rect area{ x, y, 80, 45 };
        env.beginMapArea(area, options, MapKind::Scene, reuse);
        if (grass)
        {
            auto d = lawn.draw;
            d.x -= x;
            d.y -= y;
            env.place(d, -1, -1, DrawLayer::Unspecified, 0);
        }
        auto d = tile.draw;
        d.x -= x;
        d.y -= y;
        env.place(d, -1, -1, DrawLayer::Unspecified, 1);
        while (!env.rasterMapRows(7)) { }
        while (!env.finishMap(nullptr, 11)) { }
        auto out = image(320, 180, 0);
        if (reuse)
        {
            for (SDL_Rect strip : { SDL_Rect{ 0, 0, 161, 180 }, { 161, 0, 159, 180 } })
            {
                SDL_SetSurfaceClipRect(out.get(), &strip);
                for (int top = 0; top < 180; top += 32)
                {
                    const SDL_Rect band{ 0, top, 320, std::min(32, 180 - top) };
                    env.shadeMap(out.get(), 4, area, area, options, input.get(), &band);
                }
            }
        }
        else
            env.shadeMap(out.get(), 4, area, area, options, input.get());
        return pixels(out.get());
    };
    const auto grass = page(fresh, lawn, 0, 0, false, false);
    for (int id : { 26, 22, 27, 3, 6 })
    {
        Picture tile(id, 40, 10, 65, 60);
        const auto mixed = page(fresh, tile, 0, 0, false, true);
        Picture solid(id, -30, -30, 150, 110);
        const auto plain = page(fresh, solid, 0, 0, false, false);
        const int i = 90 * 320 + 160;
        if (id == 3 || id == 6)
        {
            require(mixed[i] == plain[i], "Raised surfaces must stay free of turf");
            require((mixed[i - 1] & 255) < (grass[i - 1] & 255), "Missing grass-side footing shadow");
        }
        else
        {
            require(mixed[i] != plain[i] && mixed[i + 6] != plain[i + 6] && mixed[i + 14] == plain[i + 14],
                "Ground transition must taper into the original surface");
            if (id == 26)
                require(mixed[i - 1] == grass[i - 1] && (mixed[i] >> 16 & 255) < (plain[i] >> 16 & 255),
                    "Paving must recess on the curb side only");
            else
                require(mixed[i - 1] != grass[i - 1] && mixed[i - 14] == grass[i - 14],
                    "Clearing must blend on both sides");
        }
        // Move both joins through the retained rectangle, including a
        // newly exposed tile just beyond the old right edge.
        for (SDL_Point pos : { SDL_Point{ -41, 0 }, { -36, 3 }, { 0, 0 }, { 3, -34 }, { -2, -30 }, { 0, 0 } })
        {
            const auto expected = page(fresh, tile, pos.x, pos.y, false, true);
            require(expected == page(rolling, tile, pos.x, pos.y, true, true),
                "Sliding or splitting a 4x terrain page changed a turf joint");
        }
    }
}

void marshSurface()
{
    Kit kit;
    auto manifest = kit.manifest;
    manifest.insert(manifest.rfind(']'), R"(,
        {"id":495,"kind":13,"source":605789923,"mask":[0,0,160,90]},
        {"id":497,"kind":5,"source":50889301},
        {"id":637,"kind":5,"source":637,"mask":[0,0,2,1]},
        {"id":662,"kind":5,"source":50889301})");
    kit.write(manifest);
    auto mask = image(2048, 91, 0xff050505);
    for (int i = 0; i < 16; ++i) pixel(mask.get(), i, 90) = 0xff000000 + 0x010101 * i;
    for (int y = 25; y < 65; ++y)
        for (int x = 40; x < 120; ++x) pixel(mask.get(), x, y) = 0xff0d0d0d;
    kit.save("masks", mask);
    auto options = kit.options;
    options.details = false;
    options.weather = Weather::Clear;
    Environment env;
    env.open(options);
    auto render = [&](int id, bool reflect)
    {
        Picture tile(id, 0, 0, 80, 45);
        if (id == 497 || id == 662) tile.record.source = 50889301;
        if (id == 495) tile.record.source = 605789923;
        options.reflections = reflect;
        env.setOptions(options);
        env.beginScene(80, 45, 0, 0);
        env.place(tile.draw);
        env.beginView(0, 0);
        return paint(env);
    };
    require(render(662, true) == render(662, false), "A matching picture ID and CRC alone must not create a marsh");
    kit.surfaces(R"({"id":495,"source":605789923,"family":"marshGround"},
                    {"id":497,"source":50889301,"family":"marshGround"},
                    {"id":662,"source":50889301,"family":"marshGround"})");
    env.open(options);
    const auto wet = render(662, true);
    require(wet == render(497, true), "Marsh highlights must not reveal the submerged path");
    require(wet != render(662, false), "Marsh reflections respond to the reflection switch");
    const auto raised = render(495, true);
    require(raised[0] == wet[0] && raised[45 * 160 + 80] != wet[45 * 160 + 80],
        "Raising a stone must expose rock without replacing the marsh around it");
    require(render(27, true) == render(27, false), "Dry soil must stay dry outside the marsh");
}

void courtyardMaterials()
{
    Kit kit;
    auto options = kit.options;
    options.fixedTime = 0;
    options.weather = Weather::Clear;
    options.reflections = false;
    Picture sand(22, 0, 0, 80, 45), bank(4, 0, 0, 20, 45), water(23, 20, 0, 60, 45), pool(1, 20, 0, 60, 45);
    auto render = [&](Picture& tile, bool world = false, uint32_t color = base)
    {
        Environment env;
        env.open(options);
        if (world)
            env.beginWorld(80, 45, 13, 14, 2501);
        else
            env.beginScene(80, 45, 0, 0);
        if (&tile != &sand) env.place(bank.draw);
        env.place(tile.draw);
        if (world)
            env.finishMap();
        else
            env.beginView(0, 0);
        auto out = image(160, 90, color);
        env.paint(out.get(), 2, 2);
        return pixels(out.get());
    };
    const int center = 45 * 160 + 80;
    auto green = [&](bool world)
    {
        return int(render(sand, world)[center] >> 8 & 255);
    };
    // Compare the deep wash away from the foam and specular highlights.
    kit.save("glints", image(512, 512, 0xff000000));
    const int deep = 45 * 160 + 135;
    for (auto light : { Sunlight::Day, Sunlight::Golden })
    {
        options.light = light;
        // World depth comes from the underlying tile's green channel.
        constexpr uint32_t deepTile = 0xff081a35;
        const auto ocean = render(water, true, deepTile)[deep];
        for (auto* tile : { &water, &pool })
        {
            const auto c = render(*tile, false, deepTile)[deep];
            require((c & 255) > (ocean & 255) + 25 && (c >> 8 & 255) > (ocean >> 8 & 255) + 20
                    && (c & 255) > (c >> 8 & 255) && (c & 255) < 250,
                "Inland water should be brighter blue than ocean");
        }
    }
    const int yard = green(false), desert = green(true);
    kit.save("ridges", image(512, 512, 0xff75ed93));
    const int soft = green(false) - yard, dunes = green(true) - desert;
    require(soft > 0 && dunes > 3 * soft, "Courtyard grain should be much softer than desert ridges");
    const auto ripples = render(sand, true);
    options.details = false;
    require(ripples == render(sand, true), "World sand must stay free of scattered gravel specks");
    options.details = true;

    // At t=0 change only the low frequency cloud at (54,40), leaving
    // patch, ripples and foam unchanged. The wash should retreat here.
    const int edge = 40 * 160 + 54;
    auto red = [&](Picture& tile)
    {
        return int(render(tile)[edge] >> 16 & 255);
    };
    const int coast = red(water), stone = red(pool);
    for (int id : { 3, 26, 6, 10 })
    {
        Picture pier(id, 0, 0, 20, 45);
        Environment lake;
        lake.open(options);
        lake.beginScene(80, 45, 0, 0);
        lake.place(pier.draw);
        lake.place(water.draw);
        lake.beginView(0, 0);
        const auto frame = paint(lake);
        require(int(frame[edge] >> 16 & 255) < coast - 12, "Building received beach surf");
        auto blue = [&](int x)
        {
            return int(frame[40 * 160 + x] & 255);
        };
        require(blue(41) < blue(55) && blue(55) <= blue(70), "Lake contact shadow must taper away from pier");
    }
    auto cloud = image(512, 512, 0xff758193);
    pixel(cloud.get(), 27, 40) = 0xffffffff;
    kit.save("cloud", cloud);
    require(red(water) < coast - 12, "Cloud displacement should bend the foam front");
    require(std::abs(red(pool) - stone) < 6, "Stone pond received open-water displacement");

    // A grass binding with a strip of water on its right edge. The strip
    // and two adjacent full pond tiles must render like one unbroken lake.
    auto masks = image(2048, 91, 0xff010101);
    for (int y = 0; y < 90; ++y)
        for (int x = 40; x < 60; ++x) pixel(masks.get(), x, y) = 0xff040404;
    for (int i = 0; i < 16; ++i) pixel(masks.get(), i, 90) = 0xff000000 + 0x010101 * i;
    kit.save("masks", masks);
    kit.manifest.insert(kit.manifest.rfind(']'), R"(,{"id":24,"kind":1,"source":24,"mask":[0,0,60,90]})");
    kit.write(kit.manifest);
    Picture mixed(24, 0, 0, 30, 45), full(1, 30, 0, 25, 45), lotus(5, 40, 20, 8, 7);
    SpriteGroup sprites(25);
    for (auto* tile : { &mixed, &full, &bank }) sprites[tile->record.id].hd = &tile->record;
    int16_t tiles[6][64][64]{ };
    tiles[0][4][4] = 48;
    tiles[0][4][5] = tiles[0][4][6] = 2;
    Environment env;
    env.open(options);
    env.layout(tiles, sprites);
    env.beginScene(80, 45, 0, 0);
    env.place(mixed.draw, 4, 4, DrawLayer::Ground);
    env.place(full.draw, 4, 5, DrawLayer::Ground);
    full.draw.x = 55;
    env.place(full.draw, 4, 6, DrawLayer::Ground);
    env.beginView(0, 0);
    require(paint(env) == render(water), "Masked bank left a pond seam in connected lake tiles");
    env.beginScene(80, 45, 0, 0);
    require(bool(env.place(lotus.draw, 4, 6, DrawLayer::Building).image), "Natural water lost its lotus");

    tiles[0][0][4] = 48;
    tiles[0][0][5] = 2;
    env.layout(tiles, sprites);
    env.beginScene(80, 45, 0, 0);
    env.place(bank.draw);
    env.place(pool.draw, -1, 5, DrawLayer::Ground);
    env.beginView(0, 0);
    require(paint(env) == render(water), "Expanded lake edge reverted to formal pond shading");

    // Reuse the layout with a diagonal bank only. A grass neighbor adds
    // a stone rim, while the water away from the rim stays calm.
    tiles[0][4][4] = 0;
    tiles[0][3][4] = 48;
    tiles[0][5][5] = 8;
    env.layout(tiles, sprites);
    env.beginScene(80, 45, 0, 0);
    env.place(bank.draw);
    env.place(pool.draw, 4, 5, DrawLayer::Ground);
    env.beginView(0, 0);
    const auto garden = paint(env), calm = render(pool);
    require(garden[center] == calm[center] && garden != calm, "Garden pond lost calm water or its stone rim");
    env.beginScene(80, 45, 0, 0);
    env.place(pool.draw, 4, 5, DrawLayer::Ground);
    env.beginView(0, 0);
    const auto bare = paint(env);
    require(garden[6] == bare[6] && garden[6] != calm[6], "Grass must not tint the exposed stone rim");
}

void mapGeometry()
{
    // Include the extended ground outside the map and the last world tile.
    for (int i : { -1, 0, 1, 63, 479 })
        for (int j : { -2, 0, 4, 63, 479 })
        {
            const auto cell = iso::cell(iso::x(i, j), iso::y(i, j));
            require(cell == std::pair{ i, j }, "Map projection lost a cell");
        }
    std::vector<int> visited;
    scene::neighbors(scene::index(0, 63),
        [&](int n)
        {
            visited.push_back(n);
        });
    require(visited == std::vector{ scene::index(1, 63), scene::index(0, 62) },
        "A corner flood wrapped across rows or changed its tie order");
    visited.clear();
    scene::neighbors(scene::index(63, 0),
        [&](int n)
        {
            visited.push_back(n);
        });
    require(visited == std::vector{ scene::index(62, 0), scene::index(63, 1) }, "A corner flood crossed the last row");
}

void groundExpansion()
{
    int16_t tiles[2][64][64]{ }, out[64][64]{ };
    auto& ground = tiles[0];
    auto& walls = tiles[1];
    ground[30][31] = 6;
    ground[60][31] = 8;
    for (int y = 0; y < 64; ++y) walls[31][y] = 2;
    require(expandGroundTiles(tiles, out, true) == GroundMode::Open, "Sparse exposed ground is outdoors");
    require(out[32][31] == 8 && out[31][31] == 6 && !ground[31][31], "Wall crossing or mutated source");
    for (auto& row : out)
        for (auto value : row) require(value > 0, "Unfilled open ground");

    for (auto& row : walls) std::ranges::fill(row, 2);
    for (int x = 29; x <= 33; ++x)
        for (int y = 29; y <= 33; ++y)
        {
            ground[x][y] = 10;
            walls[x][y] = 0;
        }
    ground[31][31] = ground[32][31] = 0;
    walls[32][31] = 2;
    walls[28][31] = 0;
    require(expandGroundTiles(tiles, out, true) == GroundMode::Ceiling, "Missed ceiling");
    require(out[31][31] == 10 && !out[32][31] && !out[28][31], "Cave hole, ceiling or exterior");

    ground[60][31] = 0;
    for (int x = 0; x < 64; ++x)
        for (int y = 0; y < 64; ++y)
            walls[x][y]
                = (x >= 28 && x <= 34 && y >= 28 && y <= 34 && (x == 28 || x == 34 || y == 28 || y == 34)) ? 2 : 0;
    require(expandGroundTiles(tiles, out, true) == GroundMode::Cellar, "Missed enclosed sparse floor");
    require(out[31][31] == 10 && !out[28][31] && !out[27][31], "Cellar floor crossed wall");
}

void windowSides()
{
    using biome::Finish;
    using biome::Interiors;
    using biome::WindowSource;
    for (int slope : { 1, -1 })
    {
        Interiors layout;
        biome::Binding panel, lamp, column;
        panel.slope = slope;
        panel.finish = Finish::Paper;
        column.surface.family = "column";
        lamp.radius = 34;
        const int di = slope > 0, dj = 1 - di;
        auto cell = [&](int d) -> Interiors::Cell&
        {
            return layout.cells[scene::index(10 + d * di, 10 + d * dj)];
        };
        auto test = [&]()
        {
            layout.connect();
            return layout.window(10, 10, &panel);
        };
        cell(0).scenery = &panel;
        cell(0).blocked = true;
        require(test().source == WindowSource::Blocked, "Outdoor walls must not illuminate either side");
        for (int n = 1; n <= 7; ++n) cell(n).floor = Finish::Stone;
        require(test().source == WindowSource::Blocked, "An unregistered opening must not admit daylight");
        panel.surface.opening = 71;
        const auto sky = test();
        require(sky.reach == 6 * 18 && sky.source == WindowSource::Daylight && sky.power == panel.surface.opening,
            "Daylight must enter only the front room at the registered strength");
        cell(3).blocked = true;
        require(test().reach == 2 * 18, "A second wall must stop the daylight");
        cell(3).blocked = false;
        cell(-1).floor = Finish::Carpet;
        const auto interior = test();
        require(interior.source == WindowSource::Room && interior.power == cell(-1).roomLight / 3,
            "A partition must have muted transmission");
        require(cell(1).roomLight < cell(-1).roomLight, "Room flood crossed an opaque partition");
        cell(3).floor = Finish::Plain;
        cell(2).blocked = true;
        cell(2).scenery = &column;
        require(test().power > interior.power, "Veranda columns must not turn an exterior window into a partition");
        cell(1).floor = Finish::Plain;
        cell(2).scenery = nullptr;
        require(test().reach == 18, "A wall across a path must clip warm spill");
        const auto carpet = test().power;
        cell(-1).scenery = &lamp;
        require(test().power > carpet, "A real fixture must brighten its room");
        cell(-1).blocked = true;
        require(!test().power && !test().reach, "A solid wall behind the pane leaked light");
        cell(-1).blocked = false;
        cell(-1).floor = Finish::Void;
        require(!test().power && !test().reach, "Map void must not be a light source");
        cell(-1).floor = Finish::Wood;
        cell(1).blocked = true;
        require(!test().power, "A solid foreground wall leaked light");
        cell(1).blocked = false;
        panel.finish = Finish::Grille;
        require(!test().power, "A carved grille became a point light");
        require(!layout.window(-1, 10, &panel).power && !layout.window(10, 10, &column).power,
            "An apron or substituted image became a window");
    }
}

void roomLighting()
{
    using biome::Finish;
    using biome::WindowSource;
    biome::Interiors layout;
    biome::Binding pane, lamp;
    pane.finish = Finish::Paper;
    pane.surface.opening = 87;
    pane.slope = 1;
    auto cell = [&](int i) -> biome::Interiors::Cell&
    {
        return layout.cells[scene::index(i, 3)];
    };
    cell(3).scenery = &pane;
    cell(3).blocked = true;
    cell(2).floor = cell(1).floor = Finish::Wood;
    auto window = [&](biome::RoomLighting settings)
    {
        layout.connect(settings);
        return layout.window(3, 3, &pane);
    };
    require(window({ }).power == 164, "Missing room settings must keep the original wood brightness");
    biome::RoomLighting settings{ .stone = 205, .wood = 0, .carpet = 99, .partition = 51 };
    require(window(settings).source == WindowSource::Blocked && !cell(1).roomLight && !cell(2).roomLight,
        "An unlit connected room admitted daylight or retained a previous fill");
    cell(1).floor = Finish::Carpet;
    require(window(settings).power == 99 && cell(2).roomLight == 99,
        "Only finishes present in a room should contribute light");
    cell(2).floor = Finish::Stone;
    require(window(settings).power == 205 && cell(1).roomLight == 205, "The strongest finish must fill the room");
    cell(4).floor = cell(5).floor = cell(6).floor = Finish::Wood;
    require(window(settings).power == 41, "Partition transmission was ignored");
    settings.partition = 0;
    require(window(settings).source == WindowSource::Blocked, "A closed partition became a daylight source");
    settings.partition = 255;
    cell(1).floor = cell(2).floor = Finish::Wood;
    lamp.power = 240;
    lamp.radius = 30;
    cell(1).scenery = &lamp;
    require(window(settings).power == 210, "A dark floor suppressed its registered fixture");
    cell(2).floor = Finish::Plain;
    require(window(settings).source == WindowSource::Daylight, "A dark front room must still admit outdoor daylight");
}

void raisedSceneArt(Kit& kit, Environment& env, Picture& panel, Picture& prop)
{
    std::ofstream(kit.root / "pack.json") << R"({"version":1,"logicalTile":[36,18],"banks":{"scene":2}})";
    HdPack art;
    art.open("", kit.root.string());
    for (auto* p : { &panel, &prop })
    {
        const auto name = "raised-" + std::to_string(p->record.id);
        p->record.image = name + ".png";
        p->record.x = p->draw.hd.x;
        p->record.y = p->draw.hd.y;
        kit.save(name, p->draw.hd.image);
    }
    const SDL_Rect page{ -40, 12, 80, 45 }, clip{ 0, 0, 160, 90 };
    HdMapCache cache;
    std::array<uint8_t, 768> palette{ };
    auto render = [&](Picture& picture, DrawLayer layer, int cell)
    {
        // At this height the screen position alone would select (2, 2).
        HdMapCache::Placement tile{ &picture.sprite, 0, 36, 1, false, false, layer };
        tile.shiftedCell = cell;
        cache.begin(true);
        cache.add(tile);
        cache.finish();
        MapPlan plan;
        cache.resolve(plan, art, page, 0, 0, palette.data(), true);
        require(plan.draws.size() == 1, "Lost elevated scenery");
        auto out = image(160, 90, base);
        TileBatch batch;
        env.beginScene(page.w, page.h, page.x, page.y);
        plan.queue(batch, { out.get(), page, 2, { &clip, 1 } }, &env);
        batch.flush(2, 2);
        env.beginView(0, 0);
        env.paint(out.get(), 2, 2);
        return pixels(out.get());
    };
    const auto raised = render(panel, DrawLayer::Building, scene::index(3, 3));
    const auto revision = cache.revision();
    require(render(panel, DrawLayer::Building, -1) != raised && cache.revision() != revision,
        "Raising a window must preserve its room and changing its cell must invalidate cached lighting");
    const int inside = scene::index(2, 3), outside = scene::index(4, 3);
    const auto table = render(prop, DrawLayer::Building, inside);
    require(table != render(prop, DrawLayer::Building, outside), "Fixture must distinguish indoor and outdoor light");
    require(render(prop, DrawLayer::Upper, inside) == table,
        "A tabletop prop must receive the same room light as the table");
}

void paneSurfaces(Kit& kit)
{
    auto mask = image(2048, 36, 0xff000000u);
    for (int y = 6; y < 14; ++y)
        for (int x = 5; x < 19; ++x) pixel(mask.get(), x, y) = 0xffffffffu;
    kit.save("panes", mask);
    Environment env;
    auto options = kit.options;
    options.weather = Weather::Clear;
    options.light = Sunlight::Night;
    for (std::string_view invalid :
        { R"({"id":20,"source":19,"family":"chalk"})",
            R"({"id":20,"source":20,"family":"chalk","size":[2,2],"sole":1,"contact":[1,1],"pane":[2047,0,2,2]})",
            R"({"id":20,"source":20,"family":"chalk","size":[2,2],"sole":1,"contact":[1,1]})",
            R"({"id":20,"source":20,"family":"chalk","opening":256})",
            R"({"id":6,"source":6,"family":"brick","size":[2,2],"sole":1,"contact":[1]})",
            R"({"id":6,"source":6,"family":"brick","size":[2,2],"sole":1,"contact":[1,2]})",
            R"({"id":6,"source":6,"family":"brick","size":[2,2],"sole":1,"contact":[1,1],"face":[0,1]})",
            R"({"id":3,"source":3,"family":"stone","gloss":256})", R"({"id":3,"source":3,"family":"stone","mount":{}})",
            R"({"id":5,"source":5,"family":"hanging","mount":{"on":[[6,-14,513]]}})",
            R"({"id":3,"source":3,"family":"stone"},{"id":3,"source":3,"family":"wood"})" })
    {
        kit.surfaces(invalid);
        rejects(
            [&]
            {
                env.open(options);
            });
    }
    const std::string paper
        = R"({"id":20,"source":20,"family":"chalk","size":[24,36],"sole":35,"opening":83,"pane":[0,0,24,36],
              "contact":[35,35,35,35,35,35,35,35,35,35,35,35,35,35,35,35,35,35,35,35,35,35,35,35]})";
    kit.surfaces(paper + R"(,
             {"id":5,"source":5,"family":"hanging","mount":{"limit":7,"on":[[6,-14,11]]}},
             {"id":26,"source":26,"family":"paving","gloss":255})");
    env.open(options);
    Picture panel(20, 40, 24, 12, 18), cover(6, 40, 24, 12, 18), tile(26, 0, 0, 80, 45), room(3, 0, 0, 1, 1);
    panel.draw.hd.x = cover.draw.hd.x = 6;
    panel.draw.hd.y = cover.draw.hd.y = 18;
    Picture frame(5, 10, 10, 4, 8);
    const auto special = env.wallHanging(&cover.record, &frame.record, 4, 20);
    const auto regular = env.wallHanging(&panel.record, &frame.record, 4, 20);
    require(special && special->offset == -14 && special->elevation == 15 && regular && regular->offset == 0
            && regular->elevation == 11 && !env.wallHanging(&tile.record, &frame.record, 4, 20),
        "Wall decoration placement ignored its support");
    SpriteGroup sprites(27);
    for (auto* picture : { &panel, &tile, &room, &cover }) sprites[picture->record.id].hd = &picture->record;
    int16_t tiles[6][64][64]{ };
    tiles[1][3][3] = 40;
    tiles[0][4][3] = 52;
    auto render = [&](bool interior, bool hidden, bool reflections)
    {
        options.reflections = reflections;
        env.setOptions(options);
        tiles[0][2][3] = interior ? 6 : 52;
        env.layout(tiles, sprites);
        env.beginScene(80, 45, 0, 0);
        env.place(tile.draw, 4, 3, DrawLayer::Ground);
        env.place(panel.draw, 3, 3, DrawLayer::Building);
        if (hidden) env.place(cover.draw, 5, 4, DrawLayer::Building);
        env.beginView(0, 0);
        return paint(env);
    };
    const auto lit = render(true, false, true), dark = render(false, false, true), matte = render(true, false, false);
    const int pane = 20 * 160 + 80, sill = 39 * 160 + 80, reflection = 74 * 160 + 80;
    require(lit[pane] != dark[pane] && lit[pane] == matte[pane], "Visible paper must transmit room light");
    require(lit[sill] == dark[sill], "The opaque sill became luminous");
    require(lit[reflection] != matte[reflection] && lit[reflection - 11] == matte[reflection - 11],
        "Reflected paper must follow the registered mask");

    // The actor's mirror covers the reflected pane beyond the feet and shadow.
    // Reusing the surrounding lit page must give the same image as a full draw.
    render(true, false, true);
    const SDL_Rect area{ 0, 0, 80, 45 };
    Picture actor(2, 36, 8, 8, 21);
    std::vector<int16_t> blocks(160 * 90);
    auto& draw = actor.draw;
    draw.blocks = blocks.data();
    draw.blockWidth = 160;
    draw.blockHeight = 90;
    draw.blockScale = 2;
    draw.depth = 1;
    auto terrain = image(160, 90, base), full = image(160, 90, base), part = image(160, 90, base);
    env.shadeMap(terrain.get(), 2, area, area, options);
    executeSprite(draw, full.get(), 2, 2);
    env.player(draw);
    env.shadeMap(full.get(), 2, area, area, options);
    require(pixel(full.get(), 80, 74) != pixel(terrain.get(), 80, 74), "The actor must cover the window reflection");
    Environment patch;
    patch.shareKit(env, MapKind::Scene);
    patch.beginScenePatch(env, area, draw);
    executeSprite(draw, part.get(), 2, 2);
    const auto active = patch.shadePatch(part.get(), 2, area, area, options, terrain.get(), draw, { });
    SDL_SetSurfaceBlendMode(part.get(), SDL_BLENDMODE_NONE);
    require(SDL_BlitSurface(part.get(), &active, terrain.get(), &active) && pixels(terrain.get()) == pixels(full.get()),
        "Cached paving restored window light under the actor's reflection");
    require(env.hasReflections({ 40, 37, 1, 1 }) && !env.hasReflections({ 32, 37, 1, 1 }),
        "Only paving under reflected paper should extend the actor patch");

    raisedSceneArt(kit, env, panel, frame);
    require(render(true, true, true)[pane] == render(false, true, true)[pane], "A glow survived foreground cover");
    tiles[0][4][3] = 6;
    tiles[0][6][4] = 6;
    const auto indoor = render(false, false, false);
    require(indoor[sill] == render(false, true, false)[sill] && indoor[sill] != dark[sill],
        "Adjacent window sills and solid wall faces need the same indoor fill");
    tiles[0][4][3] = 52;
    panel.record.width += 2;
    require(render(true, false, true) == render(false, false, true), "A stale canvas still used its old window mask");
    panel.record.width -= 2;

    auto tune = [&](std::string_view settings)
    {
        std::ofstream(kit.root / "interiors.json") << R"({"version":1,"scene":[{"id":3,"source":3,"finish":"stone"},
                  {"id":20,"source":20,"finish":"paper","slope":1}],"roomLighting":)"
                                                   << settings << "}";
        env.open(options);
    };
    for (std::string_view invalid :
        { R"({"stone":-1})", R"({"wood":256})", R"({"carpet":1.5})", R"({"partition":9999999999})" })
        rejects(
            [&]
            {
                tune(invalid);
            });
    tune(R"({"wood":0})");
    require(render(true, false, true) == lit, "A partial override changed an unrelated room");
    tune(R"({"stone":0})");
    const auto unlit = render(true, false, true);
    require(unlit[pane] == dark[pane] && unlit[reflection] == dark[reflection],
        "A zero fill left a lit window or a reflected glow");
    tune(R"({"stone":255})");
    const auto bright = render(true, false, true);
    require(bright[pane] != lit[pane] && bright[reflection] != lit[reflection],
        "A configured room must affect both the paper and its reflection");

    // The same painted stone can be matte, worn or polished in a mod.
    auto reflectionAt = [&](std::optional<int> value)
    {
        const int gloss = value.value_or(0);
        kit.surfaces(value ? R"({"id":3,"source":3,"family":"stone","gloss":)" + std::to_string(gloss) + "}" : "");
        Environment battle;
        battle.open(options);
        battle.layout(tiles, sprites, MapKind::Battle);
        Picture floor(3, 0, 0, 80, 45), body(2, 40, 22, 20, 20, 0xffffffff);
        body.draw.hd.x = 10;
        body.draw.hd.y = 20;
        battle.beginScene(80, 45, 0, 0);
        battle.place(floor.draw);
        battle.beginView(0, 0);
        std::vector<uint32_t> ground, sun, mirror;
        bool reflective{ };
        require(battle.buildBattleContactMasks({ 0, 0, 80, 45 }, options, ground, sun, mirror, reflective)
                && reflective == (gloss != 0) && int(mirror[32 * 80 + 40] >> 24) == 49 * gloss / 255,
            "GPU contact mask ignored floor gloss");
        const std::array<std::array<float, 2>, 1> feet{ { { 0, 0 } } };
        battle.fighter(body.draw, feet);
        auto out = image(80, 45, 0xff000000);
        battle.paintContacts(out.get(), 1, 1, options, { 0, 0, 80, 45 });
        return pixel(out.get(), 40, 32) & 255;
    };
    const auto matteFloor = reflectionAt(0), worn = reflectionAt(94), polished = reflectionAt(218);
    require(matteFloor == 0 && reflectionAt({ }) == matteFloor && worn > 0 && polished > worn,
        "Missing gloss must be matte and authored gloss must control the software mirror");

    // A WMP-only export must load its own pane atlas without borrowing SMP.
    kit.write(kit.manifest.substr(0, kit.manifest.find(R"(,"scene":)"))
        + R"(,"battle":[{"id":20,"source":20,"kind":9,"window":true}]})");
    std::ofstream(kit.root / "interiors.json")
        << R"({"version":1,"battle":[{"id":20,"source":20,"finish":"paper","slope":1}]})";
    std::ofstream(kit.root / "surfaces.json") << R"({"version":1,"density":2,"battle":[)" << paper << "]}";
    biome::Kit battle(kit.root.string());
    const auto* binding = battle.get(&panel.record, MapKind::Battle);
    require(binding && binding->surface.pane[2] == 24 && battle.panes && !battle.get(&panel.record, MapKind::Scene),
        "Battle-only paper mask was lost or attached to the scene bank");
}

void interiors(Kit& kit)
{
    Environment env;
    auto options = kit.options;
    const auto path = kit.root / "interiors.json";
    auto manifest = [&](std::string_view list)
    {
        std::ofstream(path) << R"({"version":1,"scene":[)" << list << "]}";
    };
    manifest(R"({"id":3,"source":3,"finish":"stone"})");
    rejects(
        [&]
        {
            env.open(options);
        });
    kit.save("embers", image(512, 512, 0xff962023));
    for (const auto* name : { "slate", "ochre", "crag" }) kit.save(name, image(512, 512, 0xff454d56));
    for (std::string_view bad :
        { R"({"id":16,"source":15,"finish":"slate"})", R"({"id":16,"source":16,"finish":"stone"})",
            R"({"id":16,"source":16,"finish":"unknown"})", R"({"id":16,"source":16,"finish":"hotRock"})",
            R"({"id":20,"source":20,"finish":"paper","slope":0})", R"({"id":6,"source":6,"finish":"paper","slope":1})",
            R"({"id":3,"source":3,"finish":"wood"},{"id":3,"source":3,"finish":"carpet"})" })
    {
        manifest(bad);
        rejects(
            [&]
            {
                env.open(options);
            });
    }
    manifest(R"({"id":3,"source":3,"finish":"stone"},
                {"id":16,"source":16,"finish":"slate"},
                {"id":17,"source":17,"finish":"slateFace"},
                {"id":18,"source":18,"finish":"hearth"},
                {"id":19,"source":19,"finish":"ochre"},
                {"id":20,"source":20,"finish":"paper","slope":1},
                {"id":21,"source":21,"finish":"paper","slope":-1})");
    env.open(options);
    Picture zero(0, 0, 0, 1, 1), room(3, 0, 0, 80, 45), slate(16, 0, 0, 88, 45), face(17, 40, 0, 40, 45),
        rug(18, 0, 0, 40, 45), amber(19, 0, 0, 80, 45), left(20, 40, 10, 1, 1), right(21, 40, 10, 1, 1),
        black(17, 45, 0, 6, 45, 0xff000000), partition(6, 0, 0, 1, 1), outside(4, 0, 0, 1, 1);
    SpriteGroup sprites(22);
    for (auto* p : { &zero, &room, &slate, &face, &rug, &amber, &left, &right, &partition, &outside })
        sprites[p->record.id].hd = &p->record;
    int16_t tiles[6][64][64]{ };
    tiles[0][1][1] = 32;
    {
        const SDL_Rect view{ 0, 0, 8, 8 };
        auto input = image(32, 32, 0xff000000), result = image(32, 32, 0);
        pixel(input.get(), 1, 0) = 0xff000005;
        pixel(input.get(), 0, 1) = base;
        pixel(input.get(), 1, 1) = 0xff040404;
        auto shade = [&](GroundMode mode, MapKind kind)
        {
            env.layout(tiles, sprites, MapKind::Scene, mode);
            env.beginMapArea(view, options, kind);
            env.finishMap();
            env.shadeMap(result.get(), 4, view, view, options, input.get());
        };
        shade(GroundMode::Open, MapKind::Scene);
        const auto rock = pixel(result.get(), 0, 0);
        require(rock > 0xff080808 && rock < 0xff252525 && pixel(result.get(), 1, 1) == rock,
            "Grouped cave void must shade both near-black texels");
        require(pixel(result.get(), 1, 0) == 0xff000005 && pixel(result.get(), 0, 1) == base,
            "Cutaway shading changed legacy sprite colors");
        shade(GroundMode::Disabled, MapKind::Scene);
        require(pixels(input.get()) == pixels(result.get()), "Disabled expansion shaded the void");
        shade(GroundMode::Cellar, MapKind::World);
        require(pixels(input.get()) == pixels(result.get()), "World received cutaway shading");
    }
    tiles[0][2][1] = tiles[0][2][2] = 36;
    tiles[1][0][1] = 34;
    auto render = [&](DrawLayer layer = DrawLayer::Ground, bool battle = false)
    {
        env.layout(tiles, sprites, battle ? MapKind::Battle : MapKind::Scene);
        env.beginScene(80, 45, 0, 0);
        env.place(rug.draw, 2, 1, layer);
        env.place(face.draw, 0, 1, DrawLayer::Building);
        env.place(black.draw, 0, 1, DrawLayer::Building);
        env.beginView(0, 0);
        return paint(env);
    };
    const auto hot = render();
    Picture person(2, 20, 30, 16, 20), lamp(11, 22, 28, 1, 1);
    person.draw.hd.x = 8;
    person.draw.hd.y = 20;
    auto tint = [&](Picture& floor, bool lit = false)
    {
        env.layout(tiles, sprites, MapKind::Battle);
        env.beginScene(80, 45, 0, 0);
        env.place(floor.draw, 2, 1, DrawLayer::Ground);
        if (lit) env.place(lamp.draw);
        env.beginView(0, 0);
        auto actor = person.draw;
        env.fighter(actor, { });
        require(actor.mixAlpha > 0 && actor.mixAlpha <= 36, "Local tint must preserve fighter readability");
        return actor;
    };
    const auto lava = tint(rug), cool = tint(slate), warm = tint(amber), hall = tint(room);
    require((lava.mixColor >> 16 & 255) > 220 && (lava.mixColor & 255) < 80, "Missing hot rock bounce");
    require((cool.mixColor & 255) > (cool.mixColor >> 16 & 255) && (warm.mixColor & 255) < (warm.mixColor >> 16 & 255),
        "Cave minerals lost their color temperature");
    require(tint(slate, true).mixAlpha < cool.mixAlpha && tint(room, true).mixAlpha < hall.mixAlpha,
        "A sconce must lift room and cave dimness");
    for (auto weather : { Weather::Mist, Weather::Rain, Weather::Clear })
    {
        options.weather = weather;
        options.light = weather == Weather::Clear ? Sunlight::Night : Sunlight::Golden;
        env.setOptions(options);
        const auto pit = tint(rug), cave = tint(slate);
        require(pit.mixColor == lava.mixColor && pit.mixAlpha == lava.mixAlpha && cave.mixColor == cool.mixColor
                && cave.mixAlpha == cool.mixAlpha,
            "Outdoor lighting replaced underground fire or slate tint");
        if (options.light != Sunlight::Night)
            require(tint(room).mixColor == hall.mixColor, "Outdoor weather entered a sheltered room");
    }
    options = kit.options;
    env.setOptions(options);
    auto npc = [&](Picture& floor, bool visible)
    {
        env.layout(tiles, sprites, MapKind::Scene);
        env.beginScene(80, 45, 0, 0);
        env.place(floor.draw);
        if (visible) env.place(person.draw);
        env.beginView(0, 0);
        return paint(env);
    };
    Picture grass(4, 0, 0, 80, 45);
    const auto sunny = npc(grass, true);
    for (auto* floor : { &room, &slate })
    {
        const auto occupied = npc(*floor, true), empty = npc(*floor, false);
        require(occupied[35 * 160 + 40] < sunny[35 * 160 + 40], "Sheltered NPC still receives outdoor sunlight");
        require(occupied[61 * 160 + 40] < empty[61 * 160 + 40], "Missing ground contact below NPC");
    }
    render();
    const int center = 160 * 45 + 40, rim = 160 * 45 + 85;
    require(hot == paint(env), "Static clock and occlusion must be deterministic");
    require(hot == render(DrawLayer::Ground, true), "A matching WMP record must reuse the SMP treatment");
    require(hot[center] != render(DrawLayer::Event)[center], "An event cannot become a thermal patch");
    require(hot[160 * 45 + 94] == base, "A black ceiling must not catch thermal light");
    tiles[0][2][3] = 6;
    const auto carpet = render();
    require(
        hot[center] != carpet[center] && hot[rim] != carpet[rim], "Mixed edge must disable heat on the entire patch");
    tiles[0][2][3] = 0;
    tiles[4][2][1] = 4;
    require(render()[center] == carpet[center], "An elevated floor cannot become hot rock");
    require(render(DrawLayer::Ground, true) == hot, "WMP must never read the SMP height layer");
    tiles[4][2][1] = 0;
    slate.record.source = 25;
    require(render()[center] == carpet[center], "A stale slate record must not start a fire");
    slate.record.source = 16;
    options.fixedTime = 700;
    env.setOptions(options);
    require(render() != hot, "The crust and its spill must respond to presentation time");
    options.details = false;
    options.fixedTime = kit.options.fixedTime;
    env.setOptions(options);
    require(render()[center] == carpet[center], "Details off must restore the original floor");

    // A square of open cave centered at (32,32) projects to (0,569).
    // The original map stays fixed as the cached viewport is translated.
    for (auto& layer : tiles)
        for (auto& line : layer) std::fill_n(line, 64, 0);
    for (int i = 29; i <= 35; ++i)
        for (int j = 29; j <= 35; ++j) tiles[0][i][j] = 32;
    auto chamber = [&](bool exposed, int dx, bool divider = false)
    {
        tiles[1][28][32] = exposed ? 34 : 12;
        env.layout(tiles, sprites);
        env.beginScene(80 + dx, 45, -40 - dx, 547);
        // The uniform floor fills both cache sizes. Exposing an empty
        // strip on the left would introduce an unrelated contact shadow.
        black.draw.x = dx + 45;
        require(
            !env.place(slate.draw, 32, 32, DrawLayer::Ground).image, "A real cave floor must survive void clipping");
        env.place(black.draw, 32, 32, DrawLayer::Building);
        Picture ceiling(17, 0, 12, 88, 3, 0xff000000);
        if (divider) env.place(ceiling.draw, 32, 32, DrawLayer::Building);
        env.beginView(dx, 0);
        return paint(env);
    };
    const auto closed = chamber(false, 0), open = chamber(true, 0);
    require(open != closed, "A natural cave opening must light the chamber");
    require(open == chamber(true, 8), "A cache translation must not move a cave opening");
    for (int y = 0; y < 90; ++y)
        for (int x = 90; x < 102; ++x)
            require(open[y * 160 + x] == base, "A shaft must not touch the black part of a cliff");
    const auto divided = chamber(true, 0, true), dark = chamber(false, 0, true);
    require(std::equal(divided.begin(), divided.begin() + 160 * 24, dark.begin()),
        "A hidden shaft must not reappear in a passage beyond the ceiling");
    require(divided != dark, "A ceiling beyond the opening must leave the local light intact");
    options.details = true;
    env.setOptions(options);
    require(chamber(true, 0) == chamber(true, 8), "Texture and motes must stay anchored to the chamber");

    // Scene 5 has two beasts with overlapping sprite rectangles. The
    // transparent shoulder of the lit one must not brighten its neighbour.
    Picture rear(2, 48, 31, 14, 30), front(2, 24, 22, 32, 14);
    rear.draw.hd.y = 30;
    front.draw.hd.y = 14;
    SDL_Rect gap{ 42, 0, 22, 28 };
    SDL_FillSurfaceRect(front.draw.hd.image.get(), &gap, 0);
    auto beasts = [&](int order)
    {
        env.layout(tiles, sprites);
        env.beginScene(80, 45, -40, 547);
        env.place(slate.draw, 32, 32, DrawLayer::Ground);
        if (order < 0) env.place(front.draw);
        env.place(rear.draw);
        if (order > 0) env.place(front.draw);
        env.beginView(0, 0);
        return paint(env);
    };
    const auto alone = beasts(0);
    for (int order : { -1, 1 })
    {
        const auto pair = beasts(order);
        require(pair[24 * 160 + 76] != pair[24 * 160 + 104], "Fixture must put the two actors in different light");
        for (int y = 2; y < 62; ++y)
            require(
                std::equal(alone.begin() + 160 * y + 96, alone.begin() + 160 * y + 124, pair.begin() + 160 * y + 96),
                "A neighbour's transparent rectangle relit the other actor");
    }

    options.motionTime = 2300;
    options.weather = Weather::Storm;
    options.fixedTime = 2300;
    env.setOptions(options);
    auto before = chamber(true, 0);
    options.fixedTime = 4500;
    env.setOptions(options);
    require(before == chamber(true, 0), "Lightning reached a cavern");
    options.weather = Weather::Auto;
    for (int i = 0; i < 60; ++i)
    {
        options.fixedTime = i * 240000;
        env.setOptions(options);
        require(env.weather() == Weather::Clear, "Underground weather must stay clear");
    }
    options = kit.options;
    env.setOptions(options);
    // The overhead light and projected fighter shadows share a sun
    // direction. The pool itself stays attached to the chamber floor.
    for (int i = 29; i <= 35; ++i)
        for (int j = 29; j <= 35; ++j) tiles[0][i][j] = 38;
    Picture ochre(19, 0, 0, 240, 180);
    constexpr SDL_Rect view{ -120, 422, 240, 180 };
    auto shaft = [&](Sunlight sun, bool exposed = true)
    {
        options.light = sun;
        env.setOptions(options);
        tiles[1][28][32] = exposed ? 34 : 12;
        env.layout(tiles, sprites, MapKind::Battle);
        env.beginScene(view.w, view.h, view.x, view.y);
        env.place(ochre.draw, 32, 32, DrawLayer::Ground);
        env.beginView(0, 0);
        return env.caveLayer(options, view, 2300);
    };
    auto castMask = [&]()
    {
        std::vector<uint32_t> ground, sun, mirror;
        bool wet{ };
        require(env.buildBattleContactMasks({ 0, 0, view.w, view.h }, options, ground, sun, mirror, wet),
            "Missing underground contact mask");
        return sun;
    };
    require(!shaft(Sunlight::Golden, false).field, "A sealed chamber emitted a shaft");
    require(std::ranges::all_of(castMask(),
                [](auto c)
                {
                    return c == 0xff000000u;
                }),
        "A sealed chamber received a directional cast");
    const auto golden = shaft(Sunlight::Golden);
    const auto sun = castMask();
    require(golden.field && sun[147 * view.w + 120] < 0x80000000u && sun.front() == 0xff000000u,
        "Directional shadows must be confined to the sunlit floor");
    require(!shaft(Sunlight::Night).field, "An ochre shaft persisted after dark");
    const auto noon = shaft(Sunlight::Day);
    auto direction = [&](const CaveLayer& layer)
    {
        auto out = image(view.w, view.h, 0xff000000);
        layer.paint(out.get());
        int balance = 0;
        for (int y = 0; y < 70; ++y)
            for (int x = 0; x < view.w; ++x) balance += (x - 120) * int(pixel(out.get(), x, y) >> 16 & 255);
        return balance;
    };
    require(direction(golden) > 0 && direction(noon) < 0, "The upper shaft did not follow the solar bearing");
    auto page = image(view.w, view.h, base), display = image(view.w, view.h, 0);
    SurfaceHandle screen;
    screen = SDL_CreateSurface(view.w, view.h, SDL_PIXELFORMAT_ARGB8888);
    RendererHandle renderer;
    renderer = SDL_CreateSoftwareRenderer(display.get());
    Presenter presenter;
    presenter.bindTarget(screen);
    auto show = [&](CaveLayer layer, uint64_t tick, bool gpu = true)
    {
        layer.tick = tick;
        presenter.mapPage(
            page.get(), { 0, 0, view.w, view.h }, nullptr, { }, { }, 1, { }, 0, nullptr, nullptr, view, &layer);
        if (gpu)
            require(renderer && presenter.present(renderer) && SDL_RenderPresent(renderer), "Render live skylight");
        else
            presenter.execute(display.get());
        const auto result = pixels(display.get());
        require(result.front() == base && result[147 * view.w + 120] > base, "Light moved outside the chamber pool");
        return result;
    };
    const auto lit = show(noon, 2300);
    require(lit != show(noon, 3100) && lit == show(noon, 2300), "Drifting light must preserve fixed-time playback");
    require(presenter.holdFrame(), "Hold the illuminated cave");
    show(noon, 4400);
    presenter.blendHeldFrame(renderer, 255);
    require(SDL_RenderPresent(renderer) && pixels(display.get()) == lit, "Dissolve lost the outgoing shaft");
    presenter.releaseFrame();
    require(show(noon, 2300, false) != show(noon, 3100, false), "The software fallback froze the live shaft");
    // The lamp and the shaft overlap in map space. Draw each once, in
    // the same order as a direct capture, even with a nonzero page origin.
    NightLights lamps;
    lamps.strips.push_back({ { -12, 557, 24, 24 }, 0, 569, 12, 96 });
    auto combined = image(view.w, view.h, base);
    lamps.paint(combined.get(), view);
    noon.paint(combined.get());
    presenter.mapPage(page.get(), { 0, 0, view.w, view.h }, nullptr, { }, { }, 1, { }, 0, nullptr, &lamps, view, &noon);
    presenter.execute(display.get());
    require(pixels(display.get()) == pixels(combined.get()), "Deferred lamps and cave light must compose once");
    presenter.shutdown();
    options = kit.options;
    kit.save("panes", image(2048, 2, 0xffffffff));
    kit.surfaces(
        R"({"id":20,"source":20,"family":"paper","size":[2,2],"sole":1,"contact":[1,1],"pane":[0,0,2,2],"opening":96},
                    {"id":21,"source":21,"family":"paper","size":[2,2],"sole":1,"contact":[1,1],"pane":[0,0,2,2],"opening":96})");
    env.open(options);
    for (auto& line : tiles[0]) std::fill_n(line, 64, 6);
    auto project = [&](Picture& panel, bool blocked)
    {
        tiles[1][1][1] = int16_t(panel.record.id * 2);
        tiles[0][0][1] = tiles[0][1][0] = 8;    // Outside on the far side of both wall orientations.
        tiles[1][2][1] = tiles[1][1][2] = blocked ? 12 : 0;
        env.layout(tiles, sprites);
        env.beginScene(80, 45, -40, 8);
        env.place(room.draw, 1, 1, DrawLayer::Ground);
        env.place(panel.draw, 1, 1, DrawLayer::Building);
        env.beginView(0, 0);
        return paint(env);
    };
    options.weather = Weather::Storm;
    options.motionTime = 2300;
    options.fixedTime = 2300;
    env.setOptions(options);
    const auto indoor = project(left, false);
    options.fixedTime = 4500;
    env.setOptions(options);
    require(indoor == project(left, false), "Lightning reached sheltered floors");
    options = kit.options;
    env.setOptions(options);
    for (auto* panel : { &left, &right })
    {
        const auto open = project(*panel, false), closed = project(*panel, true);
        int changes = 0;
        for (int n = 0; n < int(open.size()); ++n)
            if (open[n] != closed[n])
            {
                require(panel == &left ? n % 160 < 94 : n % 160 >= 66, "Window cast through the wrong wall plane");
                ++changes;
            }
        require(changes > 100, "A partition must block the beam from a registered window");
    }
    paneSurfaces(kit);
}
}

int main()
{
    try
    {
        parser();
        mapGeometry();
        groundExpansion();
        Kit kit;
        discovery(kit);
        invalidKits(kit);
        reflectionsAndTime(kit);
        forecasts(kit);
        worldWeather(kit);
        sceneWeather(kit);
        scrollingWater(kit);
        atmosphere(kit);
        ambientLife(kit);
        groupedLighting(kit);
        scrollingMaterials(kit);
        shorelinePatch(kit);
        worldFoundations(kit);
        worldDepthTies();
        worldTravel(kit, false);
        worldTravel(kit, true);
        sceneTravel(kit);
        battleTravel(kit);
        ownership(kit);
        detailsAndWorld(kit);
        toggleCachedLotus(kit);
        worldRelief(kit);
        bridgeShadow(kit);
        overcastContacts(kit);
        scenePlayerShadow(kit);
        stanceContacts(kit);
        battleShadowCoverage(kit);
        wallProjection(kit);
        wallLighting(kit);
        turfJoints(kit);
        marshSurface();
        courtyardMaterials();
        windowSides();
        roomLighting();
        interiors(kit);
        return 0;
    } catch (const std::exception& e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}

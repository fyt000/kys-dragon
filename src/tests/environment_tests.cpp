// Self-contained fixture for the native optional biome layer. No game archives.
#include <kys/map_effects/cli.hpp>
#include "test_support.h"
#include <kys/map_effects/interiors.hpp>
#include "kys_presenter.h"
#include "kys_content.h"
#include <SDL3_image/SDL_image.h>
#include <algorithm>
#include <array>
#include <deque>
#include <filesystem>
#include <initializer_list>
#include <fstream>
#include <stdexcept>

using namespace kysppc;
namespace biome = maps::biome;
using maps::GroundMode;
using maps::LightningPath;
using maps::RainMask;
using maps::WorldTileInfo;
using maps::WorldWeather;
using maps::expandGroundTiles;
namespace fs = std::filesystem;

namespace
{
using Image = std::shared_ptr<SDL_Surface>;

Image image(int w, int h, uint32_t color)
{
    Image s(SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888), SDL_DestroySurface);
    UNSCOPED_INFO("Surface allocation");
    REQUIRE((s && SDL_FillSurfaceRect(s.get(), nullptr, color)));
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

// Catch's default vector comparison prints millions of entries for a single bad pixel.
template <class T> bool sameRaster(const std::vector<T>& a, const std::vector<T>& b, int width)
{
    if (a.size() != b.size())
    {
        UNSCOPED_INFO("Raster sizes " << a.size() << " and " << b.size());
        return false;
    }
    const auto [left, right] = std::mismatch(a.begin(), a.end(), b.begin());
    if (left == a.end()) return true;
    const auto i = left - a.begin();
    UNSCOPED_INFO("First mismatch at (" << i % width << ", " << i / width << ") " << *left << " vs " << *right);
    return false;
}

void requireMapError(maps::ErrorCode expected, auto operation)
{
    try
    {
        operation();
        FAIL("Expected a map effects error");
    } catch (const maps::Error& error)
    {
        UNSCOPED_INFO(error.what());
        REQUIRE(error.code() == expected);
    }
}

struct Kit
{
    dragon_test::Scratch scratch;
    const fs::path& root = scratch.dir;
    EnvironmentOptions options;
    std::string manifest;

    void save(const std::string& name, const Image& src)
    {
        UNSCOPED_INFO("Writing synthetic texture");
        REQUIRE(IMG_SavePNG(src.get(), (root / (name + ".png")).string().c_str()));
    }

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

TEST_CASE("Biome arguments validate time and lighting options", "[environment]")
{
    EnvironmentOptions options;
    std::string args[] = { "--biomes", "folder", "--light", "cycle", "--weather", "rain", "--no-details",
        "--no-reflections", "--at-ms", "0" };
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(a.data());
    EnvironmentOptions standalone;
    standalone.validate();
    int at = 2;
    UNSCOPED_INFO("Parse an explicit day/night cycle");
    REQUIRE(maps::cli::parse(standalone, at, int(argv.size()), argv.data()));
    REQUIRE_THROWS_AS(standalone.validate(), maps::Error);
    for (int i = 0; i < int(argv.size()); ++i)
    {
        UNSCOPED_INFO("Recognize environment arguments");
        REQUIRE(maps::cli::parse(options, i, int(argv.size()), argv.data()));
    }
    options.validate();
    UNSCOPED_INFO("Parse all options");
    REQUIRE((options.fixedTime == 0 && !options.details && !options.reflections && options.light == Sunlight::Cycle
        && options.weather == Weather::Rain));
    std::string storm = "storm";
    std::array<char*, 2> flags{ args[4].data(), storm.data() };
    int index = 0;
    UNSCOPED_INFO("Storm must round-trip through CLI and capture metadata");
    REQUIRE((maps::cli::parse(options, index, 2, flags.data()) && options.weather == Weather::Storm
        && weatherName(options.weather) == "storm"));
    options.directory.clear();
    REQUIRE_THROWS_AS(options.validate(), maps::Error);
    for (std::string input : { "-1", "4.2", "86400001", "" })
    {
        int i = 0;
        std::array<char*, 2> bad{ args[8].data(), input.data() };
        REQUIRE_THROWS_AS(maps::cli::parse(options, i, 2, bad.data()), maps::Error);
    }
    int i = 0;
    REQUIRE_THROWS_AS(maps::cli::parse(options, i, 1, argv.data()), maps::Error);
}

TEST_CASE("Biome discovery respects installed and explicit paths", "[environment]")
{
    Kit kit;
    EnvironmentOptions options;
    UNSCOPED_INFO("Start with the day/night cycle");
    REQUIRE(options.light == Sunlight::Cycle);
    const auto game = kit.root.string();
    options.discover(game, true);
    UNSCOPED_INFO("A game without a kit must still load");
    REQUIRE((options.directory.empty() && !options.battles()));
    const auto installed = kit.root / "biomes";
    fs::create_directory(installed);
    std::ofstream(installed / "biome.json") << kit.manifest;
    options.discover(game, false);
    UNSCOPED_INFO("Classic and missing base packs must bypass a staged kit");
    REQUIRE(options.directory.empty());
    options.discover(game, true);
    UNSCOPED_INFO("Installed kit covers battles");
    REQUIRE((options.battles() && fs::path(options.directory) == installed));
    options.battleLighting = false;
    UNSCOPED_INFO("Battle opt-out");
    REQUIRE(!options.battles());
    options = kit.options;
    options.discover(game, true);
    UNSCOPED_INFO("Explicit kit takes priority");
    REQUIRE((options.directory == game && options.battles()));
    REQUIRE_THROWS_AS(options.discover(game, false), maps::Error);
    options = { };
    options.enabled = false;
    options.discover(game, true);
    UNSCOPED_INFO("Plain HD must bypass a staged kit");
    REQUIRE(options.directory.empty());
}

TEST_CASE("Malformed biome kits are rejected", "[environment]")
{
    Kit kit;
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
        requireMapError(maps::ErrorCode::InvalidMetadata,
            [&]
            {
                env.open(kit.options);
            });
    }
    kit.write(R"({"version":2})");
    requireMapError(maps::ErrorCode::UnsupportedVersion,
        [&]
        {
            env.open(kit.options);
        });
    kit.write(kit.manifest);
    kit.mask(false);
    requireMapError(maps::ErrorCode::InvalidImage,
        [&]
        {
            env.open(kit.options);
        });
    kit.mask();
}

TEST_CASE("Water reflections follow the presentation clock", "[environment]")
{
    Kit kit;
    Environment env;
    auto options = kit.options;
    options.details = false;
    env.open(options);
    Picture lake(1, 0, 0, 80, 45), actor(2, 25, 8, 25, 15, 0xffc93321), grass(4, 34, 22, 7, 22);
    env.beginScene(80, 45, 0, 0);
    for (auto* pic : { &lake, &actor, &grass }) env.place(pic->draw);
    env.beginView(0, 0);
    auto wet = paint(env);
    UNSCOPED_INFO("A fixed clock must reproduce every pixel");
    REQUIRE(wet == paint(env));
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
        UNSCOPED_INFO("Mirror escaped the water or overwrote grass");
        REQUIRE((!onActor && !onGrass && y >= 45));
    }
    UNSCOPED_INFO("Actor must appear in the water");
    REQUIRE(changes > 200);
    SDL_Rect clip{ 12, 7, 52, 40 };
    const auto clipped = paint(env, &clip);
    for (int i = 0; i < int(dry.size()); ++i)
    {
        const int x = i % 160, y = i / 160;
        const bool inside = x >= 12 && x < 64 && y >= 7 && y < 47;
        UNSCOPED_INFO("Effect escaped the presenter clip");
        REQUIRE((clipped[i] == (inside ? dry[i] : base)));
    }
    options.weather = Weather::Rain;
    env.setOptions(options);
    const auto rain = paint(env);
    options.fixedTime = 1510;
    env.setOptions(options);
    UNSCOPED_INFO("Rain must move");
    REQUIRE(paint(env) != rain);
    options.enabled = false;
    env.setOptions(options);
    UNSCOPED_INFO("Switching the layer off changes no pixels");
    REQUIRE(paint(env) == std::vector<uint32_t>(160 * 90, base));
}

TEST_CASE("Weather forecasts blend across time boundaries", "[environment]")
{
    Kit kit;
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
        scene::Tiles tiles{ };
        tiles[id == 25 ? scene::Building : scene::Ground][32][32] = 2;
        env.layout(tiles, sprites);
        env.beginMapArea(area, options, MapKind::Scene);
        env.place(tile.draw);
        env.finishMap();
        options.fixedTime = 0;
        UNSCOPED_INFO("Initial biome forecast");
        REQUIRE(env.shadeMap(out.get(), 2, area, area, options) == classic);
        options.fixedTime = 239999;
        env.setOptions(options);
        UNSCOPED_INFO("Classic weather lasts four minutes");
        REQUIRE(env.weather() == classic);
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
            UNSCOPED_INFO("Stable weather on resident terrain");
            REQUIRE((env.weather() == w && env.reusableMap(options)));
        }
        UNSCOPED_INFO("Biome forecast must visit exactly its allowed weather set");
        REQUIRE(seen == expected);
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
    UNSCOPED_INFO("Boundary reports the target but starts at the previous lighting");
    REQUIRE((lawn(240000) == clear && env.weather() == Weather::Rain));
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
        UNSCOPED_INFO("Sunlight and drizzle must progress monotonically");
        REQUIRE((red < lastRed && drops > lastDrops));
        lastRed = red;
        lastDrops = drops;
    }
    const auto settled = lawn(252000);
    options.weather = Weather::Rain;
    UNSCOPED_INFO("Cross-fade must end at explicit rain");
    REQUIRE(lawn(2300) == settled);
    // A real strike falls 5711 ms into the thirteenth plains forecast.
    options.weather = Weather::Auto;
    options.fixedTime = 3125711;
    LightningPath gated;
    UNSCOPED_INFO("Storm must not flash in a half-clear sky");
    REQUIRE((env.shadeMap(out.get(), 2, area, area, options, nullptr, nullptr, &gated) == Weather::Storm
        && gated.start == 0));
    options.weather = Weather::Storm;
    env.shadeMap(out.get(), 2, area, area, options, nullptr, nullptr, &gated);
    UNSCOPED_INFO("Gating fixture must coincide with an active strike");
    REQUIRE(gated.start > 0);
    const auto idle = lawn(2300), peak = lawn(4500);
    int core = 0;
    for (size_t i = 0; i < peak.size(); ++i) core += int(peak[i] >> 16 & 255) - int(idle[i] >> 16 & 255) > 100;
    UNSCOPED_INFO("A narrow bright bolt must stand out from the gentle ambient pulse");
    REQUIRE((core > 30 && core < 600));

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
        UNSCOPED_INFO("Unexpected fork count or lightning during a fade");
        REQUIRE(branches == forks);
        Environment crop;
        crop.shareKit(env);
        crop.copyMapArea(env, { 8, 3, 64, 38 });
        crop.finishMap();
        auto frame = image(128, 76, base);
        crop.shadePatch(frame.get(), 2, area, area, settings, nullptr, actor.draw, path);
        for (int y = 4; y < 72; ++y)
            for (int x = 4; x < 124; ++x)
            {
                UNSCOPED_INFO("Cropped weather diverged from the published forecast");
                REQUIRE(pixel(frame.get(), x, y) == pixel(page.get(), x + 16, y + 6));
            }
        return path.start;
    };
    const float firstStrike = replay(72092, 1);
    UNSCOPED_INFO("Secondary bolt must use a different strike seed");
    REQUIRE(replay(75574, 4) != firstStrike);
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
        UNSCOPED_INFO("Lightning must enter from open sky and stop at the first roof");
        REQUIRE((enclosed ? bolt.start < 0 : bolt.start > 0 && bolt.stop[0] == 16));
        return pixels(frame.get());
    };
    const SDL_Rect below{ 0, 24, 160, 66 };
    const auto closed = courtyard(true), clipped = courtyard(false, &below), full = courtyard(false);
    const auto first = below.y * 160;
    UNSCOPED_INFO("A clipped strike reappeared below a sheltered band");
    REQUIRE((std::equal(full.begin() + first, full.end(), closed.begin() + first)
        && std::equal(full.begin() + first, full.end(), clipped.begin() + first)));

    Environment patch;
    patch.shareKit(env);
    patch.copyMapArea(env, { 0, 12, 80, 33 });
    patch.finishMap();
    auto crop = image(160, 66, base);
    patch.shadePatch(crop.get(), 2, area, area, options, nullptr, grass.draw, bolt);
    const auto part = pixels(crop.get());
    UNSCOPED_INFO("Traveller crop lost the roof above its material grid");
    REQUIRE(std::equal(part.begin() + 4 * 160, part.end(), full.begin() + first + 4 * 160));
}

TEST_CASE("World weather follows map regions", "[environment]")
{
    Kit kit;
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
    UNSCOPED_INFO("Initial world weather");
    REQUIRE((sample(grass, 0, &travel).next == Weather::Clear));
    for (int i = 1; i <= 8; ++i)
    {
        UNSCOPED_INFO("Crossing a weather boundary repeatedly must keep the original sky");
        REQUIRE((sample(i % 2 ? snow : grass, i * 400, &travel).weight(Weather::Clear) == 256));
    }
    sample(snow, 4000, &travel);
    UNSCOPED_INFO("A sustained biome change must fade in after a short delay");
    REQUIRE(
        (sample(snow, 5499, &travel).next == Weather::Clear && sample(snow, 5500, &travel).weight(Weather::Snow) == 0
            && sample(grass, 7000, &travel).weight(Weather::Snow) == 40));
    UNSCOPED_INFO("Returning during a fade must reverse it without a jump");
    REQUIRE((sample(grass, 8500, &travel).weight(Weather::Snow) == 128
        && sample(grass, 10000, &travel).weight(Weather::Snow) == 40
        && sample(grass, 11500, &travel).weight(Weather::Clear) == 256));
    UNSCOPED_INFO("Capture and explicit weather must bypass travel history");
    REQUIRE((sample(snow, 12000).weight(Weather::Snow) == 256
        && sample(snow, 12000, &travel, Weather::Rain).weight(Weather::Rain) == 256));
    UNSCOPED_INFO("Scheduled rain must keep its calendar fade across forest edges");
    REQUIRE((sample(grass, 240000, &travel).next == Weather::Rain
        && sample(grass, 246000, &travel).weight(Weather::Rain) == 128
        && sample(trees, 252000, &travel).weight(Weather::Rain) == 256));
    for (int i = 1; i <= 24; ++i)
    {
        const auto field = sample(grass, i * 240000).next, forest = sample(trees, i * 240000).next;
        UNSCOPED_INFO("A few world trees must never start or stop a storm");
        REQUIRE((field == forest || (field == Weather::Clear && forest == Weather::Mist)));
    }
}

TEST_CASE("Scene weather stays consistent across a visit", "[environment]")
{
    Kit kit;
    auto live = kit.options;
    live.fixedTime.reset();
    Environment env;
    env.open(live);
    Picture grass(4, 0, 0, 270, 125), trees(25, 215, 0, 55, 125), snow(7, 0, 0, 80, 45), sand(22, 0, 0, 80, 45);
    SpriteGroup sprites(26);
    for (auto* p : { &grass, &trees, &snow, &sand }) sprites[p->record.id].hd = &p->record;
    scene::Tiles tiles{ };
    auto enter = [&](int ground, int scene = 1, bool battle = false)
    {
        for (auto& row : tiles[scene::Ground]) std::ranges::fill(row, int16_t(ground * 2));
        env.layout(tiles, sprites, battle ? MapKind::Battle : MapKind::Scene, GroundMode::Open, scene);
        env.beginScene(270, 125, 0, 0);
        env.place(grass.draw);
        env.place(trees.draw);
        env.beginView(0, 0);
        return env.weather();
    };
    env.leaveScene({ Weather::Rain, Weather::Clear, 20 });
    UNSCOPED_INFO("Entry must inherit the visible world sky during a fade");
    REQUIRE(enter(4) == Weather::Rain);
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
        UNSCOPED_INFO("A camera or clock change replaced the entry sky");
        REQUIRE(settings.pageForecast->weight(Weather::Rain) == 256);
    }
    UNSCOPED_INFO("Layout rebuilds, battle and return must retain the visit");
    REQUIRE((enter(7) == Weather::Rain && enter(22, 1, true) == Weather::Rain && enter(4) == Weather::Rain));
    auto manual = live;
    manual.weather = Weather::Clear;
    env.setOptions(manual);
    UNSCOPED_INFO("Manual weather must override the visit");
    REQUIRE(env.weather() == Weather::Clear);
    env.setOptions(live);
    UNSCOPED_INFO("Returning to automatic weather must restore the visit");
    REQUIRE(env.weather() == Weather::Rain);
    env.leaveScene({ Weather::Rain, Weather::Clear, 200 });
    UNSCOPED_INFO("Re-entering the same scene must use the new outdoor weather");
    REQUIRE(enter(4) == Weather::Clear);
    env.leaveScene(Weather::Storm);
    UNSCOPED_INFO("Snow, desert and temperate scenes must adapt the same outdoor storm");
    REQUIRE((enter(7) == Weather::Snow && enter(22, 2) == Weather::Dust && enter(4, 3) == Weather::Storm));
    env.leaveScene(Weather::Rain);
    UNSCOPED_INFO("Rain must adapt to snow and desert");
    REQUIRE((enter(7) == Weather::Snow && enter(22, 2) == Weather::Clear));
    env.leaveScene();
    for (int x = 0; x < 16; ++x) std::ranges::fill(tiles[scene::Building][x], int16_t(50));
    env.setOptions(kit.options);
    UNSCOPED_INFO("Fallback climate must include trees outside the viewport");
    REQUIRE(enter(4) == Weather::Mist);
    auto later = kit.options;
    later.fixedTime = 480000;
    env.setOptions(later);
    UNSCOPED_INFO("A clock update cannot reroll the current visit");
    REQUIRE(enter(4) == Weather::Mist);
    env.leaveScene();
    const auto rolled = enter(4);
    env.leaveScene();
    UNSCOPED_INFO("The same scene and forecast period must reproduce without world history");
    REQUIRE(enter(4) == rolled);
}

TEST_CASE("Water remains aligned while the camera scrolls", "[environment]")
{
    Kit kit;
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
        UNSCOPED_INFO("Resolved world weather");
        REQUIRE(env.shadeMap(out.get(), 2, view, canvas, options) == expected);
        return pixels(out.get());
    };
    const auto original = paintArea(page, canvas);
    auto comparePatch = [&]
    {
        const auto full = paintArea(page, canvas), part = paintArea(patch, area);
        for (int y = 0; y < area.h * 2; ++y)
            for (int x = 0; x < area.w * 2; ++x)
            {
                UNSCOPED_INFO("A cropped water pass must have the same waves and moon path as its background");
                REQUIRE(part[y * area.w * 2 + x]
                    == full[(y + 2 * (area.y - canvas.y)) * canvas.w * 2 + x + 2 * (area.x - canvas.x)]);
            }
        return full;
    };
    UNSCOPED_INFO("Frozen clock reproduces the world scroll");
    REQUIRE(comparePatch() == original);
    const auto waveTime = options.fixedTime;
    options.fixedTime = 3100;
    UNSCOPED_INFO("Water must move even with clear weather and a stationary camera");
    REQUIRE(comparePatch() != original);
    options.motionTime = waveTime;
    UNSCOPED_INFO("A paused map must resume at its visible wave phase");
    REQUIRE(comparePatch() == original);
    options.motionTime.reset();
    UNSCOPED_INFO("The same terrain can be relit without loading more art");
    REQUIRE(page.reusableMap(options));
    options.weather = Weather::Mist;
    const auto mist = comparePatch();
    UNSCOPED_INFO("Mist must be deterministic across page and cropped draws");
    REQUIRE(mist == comparePatch());
    options.weather = Weather::Storm;
    options.motionTime = 2300;
    auto strike = [&](int ms)
    {
        options.fixedTime = ms;
        UNSCOPED_INFO("Lightning invalidated the terrain");
        REQUIRE(page.reusableMap(options));
        return comparePatch();
    };
    auto brightness = [](const auto& pixels)
    {
        int sum = 0;
        for (auto c : pixels) sum += int(c & 255) + int(c >> 8 & 255) + int(c >> 16 & 255);
        return sum;
    };
    const auto idle = strike(2300), peak = strike(4500);
    UNSCOPED_INFO("Deterministic lightning and complete fade");
    REQUIRE((peak == strike(4500) && idle == strike(4860)));
    UNSCOPED_INFO("Two distinct lightning pulses");
    REQUIRE((brightness(peak) > brightness(strike(4620)) && brightness(strike(4620)) > brightness(strike(4580))
        && brightness(strike(4580)) > brightness(idle)));
    UNSCOPED_INFO("Skipped slot must stay quiet");
    REQUIRE((strike(30564) == idle && strike(33966) == idle));
    const auto nearby = strike(72092), distant = strike(75574);
    UNSCOPED_INFO("Reproducible distant strike after a stronger bolt");
    REQUIRE((brightness(nearby) > brightness(distant) && brightness(distant) > brightness(idle)
        && nearby == strike(72092) && distant == strike(75574)));
    options.weather = Weather::Auto;
    options.fixedTime = 245000;
    const auto fading = comparePatch();
    UNSCOPED_INFO("Mid-fade cropped weather must reproduce");
    REQUIRE((fading == comparePatch() && fading != idle));
    options.weather = Weather::Rain;
    UNSCOPED_INFO("Storm darkens the rainy sky");
    REQUIRE(brightness(comparePatch()) > brightness(idle));
    options.weather = Weather::Storm;
    options.motionTime = 2600;
    UNSCOPED_INFO("Storm streaks move between flashes");
    REQUIRE(comparePatch() != idle);
    options.light = Sunlight::Day;
    UNSCOPED_INFO("Changing the sun bearing invalidates the shadow layout");
    REQUIRE(!page.reusableMap(options));
    kit.save("waves", image(512, 512, 0xff758193));
}

TEST_CASE("Atmospheric effects respect weather and sunlight", "[environment]")
{
    Kit kit;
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
    UNSCOPED_INFO("A settlement must bloom at night with details enabled");
    REQUIRE(full[28 * 320 + 126] != night[28 * 320 + 126]);
    NightLights lights;
    auto deferred = image(320, 180, base);
    page.shadeMap(deferred.get(), 2, view, canvas, options, nullptr, nullptr, nullptr, nullptr, &lights);
    UNSCOPED_INFO("Night bloom must leave the terrain raster");
    REQUIRE((!lights.strips.empty() && pixels(deferred.get()) != full));
    lights.paint(deferred.get(), canvas);
    UNSCOPED_INFO("Deferred settlement lights must match the software night pass");
    REQUIRE(pixels(deferred.get()) == full);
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
        UNSCOPED_INFO("Night lights must respect partial material samples");
        REQUIRE(pixels(actual.get()) == pixels(expected.get()));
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
            UNSCOPED_INFO("Cropped bloom must match the page inside the clip only");
            REQUIRE((pixel(part.get(), x, y) == (SDL_PointInRect(&point, &clip) ? expected : base)));
        }
    auto out = image(320, 180, base), strips = image(320, 180, base);
    const auto sky = Environment::horizon(options);
    Environment::paintHorizon(out.get(), sky);
    UNSCOPED_INFO("Horizon must fade before mid-screen");
    REQUIRE((pixel(out.get(), 0, 0) != base && pixel(out.get(), 0, 60) == base));
    for (SDL_Rect band : { SDL_Rect{ 0, 0, 320, 21 }, { 0, 21, 320, 159 } })
    {
        SDL_SetSurfaceClipRect(strips.get(), &band);
        Environment::paintHorizon(strips.get(), sky);
    }
    UNSCOPED_INFO("Horizon must be independent of clipping");
    REQUIRE(pixels(out.get()) == pixels(strips.get()));

    // Exercise the presenter's resident page path, including a repeated
    // frame with no new terrain uploads and a traveller crossing the veil.
    auto terrain = image(352, 200, base), actor = image(32, 32, base), display = image(320, 180, 0);
    SurfaceHandle screen;
    screen = SDL_CreateSurface(320, 180, SDL_PIXELFORMAT_ARGB8888);
    RendererHandle renderer;
    renderer = SDL_CreateSoftwareRenderer(display.get());
    Presenter presenter;
    presenter.bindTarget(screen);
    presenter.submit({ terrain.get(), { 12, 4, 320, 180 }, actor.get(), { 0, 0, 32, 32 }, { 100, 0, 32, 32 }, 1, sky });
    UNSCOPED_INFO("Render the world horizon");
    REQUIRE((renderer && presenter.present(renderer) && SDL_RenderPresent(renderer)));
    const auto shown = pixels(display.get());
    UNSCOPED_INFO("Horizon must cover the page and traveller once without a seam");
    REQUIRE((shown[110] != base && shown[110] == shown[90] && shown[320 * 90] == base));
    SDL_FillSurfaceRect(display.get(), nullptr, 0);
    UNSCOPED_INFO("Repeating a resident world frame must preserve the horizon");
    REQUIRE((presenter.repeatFrame(renderer) && SDL_RenderPresent(renderer) && pixels(display.get()) == shown));

    // Present successive drops over the same texture revision. Shelter the
    // left half and override a strip on the right with the actor's mask.
    RainMask mask{ { 0, 0, 320, 180 }, std::vector<uint8_t>(320 * 180) };
    for (int y = 0; y < 180; ++y) std::fill_n(mask.exposure.data() + 320 * y + 160, 160, 255);
    RainMask cover{ { 240, 0, 32, 180 }, std::vector<uint8_t>(32 * 180) };
    auto shower = [&](uint64_t tick)
    {
        RainLayer rain{ &mask, &cover, mask.bounds, false, Weather::Rain, tick };
        presenter.submit({ terrain.get(), { 12, 4, 320, 180 }, nullptr, { }, { }, 2, { }, 0, &rain });
        UNSCOPED_INFO("Present rain over cached terrain");
        REQUIRE((presenter.present(renderer) && SDL_RenderPresent(renderer)));
        const auto result = pixels(display.get());
        for (int i = 0; i < 320 * 180; ++i)
            if (i % 320 < 160 || (i % 320 >= 240 && i % 320 < 272))
            {
                UNSCOPED_INFO("Live rain crossed a sheltered pixel");
                REQUIRE(result[i] == base);
            }
        return result;
    };
    const auto rainy = shower(2300);
    UNSCOPED_INFO("Rain must advance independently of terrain uploads");
    REQUIRE((rainy != shower(2316) && rainy == shower(2300)));
    SDL_FillSurfaceRect(display.get(), nullptr, 0);
    UNSCOPED_INFO("A repeated page must replay the same rain batch");
    REQUIRE((presenter.repeatFrame(renderer) && SDL_RenderPresent(renderer) && pixels(display.get()) == rainy));
    UNSCOPED_INFO("Hold a rainy page for travel");
    REQUIRE(presenter.holdFrame());
    shower(2350);
    presenter.blendHeldFrame(renderer, 255);
    UNSCOPED_INFO("Dissolve must preserve the outgoing rain");
    REQUIRE((SDL_RenderPresent(renderer) && pixels(display.get()) == rainy));
    presenter.releaseFrame();
    presenter.shutdown();
}

TEST_CASE("Ambient life responds to the local environment", "[environment]")
{
    Kit kit;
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
    UNSCOPED_INFO("A red canopy alone must not produce petals");
    REQUIRE(forest(red) == plain);
    auto labelled = [&](std::string_view tags, const Picture& tree)
    {
        kit.surfaces(std::string(R"({"id":25,"source":25,)") + std::string(tags) + "}");
        env.open(options);
        return forest(tree);
    };
    const auto autumn = labelled(R"("family":"autumn")", green);
    const auto petals = labelled(R"("family":"blossoms","petals":true)", green);
    UNSCOPED_INFO("Petals must depend on the tag alone");
    REQUIRE((petals == forest(red) && petals != plain));
    UNSCOPED_INFO("Autumn leaves must differ from blossom petals");
    REQUIRE((autumn != plain && autumn != petals));
    fs::remove(kit.root / "surfaces.json");
    options.weather = Weather::Mist;
    env.setOptions(options);
    const auto mist = forest(red);
    UNSCOPED_INFO("A fixed clock must reproduce wisps and petals");
    REQUIRE(mist == paint(env));
    const SDL_Rect clip{ 23, 11, 79, 63 };
    const auto cropped = paint(env, &clip);
    for (int y = 0; y < 90; ++y)
        for (int x = 0; x < 160; ++x)
        {
            const SDL_Point point{ x, y };
            UNSCOPED_INFO("Clipping must preserve partial wisps and petal strokes");
            REQUIRE((cropped[y * 160 + x] == (SDL_PointInRect(&point, &clip) ? mist[y * 160 + x] : base)));
        }
    options.fixedTime = 4400;
    env.setOptions(options);
    UNSCOPED_INFO("Mist and petals must drift with the clock");
    REQUIRE(mist != paint(env));
}

TEST_CASE("Grouped lighting preserves layer order", "[environment]")
{
    Kit kit;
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
            UNSCOPED_INFO("Grouped light changed a full-resolution texel");
            REQUIRE(pixels(result.get()) == pixels(scalar.get()));
            // Exercise actual slice boundaries without depending on the
            // host's speed or a worker finishing before the next frame.
            SDL_FillSurfaceRect(sliced.get(), nullptr, 0);
            for (int y = 0; y < sliced->h; y += 32)
            {
                const SDL_Rect strip{ 0, y, sliced->w, std::min(32, sliced->h - y) };
                env.shadeMap(sliced.get(), 4, view, view, options, input.get(), &strip);
            }
            UNSCOPED_INFO("Light or particles differ across row slices");
            REQUIRE(pixels(sliced.get()) == pixels(result.get()));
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
            UNSCOPED_INFO("A newly lit margin missed or repeated weather");
            REQUIRE(pixels(sliced.get()) == pixels(result.get()));
        }
    }
    UNSCOPED_INFO("Relighting must leave the original art unchanged");
    REQUIRE(pixels(input.get()) == unlit);
}

TEST_CASE("Material shading follows scrolling map coordinates", "[environment]")
{
    Kit kit;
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
            UNSCOPED_INFO("Moving a material grid changed the coast, a light or a projected shadow");
            REQUIRE(a == b);
        }
        // Same positions and source images, different foreground order.
        const SDL_Rect area{ -88, -11, 106, 73 };
        render(rolling, area, true);
        std::swap(layer[2], layer[3]);
        UNSCOPED_INFO("Changed depth order must invalidate overlap");
        REQUIRE(render(reference, area, false) == render(rolling, area, true));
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
            UNSCOPED_INFO("Cancelling a slide retained an incomplete light or shadow");
            REQUIRE(render(reference, turn, false) == render(rolling, turn, true));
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
    UNSCOPED_INFO("Removing a character left the back of its oval on the cached map");
    REQUIRE(render(rolling, page, true) == render(reference, page, false));
}

TEST_CASE("Shoreline patches follow the coast", "[environment]")
{
    Kit kit;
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
    UNSCOPED_INFO("A boat over water can reuse the static coast");
    REQUIRE((coast && patch.canReuseCoast(*coast, actor.draw, area)));
    auto beyond = area;
    beyond.x = canvas.x - 1;
    UNSCOPED_INFO("A cropped grid cannot read outside the visible coast");
    REQUIRE(!patch.canReuseCoast(*coast, actor.draw, beyond));
    Environment underlay;
    underlay.shareKit(page);
    UNSCOPED_INFO("An invalid actor crop must fail before copying any samples");
    requireMapError(maps::ErrorCode::InvalidArgument,
        [&]
        {
            underlay.copyMapArea(page, beyond);
        });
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
        UNSCOPED_INFO("Dry and wet terrain must both support a cropped actor pass");
        REQUIRE((field && patch.canReuseCoast(*field, actor.draw, area)));
        // The next page is allowed to reuse its material buffers. The
        // distance plane held by the visible frame must remain immutable.
        start(page, canvas, true);
        page.finishMap();
        UNSCOPED_INFO("Never overwrite the displayed coast");
        REQUIRE(coast != page.worldCoast());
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
                {
                    UNSCOPED_INFO("An actor crop must preserve coastal reflections, bridge shadows and rainfall");
                    REQUIRE(pixel(part.get(), u, y)
                        == pixel(out.get(), u + 4 * (area.x - canvas.x), y + 4 * (area.y - canvas.y)));
                }
        }
    }
}

TEST_CASE("World buildings respect ground foundations", "[environment]")
{
    Kit kit;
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
    UNSCOPED_INFO("Exposed water must remain water beside grass");
    REQUIRE(ground() == 0);
    bx = by = 100;
    UNSCOPED_INFO("Only the rendered foundation should inherit grass");
    REQUIRE((ground() == 4 && content->earth[100][100] == 0));
    content->earth[100][101] = 2;
    UNSCOPED_INFO("Keep a shoreline even when dry land is the first neighbor");
    REQUIRE(ground() == 0);
    content->earth[100][101] = 0;
    mask[9 * 36 + 18] = 0;
    UNSCOPED_INFO("An opening in the original landmark must stay open");
    REQUIRE(ground() == 0);
    mask[9 * 36 + 18] = 1;
    content->earth[100][100] = 2;
    UNSCOPED_INFO("Ordinary water must survive under a landmark");
    REQUIRE(ground() == 1);
    content->earth[100][100] = 0;
    content->earth[101][100] = 2;
    UNSCOPED_INFO("A water neighbor cannot provide dry ground");
    REQUIRE(ground() == 0);
    bx = by = 0;
    const auto classic
        = maps::worldPlacements(*content, sprites, { 100, 100, 640, 360 }, { .actor = 2, .ground = false });
    const auto lit = maps::worldPlacements(
        *content, sprites, { 100, 100, 640, 360 }, { .actor = 2, .ground = false, .environment = &env });
    UNSCOPED_INFO("Preserve classic anchor replacement");
    REQUIRE((classic.size() == 1 && classic.front().id == 2));
    UNSCOPED_INFO("Keep the landmark at a walkable anchor");
    REQUIRE((lit.size() == 2 && lit.front().id == 9 && lit.back().id == 2));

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
    const auto packed = maps::worldPlacements(
        *content, sprites, { 100, 100, 640, 360 }, { .actor = 2, .ground = false, .environment = &env });
    UNSCOPED_INFO("HD-only maps retain both the landmark and traveller at the same anchor");
    REQUIRE((packed.size() == 2 && packed[0].id == 9 && packed[0].depth == lit[0].depth && packed[1].id == 2));
    records[9].y = 25;
    const auto raised = maps::worldPlacements(*content, sprites, { 100, 100, 640, 360 }, { .ground = false });
    UNSCOPED_INFO("Convert HD pivots to one-based depth keys");
    REQUIRE((raised.size() == 1 && raised[0].depth == lit[0].depth - 1024));
    bx = by = 100;
    content->earth[101][100] = 8;
    records[9].world = std::make_shared<WorldTileInfo>();
    UNSCOPED_INFO("A compact landmark opening leaves the water exposed");
    REQUIRE(ground() == 0);
    records[9].world->coveredCells.push_back({ 0, 0 });
    UNSCOPED_INFO("Compact landmarks retain ground coverage without an RLE buffer");
    REQUIRE(ground() == 4);
}

TEST_CASE("Depth ties preserve world rendering order", "[environment]")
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
        const auto draws = maps::worldPlacements(
            *content, sprites, { 100, 100, width, width * 9 / 16 }, { .actor = 4, .ground = false });
        const size_t start = width == 800 ? 1 : 0;
        UNSCOPED_INFO("Culling must preserve the original depth tie order");
        REQUIRE((
            draws.size() == start + 3 && draws[start].id == 2 && draws[start + 1].id == 3 && draws[start + 2].id == 4));
    }
}

// The full-page reference renderers use their own projection and compositing.
// Share only the input sprites, camera dimensions and output surface.
struct TravelCamera
{
    static constexpr int w = 512, h = 320, px = 108, py = 54;
    static constexpr TPosition origin{ 1552, 234 };
    static constexpr int cx = origin.x, cy = origin.y + 32 * 18;

    Kit kit;
    EnvironmentOptions options = kit.options;
    std::deque<Picture> pictures;    // The sprite pointers must survive subsequent insertions.
    SpriteGroup sprites;
    HdPack art;
    Environment lighting;
    SurfaceHandle screen;
    Presenter presenter;
    DosPalette palette{ };
    scene::Tiles tiles{ };

    void open(std::string_view bank, size_t count, Weather weather)
    {
        std::ofstream(kit.root / "pack.json")
            << R"({"version":1,"logicalTile":[36,18],"banks":{")" << bank << R"(":)" << count << "}}";
        fs::create_directories(kit.root / "art/travel");
        art.open("", kit.root.string());
        sprites.resize(count);
        options.weather = weather;
        lighting.open(options);
        screen = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
        REQUIRE(screen);
        presenter.bindTarget(screen);
    }

    HdRecord& picture(int slot, int id, int width, int height, int anchorY, uint32_t color)
    {
        auto& p = pictures.emplace_back(id, 0, 0, width, height, color);
        auto& s = sprites.at(slot);
        s.hd = &p.record;
        s.anchorX = p.record.x = width / 2;
        s.anchorY = p.record.y = anchorY;
        s.surface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_ARGB8888);
        REQUIRE(s.surface);
        const auto name = "art/travel/" + std::to_string(slot);
        p.record.image = name + ".png";
        kit.save(name, p.draw.hd.image);
        return p.record;
    }

    HdRecord& localSprites(int wallWidth)
    {
        picture(1, 1, 240, 190, 95, base);
        picture(6, 6, wallWidth, 45, 43, 0xff2961d2);
        tiles[scene::Ground][32][32] = tiles[scene::Ground][33][32] = 2;
        return picture(2, 2, 22, 39, 37, 0xffb01d30);
    }

    std::vector<uint32_t> crop(SDL_Surface* full, int scale, TPosition shift = { })
    {
        auto view = image(w * scale, h * scale, 0);
        const SDL_Rect area{ (px - shift.x) * scale, (py - shift.y) * scale, view->w, view->h };
        REQUIRE(SDL_SetSurfaceBlendMode(full, SDL_BLENDMODE_NONE));
        REQUIRE(SDL_BlitSurface(full, &area, view.get(), nullptr));
        return pixels(view.get());
    }

    void worldTravel(bool backgroundJobs);
};

TEST_CASE_METHOD(TravelCamera, "Cached pages follow their map and terrain", "[environment][camera]")
{
    open("world", 4, Weather::Clear);
    picture(0, 1, 36, 18, 9, base);
    picture(2, 6, 4, 36, 36, 0xff1e52df);
    auto first = std::make_unique<GameContent>();
    auto second = std::make_unique<GameContent>();
    first->building[101][101] = 4;
    TerrainCache a, b;
    for (auto* terrain : { &a, &b })
    {
        terrain->begin(false);
        terrain->add({ &sprites[terrain == &a ? 2 : 0], 0, 32 * 18, 0, false, false, DrawLayer::Ground });
        terrain->finish();
    }
    REQUIRE(a.layoutRevision() == b.layoutRevision());
    maps::Renderer scroll(false);
    const maps::RenderContext context{ sprites, art, lighting, options, presenter };
    const auto world = [&](const GameContent& map)
    {
        REQUIRE(scroll.drawWorld(map, context, { 100, 100, w, h, 2 }) == maps::DrawResult::Ready);
        presenter.execute(screen.get());
        return scroll.usesSprite(sprites[2]);
    };
    const auto scene = [&](TerrainCache& terrain)
    {
        REQUIRE(scroll.drawScene({ terrain, palette }, context, { 32, 32, w, h, 2 }) == maps::DrawResult::Ready);
        presenter.execute(screen.get());
        return scroll.usesSprite(sprites[2]);
    };
    CHECK(world(*first));
    CHECK_FALSE(world(*second));
    CHECK(world(*first));
    CHECK(scene(a));
    CHECK_FALSE(scene(b));
    CHECK_FALSE(world(*second));    // The parked page belongs to the first world.
}

TEST_CASE_METHOD(TravelCamera, "Scrolling through a scene preserves rendered terrain", "[environment][camera]")
{
    open("scene", 26, Weather::Rain);
    localSprites(7);
    picture(5, 5, 20, 18, 16, 0xff0fa612);
    picture(25, 25, 180, 140, 138, 0xff5e6f42);
    lighting.layout(tiles, sprites);
    const SDL_Rect page{ -w / 2 - px, 32 * 18 - h / 2 - py, w + 2 * px, h + 2 * py };
    TerrainCache terrain;
    const auto update = [&](bool animate, int offset)
    {
        terrain.begin(animate);
        terrain.add({ &sprites[1], cx, cy, 0, false, false, DrawLayer::Ground });
        terrain.add({ &sprites[5], cx - 18, cy + 9, 3, false, true, DrawLayer::Building });
        terrain.add({ &sprites[6], cx + offset, cy, 12, false, true, DrawLayer::Building });
        terrain.finish();
    };
    update(false, 0);
    maps::Renderer scroll(false);
    const auto walk = [&](maps::Renderer& cache, int k, TPosition shift, int rise, int x, int y)
    {
        auto result = image(w * k, h * k, 0);
        UNSCOPED_INFO("HD scene travel unavailable");
        REQUIRE(cache.drawScene({ terrain, palette, origin }, { sprites, art, lighting, options, presenter },
                    { x, y, w, h, k, shift }, { 2, 9, rise })
            == maps::DrawResult::Ready);
        presenter.execute(result.get());
        const auto crop = cache.previewDepth(w * k, h * k);
        if (crop)
        {
            REQUIRE(crop->stride >= w * k);
            CHECK(crop->samples.size() == size_t(h * k - 1) * crop->stride + w * k);
        }
        else
        {
            CHECK(crop.error() == maps::ErrorCode::NotReady);
        }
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
        terrain.resolve(plan, art, page, origin.x, origin.y, palette, true);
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
        actor.alpha = maps::sceneActorAlpha(actor.x, actor.y, 9, blocks.data(), area.w, area.h, k);
        UNSCOPED_INFO("Scene wall must reveal only the covered torso");
        REQUIRE((actor.alpha == (shift.x || offset.x ? 100 : 42)));
        if (!noPlayer)
        {
            executeSprite(actor, full.get(), float(k), float(k));
            lighting.player(actor);
        }
        lighting.paint(full.get(), float(k), float(k));
        return crop(full.get(), k, shift);
    };
    for (int k : { 2, 4 })
    {
        const auto first = draw(k, { }, 0);
        UNSCOPED_INFO("Scene player, wall and wet reflections differ from a full redraw");
        REQUIRE(sameRaster(first, reference(k, { }, 0), w * k));
        UNSCOPED_INFO("Raised scene actor or cropped weather differs");
        REQUIRE(sameRaster(draw(k, { 9, 5 }, 7), reference(k, { 9, 5 }, 7), w * k));
        UNSCOPED_INFO("A moving player must restore the scene depth and material grid");
        REQUIRE(sameRaster(first, draw(k, { }, 0), w * k));
        const auto scripted = [&](int picture, TPosition position)
        {
            auto result = image(w * k, h * k, 0);
            UNSCOPED_INFO("Scripted camera must retain the map");
            REQUIRE(scroll.drawScene({ terrain, palette, origin }, { sprites, art, lighting, options, presenter },
                        { 32, 32, w, h, k }, { picture, 9, 0, position })
                == maps::DrawResult::Ready);
            presenter.execute(result.get());
            return pixels(result.get());
        };
        UNSCOPED_INFO("A scripted camera must preserve the off-centre player and shadows");
        REQUIRE(sameRaster(scripted(2, { 32, 34 }), reference(k, { }, 0, false, { 36, 18 }), w * k));
        const auto hidden = reference(k, { }, 0, true);
        UNSCOPED_INFO("A replaced or offscreen player leaves the scene intact");
        REQUIRE(sameRaster(scripted(-1, { 32, 32 }), hidden, w * k));
        REQUIRE(sameRaster(scripted(2, { 32, 55 }), hidden, w * k));
        UNSCOPED_INFO("Returning from a scripted camera restores the traveller");
        REQUIRE(sameRaster(draw(k, { }, 0), first, w * k));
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
        UNSCOPED_INFO("An incomplete animated scene cannot be published");
        REQUIRE(sameRaster(current, previous, w * 2));
        current = draw(2, { 9, 5 }, 7);
    }
    UNSCOPED_INFO("Scene animation must reach the static and depth layers together");
    REQUIRE(sameRaster(current, fresh, w * 2));
    UNSCOPED_INFO("Animated scene object must leave no stale mask");
    REQUIRE((old != draw(2, { }, 0)));
    // Force both raster buffers to slide in all directions. Shift the
    // foreground object between draws, including across the crop edge.
    int offset = -8;
    for (auto [x, y] : std::array<TPosition, 8>{
             { { 32, 40 }, { 24, 40 }, { 24, 32 }, { 32, 32 }, { 32, 24 }, { 40, 24 }, { 40, 32 }, { 32, 32 } } })
    {
        update(true, offset);
        maps::Renderer freshPage(false);
        UNSCOPED_INFO("Scrolled scene, mask or character differs from a freshly rendered page");
        REQUIRE(sameRaster(walk(scroll, 2, { }, 3, x, y), walk(freshPage, 2, { }, 3, x, y), w * 2));
        offset += 17;
    }
    update(false, 0);
    UNSCOPED_INFO("Full invalidation must replace the scene immediately");
    REQUIRE(sameRaster(draw(2, { }, 0), old, w * 2));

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
    UNSCOPED_INFO("Crossing a scene page must preserve the displayed sky");
    REQUIRE(scroll.weather() == Weather::Clear);
    lighting.layout(tiles, sprites, MapKind::Scene, GroundMode::Open, 1);
    grove();
    walk(scroll, 2, { }, 0, 32, 48);
    UNSCOPED_INFO("Rebuilding the same scene must preserve the displayed sky");
    REQUIRE(scroll.weather() == Weather::Clear);
    lighting.leaveScene(Weather::Mist);
    lighting.layout(tiles, sprites, MapKind::Scene, GroundMode::Open, 1);
    grove();
    walk(scroll, 2, { }, 0, 32, 48);
    UNSCOPED_INFO("Re-entry must inherit the new outdoor sky");
    REQUIRE(scroll.weather() == Weather::Mist);
}

EffectAccent battleGlow()
{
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
    return glow;
}

TEST_CASE_METHOD(TravelCamera, "Battle camera travel preserves terrain and lighting", "[environment][camera]")
{
    open("battle", 7, Weather::Clear);
    auto& fighter = localSprites(10);
    fighter.feet = std::vector<std::array<float, 2>>{ { -4.f, 0.f }, { 4.f, 0.f } };
    lighting.layout(tiles, sprites, MapKind::Battle);
    TerrainCache terrain;
    terrain.begin(false);
    terrain.add({ &sprites[1], cx, cy, 0, false, false, DrawLayer::Ground });
    terrain.add({ &sprites[6], cx + 4, cy + 2, 128, true, true, DrawLayer::Building });
    terrain.finish();
    maps::Renderer scroll(false);

    struct Frame
    {
        TPosition camera{ 32, 32 }, pose{ w / 2, h / 2 };
        int depth = 200;
        bool contacts = true;
        const EffectAccent* accent = nullptr;
    };

    auto renderScroll = [&](int k, const Frame& frame)
    {
        const auto& [camera, pose, depth, withContacts, accent] = frame;
        presenter.clear(screen);
        UNSCOPED_INFO("HD battle travel unavailable");
        REQUIRE(scroll.drawBattle({ terrain, palette, origin }, { sprites, art, lighting, options, presenter },
                    { camera.x, camera.y, w, h, k })
            == maps::DrawResult::Ready);
        SpriteDraw actor;
        UNSCOPED_INFO("Battle actors need full and coarse depth for the same page");
        REQUIRE(scroll.hasBattleDepth());
        REQUIRE(scroll.bindBattleDepth(actor));
        REQUIRE((actor.blocks && actor.coarseBlocks && actor.blockScale == k));
        CHECK(actor.coarseWidth == (actor.blockWidth + maps::depthBlockSide - 1) / maps::depthBlockSide);
        CHECK(actor.coarseHeight == (actor.blockHeight + maps::depthBlockSide - 1) / maps::depthBlockSide);
        actor.sprite = &sprites[2];
        actor.hd = art.sample(*actor.sprite);
        actor.x = pose.x;
        actor.y = pose.y;
        actor.clip = { 0, 0, w, h };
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

    auto renderReference = [&](int k, const Frame& frame)
    {
        const auto& [camera, pose, depth, withContacts, accent] = frame;
        const SDL_Rect page{ (camera.y - camera.x) * 18 - w / 2 - px, (camera.x + camera.y) * 9 - h / 2 - py,
            w + 2 * px, h + 2 * py };
        MapPlan plan;
        terrain.resolve(plan, art, page, origin.x, origin.y, palette, true);
        auto ground = image(page.w * k, page.h * k, 0);
        auto buildings = image(page.w * k, page.h * k, 0);
        const SDL_Rect area{ 0, 0, ground->w, ground->h };
        std::vector<int16_t> blocks(size_t(area.w) * area.h, -1);
        TileBatch batch;
        lighting.beginScene(page.w, page.h, page.x, page.y);
        plan.queue(batch, { ground.get(), page, k, { &area, 1 }, blocks.data(), buildings.get(), -1 }, &lighting);
        batch.flush(float(k), float(k));
        SDL_SetSurfaceBlendMode(buildings.get(), SDL_BLENDMODE_BLEND);
        UNSCOPED_INFO("Composite battle buildings");
        REQUIRE(SDL_BlitSurface(buildings.get(), nullptr, ground.get(), nullptr));
        lighting.beginView(0, 0);
        SpriteDraw actor;
        actor.sprite = &sprites[2];
        actor.hd = art.sample(*actor.sprite);
        actor.x = pose.x + px;
        actor.y = pose.y + py;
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
        return crop(ground.get(), k);
    };

    const auto verify = [&](int k, const Frame& frame)
    {
        CAPTURE(k, frame.camera.x, frame.camera.y, frame.pose.x, frame.pose.y, frame.depth, frame.accent != nullptr);
        const auto actual = renderScroll(k, frame);
        const auto expected = renderReference(k, frame);
        REQUIRE(sameRaster(actual, expected, w * k));
        return actual;
    };

    const auto glow = battleGlow();
    for (int k : { 2, 4 })
    {
        const auto noContacts = renderScroll(k, { .contacts = false });
        const auto withContacts = verify(k, { });
        UNSCOPED_INFO("Battle presenter execute() must apply fighter contact shadows");
        REQUIRE((withContacts != noContacts));
        verify(k, { .accent = &glow });
        verify(k, { .pose = { w / 2 + 4, h / 2 + 2 }, .depth = 64 });    // Behind the wall.
        verify(k, { .camera = { 34, 31 }, .pose = { w / 2 - 18, h / 2 - 9 } });
    }

    options.weather = Weather::Storm;
    options.fixedTime = 4500;
    lighting.setOptions(options);
    for (int k : { 2, 4 })
    {
        scroll.reset();
        INFO("Lightning must match across direct and resident battle terrain");
        verify(k, { });
    }
}

TEST_CASE_METHOD(TravelCamera, "Flattened battle buildings stay above interleaved ground", "[environment][camera]")
{
    open("battle", 4, Weather::Clear);
    picture(1, 1, 240, 190, 95, base);
    picture(3, 3, 20, 32, 30, 0x802050d0);
    using Placement = TerrainCache::Placement;
    const Placement ground{ &sprites[1], cx, cy, 0, false, false, DrawLayer::Ground };
    const Placement overlapping{ &sprites[1], cx + 4, cy + 2, 0, false, false, DrawLayer::Ground };
    const Placement wall{ &sprites[3], cx, cy, 64, true, true, DrawLayer::Building };

    const SDL_Rect area{ -w / 2, 32 * 18 - h / 2, w, h };
    const auto planFor = [&](std::initializer_list<Placement> placements)
    {
        TerrainCache terrain;
        terrain.begin(false);
        for (const auto& tile : placements) terrain.add(tile);
        terrain.finish();
        MapPlan plan;
        terrain.resolve(plan, art, area, origin.x, origin.y, palette, true);
        return plan;
    };
    const auto render = [&](const MapPlan& plan, SDL_Surface* buildings = nullptr)
    {
        auto surface = image(w * 2, h * 2, 0);
        const SDL_Rect clip{ 0, 0, surface->w, surface->h };
        std::vector<int16_t> depth(size_t(clip.w) * clip.h, -1);
        TileBatch batch;
        plan.queue(batch, { surface.get(), area, 2, { &clip, 1 }, depth.data(), buildings, -1 }, nullptr);
        batch.flush(2.f, 2.f);
        return std::pair{ pixels(surface.get()), std::move(depth) };
    };
    // With EXPAND_GROUND=0 a later tile can overlap an earlier translucent wall.
    const auto interleaved = planFor({ ground, wall, overlapping });
    const auto [flat, depth] = render(interleaved);
    const auto [ordered, orderedDepth] = render(planFor({ ground, overlapping, wall }));
    auto buildings = image(w * 2, h * 2, 0);
    const auto [floor, separateDepth] = render(interleaved, buildings.get());
    CHECK(sameRaster(flat, ordered, 2 * w));
    CHECK(sameRaster(depth, orderedDepth, 2 * w));
    CHECK(sameRaster(depth, separateDepth, 2 * w));
    CHECK(sameRaster(floor, render(planFor({ ground, overlapping })).first, 2 * w));
    // Compare inside the translucent wall, away from the page's clear color.
    const auto behindWall = (h - 2) * (2 * w) + w;
    CHECK(floor[behindWall] == base);
    CHECK(flat[behindWall] != floor[behindWall]);
    CHECK(depth[behindWall] == wall.depth);
}

TEST_CASE("Battle effect lights and contact shadows stay local", "[environment][camera]")
{
    Kit kit;
    auto options = kit.options;
    options.weather = Weather::Clear;
    Environment lighting;
    lighting.open(options);
    auto glow = battleGlow();
    Picture lawn(4, 0, 0, 160, 90);
    lighting.beginMapArea({ 0, 0, 160, 90 }, options, MapKind::Battle, true);
    lighting.place(lawn.draw);
    lighting.beginView(0, 0);
    lighting.battleEffect(40, 22, glow);
    UNSCOPED_INFO("An effect alone must schedule the contact pass");
    REQUIRE(lighting.hasFighters());
    auto pool = image(160, 90, base);
    lighting.paintContacts(pool.get(), 2, 2, options, { 0, 0, 160, 90 });
    UNSCOPED_INFO("A cyan effect must light its ground receiver");
    REQUIRE(((pixel(pool.get(), 80, 44) & 255) > (base & 255)));
    UNSCOPED_INFO("An effect must stay local");
    REQUIRE(pixel(pool.get(), 0, 0) == base);
    // SDL's software renderer has no custom MAX or screen blend. It must
    // still reuse the terrain and submit only the affected effect layers.
    {
        auto page = image(160, 90, base), result = image(160, 90, 0), reference = image(160, 90, base);
        RendererHandle driver;
        driver = SDL_CreateSoftwareRenderer(result.get());
        SurfaceHandle frame;
        frame = SDL_CreateSurface(160, 90, SDL_PIXELFORMAT_ARGB8888);
        Presenter layers;
        layers.bindTarget(frame);
        const SDL_Rect viewport{ 0, 0, 160, 90 };
        layers.submit({ page.get(), viewport, nullptr, { }, { }, 1 });
        UNSCOPED_INFO("Prime the contact page");
        REQUIRE((driver && layers.present(driver) && SDL_RenderPresent(driver)));
        Picture fighter(2, 20, 22, 10, 16);
        fighter.draw.hd.x = 5;
        fighter.draw.hd.y = 16;
        lighting.fighter(fighter.draw, std::array<std::array<float, 2>, 1>{ { { 0, 0 } } });
        lighting.paintContacts(reference.get(), 1, 1, options, viewport);
        layers.stats.begin(driver);
        layers.submit({ page.get(), viewport, nullptr, { }, { }, 1 });
        layers.setBattleContacts(&lighting, options);
        UNSCOPED_INFO("Local contacts must not transfer the whole frame");
        REQUIRE((layers.present(driver) && SDL_RenderPresent(driver) && layers.canStagePage()
            && layers.stats.localFallback == "contacts" && !layers.stats.readbackBytes
            && layers.stats.uploadBytes < 160 * 90 * 4));
        for (int y = 0; y < 90; ++y)
            for (int x = 0; x < 160; ++x)
                for (int shift : { 0, 8, 16 })
                {
                    const auto a = pixel(result.get(), x, y), b = pixel(reference.get(), x, y);
                    UNSCOPED_INFO("Clipped shadow or light differs from direct rendering");
                    REQUIRE((std::abs(int(a >> shift & 255) - int(b >> shift & 255)) <= 3));
                }
    }
    lighting.clearFighters();
    UNSCOPED_INFO("Effect lights must expire with the contact queue");
    REQUIRE(!lighting.hasFighters());
    glow.strength = 0;
    lighting.battleEffect(40, 22, glow);
    UNSCOPED_INFO("A disabled accent must leave the ground unlit");
    REQUIRE(!lighting.hasFighters());
}

void TravelCamera::worldTravel(bool backgroundJobs)
{
    open("world", 4, Weather::Clear);
    picture(0, 1, 36, 18, 9, base);
    picture(1, 2, 20, 32, 30, 0xffdc2929);
    picture(2, 6, 4, 36, 36, 0xff1e52df);
    picture(3, 4, 36, 18, 9, 0xff42832e);
    auto content = std::make_unique<GameContent>();
    content->building[101][101] = 4;
    maps::Renderer scroll(backgroundJobs);
    using WorldDraw = maps::DrawResult;
    auto draw = [&](int x, int y, TPosition shift)
    {
        auto surface = image(2 * w, 2 * h, 0);
        UNSCOPED_INFO("Padded map render");
        REQUIRE(scroll.drawWorld(*content, { sprites, art, lighting, options, presenter }, { x, y, w, h, 2, shift }, 1)
            == WorldDraw::Ready);
        presenter.execute(surface.get());
        return surface;
    };
    auto first = draw(100, 100, { });
    UNSCOPED_INFO("Weather is available from the displayed frame");
    REQUIRE(scroll.weather() == Weather::Clear);
    // Blue foreground covers the middle of the red traveller, whose
    // shoulder is still visible. Replay the entire map for a pixel oracle.
    auto full = image(2 * w, 2 * h, 0);
    lighting.beginWorld(w, h, 100, 100, 1);
    for (const auto& tile : maps::worldPlacements(*content, sprites, { 100, 100, w, h }, { .actor = 1 }))
    {
        SpriteDraw d;
        d.sprite = &sprites[tile.id];
        d.hd = art.sample(*d.sprite, tile.row, tile.column, true);
        d.x = w / 2 + (tile.column - tile.row) * 18;
        d.y = h / 2 + (tile.row + tile.column - 200) * 9;
        d.clip = { 0, 0, w, h };
        lighting.place(d);
        executeSprite(d, full.get(), 2, 2);
    }
    lighting.finishMap();
    lighting.paint(full.get(), 2, 2);
    UNSCOPED_INFO("Cached actor, wall, shadow, and shore must match a full redraw");
    REQUIRE(sameRaster(pixels(first.get()), pixels(full.get()), 2 * w));
    auto red = [](uint32_t c)
    {
        return (c >> 16 & 255) > (c & 255);
    };
    UNSCOPED_INFO("Foreground depth at the traveller");
    REQUIRE((red(pixel(first.get(), 500, 300)) && !red(pixel(first.get(), 512, 300))));
    auto hovered = image(2 * w, 2 * h, 0);
    UNSCOPED_INFO("Reuse the world page under a floor cursor");
    REQUIRE(scroll.drawWorld(*content, { sprites, art, lighting, options, presenter }, { 100, 100, w, h, 2 }, 1)
        == WorldDraw::Ready);
    presenter.mapCursor({ 256, 153 });
    presenter.execute(hovered.get());
    UNSCOPED_INFO("The cursor remains visible over the traveller, the wall and open water");
    REQUIRE((pixel(hovered.get(), 500, 294) != pixel(first.get(), 500, 294)
        && pixel(hovered.get(), 512, 322) != pixel(first.get(), 512, 322)
        && pixel(hovered.get(), 478, 306) != pixel(first.get(), 478, 306)));
    auto mid = draw(100, 101, { 9, 5 });
    UNSCOPED_INFO("The wall must move away from the centered traveller");
    REQUIRE(red(pixel(mid.get(), 512, 300)));
    draw(100, 104, { });    // Schedule another page while the old one still covers the viewport.
    auto reverse = draw(100, 96, { });
    auto returned = draw(100, 100, { });
    UNSCOPED_INFO("Returning across a pending page must restore the full scene");
    REQUIRE(sameRaster(pixels(returned.get()), pixels(first.get()), 2 * w));
    auto changeView = [&](int width, int height)
    {
        auto frame = image(2 * width, 2 * height, 0);
        UNSCOPED_INFO("Keep the fast renderer at every world zoom");
        REQUIRE(scroll.drawWorld(
                    *content, { sprites, art, lighting, options, presenter }, { 100, 100, width, height, 2 }, 1)
            == WorldDraw::Ready);
        presenter.execute(frame.get());
        return frame;
    };
    // Compare map-space features in neutral daylight. The golden horizon
    // intentionally follows the display edge at each zoom.
    options.light = Sunlight::Day;
    auto wide = changeView(800, 450);
    auto close = changeView(512, 288);
    const int dx = (wide->w - close->w) / 2;
    const int dy = (wide->h - close->h) / 2;
    REQUIRE(dx >= 0);
    REQUIRE(dy >= 0);
    for (int y = 0; y < close->h; ++y)
    {
        const auto* row = &pixel(close.get(), 0, y);
        const auto* expected = &pixel(wide.get(), dx, y + dy);
        const auto [a, b] = std::mismatch(row, row + close->w, expected);
        if (a != row + close->w)
            FAIL("Zoom changed a pixel at (" << a - row << ", " << y << ") " << *a << " vs " << *b);
    }
    options.light = kit.options.light;
    UNSCOPED_INFO("Restore the old camera after zooming");
    REQUIRE(sameRaster(pixels(draw(100, 100, { }).get()), pixels(first.get()), 2 * w));
    scroll.reset();
    auto reference = draw(100, 96, { });
    UNSCOPED_INFO("A direction reversal cannot reveal a clipped page");
    REQUIRE(sameRaster(pixels(reference.get()), pixels(reverse.get()), 2 * w));
    draw(100, 100, { });
    draw(80, 90, { });    // A jump must never display the pending page.
    scroll.reset();

    // The dissolve repeats the first world frame. Simulate weather changing
    // indoors with a live lighting clock and deterministic particle motion.
    draw(100, 100, { });
    TerrainCache scene;
    scene.begin(false);
    scene.add({ &sprites[3], 0, 32 * 18, 0, false, false, DrawLayer::Ground });
    scene.finish();
    auto enterScene = [&]
    {
        UNSCOPED_INFO("Enter a subscene from the world");
        REQUIRE(scroll.drawScene(
                    { scene, palette }, { sprites, art, lighting, options, presenter }, { 32, 32, w, h, 2 }, { 1, 9 })
            == maps::DrawResult::Ready);
        presenter.execute(full.get());
    };
    auto stepReturn = [&](int x, int y)
    {
        return scroll.drawWorld(*content, { sprites, art, lighting, options, presenter }, { x, y, w, h, 2 }, 1, true);
    };
    auto returnWorld = [&](int x, int y)
    {
        auto result = stepReturn(x, y);
        UNSCOPED_INFO("Return must defer the first world bake");
        REQUIRE(result == WorldDraw::Pending);
        const auto start = SDL_GetTicks();
        while (result == WorldDraw::Pending && SDL_GetTicks() - start < 5000)
        {
            UNSCOPED_INFO("No partial weather or terrain may replace the held scene");
            REQUIRE((!presenter.commandCount() && scroll.weather() == Weather::Auto));
            if (backgroundJobs) SDL_Delay(1);
            result = stepReturn(x, y);
        }
        UNSCOPED_INFO("Deferred world did not finish");
        REQUIRE(result == WorldDraw::Ready);
        auto surface = image(2 * w, 2 * h, 0);
        presenter.execute(surface.get());
        return pixels(surface.get());
    };
    enterScene();
    options.fixedTime.reset();
    options.motionTime = kit.options.fixedTime;
    options.weather = Weather::Rain;
    const auto arrival = returnWorld(100, 100);
    UNSCOPED_INFO("First frame back from a subscene must use current weather");
    REQUIRE(scroll.weather() == Weather::Rain);
    UNSCOPED_INFO("Stationary rain must keep requesting frames between relights");
    REQUIRE(scroll.active());
    options.motionTime = *kit.options.fixedTime + 16;
    UNSCOPED_INFO("Rain stalled on a resident terrain page");
    REQUIRE((arrival != pixels(draw(100, 100, { }).get())));
    options.motionTime = kit.options.fixedTime;
    scroll.reset();
    UNSCOPED_INFO("First world frame after a subscene must match a fresh rainy draw");
    REQUIRE(sameRaster(arrival, pixels(draw(100, 100, { }).get()), 2 * w));

    // Seed the last visible motion time, then let the live clock resume it.
    // Neither time in battle nor time spent advancing the job should leak in.
    UNSCOPED_INFO("Enter battle from the world");
    REQUIRE(scroll.drawBattle({ scene, palette }, { sprites, art, lighting, options, presenter }, { 32, 32, w, h, 2 })
        == maps::DrawResult::Ready);
    presenter.clear(screen);
    options.motionTime.reset();
    const auto resumed = returnWorld(100, 100);
    scroll.reset();
    options.motionTime = *kit.options.fixedTime + 33;
    UNSCOPED_INFO("World particle phase jumped after battle");
    REQUIRE(sameRaster(resumed, pixels(draw(100, 100, { }).get()), 2 * w));

    enterScene();
    const auto jumped = returnWorld(80, 90);
    scroll.reset();
    UNSCOPED_INFO("A distant exit reused the previous world layout");
    REQUIRE(sameRaster(jumped, pixels(draw(80, 90, { }).get()), 2 * w));
    enterScene();
    UNSCOPED_INFO("Start a return before resizing");
    REQUIRE(stepReturn(80, 90) == WorldDraw::Pending);
    const auto resized = changeView(512, 288);
    scroll.reset();
    UNSCOPED_INFO("Resize must discard a pending return");
    REQUIRE(sameRaster(pixels(resized.get()), pixels(changeView(512, 288).get()), 2 * w));

    scroll.reset();
    options = kit.options;
    options.weather = Weather::Auto;
    options.fixedTime = 239999;
    draw(100, 100, { });
    UNSCOPED_INFO("Expected clear skies before entering the scene");
    REQUIRE(scroll.weather() == Weather::Clear);
    enterScene();
    options.fixedTime = 245000;
    const auto forecast = returnWorld(100, 100);
    UNSCOPED_INFO("Automatic forecast did not advance during the scene visit");
    REQUIRE(scroll.weather() == Weather::Rain);
    scroll.reset();
    UNSCOPED_INFO("First frame must include the current forecast blend");
    REQUIRE(sameRaster(forecast, pixels(draw(100, 100, { }).get()), 2 * w));
    enterScene();
    UNSCOPED_INFO("Start a return before interrupting the dissolve");
    REQUIRE(stepReturn(100, 100) == WorldDraw::Pending);
    UNSCOPED_INFO("Interrupted dissolve must finish the same world job");
    REQUIRE(sameRaster(forecast, pixels(draw(100, 100, { }).get()), 2 * w));
    scroll.reset();
    options = kit.options;
    options.weather = Weather::Clear;

    if (!backgroundJobs)
    {
        // Keep the visible weather and pixels coherent while a rainy page
        // is being drawn. No row of a partial bake should leak through.
        draw(100, 100, { });
        options.weather = Weather::Rain;
        auto old = draw(100, 103, { });    // predict (100,104)
        UNSCOPED_INFO("A submitted page cannot replace the frame being drawn");
        REQUIRE(scroll.weather() == Weather::Clear);
        // A fast machine can finish within the submission budget and
        // publish at the first follow-up. Test coherence, not CPU speed.
        int passes = 0;
        for (; passes < 64; ++passes)
        {
            auto partial = draw(100, 103, { });
            if (scroll.weather() == Weather::Rain) break;
            UNSCOPED_INFO("Only complete relights can be displayed");
            REQUIRE(scroll.weather() == Weather::Clear);
            REQUIRE(sameRaster(pixels(partial.get()), pixels(old.get()), 2 * w));
        }
        UNSCOPED_INFO("A sliced relight did not finish in 64 frames");
        REQUIRE(passes < 64);
        auto rainy = draw(100, 104, { });
        UNSCOPED_INFO("Publish the finished weather with its page");
        REQUIRE(scroll.weather() == Weather::Rain);
        scroll.reset();
        UNSCOPED_INFO("Sliced lighting and rain must match a single complete pass");
        REQUIRE(sameRaster(pixels(rainy.get()), pixels(draw(100, 104, { }).get()), 2 * w));
        scroll.reset();
        // Shift far enough to require an immediate full page. Different
        // land and water stripes make copying from the wrong row visible.
        for (int x = 45; x < 155; ++x)
            for (int y = 45; y < 155; ++y)
                if ((x * 7 + y * 3) % 11 < 5) content->earth[x][y] = 6;
        options.weather = Weather::Clear;
        for (const auto delta : std::array<TPosition, 8>{
                 { { 8, 0 }, { -8, 0 }, { 0, 8 }, { 0, -8 }, { 4, 4 }, { -4, -4 }, { 4, -4 }, { -4, 4 } } })
        {
            draw(100, 100, { });
            auto moved = draw(100 + delta.x, 100 + delta.y, { });
            scroll.reset();
            auto clean = draw(100 + delta.x, 100 + delta.y, { });
            UNSCOPED_INFO("Scrolled strips differ from a fresh terrain page");
            REQUIRE(sameRaster(pixels(moved.get()), pixels(clean.get()), 2 * w));
            scroll.reset();
        }
    }
    scroll.reset();
    options.weather = Weather::Auto;
    options.fixedTime = 239999;
    draw(100, 100, { });
    UNSCOPED_INFO("Classic weather before the boundary");
    REQUIRE(scroll.weather() == Weather::Clear);
    options.fixedTime = 245000;
    const auto transition = draw(100, 100, { });
    UNSCOPED_INFO("Stationary map must advance its forecast");
    REQUIRE(scroll.weather() == Weather::Rain);
    scroll.reset();
    UNSCOPED_INFO("Relit forecast differs from fresh page");
    REQUIRE(sameRaster(pixels(transition.get()), pixels(draw(100, 100, { }).get()), 2 * w));
    options.weather = Weather::Storm;
    options.fixedTime = 4500;
    const auto flash = draw(100, 100, { });
    scroll.reset();
    UNSCOPED_INFO("Resident lightning differs from fresh page");
    REQUIRE(sameRaster(pixels(flash.get()), pixels(draw(100, 100, { }).get()), 2 * w));
    // Keep particle motion deterministic without disabling predictive
    // walking. Compare the first turn beyond each edge of a cold crop
    // to a complete page at the same clock and sun bearing.
    options.light = Sunlight::Golden;
    options.weather = Weather::Rain;
    options.motionTime = kit.options.fixedTime;
    for (auto [dx, dy] : std::array<TPosition, 4>{ { { 3, 0 }, { -3, 0 }, { 0, 3 }, { 0, -3 } } })
    {
        scroll.reset();
        options.fixedTime = kit.options.fixedTime;
        draw(100, 100, { });
        auto expected = draw(100 + dx, 100 + dy, { });
        scroll.reset();
        options.fixedTime.reset();
        draw(100, 100, { });
        UNSCOPED_INFO("Crossing a partial page exposed an unlit pixel");
        REQUIRE(sameRaster(pixels(draw(100 + dx, 100 + dy, { }).get()), pixels(expected.get()), 2 * w));
    }
    scroll.reset();
    sprites[0].hd = nullptr;
    UNSCOPED_INFO("A missing replacement must use the ordinary fallback renderer");
    REQUIRE(scroll.drawWorld(*content, { sprites, art, lighting, options, presenter }, { 100, 100, w, h, 2 }, 1)
        == WorldDraw::Fallback);
}

TEST_CASE("Numbered biome tiles use the bank and ID and require matching geometry", "[environment]")
{
    Kit kit;
    kit.manifest.insert(kit.manifest.rfind(']'), R"(,{"id":24,"kind":4,"mask":[0,0,2,1]})");
    kit.write(kit.manifest);
    kit.surfaces(R"({"id":24,"source":123,"family":"shore"})");
    biome::Kit materials(kit.root.string());
    HdRecord tile;
    tile.id = 24;
    tile.source = 99;
    tile.numberedTile = true;
    tile.scale = 4;
    tile.width = 2;
    tile.height = 1;
    const auto* shore = materials.get(&tile, MapKind::Scene);
    REQUIRE(shore);
    CHECK(shore->surface.family == "shore");
    CHECK(materials.get(&tile, MapKind::Battle) == shore);
    CHECK_FALSE(materials.get(&tile, MapKind::World));
    ++tile.width;
    CHECK_FALSE(materials.get(&tile, MapKind::Scene));

    // A loose 4x bank has no dimensions in its index. Check the 2x
    // decoded sample against the relief before reading any atlas pixels.
    HdRecord mountain;
    mountain.id = 8;
    mountain.numberedTile = true;
    mountain.scale = 4;
    HdSample sample{ image(60, 40, 0xff325643), nullptr, { 0, 0, 60, 40 }, 0, 0, 2 };
    const auto* binding = materials.get(&mountain, MapKind::World);
    REQUIRE(binding);
    CHECK(materials.get(&mountain, MapKind::World, &sample) == binding);
    sample.source.w -= 2;
    CHECK_FALSE(materials.get(&mountain, MapKind::World, &sample));
}

TEST_CASE("Environmental layers retain the correct tile owners", "[environment]")
{
    Kit kit;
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
    UNSCOPED_INFO("Stale source must shield underlying water");
    REQUIRE(terrain[16 * 160 + 10] == base);
    UNSCOPED_INFO("Preserve original indexed coverage");
    REQUIRE((terrain[4 * 160 + 4] == base && terrain[4 * 160 + 6] != base));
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
    UNSCOPED_INFO("An occluded player displaced the wall");
    REQUIRE(standing[34 * 160 + 60] == terrain[34 * 160 + 60]);
    UNSCOPED_INFO("Wall tint leaked onto a visible player");
    REQUIRE(standing[34 * 160 + 88] != terrain[34 * 160 + 88]);
    UNSCOPED_INFO("Environment mutated the scene block map");
    REQUIRE(blocks == original);
    UNSCOPED_INFO("Moving actor left a persistent mark");
    REQUIRE(terrain == paint(env));
    // A changed day angle invalidates cached shadows. A new weather clock
    // alone must not change the original placements.
    options.light = Sunlight::Cycle;
    options.fixedTime = 120000;
    env.setOptions(options);
    UNSCOPED_INFO("Shadow projection must follow the daylight cycle");
    REQUIRE(!env.hasScene());
}

TEST_CASE("World details respect rendering options", "[environment]")
{
    Kit kit;
    auto options = kit.options;
    Environment env;
    env.open(options);
    Picture lake(1, 0, 0, 80, 45), plant(5, 30, 20, 8, 7), snow(7, 0, 0, 80, 45);
    SpriteGroup sprites(2);
    sprites[1].hd = &lake.record;
    scene::Tiles tiles{ };
    tiles[scene::Ground][4][8] = 2;
    env.layout(tiles, sprites);
    env.beginScene(80, 45, 0, 0);
    env.place(lake.draw);
    auto replacement = env.place(plant.draw, 4, 8, DrawLayer::Building);
    UNSCOPED_INFO("Wrong lotus arrangement");
    REQUIRE((replacement.image && replacement.source.x == 640 && replacement.source.y == 112));
    UNSCOPED_INFO("A dry tile unexpectedly grew a lotus");
    REQUIRE(!env.place(plant.draw, 4, 9, DrawLayer::Building).image);
    UNSCOPED_INFO("An elevated event was replaced");
    REQUIRE(!env.place(plant.draw, 4, 8, DrawLayer::Event).image);
    options.details = false;
    env.setOptions(options);
    env.beginScene(80, 45, 0, 0);
    UNSCOPED_INFO("Disabling details must restore the original plant");
    REQUIRE(!env.place(plant.draw, 4, 8, DrawLayer::Building).image);
    env.beginView(0, 0);
    env.beginWorld(80, 45, 13, 14, 2501);
    UNSCOPED_INFO("World must replace the scene");
    REQUIRE(env.collectingWorld());
    env.place(snow.draw);
    env.finishMap();
    UNSCOPED_INFO("Snow cover must drive automatic weather");
    REQUIRE(env.weather() == Weather::Snow);
    paint(env);
    env.beginWorld(80, 45, 13, 14, 2501);
    UNSCOPED_INFO("Warm viewport cache miss");
    REQUIRE((!env.collectingWorld() && env.worldBackdrop(160, 90)));
    UNSCOPED_INFO("Cached frame must have the correct output dimensions");
    REQUIRE(!env.worldBackdrop(320, 180));
    env.beginWorld(80, 45, 13, 14, 2502);
    UNSCOPED_INFO("Actor change must invalidate the backdrop");
    REQUIRE((env.collectingWorld() && !env.worldBackdrop(160, 90)));
    env.place(snow.draw);
    env.finishMap();
    env.beginWorld(80, 45, 13, 15, 2502);
    UNSCOPED_INFO("Camera movement must invalidate the backdrop");
    REQUIRE(env.collectingWorld());
}

TEST_CASE("Toggling details refreshes cached lotus plants", "[environment]")
{
    Kit kit;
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
    scene::Tiles tiles{ };
    tiles[scene::Ground][0][0] = 2;
    env.layout(tiles, sprites);
    TerrainCache cache;
    cache.configure(80, 45, 2);
    cache.begin(false);
    cache.add({ &plant.sprite, 0, 0, 42, false, true, DrawLayer::Building });
    cache.finish();
    DosPalette palette{ };
    auto render = [&](Environment* layer)
    {
        cache.render(hd, MapKind::Scene, palette, { -40, -22, 80, 45 }, { }, layer);
        return pixels(cache.ground());
    };
    auto original = render(nullptr);
    const auto count = cache.ground()->w * cache.ground()->h;
    const std::vector<int16_t> depth(cache.depth(), cache.depth() + count);
    const auto unchanged = [&]
    {
        return std::equal(depth.begin(), depth.end(), cache.depth());
    };
    UNSCOPED_INFO("Original footprint for test plant");
    REQUIRE(std::count(depth.begin(), depth.end(), 42) == 16 * 14);
    UNSCOPED_INFO("Lotus must change color but preserve original depth");
    REQUIRE((render(&env) != original && unchanged()));
    auto options = kit.options;
    options.enabled = false;
    env.setOptions(options);
    UNSCOPED_INFO("Disabling the kit must restore every cached pixel");
    REQUIRE((render(nullptr) == original && unchanged()));
    options.enabled = true;
    options.details = false;
    env.setOptions(options);
    UNSCOPED_INFO("Disabling artwork must restore the original plant");
    REQUIRE((render(&env) == original && unchanged()));
}

TEST_CASE("World terrain relief respects material coverage", "[environment]")
{
    Kit kit;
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
    UNSCOPED_INFO("Relief must be repeatable on a cold draw");
    REQUIRE(first == render(feature));
    UNSCOPED_INFO("Raised edge and ground must respond differently");
    REQUIRE(first[32 * 160 + 65] != first[32 * 160 + 50]);
    UNSCOPED_INFO("Water in a landmark has its own light response");
    REQUIRE(first[32 * 160 + 85] != first[32 * 160 + 65]);
    const auto lit = render(village);
    const auto center = lit[31 * 160 + 61];
    UNSCOPED_INFO("Pivot-relative windows must emit amber light");
    REQUIRE((((center >> 16) & 255) > 200 && ((center >> 8) & 255) > 100));
    feature.record.width += 2;
    UNSCOPED_INFO("Mismatched relief must protect the visible replacement");
    REQUIRE(render(feature)[32 * 160 + 65] == base);
}

TEST_CASE("Bridge shadows follow their supporting geometry", "[environment]")
{
    Kit kit;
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
        UNSCOPED_INFO("Bridge shadow reached its deck, the bank or distant water");
        REQUIRE((x < 90 && y >= 40 && y < 52));
        ++changes;
    }
    UNSCOPED_INFO("The bridge must shade water below its planks");
    REQUIRE(changes > 100);
}

TEST_CASE("Scene player shadows follow the character", "[environment]")
{
    Kit kit;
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
        UNSCOPED_INFO("Scene player skipped the terrain shadow filter");
        REQUIRE(std::abs(red(moving) - red(stationary)) <= 3);
        const int shade = red(clear) - red(moving);
        if (shade > 2 && shade < 20) ++partial;
    }
    UNSCOPED_INFO("Scene player shadow needs a gradual edge");
    REQUIRE(partial >= 4);

    options.light = Sunlight::Night;
    env.open(options);
    auto moon = render(false, false), standing = render(true, false), gone = render(false, false);
    // Sample just below the boots, then outside the short contact patch.
    const auto greenAt = [](const Image& im, int y)
    {
        return int(pixel(im.get(), 152, y) >> 8 & 255);
    };
    REQUIRE(greenAt(standing, 116) < greenAt(moon, 116) * .85);
    REQUIRE(greenAt(standing, 126) == greenAt(moon, 126));
    REQUIRE(greenAt(gone, 116) == greenAt(moon, 116));
}

TEST_CASE("Standing actors keep contact with the ground", "[environment]")
{
    Kit kit;
    Environment env;
    auto options = kit.options;
    options.weather = Weather::Clear;
    options.reflections = false;
    env.open(options);
    battle::Terrain tiles{ };
    env.layout(tiles, { }, MapKind::Battle);
    constexpr int w = 240, h = 128, k = 4, x = 140, y = 36;
    Picture lawn(4, 0, 0, w, h), body(2, x, y, 48, 48, 0);
    lawn.draw.clip = { 0, 0, w, h };
    auto& im = body.draw.hd;
    im.x = 24;
    auto ink = [&](int u, int v, int width, int height)
    {
        SDL_Rect rect{ (u + im.x) * 2, (v + im.y) * 2, width * 2, height * 2 };
        UNSCOPED_INFO("Paint test silhouette");
        REQUIRE((SDL_FillSurfaceRect(im.image.get(), &rect, 0xffffffff)));
    };
    using Foot = std::array<float, 2>;
    for (auto light : { Sunlight::Golden, Sunlight::Day, Sunlight::Night, Sunlight::Cycle })
    {
        options.light = light;
        env.setOptions(options);
        env.beginScene(w, h, 0, 0);
        env.place(lawn.draw);
        env.beginView(0, 0);
        auto render = [&](std::span<const Foot> feet)
        {
            env.clearFighters();
            auto actor = body.draw;
            env.fighter(actor, feet);
            auto out = image(w * k, h * k, 0xffffffff);
            env.paintContacts(out.get(), k, k, options, { 0, 0, w * k, h * k });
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
            auto cast = render(feet);
            const auto data = env.gpuBattleContacts(options);
            std::vector<SDL_Vertex> vertices;
            std::vector<int> indices;
            UNSCOPED_INFO("Missing fighter pose");
            REQUIRE(data.fighters.size() == 1);
            data.fighters.front().appendShadow(data.bearing, vertices, indices);
            UNSCOPED_INFO("Missing GPU stance geometry");
            REQUIRE(!indices.empty());
            for (const auto& foot : feet)
            {
                const float edge = foot[0] + (foot[0] < 0 ? 3.f : -3.f);
                UNSCOPED_INFO("GPU shadow must project each shoe from its own sole");
                REQUIRE((std::ranges::any_of(vertices,
                    [&](const SDL_Vertex& v)
                    {
                        return v.position.x == x + edge && v.position.y == y + foot[1]
                            && v.tex_coord.y == (im.y + foot[1]) / 48.f;
                    })));
            }
            float root = 0, tip = 0;
            for (const auto& v : vertices)
            {
                UNSCOPED_INFO("GPU cast projected below the feet");
                REQUIRE(v.tex_coord.y <= 42.f / 48);
                if (v.tex_coord.y == 0) tip = v.color.a;
                if (v.tex_coord.y == 42.f / 48) root = v.color.a;
            }
            UNSCOPED_INFO("GPU shadow must fade towards the head");
            REQUIRE((tip > 0 && tip < root));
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
                    {
                        UNSCOPED_INFO("GPU triangle sampled below the rear boot");
                        REQUIRE(v.tex_coord.y <= (im.y + back[1]) / 48.f);
                    }
                }
            }
            if (sunny)
                for (auto foot : feet)
                    for (int edge : { -2, 0, 2 })
                    {
                        const int u = (x + int(foot[0]) + edge) * k, v = (y + int(foot[1])) * k;
                        UNSCOPED_INFO("Detached boot or pinched heel");
                        REQUIRE(pixel(cast.get(), u, v) < pixel(blank.get(), u, v));
                        UNSCOPED_INFO("Boot cast toward sun");
                        REQUIRE(pixel(cast.get(), u, v - 1) == pixel(blank.get(), u, v - 1));
                    }
            SDL_FillSurfaceRect(im.image.get(), nullptr, 0);
            const std::array<Foot, 1> single{ front };
            blank = render(single);
            ink(-20, 7, 40, 5);
            UNSCOPED_INFO("Low blade projected above sole");
            REQUIRE(pixels(render(single).get()) == pixels(blank.get()));
            ink(int(front[0]) - 3, 1, 6, 5);
            cast = render(single);
            // Sample just inside the shoe edge where cast and contact meet.
            const int u = (x + int(front[0]) + 2) * k, v = (y + 6) * k;
            if (sunny)
            {
                UNSCOPED_INFO("Detached single support");
                REQUIRE(pixel(cast.get(), u, v) < pixel(blank.get(), u, v));
            }
        }
        im.y = 123;
        SDL_FillSurfaceRect(im.image.get(), nullptr, 0);
        auto air = render({ });
        UNSCOPED_INFO("Leap lost diffuse ground shade");
        REQUIRE(pixel(air.get(), x * k, y * k) != 0xffffffff);
        ink(-6, -123, 12, 48);
        auto leap = render({ });
        if (sunny)
        {
            const float bx = light == Sunlight::Day ? .25f : -1.f;
            const float by = light == Sunlight::Day ? .1875f : .375f;
            for (int height : { 0, 60, 80, 118 })
            {
                const int u = int((x + bx * height) * k), v = int((y + by * height) * k);
                UNSCOPED_INFO("Airborne cast must preserve painted clearance and the high tip");
                REQUIRE((pixel(leap.get(), u, v) < pixel(air.get(), u, v)) == (height >= 75));
            }
        }
    }
}

TEST_CASE("Battle shadows respect actor coverage", "[environment]")
{
    Kit kit;
    Environment env;
    auto options = kit.options;
    options.weather = Weather::Clear;
    options.reflections = false;
    options.light = Sunlight::Golden;
    kit.surfaces(R"({"id":25,"source":25,"family":"evergreen","size":[120,132],"sole":131})");
    env.open(options);
    fs::remove(kit.root / "surfaces.json");
    battle::Terrain tiles{ };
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
    UNSCOPED_INFO("Duplicate fighter darkened its shadow or contact");
    REQUIRE(single == render({ body.draw, body.draw }));
    UNSCOPED_INFO("Fighter shade changed with draw order");
    REQUIRE(both == render({ other, body.draw }));
    const int overlap = 54 * w + 76;
    UNSCOPED_INFO("Casts must keep only the stronger shadow");
    REQUIRE((single[overlap] != 0xffffffff && shifted[overlap] != 0xffffffff
        && both[overlap] == std::min(single[overlap], shifted[overlap])));
    const auto thin = render({ narrow.draw });
    UNSCOPED_INFO("Thin cast must have a soft core along the sun direction");
    REQUIRE((thin[52 * w + 81] < thin[55 * w + 81] && thin[52 * w + 81] < thin[49 * w + 81]));
    UNSCOPED_INFO("Duplicate fallback oval stacked");
    REQUIRE(thin == render({ narrow.draw, narrow.draw }));
    const auto open = env.gpuBattleContacts(options);
    UNSCOPED_INFO("Missing narrow shadow caster");
    REQUIRE(!open.fighters.empty());
    auto fighter = open.fighters.front();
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
            {
                UNSCOPED_INFO("Fallback oval did not rotate with the sun");
                REQUIRE((vertices[1].position.x - vertices[0].position.x) * bearing > 0);
            }
        }
        return alpha;
    };
    for (int bearing : { -8, 8 })
    {
        const auto thinWeights = weights(8, bearing), partial = weights(12, bearing), wide = weights(32, bearing);
        UNSCOPED_INFO("GPU silhouette-to-oval transition");
        REQUIRE((thinWeights[0] == 0 && thinWeights[1] == 1 && partial[0] > 0 && partial[0] < 1 && partial[1] == 1
            && wide[0] == 1 && wide[1] == 0));
    }
    setup(true);
    const auto shaded = render({ body.draw });
    UNSCOPED_INFO("Fighter darkened a stronger tree shadow");
    REQUIRE(shaded[overlap] == 0xffffffff);
    UNSCOPED_INFO("Canopy shade erased the boot contact");
    REQUIRE(shaded[45 * w + 100] != 0xffffffff);
    UNSCOPED_INFO("Changing terrain at the same camera must invalidate the GPU shadow mask");
    REQUIRE(env.gpuBattleContacts(options).terrainId != open.terrainId);
    std::vector<uint32_t> ground, existing;
    env.buildContactMask(Environment::ContactMask::Ground, { 0, 0, w, h }, ground);
    env.buildContactMask(Environment::ContactMask::Sun, { 0, 0, w, h }, existing);
    UNSCOPED_INFO("GPU mask must preserve canopy coverage and allow ground contacts");
    REQUIRE(((existing[overlap] >> 24) > 200 && (ground[45 * w + 100] >> 24) == 255));
    const auto expectedMask = existing;
    env.beginMapArea({ 0, 0, w, h }, options, MapKind::Battle, true);
    env.place(lawn.draw);
    env.place(tree.draw);
    env.beginView(0, 0);
    UNSCOPED_INFO("Scrolling battle used unfiltered terrain shade");
    REQUIRE(render({ body.draw }) == shaded);
    env.buildContactMask(Environment::ContactMask::Sun, { 0, 0, w, h }, existing);
    UNSCOPED_INFO("GPU contact mask differs on a scrolling battle page");
    REQUIRE(existing == expectedMask);
}

TEST_CASE("Contact shadows remain grounded under overcast skies", "[environment]")
{
    Kit kit;
    Environment env;
    auto options = kit.options;
    env.open(options);
    battle::Terrain tiles{ };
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
        {
            UNSCOPED_INFO("Golden sunlight should only slightly warm the fighter");
            REQUIRE(
                (actor.mixAlpha > 0 && actor.mixAlpha <= 10 && (actor.mixColor & 255) < (actor.mixColor >> 16 & 255)));
        }
        else
        {
            UNSCOPED_INFO("Overcast fighters need a subtle cool tint");
            REQUIRE(
                (actor.mixAlpha > 0 && actor.mixAlpha <= 12 && (actor.mixColor & 255) > (actor.mixColor >> 16 & 255)));
        }
        auto out = image(160, 90, 0xffffffff);
        env.paintContacts(out.get(), 2, 2, options, { 0, 0, 160, 90 });
        actor.mixAlpha = 51;
        actor.mixColor = 0xffcc0000;
        env.fighter(actor, feet);
        UNSCOPED_INFO("Weather replaced a hit flash");
        REQUIRE((actor.mixAlpha == 51 && actor.mixColor == 0xffcc0000));
        return out;
    };
    auto clear = render(Weather::Clear), mist = render(Weather::Mist), rain = render(Weather::Rain);
    UNSCOPED_INFO("Diffuse footprint must strengthen as sun fades");
    REQUIRE((pixel(mist.get(), 90, 28) < pixel(clear.get(), 90, 28)
        && pixel(rain.get(), 90, 28) < pixel(mist.get(), 90, 28)));
    auto storm = render(Weather::Storm);
    UNSCOPED_INFO("Storm lost diffuse contact shading");
    REQUIRE(pixel(storm.get(), 90, 28) <= pixel(rain.get(), 90, 28));
    const auto cast = pixel(mist.get(), 42, 54) & 255;
    UNSCOPED_INFO("Mist lost the softened directional shadow");
    REQUIRE((cast < 220 && cast > (pixel(clear.get(), 42, 54) & 255)));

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
    UNSCOPED_INFO("Clear daylight must retain native colors outdoors");
    REQUIRE(!actor.mixAlpha);
    const std::array<std::array<float, 2>, 2> shifted{ { { 2, 0 }, { 10, 0 } } };
    env.fighter(actor, shifted);
    UNSCOPED_INFO("Room lookup must include the view offset and both feet");
    REQUIRE(actor.mixAlpha > 0);
    actor = body.draw;
    actor.x = -30;
    env.fighter(actor, feet);
    UNSCOPED_INFO("Off-map feet must not sample a neighboring row");
    REQUIRE(!actor.mixAlpha);
    options.light = Sunlight::Night;
    env.setOptions(options);
    actor = body.draw;
    env.fighter(actor, shifted);
    UNSCOPED_INFO("Room tint replaced night lighting");
    REQUIRE((actor.mixAlpha == 23 && actor.mixColor == 0xff122559));
}

TEST_CASE("Walls project at their map elevations", "[environment]")
{
    Kit kit;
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
    UNSCOPED_INFO("Wall geometry must come from the registered profile");
    REQUIRE(straight != unprofiled);
    int changed = 0;
    for (int y = 0; y < 90; ++y)
        for (int x = 0; x < 76; ++x)
        {
            const int i = y * 160 + x;
            UNSCOPED_INFO("A cap corner broke the straight wall shadow");
            REQUIRE(straight[i] == capped[i]);
            changed += gap[i] != capped[i];
        }
    UNSCOPED_INFO("A missing wall bay must open a gap in the shadow");
    REQUIRE(changed > 100);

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
        {
            UNSCOPED_INFO("Overhanging eaves or return faces polluted the straight wall shadow");
            REQUIRE(roofedOut[y * 160 + x] == straight[y * 160 + x]);
        }

    fs::remove(kit.root / "surfaces.json");
    env.open(options);
    Picture frame(5, 46, 5, 10, 22);
    frame.record.y = 28;
    UNSCOPED_INFO("A high anchor alone must not mount a prop");
    REQUIRE((!env.wallHanging(&wall.record, &frame.record)));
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
    UNSCOPED_INFO("Mounted art should inherit wall light and cast no floor shadow");
    REQUIRE(mounted(false) == mounted(true));
}

TEST_CASE("Wall lighting follows the visible surface", "[environment]")
{
    Kit kit;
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
    UNSCOPED_INFO("Candle rack must cast on the wall behind it");
    REQUIRE(candles[behind] != dark[behind]);
    UNSCOPED_INFO("An opaque foreground wall must block an interior flame");
    REQUIRE(candles[front] == dark[front]);
    UNSCOPED_INFO("Mounted torch must illuminate adjoining wall pieces");
    REQUIRE(mounted[front] != dark[front]);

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
        UNSCOPED_INFO("An animated light left stale illumination on a rolling page");
        REQUIRE(page(rolling, lamp, x, true) == fresh);
        return fresh;
    };
    compare(rack, 0);
    compare(flicker, 0);
    const auto shifted = compare(rack, 3);
    const int nearOld = 44 * 160 + 60, beyondWall = 44 * 160 + 82;
    UNSCOPED_INFO("Moving the light must move the halo");
    REQUIRE(compare(moved, 3)[nearOld] != shifted[nearOld]);
    compare(flicker, 3);
    UNSCOPED_INFO("Changing the light mounting must update its halo");
    REQUIRE(compare(torch, 3)[beyondWall] != shifted[beyondWall]);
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
                UNSCOPED_INFO("The flame must reach the traveller beside the wall");
                REQUIRE(pixel(out.get(), 72, 44) != before);
            }
            return pixels(out.get());
        };
        UNSCOPED_INFO("Flame light across a traveller must match the shaded patch");
        REQUIRE(withActor(true) == withActor(false));
    }
}

TEST_CASE("Turf joints blend across neighboring tiles", "[environment]")
{
    Kit kit;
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
            UNSCOPED_INFO("Raised surfaces must stay free of turf");
            REQUIRE(mixed[i] == plain[i]);
            UNSCOPED_INFO("Missing grass-side footing shadow");
            REQUIRE(((mixed[i - 1] & 255) < (grass[i - 1] & 255)));
        }
        else
        {
            UNSCOPED_INFO("Ground transition must taper into the original surface");
            REQUIRE((mixed[i] != plain[i] && mixed[i + 6] != plain[i + 6] && mixed[i + 14] == plain[i + 14]));
            if (id == 26)
            {
                UNSCOPED_INFO("Paving must recess on the curb side only");
                REQUIRE((mixed[i - 1] == grass[i - 1] && (mixed[i] >> 16 & 255) < (plain[i] >> 16 & 255)));
            }
            else
            {
                UNSCOPED_INFO("Clearing must blend on both sides");
                REQUIRE((mixed[i - 1] != grass[i - 1] && mixed[i - 14] == grass[i - 14]));
            }
        }
        // Move both joins through the retained rectangle, including a
        // newly exposed tile just beyond the old right edge.
        for (SDL_Point pos : { SDL_Point{ -41, 0 }, { -36, 3 }, { 0, 0 }, { 3, -34 }, { -2, -30 }, { 0, 0 } })
        {
            const auto expected = page(fresh, tile, pos.x, pos.y, false, true);
            UNSCOPED_INFO("Sliding or splitting a 4x terrain page changed a turf joint");
            REQUIRE(expected == page(rolling, tile, pos.x, pos.y, true, true));
        }
    }
}

TEST_CASE("Marsh surfaces preserve their material boundaries", "[environment]")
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
    UNSCOPED_INFO("A matching picture ID and CRC alone must not create a marsh");
    REQUIRE(render(662, true) == render(662, false));
    kit.surfaces(R"({"id":495,"source":605789923,"family":"marshGround"},
                    {"id":497,"source":50889301,"family":"marshGround"},
                    {"id":662,"source":50889301,"family":"marshGround"})");
    env.open(options);
    const auto wet = render(662, true);
    UNSCOPED_INFO("Marsh highlights must not reveal the submerged path");
    REQUIRE(wet == render(497, true));
    UNSCOPED_INFO("Marsh reflections respond to the reflection switch");
    REQUIRE(wet != render(662, false));
    const auto raised = render(495, true);
    UNSCOPED_INFO("Raising a stone must expose rock without replacing the marsh around it");
    REQUIRE((raised[0] == wet[0] && raised[45 * 160 + 80] != wet[45 * 160 + 80]));
    UNSCOPED_INFO("Dry soil must stay dry outside the marsh");
    REQUIRE(render(27, true) == render(27, false));
}

TEST_CASE("Courtyard materials follow the painted ground", "[environment]")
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
            UNSCOPED_INFO("Inland water should be brighter blue than ocean");
            REQUIRE(((c & 255) > (ocean & 255) + 25 && (c >> 8 & 255) > (ocean >> 8 & 255) + 20
                && (c & 255) > (c >> 8 & 255) && (c & 255) < 250));
        }
    }
    const int yard = green(false), desert = green(true);
    kit.save("ridges", image(512, 512, 0xff75ed93));
    const int soft = green(false) - yard, dunes = green(true) - desert;
    UNSCOPED_INFO("Courtyard grain should be much softer than desert ridges");
    REQUIRE((soft > 0 && dunes > 3 * soft));
    const auto ripples = render(sand, true);
    options.details = false;
    UNSCOPED_INFO("World sand must stay free of scattered gravel specks");
    REQUIRE(ripples == render(sand, true));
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
        UNSCOPED_INFO("Building received beach surf");
        REQUIRE((int(frame[edge] >> 16 & 255) < coast - 12));
        auto blue = [&](int x)
        {
            return int(frame[40 * 160 + x] & 255);
        };
        UNSCOPED_INFO("Lake contact shadow must taper away from pier");
        REQUIRE((blue(41) < blue(55) && blue(55) <= blue(70)));
    }
    auto cloud = image(512, 512, 0xff758193);
    pixel(cloud.get(), 27, 40) = 0xffffffff;
    kit.save("cloud", cloud);
    UNSCOPED_INFO("Cloud displacement should bend the foam front");
    REQUIRE(red(water) < coast - 12);
    UNSCOPED_INFO("Stone pond received open-water displacement");
    REQUIRE(std::abs(red(pool) - stone) < 6);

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
    scene::Tiles tiles{ };
    tiles[scene::Ground][4][4] = 48;
    tiles[scene::Ground][4][5] = tiles[scene::Ground][4][6] = 2;
    Environment env;
    env.open(options);
    env.layout(tiles, sprites);
    env.beginScene(80, 45, 0, 0);
    env.place(mixed.draw, 4, 4, DrawLayer::Ground);
    env.place(full.draw, 4, 5, DrawLayer::Ground);
    full.draw.x = 55;
    env.place(full.draw, 4, 6, DrawLayer::Ground);
    env.beginView(0, 0);
    UNSCOPED_INFO("Masked bank left a pond seam in connected lake tiles");
    REQUIRE(paint(env) == render(water));
    env.beginScene(80, 45, 0, 0);
    UNSCOPED_INFO("Natural water lost its lotus");
    REQUIRE(bool(env.place(lotus.draw, 4, 6, DrawLayer::Building).image));

    tiles[scene::Ground][0][4] = 48;
    tiles[scene::Ground][0][5] = 2;
    env.layout(tiles, sprites);
    env.beginScene(80, 45, 0, 0);
    env.place(bank.draw);
    env.place(pool.draw, -1, 5, DrawLayer::Ground);
    env.beginView(0, 0);
    UNSCOPED_INFO("Expanded lake edge reverted to formal pond shading");
    REQUIRE(paint(env) == render(water));

    // Reuse the layout with a diagonal bank only. A grass neighbor adds
    // a stone rim, while the water away from the rim stays calm.
    tiles[scene::Ground][4][4] = 0;
    tiles[scene::Ground][3][4] = 48;
    tiles[scene::Ground][5][5] = 8;
    env.layout(tiles, sprites);
    env.beginScene(80, 45, 0, 0);
    env.place(bank.draw);
    env.place(pool.draw, 4, 5, DrawLayer::Ground);
    env.beginView(0, 0);
    const auto garden = paint(env), calm = render(pool);
    UNSCOPED_INFO("Garden pond lost calm water or its stone rim");
    REQUIRE((garden[center] == calm[center] && garden != calm));
    env.beginScene(80, 45, 0, 0);
    env.place(pool.draw, 4, 5, DrawLayer::Ground);
    env.beginView(0, 0);
    const auto bare = paint(env);
    UNSCOPED_INFO("Grass must not tint the exposed stone rim");
    REQUIRE((garden[6] == bare[6] && garden[6] != calm[6]));
}

TEST_CASE("Map geometry projects logical tiles consistently", "[environment]")
{
    // Include the extended ground outside the map and the last world tile.
    for (int i : { -1, 0, 1, 63, 479 })
        for (int j : { -2, 0, 4, 63, 479 })
        {
            const auto cell = iso::cell(iso::x(i, j), iso::y(i, j));
            UNSCOPED_INFO("Map projection lost a cell");
            REQUIRE(cell == std::pair{ i, j });
        }
    std::vector<int> visited;
    scene::neighbors(scene::index(0, 63),
        [&](int n)
        {
            visited.push_back(n);
        });
    UNSCOPED_INFO("A corner flood wrapped across rows or changed its tie order");
    REQUIRE(visited == std::vector{ scene::index(1, 63), scene::index(0, 62) });
    visited.clear();
    scene::neighbors(scene::index(63, 0),
        [&](int n)
        {
            visited.push_back(n);
        });
    UNSCOPED_INFO("A corner flood crossed the last row");
    REQUIRE(visited == std::vector{ scene::index(62, 0), scene::index(63, 1) });
}

TEST_CASE("Ground materials expand in deterministic flood order", "[environment]")
{
    battle::Terrain tiles{ };
    scene::Grid out{ };
    auto& ground = tiles[scene::Ground];
    auto& walls = tiles[scene::Building];
    ground[30][31] = 6;
    ground[60][31] = 8;
    std::ranges::fill(walls[31], 2);
    UNSCOPED_INFO("Sparse exposed ground is outdoors");
    REQUIRE(expandGroundTiles(tiles, out, true) == GroundMode::Open);
    UNSCOPED_INFO("Wall crossing or mutated source");
    REQUIRE((out[32][31] == 8 && out[31][31] == 6 && !ground[31][31]));
    for (auto& row : out)
        for (auto value : row)
        {
            UNSCOPED_INFO("Unfilled open ground");
            REQUIRE(value > 0);
        }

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
    UNSCOPED_INFO("Missed ceiling");
    REQUIRE(expandGroundTiles(tiles, out, true) == GroundMode::Ceiling);
    UNSCOPED_INFO("Cave hole, ceiling or exterior");
    REQUIRE((out[31][31] == 10 && !out[32][31] && !out[28][31]));

    ground[60][31] = 0;
    for (int x = 0; x < scene::side; ++x)
        for (int y = 0; y < scene::side; ++y)
            walls[x][y]
                = (x >= 28 && x <= 34 && y >= 28 && y <= 34 && (x == 28 || x == 34 || y == 28 || y == 34)) ? 2 : 0;
    UNSCOPED_INFO("Missed enclosed sparse floor");
    REQUIRE(expandGroundTiles(tiles, out, true) == GroundMode::Cellar);
    UNSCOPED_INFO("Cellar floor crossed wall");
    REQUIRE((out[31][31] == 10 && !out[28][31] && !out[27][31]));
}

TEST_CASE("Window sides respect the wall direction", "[environment]")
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
        UNSCOPED_INFO("Outdoor walls must not illuminate either side");
        REQUIRE(test().source == WindowSource::Blocked);
        for (int n = 1; n <= 7; ++n) cell(n).floor = Finish::Stone;
        UNSCOPED_INFO("An unregistered opening must not admit daylight");
        REQUIRE(test().source == WindowSource::Blocked);
        panel.surface.opening = 71;
        const auto sky = test();
        UNSCOPED_INFO("Daylight must enter only the front room at the registered strength");
        REQUIRE((sky.reach == 6 * 18 && sky.source == WindowSource::Daylight && sky.power == panel.surface.opening));
        cell(3).blocked = true;
        UNSCOPED_INFO("A second wall must stop the daylight");
        REQUIRE(test().reach == 2 * 18);
        cell(3).blocked = false;
        cell(-1).floor = Finish::Carpet;
        const auto interior = test();
        UNSCOPED_INFO("A partition must have muted transmission");
        REQUIRE((interior.source == WindowSource::Room && interior.power == cell(-1).roomLight / 3));
        UNSCOPED_INFO("Room flood crossed an opaque partition");
        REQUIRE(cell(1).roomLight < cell(-1).roomLight);
        cell(3).floor = Finish::Plain;
        cell(2).blocked = true;
        cell(2).scenery = &column;
        UNSCOPED_INFO("Veranda columns must not turn an exterior window into a partition");
        REQUIRE(test().power > interior.power);
        cell(1).floor = Finish::Plain;
        cell(2).scenery = nullptr;
        UNSCOPED_INFO("A wall across a path must clip warm spill");
        REQUIRE(test().reach == 18);
        const auto carpet = test().power;
        cell(-1).scenery = &lamp;
        UNSCOPED_INFO("A real fixture must brighten its room");
        REQUIRE(test().power > carpet);
        cell(-1).blocked = true;
        UNSCOPED_INFO("A solid wall behind the pane leaked light");
        REQUIRE((!test().power && !test().reach));
        cell(-1).blocked = false;
        cell(-1).floor = Finish::Void;
        UNSCOPED_INFO("Map void must not be a light source");
        REQUIRE((!test().power && !test().reach));
        cell(-1).floor = Finish::Wood;
        cell(1).blocked = true;
        UNSCOPED_INFO("A solid foreground wall leaked light");
        REQUIRE(!test().power);
        cell(1).blocked = false;
        panel.finish = Finish::Grille;
        UNSCOPED_INFO("A carved grille became a point light");
        REQUIRE(!test().power);
        UNSCOPED_INFO("An apron or substituted image became a window");
        REQUIRE((!layout.window(-1, 10, &panel).power && !layout.window(10, 10, &column).power));
    }
}

TEST_CASE("Indoor lighting respects room boundaries", "[environment]")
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
    UNSCOPED_INFO("Missing room settings must keep the original wood brightness");
    REQUIRE(window({ }).power == 164);
    biome::RoomLighting settings{ .stone = 205, .wood = 0, .carpet = 99, .partition = 51 };
    UNSCOPED_INFO("An unlit connected room admitted daylight or retained a previous fill");
    REQUIRE((window(settings).source == WindowSource::Blocked && !cell(1).roomLight && !cell(2).roomLight));
    cell(1).floor = Finish::Carpet;
    UNSCOPED_INFO("Only finishes present in a room should contribute light");
    REQUIRE((window(settings).power == 99 && cell(2).roomLight == 99));
    cell(2).floor = Finish::Stone;
    UNSCOPED_INFO("The strongest finish must fill the room");
    REQUIRE((window(settings).power == 205 && cell(1).roomLight == 205));
    cell(4).floor = cell(5).floor = cell(6).floor = Finish::Wood;
    UNSCOPED_INFO("Partition transmission was ignored");
    REQUIRE(window(settings).power == 41);
    settings.partition = 0;
    UNSCOPED_INFO("A closed partition became a daylight source");
    REQUIRE(window(settings).source == WindowSource::Blocked);
    settings.partition = 255;
    cell(1).floor = cell(2).floor = Finish::Wood;
    lamp.power = 240;
    lamp.radius = 30;
    cell(1).scenery = &lamp;
    UNSCOPED_INFO("A dark floor suppressed its registered fixture");
    REQUIRE(window(settings).power == 210);
    cell(2).floor = Finish::Plain;
    UNSCOPED_INFO("A dark front room must still admit outdoor daylight");
    REQUIRE(window(settings).source == WindowSource::Daylight);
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
    TerrainCache cache;
    DosPalette palette{ };
    auto render = [&](Picture& picture, DrawLayer layer, int cell)
    {
        // At this height the screen position alone would select (2, 2).
        TerrainCache::Placement tile{ &picture.sprite, 0, 36, 1, false, false, layer };
        tile.shiftedCell = cell;
        cache.begin(true);
        cache.add(tile);
        cache.finish();
        MapPlan plan;
        cache.resolve(plan, art, page, 0, 0, palette, true);
        UNSCOPED_INFO("Lost elevated scenery");
        REQUIRE(plan.draws.size() == 1);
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
    UNSCOPED_INFO("Raising a window must preserve its room and changing its cell must invalidate cached lighting");
    REQUIRE((render(panel, DrawLayer::Building, -1) != raised && cache.revision() != revision));
    const int inside = scene::index(2, 3), outside = scene::index(4, 3);
    const auto table = render(prop, DrawLayer::Building, inside);
    UNSCOPED_INFO("Fixture must distinguish indoor and outdoor light");
    REQUIRE(table != render(prop, DrawLayer::Building, outside));
    UNSCOPED_INFO("A tabletop prop must receive the same room light as the table");
    REQUIRE(render(prop, DrawLayer::Upper, inside) == table);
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
        { R"({"id":999,"family":"chalk"})",
            R"({"id":20,"source":20,"family":"chalk","size":[2,2],"sole":1,"contact":[1,1],"pane":[2047,0,2,2]})",
            R"({"id":20,"source":20,"family":"chalk","size":[2,2],"sole":1,"contact":[1,1]})",
            R"({"id":20,"source":20,"family":"chalk","opening":256})",
            R"({"id":6,"source":6,"family":"brick","size":[2,2],"sole":1,"contact":[1]})",
            R"({"id":6,"source":6,"family":"brick","size":[2,2],"sole":1,"contact":[1,2]})",
            R"({"id":6,"source":6,"family":"brick","size":[2,2],"sole":1,"contact":[1,1],"face":[0,1]})",
            R"({"id":3,"source":3,"family":"stone","gloss":256})", R"({"id":3,"source":3,"family":"stone","mount":{}})",
            R"({"id":3,"source":3,"family":"stone"},{"id":3,"source":3,"family":"wood"})" })
    {
        kit.surfaces(invalid);
        requireMapError(maps::ErrorCode::InvalidMetadata,
            [&]
            {
                env.open(options);
            });
    }
    const std::string paper
        = R"({"id":20,"source":20,"family":"chalk","size":[24,36],"sole":35,"opening":83,"pane":[0,0,24,36],
              "contact":[35,35,35,35,35,35,35,35,35,35,35,35,35,35,35,35,35,35,35,35,35,35,35,35]})";
    kit.surfaces(paper + R"(,
             {"id":5,"source":5,"family":"hanging","mount":{}},
             {"id":26,"source":26,"family":"paving","gloss":255})");
    env.open(options);
    Picture panel(20, 40, 24, 12, 18), cover(6, 40, 24, 12, 18), tile(26, 0, 0, 80, 45), room(3, 0, 0, 1, 1);
    panel.draw.hd.x = cover.draw.hd.x = 6;
    panel.draw.hd.y = cover.draw.hd.y = 18;
    Picture frame(5, 10, 10, 4, 8);
    UNSCOPED_INFO("A wall decoration needs a supporting wall");
    REQUIRE((env.wallHanging(&cover.record, &frame.record) && env.wallHanging(&panel.record, &frame.record)
        && !env.wallHanging(&tile.record, &frame.record)));
    SpriteGroup sprites(27);
    for (auto* picture : { &panel, &tile, &room, &cover }) sprites[picture->record.id].hd = &picture->record;
    scene::Tiles tiles{ };
    tiles[scene::Building][3][3] = 40;
    tiles[scene::Ground][4][3] = 52;
    auto render = [&](bool interior, bool hidden, bool reflections)
    {
        options.reflections = reflections;
        env.setOptions(options);
        tiles[scene::Ground][2][3] = interior ? 6 : 52;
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
    UNSCOPED_INFO("Visible paper must transmit room light");
    REQUIRE((lit[pane] != dark[pane] && lit[pane] == matte[pane]));
    UNSCOPED_INFO("The opaque sill became luminous");
    REQUIRE(lit[sill] == dark[sill]);
    UNSCOPED_INFO("Reflected paper must follow the registered mask");
    REQUIRE((lit[reflection] != matte[reflection] && lit[reflection - 11] == matte[reflection - 11]));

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
    UNSCOPED_INFO("The actor must cover the window reflection");
    REQUIRE(pixel(full.get(), 80, 74) != pixel(terrain.get(), 80, 74));
    Environment patch;
    patch.shareKit(env, MapKind::Scene);
    patch.beginScenePatch(env, area, draw);
    executeSprite(draw, part.get(), 2, 2);
    const auto active = patch.shadePatch(part.get(), 2, area, area, options, terrain.get(), draw, { });
    SDL_SetSurfaceBlendMode(part.get(), SDL_BLENDMODE_NONE);
    UNSCOPED_INFO("Cached paving restored window light under the actor's reflection");
    REQUIRE(
        (SDL_BlitSurface(part.get(), &active, terrain.get(), &active) && pixels(terrain.get()) == pixels(full.get())));
    UNSCOPED_INFO("Only paving under reflected paper should extend the actor patch");
    REQUIRE((env.hasReflections({ 40, 37, 1, 1 }) && !env.hasReflections({ 32, 37, 1, 1 })));

    raisedSceneArt(kit, env, panel, frame);
    UNSCOPED_INFO("A glow survived foreground cover");
    REQUIRE(render(true, true, true)[pane] == render(false, true, true)[pane]);
    tiles[scene::Ground][4][3] = 6;
    tiles[scene::Ground][6][4] = 6;
    const auto indoor = render(false, false, false);
    UNSCOPED_INFO("Adjacent window sills and solid wall faces need the same indoor fill");
    REQUIRE((indoor[sill] == render(false, true, false)[sill] && indoor[sill] != dark[sill]));
    tiles[scene::Ground][4][3] = 52;
    panel.record.width += 2;
    UNSCOPED_INFO("A stale canvas still used its old window mask");
    REQUIRE(render(true, false, true) == render(false, false, true));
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
        REQUIRE_THROWS_AS(tune(invalid), maps::Error);
    tune(R"({"wood":0})");
    UNSCOPED_INFO("A partial override changed an unrelated room");
    REQUIRE(render(true, false, true) == lit);
    tune(R"({"stone":0})");
    const auto unlit = render(true, false, true);
    UNSCOPED_INFO("A zero fill left a lit window or a reflected glow");
    REQUIRE((unlit[pane] == dark[pane] && unlit[reflection] == dark[reflection]));
    tune(R"({"stone":255})");
    const auto bright = render(true, false, true);
    UNSCOPED_INFO("A configured room must affect both the paper and its reflection");
    REQUIRE((bright[pane] != lit[pane] && bright[reflection] != lit[reflection]));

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
        std::vector<uint32_t> mirror;
        battle.buildContactMask(Environment::ContactMask::Reflection, { 0, 0, 80, 45 }, mirror);
        UNSCOPED_INFO("GPU contact mask ignored floor gloss");
        REQUIRE((gloss ? !mirror.empty() && int(mirror[32 * 80 + 40] >> 24) == 49 * gloss / 255 : mirror.empty()));
        const std::array<std::array<float, 2>, 1> feet{ { { 0, 0 } } };
        battle.fighter(body.draw, feet);
        auto out = image(80, 45, 0xff000000);
        battle.paintContacts(out.get(), 1, 1, options, { 0, 0, 80, 45 });
        return pixel(out.get(), 40, 32) & 255;
    };
    const auto matteFloor = reflectionAt(0), worn = reflectionAt(94), polished = reflectionAt(218);
    UNSCOPED_INFO("Missing gloss must be matte and authored gloss must control the software mirror");
    REQUIRE((matteFloor == 0 && reflectionAt({ }) == matteFloor && worn > 0 && polished > worn));

    // A WMP-only export must load its own pane atlas without borrowing SMP.
    kit.write(kit.manifest.substr(0, kit.manifest.find(R"(,"scene":)"))
        + R"(,"battle":[{"id":20,"source":20,"kind":9,"window":true}]})");
    std::ofstream(kit.root / "interiors.json")
        << R"({"version":1,"battle":[{"id":20,"source":20,"finish":"paper","slope":1}]})";
    std::ofstream(kit.root / "surfaces.json") << R"({"version":1,"density":2,"battle":[)" << paper << "]}";
    biome::Kit battle(kit.root.string());
    const auto* binding = battle.get(&panel.record, MapKind::Battle);
    UNSCOPED_INFO("Battle-only paper mask was lost or attached to the scene bank");
    REQUIRE((binding && binding->surface.pane[2] == 24 && battle.panes && !battle.get(&panel.record, MapKind::Scene)));
}

TEST_CASE("Interior masks and light sources respect scene geometry", "[environment]")
{
    Kit kit;
    Environment env;
    auto options = kit.options;
    const auto path = kit.root / "interiors.json";
    auto manifest = [&](std::string_view list)
    {
        std::ofstream(path) << R"({"version":1,"scene":[)" << list << "]}";
    };
    manifest(R"({"id":3,"source":3,"finish":"stone"})");
    requireMapError(maps::ErrorCode::NotFound,
        [&]
        {
            env.open(options);
        });
    kit.save("embers", image(512, 512, 0xff962023));
    for (const auto* name : { "slate", "ochre", "crag" }) kit.save(name, image(512, 512, 0xff454d56));
    for (std::string_view bad : { R"({"id":999,"finish":"slate"})", R"({"id":16,"source":16,"finish":"stone"})",
             R"({"id":16,"source":16,"finish":"unknown"})", R"({"id":16,"source":16,"finish":"hotRock"})",
             R"({"id":20,"source":20,"finish":"paper","slope":0})", R"({"id":6,"source":6,"finish":"paper","slope":1})",
             R"({"id":3,"source":3,"finish":"wood"},{"id":3,"source":3,"finish":"carpet"})" })
    {
        manifest(bad);
        requireMapError(maps::ErrorCode::InvalidMetadata,
            [&]
            {
                env.open(options);
            });
    }
    manifest(R"({"id":3,"finish":"stone"},
                {"id":16,"source":15,"finish":"slate"},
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
    scene::Tiles tiles{ };
    tiles[scene::Ground][1][1] = 32;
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
        UNSCOPED_INFO("Grouped cave void must shade both near-black texels");
        REQUIRE((rock > 0xff080808 && rock < 0xff252525 && pixel(result.get(), 1, 1) == rock));
        UNSCOPED_INFO("Cutaway shading changed legacy sprite colors");
        REQUIRE((pixel(result.get(), 1, 0) == 0xff000005 && pixel(result.get(), 0, 1) == base));
        shade(GroundMode::Disabled, MapKind::Scene);
        UNSCOPED_INFO("Disabled expansion shaded the void");
        REQUIRE(pixels(input.get()) == pixels(result.get()));
        shade(GroundMode::Cellar, MapKind::World);
        UNSCOPED_INFO("World received cutaway shading");
        REQUIRE(pixels(input.get()) == pixels(result.get()));
    }
    tiles[scene::Ground][2][1] = tiles[scene::Ground][2][2] = 36;
    tiles[scene::Building][0][1] = 34;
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
        UNSCOPED_INFO("Local tint must preserve fighter readability");
        REQUIRE((actor.mixAlpha > 0 && actor.mixAlpha <= 36));
        return actor;
    };
    const auto lava = tint(rug), cool = tint(slate), warm = tint(amber), hall = tint(room);
    UNSCOPED_INFO("Missing hot rock bounce");
    REQUIRE(((lava.mixColor >> 16 & 255) > 220 && (lava.mixColor & 255) < 80));
    UNSCOPED_INFO("Cave minerals lost their color temperature");
    REQUIRE(
        ((cool.mixColor & 255) > (cool.mixColor >> 16 & 255) && (warm.mixColor & 255) < (warm.mixColor >> 16 & 255)));
    UNSCOPED_INFO("A sconce must lift room and cave dimness");
    REQUIRE((tint(slate, true).mixAlpha < cool.mixAlpha && tint(room, true).mixAlpha < hall.mixAlpha));
    for (auto weather : { Weather::Mist, Weather::Rain, Weather::Clear })
    {
        options.weather = weather;
        options.light = weather == Weather::Clear ? Sunlight::Night : Sunlight::Golden;
        env.setOptions(options);
        const auto pit = tint(rug), cave = tint(slate);
        UNSCOPED_INFO("Outdoor lighting replaced underground fire or slate tint");
        REQUIRE((pit.mixColor == lava.mixColor && pit.mixAlpha == lava.mixAlpha && cave.mixColor == cool.mixColor
            && cave.mixAlpha == cool.mixAlpha));
        if (options.light != Sunlight::Night)
        {
            UNSCOPED_INFO("Outdoor weather entered a sheltered room");
            REQUIRE(tint(room).mixColor == hall.mixColor);
        }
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
        UNSCOPED_INFO("Sheltered NPC still receives outdoor sunlight");
        REQUIRE(occupied[35 * 160 + 40] < sunny[35 * 160 + 40]);
        UNSCOPED_INFO("Missing ground contact below NPC");
        REQUIRE(occupied[61 * 160 + 40] < empty[61 * 160 + 40]);
    }
    render();
    const int center = 160 * 45 + 40, rim = 160 * 45 + 85;
    UNSCOPED_INFO("Static clock and occlusion must be deterministic");
    REQUIRE(hot == paint(env));
    UNSCOPED_INFO("A matching WMP record must reuse the SMP treatment");
    REQUIRE(hot == render(DrawLayer::Ground, true));
    UNSCOPED_INFO("An event cannot become a thermal patch");
    REQUIRE(hot[center] != render(DrawLayer::Event)[center]);
    UNSCOPED_INFO("A black ceiling must not catch thermal light");
    REQUIRE(hot[160 * 45 + 94] == base);
    tiles[scene::Ground][2][3] = 6;
    const auto carpet = render();
    UNSCOPED_INFO("Mixed edge must disable heat on the entire patch");
    REQUIRE((hot[center] != carpet[center] && hot[rim] != carpet[rim]));
    tiles[scene::Ground][2][3] = 0;
    tiles[scene::Elevation][2][1] = 4;
    UNSCOPED_INFO("An elevated floor cannot become hot rock");
    REQUIRE(render()[center] == carpet[center]);
    UNSCOPED_INFO("WMP must never read the SMP height layer");
    REQUIRE(render(DrawLayer::Ground, true) == hot);
    tiles[scene::Elevation][2][1] = 0;
    slate.record.source = 25;
    UNSCOPED_INFO("A stale slate record must not start a fire");
    REQUIRE(render()[center] == carpet[center]);
    slate.record.source = 16;
    options.fixedTime = 700;
    env.setOptions(options);
    UNSCOPED_INFO("The crust and its spill must respond to presentation time");
    REQUIRE(render() != hot);
    options.details = false;
    options.fixedTime = kit.options.fixedTime;
    env.setOptions(options);
    UNSCOPED_INFO("Details off must restore the original floor");
    REQUIRE(render()[center] == carpet[center]);

    // A square of open cave centered at (32,32) projects to (0,569).
    // The original map stays fixed as the cached viewport is translated.
    for (auto& layer : tiles)
        for (auto& line : layer) std::ranges::fill(line, 0);
    for (int i = 29; i <= 35; ++i)
        for (int j = 29; j <= 35; ++j) tiles[scene::Ground][i][j] = 32;
    auto chamber = [&](bool exposed, int dx, bool divider = false)
    {
        tiles[scene::Building][28][32] = exposed ? 34 : 12;
        env.layout(tiles, sprites);
        env.beginScene(80 + dx, 45, -40 - dx, 547);
        // The uniform floor fills both cache sizes. Exposing an empty
        // strip on the left would introduce an unrelated contact shadow.
        black.draw.x = dx + 45;
        UNSCOPED_INFO("A real cave floor must survive void clipping");
        REQUIRE(!env.place(slate.draw, 32, 32, DrawLayer::Ground).image);
        env.place(black.draw, 32, 32, DrawLayer::Building);
        Picture ceiling(17, 0, 12, 88, 3, 0xff000000);
        if (divider) env.place(ceiling.draw, 32, 32, DrawLayer::Building);
        env.beginView(dx, 0);
        return paint(env);
    };
    const auto closed = chamber(false, 0), open = chamber(true, 0);
    UNSCOPED_INFO("A natural cave opening must light the chamber");
    REQUIRE(open != closed);
    UNSCOPED_INFO("A cache translation must not move a cave opening");
    REQUIRE(open == chamber(true, 8));
    for (int y = 0; y < 90; ++y)
        for (int x = 90; x < 102; ++x)
        {
            UNSCOPED_INFO("A shaft must not touch the black part of a cliff");
            REQUIRE(open[y * 160 + x] == base);
        }
    const auto divided = chamber(true, 0, true), dark = chamber(false, 0, true);
    UNSCOPED_INFO("A hidden shaft must not reappear in a passage beyond the ceiling");
    REQUIRE(std::equal(divided.begin(), divided.begin() + 160 * 24, dark.begin()));
    UNSCOPED_INFO("A ceiling beyond the opening must leave the local light intact");
    REQUIRE(divided != dark);
    options.details = true;
    env.setOptions(options);
    UNSCOPED_INFO("Texture and motes must stay anchored to the chamber");
    REQUIRE(chamber(true, 0) == chamber(true, 8));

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
        UNSCOPED_INFO("Fixture must put the two actors in different light");
        REQUIRE(pair[24 * 160 + 76] != pair[24 * 160 + 104]);
        for (int y = 2; y < 62; ++y)
        {
            UNSCOPED_INFO("A neighbour's transparent rectangle relit the other actor");
            REQUIRE(
                std::equal(alone.begin() + 160 * y + 96, alone.begin() + 160 * y + 124, pair.begin() + 160 * y + 96));
        }
    }

    options.motionTime = 2300;
    options.weather = Weather::Storm;
    options.fixedTime = 2300;
    env.setOptions(options);
    auto before = chamber(true, 0);
    options.fixedTime = 4500;
    env.setOptions(options);
    UNSCOPED_INFO("Lightning reached a cavern");
    REQUIRE(before == chamber(true, 0));
    options.weather = Weather::Auto;
    for (int i = 0; i < 60; ++i)
    {
        options.fixedTime = i * 240000;
        env.setOptions(options);
        UNSCOPED_INFO("Underground weather must stay clear");
        REQUIRE(env.weather() == Weather::Clear);
    }
    options = kit.options;
    env.setOptions(options);
    // The overhead light and projected fighter shadows share a sun
    // direction. The pool itself stays attached to the chamber floor.
    for (int i = 29; i <= 35; ++i)
        for (int j = 29; j <= 35; ++j) tiles[scene::Ground][i][j] = 38;
    Picture ochre(19, 0, 0, 240, 180);
    constexpr SDL_Rect view{ -120, 422, 240, 180 };
    auto shaft = [&](Sunlight sun, bool exposed = true)
    {
        options.light = sun;
        env.setOptions(options);
        tiles[scene::Building][28][32] = exposed ? 34 : 12;
        env.layout(tiles, sprites, MapKind::Battle);
        env.beginScene(view.w, view.h, view.x, view.y);
        env.place(ochre.draw, 32, 32, DrawLayer::Ground);
        env.beginView(0, 0);
        return env.caveLayer(options, view, 2300);
    };
    auto castMask = [&]()
    {
        std::vector<uint32_t> sun;
        env.buildContactMask(Environment::ContactMask::Sun, { 0, 0, view.w, view.h }, sun);
        UNSCOPED_INFO("Missing underground contact mask");
        REQUIRE(!sun.empty());
        return sun;
    };
    UNSCOPED_INFO("A sealed chamber emitted a shaft");
    REQUIRE(!shaft(Sunlight::Golden, false).field);
    UNSCOPED_INFO("A sealed chamber received a directional cast");
    REQUIRE(std::ranges::all_of(castMask(),
        [](auto c)
        {
            return c == 0xff000000u;
        }));
    const auto golden = shaft(Sunlight::Golden);
    const auto sun = castMask();
    UNSCOPED_INFO("Directional shadows must be confined to the sunlit floor");
    REQUIRE((golden.field && sun[147 * view.w + 120] < 0x80000000u && sun.front() == 0xff000000u));
    UNSCOPED_INFO("An ochre shaft persisted after dark");
    REQUIRE(!shaft(Sunlight::Night).field);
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
    UNSCOPED_INFO("The upper shaft did not follow the solar bearing");
    REQUIRE((direction(golden) > 0 && direction(noon) < 0));
    // The shaft crosses a prop and a person at adjacent mesh vertices.
    // Check the atmospheric layer alone, before any actor tint is added.
    Picture prop(5, 115, 145, 4, 5), cutout(2, 119, 145, 5, 5);
    env.beginScene(view.w, view.h, view.x, view.y);
    env.place(ochre.draw, 32, 32, DrawLayer::Ground);
    env.place(prop.draw);
    env.place(cutout.draw);
    env.beginView(0, 0);
    const auto overActor = env.caveLayer(options, view, 2300);
    auto moving = noon;
    moving.actor = &env;
    auto nightOptions = options;
    nightOptions.light = Sunlight::Night;
    REQUIRE(!env.caveLayer(nightOptions, view, 2300, &env).field);
    auto at4x = image(view.w * 4, view.h * 4, 0xff000000);
    overActor.paint(at4x.get());
    for (int y = 144 * 4; y < 151 * 4; ++y)
        for (int x = 114 * 4; x < 125 * 4; ++x)
        {
            CAPTURE(x, y);
            REQUIRE(pixel(at4x.get(), x, y) > 0xff000000);
        }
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
        presenter.submit(
            { page.get(), { 0, 0, view.w, view.h }, nullptr, { }, { }, 1, { }, 0, nullptr, nullptr, view, &layer });
        if (gpu)
        {
            UNSCOPED_INFO("Render live skylight");
            REQUIRE((renderer && presenter.present(renderer) && SDL_RenderPresent(renderer)));
        }
        else
            presenter.execute(display.get());
        const auto result = pixels(display.get());
        UNSCOPED_INFO("Light moved outside the chamber pool");
        REQUIRE((result.front() == base && result[147 * view.w + 120] > base));
        return result;
    };
    const auto lit = show(noon, 2300);
    const auto projected = show(overActor, 2300);
    REQUIRE((projected[146 * view.w + 116] > base && projected[146 * view.w + 120] > base));
    REQUIRE(show(moving, 2300)[146 * view.w + 120] == lit[146 * view.w + 120]);
    UNSCOPED_INFO("Drifting light must preserve fixed-time playback");
    REQUIRE((lit != show(noon, 3100) && lit == show(noon, 2300)));
    UNSCOPED_INFO("Hold the illuminated cave");
    REQUIRE(presenter.holdFrame());
    show(noon, 4400);
    presenter.blendHeldFrame(renderer, 255);
    UNSCOPED_INFO("Dissolve lost the outgoing shaft");
    REQUIRE((SDL_RenderPresent(renderer) && pixels(display.get()) == lit));
    presenter.releaseFrame();
    UNSCOPED_INFO("The software fallback froze the live shaft");
    REQUIRE(show(noon, 2300, false) != show(noon, 3100, false));
    // The lamp and the shaft overlap in map space. Draw each once, in
    // the same order as a direct capture, even with a nonzero page origin.
    NightLights lamps;
    lamps.strips.push_back({ { -12, 557, 24, 24 }, 0, 569, 12, 96 });
    auto combined = image(view.w, view.h, base);
    lamps.paint(combined.get(), view);
    noon.paint(combined.get());
    presenter.submit(
        { page.get(), { 0, 0, view.w, view.h }, nullptr, { }, { }, 1, { }, 0, nullptr, &lamps, view, &noon });
    presenter.execute(display.get());
    UNSCOPED_INFO("Deferred lamps and cave light must compose once");
    REQUIRE(pixels(display.get()) == pixels(combined.get()));
    presenter.shutdown();
    options = kit.options;
    kit.save("panes", image(2048, 2, 0xffffffff));
    kit.surfaces(
        R"({"id":20,"source":20,"family":"paper","size":[2,2],"sole":1,"contact":[1,1],"pane":[0,0,2,2],"opening":96},
                    {"id":21,"source":21,"family":"paper","size":[2,2],"sole":1,"contact":[1,1],"pane":[0,0,2,2],"opening":96})");
    env.open(options);
    for (auto& line : tiles[scene::Ground]) std::ranges::fill(line, 6);
    auto project = [&](Picture& panel, bool blocked)
    {
        tiles[scene::Building][1][1] = int16_t(panel.record.id * 2);
        tiles[scene::Ground][0][1] = tiles[scene::Ground][1][0]
            = 8;    // Outside on the far side of both wall orientations.
        tiles[scene::Building][2][1] = tiles[scene::Building][1][2] = blocked ? 12 : 0;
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
    UNSCOPED_INFO("Lightning reached sheltered floors");
    REQUIRE(indoor == project(left, false));
    options = kit.options;
    env.setOptions(options);
    for (auto* panel : { &left, &right })
    {
        const auto open = project(*panel, false), closed = project(*panel, true);
        int changes = 0;
        for (int n = 0; n < int(open.size()); ++n)
            if (open[n] != closed[n])
            {
                UNSCOPED_INFO("Window cast through the wrong wall plane");
                REQUIRE((panel == &left ? n % 160 < 94 : n % 160 >= 66));
                ++changes;
            }
        UNSCOPED_INFO("A partition must block the beam from a registered window");
        REQUIRE(changes > 100);
    }
    paneSurfaces(kit);
}
}

TEST_CASE_METHOD(TravelCamera, "World travel retains terrain during synchronous rendering", "[environment][camera]")
{ worldTravel(false); }

TEST_CASE_METHOD(TravelCamera, "World travel retains terrain with background rendering jobs", "[environment][camera]")
{ worldTravel(true); }

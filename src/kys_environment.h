#pragma once
#include "kys_ground.h"
#include "kys_sprite.h"
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kysppc
{
enum class MapKind
{
    World,
    Scene,
    Battle
};
enum class Weather
{
    Auto,
    Clear,
    Rain,
    Storm,
    Snow,
    Mist,
    Dust
};
enum class Sunlight
{
    Golden,
    Day,
    Night,
    Cycle
};

struct Forecast
{
    Weather previous, next;
    int mix;    // Smoothstep weight in 256ths.

    Forecast(Weather w) : previous(w), next(w), mix(256) { }

    Forecast(Weather from, Weather to, int weight) : previous(from), next(to), mix(weight) { }

    int weight(Weather w) const { return (previous == w ? 256 - mix : 0) + (next == w ? mix : 0); }
};

// Copy this with each predicted page. Only displayed pages should count
// towards a sustained change of region during automatic world travel.
struct WorldWeather
{
    Weather from = Weather::Auto, to = Weather::Auto, candidate = Weather::Auto;
    uint64_t last{ }, since{ }, elapsed{ }, duration{ };
    Forecast advance(Forecast local, uint64_t tick);
};

struct EnvironmentOptions
{
    std::string directory;
    Weather weather = Weather::Auto;
    static constexpr Sunlight defaultLight = Sunlight::Cycle;
    Sunlight light = defaultLight;
    bool explicitLight = false;
    bool enabled = true, reflections = true, details = true;
    std::optional<bool> battleLighting;
    std::optional<uint64_t> fixedTime;
    // The scrolling renderer may pause waves and particles while its
    // map is hidden. Sun position still follows the presentation clock.
    std::optional<uint64_t> motionTime;
    // Frozen on the resident page so small crops never resample the biome.
    std::optional<Forecast> pageForecast;
    bool parse(int& index, int argc, char** argv);
    void discover(const std::string& mod, bool hasBase);

    bool battles() const { return !directory.empty() && battleLighting.value_or(true); }

    void validate() const;
    static constexpr const char* usage
        = "[--biomes DIRECTORY | --no-biomes] [--weather auto|clear|rain|storm|snow|mist|dust] "
          "[--light golden|day|night|cycle] [--no-reflections] [--no-details] [--battle-biomes | --no-battle-biomes] [--at-ms N]";
};

std::string_view weatherName(Weather weather);
std::string_view sunlightName(Sunlight light);

struct WorldCoast;
struct GameContent;
class Environment;
struct CaveField;

// Immutable, clipped light samples travel with the published terrain.
// Only the clock and the traveller cutout change between presentations.
struct CaveLayer
{
    std::shared_ptr<const CaveField> field;
    const Environment* actor{ };
    SDL_Rect view{ };
    uint64_t tick{ };
    int daylight{ };
    void paint(SDL_Surface* target) const;
    void geometry(int width, int height, int light, std::vector<SDL_Vertex>& vertices, std::vector<int>& indices) const;

private:
    template <class Draw> void quads(Draw draw) const;
};

// Frame-local bolt geometry shared with crops that cannot see the skyline.
struct LightningPath
{
    float start{ };
    int stop[5]{ };    // First hidden row of the trunk and up to four forks.
};

// Keep just the exposure of the published terrain while the worker reuses
// its material grid. The traveller has a separate, much smaller override.
struct RainMask
{
    SDL_Rect bounds{ };
    std::vector<uint8_t> exposure;
};

// A light can cross several pieces of architecture. Keep only the rectangles
// receiving it, in logical map coordinates, so a pan never moves the source.
struct NightLights
{
    struct Strip
    {
        SDL_FRect rect;
        float x, y, radius, power;
    };

    std::vector<Strip> strips;
    void paint(SDL_Surface* target, SDL_Rect view) const;
    void geometry(SDL_Rect view, int width, int height, int light, std::vector<SDL_Vertex>& vertices,
        std::vector<int>& indices) const;
};

struct RainLayer
{
    const RainMask* terrain{ };
    const RainMask* actor{ };
    SDL_Rect view{ };
    bool world{ };
    Forecast weather{ Weather::Clear };
    uint64_t tick{ };
    void paint(SDL_Surface* target) const;
    void geometry(int width, int height, int light, std::vector<SDL_Vertex>& vertices, std::vector<int>& indices) const;
    static SDL_Texture* createTexture(SDL_Renderer* renderer);

private:
    uint8_t exposure(int x, int y) const;
};

// Pure presentation state. Fields follow the original ordered placements in
// the padded scene cache or in the current world viewport. They never own
// gameplay collision, sprite order, or the campaign's random number generator.
class Environment
{
public:
    Environment();
    ~Environment();
    void open(const EnvironmentOptions& options);
    bool active() const;
    void invalidate();
    void setOptions(const EnvironmentOptions& options);
    void beginWorld(int width, int height, int cx, int cy, int actor, int shiftX = 0, int shiftY = 0);
    int worldGround(const GameContent& content, const SpriteGroup& sprites, int x, int y) const;
    // The scrolling renderer shares read-only art, with a separate material
    // grid and raster scratch space for the terrain and traveller passes.
    void shareKit(const Environment& source, MapKind kind = MapKind::World);
    void beginMapArea(SDL_Rect bounds, const EnvironmentOptions& settings, MapKind kind, bool scrolling = false);
    void copyMapArea(const Environment& landscape, SDL_Rect bounds);
    // Copy the material under a moving actor so a worker can read the
    // displayed landscape at the same time, including during a reversal.
    void beginScenePatch(const Environment& landscape, SDL_Rect area, SpriteDraw draw);
    void beginWorldPatch(
        const Environment& landscape, SDL_Rect area, const EnvironmentOptions& settings, const HdDraw& actor);
    // Advance the same material raster in logical row ranges when sharing
    // the frame budget. With no line limit finishMap drains all passes.
    bool rasterMapRows(int rows);
    bool reusableMap(const EnvironmentOptions& settings) const;
    std::shared_ptr<const WorldCoast> worldCoast() const;
    bool canReuseCoast(const WorldCoast& coast, const HdDraw& actor, SDL_Rect area) const;
    static int shadowReach(const EnvironmentOptions& settings, int height, MapKind kind);
    // Supply an unlit surface of the same size to shade into a back
    // buffer without first copying the whole map. Strips span the active
    // surface clip and deposit its particles once, after the last strip.
    void resolveForecast(EnvironmentOptions& settings, SDL_Rect viewport, WorldWeather* travel = nullptr);
    Weather shadeMap(SDL_Surface* target, int scale, SDL_Rect viewport, SDL_Rect canvas,
        const EnvironmentOptions& settings, SDL_Surface* source = nullptr, const SDL_Rect* strip = nullptr,
        LightningPath* lightning = nullptr, RainMask* rain = nullptr, NightLights* lights = nullptr);
    SDL_Rect shadePatch(SDL_Surface* target, int scale, SDL_Rect viewport, SDL_Rect canvas,
        const EnvironmentOptions& settings, SDL_Surface* litPage, const HdDraw& actor, LightningPath lightning = { },
        RainMask* rain = nullptr, bool deferredLights = false);
    bool hasReflections(SDL_Rect area) const;
    CaveLayer caveLayer(
        const EnvironmentOptions& settings, SDL_Rect view, uint64_t tick, const Environment* actor = nullptr) const;
    void paletteChanged();
    SDL_Surface* worldBackdrop(int width, int height) const;
    bool finishMap(const WorldCoast* coast = nullptr, int lines = 0);
    bool collectingWorld() const;
    // A visit survives terrain rebuilds and battles. Only a presented
    // world frame or a new session ends it, never a speculative page.
    void leaveScene(Forecast outside = Weather::Auto);
    void layout(const int16_t (*tiles)[64][64], const SpriteGroup& sprites, bool battle = false,
        GroundMode mode = GroundMode::Open, int sceneId = -1);

    // The upper scene layer holds both freestanding props and wall art.
    // Split them in the draw plan so only mounted art inherits the wall face.
    enum SceneLayer
    {
        GroundLayer = 0,
        BuildingLayer = 1,
        UpperLayer = 2,
        MountedLayer = 3
    };

    struct Hanging
    {
        int offset, elevation;
    };

    std::optional<Hanging> wallHanging(
        const HdRecord* support, const HdRecord* ornament, int wallHeight, int height) const;
    void beginScene(int width, int height, int originX, int originY);
    bool hasScene() const;
    void beginView(int x, int y);
    // A returned replacement affects color only. The original draw still owns depth.
    HdSample place(const HdDraw& draw, int tileX = -1, int tileY = -1, int layer = -1, int order = -1);
    SDL_Rect sceneColorBounds(const CachedSprite& sprite, const HdSample& image, int x, int y, int layer) const;
    void player(const SpriteDraw& draw);
    void fighter(SpriteDraw& draw, std::span<const std::array<float, 2>> feet);
    void battleEffect(const HdDraw& draw);

    struct GpuBattleFighter
    {
        HdSample image;
        int x{ }, y{ }, count{ };
        std::array<std::array<float, 2>, 2> feet{ };
        float lift{ }, reach{ };
        void appendShadow(
            int bearing, std::vector<SDL_Vertex>& vertices, std::vector<int>& indices, bool oval = false) const;
    };

    struct GpuBattlePool
    {
        int x{ }, y{ }, radius{ }, power{ };
        uint32_t color{ };
    };

    struct GpuBattleContacts
    {
        uint64_t terrainId{ };
        int viewX{ }, viewY{ }, bearing{ };
        int sun{ }, rain{ }, haze{ };
        uint8_t castOpacity{ };
        uint64_t tick{ };
        bool reflections{ };
        std::vector<GpuBattleFighter> fighters;
        std::vector<GpuBattlePool> pools;
    };

    bool hasFighters() const;
    void clearFighters();
    uint64_t contactsSignature(const EnvironmentOptions& settings) const;
    GpuBattleContacts gpuBattleContacts(const EnvironmentOptions& settings) const;
    bool buildBattleContactMasks(SDL_Rect viewport, const EnvironmentOptions& settings,
        std::vector<uint32_t>& groundMask, std::vector<uint32_t>& sunMask, std::vector<uint32_t>& reflectMask,
        bool& hasReflective) const;
    std::vector<SDL_Rect> fighterBounds(SDL_Rect viewport) const;
    void paintContacts(SDL_Surface* target, float sx, float sy, const EnvironmentOptions& settings, SDL_Rect clip,
        SDL_Point offset = { });
    void paint(SDL_Surface* target, float sx, float sy);
    // A moving page has no fixed screen horizon. Apply it after cropping
    // and compositing the traveller, before any interface overlays.
    static SDL_Color horizon(const EnvironmentOptions& settings);
    static void paintHorizon(SDL_Surface* target, SDL_Color sky);
    Weather weather() const;

private:
    friend struct CaveLayer;
    struct Impl;
    std::unique_ptr<Impl> impl;
};
}    // namespace kysppc

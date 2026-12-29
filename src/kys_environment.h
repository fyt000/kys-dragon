#pragma once
#include "kys_sprite.h"
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace kysppc
{
enum class Weather { Auto, Clear, Rain, Snow, Mist, Dust };
enum class Sunlight { Golden, Day, Night, Cycle };

struct EnvironmentOptions
{
    std::string directory;
    Weather weather = Weather::Auto;
    Sunlight light = Sunlight::Golden;
    bool enabled = true, reflections = true, details = true;
    std::optional<bool> battleLighting;
    std::optional<uint64_t> fixedTime;
    // The scrolling renderer may pause waves and particles while its
    // map is hidden. Sun position still follows the presentation clock.
    std::optional<uint64_t> motionTime;
    bool parse(int& index, int argc, char** argv);
    void discover(const std::string& mod, bool hasBase);
    bool battles() const { return !directory.empty() && battleLighting.value_or(true); }
    void validate() const;
    static constexpr const char* usage = "[--biomes DIRECTORY | --no-biomes] [--weather auto|clear|rain|snow|mist|dust] "
        "[--light golden|day|night|cycle] [--no-reflections] [--no-details] [--battle-biomes | --no-battle-biomes] [--at-ms N]";
};

std::string_view weatherName(Weather weather);
std::string_view sunlightName(Sunlight light);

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
    void beginWorld(int width, int height, int cx, int cy, int actor, int shiftX=0, int shiftY=0);
    // The scrolling renderer shares read-only art, with a separate material
    // grid and raster scratch space for the terrain and traveller passes.
    void shareKit(const Environment& source);
    void beginWorldArea(SDL_Rect bounds, const EnvironmentOptions& settings);
    bool reusableWorld(const EnvironmentOptions& settings) const;
    Weather shadeWorld(SDL_Surface* target, int scale, SDL_Rect viewport, SDL_Rect canvas, const EnvironmentOptions& settings);
    void paletteChanged();
    SDL_Surface* worldBackdrop(int width, int height) const;
    void endWorld();
    bool collectingWorld() const;
    void layout(const int16_t (*tiles)[64][64], const SpriteGroup& sprites, bool battle=false);
    void beginScene(int width, int height, int originX, int originY);
    bool hasScene() const;
    void beginView(int x, int y);
    // A returned replacement affects color only. The original draw still owns depth.
    HdSample place(const HdDraw& draw, int tileX = -1, int tileY = -1, int layer = -1);
    void player(const SpriteDraw& draw);
    void fighter(SpriteDraw& draw);
    void paint(SDL_Surface* target, float sx, float sy);
    Weather weather() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
} // namespace kysppc

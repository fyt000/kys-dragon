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
    bool enabled = true, reflections = true, details = true, battles = false;
    std::optional<uint64_t> fixedTime;
    bool parse(int& index, int argc, char** argv);
    void validate() const;
    static constexpr const char* usage = "[--biomes DIRECTORY [--weather auto|clear|rain|snow|mist|dust] "
        "[--light golden|day|night|cycle] [--no-reflections] [--no-details] [--battle-biomes] [--at-ms N]]";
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
    void beginWorld(int width, int height, int cx, int cy, int actor);
    void paletteChanged();
    SDL_Surface* worldBackdrop(int width, int height) const;
    void endWorld();
    bool collectingWorld() const;
    void layout(const int16_t (*tiles)[64][64], const SpriteGroup& sprites, bool battle=false);
    void beginScene(int width, int height, int originX, int originY);
    bool hasScene() const;
    void beginView(int x, int y);
    // A returned replacement affects color only. The original draw still owns depth.
    HdSample place(const SpriteDraw& draw, int tileX = -1, int tileY = -1, int layer = -1);
    void player(const SpriteDraw& draw);
    void fighter(SpriteDraw& draw);
    void paint(SDL_Surface* target, float sx, float sy);
    Weather weather() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
} // namespace kysppc

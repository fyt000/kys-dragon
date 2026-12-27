#pragma once
#include "kys_sprite.h"
#include <array>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace kysppc
{
class Environment;
struct CombatArtwork
{
    std::string fighters, vfx;
    bool extras = false;
    std::string portraits;
    bool parse(int& index, int argc, char** argv);
    void validate(const std::optional<std::string>& base) const;
    static constexpr const char* usage = "[--fighters DIRECTORY] [--vfx DIRECTORY] [--vfx-extras] [--portraits DIRECTORY]";
};
// Pivots and tile coordinates are logical, relative to the original map point.
// A record is attached only after checking the original archive bytes.
struct HdRecord
{
    int id = -1;
    uint64_t source = UINT64_MAX;
    int x = INT32_MIN, y = INT32_MIN, scale = 0;
    std::string image, grid, occlusion;
    int period = 1;
    int width = 0, height = 0; // optional physical size, for culling before decoding
    unsigned packIndex = 0; // assigned by the loader, never taken from disk
    std::optional<std::vector<std::array<float,2>>> feet;
    std::optional<EffectAccent> accent;
    // Only shared head IDs have alternate images. All inherit the base
    // registration, archive signature and pack root.
    std::shared_ptr<std::map<std::string, std::string, std::less<>>> portraits;
};

// Regions describe neighborhoods of original map IDs. A rule changes only
// the source rectangle of an existing ground or object draw. No new placements.
struct HdRegion
{
    int id = -1, layer = 0, dx = 0, dy = 0, w = 1, h = 1;
};
struct HdRule
{
    std::vector<HdRegion> match;
    int dx = 0, dy = 0, w = 1, h = 1;
    int col = 0, row = 0;
    bool phaseX = false, phaseY = false;
};

struct HdTileset
{
    int id = -1, layer = 0, cols = 0, rows = 0;
    HdRecord art;
    std::vector<HdRule> rules;
};

class HdPack
{
public:
    void open(const std::string& mod, const std::optional<std::string>& path,
              const CombatArtwork& combat = {}, int firstStance = 2553, int stanceEnd = 3501);
    bool enabled() const { return hasBase() || !packs[Fighters].root.empty() || !packs[Vfx].root.empty() || !packs[Portraits].root.empty(); }
    bool hasBase() const { return !packs[Base].root.empty(); }
    void setDensity(int density) { outputDensity = density > 0 ? density : 1; }
    void bind(const std::string& bank, const std::vector<int>& ends, const std::vector<uint8_t>& bytes, SpriteGroup& group);
    HdSample sample(const CachedSprite& sprite, int mapX = 0, int mapY = 0, bool variants = false);
    HdSample sample(const HdRecord& record, int mapX = 0, int mapY = 0, bool variants = false,
                    std::string_view portrait = {});
    std::span<const HdTileset> tilesets(const std::string& bank) const;
    void trim();
private:
    struct Page
    {
        std::shared_ptr<SDL_Surface> image;
        uint64_t access = 0;
        int divisor = 1;
    };
    enum Slot { Base, Fighters, Vfx, Portraits, SlotCount };
    struct Source
    {
        std::string root;
        std::map<std::string, int> counts;
        std::map<std::string, std::vector<HdRecord>> indexes;
    };
    std::array<Source, SlotCount> packs;
    int firstStance{}, stanceEnd{};
    std::map<std::string, std::vector<HdTileset>> sheets;
    std::unordered_map<std::string, Page> pages;
    size_t resident = 0;
    int outputDensity = 4;
    uint64_t tick = 0;
    std::shared_ptr<SDL_Surface> load(unsigned slot, const std::string& relative, int divisor);
};

// The map is authored in a much larger logical space than the display. Keep
// lightweight placements for the whole map and rasterize a padded viewport.
class HdMapCache
{
public:
    struct Placement
    {
        const CachedSprite* sprite;
        int x, y, depth;
        bool building, blocks;
        int layer = 0;
        const HdTileset* sheet = nullptr;
        int col = 0, row = 0;
        bool operator==(const Placement&) const = default;
    };
    int density = 1;
    bool usesPalette = false;
    int width{}, height{};
    void configure(int w, int h, int outputWidth);
    void begin(bool animated);
    void add(Placement p) { placements.push_back(p); }
    void selectTiles(std::span<const HdTileset> tilesets, const SpriteGroup& group,
                  const int16_t (*tiles)[64][64], int originX, int originY, bool scene);
    void finish();
    SDL_Rect render(HdPack& hd, SDL_Surface* ground, SDL_Surface* buildings, int16_t* blocks,
                    const uint8_t* palette, SDL_Rect view, int originX, int originY,
                    Environment* environment = nullptr);
private:
    std::vector<Placement> placements, previous;
    TileBatch batch;
    SDL_Rect viewport{};
    bool decorated = false;
};
} // namespace kysppc

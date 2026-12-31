#pragma once

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace kysppc
{
struct GameView;

namespace mods
{
// The index contains content IDs only. Resolve the current clue and advice
// afresh after every game action or load, including loads of old DOS saves.
struct BookEvidence
{
    struct Grant
    {
        int script, pc;
    };

    std::vector<Grant> grants;
    int rumourScene = -1;
    std::vector<int> rumourSlots;
    int standScene = -1, standSlot = -1, placedPicture = -1;
};

struct GuideEntry
{
    struct Page
    {
        std::string title;
        std::vector<std::string> steps;
    };

    struct ItemUse
    {
        std::string item, destination;
    };

    int book = 0;
    std::string title;
    bool held = false, placed = false;
    int rumourScript = -1;
    std::string source, rumour;
    std::string destination, hint, sideHint;
    bool inferred = false;
    std::vector<ItemUse> itemUses;
    std::vector<Page> pages;
};

class DragonGuide
{
public:
    explicit DragonGuide(const GameView& game, const std::string& file = { });

    const auto& evidence() const { return books_; }

    const auto& itemChecks() const { return itemChecks_; }

    std::vector<GuideEntry> entries(const GameView& game) const;

private:
    struct Hint
    {
        struct Tile
        {
            int scene = -1, x = -1, y = -1;
        };

        struct Picture
        {
            int scene = -1, slot = -1, id = -1;
        };

        int book = -1;
        std::string text;
        int talk = -1, use = -1, step = -1;
        int also = -1, unless = -1;
        int scene = -1, slot = -1, to = -1;
        int have = -1, missing = -1, party = -1, absent = -1;
        int attackBelow = -1, ethicsBelow = -1, heldBooks = -1;
        std::vector<Tile> passable;
        std::optional<Picture> picture;
        std::string page;
        std::vector<std::string> steps;
        bool after = false, side = false;
    };

    std::array<BookEvidence, 14> books_;
    std::vector<int> itemChecks_;
    std::vector<Hint> hints_;
};
}    // namespace mods
}    // namespace kysppc

#pragma once

#include "kys_biome.h"

namespace kysppc::biome
{
struct Opening
{
    int i, j, radius;
    Finish floor;
};

// Resolve connections on the original map once. A camera move, an event
// frame or an expanded ground apron must never create a new light source.
struct Interiors
{
    struct Cell
    {
        Finish floor{ };
        bool blocked{ }, occupied{ }, naturalWater{ };
        uint8_t roomLight{ };
        const Binding* scenery{ };    // First layer above the floor, including walls, furniture and lamps.

        bool room() const { return !blocked && floor >= Finish::Stone && floor <= Finish::Hearth; }
    };

    std::array<Cell, 64 * 64> cells{ };
    std::vector<Opening> openings;
    bool cavern{ }, underground{ }, rockVoid{ };

    static bool valid(int i, int j) { return unsigned(i) < 64 && unsigned(j) < 64; }

    struct WindowLight
    {
        int reach{ };        // Logical pixels in front of the window. Zero blocks both directions.
        uint8_t power{ };    // Warm light from the room behind it. Zero with positive reach admits daylight.
    };

    WindowLight window(int i, int j, const Binding* panel) const;
    void connect();

private:
    void connectRooms();
    void connectCaves();
};
}    // namespace kysppc::biome

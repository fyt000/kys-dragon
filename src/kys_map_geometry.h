#pragma once
#include <array>
#include <cstdint>
#include <utility>

namespace kysppc
{
enum class MapKind
{
    World,
    Scene,
    Battle
};

// A draw's role can differ from the stored plane. The upper plane holds
// both freestanding objects and art that inherits the supporting wall.
enum class DrawLayer
{
    Unspecified,
    Ground,
    RaisedGround,
    Building,
    Upper,
    Mounted,
    Event
};

namespace iso
{
// Logical pixels, before camera translation and output scaling.
constexpr int tileWidth = 36, tileHeight = 18;
constexpr int stepX = tileWidth / 2, stepY = tileHeight / 2;
constexpr int groundAnchorX = 17, groundAnchorY = 16;
constexpr int groundCenterX = stepX - groundAnchorX, groundCenterY = stepY - groundAnchorY;

constexpr int x(int i, int j) { return (j - i) * stepX; }

constexpr int y(int i, int j) { return (i + j) * stepY; }

constexpr std::pair<int, int> cell(int x, int y)
{
    static_assert(stepX == 2 * stepY);
    return { (2 * y - x) / tileWidth, (2 * y + x) / tileWidth };
}
}

namespace world
{
constexpr int side = 480;
using Grid = int16_t[side][side];
}

namespace scene
{
constexpr int side = 64, last = side - 1, cells = side * side;
using Grid = int16_t[side][side];

// The original event table stores the last frame before the first, and Y before X.
enum EventField
{
    EventBlocking = 0,
    EventTalkScript = 2,
    EventItemScript = 3,
    EventStepScript = 4,
    EventPicture = 5,
    EventLastFrame = 6,
    EventFirstFrame = 7,
    EventFrameOffset = 8,
    EventY = 9,
    EventX = 10,
    EventFieldCount
};

constexpr int eventSlots = 200;
using EventRecord = std::array<int16_t, EventFieldCount>;
using EventTable = EventRecord[eventSlots];
static_assert(sizeof(EventTable) == 4400);    // One scene in alldef.grp

// The original scene renderer substitutes a raised black tile for this marker.
constexpr int ceilingMarker = 1941, ceilingLift = 50;

enum Plane
{
    Ground = 0,
    Building = 1,
    Upper = 2,
    Event = 3,
    Elevation = 4,
    UpperElevation = 5,
    PlaneCount
};

using Tiles = Grid[PlaneCount];
static_assert(sizeof(Tiles) == 49152);    // One scene in allsin.grp

constexpr bool valid(int i, int j) { return unsigned(i) < side && unsigned(j) < side; }

constexpr int index(int i, int j) { return i * side + j; }

// This order breaks ties in the ground expansion flood.
inline void neighbors(int i, int j, auto visit)
{
    if (i) visit(i - 1, j);
    if (i < last) visit(i + 1, j);
    if (j) visit(i, j - 1);
    if (j < last) visit(i, j + 1);
}

inline void neighbors(int cell, auto visit)
{
    neighbors(cell / side, cell % side,
        [&](int i, int j)
        {
            visit(index(i, j));
        });
}
}

namespace battle
{
// Only the ground and building planes come from the map. The rest belong
// to the live battle and must keep their original indices for scripts.
constexpr int terrainPlanes = 2;

// Movement search and playback must break ties in the original order.
constexpr std::pair<int, int> stepOffsets[]{ { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };

enum Plane
{
    Actors = terrainPlanes,
    Selection = 3,
    Effect = 4,
    InitialRange = 6,
    Adjacent = 7,
    PlaneCount
};
}
}    // namespace kysppc

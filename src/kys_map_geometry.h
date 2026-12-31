#pragma once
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

// The original scene renderer substitutes a raised black tile for this marker.
constexpr int ceilingMarker = 1941, ceilingLift = 50;

// Battle layouts share only the first two planes of a scene.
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
}    // namespace kysppc

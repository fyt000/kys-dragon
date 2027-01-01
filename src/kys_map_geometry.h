#pragma once
#include <kys/map_effects/geometry.hpp>
#include <cstdlib>
#include <utility>

namespace kysppc
{
namespace maps = ::kys::map_effects;
namespace iso = maps::iso;
namespace mapPicture = maps::mapPicture;
namespace scene = maps::scene;
namespace world = maps::world;

using TPosition = maps::Point;
using maps::DrawLayer;
using maps::MapKind;
using maps::WorldMap;

// Packed facing numbers, also used by StepAction. Battle BFS has its own
// traversal order and must not use this table for tie-breaking.
namespace facing
{
enum Direction
{
    NegativeX = 0,
    PositiveY = 1,
    NegativeY = 2,
    PositiveX = 3
};

constexpr TPosition offsets[]{ { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 0 } };
constexpr int count = int(std::size(offsets));

constexpr bool valid(int value) { return unsigned(value) < count; }

constexpr int opposite(int value) { return count - 1 - value; }

// For diagonal attacks, prefer the X axis on ties. Movement supplies one nonzero axis.
inline int toward(int dx, int dy)
{
    if (std::abs(dx) >= std::abs(dy)) return dx < 0 ? NegativeX : PositiveX;
    return dy < 0 ? NegativeY : PositiveY;
}

constexpr int fromScreen(float dx, float dy)
{ return dx >= 0 ? (dy < 0 ? NegativeX : PositiveY) : (dy < 0 ? NegativeY : PositiveX); }
}

namespace walk
{
constexpr int firstPicture = 2501, framesPerFacing = 7;
constexpr int firstStepTicks = 4;

// Frame zero is the standing pose. Walking cycles through frames one to six.
constexpr int nextFrame(int frame) { return frame + 1 < framesPerFacing ? frame + 1 : 1; }

constexpr int picture(int direction, int frame = 0, int first = firstPicture)
{ return first + direction * framesPerFacing + frame; }

constexpr int idlePicture(int direction, int frame)
{
    constexpr int first = firstPicture + facing::count * framesPerFacing;
    return first + direction * (framesPerFacing - 1) + frame - 1;
}

constexpr int shipPicture(int direction, int frame)
{
    constexpr int first = 3715, poses = 4;
    return first + direction * poses + (frame + 1) / 2;
}
}

namespace battle
{
using maps::battle::terrainPlanes;
using maps::battle::Terrain;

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

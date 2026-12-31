#pragma once
#include "kys_map_geometry.h"
#include "kys_frame_timing.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string_view>

namespace kysppc
{
enum class WorldZoom
{
    Wide,
    Standard,
    Close
};

inline constexpr WorldZoom defaultWorldZoom(bool hd) { return hd ? WorldZoom::Standard : WorldZoom::Wide; }

inline WorldZoom adjustWorldZoom(WorldZoom current, int direction, WorldZoom initial)
{
    if (direction == 0) return initial;
    return WorldZoom(std::clamp(int(current) + direction, int(WorldZoom::Wide), int(WorldZoom::Close)));
}

inline WorldZoom parseWorldZoom(std::string_view name)
{
    if (name == "wide") return WorldZoom::Wide;
    if (name == "standard") return WorldZoom::Standard;
    if (name == "close") return WorldZoom::Close;
    throw std::runtime_error("Use --world-view wide|standard|close");
}

// The 36 x 18 ground sprite starts 17 pixels left and 16 above the
// projection pivot. Use its painted centre for both the pointer and ink.
inline constexpr TPosition groundCenter{ iso::groundCenterX, iso::groundCenterY };

inline TPosition groundTileAt(double dx, double dy, int x, int y)
{
    // Keep fractional coordinates through the inverse projection. Signed
    // integer division would hold the previous tile for an extra negative step.
    return { x + int(std::floor((2 * dy - dx + iso::stepX) / iso::tileWidth)),
        y + int(std::floor((2 * dy + dx + iso::stepX) / iso::tileWidth)) };
}

inline TPosition sceneTileAt(
    float px, float py, TPosition center, TPosition pan, int x, int y, const scene::Grid& height)
{
    const double dx = px - center.x - pan.x - groundCenter.x;
    const double dy = py - center.y - pan.y - groundCenter.y;
    // Elevation only moves a diamond vertically. At most two diagonals
    // cross the pointer. Test their visible floors from front to back.
    const int diagonal = y - x + int(std::floor(dx / iso::stepX));
    for (int i = scene::last; i >= 0; --i)
        for (int j = i + diagonal + 1; j >= i + diagonal; --j)
        {
            if (unsigned(j) >= scene::side) continue;
            const auto tile = groundTileAt(dx, dy + height[i][j], x, y);
            if (tile.x == i && tile.y == j) return tile;
        }
    // A vertical riser or a point beyond the map has no floor under it.
    return groundTileAt(dx, dy + height[x][y], x, y);
}

// Shrink the visible map by 4/5 at each step. Keep the UI, saved tile
// coordinates and isometric projection in their original units.
struct WorldView
{
    int width, height;
    TPosition center;

    WorldView(WorldZoom zoom, int centerX, int centerY) : center{ centerX, centerY }
    {
        const int units = zoom == WorldZoom::Wide ? 25 : zoom == WorldZoom::Standard ? 20 : 16;
        width = 2 * (centerX * units / 25);
        height = 2 * (centerY * units / 25);
    }

    TPosition onScreen(TPosition p) const
    {
        return { center.x + int(std::lround((p.x - center.x) * 2. * center.x / width)),
            center.y + int(std::lround((p.y - center.y) * 2. * center.y / height)) };
    }

    TPosition tileAt(float px, float py, TPosition pan, int x, int y) const
    {
        const double dx = (px - center.x) * width / (2. * center.x) - pan.x - groundCenter.x;
        const double dy = (py - center.y) * height / (2. * center.y) - pan.y - groundCenter.y;
        return groundTileAt(dx, dy, x, y);
    }
};

// The simulation has already arrived at the next tile. Shift the terrain
// back toward the last painted position, leaving the traveller at the pivot.
// Discrete steps, including reversals, can arrive mid-pan.
class TravelCamera
{
public:
    void step(int dx, int dy, int rise, int speed, bool first, bool steering = false)
    {
        if (std::abs(dx) + std::abs(dy) != 1)
        {
            reset();
            return;
        }
        fromX = offset.x + iso::x(dx, dy);
        fromY = offset.y + iso::y(dx, dy);
        fromHeight = elevation + rise;
        // Both held keys and click paths give the first stride four ticks.
        const int frames = std::clamp(int(std::ceil(speed * frameTiming::ticksPerMs)), 1, 12);
        // At the fastest settings, retain part of a steering stride so a
        // change of direction blends from the last displayed position.
        duration = first ? std::min(frames * walk::firstStepTicks, 8) : std::max(frames, steering ? 2 : 1);
        newStep = true;
        panning = true;
    }

    bool advance(uint64_t now)
    {
        if (!panning) return false;
        // A tick can arrive on either side of the render callback. Start
        // timing at the first painted frame to avoid alternating short and
        // long movements. Skip ahead after a stall rather than queuing pans.
        // Interpolate continuously from elapsed ms so high-refresh displays
        // glide smoothly across the exact same total duration as 60 Hz.
        if (newStep)
        {
            started = now;
            newStep = false;
        }
        const double elapsed = std::min<double>(duration, 1.0 + double(now - started) * frameTiming::ticksPerMs);
        const double remaining = 1.0 - elapsed / duration;
        offset = { int(std::lround(fromX * remaining)), int(std::lround(fromY * remaining)) };
        elevation = int(std::lround(fromHeight * remaining));
        panning = offset.x || offset.y || elevation;
        return true;    // Present the exact end point even on a late frame.
    }

    void reset() { *this = { }; }

    TPosition shift() const { return offset; }

    int heightOffset() const { return elevation; }

private:
    TPosition offset{ };
    int elevation{ }, fromX{ }, fromY{ }, fromHeight{ }, duration{ };
    uint64_t started{ };
    bool panning{ }, newStep{ };
};
}

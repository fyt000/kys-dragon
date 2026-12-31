#pragma once
#include "kys_map_geometry.h"
#include <cmath>
#include <cstdint>
#include <optional>

namespace kysppc
{
class MouseSteering
{
public:
    void press(float x, float y, uint64_t now)
    {
        aim(x, y);
        started = now;
        phase = Phase::Pressed;
        heading = -1;
    }

    void aim(float x, float y)
    {
        px = x;
        py = y;
    }

    bool active() const { return phase == Phase::Steering; }

    bool captured() const { return phase != Phase::Idle; }

    std::optional<uint64_t> untilHold(uint64_t now) const
    {
        if (phase != Phase::Pressed) return { };
        const uint64_t elapsed = now >= started ? now - started : 0;
        return elapsed < holdMs ? holdMs - elapsed : 0;
    }

    void cancel()
    {
        if (phase != Phase::Idle) phase = Phase::Cancelled;
    }

    // Consume the release even if a menu or map transition ended the walk.
    bool release(uint64_t now)
    {
        // A release can arrive between the hold deadline and the next tick.
        const bool consumed = active() || phase == Phase::Cancelled || untilHold(now) == 0;
        phase = Phase::Idle;
        return consumed;
    }

    // No value means another input owns movement. -1 pauses a held walk
    // over the player's feet without turning the release into a click.
    std::optional<int> direction(float centerX, float centerY, uint64_t now)
    {
        if (untilHold(now) == 0) phase = Phase::Steering;
        if (phase != Phase::Steering) return { };
        const float x = px - centerX, y = (py - centerY) * 2;
        if (std::abs(x) + std::abs(y) <= 18)
        {
            heading = -1;
            return heading;
        }
        // Keep the current heading near the boundary of two isometric
        // directions. A few pixels of hand motion shouldn't flip the sprite.
        const float scores[] = { x - y, x + y, -x - y, y - x };
        const int best = facing::fromScreen(x, y);
        if (heading < 0 || scores[best] - scores[heading] > 0.12f * scores[best]) heading = best;
        return heading;
    }

private:
    static constexpr uint64_t holdMs = 160;
    enum class Phase
    {
        Idle,
        Pressed,
        Steering,
        Cancelled
    };
    Phase phase = Phase::Idle;
    uint64_t started = 0;
    float px = 0, py = 0;
    int heading = -1;
};
}

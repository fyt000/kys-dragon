#pragma once
#include "kys_records.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace kysppc
{
// The simulation has already arrived at the next tile. Shift the terrain
// back toward the last painted position, leaving the traveller at the pivot.
// Discrete steps, including reversals, can arrive mid-pan.
class TravelCamera
{
public:
    void step(int dx, int dy, int rise, int speed, bool first)
    {
        if (std::abs(dx)+std::abs(dy)!=1) { reset(); return; }
        fromX = offset.x + (dy-dx)*18;
        fromY = offset.y + (dx+dy)*9;
        fromHeight = elevation + rise;
        // Movement waits run on the 60 Hz SDL loop. The first held-key
        // repeat has a longer delay, while click paths advance immediately.
        const int frames = std::clamp(int(std::ceil(speed*.06)),1,12);
        duration = first ? std::clamp(frames*4,4,8) : frames;
        newStep = true;
        panning = true;
    }

    bool advance(uint64_t now)
    {
        if (!panning) return false;
        // A tick can arrive on either side of the render callback. Start
        // timing at the first painted frame to avoid alternating short and
        // long movements. Skip ahead after a stall rather than queuing pans.
        if (newStep) { started = now; newStep = false; }
        const auto elapsed = std::min<uint64_t>(duration, 1+((now-started)*60+500)/1000);
        const double remaining = 1. - double(elapsed)/duration;
        offset = {int(std::lround(fromX*remaining)),int(std::lround(fromY*remaining))};
        elevation = int(std::lround(fromHeight*remaining));
        panning = offset.x || offset.y || elevation;
        return true; // Present the exact end point even on a late frame.
    }

    void reset() { *this = {}; }
    TPosition shift() const { return offset; }
    int heightOffset() const { return elevation; }
private:
    TPosition offset{};
    int elevation{}, fromX{}, fromY{}, fromHeight{}, duration{};
    uint64_t started{};
    bool panning{}, newStep{};
};
}

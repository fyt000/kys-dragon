#pragma once
#include <algorithm>
#include <chrono>

namespace kysppc::frameTiming
{
// Gameplay animation is authored at 60 Hz. Faster displays may present
// intermediate frames without shortening the walk or a scripted pause.
inline constexpr int baseHz = 60, maxHz = 240;
inline constexpr double ticksPerMs = baseHz / 1000.0;
inline constexpr std::chrono::milliseconds interval{ 1000 / baseHz };

constexpr int displayHz(int reported) { return std::clamp(reported, baseHz, maxHz); }
}    // namespace kysppc::frameTiming

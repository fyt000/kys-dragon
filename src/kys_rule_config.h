#pragma once

#include <cstdint>
#include <vector>

namespace kysppc
{
struct LevelGrowth
{
    int hp = 3, mp = 4, attack = 1, speed = 1, defence = 1;
};

enum class GrowthMode
{
    Original,
    Maximum
};

namespace rules
{
struct Configuration
{
    std::vector<uint16_t> xpThresholds;
    LevelGrowth growth;
    GrowthMode growthMode = GrowthMode::Original;
};
}
}    // namespace kysppc

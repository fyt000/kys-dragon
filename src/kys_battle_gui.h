#pragma once

#include "kys_game.h"
#include "kys_queries.h"
#include <cstdlib>

namespace kysppc
{

struct GuiBattleAim
{
    int actor = 0, originX = 0, originY = 0, range = 0, area = 0, radius = 0;
    BattleSelection selection;
    BattleAction action = BattleAction::None;
    int magic = -1;

    bool selectable(int x, int y) const
    {
        if (unsigned(x) >= 64 || unsigned(y) >= 64) return false;
        const int distance = std::abs(x - originX) + std::abs(y - originY);
        if (area == 1) return distance == 1;
        if (area == 2) return true;
        return distance <= range && selection.distance[x][y] >= 0;
    }
};

struct GuiBattleAimResult
{
    bool accepted = false;
    int x = 0, y = 0;
};

}    // namespace kysppc

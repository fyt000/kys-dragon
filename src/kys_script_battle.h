#pragma once
#include "kys_battle.h"
#include <iterator>
#include <stdexcept>

namespace kysppc
{
class ScriptBattleAccess
{
    BattleSystem& battle_;

public:
    explicit ScriptBattleAccess(BattleSystem& battle) : battle_(battle) { }

    TBattleRole& actor(int index) const
    {
        auto& actors = battle_.data_.battleRoles;
        if (index < 0 || index >= std::ssize(actors)) throw std::runtime_error("Invalid battle record index");
        return actors[index];
    }

    void markRectangle(int x1, int y1, int x2, int y2, int value) const
    {
        if (x2 < x1 || y2 < y1) return;
        if (!scene::valid(x1, y1) || !scene::valid(x2, y2)) throw std::runtime_error("Invalid battle effect rectangle");
        for (int x = x1; x <= x2; ++x)
            for (int y = y1; y <= y2; ++y) battle_.data_.battleField[battle::Effect][x][y] = value;
    }
};
}

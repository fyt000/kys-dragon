#pragma once
#include "kys_environment.h"
#include "kys_records.h"
#include <memory>
#include <vector>

namespace kysppc
{
struct GameContent;
class HdPack;
class Presenter;

// World ground is painted in traversal order, then buildings and traveller
// use the original depth partition. Optional padding is measured in cells.
std::vector<TBuildInfo> worldPlacements(const GameContent& content, const SpriteGroup& sprites,
    int cx, int cy, int width, int height, int actor, bool ground, int marginX=0, int marginY=0);

class WorldScroll
{
public:
    WorldScroll();
    ~WorldScroll();
    void reset();
    bool draw(const GameContent& content, const SpriteGroup& sprites, HdPack& art,
              const Environment& environment, const EnvironmentOptions& settings,
              Presenter& presenter, int cx, int cy, int actor, TPosition shift, int width, int height, int scale);
    Weather weather() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
}

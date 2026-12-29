#pragma once
#include "kys_environment.h"
#include "kys_records.h"
#include <memory>
#include <vector>

namespace kysppc
{
struct GameContent;
class HdPack;
class HdMapCache;
class Presenter;

// World ground is painted in traversal order, then buildings and traveller
// use the original depth partition. Optional padding is measured in cells.
std::vector<TBuildInfo> worldPlacements(const GameContent& content, const SpriteGroup& sprites,
    int cx, int cy, int width, int height, int actor, bool ground, int marginX=0, int marginY=0);

// A single page cache, lighting clock, worker and presenter for travelling
// through the world and scenes. The sources differ only in placement and depth.
class MapScroll
{
public:
    explicit MapScroll(bool backgroundJobs=true);
    ~MapScroll();
    void reset();
    bool drawWorld(const GameContent& content, const SpriteGroup& sprites, HdPack& art,
              const Environment& environment, const EnvironmentOptions& settings,
              Presenter& presenter, int cx, int cy, int actor, TPosition shift, int width, int height, int scale);
    bool drawScene(HdMapCache& terrain, const SpriteGroup& sprites, HdPack& art,
                   const Environment& environment, const EnvironmentOptions& settings,
                   Presenter& presenter, TPosition origin, const uint8_t* palette,
                   int cx, int cy, int actor, int depth, int elevation, TPosition shift,
                   int width, int height, int scale);
    Weather weather() const;
private:
    bool backgroundJobs;
    struct Impl;
    std::unique_ptr<Impl> impl;
};

int sceneActorAlpha(int x,int foot,int depth,const int16_t* blocks,int w,int h,int scale);
}

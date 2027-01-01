#pragma once
#include "kys_map_geometry.h"
#include <kys/map_effects.hpp>

// Graphics types used by the Dragon GUI, presenter and capture tools.
// Gameplay and headless builds only include kys_map_geometry.h.
namespace kysppc
{
using maps::ArtworkIO;
using maps::ArtworkStatus;
using maps::CombatArtwork;
using maps::Environment;
using maps::EnvironmentOptions;
using maps::Sunlight;
using maps::Weather;

using maps::CachedSprite;
using maps::EffectAccent;
using maps::HdDraw;
using maps::HdPack;
using maps::HdRecord;
using maps::HdSample;
using maps::MapPlan;
using maps::SpriteDraw;
using maps::SpriteGroup;
using maps::TerrainCache;
using maps::TileBatch;

using maps::CaveLayer;
using maps::MapTarget;
using maps::NightLights;
using maps::RainLayer;
using maps::RasterTimer;
using maps::RenderStats;

using maps::PaletteHandle;
using maps::RendererHandle;
using maps::ResourceHandle;
using maps::SurfaceHandle;
using maps::TextureHandle;
using maps::WindowHandle;
}

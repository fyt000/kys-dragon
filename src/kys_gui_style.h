#pragma once
#include "kys_types.h"
#include <SDL3/SDL.h>
#include <algorithm>

namespace kysppc::ui
{
// All measurements are in the game's 800 x 450 coordinate system. Colors
// belong to the interface, independent of the cycling DOS sprite palette.
inline constexpr Uint32 ivory = 0xfff1d9;
inline constexpr Uint32 paper = 0xe8d6ba;
inline constexpr Uint32 muted = 0xc5b59f;
inline constexpr Uint32 bronze = 0xe8b878;
inline constexpr Uint32 light = 0xffdf9f;
inline constexpr Uint32 rule = 0xccaa7b;
inline constexpr Uint32 coal = 0x181419;
// Accents have the same meaning on the character sheet, in battle and
// in the bag. Keep the brightest gold for the current choice and names.
inline constexpr Uint32 vitality = 0xffb29d;
inline constexpr Uint32 wounded = 0xff8176;
inline constexpr Uint32 recovery = 0xabe1bd;
inline constexpr Uint32 poison = 0xdeb3f5;
inline constexpr Uint32 yin = 0x9ed5ff;
inline constexpr Uint32 yang = 0xffbc79;
inline constexpr Uint32 balanced = 0xc8c2ff;
inline constexpr Uint32 technique = 0xbbd9ee;
inline constexpr Uint32 equipment = 0x99ddd8;

inline constexpr Uint32 energy(int type) { return type == mpType::yin ? yin : type == mpType::yang ? yang : balanced; }

inline constexpr Uint32 change(int delta) { return delta > 0 ? recovery : delta < 0 ? wounded : ivory; }

enum class Align
{
    Left,
    Center,
    Right
};
enum class Panel
{
    Window,
    Caption,
    Portrait,
    Focus,
    Cursor,
    Advance,
    Aim,
    Hit,
    Reach,
    Effect,
    Trace,
    SkillMark,
    Count
};

// Isometric edges in screen space. Two neighbouring battle cells share
// their wash, with an ink line only along the outside of the entire area.
enum Edge : Uint8
{
    NW = 1,
    NE = 2,
    SE = 4,
    SW = 8,
    AllEdges = NW | NE | SE | SW
};

struct PanelDraw
{
    Panel style;
    Uint8 edges = AllEdges;
};

// Pointer and keyboard menus use the same row geometry as their painter.
struct List
{
    int x, y, w, rows;
    int step = 28, pad = 9;

    SDL_Rect bounds() const { return { x, y, w, 2 * pad + step * rows }; }

    SDL_Rect row(int index) const { return { x + 5, y + pad + index * step, w - 10, step }; }

    int hit(float px, float py) const
    {
        if (px < x || px >= x + w || py < y + pad || py >= y + pad + rows * step) return -1;
        return (int(py) - y - pad) / step;
    }
};

struct Grid
{
    int x, y, columns, rows, width, height;

    SDL_Rect cell(int index) const
    { return { x + index % columns * width, y + index / columns * height, width, height }; }

    int hit(float px, float py) const
    {
        if (px < x || py < y || px >= x + columns * width || py >= y + rows * height) return -1;
        return (int(py) - y) / height * columns + (int(px) - x) / width;
    }
};
}    // namespace kysppc::ui

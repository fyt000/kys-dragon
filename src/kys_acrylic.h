#pragma once
#include "kys_gui_style.h"
#include "kys_resource_handle.h"
#include <array>

namespace kysppc
{
struct RenderStats;

// A frame shares one pre-UI backdrop. The targets and the small nine-slice
// decorations survive subsequent frames, independent of panel dimensions.
class Acrylic
{
public:
    void beginFrame() { sampled = false; }

    bool draw(
        SDL_Renderer* renderer, SDL_Rect frame, SDL_Rect dst, SDL_Rect clip, ui::PanelDraw draw, RenderStats& stats);
    void draw(SDL_Surface* target, SDL_Rect frame, SDL_Rect dst, SDL_Rect clip, ui::PanelDraw draw);

private:
    struct Layer
    {
        SurfaceHandle pixels;
        TextureHandle texture;
    };

    bool sampled = false;
    std::array<Layer, 4> blur;
    std::array<Layer, static_cast<size_t>(ui::Panel::Count)> skins;
    // At fractional scales a tile can round up or down on each axis.
    using BattleSkin = std::array<Layer, 4>;
    BattleSkin aim, hit, skillMark;
    std::array<BattleSkin, 16> reach, effect, trace;
    Layer& skin(ui::PanelDraw draw, SDL_Rect dst);
    bool sample(SDL_Renderer* renderer, SDL_Rect frame);
    void sample(SDL_Surface* target, SDL_Rect frame);
};
}    // namespace kysppc

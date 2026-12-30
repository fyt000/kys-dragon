#pragma once
#include "kys_gui_style.h"
#include "kys_resource_handle.h"
#include <array>

namespace kysppc
{
// A frame shares one pre-UI backdrop. The targets and the small nine-slice
// decorations survive subsequent frames, independent of panel dimensions.
class Acrylic
{
public:
    void beginFrame() { sampled = false; }
    bool draw(SDL_Renderer* renderer, SDL_Rect frame, SDL_Rect dst, SDL_Rect clip, ui::PanelDraw draw);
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
    // Four exposed edges give at most 16 variants of each field tile.
    std::array<Layer, 16> reach, effect, trace;
    Layer& skin(ui::PanelDraw draw, SDL_Rect dst);
    bool sample(SDL_Renderer* renderer, SDL_Rect frame);
    void sample(SDL_Surface* target, SDL_Rect frame);
};
} // namespace kysppc

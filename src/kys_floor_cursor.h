#pragma once
#include <SDL3/SDL.h>

namespace kysppc
{
// Project onto the floor, then blend over the finished map and its actors.
struct FloorCursor
{
    SDL_Rect bounds;

    explicit FloorCursor(SDL_Point center) : bounds{ center.x - 18, center.y - 9, 36, 18 } { }

    bool draw(SDL_Renderer* renderer, SDL_Rect dst) const;
    void draw(SDL_Surface* target, SDL_Rect dst, SDL_Rect clip) const;
};
}

#pragma once
#include <SDL3/SDL.h>
#include <vector>

namespace kysppc
{
// Joint weights and texture coordinates belong to the 640 x 400 title layout.
// Only the pose and light change between frames, including across resizes.
class TitleDragon
{
public:
    TitleDragon();
    bool draw(SDL_Renderer* renderer, SDL_Texture* cover, SDL_Rect dst, Uint64 timeMs);

private:
    struct Point
    {
        float x, y, head, chest, spine, tail, tuft, whisker, mane, ink;
    };

    std::vector<Point> points;
    std::vector<SDL_Vertex> vertices;
    std::vector<int> indices;
};
}

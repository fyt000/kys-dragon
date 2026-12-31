#include "kys_title_dragon.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace kysppc
{
namespace
{
constexpr float tau = 2 * std::numbers::pi_v<float>;

float smooth(float a, float b, float v)
{
    const float t = std::clamp((v - a) / (b - a), 0.f, 1.f);
    return t * t * (3 - 2 * t);
}

// A soft pool of light and a smaller catchlight share the moving pupil.
bool eyeLight(SDL_Renderer* renderer, SDL_FPoint eye, float sx, float sy, float intensity)
{
    if (intensity <= 0) return true;
    constexpr int sides = 24;
    SDL_Vertex fan[sides + 1]{ };
    int triangles[sides * 3];
    for (int i = 0; i < sides; ++i)
    {
        triangles[i * 3] = 0;
        triangles[i * 3 + 1] = i + 1;
        triangles[i * 3 + 2] = (i + 1) % sides + 1;
    }
    auto glow = [&](float radius, SDL_FColor color)
    {
        fan[0] = { eye, color, { } };
        color.a = 0;
        for (int i = 0; i < sides; ++i)
        {
            const float angle = tau * i / sides;
            fan[i + 1] = { { eye.x + sx * radius * std::cos(angle), eye.y + sy * radius * .8f * std::sin(angle) },
                color, { } };
        }
        return SDL_RenderGeometry(renderer, nullptr, fan, sides + 1, triangles, sides * 3);
    };
    SDL_BlendMode old;
    if (!SDL_GetRenderDrawBlendMode(renderer, &old) || !SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_ADD))
        return false;
    const bool ok = glow(15, { 1, .44f, .08f, .28f * intensity }) && glow(5, { 1, .57f, .12f, .85f * intensity })
        && glow(2, { 1, .96f, .66f, intensity });
    return SDL_SetRenderDrawBlendMode(renderer, old) && ok;
}
}

TitleDragon::TitleDragon()
{
    constexpr int step = 5, columns = 640 / step + 1, rows = 400 / step + 1;
    points.reserve(columns * rows);
    vertices.reserve(columns * rows);
    indices.reserve((columns - 1) * (rows - 1) * 6);
    for (int j = 0; j < rows; ++j)
    {
        for (int i = 0; i < columns; ++i)
        {
            const float x = float(i * step), y = float(j * step);
            // Leave an unmoving strip of black around both lines of type.
            const float ink = smooth(5, 20, x) * smooth(635, 610, x) * smooth(400, 380, y)
                * std::max(smooth(160, 145, x), smooth(25, 45, y)) * std::max(smooth(310, 285, x), smooth(90, 115, y));
            const float head = ink * smooth(345, 435, x) * smooth(302, 226, y);
            const float chest
                = ink * smooth(315, 394, x) * smooth(490, 440, x) * smooth(180, 260, y) * smooth(325, 288, y);
            const float spine = ink * smooth(125, 240, x) * smooth(400, 280, x) * smooth(230, 160, y);
            const float tail = ink * smooth(205, 130, x) * smooth(145, 85, y);
            const float tuft = tail * smooth(78, 40, y);
            const float whisker = ink * smooth(466, 585, x) * smooth(238, 267, y) * smooth(330, 310, y);
            const float mane = ink * smooth(450, 395, x) * smooth(355, 400, x) * smooth(215, 148, y);
            points.push_back({ x, y, head, chest, spine, tail, tuft, whisker, mane, ink });
            vertices.push_back({ { }, { }, { x / 640, y / 400 } });
            if (i && j)
            {
                const int d = j * columns + i, a = d - columns - 1;
                indices.insert(indices.end(), { a, a + 1, d, a, d, d - 1 });
            }
        }
    }
}

bool TitleDragon::draw(SDL_Renderer* renderer, SDL_Texture* cover, SDL_Rect dst, Uint64 timeMs)
{
    const float phase = tau * (timeMs % 12000) / 12000.f;
    const float breath = std::sin(2 * phase);
    const float rise = std::sin(2 * phase - .45f);
    const float sway = std::sin(2 * phase - 1.1f);
    const float tailAngle = .051f * std::sin(2 * phase - 1.65f);
    const float tipAngle = tailAngle + .115f * std::sin(2 * phase - 2.65f);
    const float maneSway = 3.f * std::sin(3 * phase - .75f);
    const float sx = dst.w / 640.f, sy = dst.h / 400.f;
    // Rotation about the base of the neck. The eye and horns follow the skull.
    auto headOffset = [&](float x, float y)
    {
        return SDL_FPoint{ 1.8f * sway + .016f * rise * (y - 275), -3.6f * rise - .016f * rise * (x - 420) };
    };
    const float glint = smooth(.6f, 1.f, std::cos(phase - 1.65f));
    const float sweep = 640.f - 200.f * (phase - .35f);
    for (size_t i = 0; i < points.size(); ++i)
    {
        const auto& p = points[i];
        auto& v = vertices[i];
        const auto neck = headOffset(p.x, p.y);
        float x = p.x + p.head * neck.x + p.chest * .055f * (p.x - 406) * breath;
        float y = p.y + p.head * neck.y - p.chest * 2.5f * breath - p.spine * 2.2f * sway;
        // The curled tip follows the tail joint with a delay. Its pivot travels
        // with the tail, so the brush stroke stays attached through the turn.
        x -= p.tail * (p.y - 126) * tailAngle + p.tuft * (p.y - 62) * tipAngle;
        y += p.tail * (p.x - 173) * tailAngle + p.tuft * (p.x - 62) * tipAngle;
        if (p.whisker > 0)
        {
            const float wave = 3 * phase - (p.x - 465) * .025f;
            x += p.whisker * (2.6f * std::cos(wave) - .75f * rise);
            y += p.whisker * (9.f * std::sin(wave) + 2.2f * rise);
        }
        x += p.mane * maneSway;
        v.position = { dst.x + x * sx, dst.y + y * sy };
        // A narrow silver reflection travels back over the warm ink. The
        // black field contributes no light, and the lettering keeps its tint.
        const float shine = p.ink * smooth(56, 0, std::abs(p.x + .38f * (p.y - 180) - sweep));
        v.color = { 1 - .09f * p.ink + .09f * shine, .937f - .075f * p.ink + .13f * shine,
            .827f - .06f * p.ink + .22f * shine, 1 };
    }
    if (!SDL_RenderGeometry(
            renderer, cover, vertices.data(), int(vertices.size()), indices.data(), int(indices.size())))
        return false;
    const auto eye = headOffset(478.7f, 189.6f);
    return eyeLight(renderer, { dst.x + (478.7f + eye.x) * sx, dst.y + (189.6f + eye.y) * sy }, sx, sy, glint);
}
}

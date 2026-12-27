#include "dragon_fighters.h"
#include <algorithm>

namespace kysppc::mods
{
namespace
{
// Zero-based points on the floor between the soles. The four complete
// facings have different crops and baked shadows. In particular the blade
// shadow in 219 is often lower than both feet. 217 steps from the rear foot
// into a lunge, so the forward foot is allowed to travel past the origin.
// CRC includes the original pivot. Never move a modder's edited picture.
struct FootPivot
{
    int head, frame;
    uint32_t source;
    int x, y;
};

constexpr FootPivot poses[] = {
#include "dragon_pivots.inc"
};

struct Bank
{
    int head;
    std::string_view name;
    std::span<const FootPivot> frames;

    constexpr Bank(int head, std::string_view name)
        : head(head), name(name), frames(std::ranges::equal_range(poses, head, {}, &FootPivot::head))
    {}
};

constexpr Bank banks[] = {
    {93, "fight/93"}, {217, "fight/217"}, {218, "fight/218"}, {219, "fight/219"},
};

static_assert([] {
    size_t count = 0;
    for (const auto& bank : banks)
    {
        if (bank.frames.empty() || bank.frames.size() % 4) return false;
        for (size_t i = 0; i < bank.frames.size(); ++i)
            if (bank.frames[i].frame != int(i) || &bank.frames[i] != &poses[count++]) return false;
    }
    return count == std::size(poses);
}(), "Dragon pivot rows must cover four complete facings per bank in ID order");
}

void alignDragonFighters(std::string_view bank, std::span<const int> ends, std::span<const uint8_t> bytes,
                         SpriteGroup& sprites, int firstStance, int stanceEnd)
{
    if (ends.size() != sprites.size()) return;
    auto place = [&](size_t id, const FootPivot& pivot) {
        if (id >= ends.size()) return;
        const int start = id ? ends[id-1] : 0, end = ends[id];
        if (start < 0 || end <= start || size_t(end) > bytes.size() ||
            SDL_crc32(0, bytes.data()+start, end-start) != pivot.source) return;
        // The indexed rasterizer subtracts a one-based anchor. Its HD path
        // uses the independent pack coordinates and the unmodified CRC.
        sprites[id].anchorX = pivot.x + 1;
        sprites[id].anchorY = pivot.y + 1;
    };
    for (const auto& set : banks)
    {
        if (bank == set.name && ends.size() == set.frames.size())
        {
            for (size_t i = 0; i < set.frames.size(); ++i)
                place(i, set.frames[i]);
        }
        else if (bank == "battle" && firstStance >= 0)
        {
            // WMP entries here are exact copies of the four opening poses.
            const auto base = size_t(firstStance) + 4 * set.head;
            if (stanceEnd < 0 || base + 4 > size_t(stanceEnd)) continue;
            for (size_t face = 0; face < 4; ++face)
                place(base + face, set.frames[face * (set.frames.size()/4)]);
        }
    }
}
} // namespace kysppc::mods

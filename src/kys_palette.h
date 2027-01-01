#pragma once
#include <kys/map_effects/colors.hpp>

namespace kysppc
{
using kys::map_effects::DosColor;
using kys::map_effects::DosPalette;
using kys::map_effects::paletteColorCount;

class PaletteAnimation
{
public:
    static constexpr int frameMs = 200;
    static constexpr int minutesPerDay = 24 * 60;

    void reset(const DosPalette& colors) { original_ = lit_ = current_ = colors; }

    void write(int offset, uint16_t word);
    void advance(uint64_t ticks, bool nightEffect);

    // Portraits and the overview use daylight without the animated color bands.
    const DosPalette& lit() const { return lit_; }

    const DosPalette& current() const { return current_; }

    double minutes = 0;

private:
    DosPalette original_{ }, lit_{ }, current_{ };
};
}    // namespace kysppc

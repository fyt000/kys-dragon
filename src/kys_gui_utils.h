#pragma once
#include <cstdint>
#include <string_view>

namespace kysppc
{
struct ItemEffectDescriptor;

uint32_t itemEffectColor(const ItemEffectDescriptor& effect, int delta);
int drawLength(std::string_view text);
bool inRegion(int x1, int y1, int x, int y, int w, int h);

}    // namespace kysppc

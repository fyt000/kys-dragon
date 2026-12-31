#include "kys_gui_utils.h"
#include "kys_gui_style.h"
#include "kys_item_fields.h"
#include "kys_text.h"

namespace kysppc
{
uint32_t itemEffectColor(const ItemEffectDescriptor& effect, int delta)
{
    if (effect.kind == ItemEffectKind::MPType) return ui::balanced;
    // Less injury or poison is a benefit, even though the number falls.
    if (effect.role == &TRole::Poison || effect.role == &TRole::Hurt) return ui::change(-delta);
    return ui::change(delta);
}

int drawLength(std::string_view text)
{
    int cells = 0;
    for (size_t i = 0; i < text.size();)
    {
        const int bytes = utf8follow(text[i]);
        cells += bytes >= 3 ? 2 : 1;
        i += bytes;
    }
    return cells;
}

bool inRegion(int x1, int y1, int x, int y, int w, int h) { return x1 >= x && x1 < x + w && y1 >= y && y1 < y + h; }

}    // namespace kysppc

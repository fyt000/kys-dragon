#pragma once

#include "kys_state.h"
#include "kys_script_battle.h"
#include "kys_script_campaign.h"
#include <algorithm>
#include <cstring>
#include <span>
#include <stdexcept>
#include <string_view>

namespace kysppc
{
// Borrowed access to the original word storage and byte-oriented Big5 strings.
// Offsets supplied by scripts are byte offsets into packed records.
class ScriptMemoryView
{
public:
    ScriptMemoryView(ScriptData& scripts, Campaign& campaign, BattleSystem& battle) :
        scripts_(scripts), battle_(battle), campaign_(campaign)
    {
    }

    static int destination(int index)
    {
        if (unsigned(index) >= scriptWord::capacity) throw std::runtime_error("Script variable is out of bounds");
        return index;
    }

    int16_t& word(int index) const { return scripts_.x50[destination(index)]; }

    std::span<char> bytes(int index) const
    {
        auto* begin = reinterpret_cast<char*>(&word(index));
        return { begin, (scriptWord::capacity - index) * sizeof(int16_t) };
    }

    std::string_view string(int index) const
    {
        auto buffer = bytes(index);
        const auto end = std::ranges::find(buffer, '\0');
        if (end == buffer.end()) throw std::runtime_error("Unterminated script string");
        return { buffer.data(), size_t(end - buffer.begin()) };
    }

    // The original drawing and confirmation commands leave NUL bytes in
    // place of every separator, including consecutive and trailing ones.
    void splitLines(int index, auto emit) const
    {
        char* line = bytes(index).data();
        char* const end = line + string(index).size();
        for (char* p = line; p < end; ++p)
            if (*p == '*')
            {
                *p = '\0';
                emit(line);
                line = p + 1;
            }
        emit(line);
    }

    void writeString(int index, std::string_view text) const
    {
        auto buffer = bytes(index);
        if (text.size() >= buffer.size()) throw std::runtime_error("String exceeds script memory");
        if (!text.empty()) std::memmove(buffer.data(), text.data(), text.size());
        buffer[text.size()] = '\0';
    }

    void clear() const { std::ranges::fill(scripts_.x50, 0); }

    int16_t* recordWord(ScriptRecord kind, int record, int byteOffset) const
    {
        switch (kind)
        {
        case ScriptRecord::Role: return &field(campaign_.role(record).Data, byteOffset);
        case ScriptRecord::Item: return &field(campaign_.item(record).Data, byteOffset);
        case ScriptRecord::Scene: return &field(campaign_.scene(record).Data, byteOffset);
        case ScriptRecord::Magic: return &field(campaign_.magic(record).Data, byteOffset);
        case ScriptRecord::Shop: return &field(campaign_.shop(record).Data, byteOffset);
        }
        return nullptr;
    }

    int16_t& battleWord(int record, int byteOffset) const { return field(battle_.actor(record).Data, byteOffset); }

    std::span<char> recordName(ScriptRecord kind, int record) const
    {
        switch (kind)
        {
        case ScriptRecord::Role: return campaign_.role(record).Name;
        case ScriptRecord::Item: return campaign_.item(record).Name;
        case ScriptRecord::Scene: return campaign_.scene(record).Name;
        case ScriptRecord::Magic: return campaign_.magic(record).Name;
        default: return { };
        }
    }

    // Each DOS inventory slot contains two adjacent signed words. Either
    // byte of a word addresses the same field.
    int16_t& inventoryWord(int byteOffset) const
    {
        static_assert(sizeof(TItemList) == 4);
        const auto index = size_t(byteOffset) / sizeof(TItemList);
        if (index >= campaign_.inventory().size()) throw std::runtime_error("Invalid inventory byte offset");
        auto& stack = campaign_.inventory()[index];
        return byteOffset % sizeof(TItemList) < sizeof(stack.Number) ? stack.Number : stack.Amount;
    }

private:
    static int16_t& field(auto& words, int byteOffset)
    {
        if (byteOffset < 0 || size_t(byteOffset) >= sizeof(words)) throw std::runtime_error("Invalid record offset");
        return words[byteOffset / sizeof(int16_t)];
    }

    ScriptData& scripts_;
    ScriptBattleAccess battle_;
    ScriptCampaignAccess campaign_;
};

namespace scriptAddress
{
inline constexpr int inventory = 0x18FE2C, inventoryEnd = inventory + dosInventorySlots * sizeof(TItemList),
                     palette = 0x051C83;
inline constexpr int sceneX = 0x1D295A, sceneY = 0x1D295C, scene = 0x1D295E;
inline constexpr int worldX = 0x1C0B88, worldY = 0x1C0B8C, clock = 0x1C0B90;
inline constexpr int alwaysOne = 0x05B53A, facing = 0x0544F2, scriptWord = 0x1E6ED6;
inline constexpr int aimX = 0x556DA, aimY = 0x556DC, battleField = 0x1E4A04,
                     battleFieldEnd = battleField + sizeof(scene::Grid);
}
}

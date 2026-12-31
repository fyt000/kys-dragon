#include "kys_campaign_data.h"
#include "kys_chinese_conversion.h"
#include "kys_rule_view.h"
#include "kys_content.h"
#include "kys_text.h"
#include "PotConv.h"
#include "SimpleCC.h"
#include <cstring>
#include <string_view>

namespace kysppc
{

std::string cp950toutf8(const char* str, int len)
{
    if (!str) { return ""; }
    int slen = (len < 0) ? (int)strlen(str) : len;
    if (len >= 0)
    {
        const char* end = static_cast<const char*>(memchr(str, '\0', slen));
        if (end) { slen = static_cast<int>(end - str); }
    }
    if (slen == 0) { return ""; }
    return PotConv::cp950toutf8(std::string(str, slen));
}

std::string roleDisplayName(RuleView game, int id, const TRole& role)
{
    // Compare the actual record each time. Scripts, saves and historical battle
    // snapshots can all have different bytes at the same R index.
    for (const auto& entry : game.content.roleNameOverrides)
        if (entry.id == id && entry.packed == std::string_view(role.Name, sizeof(role.Name))) return entry.display;
    return cp950toutf8(role.Name, sizeof(role.Name));
}

std::string roleDisplayName(RuleView game, int id)
{
    if (id < 0 || id >= game.campaign.roleCount) return { };
    return roleDisplayName(game, id, game.campaign.roles[id]);
}

std::string utf8tocp950(const std::string& str)
{
    if (str.empty()) { return ""; }
    return PotConv::conv(str, "utf-8", "cp950");
}

ChineseConversion::ChineseConversion(const GameContent& content, Target target) : content_(content), target_(target) { }

ChineseConversion::~ChineseConversion() = default;

std::string ChineseConversion::convert(const std::string& text)
{
    if (!dictionary_)
    {
        const std::string prefix = target_ == Target::Traditional ? "cc/ST" : "cc/TS";
        auto dictionary = std::make_unique<SimpleCC>();
        dictionary->init(
            { content_.resourcePath(prefix + "Characters.txt"), content_.resourcePath(prefix + "Phrases.txt") });
        dictionary_ = std::move(dictionary);
    }
    return dictionary_->conv(text);
}

int utf8follow(char c1)
{
    uint8_t c = (uint8_t)c1;
    if (c < 0x80) { return 1; }
    if (c < 0xC0) { return 1; }
    if (c < 0xE0) { return 2; }
    if (c < 0xF0) { return 3; }
    return 4;
}

}    // namespace kysppc

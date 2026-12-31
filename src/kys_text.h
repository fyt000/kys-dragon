#pragma once

#include <string>

namespace kysppc
{
struct RuleView;
struct TRole;

std::string cp950toutf8(const char* str, int len = -1);
std::string utf8tocp950(const std::string& str);
std::string roleDisplayName(RuleView game, int id, const TRole& role);
std::string roleDisplayName(RuleView game, int id);

int utf8follow(char c);

}    // namespace kysppc

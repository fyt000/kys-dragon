#pragma once
#include <memory>
#include <string>

class SimpleCC;

namespace kysppc
{
struct GameContent;

// Each owner uses one output script and loads its dictionary on first use.
class ChineseConversion
{
public:
    enum class Target
    {
        Traditional,
        Simplified
    };

    ChineseConversion(const GameContent& content, Target target);
    ~ChineseConversion();
    std::string convert(const std::string& text);

private:
    const GameContent& content_;
    Target target_;
    std::unique_ptr<SimpleCC> dictionary_;
};

}    // namespace kysppc

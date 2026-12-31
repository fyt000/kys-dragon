#include "kys_backend.h"
#include "kys_content.h"
#include "kys_view.h"
#include "mods/dragon_guide.h"
#include "test_support.h"
#include <catch2/matchers/catch_matchers_string.hpp>

#include <array>
#include <filesystem>
#include <fstream>
#include <memory>

namespace
{
using namespace kysppc;
using mods::DragonGuide;
using Catch::Matchers::ContainsSubstring;

TEST_CASE("Guide notes validate rule combinations and catalog bounds", "[guide]")
{
    dragon_test::Scratch scratch;
    const auto directory = scratch.dir / "save";
    std::filesystem::create_directory(directory);
    // One role, items 0..14, two scenes, and sixteen empty scripts.
    constexpr std::array<int32_t, 6> index{ 40, 222, 3072, 3176, 3176, 3176 };
    std::array<scene::EventTable, 2> events{ };
    std::ofstream(directory / "ranger.idx", std::ios::binary)
        .write(reinterpret_cast<const char*>(index.data()), sizeof(index));
    std::ofstream(directory / "alldef.grp", std::ios::binary)
        .write(reinterpret_cast<const char*>(events.data()), sizeof(events));
    auto content = std::make_unique<GameContent>();
    content->appPath = scratch.dir.generic_string() + "/";
    content->novelBook = 1;
    content->maxItemAmount = 1;
    content->scriptOffsets.resize(16);
    Game game(std::move(content));
    const auto path = scratch.dir / "guide.json";
    auto read = [&](const char* json)
    {
        std::ofstream(path) << json;
        return DragonGuide(game.view(), path.string());
    };

    // Ensure the fixture itself loads, and distinguish parse errors from invalid rules.
    REQUIRE_NOTHROW(read(R"([{"book":1,"talk":15,"text":"hint"},{"book":14,"page":"route","steps":["go"]}])"));
    REQUIRE_THROWS_WITH(read(R"([{"book":1,"takl":15,"text":"typo"}])"), ContainsSubstring("Cannot load guide"));
    for (const char* invalid : { R"([{"book":1,"talk":16,"text":"id"}])",
             R"([{"book":1,"talk":15,"step":5,"text":"ambiguous"}])", R"([{"book":0,"after":true,"text":"no book"}])",
             R"([{"book":1,"page":"route","talk":15,"steps":["conditional page"]}])",
             R"([{"book":1,"page":"route","passable":[{"scene":1,"x":1,"y":1}],"steps":["hidden"]}])",
             R"([{"book":0,"text":"bounds","passable":[{"scene":1,"x":64,"y":1}]}])",
             R"([{"book":0,"text":"missing coordinate","passable":[{"scene":1,"y":1}]}])",
             R"([{"book":0,"text":"bounds","picture":{"scene":1,"slot":200,"id":1}}])",
             R"([{"book":1,"side":true,"text":"misplaced tip"}])",
             R"([{"book":1,"page":"route","after":true,"steps":["after page"]}])",
             R"([{"book":1,"page":"route","steps":[""]}])", R"([{"book":1,"text":"hint","steps":["no page"]}])",
             R"([{"book":1,"also":15,"unless":15,"text":"impossible"}])",
             R"([{"book":1,"unless":15,"talk":15,"text":"impossible"}])",
             R"([{"book":1,"heldBooks":15,"text":"count"}])" })
    {
        CAPTURE(invalid);
        CHECK_THROWS_WITH(read(invalid), ContainsSubstring("Invalid guide rule 1"));
    }
}
}    // namespace

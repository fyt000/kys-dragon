#include "kys_campaign_data.h"
#include "kys_content.h"
#include "kys_content_io.h"
#include "kys_event.h"
#include "kys_presentation_events.h"
#include "mods/dragon_portraits.h"
#include "mods/mod.h"
#include "test_support.h"
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>
#include <tuple>

namespace
{
using namespace kysppc;
namespace fs = std::filesystem;

TEST_CASE("Portrait overrides match guarded role records", "[portraits]")
{
    auto content = std::make_unique<GameContent>();
    mods::setDragonPortraitDefaults(*content);
    UNSCOPED_INFO("Unexpected role override coverage");
    REQUIRE(content->rolePortraitOverrides.size() == 87);
    TRole role{ };
    role.HeadNum = 93;
    role.ListNum = 290;
    const auto names = mods::dragonRoleNameOverrides();
    const auto& signature = names.front();
    UNSCOPED_INFO("Need the R502 fixture");
    REQUIRE((signature.id == 502 && signature.packed.size() == sizeof(role.Name)));
    std::memcpy(role.Name, signature.packed.data(), sizeof(role.Name));
    const TRole snapshot = role;
    UNSCOPED_INFO("Use R index and packed name, including damaged bytes");
    REQUIRE(content->portraitVariant(502, role) == "ninja");
    UNSCOPED_INFO("No lookup by head, name alone or ListNum");
    REQUIRE((content->portraitVariant(93, role).empty() && content->portraitVariant(501, role).empty()
        && content->portraitVariant(290, role).empty()));
    UNSCOPED_INFO("No portrait edits to the packed record");
    REQUIRE((std::memcmp(&snapshot, &role, sizeof(role)) == 0));
    for (auto& byte : role.Name)
    {
        byte ^= 1;
        UNSCOPED_INFO("Check every byte including the field padding");
        REQUIRE(content->portraitVariant(502, role).empty());
        byte ^= 1;
    }
    role.HeadNum = 92;
    UNSCOPED_INFO("Use the historical role during playback, independent of the live head");
    REQUIRE((content->portraitVariant(502, role).empty() && content->portraitVariant(502, snapshot) == "ninja"));

    dragon_test::Scratch scratch;
    const auto path = scratch.dir / "faces.ini";

    auto load = [&](const std::string& settings)
    {
        std::ofstream(path) << "[dragon_role_portraits]\n" << settings << "\n";
        mods::loadDefinition(*content, path.string());
    };
    load("R502=blue_ninja-2\nR93=ninja\ndialogue=original");
    UNSCOPED_INFO("Accept a key only for an existing guard");
    REQUIRE((content->portraitVariant(502, snapshot) == "blue_ninja-2" && content->portraitVariant(93, snapshot).empty()
        && !content->dialoguePortraits));
    load("R502=original");
    UNSCOPED_INFO("Opt out one row");
    REQUIRE((content->portraitVariant(502, snapshot).empty() && content->dialoguePortraits));
    for (auto invalid : { "R502=../93", "R502=Ninja", "R502=blue ninja", "dialogue=on",
             "R502=1234567890123456789012345678901234567890123456789" })
    {
        bool rejected = false;
        try
        {
            load(invalid);
        } catch (const std::runtime_error& e)
        {
            rejected = std::string_view(e.what()).find("[dragon_role_portraits]") != std::string_view::npos;
        }
        UNSCOPED_INFO("Refuse an invalid portrait setting");
        REQUIRE(rejected);
    }
    load("dialogue=auto");
    UNSCOPED_INFO("Reload restores the built-in default");
    REQUIRE(content->portraitVariant(502, snapshot) == "ninja");
}

// Check against the real files when available, without loading or saving a campaign.
void originalArchives(const fs::path& root)
{
    auto campaign = std::make_unique<CampaignData>();
    auto content = std::make_unique<GameContent>();
    const RuleView view{ *campaign, *content };
    mods::setDragonPortraitDefaults(*content);
    const auto offsets = readBinaryVector<int>((root / "save/ranger.idx").string());
    const auto r = readBinaryVector<uint8_t>((root / "save/ranger.grp").string());
    constexpr int count = 589;
    UNSCOPED_INFO("Expected the Dragon 1.2 R table");
    REQUIRE((offsets.size() >= 2 && offsets[0] >= 0 && size_t(offsets[1]) <= r.size()
        && offsets[1] - offsets[0] == count * sizeof(TRole)));
    campaign->roleCount = count;
    std::memcpy(campaign->roles, r.data() + offsets[0], count * sizeof(TRole));
    for (int i = 0; i < count; ++i)
    {
        auto& role = campaign->roles[i];
        const bool expected = i == 111 || (i >= 441 && i <= 515) || (i >= 578 && i <= 588);
        const auto key = content->portraitVariant(i, role);
        UNSCOPED_INFO("Guard disagrees with the Dragon R table");
        REQUIRE(!key.empty() == expected);
        if (497 <= i && i <= 515)
        {
            UNSCOPED_INFO("Ninja identity");
            REQUIRE((key == "ninja" && role.HeadNum == 93));
        }
        if (!expected) continue;
        role.Name[9] ^= 1;
        UNSCOPED_INFO("Changed role retained a portrait");
        REQUIRE(content->portraitVariant(i, role).empty());
        role.Name[9] ^= 1;
    }
    UNSCOPED_INFO("Need the Dragon dialogue");
    REQUIRE(loadIdxGrp((root / "resource/talk.idx").string(), (root / "resource/talk.grp").string(),
                content->talkOffsets, content->talkBytes)
        > 0);
    const auto offsetsK = readBinaryVector<int>((root / "resource/kdef.idx").string());
    const auto script = readBinaryVector<int16_t>((root / "resource/kdef.grp").string());
    std::set<std::tuple<int, int, int>> lines;
    for (int sid = 0; sid < int(offsetsK.size()); ++sid)
    {
        const auto end = offsetsK[sid] / 2;
        UNSCOPED_INFO("Invalid script boundary");
        REQUIRE((end >= 0 && size_t(end) <= script.size()));
        for (int pc = sid ? offsetsK[sid - 1] / 2 : 0; pc < end;)
        {
            const int op = script[pc];
            const int width = event::width(op);
            if (op < 0 || !width || pc + width > end) break;
            if (op == event::Dialogue)
            {
                DialogueEvent cue{ "", script[pc + 2], script[pc + 3], sid, script[pc + 1] };
                const auto choice = mods::dragonSpeakerPortrait(view, cue);
                if (!choice.empty())
                {
                    lines.emplace(sid, cue.talk, cue.head);
                    auto edited = cue;
                    edited.script = 9999;
                    UNSCOPED_INFO("Different script");
                    REQUIRE(mods::dragonSpeakerPortrait(view, edited).empty());
                    edited = cue;
                    edited.talk = -1;
                    UNSCOPED_INFO("No original talk reference");
                    REQUIRE(mods::dragonSpeakerPortrait(view, edited).empty());
                    edited = cue;
                    ++edited.head;
                    UNSCOPED_INFO("Different head");
                    REQUIRE(mods::dragonSpeakerPortrait(view, edited).empty());
                    auto& byte = content->talkBytes.at(content->talkOffsets.at(cue.talk) - 1);
                    byte ^= 1;
                    UNSCOPED_INFO("Rewritten dialogue");
                    REQUIRE(mods::dragonSpeakerPortrait(view, cue).empty());
                    byte ^= 1;
                    content->dialoguePortraits = false;
                    UNSCOPED_INFO("Dialogue opt-out");
                    REQUIRE(mods::dragonSpeakerPortrait(view, cue).empty());
                    content->dialoguePortraits = true;
                }
            }
            pc += width;
        }
    }
    UNSCOPED_INFO("Unexpected speaker guard coverage");
    REQUIRE(lines.size() == 52);
    auto speaker = [&](int sid, int talk, int head)
    {
        return mods::dragonSpeakerPortrait(view, DialogueEvent{ "", head, 0, sid, talk });
    };
    UNSCOPED_INFO("Distinct speakers share a literal portrait");
    REQUIRE((speaker(331, 1231, 201) == "jinlong-coach" && speaker(332, 1232, 201) == "jinlong-579"
        && speaker(333, 1233, 201) == "jinlong-578" && speaker(879, 3431, 201) == "village-speaker"
        && speaker(841, 3349, 201).empty()));
    UNSCOPED_INFO("Group identity");
    REQUIRE(speaker(232, 572, 208) == "soldier");
    campaign->roles[446].Name[9] ^= 1;
    UNSCOPED_INFO("Do not choose a group portrait for a changed member");
    REQUIRE(speaker(232, 572, 208).empty());
    campaign->roles[446].Name[9] ^= 1;
    content->rolePortraitOverrides.at(446).variant = "different";
    UNSCOPED_INFO("Group variants must agree");
    REQUIRE(speaker(232, 572, 208).empty());
    campaign->roleCount = 450;
    UNSCOPED_INFO("No missing role access");
    REQUIRE(speaker(332, 1232, 201).empty());
    UNSCOPED_INFO("Rendering left all packed role bytes unchanged");
    REQUIRE(std::memcmp(campaign->roles, r.data() + offsets[0], count * sizeof(TRole)) == 0);
}
}

TEST_CASE("Original archives select only registered Dragon speakers", "[.][portraits][integration]")
{
    const auto* root = dragon_test::gameDirectory();
    dragon_test::requireGame(root);
    originalArchives(root);
}

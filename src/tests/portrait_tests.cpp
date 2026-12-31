#include "kys_campaign_data.h"
#include "kys_content.h"
#include "kys_content_io.h"
#include "kys_script.h"
#include "mods/dragon_portraits.h"
#include "mods/mod.h"
#include <SDL3/SDL.h>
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

void check(bool ok, const char* message)
{
    if (!ok) throw std::runtime_error(message);
}

void roleGuards()
{
    auto content = std::make_unique<GameContent>();
    mods::setDragonPortraitDefaults(*content);
    check(content->rolePortraitOverrides.size() == 87, "Unexpected role override coverage");
    TRole role{ };
    role.HeadNum = 93;
    role.ListNum = 290;
    const auto names = mods::dragonRoleNameOverrides();
    const auto& signature = names.front();
    check(signature.id == 502 && signature.packed.size() == sizeof(role.Name), "Need the R502 fixture");
    std::memcpy(role.Name, signature.packed.data(), sizeof(role.Name));
    const TRole snapshot = role;
    check(content->portraitVariant(502, role) == "ninja", "Use R index and packed name, including damaged bytes");
    check(content->portraitVariant(93, role).empty() && content->portraitVariant(501, role).empty()
            && content->portraitVariant(290, role).empty(),
        "No lookup by head, name alone or ListNum");
    check(std::memcmp(&snapshot, &role, sizeof(role)) == 0, "No portrait edits to the packed record");
    for (auto& byte : role.Name)
    {
        byte ^= 1;
        check(content->portraitVariant(502, role).empty(), "Check every byte including the field padding");
        byte ^= 1;
    }
    role.HeadNum = 92;
    check(content->portraitVariant(502, role).empty() && content->portraitVariant(502, snapshot) == "ninja",
        "Use the historical role during playback, independent of the live head");

    const auto path = fs::temp_directory_path() / ("kys-faces-" + std::to_string(SDL_GetPerformanceCounter()) + ".ini");

    struct Fixture
    {
        fs::path file;

        ~Fixture()
        {
            std::error_code ec;
            fs::remove(file, ec);
        }
    } fixture{ path };

    auto load = [&](const std::string& settings)
    {
        std::ofstream(path) << "[dragon_role_portraits]\n" << settings << "\n";
        mods::loadDefinition(*content, path.string());
    };
    load("R502=blue_ninja-2\nR93=ninja\ndialogue=original");
    check(content->portraitVariant(502, snapshot) == "blue_ninja-2" && content->portraitVariant(93, snapshot).empty()
            && !content->dialoguePortraits,
        "Accept a key only for an existing guard");
    load("R502=original");
    check(content->portraitVariant(502, snapshot).empty() && content->dialoguePortraits, "Opt out one row");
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
        check(rejected, "Refuse an invalid portrait setting");
    }
    load("dialogue=auto");
    check(content->portraitVariant(502, snapshot) == "ninja", "Reload restores the built-in default");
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
    check(offsets.size() >= 2 && offsets[0] >= 0 && size_t(offsets[1]) <= r.size()
            && offsets[1] - offsets[0] == count * sizeof(TRole),
        "Expected the Dragon 1.2 R table");
    campaign->roleCount = count;
    std::memcpy(campaign->roles, r.data() + offsets[0], count * sizeof(TRole));
    for (int i = 0; i < count; ++i)
    {
        auto& role = campaign->roles[i];
        const bool expected = i == 111 || (i >= 441 && i <= 515) || (i >= 578 && i <= 588);
        const auto key = content->portraitVariant(i, role);
        check(!key.empty() == expected, "Guard disagrees with the Dragon R table");
        if (497 <= i && i <= 515) check(key == "ninja" && role.HeadNum == 93, "Ninja identity");
        if (!expected) continue;
        role.Name[9] ^= 1;
        check(content->portraitVariant(i, role).empty(), "Changed role retained a portrait");
        role.Name[9] ^= 1;
    }
    check(loadIdxGrp((root / "resource/talk.idx").string(), (root / "resource/talk.grp").string(), content->talkOffsets,
              content->talkBytes)
            > 0,
        "Need the Dragon dialogue");
    const auto offsetsK = readBinaryVector<int>((root / "resource/kdef.idx").string());
    const auto script = readBinaryVector<int16_t>((root / "resource/kdef.grp").string());
    std::set<std::tuple<int, int, int>> lines;
    for (int sid = 0; sid < int(offsetsK.size()); ++sid)
    {
        const auto end = offsetsK[sid] / 2;
        check(end >= 0 && size_t(end) <= script.size(), "Invalid script boundary");
        for (int pc = sid ? offsetsK[sid - 1] / 2 : 0; pc < end;)
        {
            const int op = script[pc];
            if (size_t(op) >= eventWidths.size() || pc + eventWidths[op] > end) break;
            if (op == 1)
            {
                DialogueEvent cue{ "", script[pc + 2], script[pc + 3], sid, script[pc + 1] };
                const auto choice = mods::dragonSpeakerPortrait(view, cue);
                if (!choice.empty())
                {
                    lines.emplace(sid, cue.talk, cue.head);
                    auto edited = cue;
                    edited.script = 9999;
                    check(mods::dragonSpeakerPortrait(view, edited).empty(), "Different script");
                    edited = cue;
                    edited.talk = -1;
                    check(mods::dragonSpeakerPortrait(view, edited).empty(), "No original talk reference");
                    edited = cue;
                    ++edited.head;
                    check(mods::dragonSpeakerPortrait(view, edited).empty(), "Different head");
                    auto& byte = content->talkBytes.at(content->talkOffsets.at(cue.talk) - 1);
                    byte ^= 1;
                    check(mods::dragonSpeakerPortrait(view, cue).empty(), "Rewritten dialogue");
                    byte ^= 1;
                    content->dialoguePortraits = false;
                    check(mods::dragonSpeakerPortrait(view, cue).empty(), "Dialogue opt-out");
                    content->dialoguePortraits = true;
                }
            }
            pc += eventWidths[op];
        }
    }
    check(lines.size() == 52, "Unexpected speaker guard coverage");
    auto speaker = [&](int sid, int talk, int head)
    {
        return mods::dragonSpeakerPortrait(view, DialogueEvent{ "", head, 0, sid, talk });
    };
    check(speaker(331, 1231, 201) == "jinlong-coach" && speaker(332, 1232, 201) == "jinlong-579"
            && speaker(333, 1233, 201) == "jinlong-578" && speaker(879, 3431, 201) == "village-speaker"
            && speaker(841, 3349, 201).empty(),
        "Distinct speakers share a literal portrait");
    check(speaker(232, 572, 208) == "soldier", "Group identity");
    campaign->roles[446].Name[9] ^= 1;
    check(speaker(232, 572, 208).empty(), "Do not choose a group portrait for a changed member");
    campaign->roles[446].Name[9] ^= 1;
    content->rolePortraitOverrides.at(446).variant = "different";
    check(speaker(232, 572, 208).empty(), "Group variants must agree");
    campaign->roleCount = 450;
    check(speaker(332, 1232, 201).empty(), "No missing role access");
    check(std::memcmp(campaign->roles, r.data() + offsets[0], count * sizeof(TRole)) == 0,
        "Rendering left all packed role bytes unchanged");
}
}

int main()
{
    try
    {
        roleGuards();
        if (const char* root = std::getenv("KYS_GAME"); root && *root) originalArchives(root);
        std::cout << "Portrait checks passed\n";
        return 0;
    } catch (const std::exception& e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}

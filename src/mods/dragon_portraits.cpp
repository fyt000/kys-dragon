#include "dragon_portraits.h"
#include "kys_campaign_data.h"
#include "kys_content.h"
#include "kys_presentation_events.h"
#include <SDL3/SDL.h>
#include <algorithm>

namespace kysppc::mods
{
namespace
{
// The same numbered picture can speak for multiple factions. Only use
// an alternate when the script, talk record, head and source bytes agree.
struct Speaker
{
    int script, talk, head;
    uint32_t source;
    int first, last;
    const char* portrait;
};

constexpr Speaker speakers[] = {
#include "dragon_speakers.inc"
};
}

std::vector<DialogueEvent> dragonPortraitCues()
{
    std::vector<DialogueEvent> cues;
    for (const auto& s : speakers) cues.push_back({ "", s.head, DialogueMode::TopLeft, s.script, s.talk });
    return cues;
}

std::string dragonSpeakerPortrait(RuleView view, const DialogueEvent& cue)
{
    const auto& data = view.content;
    if (!data.dialoguePortraits || cue.script < 0 || size_t(cue.talk) >= data.talkOffsets.size()) return { };
    const auto row = std::ranges::find_if(speakers,
        [&](const Speaker& s)
        {
            return cue.script == s.script && cue.talk == s.talk && cue.head == s.head;
        });
    if (row == std::end(speakers)) return { };
    const int start = cue.talk ? data.talkOffsets[cue.talk - 1] : 0;
    const int end = data.talkOffsets[cue.talk];
    if (start < 0 || end <= start || size_t(end) > data.talkBytes.size()
        || SDL_crc32(0, data.talkBytes.data() + start, end - start) != row->source)
        return { };
    if (row->first < 0) return row->portrait;    // A script-only speaker.
    if (row->last >= view.campaign.roleCount) return { };
    // A class with no explicit speaker must still agree on one face.
    std::string_view face;
    for (int i = row->first; i <= row->last; ++i)
    {
        const auto& role = view.campaign.roles[i];
        const auto key = data.portraitVariant(i, role);
        if (role.HeadNum != cue.head || key.empty() || (!face.empty() && key != face)) return { };
        face = key;
    }
    return std::string(face);
}
}    // namespace kysppc::mods

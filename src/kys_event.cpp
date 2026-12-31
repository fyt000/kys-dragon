#include "kys_event.h"
#include "kys_content.h"
#include "kys_text.h"
#include "kys_view.h"
#include <stdexcept>

namespace kysppc
{

// ---- 基本事件指令 ----

std::string readTalk(const GameContent& content, int talknum)
{
    const auto bytes = content.dialogueRecord(talknum);
    std::string text;
    text.reserve(bytes.size());
    for (uint8_t byte : bytes)
    {
        if (!byte || byte == 0xFF) break;
        text.push_back(char(byte ^ 0xFF));
    }
    return cp950toutf8(text.c_str());
}

bool eventShowsPicture(ScriptStateView state, int sceneId, int slot, int picture)
{
    if (sceneId == event::currentTarget) sceneId = state.exploration.currentScene;
    if (unsigned(sceneId) >= std::size(state.campaign.sceneEvents) || unsigned(slot) >= scene::eventSlots)
        throw std::runtime_error("Invalid scene event in picture check");
    const auto& record = state.campaign.sceneEvents[sceneId][slot];
    return record[scene::EventPicture] == picture || record[scene::EventFirstFrame] == picture
        || record[scene::EventLastFrame] == picture;
}

}    // namespace kysppc

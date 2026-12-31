#include "kys_script.h"
#include "kys_content.h"
#include "kys_event.h"
#include "kys_exploration.h"
#include "kys_random.h"
#include "kys_script_memory.h"
#include "kys_text.h"
#include "mods/mod.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <format>
#include <stdexcept>
#include <utility>

namespace kysppc
{
namespace
{
// Operation numbers inside the seven operands of DOS instruction 50.
enum class Extended : int16_t
{
    Store = 0,
    StoreIndexed = 1,
    LoadIndexed = 2,
    Arithmetic = 3,
    Compare = 4,
    Clear = 5,
    ReadDialogue = 8,
    Format = 9,
    Length = 10,
    Append = 11,
    Spaces = 12,
    WriteRecord = 16,
    ReadRecord = 17,
    WriteParty = 18,
    ReadParty = 19,
    ItemQuantity = 20,
    WriteEvent = 21,
    ReadEvent = 22,
    WriteTile = 23,
    ReadTile = 24,
    WriteAddress = 25,
    ReadAddress = 26,
    ReadName = 27,
    CurrentActor = 28,
    Aim = 29,
    ReadActor = 30,
    WriteActor = 31,
    Patch = 32,
    DrawString = 33,
    Rectangle = 34,
    Key = 35,
    Confirm = 36,
    Delay = 37,
    Random = 38,
    Menu = 39,
    MenuAlt = 40,
    Picture = 41,
    WorldPosition = 42,
    Call = 43,
    Animation = 44,
    Numbers = 45,
    Effect = 46,
    Debug = 48,
    EditName = 50,
    InputNumber = 51,
    HasMagic = 52
};

enum class Arithmetic : int16_t
{
    Add = 0,
    Subtract = 1,
    Multiply = 2,
    Divide = 3,
    Remainder = 4,
    DivideUnsignedDividend = 5
};

enum class Comparison : int16_t
{
    Less = 0,
    LessEqual = 1,
    Equal = 2,
    NotEqual = 3,
    GreaterEqual = 4,
    Greater = 5,
    Always = 6,
    Never = 7
};

constexpr uint32_t address(int low, int high) { return uint16_t(low) | (uint32_t(uint16_t(high)) << 16); }

void padWord(std::string& text)
{
    if (text.size() % sizeof(int16_t)) text += ' ';
}

void replaceAll(std::string& text, std::string_view find, std::string_view replacement)
{
    size_t pos = 0;
    while ((pos = text.find(find, pos)) != std::string::npos)
    {
        text.replace(pos, find.size(), replacement);
        pos += replacement.size();
    }
}
}

void ScriptMachine::executeExtended(std::span<const int16_t> args, int& next)
{
    static_assert(event::width(event::Extended) == 8);
    const auto code = static_cast<Extended>(args[0]);
    const int flags = args[1];
    const auto& state = view_.state;
    auto& continuation = data_.scriptContinuation;
    const ScriptCampaignAccess records(campaign_);
    ScriptMemoryView memory(data_, campaign_, battle_);
    // Each set flag makes the corresponding operand a variable index.
    // Some opcodes skip literal operands or share the same flag for a pair.
    auto value = [&](int index, int bit) -> int
    {
        return (flags & (1 << bit)) ? memory.word(args[index]) : args[index];
    };
    switch (code)
    {
    case Extended::Store: memory.word(args[1]) = args[2]; break;
    case Extended::StoreIndexed:
    case Extended::LoadIndexed:
    {
        auto& cell = memory.word(int16_t(args[3] + value(4, 0)));
        if (code == Extended::StoreIndexed)
            cell = value(5, 1);
        else
            memory.word(args[5]) = cell;
        // The byte flag masks the indexed cell even on reads.
        constexpr int byteAccess = 1;
        if (args[2] == byteAccess) cell = uint8_t(cell);
        break;
    }
    case Extended::Arithmetic:
    {
        auto& destination = memory.word(args[3]);
        const int left = memory.word(args[4]), right = value(5, 0);
        switch (static_cast<Arithmetic>(args[2]))
        {
        case Arithmetic::Add: destination = left + right; break;
        case Arithmetic::Subtract: destination = left - right; break;
        case Arithmetic::Multiply: destination = left * right; break;
        case Arithmetic::Divide:
            if (right) destination = left / right;
            break;
        case Arithmetic::Remainder:
            if (right) destination = left % right;
            break;
        case Arithmetic::DivideUnsignedDividend:
            if (right) destination = uint16_t(left) / right;
            break;
        }
        break;
    }
    case Extended::Compare:
    {
        auto& result = memory.word(scriptWord::result);
        result = 0;
        const int right = value(4, 0);
        bool pass = false;
        switch (static_cast<Comparison>(args[2]))
        {
        case Comparison::Less: pass = memory.word(args[3]) < right; break;
        case Comparison::LessEqual: pass = memory.word(args[3]) <= right; break;
        case Comparison::Equal: pass = memory.word(args[3]) == right; break;
        case Comparison::NotEqual: pass = memory.word(args[3]) != right; break;
        case Comparison::GreaterEqual: pass = memory.word(args[3]) >= right; break;
        case Comparison::Greater: pass = memory.word(args[3]) > right; break;
        case Comparison::Always: pass = true; break;
        case Comparison::Never: break;
        }
        result = pass ? 0 : 1;
        break;
    }
    case Extended::Clear: memory.clear(); break;
    case Extended::ReadDialogue:
    {
        const auto bytes = view_.content.dialogueRecord(value(2, 0));
        auto buffer = memory.bytes(args[3]);
        if (bytes.size() > buffer.size()) throw std::runtime_error("Dialogue exceeds script memory");
        // The last byte of a packed Big5 dialogue is reserved for NUL.
        for (size_t i = 0; i + 1 < bytes.size(); ++i) buffer[i] = char(bytes[i] ^ 0xff);
        buffer[bytes.empty() ? 0 : bytes.size() - 1] = 0;
        break;
    }
    case Extended::Format:
    {
        const auto format = memory.string(args[3]);
        constexpr int formatBufferBytes = 256;
        char buffer[formatBufferBytes]{ };
        std::snprintf(buffer, sizeof(buffer), format.data(), value(4, 0));
        memory.writeString(args[2], buffer);
        break;
    }
    case Extended::Length: memory.word(args[2]) = int16_t(memory.string(args[1]).size()); break;
    case Extended::Append:
    {
        std::string text(memory.string(args[2]));
        padWord(text);
        text += memory.string(args[3]);
        memory.writeString(args[1], text);
        break;
    }
    case Extended::Spaces: memory.writeString(args[2], std::string(std::max(0, value(3, 0) / 2 + 1), ' ')); break;
    case Extended::ReadRecord:
    case Extended::WriteRecord:
    {
        const int record = value(3, 0);
        if (record < 0) break;
        auto* field = memory.recordWord(static_cast<ScriptRecord>(args[2]), record, value(4, 1));
        if (!field) break;
        if (code == Extended::WriteRecord)
            *field = value(5, 2);
        else
            memory.word(args[5]) = *field;
        break;
    }
    case Extended::WriteParty:
    case Extended::ReadParty:
    {
        const int slot = value(2, 0);
        if (unsigned(slot) >= partyCapacity) throw std::runtime_error("Invalid party slot");
        if (code == Extended::WriteParty)
            records.party()[slot] = value(3, 1);
        else
            memory.word(args[3]) = records.party()[slot];
        break;
    }
    case Extended::ItemQuantity:
    {
        const auto& items = records.inventory();
        const auto found = std::ranges::find(items, value(2, 0), &TItemList::Number);
        memory.word(args[3]) = found == items.end() ? 0 : found->Amount;
        break;
    }
    case Extended::WriteEvent:
    case Extended::ReadEvent:
    {
        const int slot = value(3, 1), index = value(4, 2);
        if (unsigned(index) >= scene::EventFieldCount) throw std::runtime_error("Invalid event field");
        auto& field = records.sceneEvent(value(2, 0), slot)[index];
        if (code == Extended::WriteEvent)
            field = value(5, 3);
        else
            memory.word(args[5]) = field;
        break;
    }
    case Extended::WriteTile:
    case Extended::ReadTile:
    {
        const int layer = value(3, 1), y = value(4, 2), x = value(5, 3);
        auto& tile = records.sceneTile(value(2, 0), layer, x, y);
        if (code == Extended::WriteTile)
            tile = value(6, 4);
        else
            memory.word(args[6]) = tile;
        break;
    }
    case Extended::WriteAddress:
    {
        const auto base = address(args[3], args[4]);
        const int data = value(5, 0), offset = value(6, 1);
        switch (base + uint16_t(offset))
        {
        case scriptAddress::sceneX: exploration_.setScenePosition(data, state.exploration.sceneY); break;
        case scriptAddress::sceneY: exploration_.setScenePosition(state.exploration.sceneX, data); break;
        }
        switch (base)
        {
        case scriptAddress::inventory: memory.inventoryWord(offset) = data; break;
        case scriptAddress::palette: events_.emplace_back(PaletteWriteEvent{ offset, data }); break;
        case scriptAddress::scene: exploration_.setScene(data); break;
        }
        break;
    }
    case Extended::ReadAddress:
    {
        const auto source = address(args[3], args[4]) + uint16_t(value(6, 0));
        auto& destination = memory.word(args[5]);
        switch (source)
        {
        case scriptAddress::scene: destination = state.exploration.currentScene; break;
        case scriptAddress::sceneX: destination = state.exploration.sceneX; break;
        case scriptAddress::sceneY: destination = state.exploration.sceneY; break;
        case scriptAddress::worldX: destination = state.exploration.worldX; break;
        case scriptAddress::worldY: destination = state.exploration.worldY; break;
        case scriptAddress::alwaysOne: destination = 1; break;
        case scriptAddress::facing: destination = state.exploration.sceneFacing; break;
        case scriptAddress::scriptWord: destination = memory.word(scriptWord::scriptValue); break;
        case scriptAddress::aimX: destination = state.battle.battleAimX; break;
        case scriptAddress::aimY: destination = state.battle.battleAimY; break;
        case scriptAddress::clock: destination = external_.scriptClock(); break;
        }
        if (source >= scriptAddress::inventory && source < scriptAddress::inventoryEnd)
            destination = memory.inventoryWord(source - scriptAddress::inventory);
        if (source >= scriptAddress::battleField && source < scriptAddress::battleFieldEnd)
        {
            const int tile = (source - scriptAddress::battleField) / sizeof(int16_t);
            destination = state.battle.actorAt(tile % scene::side, tile / scene::side);
        }
        break;
    }
    case Extended::ReadName:
    {
        const int record = value(3, 0);
        if (record < 0) break;
        // Even item names are limited to a role name's width by this instruction.
        const auto name = memory.recordName(static_cast<ScriptRecord>(args[2]), record);
        const auto bytes = name.first(std::min(name.size(), sizeof(TRole::Name)));
        std::string text(bytes.begin(), std::ranges::find(bytes, '\0'));
        padWord(text);
        memory.writeString(args[4], text);
        break;
    }
    case Extended::CurrentActor: memory.word(args[1]) = memory.word(scriptWord::battleActor); break;
    case Extended::Aim:
    {
        const auto& battle = state.battle;
        if (args[5] != 0)
        {
            if (!scene::valid(battle.battleAimX, battle.battleAimY)) throw std::runtime_error("Invalid battle aim");
            memory.word(args[4]) = battle.actorAt(battle.battleAimX, battle.battleAimY);
            break;
        }
        const int actor = value(2, 0), range = value(3, 1);
        if (actor < 0 || actor >= battle.battleRoleCount || range < 0
            || !scene::valid(battle.battleCursorX, battle.battleCursorY))
            throw std::runtime_error("Invalid script aim request");
        continuation.decision = ScriptAimDecision{ continuation.nextDecision++, actor, range,
            memory.destination(args[4]), battle.battleCursorX, battle.battleCursorY };
        break;
    }
    case Extended::ReadActor: memory.word(args[4]) = memory.battleWord(value(2, 0), value(3, 1)); break;
    case Extended::WriteActor: memory.battleWord(value(2, 0), value(3, 1)) = value(4, 2); break;
    case Extended::Patch:
    {
        // Offset -1 branches by the variable itself. Other offsets patch
        // one signed word relative to the next instruction in this frame.
        const int offset = value(3, 0);
        const auto replacement = memory.word(args[2]);
        constexpr int relativeJump = -1;
        if (offset == relativeJump)
        {
            next += replacement;
            break;
        }
        auto& frame = continuation.frames.back();
        if (offset < 0 || size_t(next) + offset >= frame.words.size())
            throw std::runtime_error(
                std::format("Invalid event mutation target at script {} pc {}", frame.script, frame.pc));
        frame.words[next + offset] = replacement;
        break;
    }
    case Extended::DrawString:
    {
        const int x = value(3, 0), y = value(4, 1), colors = value(5, 2);
        int row = 0;
        memory.splitLines(args[2],
            [&](const char* text)
            {
                events_.emplace_back(ScriptTextEvent{
                    cp950toutf8(text), x - 2, y + 22 * row++ - 3, colors & 0xff, (colors & 0xff00) << 8 });
            });
        break;
    }
    case Extended::Rectangle:
        events_.emplace_back(ScriptRectangleEvent{ value(2, 0), value(3, 1), value(4, 2), value(5, 3) });
        break;
    case Extended::Key:
    {
        static constexpr std::pair<const char*, ScriptKey> keys[]{
            { "Enter", ScriptKey::Enter },
            { "Escape", ScriptKey::Escape },
            { "Left", ScriptKey::Left },
            { "Right", ScriptKey::Right },
            { "Up", ScriptKey::Up },
            { "Down", ScriptKey::Down },
            { "Y", ScriptKey::Yes },
            { "N", ScriptKey::No },
        };
        ScriptChoiceDecision decision{ .id = continuation.nextDecision++,
            .title = "Script key input",
            .effect = ScriptChoiceEffect::StoreKey,
            .destination = memory.destination(args[1]) };
        for (const auto& [label, key] : keys)
        {
            decision.options.emplace_back(label);
            decision.values.push_back(int(key));
        }
        continuation.decision = std::move(decision);
        break;
    }
    case Extended::Confirm:
    {
        std::string content;
        bool first = true;
        memory.splitLines(args[2],
            [&](const char* line)
            {
                if (!first) content += '\n';
                first = false;
                content += line;
            });
        events_.emplace_back(DialogueEvent{ cp950toutf8(content.c_str()) });
        continuation.decision = ScriptChoiceDecision{ continuation.nextDecision++, "Script yes/no", { "No", "Yes" },
            true, ScriptChoiceEffect::YesNoFlag, scriptWord::result };
        break;
    }
    case Extended::Delay: events_.emplace_back(DelayEvent{ value(2, 0) }); break;
    case Extended::Random:
    {
        const int range = value(2, 0);
        if (!range) throw std::runtime_error("Invalid script random range");
        memory.word(args[3]) = random_.next() % range;
        break;
    }
    case Extended::Menu:
    case Extended::MenuAlt:
    {
        const int count = value(2, 0);
        if (count < 1 || args[3] < 0 || args[3] + count > scriptWord::capacity)
            throw std::runtime_error("Invalid script menu size");
        std::vector<std::string> options;
        for (int i = 0; i < count; ++i) options.push_back(cp950toutf8(memory.string(memory.word(args[3] + i)).data()));
        continuation.decision = ScriptChoiceDecision{ continuation.nextDecision++, "menu", std::move(options), true,
            ScriptChoiceEffect::StoreIndex, memory.destination(args[4]) };
        break;
    }
    case Extended::Picture:
    {
        const auto kind = static_cast<ScriptPictureKind>(args[2]);
        const int picture = value(5, 2);
        const int id = kind == ScriptPictureKind::Map ? mapPicture::decode(picture) : picture;
        events_.emplace_back(ScriptPictureEvent{ kind, id, value(3, 0), value(4, 1),
            mods::active(view_).eventUsesWorldPictures(state.control.location, state.control.currentEvent) });
        break;
    }
    case Extended::WorldPosition: exploration_.setWorldPosition(value(3, 0), value(2, 0)); break;
    case Extended::Call:
    {
        // Resolve all operands before publishing any of them. A caller
        // may pass the previous call's argument slots in another order.
        const int child = value(2, 0);
        const int16_t params[]{ int16_t(value(3, 1)), int16_t(value(4, 2)), int16_t(value(5, 3)),
            int16_t(value(6, 4)) };
        std::ranges::copy(params, &memory.word(scriptWord::arguments));
        constexpr int dialogue = 201, changeItem = 202;
        if (mods::active(view_).eventRequestsNumber(child))
            continuation.decision = ScriptNumberDecision{
                .id = continuation.nextDecision++, .destination = scriptWord::numberInput, .clearResultFlag = true
            };
        else if (child == changeItem)
        {
            if (params[2] == 0)
                giveItem(params[0], params[1]);
            else
                campaign_.changeItemQuantity(params[0], params[1]);
        }
        else if (child == dialogue)
            showExtendedDialogue(params[0], params[1], params[2], params[3]);
        else
            transfer_.invocation = ScriptInvocation{ child };
        break;
    }
    case Extended::Animation:
    {
        const int actor = value(2, 0);
        battle_.prepareBattleActionAnimation(actor, value(3, 1));
        battle_.emitBattleEffect(actor, value(4, 2));
        break;
    }
    case Extended::Numbers: battle_.emitBattleNumbers(static_cast<BattleNumberKind>(value(2, 0))); break;
    case Extended::Effect:
    {
        const int x = value(2, 0), y = value(3, 1);
        ScriptBattleAccess(battle_).markRectangle(x, y, x + value(4, 2) - 1, y + value(5, 3) - 1, value(6, 4));
        break;
    }
    case Extended::Debug:
    {
        std::string text;
        for (int i = args[1]; i < args[1] + args[2]; ++i) text += std::format("x{}={}\n", i, memory.word(i));
        events_.emplace_back(DialogueEvent{ std::move(text) });
        break;
    }
    case Extended::EditName:
    {
        const int kind = value(2, 0), record = value(3, 1);
        const auto& campaign = state.campaign;
        const std::pair<ScriptRecord, int> types[]{ { ScriptRecord::Role, campaign.roleCount },
            { ScriptRecord::Item, campaign.itemCount }, { ScriptRecord::Magic, campaign.magicCount },
            { ScriptRecord::Scene, campaign.sceneAmount } };
        if (size_t(kind) >= std::size(types)) break;
        const auto [type, count] = types[kind];
        if (record < 0 || record >= count) throw std::runtime_error("Invalid script name record");
        const auto name = memory.recordName(type, record);
        const int maximum = value(5, 3);
        if (maximum < 0 || size_t(maximum) > name.size()) throw std::runtime_error("Invalid script name length");
        continuation.decision = ScriptTextDecision{ continuation.nextDecision++, "請輸入名字：",
            cp950toutf8(name.data(), int(name.size())), type, record, maximum };
        break;
    }
    case Extended::InputNumber:
        continuation.decision
            = ScriptNumberDecision{ .id = continuation.nextDecision++, .destination = memory.destination(args[1]) };
        break;
    case Extended::HasMagic:
    {
        const auto& role = records.role(value(2, 0));
        const int magic = value(3, 1), level = value(4, 2);
        auto& result = memory.word(scriptWord::result);
        result = 1;
        for (int i = 0; i < magicSlots; ++i)
            if (role.Magic[i] == magic && role.MagLevel[i] >= level)
            {
                result = 0;
                break;
            }
        break;
    }
    default: break;    // Unsupported extensions are no-ops in the DOS compatibility layer.
    }
}

ActionResult ScriptMachine::answer(const AnswerScriptText& reply)
{
    auto validation = validate(reply);
    if (!validation.accepted) return validation;
    const auto& decision = std::get<ScriptTextDecision>(data_.scriptContinuation.decision);
    if (!reply.cancel)
    {
        const auto text = utf8tocp950(reply.text);
        const auto count = std::min(size_t(decision.maximumBytes), text.size());
        const auto name = ScriptMemoryView(data_, campaign_, battle_).recordName(decision.recordKind, decision.record);
        std::memcpy(name.data(), text.data(), count);
        if (count < sizeof(TRole::Name)) name[count] = '\0';
    }
    finishInput();
    return { };
}

void ScriptMachine::showExtendedDialogue(int head, int talk, int nameId, int style)
{
    std::string text, name;
    if (talk >= 0)
        text = readTalk(view_.content, talk);
    else if (-talk < scriptWord::capacity)
        text = ScriptMemoryView(data_, campaign_, battle_).string(-talk);
    if (nameId > 0) name = readTalk(view_.content, nameId);
    constexpr int nameFromPortrait = -2;
    if (nameId == nameFromPortrait)
    {
        constexpr int firstPlayerPortrait = 412, lastPlayerPortrait = 429;
        const int portrait = head >= firstPlayerPortrait && head <= lastPlayerPortrait ? 0 : head;
        for (int role = 0; role < view_.state.campaign.roleCount; ++role)
            if (campaign_.view().roles[role].HeadNum == portrait || (role == 0 && portrait == 0))
            {
                name = roleDisplayName(view_, role);
                break;
            }
    }
    replaceAll(text, "&&", roleDisplayName(view_, 0));
    replaceAll(text, "$$", "");
    replaceAll(text, "%%", "");
    // The last two decimal digits encode placement. A nonzero tens digit
    // hides the portrait. All higher digits select the text color.
    constexpr int colorDivisor = 100, visibilityDivisor = 10;
    const int placement = style % colorDivisor;
    events_.emplace_back(
        ExtendedDialogueEvent{ std::move(text), std::move(name), head, placement / visibilityDivisor == 0,
            portraitOnRight(static_cast<DialogueMode>(placement)), style / colorDivisor });
}

}    // namespace kysppc

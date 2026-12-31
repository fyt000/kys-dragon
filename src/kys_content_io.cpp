#include "kys_content.h"
#include "kys_content_io.h"
#include "kys_rule_loading.h"
#include "filefunc.h"
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <format>
#include <iterator>
#include <stdexcept>

namespace kysppc
{
std::string GameContent::resourcePath(const std::string& name) const
{
    auto path = appPath + name;
    if (appPath != appPathCommon && !filefunc::fileExist(path)) return appPathCommon + name;
    return path;
}

std::string_view GameContent::portraitVariant(int id, const TRole& role) const
{
    // Read the supplied snapshot. The live campaign may have moved on.
    const auto it = rolePortraitOverrides.find(id);
    if (it == rolePortraitOverrides.end() || it->second.head != role.HeadNum
        || it->second.packed != std::string_view(role.Name, sizeof(role.Name)))
        return { };
    return it->second.variant;
}

namespace fs = std::filesystem;

namespace
{
std::span<const uint8_t> indexedBytes(
    std::span<const int> ends, std::span<const uint8_t> bytes, int id, const char* type)
{
    if (id < 0 || size_t(id) >= ends.size()) throw std::runtime_error(std::format("Invalid {} record: {}", type, id));
    const int begin = id ? ends[id - 1] : 0;
    const int end = ends[id];
    if (begin < 0 || end < begin || size_t(end) > bytes.size())
        throw std::runtime_error(std::format("Invalid {} byte range: {}", type, id));
    return bytes.subspan(begin, end - begin);
}
}

std::span<const uint8_t> GameContent::dialogueRecord(int id) const
{ return indexedBytes(talkOffsets, talkBytes, id, "dialogue"); }

std::vector<int16_t> GameContent::scriptWords(int id) const
{
    const auto bytes = indexedBytes(scriptOffsets, scriptBytes, id, "script");
    if (bytes.size() % sizeof(int16_t)) throw std::runtime_error("Invalid script byte range");
    // Opcode 50 can patch its own instructions, so each invocation needs a copy.
    std::vector<int16_t> words(bytes.size() / sizeof(int16_t));
    if (!bytes.empty()) std::memcpy(words.data(), bytes.data(), bytes.size());
    return words;
}

// The index counts bytes. Some records have a third plane which is not
// terrain. Never read through a short record into the following layout.
std::span<const int16_t> GameContent::battleLayout(int id) const
{
    if (id < 0 || size_t(id) > battleFieldOffsets.size()) return { };
    const std::span data{ battleFields };
    const size_t start = id ? battleFieldOffsets[id - 1] : 0;
    const size_t end = size_t(id) < battleFieldOffsets.size() ? battleFieldOffsets[id] : data.size_bytes();
    constexpr size_t words = battle::terrainPlanes * scene::cells;
    if (start > end || end > data.size_bytes() || end - start < words * sizeof(int16_t)) return { };
    if (start % sizeof(int16_t) || end % sizeof(int16_t)) return { };
    return data.subspan(start / sizeof(int16_t), words);
}

void readFileInto(std::span<std::byte> buffer, const std::string& filename)
{
    std::unique_ptr<FILE, decltype(&fclose)> file(fopen(filename.c_str(), "rb"), &fclose);
    if (file) { fread(buffer.data(), 1, buffer.size(), file.get()); }
}

int loadIdxGrp(
    const std::string& stridx, const std::string& strgrp, std::vector<int>& idxarray, std::vector<uint8_t>& grparray)
{
    idxarray = readBinaryVector<int>(stridx);
    if (idxarray.empty()) { return 0; }
    grparray = readBinaryVector<uint8_t>(strgrp);
    return static_cast<int>(idxarray.size());
}

static void validateGameplayFiles(const GameContent& content)
{
    auto checkCondition = [](bool ok, const std::string& reason)
    {
        if (!ok) throw std::runtime_error(reason);
    };
    auto check = [&](const char* file, uintmax_t minimum, bool exact = false)
    {
        auto path = std::filesystem::path(content.appPath) / file;
        checkCondition(std::filesystem::is_regular_file(path), std::string("Missing gameplay file: ") + file);
        auto size = std::filesystem::file_size(path);
        checkCondition(
            size >= minimum && (!exact || size == minimum), std::string("Unexpected gameplay file size: ") + file);
    };
    const int matches = content.maxWeaponMatch;
    checkCondition(matches >= 0 && matches <= std::ssize(content.matchList), "MAX_WEAPON_MATCH must be 0..100");
    check("list/leave.bin", sizeof(content.leaveList));
    check("list/levelup.bin", sizeof(content.levelUpList));
    // The supplied mod deliberately has only 64 effect entries (128 bytes).
    check("list/effect.bin", 2);
    checkCondition(std::filesystem::file_size(std::filesystem::path(content.appPath) / "list/effect.bin") % 2 == 0,
        "Effect list has an incomplete entry");
    check("list/match.bin", static_cast<uintmax_t>(matches) * sizeof(content.matchList[0]));
    for (const char* file : { "resource/earth.002", "resource/surface.002", "resource/building.002",
             "resource/buildx.002", "resource/buildy.002" })
    {
        check(file, sizeof(content.earth), true);
    }
}

std::unique_ptr<const GameContent> loadGameContent(
    const fs::path& contentDirectory, const fs::path& commonDirectory, const fs::path& saveDirectory)
{
    auto storage = std::make_unique<GameContent>();
    auto& content = *storage;
    content.appPath = fs::absolute(contentDirectory).generic_string() + "/";
    if (!saveDirectory.empty()) content.saveDirectory = fs::absolute(saveDirectory).generic_string();
    content.appPathCommon
        = commonDirectory.empty() ? content.appPath : fs::absolute(commonDirectory).generic_string() + "/";
    const auto filename = content.appPath + "kysmod.ini";

    // INI解析
    INIReaderNormal ini;
    ini.loadFile(filename);

    content.itemBeginPic = ini.getInt("constant", "ITEM_BEGIN_PIC", content.itemBeginPic);
    content.maxHeadNum = ini.getInt("constant", "MAX_HEAD_NUM", content.maxHeadNum);
    content.beginEvent = ini.getInt("constant", "BEGIN_EVENT", content.beginEvent);
    content.beginScene = ini.getInt("constant", "BEGIN_SCENE", content.beginScene);
    content.beginSx = ini.getInt("constant", "BEGIN_Sx", content.beginSx);
    content.beginSy = ini.getInt("constant", "BEGIN_Sy", content.beginSy);
    content.softstarBeginTalk = ini.getInt("constant", "SOFTSTAR_BEGIN_TALK", content.softstarBeginTalk);
    content.softstarNumTalk = ini.getInt("constant", "SOFTSTAR_NUM_TALK", content.softstarNumTalk);
    content.maxPhysicalPower = ini.getInt("constant", "MAX_PHYSICAL_POWER", content.maxPhysicalPower);
    content.beginWalkPic = ini.getInt("constant", "BEGIN_WALKPIC", content.beginWalkPic);
    content.moneyId = ini.getInt("constant", "MONEY_ID", content.moneyId);
    content.compassId = ini.getInt("constant", "COMPASS_ID", content.compassId);
    content.beginLeaveEvent = ini.getInt("constant", "BEGIN_LEAVE_EVENT", content.beginLeaveEvent);
    content.beginBattleRolePic = ini.getInt("constant", "BEGIN_BATTLE_ROLE_PIC", content.beginBattleRolePic);
    content.maxLevel = ini.getInt("constant", "MAX_LEVEL", content.maxLevel);
    content.maxWeaponMatch = ini.getInt("constant", "MAX_WEAPON_MATCH", content.maxWeaponMatch);
    validateGameplayFiles(content);
    content.minKnowledge = ini.getInt("constant", "MIN_KNOWLEDGE", content.minKnowledge);
    content.maxHp = ini.getInt("constant", "MAX_HP", content.maxHp);
    content.maxMp = ini.getInt("constant", "MAX_MP", content.maxMp);
    content.lifeHurt = ini.getInt("constant", "LIFE_HURT", content.lifeHurt);
    content.poisonHurt = ini.getInt("constant", "POISON_HURT", content.poisonHurt);
    content.medLife = ini.getInt("constant", "MED_LIFE", content.medLife);
    content.novelBook = ini.getInt("constant", "NOVEL_BOOK", content.novelBook);
    content.initialMaxAddPro = ini.getInt("constant", "MAX_ADD_PRO", content.initialMaxAddPro);
    content.maxItemAmount = ini.getInt("constant", "MAX_ITEM_AMOUNT", content.maxItemAmount);
    if (content.maxItemAmount < 0) throw std::runtime_error("MAX_ITEM_AMOUNT must be nonnegative");

    content.initialSemiRealTime = ini.getInt("system", "SEMIREAL", content.initialSemiRealTime);
    content.initialExpRate = ini.getReal("system", "EXP_RATE", content.initialExpRate);

    for (int i = 0; i < std::ssize(content.maxProList); ++i)
    {
        auto keybuf = std::format("MaxProList{}", firstPropertyWord + i);
        content.maxProList[i] = ini.getInt("constant", keybuf, 100);
    }
    if (content.lifeHurt == 0) { content.lifeHurt = 1; }
    if (content.poisonHurt == 0) { content.poisonHurt = 1; }

    readFileInto(std::as_writable_bytes(std::span{ content.earth }), content.appPath + "resource/earth.002");
    readFileInto(std::as_writable_bytes(std::span{ content.surface }), content.appPath + "resource/surface.002");
    readFileInto(std::as_writable_bytes(std::span{ content.building }), content.appPath + "resource/building.002");
    // The stray crag in front of Lingjiu Palace has no collision footprint.
    if (content.building[221][51] == 1446 * 2 && content.building[223][52] == 1209 * 2)
        content.building[223][52] = 0;
    readFileInto(std::as_writable_bytes(std::span{ content.buildX }), content.appPath + "resource/buildy.002");
    readFileInto(std::as_writable_bytes(std::span{ content.buildY }), content.appPath + "resource/buildx.002");

    readFileInto(std::as_writable_bytes(std::span{ content.leaveList }), content.appPath + "list/leave.bin");
    readFileInto(std::as_writable_bytes(std::span{ content.effectList }), content.appPath + "list/effect.bin");
    readFileInto(std::as_writable_bytes(std::span{ content.levelUpList }), content.appPath + "list/levelup.bin");
    loadGameRules(content, ini);
    readFileInto(
        std::as_writable_bytes(std::span{ content.matchList }.first(static_cast<size_t>(content.maxWeaponMatch))),
        content.appPath + "list/match.bin");

    if (loadIdxGrp(content.appPath + "resource/kdef.idx", content.appPath + "resource/kdef.grp", content.scriptOffsets,
            content.scriptBytes)
            <= 0
        || loadIdxGrp(content.appPath + "resource/talk.idx", content.appPath + "resource/talk.grp", content.talkOffsets,
               content.talkBytes)
            <= 0)
        throw std::runtime_error("Missing script or dialogue data");
    content.battles = readBinaryVector<TWarData>(content.appPath + "resource/war.sta");
    content.battleFieldOffsets = readBinaryVector<int>(content.appPath + "resource/warfld.idx");
    content.battleFields = readBinaryVector<int16_t>(content.appPath + "resource/warfld.grp");
    if (content.battles.empty() || content.battleFields.empty()) throw std::runtime_error("Missing battle data");
    return storage;
}
}    // namespace kysppc

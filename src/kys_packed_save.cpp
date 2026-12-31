#include "kys_packed_save.h"
#include "kys_content.h"
#include "kys_save_slots.h"
#include "kys_view.h"

#include <algorithm>
#include <bit>
#include <fstream>
#include <stdexcept>

namespace kysppc
{

namespace fs = std::filesystem;

namespace
{
static_assert(std::endian::native == std::endian::little);

void readBytes(std::istream& input, void* destination, size_t bytes)
{
    input.read(static_cast<char*>(destination), bytes);
    if (!input) throw std::runtime_error("Incomplete packed save");
}

void writeBytes(std::ostream& output, const void* source, size_t bytes)
{
    output.write(static_cast<const char*>(source), bytes);
    if (!output) throw std::runtime_error("Cannot write packed save");
}

// The index stores consecutive byte ends, not record counts.
struct RecordEnds
{
    int32_t inventory, roles, items, scenes, magics, shops;
};

static_assert(sizeof(RecordEnds) == 24);

template <class Record, size_t Capacity>
int sectionCount(int32_t start, int32_t end, Record (CampaignData::*)[Capacity])
{
    const int64_t length = int64_t(end) - start;
    if (length < 0 || length % sizeof(Record) || length / sizeof(Record) > Capacity)
        throw std::runtime_error("Invalid ranger.idx section sizes");
    return int(length / sizeof(Record));
}

void visitRecords(auto& s, const PackedRecordLayout& layout, auto visit)
{
    visit(s.teamList, sizeof(s.teamList));
    visit(s.inventory.data(), s.inventory.size() * sizeof(TItemList));
    visit(s.roles, layout.roles * sizeof(TRole));
    visit(s.items, layout.items * sizeof(TItem));
    visit(s.scenes, layout.scenes * sizeof(TScene));
    visit(s.magics, layout.magics * sizeof(TMagic));
    visit(s.shops, layout.shops * sizeof(TShop));
}
}

PackedSlotPaths packedSlotPaths(const fs::path& directory, int slot)
{
    if (!validSaveSlot(slot)) throw std::runtime_error("Save slot must be 1.." + std::to_string(autoSaveSlot));
    const auto suffix = std::to_string(slot) + ".grp";
    return { directory / ("r" + suffix), directory / ("s" + suffix), directory / ("d" + suffix) };
}

PackedRecordLayout readPackedRecordLayout(const GameContent& content)
{
    RecordEnds end;
    std::ifstream input(fs::path(content.appPath) / "save/ranger.idx", std::ios::binary);
    readBytes(input, &end, sizeof(end));
    constexpr auto header = sizeof(PackedPosition) + sizeof(CampaignData::teamList);
    if (input.peek() != std::char_traits<char>::eof() || content.maxItemAmount < 0 || end.inventory < 0
        || uintmax_t(end.inventory) != header + uintmax_t(content.maxItemAmount) * sizeof(TItemList))
        throw std::runtime_error("Invalid ranger.idx inventory header");
    return { sectionCount(end.inventory, end.roles, &CampaignData::roles),
        sectionCount(end.roles, end.items, &CampaignData::items),
        sectionCount(end.items, end.scenes, &CampaignData::scenes),
        sectionCount(end.scenes, end.magics, &CampaignData::magics),
        sectionCount(end.magics, end.shops, &CampaignData::shops), uintmax_t(end.shops) };
}

static PackedCampaign readCampaignFiles(
    const GameContent& content, const CampaignData& settings, const PackedSlotPaths& paths)
{
    const auto layout = readPackedRecordLayout(content);
    const std::array<uintmax_t, packedFile::Count> sizes{ layout.bytes, layout.scenes * sizeof(scene::Tiles),
        layout.scenes * sizeof(scene::EventTable) };
    // Check all files before decoding. Checked reads also catch later truncation.
    std::array<std::ifstream, packedFile::Count> inputs;
    for (size_t i = 0; i < paths.size(); ++i)
    {
        inputs[i].open(paths[i], std::ios::binary | std::ios::ate);
        if (!inputs[i] || inputs[i].tellg() < 0 || uintmax_t(inputs[i].tellg()) != sizes[i])
            throw std::runtime_error("Missing or incomplete packed save: " + paths[i].filename().string());
        inputs[i].seekg(0);
    }
    PackedCampaign loaded;
    auto& s = *loaded.records;
    s.ruleConfig = settings.ruleConfig;
    s.semiRealTime = settings.semiRealTime;
    s.expRate = settings.expRate;
    s.maxAddPro = settings.maxAddPro;
    s.roleCount = layout.roles;
    s.itemCount = layout.items;
    s.sceneAmount = layout.scenes;
    s.magicCount = layout.magics;
    s.inventory.resize(content.maxItemAmount);
    readBytes(inputs[packedFile::Records], &loaded.position, sizeof(loaded.position));
    visitRecords(s, layout,
        [&](void* records, size_t bytes)
        {
            readBytes(inputs[packedFile::Records], records, bytes);
        });
    readBytes(inputs[packedFile::Tiles], s.sceneTiles, sizes[packedFile::Tiles]);
    readBytes(inputs[packedFile::Events], s.sceneEvents, sizes[packedFile::Events]);
    // Packed record contents are trusted player data.
    return loaded;
}

PackedCampaign readInitialCampaign(const GameContent& content, const CampaignData& settings)
{
    const auto directory = fs::path(content.appPath) / "save";
    return readCampaignFiles(
        content, settings, { directory / "ranger.grp", directory / "allsin.grp", directory / "alldef.grp" });
}

PackedCampaign readPackedCampaign(
    const GameContent& content, const CampaignData& settings, const fs::path& directory, int slot)
{ return readCampaignFiles(content, settings, packedSlotPaths(directory, slot)); }

void writePackedCampaign(const GameView& game, const fs::path& directory, int slot)
{
    const auto paths = packedSlotPaths(directory, slot);
    const auto layout = readPackedRecordLayout(game.content);
    const auto& s = game.state;
    if (s.campaign.inventory.size() != game.content.maxItemAmount || s.campaign.roleCount != layout.roles
        || s.campaign.itemCount != layout.items || s.campaign.sceneAmount != layout.scenes
        || s.campaign.magicCount != layout.magics)
        throw std::runtime_error("Packed record counts differ from ranger.idx");
    const PackedPosition position{ s.exploration.inShip,
        int16_t(s.control.location == GameLocation::Scene ? s.exploration.currentScene + 1 : 0), s.exploration.worldY,
        s.exploration.worldX, s.exploration.sceneY, s.exploration.sceneX,
        PackedPosition::direction(s.exploration.worldFacing), s.exploration.shipX, s.exploration.shipY,
        s.exploration.shipX1, s.exploration.shipY1,
        PackedPosition::direction(
            s.control.location == GameLocation::Scene ? s.exploration.sceneFacing : s.exploration.shipFace) };
    fs::create_directories(directory);
    PackedSlotPaths temporary, previous;
    std::array<bool, packedFile::Count> backedUp{ }, installed{ };
    for (size_t i = 0; i < paths.size(); ++i)
    {
        temporary[i] = paths[i];
        temporary[i] += ".tmp";
        previous[i] = paths[i];
        previous[i] += ".bak";
    }
    try
    {
        std::array<std::ofstream, packedFile::Count> outputs;
        for (size_t i = 0; i < paths.size(); ++i)
        {
            outputs[i].open(temporary[i], std::ios::binary | std::ios::trunc);
            if (!outputs[i]) throw std::runtime_error("Cannot stage packed save");
        }
        writeBytes(outputs[packedFile::Records], &position, sizeof(position));
        visitRecords(s.campaign, layout,
            [&](const void* records, size_t bytes)
            {
                writeBytes(outputs[packedFile::Records], records, bytes);
            });
        writeBytes(
            outputs[packedFile::Tiles], s.campaign.sceneTiles, size_t(s.campaign.sceneAmount) * sizeof(scene::Tiles));
        writeBytes(outputs[packedFile::Events], s.campaign.sceneEvents,
            size_t(s.campaign.sceneAmount) * sizeof(scene::EventTable));
        for (auto& output : outputs)
        {
            output.close();
            if (!output) throw std::runtime_error("Cannot finish packed save");
        }
        // Roll back earlier replacements if any file cannot be installed.
        for (size_t i = 0; i < paths.size(); ++i)
        {
            if (fs::exists(paths[i]))
            {
                if (fs::exists(previous[i]))
                    throw std::runtime_error("Unrecovered packed save backup: " + previous[i].string());
                fs::rename(paths[i], previous[i]);
                backedUp[i] = true;
            }
            fs::rename(temporary[i], paths[i]);
            installed[i] = true;
        }
    } catch (...)
    {
        std::error_code ignored;
        for (size_t i = paths.size(); i-- > 0;)
        {
            if (installed[i]) fs::remove(paths[i], ignored);
            if (backedUp[i]) fs::rename(previous[i], paths[i], ignored);
            fs::remove(temporary[i], ignored);
        }
        throw;
    }
    for (size_t i = 0; i < paths.size(); ++i)
        if (backedUp[i])
        {
            std::error_code ignored;
            fs::remove(previous[i], ignored);
        }
}

}    // namespace kysppc

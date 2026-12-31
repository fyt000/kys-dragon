#include "kys_replay.h"
#include "kys_content.h"
#include "kys_view.h"
#include <array>
#include <format>
#include <span>
#include <string_view>

namespace kysppc
{
namespace fs = std::filesystem;

namespace
{
// FNV-1a is a regression checksum. The journal is not a signature.
class Checksum
{
    uint64_t value_ = 14695981039346656037ULL;

public:
    void bytes(const void* data, size_t count)
    {
        const auto* p = static_cast<const unsigned char*>(data);
        for (size_t i = 0; i < count; ++i) value_ = (value_ ^ p[i]) * 1099511628211ULL;
    }

    template <class T> void packed(const T& data)
    {
        static_assert(std::is_trivially_copyable_v<T>);
        bytes(&data, sizeof(data));
    }

    template <class T> void sequence(const T* data, size_t count)
    {
        static_assert(std::is_trivially_copyable_v<T>);
        packed(uint64_t(count));
        bytes(data, count * sizeof(T));
    }

    void text(std::string_view s) { sequence(s.data(), s.size()); }

    std::string hex() const { return std::format("{:016x}", value_); }
};

std::string contentDigest(const GameContent& content)
{
    Checksum hash;
    // Hash only simulation inputs. Installing new artwork, music and fonts
    // never invalidates a recording.
    std::array<char, 32768> buffer;
    for (const char* name :
        { "save/ranger.idx", "save/ranger.grp", "save/allsin.grp", "save/alldef.grp", "list/leave.bin",
            "list/levelup.bin", "list/match.bin", "resource/earth.002", "resource/surface.002", "resource/building.002",
            "resource/buildx.002", "resource/buildy.002", "resource/kdef.idx", "resource/kdef.grp", "resource/talk.idx",
            "resource/talk.grp", "resource/war.sta", "resource/warfld.idx", "resource/warfld.grp" })
    {
        std::ifstream file(fs::path(content.appPath) / name, std::ios::binary);
        require(bool(file), std::string("Missing replay input ") + name);
        hash.text(name);
        while (file.read(buffer.data(), buffer.size()) || file.gcount())
            hash.bytes(buffer.data(), static_cast<size_t>(file.gcount()));
        require(file.eof(), std::string("Could not read replay input ") + name);
    }
    hash.text(dump(content.initialRuleConfig));
    for (int v : { content.modVersion, content.beginEvent, content.beginScene, content.beginSx, content.beginSy,
             content.softstarBeginTalk, content.softstarNumTalk, content.maxPhysicalPower, content.moneyId,
             content.compassId, content.beginLeaveEvent, content.maxLevel, content.maxWeaponMatch, content.minKnowledge,
             content.maxItemAmount, content.initialMaxAddPro, content.initialSemiRealTime, content.maxHp, content.maxMp,
             content.lifeHurt, content.poisonHurt, content.medLife, content.novelBook })
        hash.packed(v);
    hash.packed(content.initialExpRate);
    hash.packed(content.maxProList);
    return hash.hex();
}

std::string stateDigest(const GameView& game)
{
    const auto& s = game.state;
    const auto& c = s.campaign;
    const auto& b = s.battle;
    const auto& e = s.exploration;
    Checksum h;
    h.packed(s.random);
    h.text(dump(s.control));
    h.packed(c.teamList);
    h.sequence(c.inventory.data(), c.inventory.size());
    h.sequence(c.roles, c.roleCount);
    h.sequence(c.items, c.itemCount);
    h.sequence(c.scenes, c.sceneAmount);
    h.sequence(c.magics, c.magicCount);
    h.packed(c.shops);
    h.sequence(c.sceneTiles, c.sceneAmount);
    h.sequence(c.sceneEvents, c.sceneAmount);
    h.packed(c.semiRealTime);
    h.packed(c.maxAddPro);
    h.packed(c.expRate);
    h.text(dump(c.ruleConfig));
    h.packed(s.scripts.x50);
    h.text(dump(s.scripts.scriptContinuation));
    for (int v : std::array<int, 20>{ e.inShip, e.worldX, e.worldY, e.sceneX, e.sceneY, e.worldFacing, e.shipX, e.shipY,
             e.shipX1, e.shipY1, e.shipFace, e.exitSceneMusicNum, e.sceneRolePic, e.cameraX, e.cameraY, e.sceneFacing,
             e.sceneStep, e.currentScene, e.sceneJumpGuardX, e.sceneJumpGuardY })
        h.packed(v);
    h.text(dump(e.sceneEntry));
    h.packed(b.battleField);
    h.packed(b.battleRecord);
    h.sequence(b.battleRoles, b.battleRoleCount);
    for (int v : { b.currentBattle, b.battleCursorX, b.battleCursorY, b.battleAimX, b.battleAimY, int(b.battleResult),
             b.battleRound })
        h.packed(v);
    h.packed(b.nextBattleDecision);
    h.text(dump(b.battleAttack));
    h.text(dump(b.battleOperation));
    h.packed(b.battleControl.has_value());
    if (b.battleControl)
    {
        const auto& turn = *b.battleControl;
        h.packed(turn.stage);
        h.packed(turn.actor);
        h.packed(turn.turnStart);
        h.packed(turn.decision);
        h.packed(turn.interruptAuto);
        h.packed(turn.restoreAutoAfterAction);
        h.text(dump(turn.command));
        for (const auto& image : turn.before)
        {
            h.packed(image.actor);
            h.packed(image.role);
        }
    }
    return h.hex();
}
}    // namespace

Replay::Replay(const fs::path& record, const fs::path& verify, std::optional<uint32_t> seed) : GameplayInputs(seed)
{
    require(!seed || verify.empty(), "--verify already supplies recorded seeds and script clock samples");
    require(record.empty() || verify.empty(), "Choose --record or --verify");
    if (!verify.empty())
    {
        input_.open(verify, std::ios::binary);
        require(bool(input_), "Cannot open replay");
        read();
        auto path = fs::temp_directory_path() / std::format("kys-dragon-{}-{}", systemRandomSeed(), systemRandomSeed());
        require(fs::create_directory(path), "Cannot create isolated replay save directory");
        scratch_ = std::move(path);
    }
    if (!record.empty())
    {
        if (!record.parent_path().empty()) fs::create_directories(record.parent_path());
        output_.open(record, std::ios::binary | std::ios::out | std::ios::noreplace);
        require(bool(output_), "Cannot create replay. Choose a new file.");
    }
}

Replay::~Replay()
{
    if (!scratch_.empty())
    {
        std::error_code ignored;
        fs::remove_all(scratch_, ignored);
    }
}

uint32_t Replay::seed()
{
    if (verifying())
    {
        require(seedIndex_ < samples_.seeds.size(), "Missing RNG seed in replay");
        return samples_.seeds[seedIndex_++];
    }
    auto value = GameplayInputs::seed();
    if (output_.is_open()) samples_.seeds.push_back(value);
    return value;
}

int16_t Replay::scriptClock()
{
    if (verifying())
    {
        require(tickIndex_ < samples_.ticks.size(), "Missing script clock sample in replay");
        return samples_.ticks[tickIndex_++];
    }
    auto value = GameplayInputs::scriptClock();
    if (output_.is_open()) samples_.ticks.push_back(value);
    return value;
}

void Replay::read()
{
    std::string line;
    require(bool(std::getline(input_, line)), "Replay ended before its footer");
    expected_ = JsonValue{ };
    require(!glz::read_json(expected_, line) && expected_.is_object(), "Invalid replay JSON");
    samples_ = { };
    if (expected_.contains("samples"))
        require(!glz::read_json(samples_, dump(expected_["samples"])), "Invalid external samples");
    seedIndex_ = tickIndex_ = 0;
}

void Replay::check(const JsonValue& record)
{
    if (verifying())
    {
        require(seedIndex_ == samples_.seeds.size() && tickIndex_ == samples_.ticks.size(),
            std::format("Unused environment samples at step {}", count_));
        require(dump(record) == dump(expected_),
            std::format("Replay diverged at step {} ({})", count_,
                string(record, "tool", count_ ? "footer" : "data or rules")));
    }
    else
    {
        output_ << dump(record) << '\n' << std::flush;
        require(bool(output_), "Error writing replay");
    }
    Checksum checksum;
    checksum.text(chain_);
    checksum.text(dump(record));
    chain_ = checksum.hex();
    samples_ = { };
}

void Replay::start(const GameView& game, bool debug)
{
    if (!verifying() && !output_.is_open()) return;
    check(obj({ { "format", "kys-dragon-replay/1" }, { "rules", "dragon_dos12/1" }, { "debug", debug },
        { "data", contentDigest(game.content) }, { "samples", toJson(samples_) } }));
}

std::optional<JsonValue> Replay::next()
{
    read();
    if (expected_.contains("end"))
    {
        const auto end = obj({ { "end", count_ }, { "checksum", chain_ } });
        require(dump(end) == dump(expected_) && input_.peek() == std::char_traits<char>::eof(),
            "Invalid replay footer, altered actions or trailing data");
        ended_ = true;
        return std::nullopt;
    }
    require(expected_.contains("tool") && expected_.contains("arguments"), "Invalid replay step");
    return expected_;
}

void Replay::finishStep(const GameView& game, const std::string& tool, const JsonValue& args, const JsonValue& response)
{
    if (!verifying() && !output_.is_open()) return;
    ++count_;
    Checksum result;
    if (tool == "checkpoint" && response.contains("persistence"))
    {
        auto portable = response;
        portable["persistence"] = "";
        result.text(dump(portable));
    }
    else
        result.text(dump(response));
    check(obj({ { "step", count_ }, { "tool", tool }, { "arguments", args }, { "samples", toJson(samples_) },
        { "rng", game.state.random }, { "state", stateDigest(game) }, { "result", result.hex() } }));
}

void Replay::finish()
{
    if (verifying()) require(ended_, "Replay ended before its footer");
    if (output_.is_open())
    {
        output_ << dump(obj({ { "end", count_ }, { "checksum", chain_ } })) << '\n';
        output_.close();
        require(bool(output_), "Cannot finalize replay");
    }
}
}    // namespace kysppc

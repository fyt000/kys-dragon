#pragma once

#include "kys_mcp_json.h"
#include "kys_random.h"
#include <filesystem>
#include <fstream>
#include <optional>
#include <vector>

namespace kysppc
{
struct GameView;

// One line per tool invocation. The journal contains actions and external
// samples only. Verification executes the game again in an isolated session.
class Replay final : public GameplayInputs
{
public:
    Replay(const std::filesystem::path& record, const std::filesystem::path& verify, std::optional<uint32_t> seed);
    ~Replay() override;
    uint32_t seed() override;
    int16_t scriptClock() override;
    void start(const GameView& game, bool debug);
    std::optional<JsonValue> next();
    void finishStep(const GameView& game, const std::string& tool, const JsonValue& args, const JsonValue& response);
    void finish();

    bool verifying() const { return input_.is_open(); }

    const std::filesystem::path& scratch() const { return scratch_; }

    int count() const { return count_; }

private:
    struct Samples
    {
        std::vector<uint32_t> seeds;
        std::vector<int16_t> ticks;
    };

    std::ifstream input_;
    std::ofstream output_;
    std::filesystem::path scratch_;
    Samples samples_;
    size_t seedIndex_ = 0, tickIndex_ = 0;
    JsonValue expected_;
    std::string chain_;
    int count_ = 0;
    bool ended_ = false;
    void read();
    void check(const JsonValue& record);
};
}    // namespace kysppc

#pragma once
#include <chrono>
#include <cstdint>
#include <optional>
#include <string_view>

namespace kysppc
{
uint32_t systemRandomSeed();
uint32_t parseSeed(std::string_view text);

// The only external inputs to the simulation. A journal can capture and
// replay these without changing how normal packed saves initialize the game.
class GameplayInputs
{
public:
    explicit GameplayInputs(std::optional<uint32_t> fixed = { }) : fixed_(fixed) { }

    virtual ~GameplayInputs() = default;

    bool fixedSeed() const { return fixed_.has_value(); }

    virtual uint32_t seed();
    virtual int16_t scriptClock();

private:
    std::optional<uint32_t> fixed_;
    uint16_t tick_ = 0;
    std::chrono::steady_clock::time_point origin_ = std::chrono::steady_clock::now();
};

class GameplayRandom
{
public:
    explicit GameplayRandom(uint32_t seed = systemRandomSeed()) : state_(seed) { }

    int next();

    void seed(uint32_t seed) { state_ = seed; }

    const uint32_t& state() const { return state_; }

private:
    uint32_t state_;
    friend class Game;
};
}

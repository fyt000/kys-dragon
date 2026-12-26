#pragma once
#include <chrono>
#include <cstdint>
namespace kysppc
{
uint32_t systemRandomSeed();
// The only external inputs to the simulation. A journal can capture and
// replay these without changing how normal packed saves initialize the game.
class GameplayInputs
{
public:
    virtual ~GameplayInputs() = default;
    virtual uint32_t seed() { return systemRandomSeed(); }
    virtual int16_t scriptClock();
private:
    std::chrono::steady_clock::time_point origin_ = std::chrono::steady_clock::now();
};

class GameplayRandom
{
public:
    explicit GameplayRandom(uint32_t seed = systemRandomSeed()) : state_(seed) {}
    int next();
    void seed(uint32_t seed) { state_ = seed; }
    const uint32_t& state() const { return state_; }
private:
    uint32_t state_;
    friend class Game;
};
}

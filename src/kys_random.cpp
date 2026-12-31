#include "kys_random.h"

#include <atomic>
#include <charconv>
#include <stdexcept>
#include <chrono>
#include <random>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

namespace kysppc
{

uint32_t systemRandomSeed()
{
#ifdef __EMSCRIPTEN__
    return EM_ASM_INT({
        try { return globalThis.crypto.getRandomValues(new Uint32Array(1))[0]; }
        catch (error) {
            // No cryptographic source (for example an older, insecure browser).
            // Mix wall time, high-resolution time and a per-process serial.
            Module.kysSeedSerial = ((Module.kysSeedSerial || 0) + 1) >>> 0;
            return (Date.now() ^ Math.floor(performance.now() * 1000000) ^
                Math.imul(Module.kysSeedSerial, 0x9e3779b9)) >>> 0;
        }
    });
#else
    try
    {
        std::random_device source;
        return (uint32_t(source()) << 16) ^ uint32_t(source());
    } catch (...)
    {
        static std::atomic<uint32_t> serial{ 0 };
        const auto ticks = std::chrono::high_resolution_clock::now().time_since_epoch().count();
        return uint32_t(ticks) ^ uint32_t(uint64_t(ticks) >> 32) ^ (++serial * 0x9e3779b9u);
    }
#endif
}

uint32_t parseSeed(std::string_view text)
{
    uint32_t seed;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), seed);
    if (error != std::errc{ } || end != text.data() + text.size())
        throw std::runtime_error("--seed requires a decimal integer in 0..4294967295");
    return seed;
}

uint32_t GameplayInputs::seed()
{
    tick_ = 0;
    return fixed_ ? *fixed_ : systemRandomSeed();
}

int16_t GameplayInputs::scriptClock()
{
    // Fixed runs advance on reads, independent of rendering and player pauses.
    if (fixed_) return static_cast<int16_t>(tick_++);
    using namespace std::chrono;
    constexpr auto dosTick = milliseconds{ 55 };
    return static_cast<int16_t>((steady_clock::now() - origin_) / dosTick);
}

int GameplayRandom::next()
{
    // The 32-bit LCG and its high 31 bits are part of seeded replay compatibility.
    constexpr uint32_t multiplier = 1'664'525, increment = 1'013'904'223;
    state_ = state_ * multiplier + increment;
    return static_cast<int>(state_ >> 1);
}

}    // namespace kysppc

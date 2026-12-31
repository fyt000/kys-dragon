#pragma once
#include "kys_map_geometry.h"

namespace kysppc
{
// Shared by world and scene walking. One tick is one movement timer interval.
class WalkInput
{
public:
    enum class Source
    {
        Idle,
        Keyboard,
        Path,
        Steering
    };

    enum class Stride
    {
        Wait,
        Opening,
        Repeat
    };

    Source source() const { return source_; }

    bool idle() const { return source_ == Source::Idle; }

    void stop() { *this = { }; }

    void press(bool stick)
    {
        if (source_ != Source::Keyboard) tick_ = 0;
        source_ = Source::Keyboard;
        stick_ = stick;
        release_ = false;
    }

    void release()
    {
        if (source_ != Source::Keyboard) return;
        // A quick press and release in one input poll must still take one step.
        if (!tick_)
            release_ = true;
        else
            stop();
    }

    void followPath() { source_ = Source::Path; }

    void steer() { source_ = Source::Steering; }

    void checkStick(bool held)
    {
        // Resizing or a modal can cancel a stick without a key-up event.
        if (stick_ && source_ == Source::Keyboard && !held && !release_) stop();
    }

    Stride advance(bool slowStart)
    {
        if (idle()) return Stride::Wait;
        constexpr int repeat = 1 + walk::firstStepTicks;
        if (!slowStart)
            tick_ = repeat;
        else if (tick_ < repeat)
            ++tick_;
        if (tick_ == 1) return Stride::Opening;
        return tick_ == repeat ? Stride::Repeat : Stride::Wait;
    }

    void finishTick()
    {
        if (source_ == Source::Keyboard && release_) stop();
    }

private:
    Source source_ = Source::Idle;
    int tick_ = 0;
    bool stick_ = false, release_ = false;
};
}    // namespace kysppc

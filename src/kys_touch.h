#pragma once
#include <SDL3/SDL.h>
#include <utility>

namespace kysppc
{
enum class TouchMode
{
    Title,
    World,
    Scene,
    Menu,
    Battle,
    Target,
    Dialogue,
    Cutscene,
    Text
};

// A child coroutine temporarily owns the controls. Publish only the final
// mode at a frame boundary, so adjacent dialogue pages keep a held finger.
class TouchScope
{
    TouchMode& mode;
    TouchMode previous;

public:
    TouchScope(TouchMode& slot, TouchMode next) : mode(slot), previous(std::exchange(slot, next)) { }

    TouchScope(const TouchScope&) = delete;

    ~TouchScope() { mode = previous; }
};

class TouchInput
{
public:
    TouchMode mode = TouchMode::Title;

    TouchScope enter(TouchMode next) { return TouchScope(mode, next); }

    void frame();
    // Convert one raw finger event to at most one input for the active waiter.
    SDL_Event finger(const SDL_TouchFingerEvent& event, int width, int height, bool floating);
    void cancel();

    bool confirming() const { return active && !consumed && startedIn == TouchMode::Dialogue; }

    bool moving() const { return direction != 0; }

    bool stickVisible() const { return stick && dragged && !multi; }

    SDL_FPoint anchor{ }, knob{ };

private:
    struct Finger
    {
        SDL_FingerID id{ };
        SDL_FPoint point{ };
    };

    Finger first{ }, second{ };
    bool active = false, multi = false, consumed = false, dragged = false, stick = false;
    Uint64 start = 0;
    float span = 0, scrollY = 0;
    SDL_Keycode direction = 0;
    TouchMode startedIn = TouchMode::Title;
    TouchMode published = TouchMode::Title;
};

bool floatingStickEnabled();
}

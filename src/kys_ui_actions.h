#pragma once
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_touch.h>

namespace kysppc
{
enum class UiActionKind
{
    None,
    Navigate,
    StopMoving,
    PageSelection,
    Confirm,
    Cancel,
    Interact,
    ToggleSelection,
    Reroll,
    Point,
    PointerDown,
    PointerMove,
    Key,
    Text,
    Backspace,
    FocusLost,
    Zoom,
    Scroll,
    Inspect
};
enum class UiNavigation
{
    Press,
    Release,
    Movement
};
enum class UiActionSource
{
    Keyboard,
    Pointer,
    System,
    Touch
};

// Bindings express the few differences between controls. Hit testing and game
// rules remain with the screen consuming the action.
struct UiBindings
{
    UiNavigation navigation = UiNavigation::Press;
    UiActionKind enter = UiActionKind::Confirm;
    UiActionKind space = UiActionKind::Confirm;
    UiActionKind primary = UiActionKind::Confirm;
    UiActionKind secondary = UiActionKind::Cancel;
    UiActionKind middle = UiActionKind::None;
    bool leftCancels = false;
    bool worldZoom = false;
};

struct UiAction
{
    UiActionKind kind = UiActionKind::None;
    UiActionSource source = UiActionSource::System;
    int dx = 0, dy = 0;
    float x = 0, y = 0;    // Logical UI coordinates, also for pointer activation.
    bool repeat = false;
    SDL_Keycode key = 0;    // Only raw-key/script and specialized entry controls need this.

    bool fromTouch() const { return source == UiActionSource::Touch; }

    bool fromPointer() const { return source == UiActionSource::Pointer || fromTouch(); }
};

// Pure translation, after joystick/keypad normalization by GuiInput. Keeping it
// independent of the renderer makes the input contract testable without a window.
inline UiAction translateUiAction(const SDL_Event& event, UiBindings bindings = { }, float scaleX = 1, float scaleY = 1)
{
    UiAction action;
    if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP)
    {
        action.source = UiActionSource::Keyboard;
        action.key = event.key.key;
        action.repeat = event.key.repeat;
        const bool released = event.type == SDL_EVENT_KEY_UP;
        switch (event.key.key)
        {
        case SDLK_LEFT: action.dx = -1; break;
        case SDLK_RIGHT: action.dx = 1; break;
        case SDLK_UP: action.dy = -1; break;
        case SDLK_DOWN: action.dy = 1; break;
        }
        if (action.dx || action.dy)
        {
            // Walking already repeats on its own timer. An OS repeat can
            // otherwise restart it after a map change, including on an exit.
            if (!released && action.repeat && bindings.navigation == UiNavigation::Movement) return action;
            if (released && bindings.leftCancels && action.dx < 0)
                action.kind = UiActionKind::Cancel;
            else if (released && bindings.navigation == UiNavigation::Movement)
                action.kind = UiActionKind::StopMoving;
            else if (released == (bindings.navigation == UiNavigation::Release))
                action.kind = UiActionKind::Navigate;
            return action;
        }
        if (!released)
        {
            if (event.key.key == SDLK_PAGEUP || event.key.key == SDLK_PAGEDOWN)
            {
                action.kind = UiActionKind::PageSelection;
                action.dy = event.key.key == SDLK_PAGEUP ? -1 : 1;
            }
            else if (bindings.worldZoom && !action.repeat)
            {
                switch (event.key.key)
                {
                case SDLK_PLUS:
                case SDLK_EQUALS:
                case SDLK_KP_PLUS:
                    action.kind = UiActionKind::Zoom;
                    action.dy = 1;
                    break;
                case SDLK_MINUS:
                case SDLK_KP_MINUS:
                    action.kind = UiActionKind::Zoom;
                    action.dy = -1;
                    break;
                case SDLK_0:
                case SDLK_KP_0: action.kind = UiActionKind::Zoom; break;
                }
            }
            return action;
        }
        switch (event.key.key)
        {
        case SDLK_RETURN:
        case SDLK_KP_ENTER: action.kind = bindings.enter; break;
        case SDLK_SPACE: action.kind = bindings.space; break;
        case SDLK_ESCAPE: action.kind = UiActionKind::Cancel; break;
        case SDLK_BACKSPACE: action.kind = UiActionKind::Backspace; break;
        default: action.kind = UiActionKind::Key; break;
        }
    }
    else if (event.type == SDL_EVENT_MOUSE_WHEEL && bindings.worldZoom)
    {
        const int ticks = event.wheel.integer_y;
        if (ticks)
        {
            action.kind = UiActionKind::Zoom;
            action.source = UiActionSource::Pointer;
            action.dy = (ticks > 0 ? 1 : -1) * (event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1 : 1);
        }
    }
    else if (event.type == SDL_EVENT_MOUSE_WHEEL && event.wheel.which == SDL_TOUCH_MOUSEID)
    {
        action.kind = UiActionKind::Scroll;
        action.source = UiActionSource::Touch;
        action.dy = -event.wheel.integer_y;
        action.x = event.wheel.mouse_x * scaleX;
        action.y = event.wheel.mouse_y * scaleY;
    }
    else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.which == SDL_TOUCH_MOUSEID
        && bindings.navigation != UiNavigation::Movement)
    {
        action.kind = UiActionKind::Inspect;
        action.source = UiActionSource::Touch;
        action.x = event.button.x * scaleX;
        action.y = event.button.y * scaleY;
    }
    else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT
        && event.button.which != SDL_TOUCH_MOUSEID && bindings.navigation == UiNavigation::Movement
        && bindings.primary == UiActionKind::Point)
    {
        action.source = UiActionSource::Pointer;
        action.kind = UiActionKind::PointerDown;
        action.x = event.button.x * scaleX;
        action.y = event.button.y * scaleY;
    }
    else if (event.type == SDL_EVENT_MOUSE_MOTION || event.type == SDL_EVENT_MOUSE_BUTTON_UP)
    {
        action.source = UiActionSource::Pointer;
        if (event.type == SDL_EVENT_MOUSE_MOTION)
        {
            action.kind = UiActionKind::PointerMove;
            action.x = event.motion.x * scaleX;
            action.y = event.motion.y * scaleY;
        }
        else
        {
            if (event.button.which == SDL_TOUCH_MOUSEID) action.source = UiActionSource::Touch;
            action.x = event.button.x * scaleX;
            action.y = event.button.y * scaleY;
            switch (event.button.button)
            {
            case SDL_BUTTON_LEFT: action.kind = bindings.primary; break;
            case SDL_BUTTON_RIGHT: action.kind = bindings.secondary; break;
            case SDL_BUTTON_MIDDLE: action.kind = bindings.middle; break;
            }
        }
    }
    else if (event.type == SDL_EVENT_TEXT_INPUT)
        action.kind = UiActionKind::Text;
    else if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST)
        action.kind = UiActionKind::FocusLost;
    return action;
}
}

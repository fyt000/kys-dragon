#pragma once
#include "kys_map_geometry.h"
#include "kys_ui.h"
#include "kys_ui_actions.h"
#include "kys_dialogue_input.h"
#include "kys_mouse_steering.h"
#include "kys_touch.h"
#include <SDL3/SDL_rect.h>
#include <chrono>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <utility>

namespace kysppc
{
class GuiRenderer;
class AudioPlayer;
struct GuiPreferences;

class GuiInput
{
public:
    GuiInput(GuiRenderer& renderer, GuiPreferences& settings, AudioPlayer& player) :
        render(renderer), preferences(settings), audio(player)
    {
    }

    GuiInput(const GuiInput&) = delete;
    GuiInput& operator=(const GuiInput&) = delete;
    void enqueueEvent(const SDL_Event& event);

    void setQuitHandler(std::function<UiTask<void>()> handler) { quitHandler = std::move(handler); }

    const SDL_Event& event() const { return event_; }

    const std::string& text() const { return inputText; }

    UiLoop& tasks() { return ui; }

    UiTask<bool> nextEvent(std::chrono::milliseconds timeout = std::chrono::milliseconds::max());
    UiTask<std::optional<UiAction>> nextAction(
        UiBindings bindings = { }, std::chrono::milliseconds timeout = std::chrono::milliseconds::max());
    UiAction action(UiBindings bindings = { }) const;
    std::optional<SDL_Keycode> releasedKey() const;
    bool confirmationHeld() const;
    UiTask<void> delay(std::chrono::milliseconds duration);
    // Exploration retains input received between movement ticks. Presentation
    // delays deliberately discard it so it cannot dismiss a subsequent modal.
    UiTask<void> waitForInput(std::chrono::milliseconds duration);
    UiTask<void> waitWhileIdle(std::chrono::milliseconds duration);

    void clearAutoEscape() { battleAutoEscapePressed = false; }

    bool autoEscape() const { return battleAutoEscapePressed; }

    bool dialogueHeld(bool held, uint32_t now) { return dialogueAdvance.held(held, now); }

    bool dialogueRelease(bool confirm) { return dialogueAdvance.release(confirm); }

    void resetDialogue() { dialogueAdvance.reset(); }

    SDL_FPoint mousePosition() const;
    TouchInput touch;
    TPosition mouseTile() const;
    bool movementHeld() const;
    MouseSteering steering;

private:
    void checkBasicEvent();
    bool handleLifecycleEvent(uint32_t type);
    GuiRenderer& render;
    GuiPreferences& preferences;
    AudioPlayer& audio;
    std::function<UiTask<void>()> quitHandler;
    UiTask<void> confirmQuit();
    enum class Wait
    {
        Presentation,
        Movement,
        Idle
    };
    UiTask<bool> nextEventUntil(UiLoop::Clock::time_point deadline);
    UiTask<void> waitUntil(UiLoop::Clock::time_point deadline, Wait mode);
    bool quitRequested = false;
    std::deque<UiLoop::Event> pendingInput;
    std::string inputText;
    DialogueAdvanceState dialogueAdvance;
    SDL_Event event_ = { };
    bool battleAutoEscapePressed = false;    // 自动战斗中ESC被按下的标志（防止事件被后续事件覆盖）
    uint32_t joyReturn = 0, joyEscape = 0;
    uint32_t joyLeft = 0, joyRight = 0, joyUp = 0, joyDown = 0;
    UiLoop ui{ [this](SDL_Event event)
        {
            // The callback borrows text until dispatch returns. nextEvent owns it afterwards.
            if (event.type == SDL_EVENT_TEXT_INPUT) return event;
            event_ = event;
            checkBasicEvent();
            return event_;
        } };
};
}

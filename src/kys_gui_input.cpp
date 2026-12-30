#include "kys_gui_input.h"
#include "kys_gui_utils.h"
#include "kys_main.h"

#include <array>
#include <cmath>
#include <string>
#include <numbers>

namespace kysppc
{

// Apply mouse capture in the same order as key presses and menu changes,
// including events retained during a movement wait. A new press clears
// any stale capture after focus loss, but is never swallowed.
static bool consumeSteeringRelease(MouseSteering& steering, const SDL_Event& event)
{
    if ((event.type != SDL_EVENT_MOUSE_BUTTON_DOWN && event.type != SDL_EVENT_MOUSE_BUTTON_UP) ||
        event.button.button != SDL_BUTTON_LEFT || event.button.which == SDL_TOUCH_MOUSEID) return false;
    return steering.release(SDL_NS_TO_MS(event.button.timestamp)) && event.type == SDL_EVENT_MOUSE_BUTTON_UP;
}

UiTask<void> GuiInput::confirmQuit()
{
    if (!quitRequested) co_return;
    steering.cancel();
    quitRequested = false;
    pendingInput.clear();
    if (quitHandler) co_await quitHandler();
    event_ = {};
}

UiTask<bool> GuiInput::nextEvent(std::chrono::milliseconds timeout)
{
    co_await confirmQuit();
    const bool timed = timeout != std::chrono::milliseconds::max();
    const auto end = timed ? std::chrono::steady_clock::now() + timeout : std::chrono::steady_clock::time_point::max();
    for (;;)
    {
        std::optional<UiLoop::Event> event;
        if (!pendingInput.empty())
        {
            event = std::move(pendingInput.front());
            pendingInput.pop_front();
        }
        else event = co_await ui.nextEvent(timeout);
        if (quitRequested)
        {
            co_await confirmQuit();
            continue;
        }
        if (!event) { event_ = {}; co_return false; }
        if (consumeSteeringRelease(steering, event->value))
        {
            if (timed) timeout = std::max(std::chrono::milliseconds::zero(),
                std::chrono::ceil<std::chrono::milliseconds>(end - std::chrono::steady_clock::now()));
            continue;
        }
        event_ = event->value;
        inputText = std::move(event->text);
        if (event_.type == SDL_EVENT_TEXT_INPUT) event_.text.text = inputText.c_str();
        co_return true;
    }
}

UiTask<std::optional<UiAction>> GuiInput::nextAction(UiBindings bindings, std::chrono::milliseconds timeout)
{
    const bool timed = timeout != std::chrono::milliseconds::max();
    const auto end = timed ? std::chrono::steady_clock::now() + timeout : std::chrono::steady_clock::time_point::max();
    for (;;)
    {
        const auto remaining = timed ? std::max(std::chrono::milliseconds::zero(),
            std::chrono::duration_cast<std::chrono::milliseconds>(end - std::chrono::steady_clock::now())) : timeout;
        if (!co_await nextEvent(remaining)) co_return std::nullopt;
        auto translated = action(bindings);
        if (translated.kind != UiActionKind::None) co_return translated;
        if (timed && timeout > std::chrono::milliseconds::zero() && std::chrono::steady_clock::now() >= end)
            co_return std::nullopt;
        // Ignored input does not end a poll, nor extend a timed wait. A zero
        // timeout still drains already queued events through the shared pump.
    }
}

UiAction GuiInput::action(UiBindings bindings) const
{
    return translateUiAction(event_, bindings, float(render.screenWidth()) / preferences.resolutionX,
        float(render.screenHeight()) / preferences.resolutionY);
}

std::optional<SDL_Keycode> GuiInput::releasedKey() const
{
    if (event_.type == SDL_EVENT_KEY_UP) return event_.key.key;
    if (event_.type != SDL_EVENT_MOUSE_BUTTON_UP) return std::nullopt;
    if (event_.button.button == SDL_BUTTON_RIGHT) return SDLK_ESCAPE;
    if (event_.button.button != SDL_BUTTON_LEFT) return SDL_Keycode{0};
    return SDLK_SPACE;
}

bool GuiInput::confirmationHeld() const
{
    const bool* keys = SDL_GetKeyboardState(nullptr);
    return touch.confirming() || keys[SDL_SCANCODE_RETURN] || keys[SDL_SCANCODE_KP_ENTER] || keys[SDL_SCANCODE_SPACE] ||
        (!steering.captured() && (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_LMASK));
}

UiTask<void> GuiInput::delay(std::chrono::milliseconds duration)
{
    const auto deadline = std::chrono::steady_clock::now() + duration;
    co_await ui.nextFrame();
    co_await waitUntil(deadline, Wait::Presentation);
}

UiTask<void> GuiInput::waitForInput(std::chrono::milliseconds duration)
{
    // Zero-speed ticks use a frame interval instead of a scheduling-only wait.
    if (duration <= std::chrono::milliseconds::zero()) duration = UiLoop::frameInterval;
    co_await waitUntil(std::chrono::steady_clock::now() + duration, Wait::Movement);
}

UiTask<void> GuiInput::waitWhileIdle(std::chrono::milliseconds duration)
{
    if (auto remaining = steering.untilHold(SDL_GetTicks()))
        duration = std::min(duration, std::chrono::milliseconds(*remaining));
    co_await waitUntil(std::chrono::steady_clock::now() + duration, Wait::Idle);
}

UiTask<void> GuiInput::waitUntil(std::chrono::steady_clock::time_point deadline, Wait mode)
{
    for (;;)
    {
        co_await confirmQuit();
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
        if (remaining <= std::chrono::milliseconds::zero()) co_return;
        auto event = co_await ui.nextEvent(remaining);
        if (mode == Wait::Presentation && event) consumeSteeringRelease(steering, event->value);
        if (mode != Wait::Presentation && event && !quitRequested)
        {
            if (event->value.type == SDL_EVENT_MOUSE_MOTION)
            {
                // The cursor samples the live mouse at paint time. Refresh it
                // on the next frame without advancing the walking clock.
                if (mode == Wait::Idle) render.requestFrame();
                // Exploration only needs the last hover between commands.
                if (!pendingInput.empty() && pendingInput.back().value.type == SDL_EVENT_MOUSE_MOTION)
                {
                    pendingInput.back() = std::move(*event);
                    continue;
                }
            }
            if (pendingInput.size() >= 128) continue;
            pendingInput.push_back(std::move(*event));
            // A first step or click should not wait for the idle repaint.
            // Keep held movement paced by its normal walking deadline.
            const auto& e = pendingInput.back().value;
            if (mode == Wait::Idle && ((e.type == SDL_EVENT_KEY_DOWN &&
                translateUiAction(e).kind == UiActionKind::Navigate) ||
                ((e.type == SDL_EVENT_MOUSE_BUTTON_UP || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) &&
                 e.button.button == SDL_BUTTON_LEFT)))
                co_return;
        }
    }
}

void GuiInput::getMouseState(int& x, int& y)
{
    float fx, fy;
    SDL_GetMouseState(&fx, &fy);
    x = (int)(fx * render.screenWidth() / preferences.resolutionX + 0.5f);
    y = (int)(fy * render.screenHeight() / preferences.resolutionY + 0.5f);
}

TPosition GuiInput::mouseTile() const
{
    float px, py;
    SDL_GetMouseState(&px, &py);
    return render.mapTileAt(px * (float(render.screenWidth()) / preferences.resolutionX),
                            py * (float(render.screenHeight()) / preferences.resolutionY));
}

bool GuiInput::movementHeld() const
{
    const bool* keys = SDL_GetKeyboardState(nullptr);
    return touch.moving() || keys[SDL_SCANCODE_LEFT] || keys[SDL_SCANCODE_RIGHT] || keys[SDL_SCANCODE_UP] || keys[SDL_SCANCODE_DOWN];
}

bool GuiInput::mouseInRegion(int x, int y, int w, int h)
{
    int mx, my;
    getMouseState(mx, my);
    return mx >= x && mx < x + w && my >= y && my < y + h;
}

bool GuiInput::mouseInRegion(int x, int y, int w, int h, int& x1, int& y1)
{
    getMouseState(x1, y1);
    return x1 >= x && x1 < x + w && y1 >= y && y1 < y + h;
}

void GuiInput::cleanKeyValue()
{
    event_.key.key = 0;
    event_.button.button = 0;
}

// ---- 事件处理 ----

void GuiInput::enqueueEvent(const SDL_Event& event)
{
    // SDL delivers mobile lifecycle events before suspending its event pump.
    // Handle them now on the SDL thread; worker callbacks use the UI executor.
    if (SDL_IsMainThread() && handleLifecycleEvent(event.type)) return;
    ui.enqueueEvent(event);
}

bool GuiInput::handleLifecycleEvent(uint32_t type)
{
    switch (type)
    {
    case SDL_EVENT_DID_ENTER_FOREGROUND:
        audio.playMusic(audio.currentMusic(), -1, 0);
        return true;
    case SDL_EVENT_DID_ENTER_BACKGROUND:
        audio.stopMusic(0);
        return true;
    default:
        return false;
    }
}

uint32_t GuiInput::checkBasicEvent()
{
    if ((event_.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event_.type == SDL_EVENT_MOUSE_BUTTON_UP) &&
        !event_.button.timestamp) event_.button.timestamp = SDL_GetTicksNS();
    // Handle presentation keys on the UI executor, including events posted
    // by another thread. Never forward their releases to a waiting dialogue.
    auto& env = preferences.environment;
    if (!env.directory.empty() && (event_.type == SDL_EVENT_KEY_DOWN || event_.type == SDL_EVENT_KEY_UP)
        && event_.key.key >= SDLK_F6 && event_.key.key <= SDLK_F10)
    {
        if (event_.type == SDL_EVENT_KEY_DOWN && !event_.key.repeat)
        {
            constexpr std::array weather{"自動", "晴", "雨", "雷雨", "雪", "霧", "風沙"};
            constexpr std::array light{"夕照", "白晝", "月夜", "晝夜循環"};
            std::string notice;
            switch (event_.key.key)
            {
            case SDLK_F6:
                env.enabled = !env.enabled;
                notice = env.enabled ? "F6  環境效果 開" : "F6  環境效果 關";
                break;
            case SDLK_F7:
                env.weather = Weather((size_t(env.weather)+1)%weather.size());
                notice = std::string("F7  天氣 ") + weather[size_t(env.weather)];
                break;
            case SDLK_F8:
                env.light = Sunlight((size_t(env.light)+1)%light.size());
                notice = std::string("F8  光照 ") + light[size_t(env.light)];
                break;
            case SDLK_F9:
                env.reflections = !env.reflections;
                notice = env.reflections ? "F9  倒影 開" : "F9  倒影 關";
                break;
            case SDLK_F10:
                env.details = !env.details;
                notice = env.details ? "F10  場景點綴 開" : "F10  場景點綴 關";
                break;
            }
            if (!env.enabled && event_.key.key != SDLK_F6) notice += "  (F6 開啟環境效果)";
            render.updateEnvironment(std::move(notice));
        }
        event_ = {};
        return 0;
    }

    if (event_.type >= SDL_EVENT_FINGER_DOWN && event_.type <= SDL_EVENT_FINGER_CANCELED)
    {
        const bool repaint = touch.stickVisible();
        event_ = touch.finger(event_.tfinger, preferences.resolutionX, preferences.resolutionY,
                              event_.type == SDL_EVENT_FINGER_DOWN && floatingStickEnabled());
        if (repaint || touch.stickVisible()) render.requestFrame();
    }
    if (event_.type == SDL_EVENT_WINDOW_FOCUS_LOST || event_.type == SDL_EVENT_WINDOW_RESIZED ||
        event_.type == SDL_EVENT_WILL_ENTER_BACKGROUND)
    {
        if (touch.moving()) steering.cancel();
        touch.cancel();
        dialogueAdvance.reset();
    }

    // 检测ESC键抬起，设置全局标志（防止自动战斗动画消耗事件后被后续事件覆盖）
    if (event_.type == SDL_EVENT_KEY_UP && event_.key.key == SDLK_ESCAPE)
    {
        battleAutoEscapePressed = true;
    }

    uint32_t result = event_.type;
    switch (event_.type)
    {
    case SDL_EVENT_JOYSTICK_BUTTON_UP:
        event_.type = SDL_EVENT_KEY_UP;
        if (event_.jbutton.button == joyEscape)
        {
            event_.key.key = SDLK_ESCAPE;
        }
        else if (event_.jbutton.button == joyReturn)
        {
            event_.key.key = SDLK_RETURN;
        }
        else if (event_.jbutton.button == joyUp)
        {
            event_.key.key = SDLK_UP;
        }
        else if (event_.jbutton.button == joyDown)
        {
            event_.key.key = SDLK_DOWN;
        }
        else if (event_.jbutton.button == joyLeft)
        {
            event_.key.key = SDLK_LEFT;
        }
        else if (event_.jbutton.button == joyRight)
        {
            event_.key.key = SDLK_RIGHT;
        }
        break;
    case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
        event_.type = SDL_EVENT_KEY_DOWN;
        event_.key.repeat = false;
        if (event_.jbutton.button == joyUp)
        {
            event_.key.key = SDLK_UP;
        }
        else if (event_.jbutton.button == joyDown)
        {
            event_.key.key = SDLK_DOWN;
        }
        else if (event_.jbutton.button == joyLeft)
        {
            event_.key.key = SDLK_LEFT;
        }
        else if (event_.jbutton.button == joyRight)
        {
            event_.key.key = SDLK_RIGHT;
        }
        break;
    case SDL_EVENT_QUIT:
        quitRequested = true;
        break;
    case SDL_EVENT_WINDOW_RESIZED:
        render.resizeWindow(event_.window.data1, event_.window.data2);
        render.requestFrame();
        break;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        render.requestFrame();
        break;
    case SDL_EVENT_DID_ENTER_FOREGROUND:
    case SDL_EVENT_DID_ENTER_BACKGROUND:
        handleLifecycleEvent(event_.type);
        break;
    case SDL_EVENT_KEY_UP:
        if (event_.key.key == SDLK_KP_ENTER)
        {
            event_.key.key = SDLK_RETURN;
        }
        break;
    }
    return result;
}

} // namespace kysppc

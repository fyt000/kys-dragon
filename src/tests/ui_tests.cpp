#include "kys_ui.h"
#include "kys_ui_actions.h"
#include "kys_backend.h"
#include "kys_random.h"
#include "kys_rules.h"
#include "INIReader.h"
#include "kys_save_slots.h"
#include "kys_gui_context.h"
#include "kys_gui_utils.h"
#include "dragon_fixture.h"
#include <asio/experimental/awaitable_operators.hpp>
#include <asio/post.hpp>
#include <asio/this_coro.hpp>
#include <asio/use_awaitable.hpp>
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace kysppc;
using namespace std::chrono_literals;
using namespace asio::experimental::awaitable_operators;

void check(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

void key(SDL_Keycode code)
{
    SDL_Event event{ };
    event.type = SDL_EVENT_KEY_UP;
    event.key.key = code;
    check(SDL_PushEvent(&event), "queue test input");
}

struct Lifetime
{
    bool& destroyed;

    ~Lifetime() { destroyed = true; }
};

// Test driver for the same start/event/iteration boundary used by SDL callbacks.
void runUi(UiLoop& ui, UiTask<void> task)
{
    ui.start(std::move(task));
    for (;;)
    {
        SDL_Event event;
        while (SDL_PollEvent(&event)) ui.enqueueEvent(event);
        if (!ui.iterate()) return;
        SDL_Delay(1);
    }
}

void actionTranslation()
{
    SDL_Event event{ };
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.key = SDLK_RETURN;
    check(translateUiAction(event).kind == UiActionKind::None, "confirm waits for release");
    event.type = SDL_EVENT_KEY_UP;
    check(translateUiAction(event).kind == UiActionKind::Confirm, "Return confirms");
    event.key.key = SDLK_SPACE;
    check(translateUiAction(event).kind == UiActionKind::Confirm, "Space confirms");
    event.key.key = SDLK_KP_ENTER;
    check(translateUiAction(event).kind == UiActionKind::Confirm, "keypad Enter confirms");
    event.key.key = SDLK_UP;
    check(translateUiAction(event).kind == UiActionKind::None, "menu navigation ignores arrow release");
    check(translateUiAction(event, { .navigation = UiNavigation::Release }).dy == -1,
        "release navigation retains direction");
    check(translateUiAction(event, { .navigation = UiNavigation::Movement }).kind == UiActionKind::StopMoving,
        "exploration gets movement release");
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.repeat = true;
    const auto move = translateUiAction(event);
    check(move.kind == UiActionKind::Navigate && move.dy == -1 && move.repeat, "menu navigation retains key repeat");
    check(translateUiAction(event, { .navigation = UiNavigation::Movement }).kind == UiActionKind::None,
        "OS key repeat must not start a second walk after a map change");
    event.type = SDL_EVENT_KEY_UP;
    event.key.key = SDLK_RETURN;
    check(translateUiAction(event, { .enter = UiActionKind::Interact }).kind == UiActionKind::Interact,
        "exploration binds activation to interaction");
    event.key.key = SDLK_ESCAPE;
    check(translateUiAction(event).kind == UiActionKind::Cancel, "Escape cancels");
    event = { };
    event.type = SDL_EVENT_MOUSE_BUTTON_UP;
    event.button.button = SDL_BUTTON_RIGHT;
    check(translateUiAction(event).kind == UiActionKind::Cancel, "right click shares cancellation");
    event.button.button = SDL_BUTTON_LEFT;
    event.button.x = 600;
    event.button.y = 240;
    const auto point = translateUiAction(event, { }, 0.5f, 0.5f);
    check(point.kind == UiActionKind::Confirm && point.fromPointer() && point.x == 300 && point.y == 120,
        "pointer confirmation retains scaled event coordinates");
    check(translateUiAction(event, { .primary = UiActionKind::Point }).kind == UiActionKind::Point,
        "exploration keeps pointer targeting distinct");
    const UiBindings walk{ .navigation = UiNavigation::Movement, .primary = UiActionKind::Point };
    event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    auto down = translateUiAction(event, walk, 0.5f, 0.5f);
    check(down.kind == UiActionKind::PointerDown && down.x == 300 && down.y == 120, "scaled steering press");
    check(translateUiAction(event).kind == UiActionKind::None, "menus still wait for release");
    event.button.which = SDL_TOUCH_MOUSEID;
    check(translateUiAction(event, walk).kind == UiActionKind::None, "a touchscreen tap cannot start mouse steering");
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.x = 600;
    event.motion.y = 240;
    check(translateUiAction(event, { }, 0.5f, 0.5f).x == 300, "pointer motion uses the same UI space");
    event = { };
    event.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    check(translateUiAction(event).kind == UiActionKind::FocusLost, "focus loss reaches movement controls");

    const UiBindings map{ .navigation = UiNavigation::Movement, .worldZoom = true };
    event = { };
    event.type = SDL_EVENT_KEY_DOWN;
    for (auto key : { SDLK_EQUALS, SDLK_PLUS, SDLK_KP_PLUS, SDLK_MINUS, SDLK_KP_MINUS, SDLK_0, SDLK_KP_0 })
    {
        event.key.key = key;
        const auto zoom = translateUiAction(event, map);
        const int step = key == SDLK_0 || key == SDLK_KP_0 ? 0 : key == SDLK_MINUS || key == SDLK_KP_MINUS ? -1 : 1;
        check(zoom.kind == UiActionKind::Zoom && zoom.dy == step, "Zoom in, zoom out and reset are distinct");
        check(translateUiAction(event).kind == UiActionKind::None, "Zoom keys are scoped to world travel");
    }
    event.key.repeat = true;
    check(translateUiAction(event, map).kind == UiActionKind::None, "Holding a key cannot skip a zoom level");
    event = { };
    event.type = SDL_EVENT_MOUSE_WHEEL;
    event.wheel.integer_y = 1;
    check(translateUiAction(event, map).kind == UiActionKind::Zoom && translateUiAction(event, map).dy == 1,
        "Mouse wheel zooms in");
    check(translateUiAction(event).kind == UiActionKind::None, "Menus ignore wheel zoom");
    event.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;
    check(translateUiAction(event, map).dy == -1, "Respect reversed wheel direction");
    event.wheel.integer_y = 0;
    check(translateUiAction(event, map).kind == UiActionKind::None, "An incomplete wheel tick cannot reset the view");
}

UiTask<int> sequentialFlow(UiLoop& ui, bool& backgroundFinished, std::thread::id main)
{
    co_await ui.delay(1ms);
    auto event = co_await ui.nextEvent();
    check(std::this_thread::get_id() == main, "input resumes on the SDL thread");
    check(backgroundFinished, "a sibling task runs while the UI awaits input");
    check(event && event->value.key.key == SDLK_RETURN, "the awaited event retains its value");
    co_await ui.delay(1ms);
    co_return 7;
}

UiTask<void> producer(UiLoop& ui, bool& finished)
{
    co_await ui.delay(12ms);
    finished = true;
    key(SDLK_RETURN);
}

UiTask<void> concurrentFlow(UiLoop& ui)
{
    bool finished = false;
    const auto result = co_await (sequentialFlow(ui, finished, std::this_thread::get_id()) && producer(ui, finished));
    check(result == 7, "nested awaitable returns a result");
}

UiTask<void> waiting(UiLoop& ui, bool& destroyed)
{
    Lifetime lifetime{ destroyed };
    co_await ui.nextEvent();
    throw std::runtime_error("cancelled UI must not continue");
}

UiTask<void> delayed(UiLoop& ui, bool& destroyed)
{
    Lifetime lifetime{ destroyed };
    co_await ui.delay(5s);
    throw std::runtime_error("cancelled timer must not continue");
}

UiTask<void> timeoutFlow(UiLoop& ui)
{
    auto event = co_await ui.nextEvent(1ms);
    check(!event, "an input timeout does not return stale input");
    key(SDLK_SPACE);
    event = co_await ui.nextEvent();
    check(event && event->value.key.key == SDLK_SPACE, "timed-out waiter does not steal later input");
}

UiTask<void> workerFlow(UiLoop& ui)
{
    auto main = std::this_thread::get_id();
    std::jthread worker(
        [&ui]
        {
            std::this_thread::sleep_for(12ms);
            SDL_Event event{ };
            event.type = SDL_EVENT_KEY_UP;
            event.key.key = SDLK_SPACE;
            ui.enqueueEvent(event);
        });
    auto event = co_await ui.nextEvent();
    check(event && event->value.key.key == SDLK_SPACE, "an off-thread SDL callback posts input to the UI executor");
    check(main == std::this_thread::get_id(), "worker completion does not move the UI to a worker");
}

UiTask<void> modalChild(UiLoop& ui)
{
    key(SDLK_SPACE);
    auto event = co_await ui.nextEvent();
    check(event && event->value.key.key == SDLK_SPACE, "modal screen owns its input");
}

UiTask<void> modalParent(UiLoop& ui)
{
    co_await modalChild(ui);
    key(SDLK_RETURN);
    auto event = co_await ui.nextEvent();
    check(event && event->value.key.key == SDLK_RETURN, "modal input does not leak to its parent");
}

UiTask<void> frameFlow(UiLoop& ui, int& frames)
{
    const int before = frames;
    co_await ui.delay(40ms);
    check(frames > before, "session frames continue during timers");
    const int waiting = frames;
    auto event = co_await ui.nextEvent();
    check(frames > waiting && event, "session frames continue while a modal waits for input");
    co_await ui.nextFrame();
}

void sdlPacedFrames()
{
    UiLoop ui;
    ui.setRefreshRate(0);
    int frames = 0, resumed = 0;
    ui.setFrameHandler(
        [&]
        {
            ++frames;
        });
    auto flow = [&]() -> UiTask<void>
    {
        for (int i = 0; i < 4; ++i)
        {
            co_await ui.nextFrame();
            ++resumed;
        }
    };
    ui.start(flow());
    // Back-to-back callbacks must neither wait for a 60 Hz deadline nor
    // resume a waiter registered during the same callback.
    for (int i = 0; i <= 4; ++i)
    {
        check(ui.iterate() == (i < 4), "SDL-paced loop completes on the last requested frame");
        check(frames == i + 1 && resumed == i, "one frame per SDL callback, including fast refreshes");
    }
}

UiTask<void> ignoreAnimationInput(UiLoop& ui)
{
    key(SDLK_SPACE);
    co_await ui.delay(12ms);
    check(!(co_await ui.nextEvent(1ms)), "animation input cannot dismiss a later dialogue");
}

UiTask<void> immediateAnimationInput(UiLoop& ui)
{
    key(SDLK_SPACE);
    co_await ui.nextFrame();
    check(!(co_await ui.nextEvent(1ms)),
        "presenting a frame yields to queued animation input before opening the next dialogue");
}

UiTask<void> queuedInput(UiLoop& ui, bool& started)
{
    started = true;
    auto first = co_await ui.nextEvent();
    auto second = co_await ui.nextEvent();
    check(first && first->value.key.key == SDLK_RETURN && second && second->text == "copied",
        "batched callback events resume consumers in order and own text bytes");
}

UiTask<void> busyFlow(int& steps, bool& destroyed)
{
    Lifetime lifetime{ destroyed };
    const auto executor = co_await asio::this_coro::executor;
    for (;;)
    {
        ++steps;
        co_await asio::post(executor, asio::use_awaitable);
    }
}

void callbackLifecycle()
{
    UiLoop ui;
    ui.start(ui.delay(0ms));
    check(!ui.iterate(), "zero duration completes without waiting for a platform frame");
    bool started = false;
    ui.start(queuedInput(ui, started));
    check(!started, "starting returns before the platform begins iterating");
    SDL_Event event{ };
    event.type = SDL_EVENT_KEY_UP;
    event.key.key = SDLK_RETURN;
    ui.enqueueEvent(event);
    char text[] = "copied";
    event = { };
    event.type = SDL_EVENT_TEXT_INPUT;
    event.text.text = text;
    ui.enqueueEvent(event);
    text[0] = 'X';
    while (ui.iterate()) { }
    check(started, "platform iteration starts the root flow");

    bool destroyed = false;
    ui.start(waiting(ui, destroyed));
    check(ui.iterate(), "a suspended root returns control to the platform");
    ui.stop();
    check(destroyed, "platform shutdown unwinds the flow before destroying its owners");

    int steps = 0, frames = 0;
    destroyed = false;
    ui.setFrameHandler(
        [&]
        {
            ++frames;
        });
    ui.start(busyFlow(steps, destroyed));
    check(ui.iterate() && steps > 0 && frames > 0, "continuously ready work cannot prevent a frame or return to SDL");
    ui.stop();
    check(destroyed, "busy work is cancelled during platform shutdown");
}

struct InputFixture
{
    Game game;
    GuiPreferences preferences;
    AudioPlayer audio;
    GuiAnimationState animation;
    GuiDisplayState display;
    GuiRenderer render{ game.view(), display, animation, preferences, audio };
    GuiInput input{ render, preferences, audio };
    GuiSessionCallbacks callbacks;
    GuiMenus menus{ game, render, input, preferences, audio, callbacks };
};

void enqueue(UiLoop& ui, uint32_t type, SDL_Keycode key = SDLK_ESCAPE)
{
    SDL_Event event{ };
    event.type = type;
    event.key.key = key;
    ui.enqueueEvent(event);
}

UiTask<void> quitPrompt(GuiInput& input, bool& prompted)
{
    prompted = true;
    check(co_await input.nextEvent(), "quit confirmation awaits its own input");
    check(input.event().key.key == SDLK_ESCAPE, "quit confirmation can be declined");
}

UiTask<void> presentationDelay(GuiInput& input, std::chrono::milliseconds duration, bool& completed, bool& destroyed)
{
    Lifetime guard{ destroyed };
    co_await input.delay(duration);
    completed = true;
}

UiTask<void> retainedMovementInput(GuiInput& input)
{
    co_await input.waitForInput(0ms);
    check(co_await input.nextEvent(1ms), "zero-speed movement retains the press");
    check(input.event().type == SDL_EVENT_KEY_DOWN, "movement press stays first");
    check(co_await input.nextEvent(1ms), "zero-speed movement retains the release");
    check(input.event().type == SDL_EVENT_KEY_UP, "movement release stays second");
}

UiTask<void> discardPresentationInput(GuiInput& input)
{
    enqueue(input.tasks(), SDL_EVENT_KEY_UP, SDLK_SPACE);
    co_await input.delay(0ms);
    check(!co_await input.nextEvent(1ms), "zero-duration presentation shows a frame and discards animation input");
}

UiTask<void> idleMove(GuiInput& input, uint32_t type)
{
    co_await input.waitWhileIdle(1h);
    check(co_await input.nextEvent(1ms), "idle wakeup retained the movement command");
    check(input.event().type == type, "movement reaches exploration unchanged");
}

UiTask<void> idleHover(GuiInput& input)
{
    co_await input.waitWhileIdle(1h);
    check(co_await input.nextEvent(1ms) && input.event().type == SDL_EVENT_MOUSE_MOTION && input.event().motion.x == 20,
        "exploration retains only the latest consecutive hover");
    check(co_await input.nextEvent(1ms) && input.event().type == SDL_EVENT_KEY_UP,
        "motion must not displace a key release");
    check(co_await input.nextEvent(1ms) && input.event().type == SDL_EVENT_MOUSE_MOTION && input.event().motion.x == 30,
        "hover after a key stays after it");
    check(co_await input.nextEvent(1ms) && input.event().type == SDL_EVENT_MOUSE_BUTTON_UP,
        "a click follows the last hover");
}

void idleMovement()
{
    InputFixture fixture;
    auto& input = fixture.input;
    auto& ui = input.tasks();
    for (auto type : { SDL_EVENT_KEY_DOWN, SDL_EVENT_MOUSE_BUTTON_UP })
    {
        ui.start(idleMove(input, type));
        check(ui.iterate(), "idle exploration suspends");
        SDL_Event event{ };
        event.type = type;
        if (type == SDL_EVENT_KEY_DOWN)
            event.key.key = SDLK_DOWN;
        else
            event.button.button = SDL_BUTTON_LEFT;
        input.enqueueEvent(event);
        check(!ui.iterate(), "first step or click wakes exploration on the next SDL iteration");
    }
    SDL_Event pointer{ };
    pointer.type = SDL_EVENT_MOUSE_MOTION;
    pointer.motion.x = 10;
    ui.start(idleHover(input));
    check(ui.iterate(), "idle hover suspends");
    fixture.display.frameRequested = false;
    input.enqueueEvent(pointer);
    check(ui.iterate() && fixture.display.frameRequested, "hover requests a frame before the idle deadline");
    pointer.motion.x = 20;
    input.enqueueEvent(pointer);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RIGHT);
    pointer.motion.x = 30;
    input.enqueueEvent(pointer);
    SDL_Event click{ };
    click.type = SDL_EVENT_MOUSE_BUTTON_UP;
    click.button.button = SDL_BUTTON_LEFT;
    input.enqueueEvent(click);
    check(!ui.iterate(), "a click after motion still wakes idle exploration immediately");
    ui.start(input.waitForInput(1h));
    check(ui.iterate(), "movement tick suspends");
    input.enqueueEvent(pointer);
    enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_RIGHT);
    check(ui.iterate(), "neither pointer motion nor a held direction can shorten the moving tick");
    ui.stop();
}

UiTask<void> queuedSteeringRelease(GuiInput& input)
{
    // All three events arrive before the walk loop consumes any of them.
    // The release belongs to the cancelled walk, even inside the new menu.
    SDL_Event button{ };
    button.button.button = SDL_BUTTON_LEFT;
    button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    input.enqueueEvent(button);
    enqueue(input.tasks(), SDL_EVENT_KEY_UP, SDLK_ESCAPE);
    button.type = SDL_EVENT_MOUSE_BUTTON_UP;
    input.enqueueEvent(button);
    enqueue(input.tasks(), SDL_EVENT_KEY_DOWN, SDLK_DOWN);
    co_await input.waitForInput(15ms);
    const UiBindings walk{ .navigation = UiNavigation::Movement, .primary = UiActionKind::Point };
    auto press = co_await input.nextAction(walk, 100ms);
    check(press && press->kind == UiActionKind::PointerDown, "queued mouse press starts the gesture");
    input.steering.press(press->x, press->y, SDL_NS_TO_MS(input.event().button.timestamp));
    auto cancel = co_await input.nextAction(walk, 100ms);
    check(cancel && cancel->kind == UiActionKind::Cancel, "escape enters a menu during a pending press");
    input.steering.cancel();
    auto menu = co_await input.nextAction({ }, 100ms);
    check(menu && menu->kind == UiActionKind::Navigate && !input.steering.captured(),
        "a queued steering release cannot confirm the menu");

    input.steering.press(80, 30, SDL_GetTicks());
    input.steering.cancel();
    input.enqueueEvent(button);
    check(!co_await input.nextEvent(10ms) && !input.steering.captured(),
        "a release after an interaction cannot advance dialogue");
}

void inputWaits()
{
    InputFixture fixture;
    auto& input = fixture.input;
    auto& ui = input.tasks();
    bool prompted = false, completed = false, destroyed = false;
    input.setQuitHandler(
        [&]
        {
            return quitPrompt(input, prompted);
        });
    for (const auto duration : { std::chrono::duration_cast<std::chrono::milliseconds>(1h), 200ms })
    {
        prompted = completed = destroyed = false;
        ui.start(presentationDelay(input, duration, completed, destroyed));
        check(ui.iterate(), "presentation waits for a frame");
        SDL_Delay(20);
        check(ui.iterate(), "presentation suspends until its deadline or input");
        enqueue(ui, SDL_EVENT_QUIT);
        check(ui.iterate() && prompted && !completed, "quit wakes a long delay in the same iteration");
        if (duration == 200ms) SDL_Delay(220);
        enqueue(ui, SDL_EVENT_KEY_UP);
        const bool running = ui.iterate();
        if (duration == 200ms)
            check(!running && completed, "declining quit resumes the original deadline without restarting the delay");
        else
        {
            check(running && !completed, "declining quit keeps the remaining delay pending");
            ui.stop();
        }
        check(destroyed, "delay completion or cancellation unwinds local guards");
    }

    ui.start(retainedMovementInput(input));
    check(ui.iterate(), "zero-speed movement suspends instead of repeatedly yielding");
    enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_RIGHT);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RIGHT);
    const auto deadline = std::chrono::steady_clock::now() + 1s;
    while (ui.iterate())
    {
        check(std::chrono::steady_clock::now() < deadline, "movement input completes within its tick");
        SDL_Delay(1);
    }
    runUi(ui, discardPresentationInput(input));
    runUi(ui, queuedSteeringRelease(input));
}

UiTask<void> environmentKeys(InputFixture& fixture)
{
    auto& env = fixture.preferences.environment;
    auto& input = fixture.input;
    auto press = [&](SDL_Keycode key)
    {
        SDL_Event e{ };
        e.type = SDL_EVENT_KEY_DOWN;
        e.key.key = key;
        input.enqueueEvent(e);
        e.key.repeat = true;
        input.enqueueEvent(e);
        e.type = SDL_EVENT_KEY_UP;
        e.key.repeat = false;
        input.enqueueEvent(e);
    };
    env.directory = "fixture";
    {
        std::jthread worker(
            [&]
            {
                for (auto k : { SDLK_F6, SDLK_F7, SDLK_F8, SDLK_F9, SDLK_F10 }) press(k);
            });
    }
    check(env.enabled && env.weather == Weather::Auto && env.light == Sunlight::Cycle,
        "The default day/night cycle must remain active until the UI processes the shortcut");
    enqueue(input.tasks(), SDL_EVENT_KEY_UP, SDLK_RETURN);
    check(co_await input.nextEvent(100ms), "expected a confirmation key");
    check(input.releasedKey() == SDLK_RETURN, "environment shortcuts leaked to gameplay");
    check(!env.enabled && env.weather == Weather::Clear && env.light == Sunlight::Golden && !env.reflections
            && !env.details,
        "each render setting changes once per press");
    check(fixture.display.environmentNotice.starts_with("F10") && fixture.display.environmentNotice.contains("F6")
            && fixture.display.environmentNoticeUntil > SDL_GetTicks(),
        "a disabled layer must explain how to enable the new setting");
    press(SDLK_F6);
    press(SDLK_F7);
    enqueue(input.tasks(), SDL_EVENT_KEY_UP, SDLK_RETURN);
    check(co_await input.nextEvent(100ms), "expected a confirmation after re-enabling the kit");
    check(env.enabled && env.weather == Weather::Rain && fixture.display.environmentNotice == "F7  天氣 雨",
        "the next weather choice must replace the previous notice");
    env.directory.clear();
    enqueue(input.tasks(), SDL_EVENT_KEY_UP, SDLK_F6);
    check(co_await input.nextEvent(100ms), "expected ordinary input without a kit");
    check(input.releasedKey() == SDLK_F6, "ordinary function key swallowed without a kit");
}

template <class T> UiTask<void> menuResult(UiTask<T> task, T& result) { result = co_await std::move(task); }

void settingsMenu()
{
    // A default Game reads relative paths. Keep the INI and palette in the test directory.
    namespace fs = std::filesystem;
    dragon_test::Scratch scratch;

    struct RestoreDirectory
    {
        fs::path original = fs::current_path();

        ~RestoreDirectory() { fs::current_path(original); }
    } restore;

    fs::current_path(scratch.dir);
    fs::create_directory("resource");
    std::ofstream("resource/mmap.col", std::ios::binary) << std::string(768, '\0');
    std::ofstream("kysmod.ini") << "[system]\nWALK_SPEED=23\n";
    for (bool enabled : { false, true })
    {
        InputFixture fixture;
        check(!fixture.preferences.walkSlowStart, "walking starts at normal speed by default");
        check(!fixture.preferences.showFps, "FPS overlay starts hidden");
        fixture.menus.readFiles();
        check(fixture.preferences.showFps == enabled, "FPS defaults off and persists when enabled");
        check(fixture.preferences.walkSlowStart == enabled && fixture.preferences.walkSpeed == 23,
            "slow start defaults off and persists independently of walk speed");
        auto& ui = fixture.input.tasks();
        ui.start(fixture.menus.menuSettings());
        check(ui.iterate(), "open settings");
        for (int i = 0; i < 10; ++i) enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_DOWN);
        enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
        enqueue(ui, SDL_EVENT_KEY_UP, SDLK_ESCAPE);
        check(!ui.iterate() && fixture.preferences.walkSlowStart != enabled, "toggle slow start from settings");
        ui.start(fixture.menus.menuSettings());
        check(ui.iterate(), "reopen settings");
        for (int i = 0; i < 2; ++i) enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_UP);
        enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
        enqueue(ui, SDL_EVENT_KEY_UP, SDLK_ESCAPE);
        check(!ui.iterate() && fixture.preferences.showFps != enabled, "toggle FPS from settings");
    }
    InputFixture restored;
    restored.menus.readFiles();
    check(!restored.preferences.walkSlowStart, "disabling slow start persists");
    check(!restored.preferences.showFps, "disabling FPS persists");

    auto& ui = restored.input.tasks();
    for (auto mode : { GrowthMode::Maximum, GrowthMode::Original })
    {
        ui.start(restored.menus.menuSettings());
        check(ui.iterate(), "open growth setting");
        for (int i = 0; i < 12; ++i) enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_DOWN);
        enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
        enqueue(ui, SDL_EVENT_KEY_UP, SDLK_ESCAPE);
        check(!ui.iterate() && getGrowthMode(restored.game.view()) == mode, "toggle growth without a submenu");
        INIReaderNormal ini;
        check(ini.loadFile("kysmod.ini") == 0 && ini.getString("rules", "growth_mode", "") == growthModeName(mode),
            "persist growth mode");
    }
    ui.start(restored.menus.menuSettings());
    check(ui.iterate(), "reopen settings");
    for (int i = 0; i < 14; ++i) enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_DOWN);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
    enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_DOWN);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
    enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_DOWN);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
    check(!ui.iterate(), "return follows the FPS setting");
    InputFixture graphics;
    graphics.menus.readFiles();
    check(graphics.preferences.expandGround == 1 && graphics.preferences.smooth == 1,
        "ground expansion persists without changing scaling");
    check(graphics.preferences.showFps, "FPS follows ground expansion");
}

void walkingControls()
{
    auto path = std::make_unique<WalkPath>();
    // The obstruction leaves several six-step paths. Only the route down
    // the first column and along the last row needs a single turn.
    auto road = [](int, int, int x, int y)
    {
        return x != 4 || y != 2;
    };
    path->plan({ 1, 1 }, { 4, 4 }, 6, false, road);
    int x = 1, y = 1;
    for (int d : { 1, 1, 1, 3, 3, 3 })
    {
        check(path->next(x, y) == d, "shortest route takes the fewest turns around a wall");
        x += WalkPath::dx[d];
        y += WalkPath::dy[d];
    }
    check(path->empty() && path->finishDirection() == -1, "ordinary clicks finish on the tile");
    path->plan({ 2, 2 }, { 4, 2 }, 6, true, road);
    check(path->next(2, 2) == 3 && path->empty() && path->finishDirection() == 3,
        "an occupied destination is approached and faced from next door");
    path->plan({ 2, 2 }, { 4, 2 }, 6, false, road);
    check(path->empty() && path->finishDirection() == -1, "an unreachable click clears the previous approach");
    path->plan({ 1, 1 }, { 2, 2 }, 6, false,
        [](int fromX, int, int x, int y)
        {
            return !(fromX == 2 && x == 2 && y == 2);
        });
    check(path->next(1, 1) == 1 && path->next(1, 2) == 3, "reconstruction respects directional height restrictions");

    MouseSteering mouse;
    mouse.press(100, -50, 10);
    check(!mouse.direction(0, 0, 100) && !mouse.release(169), "short presses stay clicks");
    mouse.press(100, -50, 10);
    check(mouse.untilHold(165) == 5 && mouse.release(170), "a hold ending between ticks cannot become a click");
    mouse.press(100, -50, 200);
    check(mouse.direction(0, 0, 360) == 0, "a sustained press starts steering");
    mouse.aim(100, 1);
    check(mouse.direction(0, 0, 370) == 0, "tiny motion across an axis preserves heading");
    mouse.aim(100, 50);
    check(mouse.direction(0, 0, 380) == 1, "deliberate motion changes heading");
    mouse.aim(0, 0);
    check(mouse.direction(0, 0, 390) == -1, "centering the pointer pauses movement");
    mouse.aim(-100, 50);
    check(mouse.direction(0, 0, 400) == 3, "leaving the center resumes steering");
    mouse.cancel();
    check(!mouse.direction(0, 0, 420) && mouse.release(420), "cancellation consumes the release");

    TravelCamera camera;
    camera.step(0, 1, 0, 10, false, true);
    check(camera.advance(100) && camera.shift().x == 9, "fast steering retains a partial pan");
    camera.step(1, 0, 0, 10, false, true);
    check(camera.advance(110) && camera.shift().x == -5, "steering turns blend from the last rendered offset");
    check(camera.advance(150) && camera.shift().x == 0 && camera.shift().y == 0, "stopping settles on the tile");
}

// Optional integration mode for the isolated saves produced by tools.playthrough.
void playthroughMenu(const char* gamePath, const char* slots)
{
    GameplayInputs inputs(9173);
    InputFixture fixture{ Game(gamePath, { }, &inputs, slots) };
    auto& ui = fixture.input.tasks();
    check(std::filesystem::equivalent(gameSlotDirectory(fixture.game.view()), slots), "use isolated desktop slots");
    fixture.callbacks.resetPresentation = []
    {
    };
    fixture.callbacks.playGuiGameEvents = [&]() -> UiTask<void>
    {
        fixture.game.advanceAutomatic({ 0 });
        co_return;
    };
    int transitions = 0;
    fixture.callbacks.changeMap = [&]() -> UiTask<void>
    {
        check(fixture.display.layers.empty(), "load picker closes before revealing the map");
        ++transitions;
        co_return;
    };
    for (int index = 0; index < 10; ++index)
    {
        PackedPosition pos{ };
        std::ifstream record(packedSlotPaths(slots, index + 1)[0], std::ios::binary);
        check(bool(record.read(reinterpret_cast<char*>(&pos), sizeof(pos))), "read expected position");
        int selected = -1;
        ui.start(menuResult(fixture.menus.menuLoadAtBeginning(), selected));
        check(ui.iterate(), "load menu opens");
        for (int row = 0; row < index; ++row) enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_DOWN);
        enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
        check(!ui.iterate() && selected == index, "load selected manual slot");
        check(transitions == index + 1, "each title load reveals the saved map once");
        const auto& state = fixture.game.state();
        const int scene = state.control.location == 0 ? -1 : state.exploration.currentScene;
        const auto& e = state.exploration;
        check(scene == pos.savedSceneIndex - 1 && state.random == 9173, "playthrough scene and RNG after menu load");
        check(e.worldX == pos.worldX && e.worldY == pos.worldY && e.worldFacing == pos.worldFacing,
            "world position after menu load");
        if (scene >= 0)
            check(e.sceneX == pos.sceneX && e.sceneY == pos.sceneY && e.sceneFacing == pos.shipFace,
                "scene position and facing after menu load");
        check(inputs.scriptClock() == 0 && inputs.scriptClock() == 1, "fixed clock restarts on each load");
    }
    // The final set ends in front of the formation leader. Exercise the short
    // desktop route separately from the six-member tactical CLI replay.
    auto& game = fixture.game;
    if (game.state().exploration.currentScene != 104) return;
    dragon_test::complete(game, game.interact().outcome);
    const auto prompt = std::get<ScriptChoiceDecision>(game.pendingDecision());
    dragon_test::complete(game, game.beginAction(AnswerScriptChoice{ prompt.id, 1 }));
    const auto roster = std::get<BattleRosterDecision>(game.pendingDecision());
    int mask = 0;
    ui.start(menuResult(fixture.menus.selectTeamMembers(), mask));
    check(ui.iterate(), "final roster menu opens");
    // All, then deselect Yang Guo, then start.
    for (size_t row = 0; row <= roster.entries.size() + 1; ++row)
    {
        if (row) enqueue(ui, SDL_EVENT_KEY_UP, SDLK_DOWN);
        if (!row || row > roster.entries.size() || roster.entries[row - 1].slot == 3)
            enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
    }
    check(!ui.iterate() && mask == 55, "final battle roster");
    dragon_test::complete(game, game.beginAction(AnswerBattleRoster{ roster.id, mask }));
    const auto turn = std::get<BattleCommandDecision>(game.pendingDecision());
    BattleCommand command;
    ui.start(menuResult(fixture.menus.selectGuiBattleCommand(turn.actor), command));
    check(ui.iterate(), "final battle menu opens");
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_UP);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
    check(!ui.iterate() && command.action == BattleAction::Auto, "confirm default auto modes");
    dragon_test::complete(game, game.beginAction(SubmitBattleAction{ turn.id, command }));
    check(game.state().control.location == 3, "desktop auto battle reaches the ending");
}

void sceneHandoff(const char* localGame)
{
    const auto* path = std::getenv("KYS_GAME");
    if (!path || !*path) path = localGame;
    if (!path || !std::filesystem::exists(std::filesystem::path(path) / "kysmod.ini")) return;
    InputFixture fixture{ Game(path) };
    auto& game = fixture.game;
    check(game.submitAndDrain(BeginNewGameAction{ 9173 }).accepted, "begin Dragon campaign");
    const auto name = std::get<CharacterNameDecision>(game.pendingDecision());
    check(game.submitAndDrain(AnswerCharacterName{ name.id, name.initial, false }).accepted, "accept name");
    const auto stats = std::get<StartingStatsDecision>(game.pendingDecision());
    check(game.submitAndDrain(AnswerStartingStats{ stats.id, true }).accepted, "accept stats");
    const auto events = game.advanceAutomatic({ 0 }).events;
    check(std::ranges::count_if(events,
              [](const auto& e)
              {
                  return std::holds_alternative<SceneEnteredEvent>(e);
              })
            == 1,
        "the opening already supplies a scene caption");
    check(game.navigate(31, 40).reached, "stand at the village gate");
    // Leave the fade out of this test so a pending wait after the exit
    // unambiguously belongs to the input loop. No wall-clock threshold.
    fixture.callbacks.driveGuiGameOperation = []() -> UiTask<void>
    {
        co_return;
    };
    int transitions = 0;
    fixture.callbacks.playGuiGameEvents = [&]() -> UiTask<void>
    {
        const auto step = game.advanceAutomatic();
        for (const auto& cue : step.events)
            if (const auto* fade = std::get_if<ScreenFadeEvent>(&cue))
            {
                check(fade->out && fade->travel, "a gate changes maps without a scripted blackout");
                ++transitions;
            }
        co_return;
    };
    GuiExplorationInput exploration{ game, fixture.render, fixture.input, fixture.menus, fixture.preferences,
        fixture.animation, fixture.audio, fixture.callbacks };
    auto& ui = fixture.input.tasks();
    int result = -1;
    const auto& pos = game.state().exploration;
    fixture.preferences.walkSpeed = 20;
    fixture.preferences.walkSpeed2 = 10;
    auto clickTwoTiles = [&](bool world)
    {
        const int speed = world ? fixture.preferences.walkSpeed : fixture.preferences.walkSpeed2;
        const int x = world ? pos.worldX : pos.sceneX;
        const auto& y = world ? pos.worldY : pos.sceneY;
        const int start = y;
        const int height = world ? 0 : game.state().campaign.sceneTiles[pos.currentScene][4][x][start - 2];
        exploration.reset();
        ui.start(world ? exploration.walk() : menuResult(exploration.walkInScene(), result));
        check(ui.iterate(), "ready for click walking");
        auto point = fixture.render.getPositionOnScreen(x, start - 2, x, start);
        point.x += groundCenter.x;
        point.y += groundCenter.y - height;
        if (world) point = fixture.render.worldView().onScreen(point);
        SDL_Event click{ };
        click.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        click.button.button = SDL_BUTTON_LEFT;
        click.button.x = float(point.x) * fixture.preferences.resolutionX / fixture.render.screenWidth();
        click.button.y = float(point.y) * fixture.preferences.resolutionY / fixture.render.screenHeight();
        const auto clicked = std::chrono::steady_clock::now();
        fixture.input.enqueueEvent(click);
        click.type = SDL_EVENT_MOUSE_BUTTON_UP;
        fixture.input.enqueueEvent(click);
        const auto end = clicked + 2s;
        for (int i = 1; i <= 2; ++i)
        {
            while (y != start - i && std::chrono::steady_clock::now() < end)
            {
                check(ui.iterate(), "click walking stays on the map");
                SDL_Delay(1);
            }
            check(y == start - i, world ? "world click walks up the road" : "scene click walks away from the gate");
            auto& camera = fixture.animation.camera;
            const auto frameTime = 200 * i;
            check(camera.advance(frameTime), "click starts a camera pan");
            TravelCamera keyboard;
            keyboard.step(0, -1, 0, speed, fixture.preferences.walkSlowStart && i == 1);
            keyboard.advance(frameTime);
            check(camera.shift().x == keyboard.shift().x && camera.shift().y == keyboard.shift().y,
                "click and keyboard pans agree on both opening and repeated strides");
            camera.advance(frameTime + 150);
        }
        const auto elapsed = std::chrono::steady_clock::now() - clicked;
        const auto opening = std::chrono::milliseconds(TravelCamera::firstStepTicks * speed);
        if (fixture.preferences.walkSlowStart)
            check(elapsed >= opening, "second step must wait for the opening stride");
        else
            check(elapsed >= std::chrono::milliseconds(speed) && elapsed < opening,
                "opting out uses normal timing from the first step");
        ui.stop();
    };
    auto steer = [&](bool world)
    {
        const auto& y = world ? pos.worldY : pos.sceneY;
        const int start = y;
        exploration.reset();
        ui.start(world ? exploration.walk() : menuResult(exploration.walkInScene(), result));
        check(ui.iterate(), "ready to steer");
        auto point = [&](uint32_t type, int tiles)
        {
            SDL_Event e{ };
            e.type = type;
            const float px = float(fixture.preferences.centerX + 18 * tiles) * fixture.preferences.resolutionX
                / fixture.render.screenWidth();
            const float py = float(fixture.preferences.centerY + 9 * tiles) * fixture.preferences.resolutionY
                / fixture.render.screenHeight();
            if (type == SDL_EVENT_MOUSE_MOTION)
            {
                e.motion.x = px;
                e.motion.y = py;
            }
            else
            {
                e.button.x = px;
                e.button.y = py;
                e.button.button = SDL_BUTTON_LEFT;
            }
            fixture.input.enqueueEvent(e);
        };
        auto walkUntil = [&](int target)
        {
            const auto limit = std::chrono::steady_clock::now() + 2s;
            while (y != target && std::chrono::steady_clock::now() < limit)
            {
                check(ui.iterate(), "steering stays on the map");
                SDL_Delay(1);
            }
            check(y == target, "holding continues to walk and follows cursor turns");
        };
        point(SDL_EVENT_MOUSE_BUTTON_DOWN, 8);
        walkUntil(start + 2);
        point(SDL_EVENT_MOUSE_MOTION, -8);
        walkUntil(start + 1);
        point(SDL_EVENT_MOUSE_BUTTON_UP, 1);
        const auto settle = std::chrono::steady_clock::now() + 100ms;
        while (std::chrono::steady_clock::now() < settle)
        {
            check(ui.iterate(), "steering release stays on the map");
            SDL_Delay(1);
        }
        check(y == start + 1, "releasing a hold stops without a destination click");
        ui.stop();
    };
    fixture.preferences.walkSlowStart = true;
    clickTwoTiles(false);
    check(game.navigate(31, 40).reached, "return to the gate to test normal starting speed");
    fixture.preferences.walkSlowStart = false;
    fixture.preferences.walkSpeed2 = 80;
    clickTwoTiles(false);
    fixture.preferences.walkSpeed2 = 10;
    steer(false);
    fixture.preferences.walkSlowStart = true;
    check(game.navigate(31, 40).reached, "return to the village gate");
    ui.start(menuResult(exploration.walkInScene(), result));
    const bool started = ui.iterate();
    const auto layers = fixture.display.layers.size();
    check(!fixture.display.hasOverlay(), "the scene cursor must not throttle live map lighting");
    {
        GuiLayer menu(fixture.display,
            []
            {
            });
        check(fixture.display.hasOverlay(), "a menu over the cursor must still slow map animation");
    }
    enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_RIGHT);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RIGHT);
    bool running = started;
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (running && layers == 1 && game.state().control.location == 1 && std::chrono::steady_clock::now() < deadline)
    {
        running = ui.iterate();
        if (game.state().control.location == 1) SDL_Delay(1);
    }
    ui.stop();
    check(started && layers == 1, "scene input adds only its cursor, never a second name and music cue");
    check(!running && result == 0 && game.state().control.location == 0,
        "the world receives control as soon as the scene exit finishes");
    check(fixture.display.layers.empty(), "scene cursor removed on exit");
    check(transitions == 1, "walking out should request a single map transition");
    check(!ScreenFadeEvent{ true }.travel && !ScreenFadeEvent{ false }.travel, "script fades still use black");

    check(game.navigate(235, 360).reached, "walk away from the village");
    clickTwoTiles(true);
    check(game.navigate(235, 360).reached, "return to the road to test normal starting speed");
    fixture.preferences.walkSlowStart = false;
    fixture.preferences.walkSpeed = 80;
    clickTwoTiles(true);
    fixture.preferences.walkSpeed = 20;
    check(pos.worldX == 235 && pos.worldY == 358, "stand two tiles outside the village");
    steer(true);
    check(game.navigate(235, 358).reached, "return after world steering");

    // Mouse motion can arrive between a key press and release in the same
    // poll. Hovering opposite the village must not redirect the keyboard step.
    ui.start(exploration.walk());
    check(ui.iterate(), "ready for world input");
    enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_LEFT);
    SDL_Event pointer{ };
    pointer.type = SDL_EVENT_MOUSE_MOTION;
    pointer.motion.x = float(fixture.preferences.resolutionX - 1);
    pointer.motion.y = float(fixture.preferences.resolutionY - 1);
    fixture.input.enqueueEvent(pointer);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_LEFT);
    const auto until = std::chrono::steady_clock::now() + 2s;
    while (game.state().control.location == 0 && pos.worldY == 358 && std::chrono::steady_clock::now() < until)
    {
        check(ui.iterate(), "world input loop must remain active");
        SDL_Delay(1);
    }
    ui.stop();
    check(game.state().control.location == 1 && pos.currentScene == 70 && transitions == 2,
        "pointer motion redirected a keyboard step away from the village entrance");

    // Unlock the yurt with the introduction letter. Its north approach and
    // the tile immediately inside its exit both use the Down arrow.
    game.navigate(31, 41);
    check(game.travel(36).reached, "walk to Qingcheng");
    game.advanceAutomatic();
    check(game.interact(4, 234).interacted, "give the letter to Yu Canghai");
    game.advanceAutomatic();
    game.navigate(45, 29);
    check(game.navigate(106, 50).reached, "approach the yurt from the north");
    game.advanceAutomatic();    // Discard the fades from setting up the route.
    transitions = 0;
    ui.start(exploration.walk());
    check(ui.iterate(), "ready to approach the yurt");
    auto down = [&](bool repeat)
    {
        SDL_Event arrow{ };
        arrow.type = SDL_EVENT_KEY_DOWN;
        arrow.key.key = SDLK_DOWN;
        arrow.key.repeat = repeat;
        fixture.input.enqueueEvent(arrow);
        if (repeat) enqueue(ui, SDL_EVENT_KEY_UP, SDLK_DOWN);
        // Hold the physical key until the game's own timer has walked the
        // remaining steps. Give queued repeats and releases a poll as well.
        const int before = transitions;
        const auto end = std::chrono::steady_clock::now() + 2s;
        for (int poll = 0; (poll < 8 || (!repeat && before == transitions)) && std::chrono::steady_clock::now() < end;
            ++poll)
        {
            ui.iterate();
            SDL_Delay(1);
        }
    };
    down(false);
    const bool entered = game.state().control.location == 1 && pos.currentScene == 6 && transitions == 1;
    down(true);
    const bool stayedInside
        = game.state().control.location == 1 && pos.sceneX == 38 && pos.sceneY == 20 && transitions == 1;
    down(false);
    const bool exited = game.state().control.location == 0 && transitions == 2;
    down(true);
    const bool stayedOutside
        = game.state().control.location == 0 && pos.worldX == 108 && pos.worldY == 50 && transitions == 2;
    SDL_Event hold{ };
    hold.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    hold.button.button = SDL_BUTTON_LEFT;
    hold.button.x = fixture.preferences.resolutionX * 0.3f;
    hold.button.y = fixture.preferences.resolutionY * 0.7f;
    fixture.input.enqueueEvent(hold);
    const auto limit = std::chrono::steady_clock::now() + 2s;
    while (transitions == 2 && std::chrono::steady_clock::now() < limit)
    {
        check(ui.iterate(), "steer toward yurt");
        SDL_Delay(1);
    }
    check(transitions == 3 && game.state().control.location == 1, "steering can enter a world entrance");
    hold.type = SDL_EVENT_MOUSE_BUTTON_UP;
    const int exitHeight = game.state().campaign.sceneTiles[pos.currentScene][4][39][20];
    hold.button.x = float(fixture.preferences.centerX - 18 + groundCenter.x) * fixture.preferences.resolutionX
        / fixture.render.screenWidth();
    hold.button.y = float(fixture.preferences.centerY + 9 + groundCenter.y - exitHeight)
        * fixture.preferences.resolutionY / fixture.render.screenHeight();
    fixture.input.enqueueEvent(hold);
    const auto settle = std::chrono::steady_clock::now() + 100ms;
    while (std::chrono::steady_clock::now() < settle)
    {
        check(ui.iterate(), "yurt waits for fresh input");
        SDL_Delay(1);
    }
    check(transitions == 3 && pos.sceneX == 38 && pos.sceneY == 20, "release over the exit cannot undo a map change");
    down(false);
    check(transitions == 4 && game.state().control.location == 0, "keyboard resumes after steering");
    ui.stop();
    check(entered, "Down enters the yurt");
    check(stayedInside, "a held arrow immediately walked back out of the yurt");
    check(exited, "a fresh press can exit");
    check(stayedOutside, "a held arrow immediately re-entered the yurt");

    // Pause at the first destination frame, before the scene autosave and walk loop.
    fixture.preferences.resolutionX = fixture.render.screenWidth();
    fixture.preferences.resolutionY = fixture.render.screenHeight();
    bool presenting = false;
    fixture.callbacks.driveGuiGameOperation = [&]() -> UiTask<void>
    {
        presenting = true;
        co_await fixture.input.nextEvent();
    };
    for (bool byList : { false, true })
    {
        presenting = false;
        ui.start(menuResult(byList ? fixture.menus.teleportByList() : fixture.menus.teleport(), result));
        check(ui.iterate() && !fixture.display.layers.empty(), "teleport picker opens");
        if (byList)
            enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
        else
        {
            SDL_Event click{ };
            click.type = SDL_EVENT_MOUSE_BUTTON_UP;
            click.button.button = SDL_BUTTON_LEFT;
            click.button.x = fixture.render.screenWidth() / 2.f;
            click.button.y = fixture.render.screenHeight() / 2.f;
            fixture.input.enqueueEvent(click);
        }
        check(ui.iterate() && presenting, "teleport starts destination presentation");
        check(fixture.display.layers.empty(), "teleport picker hidden during destination presentation");
        ui.stop();
    }
}

void menuInput()
{
    InputFixture fixture;
    fixture.preferences.resolutionX = fixture.render.screenWidth();
    fixture.preferences.resolutionY = fixture.render.screenHeight();
    auto& ui = fixture.input.tasks();
    auto& menus = fixture.menus;
    const std::string options[] = { "First", "Second", "Third", "Fourth", "Fifth" };
    const bool disabled[] = { false, true, false, false, false };
    int result = -2;
    auto open = [&](UiTask<int> task)
    {
        result = -2;
        ui.start(menuResult(std::move(task), result));
        check(ui.iterate(), "menu opens and awaits input");
    };
    auto pointer = [&](float x, float y, uint32_t type = SDL_EVENT_MOUSE_BUTTON_UP)
    {
        SDL_Event event{ };
        event.type = type;
        if (type == SDL_EVENT_MOUSE_MOTION)
        {
            event.motion.x = x;
            event.motion.y = y;
        }
        else
        {
            event.button.button = SDL_BUTTON_LEFT;
            event.button.x = x;
            event.button.y = y;
        }
        fixture.input.enqueueEvent(event);
    };

    open(menus.commonMenu(100, 100, 100, options));
    // The HD rows have a nine-unit inset and a 28-unit pitch.
    pointer(110, 138);
    check(!ui.iterate() && result == 1, "basic menu selects the clicked row without preceding motion");
    open(menus.commonMenu(100, 100, 100, options, 2));
    pointer(110, 108);
    check(ui.iterate() && result == -2, "a tap on the frame must not activate the first row");
    pointer(110, 136);
    check(!ui.iterate() && result == 0, "last pixel of the first menu row still selects it");
    open(menus.commonMenu(100, 100, 100, options, 2));
    pointer(20, 20);
    check(ui.iterate() && result == -2, "a click outside the basic menu leaves it open");
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
    check(!ui.iterate() && result == 2, "keyboard confirmation preserves the selected row");

    const std::span<const std::string, 2> pair(options, 2);
    open(menus.commonMenu2(100, 100, 100, pair));
    pointer(110, 110, SDL_EVENT_MOUSE_MOTION);
    pointer(175, 110);
    check(!ui.iterate() && result == 1, "horizontal menu uses click coordinates instead of the earlier hover");
    open(menus.commonMenu2(100, 100, 100, pair));
    pointer(200, 110);
    check(ui.iterate(), "horizontal menu rejects its outside edge");
    pointer(175, 110, SDL_EVENT_MOUSE_MOTION);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
    check(!ui.iterate() && result == 1, "horizontal hover and keyboard confirmation still work");

    open(menus.commonGridMenu(100, 100, 2, 50, 2, options, disabled));
    pointer(175, 110);
    check(ui.iterate() && result == -2, "clicking a disabled grid item cannot activate the prior selection");
    pointer(110, 132);
    check(!ui.iterate() && result == 2, "grid menu selects the clicked cell without preceding motion");
    open(menus.commonGridMenu(100, 100, 2, 50, 2, options));
    enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_PAGEDOWN);
    check(ui.iterate(), "grid menu scrolls to its next page");
    pointer(175, 132);
    pointer(110, 147);
    check(ui.iterate() && result == -2, "grid menu rejects empty cells and padding below the visible rows");
    pointer(175, 110);
    check(!ui.iterate() && result == 3, "grid click selection includes the current scroll offset");

    auto finger = [](Uint32 type, float x, float y, SDL_FingerID id = 1, Uint64 time = 1)
    {
        SDL_Event event{ };
        event.type = type;
        event.tfinger.timestamp = time;
        event.tfinger.fingerID = id;
        event.tfinger.x = x / 800;
        event.tfinger.y = y / 450;
        return event;
    };
    auto tap = [&](float x, float y, Uint64 duration = 0)
    {
        fixture.input.enqueueEvent(finger(SDL_EVENT_FINGER_DOWN, x, y));
        fixture.input.enqueueEvent(finger(SDL_EVENT_FINGER_UP, x, y, 1, 1 + duration));
    };
    TouchInput gestures;
    auto send = [&](Uint32 type, float x, float y, SDL_FingerID id = 1)
    {
        return gestures.finger(finger(type, x, y, id).tfinger, 800, 450, true);
    };
    {
        auto world = gestures.enter(TouchMode::World);
        send(SDL_EVENT_FINGER_DOWN, 100, 100);
        check(send(SDL_EVENT_FINGER_MOTION, 150, 100).key.key == SDLK_RIGHT && gestures.moving(),
            "left-side drag steers continuously");
        check(send(SDL_EVENT_FINGER_DOWN, 300, 100, 2).type == SDL_EVENT_KEY_UP && !gestures.moving(),
            "pinch releases stick movement");
        auto pinch = translateUiAction(send(SDL_EVENT_FINGER_MOTION, 390, 100, 2), { .worldZoom = true });
        check(pinch.kind == UiActionKind::Zoom && pinch.dy == 1, "pinch out zooms the world");
        check(!send(SDL_EVENT_FINGER_UP, 150, 100).type && !send(SDL_EVENT_FINGER_UP, 390, 100, 2).type,
            "pinch never becomes a walk command");
        auto dialogue = gestures.enter(TouchMode::Dialogue);
        send(SDL_EVENT_FINGER_DOWN, 300, 100);
        check(gestures.confirming(), "dialogue accepts sustained touch");
        check(!send(SDL_EVENT_FINGER_CANCELED, 300, 100).type && !gestures.confirming(),
            "cancelled touch does not advance dialogue");
    }
    check(gestures.mode == TouchMode::Title, "nested controls restore the parent screen");
    fixture.preferences.cellPhone = 1;
    ui.start(menuResult(menus.key(), result));
    check(ui.iterate(), "waiting for a phone dialogue tap");
    tap(760, 45);
    check(!ui.iterate() && result == SDLK_SPACE, "top-right taps use the normal dialogue action");
    open(menus.commonGridMenu(100, 100, 2, 50, 2, options));
    fixture.input.enqueueEvent(finger(SDL_EVENT_FINGER_DOWN, 175, 142));
    fixture.input.enqueueEvent(finger(SDL_EVENT_FINGER_MOTION, 175, 110));
    fixture.input.enqueueEvent(finger(SDL_EVENT_FINGER_UP, 175, 110));
    check(ui.iterate() && result == -2, "phone grid swipes scroll without selecting");
    tap(175, 110);
    check(!ui.iterate() && result == 3, "tap selects the scrolled grid cell");
    open(menus.commonGridMenu(100, 100, 2, 50, 2, options));
    enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_RIGHT);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
    check(!ui.iterate() && result == 1, "phone-mode grid keeps keyboard navigation and confirmation");
    check(fixture.display.layers.empty(), "finished menus release their paint layers");

    fixture.preferences.cellPhone = 0;
    std::vector<std::string> longList(27, "Entry");
    open(menus.commonMenu(100, 34, 100, longList, 26));
    pointer(115, 42);
    check(!ui.iterate() && result == 13, "pointer selects first visible row after scrolling");
    open(menus.commonMenu(100, 34, 100, longList));
    enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_UP);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
    check(!ui.iterate() && result == 26, "wrapped keyboard selection reaches the last row");

    GuiBattleAim request{ 0, 32, 32, 3 };
    GuiBattleAimResult aim;
    auto chooseTile = [&]() -> UiTask<void>
    {
        aim = co_await menus.selectGuiBattleAim(request);
    };
    ui.start(chooseTile());
    check(ui.iterate(), "waiting for a target");
    pointer(600, 280);
    check(ui.iterate(), "a tap outside the range does not commit the old target");
    pointer(382, 216);
    check(!ui.iterate() && aim.accepted && aim.x == 32 && aim.y == 31,
        "upper left tile accepts a direct click without prior motion");
    check(!fixture.display.background, "targeting releases the battle background");

    ui.start(chooseTile());
    check(ui.iterate(), "touch targeting opens");
    tap(382, 216, SDL_MS_TO_NS(500));
    check(ui.iterate() && fixture.input.touch.mode == TouchMode::Menu, "long press opens inspection");
    tap(382, 216);
    check(ui.iterate() && fixture.input.touch.mode == TouchMode::Target, "dismiss inspection without aiming");
    tap(382, 216);
    check(ui.iterate(), "first tap previews");
    tap(418, 234);
    check(ui.iterate(), "moving the preview does not confirm");
    tap(418, 234);
    check(!ui.iterate() && aim.accepted && aim.x == 32 && aim.y == 33, "second tap confirms the same tile");

    request.selection.distance[31][32] = -1;
    check(!request.selectable(31, 32) && request.selectable(32, 29) && !request.selectable(32, 28),
        "Both the range and blocked cells constrain the movement preview");
    request.area = 1;
    check(request.selectable(31, 32) && !request.selectable(32, 32) && !request.selectable(31, 31),
        "Directional attacks select one of four adjacent tiles");
    request.area = 2;
    check(request.selectable(63, 63) && !request.selectable(-1, 32) && !request.selectable(32, 64),
        "A fixed cross allows inspection anywhere on the field");
    const auto effect = [](ItemEffect id, int delta)
    {
        return itemEffectColor(ItemEffects[itemEffectIndex(id)], delta);
    };
    check(effect(ItemEffect::Poison, -1) == ui::recovery && effect(ItemEffect::Injury, 1) == ui::wounded
            && effect(ItemEffect::Attack, 1) == ui::recovery && effect(ItemEffect::Speed, -1) == ui::wounded,
        "Use the same benefit and penalty colours for status and item changes");
}

void frameOwnership()
{
    UiLoop owner, other;
    for (const bool active : { false, true })
    {
        if (active)
        {
            owner.start(owner.nextFrame());
            owner.iterate();
        }
        other.start(owner.nextFrame());
        bool rejected = false;
        try
        {
            other.iterate();
        } catch (const std::logic_error&) { rejected = true; }
        check(rejected, "frame waits reject a foreign executor, including while the owning loop is running");
        other.stop();
        owner.stop();
    }
}

void inputLifecycle()
{
    InputFixture fixture;
    auto& input = fixture.input;
    auto& ui = input.tasks();
    bool destroyed = false;
    ui.start(waiting(ui, destroyed));
    check(ui.iterate(), "lifecycle test keeps a root suspended");
    for (const auto type : { SDL_EVENT_DID_ENTER_BACKGROUND, SDL_EVENT_DID_ENTER_FOREGROUND })
    {
        SDL_Event event{ };
        event.type = type;
        input.setEventType(SDL_EVENT_USER);
        input.enqueueEvent(event);
        check(ui.iterate() && input.event().type == SDL_EVENT_USER,
            "SDL-thread lifecycle handling is immediate and is not replayed through the UI queue");
        std::jthread worker(
            [&]
            {
                input.enqueueEvent(event);
            });
        worker.join();
        check(input.event().type == SDL_EVENT_USER, "worker lifecycle delivery leaves UI-owned state untouched");
        check(ui.iterate() && input.event().type == type, "worker lifecycle delivery runs through the UI executor");
    }
    ui.stop();
    check(destroyed, "lifecycle notifications leave the suspended root cancellable");
}

UiTask<void> closeFlow(GuiInput& input, bool& destroyed)
{
    Lifetime lifetime{ destroyed };
    co_await input.nextEvent();
}

void repeatedClose()
{
    InputFixture fixture;
    auto& input = fixture.input;
    auto& ui = input.tasks();
    input.setQuitHandler(
        [&]
        {
            return fixture.menus.quitConfirm();
        });
    bool destroyed = false;
    ui.start(closeFlow(input, destroyed));
    check(ui.iterate(), "close test keeps a root suspended");
    enqueue(ui, SDL_EVENT_QUIT);
    check(ui.iterate() && !fixture.display.layers.empty(), "first close opens a confirmation");
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_ESCAPE);
    check(ui.iterate() && fixture.display.layers.empty(), "cancelling close removes the prompt");
    enqueue(ui, SDL_EVENT_QUIT);
    check(ui.iterate(), "close confirmation can be reopened");
    enqueue(ui, SDL_EVENT_QUIT);
    bool exited = false;
    try
    {
        ui.iterate();
    } catch (const GuiExit&) { exited = true; }
    check(exited && destroyed && fixture.display.layers.empty(), "a second close exits and unwinds modal layers");
}

int main(int argc, char** argv)
{
    try
    {
        check(SDL_Init(SDL_INIT_EVENTS), "initialize SDL events");
        if (argc == 4 && std::string_view(argv[1]) == "--playthrough")
        {
            playthroughMenu(argv[2], argv[3]);
            SDL_Quit();
            std::cout << "Loaded all ten playthrough saves through the desktop menu\n";
            return 0;
        }
        actionTranslation();
        callbackLifecycle();
        inputWaits();
        idleMovement();
        settingsMenu();
        walkingControls();
        sceneHandoff(argc > 1 ? argv[1] : nullptr);
        {
            InputFixture fixture;
            runUi(fixture.input.tasks(), environmentKeys(fixture));
        }
        menuInput();
        frameOwnership();
        sdlPacedFrames();
        inputLifecycle();
        repeatedClose();
        {
            UiLoop ui;
            runUi(ui, concurrentFlow(ui));
            runUi(ui, timeoutFlow(ui));
            runUi(ui, workerFlow(ui));
            runUi(ui, ignoreAnimationInput(ui));
            runUi(ui, immediateAnimationInput(ui));
        }
        for (bool timer : { false, true })
        {
            bool destroyed = false;
            UiLoop* active = nullptr;
            UiLoop ui(
                [&](SDL_Event event)
                {
                    active->cancel();
                    return event;
                });
            active = &ui;
            key(SDLK_ESCAPE);
            try
            {
                runUi(ui, timer ? delayed(ui, destroyed) : waiting(ui, destroyed));
                throw std::runtime_error("cancellation must be reported");
            } catch (const asio::system_error& error)
            {
                check(error.code() == asio::error::operation_aborted, "cancellation reports operation_aborted");
            }
            check(destroyed, "cancellation destroys frame-local rendering guards");
            runUi(ui, ui.delay(0ms));
        }
        {
            bool destroyed = false;
            UiLoop ui(
                [](SDL_Event) -> SDL_Event
                {
                    throw std::runtime_error("window failure");
                });
            key(SDLK_ESCAPE);
            try
            {
                runUi(ui, waiting(ui, destroyed));
            } catch (const std::runtime_error& error)
            {
                check(std::string(error.what()) == "window failure", "event-handler failure is preserved");
            }
            check(destroyed, "event-handler failure unwinds the suspended flow");
            runUi(ui, ui.delay(0ms));
        }
        {
            UiLoop ui;
            runUi(ui, modalParent(ui));
            int frames = 0;
            ui.setFrameHandler(
                [&]
                {
                    if (++frames == 5) key(SDLK_RETURN);
                });
            runUi(ui, frameFlow(ui, frames));
            runUi(ui, ui.nextFrame());
            check(frames > 5, "the session executor can enter another root flow");
        }
        SDL_Quit();
        std::cout << "UI coroutine regressions passed\n";
        return 0;
    } catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        SDL_Quit();
        return 1;
    }
}

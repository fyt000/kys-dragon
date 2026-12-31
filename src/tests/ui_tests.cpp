#include "kys_ui.h"
#include "kys_menu_cursor.h"
#include "kys_walk_input.h"
#include "kys_walk_path.h"
#include "kys_item_fields.h"
#include "kys_ui_actions.h"
#include "kys_backend.h"
#include "kys_random.h"
#include "kys_rules.h"
#include "INIReader.h"
#include "kys_save_slots.h"
#include "kys_gui_context.h"
#include "kys_gui_settings.h"
#include "kys_main.h"
#include "kys_gui_utils.h"
#include "dragon_fixture.h"
#include "sdl_events.h"
#include <catch2/catch_session.hpp>
#include <catch2/matchers/catch_matchers_predicate.hpp>
#include <asio/experimental/awaitable_operators.hpp>
#include <asio/post.hpp>
#include <asio/this_coro.hpp>
#include <asio/use_awaitable.hpp>
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace kysppc;
using namespace std::chrono_literals;
using namespace asio::experimental::awaitable_operators;

using dragon_test::SdlEvents;

namespace
{
const char* gamePath = dragon_test::gameDirectory();
const char* playthroughSlots = nullptr;
}

void key(SDL_Keycode code)
{
    SDL_Event event{ };
    event.type = SDL_EVENT_KEY_UP;
    event.key.key = code;
    UNSCOPED_INFO("queue test input");
    REQUIRE((SDL_PushEvent(&event)));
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
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    for (;;)
    {
        SDL_Event event;
        while (SDL_PollEvent(&event)) ui.enqueueEvent(event);
        if (!ui.iterate()) return;
        if (std::chrono::steady_clock::now() >= deadline) FAIL("UI flow did not finish within the test budget");
        SDL_Delay(1);
    }
}

TEST_CASE_METHOD(SdlEvents, "Gameplay actions translate to UI controls", "[ui]")
{
    SDL_Event event{ };
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.key = SDLK_RETURN;
    UNSCOPED_INFO("confirm waits for release");
    REQUIRE(translateUiAction(event).kind == UiActionKind::None);
    event.type = SDL_EVENT_KEY_UP;
    UNSCOPED_INFO("Return confirms");
    REQUIRE(translateUiAction(event).kind == UiActionKind::Confirm);
    event.key.key = SDLK_SPACE;
    UNSCOPED_INFO("Space confirms");
    REQUIRE(translateUiAction(event).kind == UiActionKind::Confirm);
    event.key.key = SDLK_KP_ENTER;
    UNSCOPED_INFO("keypad Enter confirms");
    REQUIRE(translateUiAction(event).kind == UiActionKind::Confirm);
    event.key.key = SDLK_UP;
    UNSCOPED_INFO("menu navigation ignores arrow release");
    REQUIRE(translateUiAction(event).kind == UiActionKind::None);
    UNSCOPED_INFO("release navigation retains direction");
    REQUIRE(translateUiAction(event, { .navigation = UiNavigation::Release }).dy == -1);
    UNSCOPED_INFO("exploration gets movement release");
    REQUIRE(translateUiAction(event, { .navigation = UiNavigation::Movement }).kind == UiActionKind::StopMoving);
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.repeat = true;
    const auto move = translateUiAction(event);
    UNSCOPED_INFO("menu navigation retains key repeat");
    REQUIRE((move.kind == UiActionKind::Navigate && move.dy == -1 && move.repeat));
    UNSCOPED_INFO("OS key repeat must not start a second walk after a map change");
    REQUIRE(translateUiAction(event, { .navigation = UiNavigation::Movement }).kind == UiActionKind::None);
    event.type = SDL_EVENT_KEY_UP;
    event.key.key = SDLK_RETURN;
    UNSCOPED_INFO("exploration binds activation to interaction");
    REQUIRE(translateUiAction(event, { .enter = UiActionKind::Interact }).kind == UiActionKind::Interact);
    event.key.key = SDLK_ESCAPE;
    UNSCOPED_INFO("Escape cancels");
    REQUIRE(translateUiAction(event).kind == UiActionKind::Cancel);
    event = { };
    event.type = SDL_EVENT_MOUSE_BUTTON_UP;
    event.button.button = SDL_BUTTON_RIGHT;
    UNSCOPED_INFO("right click shares cancellation");
    REQUIRE(translateUiAction(event).kind == UiActionKind::Cancel);
    event.button.button = SDL_BUTTON_LEFT;
    event.button.x = 600;
    event.button.y = 240;
    const auto point = translateUiAction(event, { }, 0.5f, 0.5f);
    UNSCOPED_INFO("pointer confirmation retains scaled event coordinates");
    REQUIRE((point.kind == UiActionKind::Confirm && point.fromPointer() && point.x == 300 && point.y == 120));
    UNSCOPED_INFO("exploration keeps pointer targeting distinct");
    REQUIRE(translateUiAction(event, { .primary = UiActionKind::Point }).kind == UiActionKind::Point);
    const UiBindings walk{ .navigation = UiNavigation::Movement, .primary = UiActionKind::Point };
    event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    auto down = translateUiAction(event, walk, 0.5f, 0.5f);
    UNSCOPED_INFO("scaled steering press");
    REQUIRE((down.kind == UiActionKind::PointerDown && down.x == 300 && down.y == 120));
    UNSCOPED_INFO("menus still wait for release");
    REQUIRE(translateUiAction(event).kind == UiActionKind::None);
    event.button.which = SDL_TOUCH_MOUSEID;
    UNSCOPED_INFO("a touchscreen tap cannot start mouse steering");
    REQUIRE(translateUiAction(event, walk).kind == UiActionKind::None);
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.x = 600;
    event.motion.y = 240;
    UNSCOPED_INFO("pointer motion uses the same UI space");
    REQUIRE(translateUiAction(event, { }, 0.5f, 0.5f).x == 300);
    event = { };
    event.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    UNSCOPED_INFO("focus loss reaches movement controls");
    REQUIRE(translateUiAction(event).kind == UiActionKind::FocusLost);

    const UiBindings map{ .navigation = UiNavigation::Movement, .worldZoom = true };
    event = { };
    event.type = SDL_EVENT_KEY_DOWN;
    for (auto key : { SDLK_EQUALS, SDLK_PLUS, SDLK_KP_PLUS, SDLK_MINUS, SDLK_KP_MINUS, SDLK_0, SDLK_KP_0 })
    {
        event.key.key = key;
        const auto zoom = translateUiAction(event, map);
        const int step = key == SDLK_0 || key == SDLK_KP_0 ? 0 : key == SDLK_MINUS || key == SDLK_KP_MINUS ? -1 : 1;
        UNSCOPED_INFO("Zoom in, zoom out and reset are distinct");
        REQUIRE((zoom.kind == UiActionKind::Zoom && zoom.dy == step));
        UNSCOPED_INFO("Zoom keys are scoped to world travel");
        REQUIRE(translateUiAction(event).kind == UiActionKind::None);
    }
    event.key.repeat = true;
    UNSCOPED_INFO("Holding a key cannot skip a zoom level");
    REQUIRE(translateUiAction(event, map).kind == UiActionKind::None);
    event = { };
    event.type = SDL_EVENT_MOUSE_WHEEL;
    event.wheel.integer_y = 1;
    UNSCOPED_INFO("Mouse wheel zooms in");
    REQUIRE((translateUiAction(event, map).kind == UiActionKind::Zoom && translateUiAction(event, map).dy == 1));
    UNSCOPED_INFO("Menus ignore wheel zoom");
    REQUIRE(translateUiAction(event).kind == UiActionKind::None);
    event.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;
    UNSCOPED_INFO("Respect reversed wheel direction");
    REQUIRE(translateUiAction(event, map).dy == -1);
    event.wheel.integer_y = 0;
    UNSCOPED_INFO("An incomplete wheel tick cannot reset the view");
    REQUIRE(translateUiAction(event, map).kind == UiActionKind::None);
}

UiTask<int> sequentialFlow(UiLoop& ui, bool& backgroundFinished, std::thread::id main)
{
    auto event = co_await ui.nextEvent();
    UNSCOPED_INFO("input resumes on the SDL thread");
    REQUIRE(std::this_thread::get_id() == main);
    UNSCOPED_INFO("a sibling task runs while the UI awaits input");
    REQUIRE(backgroundFinished);
    UNSCOPED_INFO("the awaited event retains its value");
    REQUIRE((event && event->value.key.key == SDLK_RETURN));
    co_await ui.delay(1ms);
    co_return 7;
}

UiTask<void> producer(UiLoop& ui, bool& finished)
{
    // Both sibling tasks have started by the next SDL frame.
    co_await ui.nextFrame();
    finished = true;
    key(SDLK_RETURN);
}

UiTask<void> concurrentFlow(UiLoop& ui)
{
    bool finished = false;
    const auto result = co_await (sequentialFlow(ui, finished, std::this_thread::get_id()) && producer(ui, finished));
    UNSCOPED_INFO("nested awaitable returns a result");
    REQUIRE(result == 7);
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
    UNSCOPED_INFO("an input timeout does not return stale input");
    REQUIRE(!event);
    key(SDLK_SPACE);
    event = co_await ui.nextEvent();
    UNSCOPED_INFO("timed-out waiter does not steal later input");
    REQUIRE((event && event->value.key.key == SDLK_SPACE));
}

UiTask<void> workerFlow(UiLoop& ui)
{
    const auto main = std::this_thread::get_id();
    auto event = co_await ui.nextEvent();
    UNSCOPED_INFO("an off-thread SDL callback posts input to the UI executor");
    REQUIRE((event && event->value.key.key == SDLK_SPACE));
    UNSCOPED_INFO("worker completion does not move the UI to a worker");
    REQUIRE(main == std::this_thread::get_id());
}

TEST_CASE_METHOD(SdlEvents, "Worker input resumes on the SDL thread", "[ui]")
{
    UiLoop ui;
    ui.start(workerFlow(ui));
    UNSCOPED_INFO("the input waiter must be suspended before delivery");
    REQUIRE(ui.iterate());
    std::jthread worker(
        [&ui]
        {
            SDL_Event event{ };
            event.type = SDL_EVENT_KEY_UP;
            event.key.key = SDLK_SPACE;
            ui.enqueueEvent(event);
        });
    worker.join();
    UNSCOPED_INFO("the next UI iteration consumes the posted input");
    REQUIRE(!ui.iterate());
}

UiTask<void> modalChild(UiLoop& ui)
{
    key(SDLK_SPACE);
    auto event = co_await ui.nextEvent();
    UNSCOPED_INFO("modal screen owns its input");
    REQUIRE((event && event->value.key.key == SDLK_SPACE));
}

UiTask<void> modalParent(UiLoop& ui)
{
    co_await modalChild(ui);
    key(SDLK_RETURN);
    auto event = co_await ui.nextEvent();
    UNSCOPED_INFO("modal input does not leak to its parent");
    REQUIRE((event && event->value.key.key == SDLK_RETURN));
}

UiTask<void> frameFlow(UiLoop& ui, int& frames, bool& waitingForInput)
{
    const int before = frames;
    co_await ui.delay(40ms);
    UNSCOPED_INFO("session frames continue during timers");
    REQUIRE(frames > before);
    const int waiting = frames;
    waitingForInput = true;
    auto event = co_await ui.nextEvent();
    waitingForInput = false;
    UNSCOPED_INFO("session frames continue while a modal waits for input");
    REQUIRE((frames > waiting && event));
    co_await ui.nextFrame();
}

TEST_CASE_METHOD(SdlEvents, "SDL paces animation frames", "[ui]")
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
        UNSCOPED_INFO("SDL-paced loop completes on the last requested frame");
        REQUIRE(ui.iterate() == (i < 4));
        UNSCOPED_INFO("one frame per SDL callback, including fast refreshes");
        REQUIRE((frames == i + 1 && resumed == i));
    }
}

UiTask<void> ignoreAnimationInput(UiLoop& ui)
{
    key(SDLK_SPACE);
    co_await ui.delay(12ms);
    UNSCOPED_INFO("animation input cannot dismiss a later dialogue");
    REQUIRE(!(co_await ui.nextEvent(1ms)));
}

UiTask<void> immediateAnimationInput(UiLoop& ui)
{
    key(SDLK_SPACE);
    co_await ui.nextFrame();
    UNSCOPED_INFO("presenting a frame yields to queued animation input before opening the next dialogue");
    REQUIRE(!(co_await ui.nextEvent(1ms)));
}

UiTask<void> queuedInput(UiLoop& ui, bool& started)
{
    started = true;
    auto first = co_await ui.nextEvent();
    auto second = co_await ui.nextEvent();
    auto third = co_await ui.nextEvent();
    UNSCOPED_INFO("batched callback events resume consumers in order and own text bytes");
    REQUIRE((first && first->value.key.key == SDLK_RETURN && second && second->text == "copied"));
    UNSCOPED_INFO("short and heap-backed text both survive queue moves and later deliveries");
    REQUIRE((std::string_view(second->borrowed().text.text) == "copied" && third
        && std::string_view(third->borrowed().text.text) == std::string(256, 'a')));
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

TEST_CASE_METHOD(SdlEvents, "Application callbacks follow the SDL lifecycle", "[ui]")
{
    UiLoop ui;
    ui.start(ui.delay(0ms));
    UNSCOPED_INFO("zero duration completes without waiting for a platform frame");
    REQUIRE(!ui.iterate());
    bool started = false;
    ui.start(queuedInput(ui, started));
    UNSCOPED_INFO("starting returns before the platform begins iterating");
    REQUIRE(!started);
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
    std::string longText(256, 'a');
    event.text.text = longText.c_str();
    ui.enqueueEvent(event);
    longText.assign(256, 'b');
    while (ui.iterate()) { }
    UNSCOPED_INFO("platform iteration starts the root flow");
    REQUIRE(started);

    bool destroyed = false;
    ui.start(waiting(ui, destroyed));
    UNSCOPED_INFO("a suspended root returns control to the platform");
    REQUIRE(ui.iterate());
    ui.stop();
    UNSCOPED_INFO("platform shutdown unwinds the flow before destroying its owners");
    REQUIRE(destroyed);

    int steps = 0, frames = 0;
    destroyed = false;
    ui.setFrameHandler(
        [&]
        {
            ++frames;
        });
    ui.start(busyFlow(steps, destroyed));
    UNSCOPED_INFO("continuously ready work cannot prevent a frame or return to SDL");
    REQUIRE((ui.iterate() && steps > 0 && frames > 0));
    ui.stop();
    UNSCOPED_INFO("busy work is cancelled during platform shutdown");
    REQUIRE(destroyed);
}

struct InputFixture
{
    Game game;
    GuiPreferences preferences;
    AudioPlayer audio;
    GuiAnimationState animation;
    GuiDisplayState display;
    GuiRenderer render{ game.view(), display, animation, preferences };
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
    UNSCOPED_INFO("quit confirmation awaits its own input");
    REQUIRE(co_await input.nextEvent());
    UNSCOPED_INFO("quit confirmation can be declined");
    REQUIRE(input.event().key.key == SDLK_ESCAPE);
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
    UNSCOPED_INFO("zero-speed movement retains the press");
    REQUIRE(co_await input.nextEvent(1ms));
    UNSCOPED_INFO("movement press stays first");
    REQUIRE(input.event().type == SDL_EVENT_KEY_DOWN);
    UNSCOPED_INFO("zero-speed movement retains the release");
    REQUIRE(co_await input.nextEvent(1ms));
    UNSCOPED_INFO("movement release stays second");
    REQUIRE(input.event().type == SDL_EVENT_KEY_UP);
}

UiTask<void> discardPresentationInput(GuiInput& input)
{
    enqueue(input.tasks(), SDL_EVENT_KEY_UP, SDLK_SPACE);
    co_await input.delay(0ms);
    UNSCOPED_INFO("zero-duration presentation shows a frame and discards animation input");
    REQUIRE(!co_await input.nextEvent(1ms));
}

UiTask<void> idleMove(GuiInput& input, uint32_t type)
{
    co_await input.waitWhileIdle(1h);
    UNSCOPED_INFO("idle wakeup retained the movement command");
    REQUIRE(co_await input.nextEvent(1ms));
    UNSCOPED_INFO("movement reaches exploration unchanged");
    REQUIRE(input.event().type == type);
}

UiTask<void> idleHover(GuiInput& input)
{
    co_await input.waitWhileIdle(1h);
    UNSCOPED_INFO("exploration retains only the latest consecutive hover");
    REQUIRE((
        co_await input.nextEvent(1ms) && input.event().type == SDL_EVENT_MOUSE_MOTION && input.event().motion.x == 20));
    UNSCOPED_INFO("motion must not displace a key release");
    REQUIRE((co_await input.nextEvent(1ms) && input.event().type == SDL_EVENT_KEY_UP));
    UNSCOPED_INFO("hover after a key stays after it");
    REQUIRE((
        co_await input.nextEvent(1ms) && input.event().type == SDL_EVENT_MOUSE_MOTION && input.event().motion.x == 30));
    UNSCOPED_INFO("a click follows the last hover");
    REQUIRE((co_await input.nextEvent(1ms) && input.event().type == SDL_EVENT_MOUSE_BUTTON_UP));
}

TEST_CASE_METHOD(SdlEvents, "Held movement resumes from idle", "[ui]")
{
    InputFixture fixture;
    auto& input = fixture.input;
    auto& ui = input.tasks();
    for (auto type : { SDL_EVENT_KEY_DOWN, SDL_EVENT_MOUSE_BUTTON_UP })
    {
        ui.start(idleMove(input, type));
        UNSCOPED_INFO("idle exploration suspends");
        REQUIRE(ui.iterate());
        SDL_Event event{ };
        event.type = type;
        if (type == SDL_EVENT_KEY_DOWN)
            event.key.key = SDLK_DOWN;
        else
            event.button.button = SDL_BUTTON_LEFT;
        input.enqueueEvent(event);
        UNSCOPED_INFO("first step or click wakes exploration on the next SDL iteration");
        REQUIRE(!ui.iterate());
    }
    SDL_Event pointer{ };
    pointer.type = SDL_EVENT_MOUSE_MOTION;
    pointer.motion.x = 10;
    ui.start(idleHover(input));
    UNSCOPED_INFO("idle hover suspends");
    REQUIRE(ui.iterate());
    fixture.display.frameRequested = false;
    input.enqueueEvent(pointer);
    UNSCOPED_INFO("hover requests a frame before the idle deadline");
    REQUIRE((ui.iterate() && fixture.display.frameRequested));
    pointer.motion.x = 20;
    input.enqueueEvent(pointer);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RIGHT);
    pointer.motion.x = 30;
    input.enqueueEvent(pointer);
    SDL_Event click{ };
    click.type = SDL_EVENT_MOUSE_BUTTON_UP;
    click.button.button = SDL_BUTTON_LEFT;
    input.enqueueEvent(click);
    UNSCOPED_INFO("a click after motion still wakes idle exploration immediately");
    REQUIRE(!ui.iterate());
    ui.start(input.waitForInput(1h));
    UNSCOPED_INFO("movement tick suspends");
    REQUIRE(ui.iterate());
    input.enqueueEvent(pointer);
    enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_RIGHT);
    UNSCOPED_INFO("neither pointer motion nor a held direction can shorten the moving tick");
    REQUIRE(ui.iterate());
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
    UNSCOPED_INFO("queued mouse press starts the gesture");
    REQUIRE((press && press->kind == UiActionKind::PointerDown));
    input.steering.press(press->x, press->y, SDL_NS_TO_MS(input.event().button.timestamp));
    auto cancel = co_await input.nextAction(walk, 100ms);
    UNSCOPED_INFO("escape enters a menu during a pending press");
    REQUIRE((cancel && cancel->kind == UiActionKind::Cancel));
    input.steering.cancel();
    auto menu = co_await input.nextAction({ }, 100ms);
    UNSCOPED_INFO("a queued steering release cannot confirm the menu");
    REQUIRE((menu && menu->kind == UiActionKind::Navigate && !input.steering.captured()));

    input.steering.press(80, 30, SDL_GetTicks());
    input.steering.cancel();
    input.enqueueEvent(button);
    UNSCOPED_INFO("a release after an interaction cannot advance dialogue");
    REQUIRE((!co_await input.nextEvent(10ms) && !input.steering.captured()));
}

TEST_CASE_METHOD(SdlEvents, "Polling skips ignored keys and returns owned text exactly once", "[ui]")
{
    InputFixture fixture;
    auto& input = fixture.input;
    auto& ui = input.tasks();
    auto flow = [&]() -> UiTask<void>
    {
        enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_SPACE);    // No action until release.
        SDL_Event text{ };
        text.type = SDL_EVENT_TEXT_INPUT;
        text.text.text = "queued";
        input.enqueueEvent(text);
        enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_RIGHT);
        co_await input.waitWhileIdle(1h);
        const auto typed = co_await input.nextAction({ }, 0ms);
        REQUIRE(typed);
        CHECK(typed->kind == UiActionKind::Text);
        CHECK(input.text() == "queued");
        const auto move = co_await input.nextAction({ }, 0ms);
        REQUIRE(move);
        CHECK(move->kind == UiActionKind::Navigate);
        CHECK(input.text().empty());
        input.enqueueEvent(text);
        REQUIRE(co_await input.nextEvent());
        CHECK(input.text() == "queued");
        REQUIRE_FALSE(co_await input.nextEvent(0ms));
        CHECK(input.event().type == 0);
        CHECK(input.text().empty());
    };
    runUi(ui, flow());
}

TEST_CASE_METHOD(SdlEvents, "Input waits respect cancellation and deadlines", "[ui]")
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
    ui.setRefreshRate(0);
    for (const auto duration : { std::chrono::duration_cast<std::chrono::milliseconds>(1h), 200ms })
    {
        prompted = completed = destroyed = false;
        ui.start(presentationDelay(input, duration, completed, destroyed));
        UNSCOPED_INFO("presentation waits for a frame");
        REQUIRE(ui.iterate());
        UNSCOPED_INFO("presentation suspends until its deadline or input");
        REQUIRE(ui.iterate());
        enqueue(ui, SDL_EVENT_QUIT);
        UNSCOPED_INFO("quit wakes a long delay in the same iteration");
        REQUIRE((ui.iterate() && prompted && !completed));
        if (duration == 200ms) SDL_Delay(220);
        enqueue(ui, SDL_EVENT_KEY_UP);
        const bool running = ui.iterate();
        if (duration == 200ms)
        {
            UNSCOPED_INFO("declining quit resumes the original deadline without restarting the delay");
            REQUIRE((!running && completed));
        }
        else
        {
            UNSCOPED_INFO("declining quit keeps the remaining delay pending");
            REQUIRE((running && !completed));
            ui.stop();
        }
        UNSCOPED_INFO("delay completion or cancellation unwinds local guards");
        REQUIRE(destroyed);
    }

    ui.start(retainedMovementInput(input));
    UNSCOPED_INFO("zero-speed movement suspends instead of repeatedly yielding");
    REQUIRE(ui.iterate());
    enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_RIGHT);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RIGHT);
    const auto deadline = std::chrono::steady_clock::now() + 1s;
    while (ui.iterate())
    {
        UNSCOPED_INFO("movement input completes within its tick");
        REQUIRE(std::chrono::steady_clock::now() < deadline);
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
    UNSCOPED_INFO("The default day/night cycle must remain active until the UI processes the shortcut");
    REQUIRE((env.enabled && env.weather == Weather::Auto && env.light == Sunlight::Cycle));
    enqueue(input.tasks(), SDL_EVENT_KEY_UP, SDLK_RETURN);
    UNSCOPED_INFO("expected a confirmation key");
    REQUIRE(co_await input.nextEvent(100ms));
    UNSCOPED_INFO("environment shortcuts leaked to gameplay");
    REQUIRE(input.releasedKey() == SDLK_RETURN);
    UNSCOPED_INFO("each render setting changes once per press");
    REQUIRE((!env.enabled && env.weather == Weather::Clear && env.light == Sunlight::Golden && !env.reflections
        && !env.details));
    UNSCOPED_INFO("a disabled layer must explain how to enable the new setting");
    REQUIRE((fixture.display.environmentNotice.starts_with("F10") && fixture.display.environmentNotice.contains("F6")
        && fixture.display.environmentNoticeUntil > SDL_GetTicks()));
    press(SDLK_F6);
    press(SDLK_F7);
    enqueue(input.tasks(), SDL_EVENT_KEY_UP, SDLK_RETURN);
    UNSCOPED_INFO("expected a confirmation after re-enabling the kit");
    REQUIRE(co_await input.nextEvent(100ms));
    UNSCOPED_INFO("the next weather choice must replace the previous notice");
    REQUIRE((env.enabled && env.weather == Weather::Rain && fixture.display.environmentNotice == "F7  天氣 雨"));
    env.directory.clear();
    enqueue(input.tasks(), SDL_EVENT_KEY_UP, SDLK_F6);
    UNSCOPED_INFO("expected ordinary input without a kit");
    REQUIRE(co_await input.nextEvent(100ms));
    UNSCOPED_INFO("ordinary function key swallowed without a kit");
    REQUIRE(input.releasedKey() == SDLK_F6);
}

template <class T> UiTask<void> menuResult(UiTask<T> task, T& result) { result = co_await std::move(task); }

void selectSetting(InputFixture& fixture, SettingsRow::Target target, SDL_Keycode action = SDLK_RETURN)
{
    const auto row = std::ranges::find(settingsRows, target, &SettingsRow::target);
    UNSCOPED_INFO("the requested option must be available");
    REQUIRE(row != settingsRows.end());
    auto& ui = fixture.input.tasks();
    ui.start(fixture.menus.menuSettings());
    UNSCOPED_INFO("open settings");
    REQUIRE((ui.iterate() && fixture.display.hasOverlay()));
    for (auto it = settingsRows.begin(); it != row; ++it) enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_DOWN);
    enqueue(ui, action == SDLK_RETURN ? SDL_EVENT_KEY_UP : SDL_EVENT_KEY_DOWN, action);
    if (row->key) enqueue(ui, SDL_EVENT_KEY_UP, SDLK_ESCAPE);
    // The executor can hand control back to SDL between queued actions.
    for (size_t i = 0; i <= settingsRows.size() && ui.iterate(); ++i) { }
    UNSCOPED_INFO("settings close after Escape or Return on the back row");
    REQUIRE(!fixture.display.hasOverlay());
}

TEST_CASE_METHOD(SdlEvents, "Settings update the selected preference", "[ui]")
{
    dragon_test::Scratch scratch;
    const auto path = (scratch.dir / "kysmod.ini").string();
    std::ofstream(path) << "[system]\nWALK_SPEED=23\nTOUCH_WALK=0\nBATTLE_SPEED=100\nCUSTOM=preserved\n";
    for (bool enabled : { false, true })
    {
        InputFixture fixture;
        auto& preferences = fixture.preferences;
        preferences.load(path);
        UNSCOPED_INFO("scene delay defaults to world delay");
        REQUIRE((preferences.walkSpeed == 23 && preferences.walkSpeed2 == 23));
        UNSCOPED_INFO("FPS and slow start default off and persist independently");
        REQUIRE((preferences.showFps == enabled && preferences.walkSlowStart == enabled));
        selectSetting(fixture, &GuiPreferences::walkSlowStart);
        UNSCOPED_INFO("toggle slow start alone");
        REQUIRE((preferences.walkSlowStart != enabled && preferences.showFps == enabled));
        selectSetting(fixture, &GuiPreferences::showFps);
        UNSCOPED_INFO("toggle FPS from settings");
        REQUIRE(preferences.showFps != enabled);
    }

    InputFixture restored;
    auto& preferences = restored.preferences;
    preferences.load(path);
    UNSCOPED_INFO("disabling slow start and FPS persists");
    REQUIRE((!preferences.walkSlowStart && !preferences.showFps));
    selectSetting(restored, &GuiPreferences::walkSpeed2, SDLK_LEFT);
    selectSetting(restored, &GuiPreferences::battleSpeed, SDLK_RIGHT);
    UNSCOPED_INFO("scene delay can be adjusted independently");
    REQUIRE((preferences.walkSpeed2 == 22 && preferences.walkSpeed == 23));
    UNSCOPED_INFO("battle delay is capped");
    REQUIRE(preferences.battleSpeed == 100);
    selectSetting(restored, GameSetting::ExperienceRate, SDLK_LEFT);
    UNSCOPED_INFO("experience rate cannot fall below one");
    REQUIRE(restored.game.state().campaign.expRate == 1);
    selectSetting(restored, GameSetting::ExperienceRate, SDLK_RIGHT);
    UNSCOPED_INFO("experience rate updates the campaign");
    REQUIRE(restored.game.state().campaign.expRate == 2);
    for (auto mode : { GrowthMode::Maximum, GrowthMode::Original })
    {
        selectSetting(restored, GameSetting::GrowthMode);
        UNSCOPED_INFO("toggle growth without a submenu");
        REQUIRE(getGrowthMode(restored.game.view()) == mode);
        INIReaderNormal ini;
        UNSCOPED_INFO("persist growth mode");
        REQUIRE((ini.loadFile(path) == 0 && ini.getString("rules", "growth_mode", "") == growthModeName(mode)));
    }
    selectSetting(restored, &GuiPreferences::expandGround);
    selectSetting(restored, std::monostate{ });
    GuiPreferences graphics;
    graphics.load(path);
    UNSCOPED_INFO("ground expansion persists independently");
    REQUIRE((graphics.expandGround && graphics.smooth == 1 && !graphics.showFps));
    UNSCOPED_INFO("explicit scene delay overrides the world delay");
    REQUIRE((graphics.walkSpeed2 == 22 && graphics.walkSpeed == 23));
    INIReaderNormal ini;
    UNSCOPED_INFO("changing one option preserves disabled touch controls and unrelated INI keys");
    REQUIRE((ini.loadFile(path) == 0 && ini.getInt("system", "TOUCH_WALK", -1) == 0
        && ini.getString("system", "CUSTOM", "") == "preserved" && ini.getInt("system", "EXP_RATE", 0) == 2));
}

TEST_CASE("Arrow taps step immediately and only held keys repeat", "[ui][travel]")
{
    using Stride = WalkInput::Stride;
    WalkInput movement;
    movement.press(false);
    CHECK(movement.advance(false, 500) == Stride::Repeat);
    CHECK(movement.advance(false, 510) == Stride::Wait);
    CHECK(movement.advance(false, 580) == Stride::Wait);
    movement.release();
    CHECK(movement.idle());

    movement.press(false);
    CHECK(movement.advance(false, 590) == Stride::Repeat);
    movement.press(false);
    CHECK(movement.advance(false, 689) == Stride::Wait);
    CHECK(movement.advance(false, 690) == Stride::Repeat);
    CHECK(movement.advance(false, 700) == Stride::Repeat);
    movement.release();

    movement.press(true);
    CHECK(movement.advance(false, 710) == Stride::Repeat);
    CHECK(movement.advance(false, 720) == Stride::Repeat);
}

TEST_CASE("Walking uses the opening stride only once per movement", "[ui][travel]")
{
    using Stride = WalkInput::Stride;
    WalkInput movement;
    CHECK(movement.advance(true, 0) == Stride::Wait);
    movement.press(false);
    CHECK(movement.advance(true, 0) == Stride::Opening);
    movement.press(false);    // A key repeat must not restart the opening stride.
    for (int tick = 0; tick < 3; ++tick) CHECK(movement.advance(true, 0) == Stride::Wait);
    CHECK(movement.advance(true, 0) == Stride::Repeat);
    CHECK(movement.advance(true, 0) == Stride::Repeat);
    movement.release();
    CHECK(movement.idle());

    movement.followPath();
    CHECK(movement.advance(false, 0) == Stride::Repeat);
    CHECK(movement.advance(false, 0) == Stride::Repeat);
    movement.stop();
    movement.steer();
    CHECK(movement.advance(true, 0) == Stride::Opening);
}

TEST_CASE("Quick taps survive a single input poll and lost sticks stop movement", "[ui][travel]")
{
    WalkInput movement;
    movement.press(true);
    movement.release();
    movement.checkStick(false);
    REQUIRE(movement.advance(true, 0) == WalkInput::Stride::Opening);
    movement.finishTick();
    CHECK(movement.idle());

    movement.press(true);
    movement.checkStick(true);
    REQUIRE_FALSE(movement.idle());
    movement.checkStick(false);
    CHECK(movement.idle());
    movement.press(false);
    movement.checkStick(false);
    CHECK_FALSE(movement.idle());
}

TEST_CASE_METHOD(SdlEvents, "Walking controls preserve facing and input state", "[ui]")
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
        UNSCOPED_INFO("shortest route takes the fewest turns around a wall");
        REQUIRE(path->next(x, y) == d);
        x += facing::offsets[d].x;
        y += facing::offsets[d].y;
    }
    UNSCOPED_INFO("ordinary clicks finish on the tile");
    REQUIRE((path->empty() && path->finishDirection() == -1));
    path->plan({ 2, 2 }, { 4, 2 }, 6, true, road);
    UNSCOPED_INFO("an occupied destination is approached and faced from next door");
    REQUIRE((path->next(2, 2) == 3 && path->empty() && path->finishDirection() == 3));
    path->plan({ 2, 2 }, { 4, 2 }, 6, false, road);
    UNSCOPED_INFO("an unreachable click clears the previous approach");
    REQUIRE((path->empty() && path->finishDirection() == -1));
    path->plan({ 1, 1 }, { 2, 2 }, 6, false,
        [](int fromX, int, int x, int y)
        {
            return !(fromX == 2 && x == 2 && y == 2);
        });
    UNSCOPED_INFO("reconstruction respects directional height restrictions");
    REQUIRE((path->next(1, 1) == 1 && path->next(1, 2) == 3));

    MouseSteering mouse;
    mouse.press(100, -50, 10);
    UNSCOPED_INFO("short presses stay clicks");
    REQUIRE((!mouse.direction(0, 0, 100) && !mouse.release(169)));
    mouse.press(100, -50, 10);
    UNSCOPED_INFO("a hold ending between ticks cannot become a click");
    REQUIRE((mouse.untilHold(165) == 5 && mouse.release(170)));
    mouse.press(100, -50, 200);
    UNSCOPED_INFO("a sustained press starts steering");
    REQUIRE(mouse.direction(0, 0, 360) == 0);
    mouse.aim(100, 1);
    UNSCOPED_INFO("tiny motion across an axis preserves heading");
    REQUIRE(mouse.direction(0, 0, 370) == 0);
    mouse.aim(100, 50);
    UNSCOPED_INFO("deliberate motion changes heading");
    REQUIRE(mouse.direction(0, 0, 380) == 1);
    mouse.aim(0, 0);
    UNSCOPED_INFO("centering the pointer pauses movement");
    REQUIRE(mouse.direction(0, 0, 390) == -1);
    mouse.aim(-100, 50);
    UNSCOPED_INFO("leaving the center resumes steering");
    REQUIRE(mouse.direction(0, 0, 400) == 3);
    mouse.cancel();
    UNSCOPED_INFO("cancellation consumes the release");
    REQUIRE((!mouse.direction(0, 0, 420) && mouse.release(420)));

    TravelCamera camera;
    camera.step(0, 1, 0, 10, false, true);
    UNSCOPED_INFO("fast steering retains a partial pan");
    REQUIRE((camera.advance(100) && camera.shift().x == 9));
    camera.step(1, 0, 0, 10, false, true);
    UNSCOPED_INFO("steering turns blend from the last rendered offset");
    REQUIRE((camera.advance(110) && camera.shift().x == -5));
    UNSCOPED_INFO("stopping settles on the tile");
    REQUIRE((camera.advance(150) && camera.shift().x == 0 && camera.shift().y == 0));
}

// Optional integration mode for the isolated saves produced by tools.playthrough.
void playthroughMenu(const char* gamePath, const char* slots)
{
    GameplayInputs inputs(9173);
    InputFixture fixture{ Game(gamePath, { }, &inputs, slots) };
    auto& ui = fixture.input.tasks();
    UNSCOPED_INFO("use isolated desktop slots");
    REQUIRE(std::filesystem::equivalent(gameSlotDirectory(fixture.game.view()), slots));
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
        UNSCOPED_INFO("load picker closes before revealing the map");
        REQUIRE(fixture.display.layers.empty());
        ++transitions;
        co_return;
    };
    for (int index = 0; index < 10; ++index)
    {
        PackedPosition pos{ };
        std::ifstream record(packedSlotPaths(slots, index + 1)[packedFile::Records], std::ios::binary);
        UNSCOPED_INFO("read expected position");
        REQUIRE((bool(record.read(reinterpret_cast<char*>(&pos), sizeof(pos)))));
        int selected = -1;
        ui.start(menuResult(fixture.menus.menuSlots(GuiMenus::SlotMenu::TitleLoad), selected));
        UNSCOPED_INFO("load menu opens");
        REQUIRE(ui.iterate());
        for (int row = 0; row < index; ++row) enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_DOWN);
        enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
        UNSCOPED_INFO("load selected manual slot");
        REQUIRE((!ui.iterate() && selected == index));
        UNSCOPED_INFO("each title load reveals the saved map once");
        REQUIRE(transitions == index + 1);
        const auto& state = fixture.game.state();
        const int scene = state.control.location == GameLocation::World ? -1 : state.exploration.currentScene;
        const auto& e = state.exploration;
        UNSCOPED_INFO("playthrough scene and RNG after menu load");
        REQUIRE((scene == pos.savedSceneIndex - 1 && state.random == 9173));
        UNSCOPED_INFO("world position after menu load");
        REQUIRE((e.worldX == pos.worldX && e.worldY == pos.worldY && e.worldFacing == pos.worldFacing));
        if (scene >= 0)
        {
            UNSCOPED_INFO("scene position and facing after menu load");
            REQUIRE((e.sceneX == pos.sceneX && e.sceneY == pos.sceneY && e.sceneFacing == pos.shipFace));
        }
        UNSCOPED_INFO("fixed clock restarts on each load");
        REQUIRE((inputs.scriptClock() == 0 && inputs.scriptClock() == 1));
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
    UNSCOPED_INFO("final roster menu opens");
    REQUIRE(ui.iterate());
    // All, then deselect Yang Guo, then start.
    for (size_t row = 0; row <= roster.entries.size() + 1; ++row)
    {
        if (row) enqueue(ui, SDL_EVENT_KEY_UP, SDLK_DOWN);
        if (!row || row > roster.entries.size() || roster.entries[row - 1].slot == 3)
            enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
    }
    UNSCOPED_INFO("final battle roster");
    REQUIRE((!ui.iterate() && mask == 55));
    dragon_test::complete(game, game.beginAction(AnswerBattleRoster{ roster.id, mask }));
    const auto turn = std::get<BattleCommandDecision>(game.pendingDecision());
    BattleCommand command;
    ui.start(menuResult(fixture.menus.selectGuiBattleCommand(turn.actor), command));
    UNSCOPED_INFO("final battle menu opens");
    REQUIRE(ui.iterate());
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_UP);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
    UNSCOPED_INFO("confirm default auto modes");
    REQUIRE((!ui.iterate() && command.action == BattleAction::Auto));
    dragon_test::complete(game, game.beginAction(SubmitBattleAction{ turn.id, command }));
    UNSCOPED_INFO("desktop auto battle reaches the ending");
    REQUIRE(game.state().control.location == GameLocation::Title);
}

TEST_CASE_METHOD(SdlEvents, "Scene handoff keeps the opening and gate exit responsive", "[.][ui][integration]")
{
    dragon_test::requireGame(gamePath);
    InputFixture fixture{ Game(gamePath) };
    auto& game = fixture.game;
    UNSCOPED_INFO("begin Dragon campaign");
    REQUIRE(game.submitAndDrain(BeginNewGameAction{ 9173 }).accepted);
    const auto name = std::get<CharacterNameDecision>(game.pendingDecision());
    UNSCOPED_INFO("accept name");
    REQUIRE(game.submitAndDrain(AnswerCharacterName{ name.id, name.initial, false }).accepted);
    const auto stats = std::get<StartingStatsDecision>(game.pendingDecision());
    UNSCOPED_INFO("accept stats");
    REQUIRE(game.submitAndDrain(AnswerStartingStats{ stats.id, true }).accepted);
    const auto events = game.advanceAutomatic({ 0 }).events;
    UNSCOPED_INFO("the opening already supplies a scene caption");
    REQUIRE((std::ranges::count_if(events,
                 [](const auto& e)
                 {
                     return std::holds_alternative<SceneEnteredEvent>(e);
                 })
        == 1));
    UNSCOPED_INFO("stand at the village gate");
    REQUIRE(game.navigate(31, 40).reached);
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
                UNSCOPED_INFO("a gate changes maps without a scripted blackout");
                REQUIRE((fade->out && fade->travel));
                ++transitions;
            }
        co_return;
    };
    GuiExplorationInput exploration{ game, fixture.render, fixture.input, fixture.menus, fixture.preferences,
        fixture.animation, fixture.audio, fixture.callbacks };
    auto& ui = fixture.input.tasks();
    const auto& pos = game.state().exploration;
    fixture.preferences.walkSpeed = 20;
    fixture.preferences.walkSpeed2 = 10;
    auto clickTwoTiles = [&](bool world)
    {
        const int speed = world ? fixture.preferences.walkSpeed : fixture.preferences.walkSpeed2;
        const int x = world ? pos.worldX : pos.sceneX;
        const auto& y = world ? pos.worldY : pos.sceneY;
        const int start = y;
        const int height
            = world ? 0 : game.state().campaign.sceneTiles[pos.currentScene][scene::Elevation][x][start - 2];
        exploration.reset();
        ui.start(exploration.walk());
        UNSCOPED_INFO("ready for click walking");
        REQUIRE(ui.iterate());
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
                UNSCOPED_INFO("click walking stays on the map");
                REQUIRE(ui.iterate());
                SDL_Delay(1);
            }
            UNSCOPED_INFO((world ? "world click walks up the road" : "scene click walks away from the gate"));
            REQUIRE(y == start - i);
            auto& camera = fixture.animation.camera;
            const auto frameTime = 200 * i;
            UNSCOPED_INFO("click starts a camera pan");
            REQUIRE(camera.advance(frameTime));
            TravelCamera keyboard;
            keyboard.step(0, -1, 0, speed, fixture.preferences.walkSlowStart && i == 1);
            keyboard.advance(frameTime);
            UNSCOPED_INFO("click and keyboard pans agree on both opening and repeated strides");
            REQUIRE((camera.shift().x == keyboard.shift().x && camera.shift().y == keyboard.shift().y));
            camera.advance(frameTime + 150);
        }
        // The exact stride sequence is covered by WalkInput, independent of host scheduling.
        const int ticks = fixture.preferences.walkSlowStart ? walk::firstStepTicks : 1;
        CHECK(std::chrono::steady_clock::now() - clicked >= std::chrono::milliseconds(ticks * speed));
        ui.stop();
    };
    auto steer = [&](bool world)
    {
        const auto& y = world ? pos.worldY : pos.sceneY;
        const int start = y;
        exploration.reset();
        ui.start(exploration.walk());
        UNSCOPED_INFO("ready to steer");
        REQUIRE(ui.iterate());
        auto point = [&](uint32_t type, int tiles)
        {
            SDL_Event e{ };
            e.type = type;
            const float px = float(fixture.preferences.centerX + iso::stepX * tiles) * fixture.preferences.resolutionX
                / fixture.render.screenWidth();
            const float py = float(fixture.preferences.centerY + iso::stepY * tiles) * fixture.preferences.resolutionY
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
                UNSCOPED_INFO("steering stays on the map");
                REQUIRE(ui.iterate());
                SDL_Delay(1);
            }
            UNSCOPED_INFO("holding continues to walk and follows cursor turns");
            REQUIRE(y == target);
        };
        point(SDL_EVENT_MOUSE_BUTTON_DOWN, 8);
        walkUntil(start + 2);
        point(SDL_EVENT_MOUSE_MOTION, -8);
        walkUntil(start + 1);
        point(SDL_EVENT_MOUSE_BUTTON_UP, 1);
        const auto settle = std::chrono::steady_clock::now() + 100ms;
        while (std::chrono::steady_clock::now() < settle)
        {
            UNSCOPED_INFO("steering release stays on the map");
            REQUIRE(ui.iterate());
            SDL_Delay(1);
        }
        UNSCOPED_INFO("releasing a hold stops without a destination click");
        REQUIRE(y == start + 1);
        ui.stop();
    };
    fixture.preferences.walkSlowStart = true;
    clickTwoTiles(false);
    UNSCOPED_INFO("return to the gate to test normal starting speed");
    REQUIRE(game.navigate(31, 40).reached);
    fixture.preferences.walkSlowStart = false;
    fixture.preferences.walkSpeed2 = 80;
    clickTwoTiles(false);
    fixture.preferences.walkSpeed2 = 10;
    steer(false);
    fixture.preferences.walkSlowStart = true;
    UNSCOPED_INFO("return to the village gate");
    REQUIRE(game.navigate(31, 40).reached);
    ui.start(exploration.walk());
    const bool started = ui.iterate();
    const auto layers = fixture.display.layers.size();
    UNSCOPED_INFO("the scene cursor must not throttle live map lighting");
    REQUIRE(!fixture.display.hasOverlay());
    {
        GuiLayer menu(fixture.display,
            []
            {
            });
        UNSCOPED_INFO("a menu over the cursor must still slow map animation");
        REQUIRE(fixture.display.hasOverlay());
    }
    enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_RIGHT);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RIGHT);
    bool running = started;
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (running && layers == 1 && game.state().control.location == GameLocation::Scene
        && std::chrono::steady_clock::now() < deadline)
    {
        running = ui.iterate();
        if (game.state().control.location == GameLocation::Scene) SDL_Delay(1);
    }
    UNSCOPED_INFO("scene input adds only its cursor, never a second name and music cue");
    REQUIRE(started);
    REQUIRE(layers == 1);
    UNSCOPED_INFO("the world receives control as soon as the scene exit finishes");
    REQUIRE(running);
    REQUIRE(game.state().control.location == GameLocation::World);
    CHECK(fixture.input.touch.mode == TouchMode::World);
    CHECK(fixture.display.layers.size() == 1);
    ui.stop();
    UNSCOPED_INFO("map cursor removed on exit");
    REQUIRE(fixture.display.layers.empty());
    UNSCOPED_INFO("walking out should request a single map transition");
    REQUIRE(transitions == 1);
    UNSCOPED_INFO("script fades still use black");
    REQUIRE((!ScreenFadeEvent{ true }.travel && !ScreenFadeEvent{ false }.travel));

    UNSCOPED_INFO("walk away from the village");
    REQUIRE(game.navigate(235, 360).reached);
    clickTwoTiles(true);
    UNSCOPED_INFO("return to the road to test normal starting speed");
    REQUIRE(game.navigate(235, 360).reached);
    fixture.preferences.walkSlowStart = false;
    fixture.preferences.walkSpeed = 80;
    clickTwoTiles(true);
    fixture.preferences.walkSpeed = 20;
    UNSCOPED_INFO("stand two tiles outside the village");
    REQUIRE((pos.worldX == 235 && pos.worldY == 358));
    steer(true);
    UNSCOPED_INFO("return after world steering");
    REQUIRE(game.navigate(235, 358).reached);

    // Mouse motion can arrive between a key press and release in the same
    // poll. Hovering opposite the village must not redirect the keyboard step.
    ui.start(exploration.walk());
    UNSCOPED_INFO("ready for world input");
    REQUIRE(ui.iterate());
    enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_LEFT);
    SDL_Event pointer{ };
    pointer.type = SDL_EVENT_MOUSE_MOTION;
    pointer.motion.x = float(fixture.preferences.resolutionX - 1);
    pointer.motion.y = float(fixture.preferences.resolutionY - 1);
    fixture.input.enqueueEvent(pointer);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_LEFT);
    const auto until = std::chrono::steady_clock::now() + 2s;
    while (game.state().control.location == GameLocation::World && pos.worldY == 358
        && std::chrono::steady_clock::now() < until)
    {
        UNSCOPED_INFO("world input loop must remain active");
        REQUIRE(ui.iterate());
        SDL_Delay(1);
    }
    ui.stop();
    UNSCOPED_INFO("pointer motion redirected a keyboard step away from the village entrance");
    REQUIRE((game.state().control.location == GameLocation::Scene && pos.currentScene == 70 && transitions == 2));

    // Unlock the yurt with the introduction letter. Its north approach and
    // the tile immediately inside its exit both use the Down arrow.
    game.navigate(31, 41);
    UNSCOPED_INFO("walk to Qingcheng");
    REQUIRE(game.travel(36).reached);
    game.advanceAutomatic();
    UNSCOPED_INFO("give the letter to Yu Canghai");
    REQUIRE(game.interact(4, 234).interacted);
    game.advanceAutomatic();
    game.navigate(45, 29);
    UNSCOPED_INFO("approach the yurt from the north");
    REQUIRE(game.navigate(106, 50).reached);
    game.advanceAutomatic();    // Discard the fades from setting up the route.
    transitions = 0;
    ui.start(exploration.walk());
    UNSCOPED_INFO("ready to approach the yurt");
    REQUIRE(ui.iterate());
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
    const bool entered
        = game.state().control.location == GameLocation::Scene && pos.currentScene == 6 && transitions == 1;
    down(true);
    const bool stayedInside = game.state().control.location == GameLocation::Scene && pos.sceneX == 38
        && pos.sceneY == 20 && transitions == 1;
    down(false);
    const bool exited = game.state().control.location == GameLocation::World && transitions == 2;
    down(true);
    const bool stayedOutside = game.state().control.location == GameLocation::World && pos.worldX == 108
        && pos.worldY == 50 && transitions == 2;
    SDL_Event hold{ };
    hold.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    hold.button.button = SDL_BUTTON_LEFT;
    hold.button.x = fixture.preferences.resolutionX * 0.3f;
    hold.button.y = fixture.preferences.resolutionY * 0.7f;
    fixture.input.enqueueEvent(hold);
    const auto limit = std::chrono::steady_clock::now() + 2s;
    while (transitions == 2 && std::chrono::steady_clock::now() < limit)
    {
        UNSCOPED_INFO("steer toward yurt");
        REQUIRE(ui.iterate());
        SDL_Delay(1);
    }
    UNSCOPED_INFO("steering can enter a world entrance");
    REQUIRE((transitions == 3 && game.state().control.location == GameLocation::Scene));
    hold.type = SDL_EVENT_MOUSE_BUTTON_UP;
    const int exitHeight = game.state().campaign.sceneTiles[pos.currentScene][scene::Elevation][39][20];
    hold.button.x = float(fixture.preferences.centerX - 18 + groundCenter.x) * fixture.preferences.resolutionX
        / fixture.render.screenWidth();
    hold.button.y = float(fixture.preferences.centerY + 9 + groundCenter.y - exitHeight)
        * fixture.preferences.resolutionY / fixture.render.screenHeight();
    fixture.input.enqueueEvent(hold);
    const auto settle = std::chrono::steady_clock::now() + 100ms;
    while (std::chrono::steady_clock::now() < settle)
    {
        UNSCOPED_INFO("yurt waits for fresh input");
        REQUIRE(ui.iterate());
        SDL_Delay(1);
    }
    UNSCOPED_INFO("release over the exit cannot undo a map change");
    REQUIRE((transitions == 3 && pos.sceneX == 38 && pos.sceneY == 20));
    down(false);
    UNSCOPED_INFO("keyboard resumes after steering");
    REQUIRE((transitions == 4 && game.state().control.location == GameLocation::World));
    ui.stop();
    UNSCOPED_INFO("Down enters the yurt");
    REQUIRE(entered);
    UNSCOPED_INFO("a held arrow immediately walked back out of the yurt");
    REQUIRE(stayedInside);
    UNSCOPED_INFO("a fresh press can exit");
    REQUIRE(exited);
    UNSCOPED_INFO("a held arrow immediately re-entered the yurt");
    REQUIRE(stayedOutside);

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
        bool arrived = false;
        ui.start(menuResult(byList ? fixture.menus.teleportByList() : fixture.menus.teleport(), arrived));
        UNSCOPED_INFO("teleport picker opens");
        REQUIRE((ui.iterate() && !fixture.display.layers.empty()));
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
        UNSCOPED_INFO("teleport starts destination presentation");
        REQUIRE((ui.iterate() && presenting));
        UNSCOPED_INFO("teleport picker hidden during destination presentation");
        REQUIRE(fixture.display.layers.empty());
        ui.stop();
    }
}

struct MenuFixture : SdlEvents
{
    InputFixture fixture;
    UiLoop& ui = fixture.input.tasks();
    GuiMenus& menus = fixture.menus;
    const std::array<std::string, 5> options{ "First", "Second", "Third", "Fourth", "Fifth" };
    int result = -2;

    MenuFixture()
    {
        fixture.preferences.resolutionX = fixture.render.screenWidth();
        fixture.preferences.resolutionY = fixture.render.screenHeight();
    }

    ~MenuFixture() { ui.stop(); }

    void open(UiTask<int> task)
    {
        result = -2;
        ui.start(menuResult(std::move(task), result));
        UNSCOPED_INFO("menu opens and awaits input");
        REQUIRE(ui.iterate());
    }

    void pointer(float x, float y, uint32_t type = SDL_EVENT_MOUSE_BUTTON_UP)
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
    }

    static SDL_Event finger(Uint32 type, float x, float y, SDL_FingerID id = 1, Uint64 time = 1)
    {
        SDL_Event event{ };
        event.type = type;
        event.tfinger.timestamp = time;
        event.tfinger.fingerID = id;
        event.tfinger.x = x / 800;
        event.tfinger.y = y / 450;
        return event;
    }

    void tap(float x, float y, Uint64 duration = 0)
    {
        fixture.input.enqueueEvent(finger(SDL_EVENT_FINGER_DOWN, x, y));
        fixture.input.enqueueEvent(finger(SDL_EVENT_FINGER_UP, x, y, 1, 1 + duration));
    }
};

TEST_CASE_METHOD(MenuFixture, "Pause menu returns to the selected system action after cancellation", "[ui][menu]")
{
    ui.start(menus.menuEsc());
    REQUIRE(ui.iterate());
    auto wrapToLast = [&]
    {
        enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_UP);
        enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
        REQUIRE(ui.iterate());
    };
    wrapToLast();    // System, with the optional guide disabled.
    wrapToLast();    // Return to title.
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_ESCAPE);
    REQUIRE(ui.iterate());
    CHECK(fixture.game.state().control.location == GameLocation::World);

    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
    REQUIRE(ui.iterate());
    enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_DOWN);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
    CHECK_FALSE(ui.iterate());
    CHECK(fixture.game.state().control.location == GameLocation::Title);
    CHECK(fixture.display.layers.empty());
}

TEST_CASE_METHOD(MenuFixture, "Pause menu sends the selected party skill and closes cleanly", "[ui][menu]")
{
    std::vector<PartySkill> selected;
    fixture.callbacks.useGuiPartySkill = [&](PartySkill skill) -> UiTask<ActionResult>
    {
        selected.push_back(skill);
        co_return ActionResult{ };
    };
    ui.start(menus.menuEsc());
    REQUIRE(ui.iterate());
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
    enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_DOWN);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_ESCAPE);
    CHECK_FALSE(ui.iterate());
    CHECK(selected == std::vector<PartySkill>{ PartySkill::Medicine, PartySkill::Detox });
    CHECK(fixture.display.layers.empty());
}

TEST_CASE_METHOD(MenuFixture, "Script number entry shares sign and edit keys with the keypad", "[ui][menu][entry]")
{
    open(menus.enterNumber({ .minimum = -500, .initial = -1 }));
    for (auto key : { SDLK_KP_0, SDLK_3, SDLK_DELETE, SDLK_KP_4, SDLK_KP_ENTER }) enqueue(ui, SDL_EVENT_KEY_UP, key);
    REQUIRE_FALSE(ui.iterate());
    CHECK(result == -104);

    open(menus.enterNumber({ .minimum = -500 }));
    for (auto key : { SDLK_MINUS, SDLK_2, SDLK_KP_MINUS, SDLK_8, SDLK_BACKSPACE, SDLK_6, SDLK_RETURN })
        enqueue(ui, SDL_EVENT_KEY_UP, key);
    REQUIRE_FALSE(ui.iterate());
    CHECK(result == 26);

    open(menus.enterNumber({ .minimum = -30000 }));
    for (auto key : { SDLK_MINUS, SDLK_1, SDLK_2, SDLK_3, SDLK_4, SDLK_5, SDLK_6, SDLK_RETURN })
        enqueue(ui, SDL_EVENT_KEY_UP, key);
    REQUIRE_FALSE(ui.iterate());
    CHECK(result == -12345);
}

TEST_CASE_METHOD(MenuFixture, "Number pad hover and clicks outside buttons do not enter digits", "[ui][menu][entry]")
{
    open(menus.enterNumber({ .minimum = -500, .initial = 12 }));
    const int x = fixture.preferences.centerX, y = fixture.preferences.centerY;
    pointer(x + 50, y - 10);    // AC
    pointer(x - 60, y + 50);    // ±
    pointer(x - 60, y + 20);    // 1
    pointer(x - 25, y + 20, SDL_EVENT_MOUSE_MOTION);
    pointer(x, y - 75);    // Display
    REQUIRE(ui.iterate());
    pointer(x, y + 20);         // 3
    pointer(x + 50, y - 40);    // Backspace
    tap(x - 25, y - 10);        // 5
    pointer(x + 50, y + 30);    // OK
    REQUIRE_FALSE(ui.iterate());
    CHECK(result == -15);
}

TEST_CASE_METHOD(MenuFixture, "Number entry bounds both signs before confirming the script range", "[ui][menu][entry]")
{
    for (const bool negative : { false, true })
    {
        CAPTURE(negative);
        open(menus.enterNumber({ .minimum = -100, .maximum = 100 }));
        if (negative) enqueue(ui, SDL_EVENT_KEY_UP, SDLK_MINUS);
        for (int i = 0; i < 20; ++i) enqueue(ui, SDL_EVENT_KEY_UP, SDLK_9);
        for (int i = 0; i < 2; ++i) enqueue(ui, SDL_EVENT_KEY_UP, SDLK_BACKSPACE);
        enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
        REQUIRE(ui.iterate());    // The adjustment notice waits for acknowledgement.
        enqueue(ui, SDL_EVENT_KEY_UP, SDLK_SPACE);
        REQUIRE_FALSE(ui.iterate());
        CHECK(result == (negative ? -100 : 100));
        CHECK(fixture.display.layers.empty());
    }
}

TEST_CASE_METHOD(MenuFixture, "Name entry erases one UTF-8 code point at a time", "[ui][menu][entry]")
{
    std::string name = "Aé俠𠀀";
    bool accepted = false;
    ui.start(menuResult(menus.enterString(name, 0, 0, 80, 20), accepted));
    REQUIRE(ui.iterate());
    for (const auto* remaining : { "Aé俠", "Aé", "A", "", "" })
    {
        enqueue(ui, SDL_EVENT_KEY_UP, SDLK_BACKSPACE);
        REQUIRE(ui.iterate());
        CHECK(name == remaining);
    }
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
    REQUIRE_FALSE(ui.iterate());
    CHECK(accepted);
}

TEST_CASE_METHOD(MenuFixture, "Lists scroll and wrap without activating their borders", "[ui][menu]")
{
    open(menus.menu(100, 100, 100, options));
    // The HD rows have a nine-unit inset and a 28-unit pitch.
    pointer(110, 138);
    UNSCOPED_INFO("basic menu selects the clicked row without preceding motion");
    REQUIRE((!ui.iterate() && result == 1));
    open(menus.menu(100, 100, 100, options, 2));
    pointer(110, 108);
    UNSCOPED_INFO("a tap on the frame must not activate the first row");
    REQUIRE((ui.iterate() && result == -2));
    pointer(110, 136);
    UNSCOPED_INFO("last pixel of the first menu row still selects it");
    REQUIRE((!ui.iterate() && result == 0));
    open(menus.menu(100, 100, 100, options, 2));
    pointer(20, 20);
    UNSCOPED_INFO("a click outside the basic menu leaves it open");
    REQUIRE((ui.iterate() && result == -2));
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
    UNSCOPED_INFO("keyboard confirmation preserves the selected row");
    REQUIRE((!ui.iterate() && result == 2));

    std::vector<std::string> longList(27, "Entry");
    open(menus.menu(100, 34, 100, longList, 26));
    pointer(115, 42);
    UNSCOPED_INFO("pointer selects first visible row after scrolling");
    REQUIRE((!ui.iterate() && result == 13));
    open(menus.menu(100, 34, 100, longList));
    enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_UP);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
    UNSCOPED_INFO("wrapped keyboard selection reaches the last row");
    REQUIRE((!ui.iterate() && result == 26));
}

TEST_CASE_METHOD(MenuFixture, "Grid selection rejects blanks and disabled entries", "[ui][menu]")
{
    const std::span<const std::string, 2> pair(options.data(), 2);
    open(menus.commonGridMenu(100, 100, 2, 50, 1, pair));
    pointer(110, 110, SDL_EVENT_MOUSE_MOTION);
    pointer(175, 110);
    UNSCOPED_INFO("horizontal menu uses click coordinates instead of the earlier hover");
    REQUIRE((!ui.iterate() && result == 1));
    open(menus.commonGridMenu(100, 100, 2, 50, 1, pair));
    pointer(200, 110);
    UNSCOPED_INFO("horizontal menu rejects its outside edge");
    REQUIRE(ui.iterate());
    pointer(175, 110, SDL_EVENT_MOUSE_MOTION);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
    UNSCOPED_INFO("horizontal hover and keyboard confirmation still work");
    REQUIRE((!ui.iterate() && result == 1));

    const bool disabled[] = { false, true, false, false, false };
    open(menus.commonGridMenu(100, 100, 2, 50, 2, options, disabled));
    pointer(175, 110);
    UNSCOPED_INFO("clicking a disabled grid item cannot activate the prior selection");
    REQUIRE((ui.iterate() && result == -2));
    pointer(110, 132);
    UNSCOPED_INFO("grid menu selects the clicked cell without preceding motion");
    REQUIRE((!ui.iterate() && result == 2));
    open(menus.commonGridMenu(100, 100, 2, 50, 2, options));
    enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_PAGEDOWN);
    UNSCOPED_INFO("grid menu scrolls to its next page");
    REQUIRE(ui.iterate());
    pointer(175, 132);
    pointer(110, 147);
    UNSCOPED_INFO("grid menu rejects empty cells and padding below the visible rows");
    REQUIRE((ui.iterate() && result == -2));
    pointer(175, 110);
    UNSCOPED_INFO("grid click selection includes the current scroll offset");
    REQUIRE((!ui.iterate() && result == 3));
}

TEST_CASE("Inventory wraps inside each row including the last partial row", "[ui][menu]")
{
    using Cursor = ui::MenuCursor;
    Cursor bag(Cursor::Navigation::Inventory, 8, 3, 2);
    const auto move = [&](int dx, int dy)
    {
        REQUIRE_FALSE(bag.apply({ .kind = UiActionKind::Navigate, .dx = dx, .dy = dy }, -1));
    };
    move(-1, 0);
    CHECK(bag.selected() == 2);
    move(0, 1);
    CHECK(bag.selected() == 5);
    move(0, 1);
    CHECK(bag.selected() == 7);
    CHECK(bag.first() == 3);
    move(1, 0);
    CHECK(bag.selected() == 6);
    move(0, 1);
    CHECK(bag.selected() == 6);
    const UiAction click{ UiActionKind::Confirm, UiActionSource::Pointer };
    CHECK_FALSE(bag.apply(click, 5));
    CHECK(bag.apply(click, 1) == 4);
    CHECK_FALSE(bag.apply({ .kind = UiActionKind::PageSelection, .dy = -1 }, -1));
    CHECK(bag.first() == 0);
    CHECK(bag.selected() == 0);
    Cursor empty(Cursor::Navigation::Inventory, 0, 3, 2);
    CHECK(empty.apply(click, 0) == -1);
}

TEST_CASE_METHOD(MenuFixture, "Pinch and cancelled gestures release touch controls", "[ui][menu]")
{
    TouchInput gestures;
    auto send = [&](Uint32 type, float x, float y, SDL_FingerID id = 1)
    {
        return gestures.finger(finger(type, x, y, id).tfinger, 800, 450, true);
    };
    {
        auto world = gestures.enter(TouchMode::World);
        send(SDL_EVENT_FINGER_DOWN, 100, 100);
        UNSCOPED_INFO("left-side drag steers continuously");
        REQUIRE((send(SDL_EVENT_FINGER_MOTION, 150, 100).key.key == SDLK_RIGHT && gestures.moving()));
        UNSCOPED_INFO("pinch releases stick movement");
        REQUIRE((send(SDL_EVENT_FINGER_DOWN, 300, 100, 2).type == SDL_EVENT_KEY_UP && !gestures.moving()));
        auto pinch = translateUiAction(send(SDL_EVENT_FINGER_MOTION, 390, 100, 2), { .worldZoom = true });
        UNSCOPED_INFO("pinch out zooms the world");
        REQUIRE((pinch.kind == UiActionKind::Zoom && pinch.dy == 1));
        UNSCOPED_INFO("pinch never becomes a walk command");
        REQUIRE((!send(SDL_EVENT_FINGER_UP, 150, 100).type && !send(SDL_EVENT_FINGER_UP, 390, 100, 2).type));
        auto dialogue = gestures.enter(TouchMode::Dialogue);
        send(SDL_EVENT_FINGER_DOWN, 300, 100);
        UNSCOPED_INFO("dialogue accepts sustained touch");
        REQUIRE(gestures.confirming());
        UNSCOPED_INFO("cancelled touch does not advance dialogue");
        REQUIRE((!send(SDL_EVENT_FINGER_CANCELED, 300, 100).type && !gestures.confirming()));
    }
    UNSCOPED_INFO("nested controls restore the parent screen");
    REQUIRE(gestures.mode == TouchMode::Title);
}

TEST_CASE_METHOD(MenuFixture, "Phone taps exclude black bars and follow the centered game", "[ui][menu]")
{
    fixture.preferences.phoneMode = true;
    fixture.preferences.resolutionX = 1000;
    open(menus.waitAnyKey());
    tap(40, 110);
    REQUIRE(ui.iterate());
    tap(400, 110);
    REQUIRE_FALSE(ui.iterate());
    open(menus.commonGridMenu(100, 100, 2, 50, 2, options));
    tap((100 + 175) * 800.f / 1000, 110);
    REQUIRE((!ui.iterate() && result == 1));
}

TEST_CASE_METHOD(MenuFixture, "Swiping a menu scrolls without confirming a choice", "[ui][menu]")
{
    fixture.preferences.phoneMode = true;
    ui.start(menuResult(menus.waitAnyKey(), result));
    UNSCOPED_INFO("waiting for a phone dialogue tap");
    REQUIRE(ui.iterate());
    tap(760, 45);
    UNSCOPED_INFO("top-right taps use the normal dialogue action");
    REQUIRE((!ui.iterate() && result == SDLK_SPACE));
    open(menus.commonGridMenu(100, 100, 2, 50, 2, options));
    fixture.input.enqueueEvent(finger(SDL_EVENT_FINGER_DOWN, 175, 142));
    fixture.input.enqueueEvent(finger(SDL_EVENT_FINGER_MOTION, 175, 110));
    fixture.input.enqueueEvent(finger(SDL_EVENT_FINGER_UP, 175, 110));
    UNSCOPED_INFO("phone grid swipes scroll without selecting");
    REQUIRE((ui.iterate() && result == -2));
    tap(175, 110);
    UNSCOPED_INFO("tap selects the scrolled grid cell");
    REQUIRE((!ui.iterate() && result == 3));
    open(menus.commonGridMenu(100, 100, 2, 50, 2, options));
    enqueue(ui, SDL_EVENT_KEY_DOWN, SDLK_RIGHT);
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_RETURN);
    UNSCOPED_INFO("phone-mode grid keeps keyboard navigation and confirmation");
    REQUIRE((!ui.iterate() && result == 1));
    UNSCOPED_INFO("finished menus release their paint layers");
    REQUIRE(fixture.display.layers.empty());
}

TEST_CASE_METHOD(MenuFixture, "Battle aiming distinguishes inspection preview and confirmation", "[ui][menu]")
{
    GuiBattleAim request{ 0, 32, 32, 3 };
    GuiBattleAimResult aim;
    auto chooseTile = [&]() -> UiTask<void>
    {
        aim = co_await menus.selectGuiBattleAim(request);
    };
    ui.start(chooseTile());
    UNSCOPED_INFO("waiting for a target");
    REQUIRE(ui.iterate());
    pointer(600, 280);
    UNSCOPED_INFO("a tap outside the range does not commit the old target");
    REQUIRE(ui.iterate());
    pointer(382, 216);
    UNSCOPED_INFO("upper left tile accepts a direct click without prior motion");
    REQUIRE((!ui.iterate() && aim.accepted && aim.x == 32 && aim.y == 31));
    UNSCOPED_INFO("targeting releases the battle background");
    REQUIRE(!fixture.display.background);

    ui.start(chooseTile());
    UNSCOPED_INFO("touch targeting opens");
    REQUIRE(ui.iterate());
    tap(382, 216, SDL_MS_TO_NS(500));
    UNSCOPED_INFO("long press opens inspection");
    REQUIRE((ui.iterate() && fixture.input.touch.mode == TouchMode::Menu));
    tap(382, 216);
    UNSCOPED_INFO("dismiss inspection without aiming");
    REQUIRE((ui.iterate() && fixture.input.touch.mode == TouchMode::Target));
    tap(382, 216);
    UNSCOPED_INFO("first tap previews");
    REQUIRE(ui.iterate());
    tap(418, 234);
    UNSCOPED_INFO("moving the preview does not confirm");
    REQUIRE(ui.iterate());
    tap(418, 234);
    UNSCOPED_INFO("second tap confirms the same tile");
    REQUIRE((!ui.iterate() && aim.accepted && aim.x == 32 && aim.y == 33));
}

TEST_CASE("Battle previews honor movement and attack geometry", "[ui][menu]")
{
    GuiBattleAim request{ 0, 32, 32, 3 };
    request.selection.distance[31][32] = -1;
    UNSCOPED_INFO("Both the range and blocked cells constrain the movement preview");
    REQUIRE((!request.selectable(31, 32) && request.selectable(32, 29) && !request.selectable(32, 28)));
    request.area = AttackArea::Line;
    UNSCOPED_INFO("Directional attacks select one of four adjacent tiles");
    REQUIRE((request.selectable(31, 32) && !request.selectable(32, 32) && !request.selectable(31, 31)));
    request.area = AttackArea::Cross;
    UNSCOPED_INFO("A fixed cross allows inspection anywhere on the field");
    REQUIRE((request.selectable(63, 63) && !request.selectable(-1, 32) && !request.selectable(32, 64)));
}

TEST_CASE("Status and item changes share benefit colors", "[ui][menu]")
{
    const auto effect = [](int16_t TRole::* field, int delta)
    {
        const auto* found = std::ranges::find(itemEffects, field, &ItemEffectDescriptor::role);
        UNSCOPED_INFO("role field has an item effect");
        REQUIRE(found != std::end(itemEffects));
        return itemEffectColor(*found, delta);
    };
    UNSCOPED_INFO("Use the same benefit and penalty colours for status and item changes");
    REQUIRE((effect(&TRole::Poison, -1) == ui::recovery && effect(&TRole::Hurt, 1) == ui::wounded
        && effect(&TRole::Attack, 1) == ui::recovery && effect(&TRole::Speed, -1) == ui::wounded));
}

TEST_CASE_METHOD(SdlEvents, "Rendering frames release their resources", "[ui]")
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
        UNSCOPED_INFO("frame waits reject a foreign executor, including while the owning loop is running");
        REQUIRE_THROWS_AS(other.iterate(), std::logic_error);
        other.stop();
        owner.stop();
    }
}

TEST_CASE_METHOD(SdlEvents, "Music waits for the foreground and stops without resuming a stale request", "[ui][audio]")
{
    REQUIRE(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    dragon_test::Scratch scratch;
    std::filesystem::create_directory(scratch.dir / "music");
    std::filesystem::create_directory(scratch.dir / "sound");
    // SDL_mixer detects the file contents. Supply eight silent PCM frames even
    // for the numbered music paths, without a codec, soundfont or game files.
    static constexpr char silence[]
        = "RIFF\x2c\0\0\0WAVEfmt \x10\0\0\0"
          "\x01\0\x01\0\x40\x1f\0\0\x40\x1f\0\0\x01\0\x08\0"
          "data\x08\0\0\0\x80\x80\x80\x80\x80\x80\x80\x80";
    for (const char* file : { "music/1.mp3", "music/2.mp3", "sound/e01.wav", "sound/atk01.wav" })
    {
        std::ofstream out(scratch.dir / file, std::ios::binary);
        REQUIRE(out.write(silence, sizeof(silence) - 1).good());
    }
    const auto root = scratch.dir.string() + "/";
    AudioPlayer audio;
    audio.initialize(root, { });
    audio.setVolume(30, 30);
    audio.playMusic(1);
    UNSCOPED_INFO(SDL_GetError());
    REQUIRE(audio.currentMusic() == 1);
    audio.pauseMusic();
    audio.playMusic(2);
    audio.poll();
    CHECK(audio.currentMusic() == 1);
    audio.resumeMusic();
    CHECK(audio.currentMusic() == 2);
    audio.playMusic(-1);
    audio.pauseMusic();
    audio.playMusic(3);    // Missing file
    audio.resumeMusic();
    CHECK(audio.currentMusic() == 2);

    audio.pauseMusic();
    audio.playMusic(1);
    audio.stopMusic();
    audio.resumeMusic();
    CHECK(audio.currentMusic() == -1);
    audio.setVolume(0, 30);
    audio.playMusic(2);
    CHECK(audio.currentMusic() == -1);
    audio.setVolume(30, 30);
    audio.poll();
    CHECK(audio.currentMusic() == 2);

    for (int i = 0; i < 12; ++i)
    {
        audio.playSound(1);
        audio.playAttackSound(1);
    }
    audio.initialize(root, { });
    CHECK(audio.currentMusic() == -1);
    audio.playMusic(1);
    CHECK(audio.currentMusic() == 1);
}

TEST_CASE_METHOD(SdlEvents, "Input tracks window lifecycle events", "[ui]")
{
    InputFixture fixture;
    auto& input = fixture.input;
    auto& ui = input.tasks();
    bool destroyed = false;
    ui.start(waiting(ui, destroyed));
    UNSCOPED_INFO("lifecycle test keeps a root suspended");
    REQUIRE(ui.iterate());
    for (const auto type : { SDL_EVENT_DID_ENTER_BACKGROUND, SDL_EVENT_DID_ENTER_FOREGROUND })
    {
        SDL_Event event{ };
        event.type = type;
        const auto prior = input.event().type;
        input.enqueueEvent(event);
        UNSCOPED_INFO("SDL-thread lifecycle handling is immediate and is not replayed through the UI queue");
        REQUIRE((ui.iterate() && input.event().type == prior));
        std::jthread worker(
            [&]
            {
                input.enqueueEvent(event);
            });
        worker.join();
        UNSCOPED_INFO("worker lifecycle delivery leaves UI-owned state untouched");
        REQUIRE(input.event().type == prior);
        UNSCOPED_INFO("worker lifecycle delivery runs through the UI executor");
        REQUIRE((ui.iterate() && input.event().type == type));
    }
    ui.stop();
    UNSCOPED_INFO("lifecycle notifications leave the suspended root cancellable");
    REQUIRE(destroyed);
}

UiTask<void> closeFlow(GuiInput& input, bool& destroyed)
{
    Lifetime lifetime{ destroyed };
    co_await input.nextEvent();
}

TEST_CASE_METHOD(SdlEvents, "Repeated close events are safe", "[ui]")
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
    UNSCOPED_INFO("close test keeps a root suspended");
    REQUIRE(ui.iterate());
    enqueue(ui, SDL_EVENT_QUIT);
    UNSCOPED_INFO("first close opens a confirmation");
    REQUIRE((ui.iterate() && !fixture.display.layers.empty()));
    enqueue(ui, SDL_EVENT_KEY_UP, SDLK_ESCAPE);
    UNSCOPED_INFO("cancelling close removes the prompt");
    REQUIRE((ui.iterate() && fixture.display.layers.empty()));
    enqueue(ui, SDL_EVENT_QUIT);
    UNSCOPED_INFO("close confirmation can be reopened");
    REQUIRE(ui.iterate());
    enqueue(ui, SDL_EVENT_QUIT);
    REQUIRE_THROWS_AS(ui.iterate(), GuiExit);
    CHECK(destroyed);
    CHECK(fixture.display.layers.empty());
}

TEST_CASE_METHOD(SdlEvents, "Environment shortcuts change the displayed state", "[ui]")
{
    InputFixture fixture;
    runUi(fixture.input.tasks(), environmentKeys(fixture));
}

TEST_CASE_METHOD(SdlEvents, "Concurrent UI waits and animation input obey deadlines", "[ui]")
{
    UiLoop ui;
    runUi(ui, concurrentFlow(ui));
    runUi(ui, timeoutFlow(ui));
    runUi(ui, ignoreAnimationInput(ui));
    runUi(ui, immediateAnimationInput(ui));
}

TEST_CASE_METHOD(SdlEvents, "Canceling an input or timer wait unwinds frame guards", "[ui]")
{
    for (bool timer : { false, true })
    {
        CAPTURE(timer);
        bool destroyed = false;
        UiLoop loop{ [&loop](SDL_Event event)
            {
                loop.cancel();
                return event;
            } };
        key(SDLK_ESCAPE);
        const auto aborted = Catch::Matchers::Predicate<asio::system_error>(
            [](const auto& error)
            {
                return error.code() == asio::error::operation_aborted;
            },
            "operation_aborted");
        REQUIRE_THROWS_MATCHES(
            runUi(loop, timer ? delayed(loop, destroyed) : waiting(loop, destroyed)), asio::system_error, aborted);
        UNSCOPED_INFO("cancellation destroys frame-local rendering guards");
        REQUIRE(destroyed);
        runUi(loop, loop.delay(0ms));
    }
}

TEST_CASE_METHOD(SdlEvents, "Window callback failures unwind the suspended UI", "[ui]")
{
    bool destroyed = false;
    UiLoop ui(
        [](SDL_Event) -> SDL_Event
        {
            throw std::runtime_error("window failure");
        });
    key(SDLK_ESCAPE);
    REQUIRE_THROWS_WITH(runUi(ui, waiting(ui, destroyed)), "window failure");
    UNSCOPED_INFO("event-handler failure unwinds the suspended flow");
    REQUIRE(destroyed);
    runUi(ui, ui.delay(0ms));
}

TEST_CASE_METHOD(SdlEvents, "A UI session can start another root flow", "[ui]")
{
    UiLoop ui;
    runUi(ui, modalParent(ui));
    int frames = 0;
    bool waitingForInput = false;
    ui.setRefreshRate(0);
    ui.setFrameHandler(
        [&]
        {
            ++frames;
            if (waitingForInput) key(SDLK_RETURN);
        });
    runUi(ui, frameFlow(ui, frames, waitingForInput));
    const int previous = frames;
    runUi(ui, ui.nextFrame());
    UNSCOPED_INFO("the session executor can enter another root flow");
    REQUIRE(frames > previous);
}

TEST_CASE_METHOD(SdlEvents, "Load the ten supplied playthrough slots through the desktop menu", "[.][playthrough]")
{
    if (!playthroughSlots) SKIP("Run with --playthrough GAME SAVE_DIRECTORY");
    playthroughMenu(gamePath, playthroughSlots);
}

// Retain the release-playthrough command line. All ordinary selection,
// reporting and discovery use Catch2's command line.
int main(int argc, char** argv)
{
    Catch::Session session;
    if (argc == 4 && std::string_view(argv[1]) == "--playthrough")
    {
        gamePath = argv[2];
        playthroughSlots = argv[3];
        session.configData().testsOrTags.emplace_back("[playthrough]");
        return session.run();
    }
    if (argc == 2 && std::filesystem::is_directory(argv[1]))
    {
        gamePath = argv[1];
        return session.run();
    }
    return session.run(argc, argv);
}

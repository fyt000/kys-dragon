#pragma once
#include "kys_frame_timing.h"

#include <asio/awaitable.hpp>
#include <asio/cancellation_signal.hpp>
#include <asio/io_context.hpp>
#include <SDL3/SDL_events.h>
#include <chrono>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kysppc
{
template <class T = void> using UiTask = asio::awaitable<T>;

// One session executor and frame clock on the SDL thread. Enter once at the
// application boundary; modal interactions compose with co_await.
class UiLoop
{
public:
    using Clock = std::chrono::steady_clock;
    static Clock::time_point deadlineAfter(std::chrono::milliseconds timeout);

    struct Event
    {
        explicit Event(const SDL_Event& event);

        // Stored events never point into a movable string. Obtain a borrowed
        // SDL value only for the duration of a callback.
        SDL_Event borrowed() const&;
        SDL_Event borrowed() const&& = delete;

        SDL_Event value;
        std::string text;
    };

    using EventHandler = std::function<SDL_Event(SDL_Event)>;

    explicit UiLoop(EventHandler handler = { }) : handleEvent(std::move(handler)) { }

    UiLoop(const UiLoop&) = delete;
    UiLoop& operator=(const UiLoop&) = delete;

    ~UiLoop() { stop(); }

    UiTask<void> delay(std::chrono::milliseconds duration);
    UiTask<std::optional<Event>> nextEvent(std::chrono::milliseconds timeout = std::chrono::milliseconds::max());
    UiTask<std::optional<Event>> nextEventUntil(Clock::time_point deadline);
    UiTask<void> nextFrame();

    void setFrameHandler(std::function<void()> handler) { frameHandler = std::move(handler); }

    void setRefreshRate(int hz);    // Zero lets SDL pace frames, one per iteration.
    void start(UiTask<void> task);
    bool iterate();
    void enqueueEvent(const SDL_Event& event);
    void cancel();
    void stop();

private:
    struct Waiter;
    using Waiters = std::vector<std::weak_ptr<Waiter>>;
    UiTask<std::optional<Event>> waitFor(Waiters& waiters, Clock::time_point deadline);
    asio::io_context context{ 1 };
    asio::cancellation_signal cancellation;
    std::deque<Event> events;
    Waiters input, frames;
    std::function<void()> frameHandler;
    Clock::time_point frameTime;
    int refreshRate = frameTiming::baseHz;
    bool running = false;
    std::exception_ptr error;
    void poll();
    void dispatchNext();
    void dispatch(SDL_Event event);
    EventHandler handleEvent;
};
}

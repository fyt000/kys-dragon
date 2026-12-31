#include "kys_ui.h"
#include <asio/bind_cancellation_slot.hpp>
#include <asio/co_spawn.hpp>
#include <asio/post.hpp>
#include <asio/redirect_error.hpp>
#include <asio/steady_timer.hpp>
#include <asio/this_coro.hpp>
#include <asio/use_awaitable.hpp>
#include <algorithm>
#include <stdexcept>

namespace kysppc
{
UiLoop::Event::Event(const SDL_Event& event) : value(event)
{
    if (value.type == SDL_EVENT_TEXT_INPUT)
    {
        if (value.text.text) text = value.text.text;
        value.text.text = nullptr;
    }
}

SDL_Event UiLoop::Event::borrowed() const&
{
    auto event = value;
    if (event.type == SDL_EVENT_TEXT_INPUT) event.text.text = text.c_str();
    return event;
}

struct UiLoop::Waiter
{
    explicit Waiter(asio::any_io_executor executor) : wake(executor) { }

    asio::steady_timer wake;
    std::optional<Event> event;
};

UiTask<void> UiLoop::delay(std::chrono::milliseconds duration)
{
    if (duration <= std::chrono::milliseconds::zero()) co_return;
    asio::steady_timer timer(co_await asio::this_coro::executor);
    timer.expires_at(deadlineAfter(duration));
    co_await timer.async_wait(asio::use_awaitable);
}

UiLoop::Clock::time_point UiLoop::deadlineAfter(std::chrono::milliseconds timeout)
{
    using namespace std::chrono;
    const auto now = Clock::now();
    if (timeout <= milliseconds::zero()) return now;
    if (timeout >= duration_cast<milliseconds>(Clock::time_point::max() - now)) return Clock::time_point::max();
    return now + timeout;
}

UiTask<void> UiLoop::nextFrame() { co_await waitFor(frames, Clock::time_point::max()); }

UiTask<std::optional<UiLoop::Event>> UiLoop::nextEvent(std::chrono::milliseconds timeout)
{ co_return co_await nextEventUntil(deadlineAfter(timeout)); }

UiTask<std::optional<UiLoop::Event>> UiLoop::nextEventUntil(Clock::time_point deadline)
{ return waitFor(input, deadline); }

UiTask<std::optional<UiLoop::Event>> UiLoop::waitFor(Waiters& waiters, Clock::time_point deadline)
{
    auto executor = co_await asio::this_coro::executor;
    if (&executor.context() != &context || !running)
        throw std::logic_error("UI task must be launched through UiLoop::start");
    auto wait = std::make_shared<Waiter>(executor);
    wait->wake.expires_at(deadline);
    std::erase_if(waiters,
        [](const auto& entry)
        {
            return entry.expired();
        });
    waiters.push_back(wait);

    // Delivery cancels the timer too. Only task cancellation aborts the caller.
    asio::error_code status;
    co_await wait->wake.async_wait(asio::redirect_error(asio::use_awaitable, status));
    const auto state = co_await asio::this_coro::cancellation_state;
    if (state.cancelled() != asio::cancellation_type::none) throw asio::system_error(asio::error::operation_aborted);
    if (status && status != asio::error::operation_aborted) throw asio::system_error(status);
    co_return std::move(wait->event);
}

void UiLoop::cancel()
{
    if (running) cancellation.emit(asio::cancellation_type::all);
}

void UiLoop::start(UiTask<void> task)
{
    if (running) throw std::logic_error("Compose UI tasks with co_await; UiLoop::start cannot nest");
    stop();    // Drain the previous root's pending input handoffs before reuse.
    context.restart();
    error = nullptr;
    running = true;
    frameTime = Clock::now();
    asio::co_spawn(context, std::move(task),
        asio::bind_cancellation_slot(cancellation.slot(),
            [this](std::exception_ptr failure)
            {
                error = failure;
                running = false;
            }));
}

void UiLoop::stop()
{
    cancel();
    running = false;
    context.run();    // Finish cancellation before borrowed UI state is destroyed.
    events.clear();
    input.clear();
    frames.clear();
}

void UiLoop::enqueueEvent(const SDL_Event& event)
{
    // SDL_AppEvent can run on the thread that pushed the event.
    asio::post(context,
        [this, copy = Event(event)]() mutable
        {
            const bool idle = events.empty();
            events.push_back(std::move(copy));
            if (idle) dispatchNext();
        });
}

void UiLoop::dispatchNext()
{
    if (!running || events.empty()) return;
    dispatch(events.front().borrowed());
    // Resume the input consumer before dispatching another event.
    asio::post(context,
        [this]
        {
            events.pop_front();
            dispatchNext();
        });
}

void UiLoop::dispatch(SDL_Event event)
{
    if (handleEvent) event = handleEvent(event);
    // Value input is retained directly; text is copied before SDL can release it.
    // Window/lifecycle events have already been handled, even during timer waits.
    switch (event.type)
    {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_WHEEL:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
    case SDL_EVENT_QUIT:
    case SDL_EVENT_TEXT_INPUT: break;
    default: return;
    }
    // Only the focused (most recently registered) waiter consumes this event.
    // Input during a delay is not replayed into a subsequent dialogue/menu.
    while (!input.empty())
    {
        auto wait = input.back().lock();
        input.pop_back();
        if (!wait) continue;
        wait->event.emplace(event);
        wait->wake.cancel();
        break;
    }
}

void UiLoop::setRefreshRate(int hz) { refreshRate = hz == 0 ? 0 : frameTiming::displayHz(hz); }

void UiLoop::poll()
{
    // Yield to SDL even when a coroutine continuously posts more work.
    constexpr int maxHandlersPerPoll = 64;
    for (int i = 0; i < maxHandlersPerPoll && running && context.poll_one(); ++i) { }
}

bool UiLoop::iterate()
{
    try
    {
        const auto now = Clock::now();
        const bool frameDue = refreshRate == 0 || now >= frameTime;
        // Only waiters from an earlier SDL iteration can receive this frame.
        auto ready = frameDue ? std::exchange(frames, { }) : decltype(frames){ };
        poll();
        if (running && frameDue)
        {
            if (refreshRate)
            {
                // Count from the previous deadline. A slightly late callback
                // must not discard the next refresh. After a stall, allow at
                // most one shortened interval before resuming the display clock.
                const auto period = std::chrono::nanoseconds(std::chrono::seconds(1)) / refreshRate;
                frameTime = std::max(frameTime + period, now + period / 4);
            }
            if (frameHandler) frameHandler();
            for (auto& entry : ready)
                if (auto wait = entry.lock()) wait->wake.cancel();
            poll();
        }
    } catch (...)
    {
        stop();
        throw;
    }
    if (error) std::rethrow_exception(std::exchange(error, nullptr));
    return running;
}
}

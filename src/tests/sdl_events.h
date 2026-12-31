#pragma once

#include <SDL3/SDL.h>
#include <catch2/catch_test_macros.hpp>

namespace dragon_test
{
struct SdlEvents
{
    SdlEvents()
    {
        if (!SDL_Init(SDL_INIT_EVENTS)) FAIL(SDL_GetError());
    }

    ~SdlEvents() { SDL_Quit(); }

    SdlEvents(const SdlEvents&) = delete;
    SdlEvents& operator=(const SdlEvents&) = delete;
};
}    // namespace dragon_test

#include "kys_main.h"
#include "kys_backend.h"
#ifdef __ANDROID__
#include <SDL3/SDL_system.h>
#endif

namespace kysppc
{
Game createGame(bool& phoneMode, const char* data, GameplayInputs* inputs, const char* saves)
{
#ifdef __ANDROID__
    phoneMode = true;
    if (!data) data = SDL_GetAndroidExternalStoragePath();
#endif
    return Game(data ? data : ".", { }, inputs, saves ? saves : "");
}

[[noreturn]] void requestQuit() { throw GuiExit{ }; }
}    // namespace kysppc

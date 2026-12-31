#include "kys_main.h"
#include "kys_gui_context.h"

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

#pragma once

namespace kysppc
{
class Game;
Game createGame(bool& phoneMode, const char* data);
[[noreturn]] void requestQuit();

} // namespace kysppc

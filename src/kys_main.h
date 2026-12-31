#pragma once

namespace kysppc
{
class Game;
class GameplayInputs;
Game createGame(bool& phoneMode, const char* data, GameplayInputs* inputs, const char* saves);
[[noreturn]] void requestQuit();

}    // namespace kysppc

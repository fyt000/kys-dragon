#pragma once

namespace kysppc
{
struct GuiExit
{
};

class Game;
class GameplayInputs;
Game createGame(bool& phoneMode, const char* data, GameplayInputs* inputs, const char* saves);
[[noreturn]] void requestQuit();

}    // namespace kysppc

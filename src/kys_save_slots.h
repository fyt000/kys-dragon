#pragma once
#include "kys_game.h"
#include <filesystem>

namespace kysppc
{
inline constexpr int manualSaveSlots = 10;
inline constexpr int autoSaveSlot = manualSaveSlots + 1;

constexpr bool validSaveSlot(int slot) { return slot >= 1 && slot <= autoSaveSlot; }

struct GameView;
struct GameStateView;
class Game;
ActionResult evaluateGameSave(const GameStateView& state);
std::filesystem::path gameSlotDirectory(const GameView& game);
std::filesystem::path gameSlotPath(const GameView& game, int slot);
ActionResult saveGameSlot(Game& game, int slot);
ActionResult loadGameSlot(Game& game, int slot);
}    // namespace kysppc

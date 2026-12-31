#pragma once
#include "kys_backend.h"
#include "kys_ui.h"
#include "kys_view.h"
#include "kys_battle_gui.h"
#include "mods/dragon_guide.h"
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kysppc
{
class AudioPlayer;
class GuiInput;
class GuiRenderer;
class GuiLayer;
struct GuiPreferences;
struct SettingsRow;

struct GuiSessionCallbacks
{
    std::function<void()> resetPresentation;
    std::function<UiTask<void>()> driveGuiGameOperation, playGuiGameEvents;
    std::function<UiTask<void>()> changeMap;
    std::function<UiTask<void>(int)> showSceneName;
    std::function<UiTask<ActionResult>(int)> useGuiItem;
    std::function<UiTask<ActionResult>(PartySkill)> useGuiPartySkill;
};

// Menus retain frontend collaborators; callbacks coordinate Game/presentation transfers.
class GuiMenus
{
public:
    GuiMenus(Game& game, GuiRenderer& renderer, GuiInput& events, GuiPreferences& settings, AudioPlayer& player,
        const GuiSessionCallbacks& callbacks) :
        view(game.view()),
        owner(game),
        render(renderer),
        input(events),
        preferences(settings),
        audio(player),
        session(callbacks)
    {
    }

    GuiMenus(const GuiMenus&) = delete;
    GuiMenus& operator=(const GuiMenus&) = delete;
    // Callers retain labels and colors in their coroutine until the menu returns.
    UiTask<int> menu(int x, int y, int w, std::span<const std::string> options, int selected = 0,
        std::span<const Uint32> colors = { });
    UiTask<int> commonGridMenu(int x, int y, int cols, int cellW, int maxShowRows,
        std::span<const std::string> menuString, std::span<const bool> disabled = { });
    UiTask<void> menuEsc();

    void enableGuide(const std::string& file) { guide.emplace(view, file); }

    UiTask<int> selectGuiItem();
    UiTask<void> menuSettings();
    UiTask<void> menuStatus();
    void showStatus(int rnum);
    void showStatus(int rnum, int x, int y);
    void showStatus(int rnum, const TRole& role, int x, int y);
    void showSimpleStatus(int rnum, int x, int y);
    void showSimpleStatus(int rnum, const TRole& role, int x, int y);
    enum class SlotMenu
    {
        Save,
        Load,
        TitleLoad
    };
    UiTask<int> menuSlots(SlotMenu mode);
    UiTask<bool> teleport();
    UiTask<bool> teleportByList();
    UiTask<int> enterNumber(ScriptNumberDecision decision);
    UiTask<bool> enterString(std::string& str, int x, int y, int w, int h);
    UiTask<int> selectTeamMembers();
    UiTask<BattleCommand> selectGuiBattleCommand(int actor);
    UiTask<GuiBattleAimResult> selectGuiBattleAim(const GuiBattleAim& request);
    UiTask<int> waitAnyKey();
    UiTask<void> quitConfirm();

private:
    void adjustSetting(const SettingsRow& row, int delta);
    UiTask<void> menuGuide();
    UiTask<void> menuSystem();
    UiTask<bool> confirm(int x, int y, int width);
    UiTask<bool> travelTo(TeleportAction destination, GuiLayer& picker);
    UiTask<void> showActionFailure(const ActionResult& outcome);
    std::optional<mods::DragonGuide> guide;
    void drawItemDetails(int id, int x, int y, int width);
    UiTask<void> menuLeave();
    void drawVitals(const TRole& role, SDL_Rect line);
    UiTask<BattleAction> battleMenu(int bnum);
    TPosition battleTouch(float px, float py, int originX, int originY, bool preferActor);
    UiTask<void> inspectBattleTile(TPosition tile);
    UiTask<int> selectMagicSlot(int rnum);
    UiTask<bool> teamModeMenu(std::vector<BattleAutoMode>& choices);
    GameView view;
    Game& owner;
    GuiRenderer& render;
    GuiInput& input;
    GuiPreferences& preferences;
    AudioPlayer& audio;
    const GuiSessionCallbacks& session;
    bool sortInventoryById = false;
    bool askingQuit = false;
};
}

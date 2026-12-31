#pragma once
#include "kys_backend.h"
#include "kys_gui_exploration.h"
#include <functional>
#include <span>

namespace kysppc
{
struct GuiExit
{
};

class GuiSession
{
public:
    explicit GuiSession(Game& game);

    void setArtwork(std::optional<std::string> path, CombatArtwork combat = { })
    {
        preferences.artwork = std::move(path);
        preferences.combat = std::move(combat);
    }

    void setEnvironment(EnvironmentOptions options) { preferences.environment = std::move(options); }

    void setWorldZoom(std::optional<WorldZoom> zoom) { preferences.worldZoom = zoom; }

    void enableGuide(const std::string& file) { menus.enableGuide(file); }

    ~GuiSession() { input.tasks().stop(); }

    void initialize(bool phoneMode = false);
    void start(bool phoneMode);
    // Owning arguments remain valid across suspension, including string literals
    // and temporary option lists. Only SDL's application boundary starts a flow.
    UiTask<void> dialogue(std::string text, int portrait = -1, int mode = 2, std::string variant = { });
    UiTask<int> menu(std::vector<std::string> options, int selected = 0);
    UiTask<void> fade(bool out);
    UiTask<void> animate(SceneAnimationEvent animation);
    UiTask<void> present(std::vector<PresentationEvent> events);

    UiTask<void> delay(std::chrono::milliseconds duration) { return input.delay(duration); }

    void startFlow(UiTask<void> task) { input.tasks().start(std::move(task)); }

    bool iterate() { return input.tasks().iterate(); }

    void enqueueEvent(const SDL_Event& event) { input.enqueueEvent(event); }

private:
    friend class NativeCapture;
    // Construction order keeps borrowed collaborators alive until their users die.
    GameView view;
    Game& owner;
    GuiPreferences preferences;
    AudioPlayer audio;
    GuiAnimationState animation;
    GuiDisplayState display;
    GuiRenderer render{ view, display, animation, preferences, audio };
    GuiInput input{ render, preferences, audio };
    GuiSessionCallbacks callbacks;
    GuiMenus menus{ owner, render, input, preferences, audio, callbacks };
    GuiExplorationInput exploration{ owner, render, input, menus, preferences, animation, audio, callbacks };
    int previousBattleMusic = -1;
    uint64_t nextPalette = 0, nextWeather = 0;
    void frame();

    void resetPresentation()
    {
        display.script.clear();
        exploration.reset();
        render.resetMapVisit();
    }

    UiTask<void> playSceneAnimation(const SceneAnimationEvent& animation);
    UiTask<void> playScriptNotice(const ScriptNoticeEvent& notice);
    UiTask<int> waitDialogueAdvance();
    UiTask<int> enterNumber(int minValue, int maxValue, int x, int y, int initialValue = 0);
    UiTask<void> playEnding(const EndingEvent& ending);
    UiTask<void> playIntroduction(std::string text);
    UiTask<void> playExtendedDialogue(const ExtendedDialogueEvent& dialogue);
    UiTask<void> playScreenFade(bool out);
    UiTask<void> changeMap();
    UiTask<void> playItemChange(const ItemChangeEvent& change);
    UiTask<void> playBattleStarted(const BattleStartedEvent& started);
    UiTask<void> presentEvents(std::span<const PresentationEvent> events);
    UiTask<void> battleFrame(int milliseconds);
    std::function<void(int)> recordBattleFrame;
    UiTask<void> playRoleProgress(const RoleProgressEvent& progress);
    void drawBattleSnapshot(const BattleSceneImage& scene, int actionActor = -1, int actionFrame = -1,
        const BattleEffectEvent* effect = nullptr, int effectFrame = 0, int minimumDelay = 0);
    UiTask<void> playBattleAction(const BattleActionAnimationEvent& action);
    UiTask<void> playBattleEffect(const BattleEffectEvent& effect);
    UiTask<void> playBattleNumbers(const BattleNumbersEvent& numbers);
    void drawBattleImages(const BattleSceneImage& scene, int cameraX, int cameraY, int movingActor = -1,
        int movingFace = 0, int fade = 0);
    UiTask<void> playBattleMovement(const BattleMovementEvent& movement);
    UiTask<void> driveGuiGameStep();
    UiTask<bool> answerGuiScriptInput();
    UiTask<void> answerScriptChoice(ScriptChoiceDecision decision);
    UiTask<void> playGuiGameEvents();
    UiTask<void> playGuiGameEvents(std::vector<PresentationEvent> events);
    UiTask<void> showGuiCommandRejection(const ActionResult& outcome);
    UiTask<int> chooseGuiPartyMember(const std::vector<PartyMemberChoice>& members, const std::string& title,
        int16_t TRole::* primary = nullptr, int16_t TRole::* secondary = nullptr, int16_t TRole::* tertiary = nullptr);
    UiTask<bool> confirmGuiItem(const std::string& title);
    UiTask<ActionResult> useGuiItem(int item);
    UiTask<ActionResult> useGuiPartySkill(PartySkill skill);
    UiTask<bool> startNewGame();
    UiTask<void> start();
    UiTask<bool> acceptStartingStats(bool fixed);
    UiTask<void> driveGuiGameOperation();
};
}

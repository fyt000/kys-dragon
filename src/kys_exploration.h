#pragma once
#include "kys_presentation_events.h"
#include "kys_view.h"
#include <span>
#include <utility>

namespace kysppc
{
class Campaign;
struct PackedPosition;

// Applied by Game at the operation boundary; producing a transfer costs no work.
struct ExplorationTransfer
{
    std::optional<GameLocation> location;
    std::optional<int> event;
    std::optional<ScriptInvocation> script;
    std::optional<UseItemAction> item;
};

class Exploration
{
public:
    Exploration(
        ExplorationData& data, ExplorationView view, Campaign& campaign, std::vector<PresentationEvent>& events);
    void restore(const PackedPosition& position);

    ExplorationTransfer takeTransfer() { return std::exchange(transfer_, { }); }

    bool resolveTransition();
    void beginEntry(bool opening = false);
    bool advanceEntry(bool scriptsActive);
    ActionResult face(int direction);
    StepResult step(int direction, StepMode mode = StepMode::Keyboard);
    ActionResult teleport(const TeleportAction& action);
    NavigationResult navigate(int x, int y);
    NavigationResult travel(int scene);
    StepReport steps(int direction, int count);
    InteractionReport approachEvent(int slot, int item);
    void setScenePosition(int x, int y);
    void setWorldPosition(int x, int y);
    void setCamera(int x, int y);
    void setFacing(int facing);
    void setPicture(int picture);
    void setScene(int scene);
    void setExitMusic(int music);
    void resetStep();
    void resetEntry();
    void resetJumpGuard();
    void prepareScript();

private:
    ExplorationData& data_;
    ExplorationView view_;
    Campaign& campaign_;
    std::vector<PresentationEvent>& events_;
    ExplorationTransfer transfer_;
    bool beginEvent(int event, scene::EventField trigger);
    void rebuildEntrances();
    bool checkEntrance();
    InteractionReport interact(int item);
    NavigationResult followScenePath(std::span<const int> directions);
    NavigationResult navigateScene(int x, int y);
    NavigationResult navigateWorld(int x, int y, int destinationScene = -1);
};
}    // namespace kysppc

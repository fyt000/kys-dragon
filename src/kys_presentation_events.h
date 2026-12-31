#pragma once

#include "kys_battle_image.h"
#include "kys_game.h"
#include "kys_map_geometry.h"
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace kysppc
{
struct BattleCommandResolvedEvent
{
    int actor;
    BattleCommand command;
    bool consumable = false;
    std::vector<BattleActorImage> before, after;
};

struct BattleMapImage
{
    battle::Terrain tiles{ };
};

struct BattleSceneImage
{
    int cameraX = 0, cameraY = 0, aimX = 0, aimY = 0;
    std::vector<BattleActorImage> actors;
    int map = -1;
    std::unique_ptr<const BattleMapImage> terrain;
    bool progress = false;
};

struct BattleCaptionEvent
{
    BattleSceneImage scene;
    std::string text;
};

struct BattleActionAnimationEvent
{
    BattleSceneImage scene;
    int actor, begin, end, soundAt, sound;
};

struct BattleEffectCell
{
    int x, y, delay;
};

struct BattleEffectEvent
{
    BattleSceneImage scene;
    int actor, effect;
    bool affectsAllies;
    // One entry per affected cell in the same X, Y order used for actors.
    std::vector<BattleEffectCell> cells;
};

struct BattleNumbersEvent
{
    BattleSceneImage scene;
    BattleNumberKind kind;
};

struct BattleActorReadyEvent
{
    BattleSceneImage scene;
    int actor;
};

struct BattleMovementEvent
{
    int actor = 0;
    std::vector<TPosition> path;
    BattleSceneImage scene;

    int faceAt(size_t step) const
    {
        const auto from = path[step - 1], to = path[step];
        return facing::toward(to.x - from.x, to.y - from.y);
    }
};

struct BattleDeathsEvent
{
    BattleSceneImage scene;
};

struct BattleProgressEvent
{
    BattleSceneImage scene;
};

struct BattleStartedEvent
{
    int battle, music;
    BattleSceneImage scene;
};

struct BattleFinishedEvent
{
    BattleResult result;
    int music;
};
enum class RoleProgressKind
{
    Experience,
    Level,
    Practice,
    Crafted,
    Consumed
};

struct RoleProgressEvent
{
    RoleProgressKind kind;
    int roleId;
    TRole role;
    int amount = 0;
    std::string item;
    std::optional<TRole> before;
    bool acknowledge = true;
};

struct PartySkillEffectEvent
{
    PartySkill skill;
    int recipient;
    TRole role;
    int amount, injury;
};

// DOS dialogue position codes combine the text box row and portrait side.
enum class DialogueMode
{
    TopLeft = 0,
    BottomRight = 1,
    TopText = 2,
    BottomText = 3,
    TopRight = 4,
    BottomLeft = 5
};

constexpr bool portraitOnRight(DialogueMode mode)
{ return mode == DialogueMode::BottomRight || mode == DialogueMode::TopRight; }

struct DialogueEvent
{
    std::string text;
    int head = -1;
    DialogueMode mode = DialogueMode::TopLeft;
    int script = -1, talk = -1;    // Only literal opcode 1 has source coordinates.
};

struct ScriptInstructionEvent
{
    int script, pc, opcode;
};

struct SceneRefreshEvent
{
};

struct SceneEnteredEvent
{
    int scene;
};

struct IntroductionEvent
{
    std::string text;
};

struct ItemChangeEvent
{
    int item, amount;
    std::string name;
    bool inBattle;
};

// Travel already points at the destination when the GUI receives the cue.
// Script opcodes still request their explicit fade to or from black.
struct ScreenFadeEvent
{
    bool out;
    bool travel = false;
};

struct MusicEvent
{
    int track;
};

struct GameOverEvent
{
};

struct SoundEvent
{
    int sound;
};

struct DelayEvent
{
    int milliseconds;
};

struct PaletteWriteEvent
{
    int offset, value;
};

struct ScriptTextEvent
{
    std::string text;
    int x, y, foreground, background;
    bool update = true;
};

struct ScriptRectangleEvent
{
    int x, y, width, height;
};

// DOS 50/41 packs only map pictures. Presentation receives decoded IDs.
enum class ScriptPictureKind
{
    Map = 0,
    Portrait = 1,
    Png = 2
};

struct ScriptPictureEvent
{
    ScriptPictureKind kind;
    int picture, x, y;
    bool world;
};

struct ScriptNoticeEvent
{
    std::string name, label, detail;
    std::optional<int> amount;
};

struct ExtendedDialogueEvent
{
    std::string text, name;
    int head;
    bool showPortrait, portraitRight;
    int color;
};

struct EndingEvent
{
    std::string text;
};

struct SceneImage
{
    int scene = -1, x = 0, y = 0, cameraX = 0, cameraY = 0;
    int face = 0, step = 0, picture = 0, event = -1;
    scene::Tiles tiles{ };
    scene::EventTable objects{ };
};
enum class SceneAnimationKind
{
    Camera,
    Walk,
    Pictures
};

struct SceneSpriteAnimation
{
    static constexpr int player = -1;
    int event, begin;
    bool fullRange = false;

    int playerPicture(int step) const { return mapPicture::decode(begin + step); }

    void apply(scene::EventRecord& object, int step) const
    {
        object[scene::EventPicture] = begin + step;
        if (fullRange) object[scene::EventFirstFrame] = object[scene::EventLastFrame] = object[scene::EventPicture];
    }
};

struct SceneAnimationEvent
{
    std::unique_ptr<const SceneImage> scene;
    SceneAnimationKind kind;
    int fromX = 0, fromY = 0, toX = 0, toY = 0;
    std::vector<SceneSpriteAnimation> sprites;
    int lastStep = 0;
};

using PresentationEvent = std::variant<DialogueEvent, ScriptInstructionEvent, SceneRefreshEvent, SceneEnteredEvent,
    IntroductionEvent, BattleMovementEvent, BattleDeathsEvent, BattleProgressEvent, BattleStartedEvent,
    BattleFinishedEvent, RoleProgressEvent, ItemChangeEvent, ScreenFadeEvent, GameOverEvent, BattleCaptionEvent,
    BattleActionAnimationEvent, BattleEffectEvent, BattleNumbersEvent, BattleActorReadyEvent,
    BattleCommandResolvedEvent, PartySkillEffectEvent, MusicEvent, SoundEvent, DelayEvent, PaletteWriteEvent,
    ScriptTextEvent, ScriptRectangleEvent, ScriptPictureEvent, ScriptNoticeEvent, ExtendedDialogueEvent, EndingEvent,
    SceneAnimationEvent>;

}    // namespace kysppc

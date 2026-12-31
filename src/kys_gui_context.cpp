#include "kys_gui_context.h"
#include "kys_assets.h"
#include "kys_draw.h"
#include "kys_frontend.h"
#include "kys_gui_resources.h"
#include "kys_gui_utils.h"
#include "kys_main.h"
#include "kys_presentation.h"
#include "kys_save.h"
#include "kys_text.h"
#include "mods/dragon_portraits.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <format>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

namespace kysppc
{

GuiSession::GuiSession(Game& game) : view(game.view()), owner(game)
{
    callbacks.driveGuiGameOperation = [this]
    {
        return driveGuiGameOperation();
    };
    callbacks.driveGuiGameStep = [this]
    {
        return driveGuiGameStep();
    };
    callbacks.playGuiGameEvents = [this]
    {
        return playGuiGameEvents();
    };
    callbacks.resetPresentation = [this]
    {
        resetPresentation();
    };
    callbacks.playScreenFade = [this](bool out)
    {
        return playScreenFade(out);
    };
    callbacks.showSceneName = [this](int scene)
    {
        return exploration.showSceneName(scene);
    };
    callbacks.walkInScene = [this]
    {
        return exploration.walkInScene();
    };
    callbacks.useGuiItem = [this](int item)
    {
        return useGuiItem(item);
    };
    callbacks.useGuiPartySkill = [this](PartySkill skill)
    {
        return useGuiPartySkill(skill);
    };
    input.setQuitHandler(
        [this]
        {
            return menus.quitConfirm();
        });
    input.tasks().setFrameHandler(
        [this]
        {
            frame();
        });
}

void GuiSession::frame()
{
    input.touch.frame();
    const auto now = SDL_GetTicks();
    const int location = view.state.control.location;
    // Decorative time keeps moving while gameplay waits in a modal. Scripted
    // backgrounds own their snapshots and must retain control of their frames.
    if ((location == 0 || location == 1 || (location == 2 && preferences.environment.battles())) && !display.background)
    {
        if (location != 2 && now >= nextPalette)
        {
            if (location == 1 && preferences.sceneAnimationMode > 0)
                render.advanceSceneAnimation();
            else
                render.changeCol();
            nextPalette = now + 200;
            render.requestFrame();
        }
        if (!preferences.environment.directory.empty() && preferences.environment.enabled
            && !preferences.environment.fixedTime && now >= nextWeather)
        {
            nextWeather = now + (display.hasOverlay() ? 100 : 33);
            render.requestFrame();
        }
    }
    render.presentFrame();
}

void GuiSession::start(bool phoneMode)
{
    initialize(phoneMode);
    startFlow(start());
}

void GuiSession::initialize(bool phoneMode)
{
    // GuiInput classifies fingers before deciding whether to emit a tap.
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
#ifdef __EMSCRIPTEN__
    // SDL owns the browser callback. Explicitly select animation frames so
    // the GLES renderer's default swap interval cannot change it to a timer.
    // Yielding in SwapWindow would suspend and rewind Wasm again every frame.
    // File opens still use the runtime's own Asyncify hook.
    SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, "0");
    SDL_SetHint(SDL_HINT_EMSCRIPTEN_ASYNCIFY, "0");
    // SDL already calls us once per requestAnimationFrame. A second clock
    // would drop callbacks on fast displays and on slightly early refreshes.
    input.tasks().setRefreshRate(0);
#else
    SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, "60");
#endif
    preferences.cellPhone = phoneMode ? 1 : 0;

    menus.readFiles();
    menus.setModVersion();

    // 初始化 TTF
    render.initializeWindow();
#ifndef __EMSCRIPTEN__
    const int hz = render.displayRefreshRate();
    input.tasks().setRefreshRate(hz);
    SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, std::to_string(hz).c_str());
#endif

    audio.setVolume(preferences.volume, preferences.soundVolume);
    audio.initialize(view.content.appPath, view.content.appPathCommon);
}

// ---- 游戏开始画面 ----

UiTask<void> GuiSession::start()
{
    audio.playMusic(preferences.startMusic, -1);
    owner.beginAction(ReturnToTitleAction{ });

    render.requestFrame();

    preferences.beginTime = visualRandom() % 1440;
    preferences.nowTime = preferences.beginTime;
    animation.mainMapStep = 0;
    preferences.fullscreen = 0;

    const ui::List layout{ preferences.titlePosition.x - 24, preferences.titlePosition.y - 22, 132, 3, 32, 10 };
    int menu = 0;
    auto paintTitle = [&]
    {
        if (view.state.control.location == 3) { render.drawTitleMenu(layout, menu); }
    };
    auto titleLayer = render.layer(paintTitle);

    render.requestFrame();

#ifdef __EMSCRIPTEN__
    EM_ASM({ Module.gameReady($0, $1); }, render.screenWidth(), render.screenHeight());
#endif
    bool selected = false;
    const UiBindings controls{ .navigation = UiNavigation::Release };
    while (auto action = co_await input.nextAction(controls))
    {
        switch (action->kind)
        {
        case UiActionKind::Navigate:
            menu = (menu + action->dy + 3) % 3;
            render.requestFrame();
            break;
        case UiActionKind::Confirm:
            if (!action->fromPointer())
                selected = true;
            else if (const int row = layout.hit(action->x, action->y); row >= 0)
            {
                selected = true;
                menu = row;
            }
            break;
        case UiActionKind::PointerMove:
            if (const int hovered = layout.hit(action->x, action->y); hovered >= 0)
            {
                if (hovered != menu)
                {
                    menu = hovered;
                    render.requestFrame();
                }
            }
            break;
        default: break;
        }
        if (selected)
        {
            switch (menu)
            {
            case 2: co_return;
            case 1:
                titleLayer.hide();
                if (co_await menus.menuLoadAtBeginning() >= 0)
                {
                    if (view.state.control.location == 1)
                    {
                        // Restoring a save refreshes the map without running
                        // the scene entry script or emitting SceneEnteredEvent.
                        co_await exploration.showSceneName(view.state.exploration.currentScene);
                        co_await exploration.walkInScene();
                    }
                    co_await exploration.walk();
                }
                break;
            case 0: titleLayer.hide();
#ifdef __EMSCRIPTEN__
                // This optional prefetch includes the entire biome kit.
                if (!preferences.environment.directory.empty()) EM_ASM({ Module.preparePlay(); });
#endif
                if (co_await startNewGame())
                {
                    if (view.state.control.location == 1) co_await exploration.walkInScene();
                    co_await exploration.walk();
                }
                break;
            }
#ifdef __EMSCRIPTEN__
            EM_ASM({ Module.cancelPlay(); });
#endif
            owner.beginAction(ReturnToTitleAction{ });
            titleLayer.show(paintTitle);
            render.requestFrame();
            selected = false;
        }
    }
    co_return;
}

// Show explicit actions so both keyboard and touch users can finish character creation.
UiTask<bool> GuiSession::acceptStartingStats(bool fixed)
{
    auto touchMode = input.touch.enter(TouchMode::Menu);
    const int width = 170, height = 30, gap = 16;
    const int y = render.screenHeight() - height - 10;
    const int left = (render.screenWidth() - (fixed ? width : 2 * width + gap)) / 2;
    auto hit = [&](float px, float py)
    {
        if (py < y || py >= y + height) return -1;
        if (px >= left && px < left + width) return fixed ? 1 : 0;
        if (!fixed && px >= left + width + gap && px < left + 2 * width + gap) return 1;
        return -1;
    };
    int mouseX, mouseY;
    input.getMouseState(mouseX, mouseY);
    int hovered = hit(mouseX, mouseY);
    auto button = [&](int x, int index, const std::string& label)
    {
        const bool active = hovered == index;
        const SDL_Rect box{ x, y, width, height };
        render.panel(box, ui::Panel::Caption);
        if (active) render.panel({ x + 3, y + 3, width - 6, height - 6 }, ui::Panel::Focus);
        render.label(label, box, active ? ui::light : ui::ivory, 18, ui::Align::Center);
    };
    auto buttonLayer = render.layer(
        [&]
        {
            if (!fixed) button(left, 0, "重抽（空格）");
            button(fixed ? left : left + width + gap, 1, "確定（回車）");
        });
    render.requestFrame();
    const UiBindings controls{ .space = UiActionKind::Reroll, .secondary = UiActionKind::None };
    while (auto action = co_await input.nextAction(controls))
    {
        switch (action->kind)
        {
        case UiActionKind::Cancel: co_return true;
        case UiActionKind::Reroll:
            if (!fixed) co_return false;
            break;
        case UiActionKind::Confirm:
            if (!action->fromPointer()) co_return true;
            if (int index = hit(action->x, action->y); index >= 0) co_return index == 1;
            break;
        case UiActionKind::PointerMove:
        {
            int index = hit(action->x, action->y);
            if (index != hovered)
            {
                hovered = index;
                render.requestFrame();
            }
            break;
        }
        default: break;
        }
    }
    co_return true;
}

// The GUI collects local input, submits complete commands and plays returned output.
// Character generation and scene entry progress only through owned stages.
UiTask<void> GuiSession::driveGuiGameOperation()
{
    while (hasAutomaticWork(view.state) || needsGameInput(view.state))
    {
        const auto pending = owner.pendingDecision();
        if (const auto* creation = std::get_if<CharacterNameDecision>(&pending))
        {
            auto titleLayer = render.layer(
                [&]
                {
                    render.caption("請輸入主角之姓名", preferences.centerX - 83, preferences.centerY - 30, 166);
                });
            render.requestFrame();
            std::string name = creation->initial;
            bool named = co_await menus.enterString(name, preferences.centerX - 43, preferences.centerY + 10, 86, 100);
            owner.beginAction(AnswerCharacterName{ creation->id, name, !named });
        }
        else if (const auto* creation = std::get_if<StartingStatsDecision>(&pending))
        {
            auto statusLayer = render.layer(
                [&]
                {
                    menus.showStatus(0);
                });
            render.requestFrame();
            bool accept = co_await acceptStartingStats(creation->fixedStats);
            owner.beginAction(AnswerStartingStats{ creation->id, accept });
        }
        else
        {
            co_await driveGuiGameStep();
            continue;
        }
        co_await playGuiGameEvents();
    }
    co_return;
}

UiTask<bool> GuiSession::startNewGame()
{
    render.resetMapVisit();
    owner.beginAction(BeginNewGameAction{ });
    co_await driveGuiGameOperation();
    co_return view.state.control.campaignStarted;
}

UiTask<int> GuiSession::menu(std::vector<std::string> options, int selected)
{
    int width = 104;
    for (const auto& option : options) width = std::max(width, drawLength(option) * 10 + 32);
    const int height = 18 + int(options.size()) * 28;
    co_return co_await menus.menu(
        preferences.centerX - width / 2, preferences.centerY - height / 2, width, std::move(options), selected);
}

UiTask<void> GuiSession::animate(SceneAnimationEvent animation) { co_await playSceneAnimation(animation); }

UiTask<void> GuiSession::playScreenFade(bool out)
{
    co_await fade(out);
    co_return;
}

UiTask<void> GuiSession::changeMap()
{
    auto touchMode = input.touch.enter(TouchMode::Cutscene);
    // The temporary layer owns the transition. A new modal or a resize
    // can interrupt it. Allow a bounded wait if the window stops drawing.
    auto transition = render.layer(
        []
        {
        });
    if (!render.beginMapTransition()) co_return;
    const auto start = SDL_GetTicks();
    while (render.mapTransitionActive() && !render.mapTransitionTimedOut(start)) co_await input.tasks().nextFrame();
    render.endMapTransition();
}

UiTask<void> GuiSession::fade(bool out)
{
    auto touchMode = input.touch.enter(TouchMode::Cutscene);
    if (!out) render.initialScene();
    int opacity = out ? 0 : 100;
    auto fadeLayer = render.layer(
        [&]
        {
            render.drawRectangleWithoutFrame(
                render.surfaces().screen, 0, 0, render.screenWidth(), render.screenHeight(), 0, opacity);
        });
    for (int step = 0; step <= 5; ++step)
    {
        opacity = out ? step * 20 : 100 - step * 20;
        render.requestFrame();
        co_await delay(std::chrono::milliseconds(16));
    }
}

UiTask<void> GuiSession::playItemChange(const ItemChangeEvent& change)
{
    const int x = change.inBattle ? 190 : preferences.centerX;
    auto itemChangePaint = [&]
    {
        render.panel({ x - 135, 83, 270, 72 });
        render.drawIPic(change.item, x - 118, 99);
        render.label(change.amount >= 0 ? "得到物品" : "失去物品", { x - 63, 94, 126, 21 }, ui::bronze, 16);
        render.label(change.name, { x - 63, 116, 134, 25 }, ui::light, 20);
        render.label(std::format("{:+d}", change.amount), { x + 56, 95, 62, 46 }, ui::change(change.amount), 20,
            ui::Align::Right);
    };
    auto itemChangeLayer = render.layer(itemChangePaint);
    render.requestFrame();
    co_await menus.key();
    itemChangeLayer.hide();
    render.requestFrame();
}

UiTask<void> GuiSession::playBattleStarted(const BattleStartedEvent& started)
{
    co_await fade(true);
    render.prepareBattleMap(started.scene);
    previousBattleMusic = audio.currentMusic();
    audio.stopMusic();
    audio.playMusic(started.music, -1);
    render.prepareBattleAssets(started);
}

UiTask<void> GuiSession::playRoleProgress(const RoleProgressEvent& progress)
{
    auto progressPaint = [&]
    {
        if (progress.kind == RoleProgressKind::Level)
        {
            menus.showStatus(progress.roleId, progress.role, 40, 51);
            render.caption("昇級", preferences.centerX - 45, 14, 90);
        }
        else if (progress.kind == RoleProgressKind::Experience)
        {
            menus.showSimpleStatus(progress.roleId, progress.role, 28, 44);
            render.panel({ 28, 336, 170, 34 }, ui::Panel::Caption);
            render.label("得經驗", { 43, 336, 80, 34 }, ui::paper, 18);
            render.label(std::format("{:+d}", progress.amount), { 116, 336, 67, 34 }, ui::light, 19, ui::Align::Right);
        }
        else
        {
            menus.showSimpleStatus(progress.roleId, progress.role, 602, 44);
            const auto title = progress.kind == RoleProgressKind::Practice ?
                std::format("{} 練成{}次", progress.item, progress.amount) :
                progress.kind == RoleProgressKind::Consumed ?
                std::format("服用 {}", progress.item) :
                std::format("製藥成功 {} 數量{}", progress.item, progress.amount);
            render.panel({ 40, 44, 432, progress.before ? 328 : 52 });
            render.label(title, { 58, 56, 396, 28 }, ui::light, 20);
            if (progress.before)
            {
                render.fill({ 58, 92, 396, 1 }, ui::rule, 48);
                int row = 0;
                for (size_t field = 0; field < std::size(ItemEffects); ++field)
                {
                    const int delta
                        = progress.role.*ItemEffects[field].role - progress.before.value().*ItemEffects[field].role;
                    if (!delta) { continue; }
                    const int x = 58 + (row / 12) * 200, y = 98 + (row % 12) * 21;
                    render.label(ItemEffects[field].label, { x, y, 110, 21 }, ui::paper, 17);
                    render.label(std::format("{:+d}", delta), { x + 110, y, 74, 21 },
                        itemEffectColor(ItemEffects[field], delta), 17, ui::Align::Right);
                    ++row;
                }
                if (!row) { render.label("未增加屬性", { 58, 99, 230, 22 }, ui::muted); }
            }
        }
    };
    auto progressLayer = render.layer(progressPaint);
    render.requestFrame();
    if (progress.acknowledge)
        co_await menus.key();
    else
        co_await delay(std::chrono::milliseconds(500));
}

void GuiSession::drawBattleSnapshot(const BattleSceneImage& scene, int actionActor, int actionFrame,
    const BattleEffectEvent* effect, int effectFrame, int minimumDelay)
{
    render.prepareBattleMap(scene);
    render.loadBfieldPart(scene.cameraX, scene.cameraY);
    int actors[64][64], delays[64][64]{ };
    std::fill(&actors[0][0], &actors[0][0] + 4096, -1);
    for (int actor = 0; actor < static_cast<int>(scene.actors.size()); ++actor)
    {
        const auto& image = scene.actors[actor];
        if (!image.actor.Dead) actors[image.actor.X][image.actor.Y] = actor;
    }
    if (effect)
        for (const auto& cell : effect->cells) delays[cell.x][cell.y] = cell.delay;
    for (int x = 0; x < 64; ++x)
        for (int y = 0; y < 64; ++y)
        {
            const int actor = actors[x][y];
            const auto pos = render.getPositionOnScreen(x, y, scene.cameraX, scene.cameraY);
            if (actor >= 0)
            {
                const auto& image = scene.actors[actor];
                bool flash = false;
                if (effect && delays[x][y] > 0)
                    flash = effect->forTeam ? image.actor.Team == scene.actors[effect->actor].actor.Team :
                                              image.actor.Team != scene.actors[effect->actor].actor.Team;
                const int mix = flash ? 10 + visualRandom() % 40 : 0;
                if (actor == actionActor && actionFrame >= 0)
                    render.drawFighter(image, actionFrame, pos, 75, calBlock(x, y), 0, 0);
                else if (effect && actor == effect->actor && image.actor.Pic > 0)
                    render.drawFighter(image, image.actor.Pic, pos, 75, calBlock(x, y), 0xFFFFFFFF, mix);
                else
                    render.drawBattleActorImage(
                        image, x, y, scene.cameraX, scene.cameraY, image.actor.Face, 0xFFFFFFFF, mix, 75);
            }
            if (effect && delays[x][y] > 0)
            {
                const int frame = effectFrame + minimumDelay - delays[x][y];
                int begin = 0;
                for (int index = 0; index < effect->effect; ++index) begin += view.content.effectList[index];
                if (frame >= begin && frame < begin + view.content.effectList[effect->effect])
                    render.drawEPic(frame, pos.x, pos.y, calBlock(x, y));
            }
        }
    std::vector<TBattleRole> progress;
    for (const auto& image : scene.actors) progress.push_back(image.actor);
    render.drawProgress(progress, scene.progress);
}

// An offline replay uses the same painting scopes and nominal delays as SDL.
// Capture synchronously while the coroutine still owns the current frame.
UiTask<void> GuiSession::battleFrame(int milliseconds)
{
    if (recordBattleFrame)
    {
        recordBattleFrame(milliseconds);
        co_return;
    }
    render.requestFrame();
    co_await delay(std::chrono::milliseconds(milliseconds));
}

UiTask<void> GuiSession::playBattleAction(const BattleActionAnimationEvent& action)
{
    int frame = action.begin;
    auto frameBackground = render.background(
        [&]
        {
            drawBattleSnapshot(action.scene, action.actor, frame);
        });
    for (; frame <= action.end; ++frame)
    {
        if (!recordBattleFrame && frame == action.soundAt && action.sound >= 0) audio.playAttackSound(action.sound, 0);
        co_await battleFrame(preferences.battleSpeed);
    }
}

UiTask<void> GuiSession::playBattleEffect(const BattleEffectEvent& effect)
{
    const auto [begin, count, minimum] = effectTimeline(view.content, effect);
    const auto aim
        = render.getPositionOnScreen(effect.scene.aimX, effect.scene.aimY, preferences.centerX, preferences.centerY);
    const auto camera = render.getPositionOnScreen(
        effect.scene.cameraX, effect.scene.cameraY, preferences.centerX, preferences.centerY);
    if (!recordBattleFrame)
        audio.playSound(effect.effect, 0, aim.x - camera.x, camera.y - aim.y,
            -((effect.scene.aimX + effect.scene.aimY) - (effect.scene.cameraX + effect.scene.cameraY)) * 9);
    int frame = begin;
    auto frameBackground = render.background(
        [&]
        {
            drawBattleSnapshot(effect.scene, -1, -1, &effect, frame, minimum);
        });
    for (; frame < begin + count; ++frame) { co_await battleFrame(preferences.battleSpeed); }
}

UiTask<void> GuiSession::playBattleNumbers(const BattleNumbersEvent& numbers)
{
    constexpr Uint32 colors[]{ ui::wounded, ui::poison, ui::recovery, ui::light, ui::yin };
    const auto color = unsigned(numbers.mode) < std::size(colors) ? colors[numbers.mode] : ui::wounded;
    const bool gain = numbers.mode == 2 || numbers.mode == 3;
    int frame = 0;
    auto frameBackground = render.background(
        [&]
        {
            drawBattleSnapshot(numbers.scene);
            for (const auto& image : numbers.scene.actors)
                if (image.actor.ShowNumber > 0)
                {
                    const auto text = std::format("{}{}", gain ? "+" : "-", image.actor.ShowNumber);
                    const auto pos = render.getPositionOnScreen(
                        image.actor.X, image.actor.Y, numbers.scene.cameraX, numbers.scene.cameraY);
                    SDL_Rect box{ pos.x - 40, pos.y - 74 - frame * 2, 80, 24 };
                    render.label(text, { box.x + 1, box.y + 1, box.w, box.h }, ui::coal, 20, ui::Align::Center);
                    render.label(text, box, color, 20, ui::Align::Center);
                }
        });
    for (; frame <= 10; ++frame) { co_await battleFrame(preferences.battleSpeed); }
}

void GuiSession::drawBattleImages(
    const BattleSceneImage& scene, int cameraX, int cameraY, int movingActor, int movingFace, int fade)
{
    const auto& images = scene.actors;
    render.prepareBattleMap(scene);
    render.loadBfieldPart(cameraX, cameraY);
    std::vector<int> order;
    for (int actor = 0; actor < static_cast<int>(images.size()); ++actor)
        if (!images[actor].actor.Dead) order.push_back(actor);
    auto position = [&](int actor)
    {
        return actor == movingActor ? TPosition{ cameraX, cameraY } :
                                      TPosition{ images[actor].actor.X, images[actor].actor.Y };
    };
    std::sort(order.begin(), order.end(),
        [&](int a, int b)
        {
            const auto left = position(a), right = position(b);
            return left.x < right.x || (left.x == right.x && left.y < right.y);
        });
    for (int actor : order)
    {
        const auto p = position(actor);
        const int alpha = images[actor].role.CurrentHP <= 0 ? fade : 0;
        render.drawBattleActorImage(images[actor], p.x, p.y, cameraX, cameraY,
            actor == movingActor ? movingFace : images[actor].actor.Face, 0, alpha, alpha * 256 + 75);
    }
    std::vector<TBattleRole> progress;
    for (const auto& image : images) progress.push_back(image.actor);
    render.drawProgress(progress, scene.progress);
}

UiTask<void> GuiSession::playBattleMovement(const BattleMovementEvent& movement)
{
    if (movement.path.empty()) co_return;
    TPosition previous = movement.path.front();
    for (size_t step = 1; step < movement.path.size(); ++step)
    {
        const auto p = movement.path[step];
        const int face = p.x > previous.x ? 3 : p.x < previous.x ? 0 : p.y < previous.y ? 2 : 1;
        auto frameBackground = render.background(
            [&]
            {
                drawBattleImages(movement.scene, p.x, p.y, movement.actor, face);
            });
        co_await battleFrame(preferences.battleSpeed);
        previous = p;
    }
}

UiTask<void> GuiSession::driveGuiGameStep()
{
    if (view.state.battle.battleControl.has_value())
    {
        const auto action = co_await input.nextAction({ }, std::chrono::milliseconds(0));

        if (input.autoEscape() || (action && action->kind == UiActionKind::Cancel))
        {
            owner.beginAction(InterruptBattleAutoAction{ });
            input.clearAutoEscape();
            input.setKey(0);
            input.setButton(0);
        }
    }
    const auto pending = owner.pendingDecision();
    if (co_await answerGuiScriptInput()) { }
    else if (const auto* roster = std::get_if<BattleRosterDecision>(&pending))
    {
        const auto result = owner.beginAction(AnswerBattleRoster{ roster->id, co_await menus.selectTeamMembers() });
    }
    else if (const auto* turn = std::get_if<BattleCommandDecision>(&pending))
    {
        render.requestFrame();
        const auto command = co_await menus.selectGuiBattleCommand(turn->actor);
        const auto result = owner.beginAction(SubmitBattleAction{ turn->id, command });
    }
    else
    {
        auto advanced = owner.advanceAutomatic({ 1 });
        co_await playGuiGameEvents(std::move(advanced.events));
    }
    co_await playGuiGameEvents();
    co_return;
}

UiTask<bool> GuiSession::answerGuiScriptInput()
{
    const auto pending = owner.pendingDecision();
    if (const auto* decision = std::get_if<ScriptChoiceDecision>(&pending)) { co_await answerScriptChoice(*decision); }
    else if (const auto* decision = std::get_if<ScriptNumberDecision>(&pending))
    {
        int number = co_await enterNumber(decision->minimum, decision->maximum, preferences.centerX - 90,
            preferences.centerY - 100, decision->initial);
        owner.beginAction(AnswerScriptNumber{ decision->id, number });
    }
    else if (const auto* decision = std::get_if<ScriptTextDecision>(&pending))
    {
        auto titleLayer = render.layer(
            [&]
            {
                render.caption(decision->title, preferences.centerX - 133, preferences.centerY - 30, 266);
            });
        std::string text = decision->initial;
        bool accepted = co_await menus.enterString(text, preferences.centerX - 43, preferences.centerY + 10, 86, 20);
        owner.beginAction(AnswerScriptText{ decision->id, text, !accepted });
    }
    else if (const auto* decision = std::get_if<ScriptAimDecision>(&pending))
    {
        const auto request = *decision;
        GuiBattleAimResult result{ false, request.originX, request.originY };
        {
            GuiBattleAim aim{ request.actor, request.originX, request.originY, request.range };
            std::memcpy(aim.selection.distance, view.state.battle.battleField[3], sizeof(aim.selection.distance));
            result = co_await menus.selectGuiBattleAim(aim);
        }
        owner.beginAction(AnswerScriptAim{ request.id, result.x, result.y, !result.accepted });
    }
    else
        co_return false;
    co_return true;
}

UiTask<void> GuiSession::answerScriptChoice(ScriptChoiceDecision decision)
{
    if (decision.effect == ScriptChoiceEffect::StoreKey)
    {
        int key = co_await menus.key();
        switch (key)
        {
        case SDLK_LEFT: key = 154; break;
        case SDLK_RIGHT: key = 156; break;
        case SDLK_UP: key = 158; break;
        case SDLK_DOWN: key = 152; break;
        default: key = static_cast<int16_t>(key); break;
        }
        owner.beginAction(AnswerScriptKey{ decision.id, key });
    }
    else
    {
        const int selected = co_await menu(std::move(decision.options));
        owner.beginAction(AnswerScriptChoice{ decision.id, selected });
    }
}

UiTask<void> GuiSession::playGuiGameEvents()
{
    auto events = owner.advanceAutomatic({ 0 }).events;
    co_await playGuiGameEvents(std::move(events));
    co_return;
}

UiTask<void> GuiSession::playGuiGameEvents(std::vector<PresentationEvent> events)
{
    co_await present(std::move(events));
    co_return;
}

UiTask<void> GuiSession::present(std::vector<PresentationEvent> events) { co_await presentEvents(events); }

UiTask<void> GuiSession::presentEvents(std::span<const PresentationEvent> events)
{
    auto presentationMode
        = input.touch.enter(view.state.control.location == 2 ? TouchMode::Battle : TouchMode::Cutscene);
    auto show = [this](const auto& cue) -> UiTask<void>
    {
        struct PresentationScope
        {
            GuiRenderer& render;
            explicit PresentationScope(GuiRenderer& render) : render(render) { render.beginBattlePresentation(); }
            ~PresentationScope() { render.endBattlePresentation(); }
        } presentation(render);
        using T = std::decay_t<decltype(cue)>;
        if constexpr (std::is_same_v<T, DialogueEvent>)
            co_await dialogue(cue.text, cue.head, cue.mode, mods::dragonSpeakerPortrait(view, cue));
        else if constexpr (std::is_same_v<T, PartySkillEffectEvent>)
        {
            {
                render.requestFrame();
                auto skillPaint = [&]
                {
                    const bool medicine = cue.skill == PartySkill::Medicine;
                    menus.showSimpleStatus(cue.recipient, cue.role, 423, 67);
                    render.panel({ 207, 67, 202, medicine ? 103 : 77 });
                    render.label(roleDisplayName(view, cue.recipient, cue.role), { 225, 78, 166, 25 }, ui::light, 20);
                    render.label(medicine ? "增加生命" : "減少中毒", { 225, 106, 104, 24 }, ui::paper, 18);
                    render.label(std::to_string(cue.amount), { 329, 106, 62, 24 }, ui::recovery, 20, ui::Align::Right);
                    if (medicine)
                    {
                        render.label("減少受傷", { 225, 132, 104, 24 }, ui::paper, 18);
                        render.label(
                            std::to_string(cue.injury), { 329, 132, 62, 24 }, ui::recovery, 20, ui::Align::Right);
                    }
                };
                auto skillLayer = render.layer(skillPaint);
                render.requestFrame();
                co_await menus.key();
                render.requestFrame();
            }
        }
        else if constexpr (std::is_same_v<T, ItemChangeEvent>)
            co_await playItemChange(cue);
        else if constexpr (std::is_same_v<T, ScreenFadeEvent>)
        {
            if (cue.travel)
                co_await changeMap();
            else
                co_await fade(cue.out);
        }
        else if constexpr (std::is_same_v<T, MusicEvent>)
            audio.playMusic(cue.track, -1);
        else if constexpr (std::is_same_v<T, SoundEvent>)
            audio.playAttackSound(cue.sound, 0);
        else if constexpr (std::is_same_v<T, DelayEvent>)
            co_await delay(std::chrono::milliseconds(std::max(0, cue.milliseconds)));
        else if constexpr (std::is_same_v<T, PaletteWriteEvent>) { render.writePalette(cue); }
        else if constexpr (std::is_same_v<T, ScriptTextEvent>)
        {
            display.script.emplace_back(cue);
            if (cue.update) render.requestFrame();
        }
        else if constexpr (std::is_same_v<T, ScriptRectangleEvent>) { display.script.emplace_back(cue); }
        else if constexpr (std::is_same_v<T, ScriptPictureEvent>)
        {
            display.script.emplace_back(cue);
            render.requestFrame();
        }
        else if constexpr (std::is_same_v<T, ScriptNoticeEvent>)
            co_await playScriptNotice(cue);
        else if constexpr (std::is_same_v<T, ExtendedDialogueEvent>)
            co_await playExtendedDialogue(cue);
        else if constexpr (std::is_same_v<T, EndingEvent>)
            co_await playEnding(cue);
        else if constexpr (std::is_same_v<T, SceneAnimationEvent>)
            co_await playSceneAnimation(cue);
        else if constexpr (std::is_same_v<T, GameOverEvent>)
        {
            {
                auto messageLayer = render.layer(
                    [&]
                    {
                        const int x = preferences.centerX - 158;
                        render.panel({ x, 324, 316, 86 });
                        render.label(
                            "勝敗乃兵家常事，但是……", { x + 12, 337, 292, 28 }, ui::light, 21, ui::Align::Center);
                        render.label(
                            "地球上又多了一失蹤人口", { x + 12, 367, 292, 28 }, ui::ivory, 19, ui::Align::Center);
                    });
                render.requestFrame();
                co_await menus.key();
            }
        }
        else if constexpr (std::is_same_v<T, ScriptInstructionEvent>) { }
        else if constexpr (std::is_same_v<T, SceneEnteredEvent>)
        {
            render.initialScene();
            render.requestFrame();
            co_await exploration.showSceneName(cue.scene);
        }
        else if constexpr (std::is_same_v<T, IntroductionEvent>)
            co_await playIntroduction(cue.text);
        else if constexpr (std::is_same_v<T, BattleMovementEvent>)
            co_await playBattleMovement(cue);
        else if constexpr (std::is_same_v<T, BattleActionAnimationEvent>)
            co_await playBattleAction(cue);
        else if constexpr (std::is_same_v<T, BattleEffectEvent>)
            co_await playBattleEffect(cue);
        else if constexpr (std::is_same_v<T, BattleNumbersEvent>)
            co_await playBattleNumbers(cue);
        else if constexpr (std::is_same_v<T, BattleCommandResolvedEvent>) { }
        else if constexpr (std::is_same_v<T, BattleCaptionEvent>)
        {
            {
                auto frameBackground = render.background(
                    [&]
                    {
                        drawBattleSnapshot(cue.scene);
                    });
                auto captionLayer = render.layer(
                    [&]
                    {
                        const int length = drawLength(cue.text);
                        render.caption(
                            cue.text, preferences.centerX - length * 5, preferences.centerY - 150, length * 10 + 7);
                    });
                co_await battleFrame(500);
            }
        }
        else if constexpr (std::is_same_v<T, BattleActorReadyEvent>)
        {
            {
                auto frameBackground = render.background(
                    [&]
                    {
                        drawBattleSnapshot(cue.scene);
                    });
                auto captionLayer = render.layer(
                    [&]
                    {
                        const auto& actor = cue.scene.actors[cue.actor];
                        menus.showSimpleStatus(actor.actor.rnum, actor.role, render.screenWidth() - 198, 44);
                    });
                co_await battleFrame(450);
            }
        }
        else if constexpr (std::is_same_v<T, BattleStartedEvent>)
            co_await playBattleStarted(cue);
        else if constexpr (std::is_same_v<T, RoleProgressEvent>)
            co_await playRoleProgress(cue);
        else if constexpr (std::is_same_v<T, BattleFinishedEvent>)
        {
            {
                render.clearBattlePortraits();
                input.setKey(0);
                input.setButton(0);
                audio.stopMusic();
                audio.playMusic(cue.music >= 0 ? cue.music : previousBattleMusic, -1);
            }
        }
        else if constexpr (std::is_same_v<T, BattleProgressEvent>)
        {
            {
                auto frameBackground = render.background(
                    [&]
                    {
                        drawBattleSnapshot(cue.scene);
                    });
                co_await battleFrame(5);
            }
        }
        else if constexpr (std::is_same_v<T, BattleDeathsEvent>)
        {
            for (int fade = 0; fade <= 100; fade += 5)
            {
                auto frameBackground = render.background(
                    [&]
                    {
                        drawBattleImages(cue.scene, cue.scene.cameraX, cue.scene.cameraY, -1, 0, fade);
                    });
                co_await battleFrame(preferences.battleSpeed / 2);
            }
        }
        else if constexpr (std::is_same_v<T, SceneRefreshEvent>)
        {
            display.script.clear();
            render.initialScene();
            if (preferences.worldAnimationEnabled * preferences.sceneAnimationMode == 0) { render.requestFrame(); }
        }
        co_return;
    };
    for (const auto& value : events) co_await std::visit(show, value);
}

UiTask<void> GuiSession::showGuiCommandRejection(const ActionResult& outcome)
{
    if (outcome.accepted) co_return;
    auto promptLayer = render.layer(
        [&]
        {
            render.caption(outcome.reason, 120, 230, 560);
        });
    render.requestFrame();
    co_await menus.waitAnyKey();
    co_return;
}

UiTask<int> GuiSession::chooseGuiPartyMember(const std::vector<PartyMemberChoice>& members, const std::string& title,
    int16_t TRole::* primary, int16_t TRole::* secondary, int16_t TRole::* tertiary)
{
    if (members.empty()) co_return -1;
    render.requestFrame();
    auto promptLayer = render.layer(
        [&]
        {
            render.caption(title, 112, 34, 280);
        });
    render.requestFrame();
    std::vector<std::string> options;
    for (const auto& member : members)
    {
        auto line = member.name;
        for (auto field : { primary, secondary, tertiary })
            if (field) line += std::format(" {:4d}", view.state.campaign.roles[member.role].*field);
        options.push_back(std::move(line));
    }
    const int index = co_await menus.commonMenu(112, 70, 280, options);
    co_return index >= 0 && index < static_cast<int>(members.size()) ? members[index].role : -1;
}

UiTask<bool> GuiSession::confirmGuiItem(const std::string& title)
{
    render.requestFrame();
    auto promptLayer = render.layer(
        [&]
        {
            render.caption(title, 112, 34, 280);
        });
    render.requestFrame();
    const std::string options[]{ "取消", "繼續" };
    co_return co_await menus.commonMenu(112, 70, 88, options) == 1;
}

UiTask<ActionResult> GuiSession::useGuiItem(int item)
{
    const auto choices = queryItemUse(view, item);
    if (!choices.availability.accepted)
    {
        co_await showGuiCommandRejection(choices.availability);
        co_return choices.availability;
    }
    UseItemAction action{ item };
    if (choices.requiresReplacement)
    {
        if (!co_await confirmGuiItem(
                choices.type == 1 ? "此物品正有人裝備，是否繼續？" : "此秘笈正有人修煉，是否繼續？"))
            co_return ActionResult{ true, ActionStatus::Canceled, { } };
        action.replaceExisting = true;
    }
    if (choices.needsRecipient)
    {
        std::vector<PartyMemberChoice> members;
        for (const auto& recipient : choices.recipients)
            if (recipient.eligibility.accepted) members.push_back(recipient.member);
        const auto name
            = cp950toutf8(view.state.campaign.items[item].Name, sizeof(view.state.campaign.items[item].Name));
        const auto prompt = choices.type == 1 ? "誰要裝備 " : choices.type == 2 ? "誰要修煉 " : "誰要服用 ";
        action.recipient = co_await chooseGuiPartyMember(members, prompt + name);
        if (action.recipient < 0) co_return ActionResult{ true, ActionStatus::Canceled, { } };
        const auto recipient = std::find_if(choices.recipients.begin(), choices.recipients.end(),
            [&](const auto& entry)
            {
                return entry.member.role == action.recipient;
            });
        if (recipient->requiresTransformation)
        {
            if (!co_await confirmGuiItem("是否自宮？")) co_return ActionResult{ true, ActionStatus::Canceled, { } };
            action.acceptTransformation = true;
        }
    }
    const auto result = owner.beginAction(action);
    co_await showGuiCommandRejection(result);
    while (hasAutomaticWork(view.state) || needsGameInput(view.state)) co_await driveGuiGameStep();
    co_await playGuiGameEvents();
    co_return result;
}

UiTask<ActionResult> GuiSession::useGuiPartySkill(PartySkill skill)
{
    const auto choices = queryPartySkill(view, skill);
    if (!choices.availability.accepted)
    {
        co_await showGuiCommandRejection(choices.availability);
        co_return choices.availability;
    }
    const int actor = co_await chooseGuiPartyMember(choices.members,
        skill == PartySkill::Medicine ? "隊員醫療能力" : "隊員解毒能力",
        skill == PartySkill::Medicine ? &TRole::Medicine : &TRole::MedPoi);
    if (actor < 0) co_return ActionResult{ true, ActionStatus::Canceled, { } };
    const int recipient
        = co_await chooseGuiPartyMember(choices.members, skill == PartySkill::Medicine ? "生命/受傷" : "隊員中毒程度",
            skill == PartySkill::Medicine ? &TRole::CurrentHP : &TRole::Poison,
            skill == PartySkill::Medicine ? &TRole::MaxHP : nullptr,
            skill == PartySkill::Medicine ? &TRole::Hurt : nullptr);
    if (recipient < 0) co_return ActionResult{ true, ActionStatus::Canceled, { } };
    const auto result = owner.beginAction(UsePartySkillAction{ skill, actor, recipient });
    co_await showGuiCommandRejection(result);
    co_await playGuiGameEvents();
    co_return result;
}

UiTask<void> GuiSession::playSceneAnimation(const SceneAnimationEvent& animation)
{
    auto touchMode = input.touch.enter(TouchMode::Cutscene);
    if (!animation.scene || !render.surfaces().screen) co_return;
    auto image = *animation.scene;
    auto sceneBackground = render.background(
        [&]
        {
            render.drawScene(image);
        });
    render.initialScene(image);
    auto draw = [&](int milliseconds) -> UiTask<void>
    {
        render.requestFrame();
        co_await delay(std::chrono::milliseconds(milliseconds));
    };
    if (animation.kind == SceneAnimationKind::Pictures)
    {
        if (animation.sprites.empty()) co_return;
        const auto& first = animation.sprites.front();
        const int count = std::max(0, first.end - first.begin + 1);
        for (int frame = 0; frame <= count; ++frame)
        {
            for (const auto& sprite : animation.sprites)
            {
                if (sprite.event < 0)
                    image.picture = (sprite.begin + frame) / 2;
                else if (sprite.event < 200)
                    for (int field = 5; field <= (sprite.fullRange ? 7 : 5); ++field)
                        image.objects[sprite.event][field] = sprite.begin + frame;
            }
            render.initialScene(image);
            co_await draw(20);
        }
        co_return;
    }
    int x = animation.fromX, y = animation.fromY;
    auto move = [&](int nextX, int nextY) -> UiTask<void>
    {
        if (animation.kind == SceneAnimationKind::Walk)
        {
            image.face = nextX != x ? (nextX > x ? 3 : 0) : (nextY > y ? 1 : 2);
            image.x = nextX;
            image.y = nextY;
            image.step = image.step % 6 + 1;
            image.picture = view.content.beginWalkPic + image.face * 7 + image.step;
        }
        image.cameraX = nextX;
        image.cameraY = nextY;
        x = nextX;
        y = nextY;
        co_await draw(50);
    };
    while (y != animation.toY) co_await move(x, y + (y < animation.toY ? 1 : -1));
    while (x != animation.toX) co_await move(x + (x < animation.toX ? 1 : -1), y);
    if (animation.kind == SceneAnimationKind::Walk)
    {
        image.step = 0;
        image.picture = 2501 + image.face * 7;
        co_await draw(0);
    }
}

UiTask<void> GuiSession::playScriptNotice(const ScriptNoticeEvent& notice)
{
    const bool hasName = !notice.name.empty();
    const int width = std::clamp(36
            + 10
                * std::max({ drawLength(notice.name), drawLength(notice.detail),
                    drawLength(notice.label) + (notice.amount ? 7 : 0) }),
        190, render.screenWidth() - 56);
    const int x = preferences.centerX - width / 2;
    auto noticePaint = [&]
    {
        const int lines = 1 + hasName + !notice.detail.empty();
        render.panel({ x, 91, width, 24 * lines + 24 });
        if (hasName) render.label(notice.name, { x + 18, 103, width - 36, 24 }, ui::bronze);
        const int y = hasName ? 127 : 103;
        render.label(notice.label, { x + 18, y, width - 36 - (notice.amount ? 65 : 0), 24 }, ui::ivory, 19,
            notice.amount || hasName ? ui::Align::Left : ui::Align::Center);
        if (notice.amount)
            render.label(
                std::to_string(*notice.amount), { x + width - 80, y, 62, 24 }, ui::light, 19, ui::Align::Right);
        if (!notice.detail.empty()) render.label(notice.detail, { x + 18, y + 24, width - 36, 24 }, ui::paper, 17);
    };
    auto noticeLayer = render.layer(noticePaint);
    render.requestFrame();
    co_await menus.key();
    noticeLayer.hide();
    render.requestFrame();
}

UiTask<int> GuiSession::waitDialogueAdvance()
{
    while (true)
    {
        if (co_await input.nextEvent(std::chrono::milliseconds(20)))
        {
            const auto action = input.action();
            if (action.kind == UiActionKind::FocusLost) input.resetDialogue();
            if (auto key = input.releasedKey())
            {
                if (input.dialogueRelease(action.kind == UiActionKind::Confirm)) continue;
                co_return *key;
            }
        }
        if (input.dialogueHeld(input.confirmationHeld(), SDL_GetTicks())) co_return SDLK_RETURN;
    }
}

UiTask<void> GuiSession::dialogue(std::string talkstr, int headnum, int dismode, std::string variant)
{
    auto touchMode = input.touch.enter(TouchMode::Dialogue);
    const bool right = dismode == 1 || dismode == 4;
    const bool top = dismode == 0 || dismode == 2 || dismode == 4;
    const bool bust = headnum >= 0 && (right || dismode == 0 || dismode == 5);
    const int y = top ? 30 : render.screenHeight() - 154;
    const int width = render.screenWidth();
    const SDL_Rect picture{ right ? width - 166 : 34, y - 4, 132, 132 };
    const SDL_Rect box{ bust ? (right ? 34 : 182) : 87, y, width - (bust ? 216 : 174), 124 };

    std::vector<std::string> lines;
    std::string cur;
    int l = 0;
    for (size_t i = 0; i < talkstr.size();)
    {
        if (talkstr[i] == '*')
        {
            if (!cur.empty()) { lines.push_back(cur); }
            cur.clear();
            l = 0;
            i++;
            continue;
        }
        int fl = utf8follow(talkstr[i]);
        if ((uint8_t)talkstr[i] >= 0xE0) { l += 2; }
        else
        {
            l += 1;
        }
        cur += talkstr.substr(i, fl);
        i += fl;
        if (l >= 48)
        {
            lines.push_back(cur);
            cur.clear();
            l = 0;
        }
    }
    if (!cur.empty()) { lines.push_back(cur); }

    size_t pageStart = 0, visibleLines = 0;
    auto dialogueLayer = render.layer(
        [&]
        {
            render.panel(box);
            if (bust) render.portrait(headnum, picture, variant);
            const int inset = visibleLines == 4 ? 9 : 17;
            for (size_t row = 0; row < visibleLines; ++row)
                render.label(
                    lines[pageStart + row], { box.x + 22, y + inset + int(row) * 26, box.w - 46, 26 }, ui::ivory, 22);
            render.panel({ box.x + box.w - 24, y + box.h - 18, 10, 6 }, ui::Panel::Advance);
        });
    int li = 0;
    for (size_t i = 0; i < lines.size(); i++)
    {
        li++;
        visibleLines = li;
        if (li >= 4 && i < lines.size() - 1)
        {
            render.requestFrame();
            int key;
            do
            {
                key = co_await waitDialogueAdvance();
            } while (key == SDLK_LEFT || key == SDLK_RIGHT || key == SDLK_UP || key == SDLK_DOWN);
            li = 0;
            pageStart = i + 1;
            visibleLines = 0;
        }
    }
    render.requestFrame();
    int key;
    do
    {
        key = co_await waitDialogueAdvance();
    } while (key == SDLK_LEFT || key == SDLK_RIGHT || key == SDLK_UP || key == SDLK_DOWN);
    render.requestFrame();
}

UiTask<int> GuiSession::enterNumber(int minValue, int maxValue, int x, int y, int initialValue)
{
    auto touchMode = input.touch.enter(TouchMode::Menu);
    input.cleanKeyValue();
    int value = initialValue;
    if (minValue < -32768) { minValue = -32768; }
    if (maxValue > 32767) { maxValue = 32767; }

    // 13个按钮：0-9=数字, 10=±, 11=←, 12=AC, 13=OK
    std::string str[14];
    SDL_Rect buttons[14];
    for (int i = 0; i <= 9; i++)
    {
        str[i] = std::to_string(i);
        buttons[i].x = x + (i + 2) % 3 * 35 + 20;
        buttons[i].y = y + (3 - (i + 2) / 3) * 30 + 50;
        buttons[i].w = 25;
        buttons[i].h = 23;
    }
    str[10] = "±";
    buttons[10].x = x + 20;
    buttons[10].y = y + 140;
    buttons[10].w = 60;
    buttons[10].h = 23;
    str[11] = "←";
    buttons[11].x = x + 125;
    buttons[11].y = y + 50;
    buttons[11].w = 35;
    buttons[11].h = 23;
    str[12] = "AC";
    buttons[12].x = x + 125;
    buttons[12].y = y + 80;
    buttons[12].w = 35;
    buttons[12].h = 23;
    str[13] = "OK";
    buttons[13].x = x + 125;
    buttons[13].y = y + 110;
    buttons[13].w = 35;
    buttons[13].h = 53;
    int lastButton = 13;

    auto strv = std::format("{}~{}", minValue, maxValue);

    int menu = -1;
    int sure = 0;    // 1=键盘, 2=鼠标
    auto numberLayer = render.layer(
        [&]
        {
            render.panel({ x, y - 26, 180, 208 });
            render.label(strv, { x + 14, y - 18, 152, 22 }, ui::muted, 15, ui::Align::Center);
            render.fill({ x + 18, y + 8, 144, 28 }, ui::coal, 58);
            render.label(std::to_string(value), { x + 22, y + 8, 128, 28 }, ui::light, 21, ui::Align::Right);
            for (int i = 0; i <= lastButton; ++i)
            {
                render.fill(buttons[i], ui::rule, i == menu ? 34 : 11);
                render.label(str[i], buttons[i], i == menu || i == 13 ? ui::light : ui::ivory, 18, ui::Align::Center);
            }
        });
    render.requestFrame();

    auto buttonAt = [&](const UiAction& action)
    {
        for (int i = 0; i <= lastButton; ++i)
        {
            const auto& rect = buttons[i];
            if (action.x >= rect.x && action.x < rect.x + rect.w && action.y >= rect.y && action.y < rect.y + rect.h)
                return i;
        }
        return -1;
    };
    while (auto action = co_await input.nextAction())
    {
        switch (action->kind)
        {
        case UiActionKind::Key:
        case UiActionKind::Backspace:
        {
            const auto key = action->key;
            if (key >= SDLK_0 && key <= SDLK_9)
                menu = key - SDLK_0;
            else if (key >= SDLK_KP_1 && key <= SDLK_KP_9)
                menu = key - SDLK_KP_1 + 1;
            else if (key == SDLK_KP_0)
                menu = 0;
            else if (key == SDLK_MINUS || key == SDLK_KP_MINUS)
                menu = 10;
            else if (key == SDLK_DELETE || key == SDLK_BACKSPACE)
                menu = 11;
            else
                continue;
            sure = 1;
            break;
        }
        case UiActionKind::PointerMove: menu = buttonAt(*action); break;
        case UiActionKind::Confirm:
            if (action->fromPointer())
            {
                menu = buttonAt(*action);
                sure = menu >= 0 ? 2 : 0;
            }
            else
            {
                menu = lastButton;
                sure = 1;
            }
            break;
        default: continue;
        }
        // 刷新界面
        render.requestFrame();
        input.cleanKeyValue();
        // 计算数值变化
        if (sure > 0)
        {
            if (menu >= 0 && menu <= 9)
            {
                if ((double)value * 10 < 1E5) { value = 10 * value + menu; }
            }
            else if (menu == 10) { value = -value; }
            else if (menu == 11) { value = value / 10; }
            else if (menu == 12) { value = 0; }
            else if (menu == lastButton) { break; }
            if (sure == 1) { menu = -1; }
        }
        sure = 0;
    }
    numberLayer.hide();
    int result = regionParameter(value, minValue, maxValue);
    if (result != value)
    {
        render.requestFrame();
        auto msg = std::format("依據範圍自動調整為{}！", result);
        auto noticeLayer = render.layer(
            [&]
            {
                render.caption(msg, x, y, drawLength(msg) * 10 + 7);
            });
        render.requestFrame();
        co_await menus.waitAnyKey();
    }
    input.cleanKeyValue();
    co_return result;
}

static void narrativePage(GuiRenderer& render, const std::vector<std::string>& lines)
{
    // Some scripts position prose on the DOS canvas with empty lines.
    // Keep paragraph breaks, dropping only the page's outer padding.
    const auto blank = [](const std::string& s)
    {
        return s.find_first_not_of(" \t\r\n") == std::string::npos;
    };
    auto first = std::find_if_not(lines.begin(), lines.end(), blank);
    if (first == lines.end()) return;
    const auto last = std::find_if_not(lines.rbegin(), lines.rend(), blank).base();
    const int rows = int(last - first);
    int longest = 0;
    for (auto it = first; it != last; ++it) longest = std::max(longest, drawLength(*it));
    const int width = std::min(render.screenWidth() - 68, std::clamp(10 * longest + 64, 480, 684));
    const int step = std::clamp((render.screenHeight() - 98) / rows, 1, 28);
    const int height = std::max(126, step * rows + 48);
    const int x = (render.screenWidth() - width) / 2, y = (render.screenHeight() - height) / 2;
    render.panel({ x, y, width, height });
    const int top = y + (height - rows * step) / 2;
    for (int row = 0; row < rows; ++row)
        render.label(first[row], { x + 28, top + row * step, width - 56, step }, ui::ivory, 20);
    render.panel({ x + width - 25, y + height - 18, 10, 6 }, ui::Panel::Advance);
}

UiTask<void> GuiSession::playEnding(const EndingEvent& ending)
{
    auto touchMode = input.touch.enter(TouchMode::Dialogue);
    render.requestFrame();
    std::string str = ending.text;
    if (str.empty()) { co_return; }
    int len = (int)str.size();
    std::vector<std::string> visible;
    auto endingLayer = render.layer(
        [&]
        {
            narrativePage(render, visible);
        });
    std::string line;
    for (int i = 0; i <= len; i++)
    {
        if (i == len || str[i] == '\r')
        {
            if (!line.empty())
            {
                visible.push_back(line);
                render.requestFrame();
            }
            line.clear();
            if (i < len && str[i] == '\r' && i + 1 < len && str[i + 1] == '\n') { i++; }
        }
        else if (str[i] == '*')
        {
            co_await waitDialogueAdvance();
            visible.clear();
        }
        else if (str[i] != '\n') { line += str[i]; }
    }
    co_await menus.key();
}

UiTask<void> GuiSession::playExtendedDialogue(const ExtendedDialogueEvent& dialogue)
{
    auto touchMode = input.touch.enter(TouchMode::Dialogue);
    const int headnum = dialogue.head, showhead = dialogue.showHead;
    int place = dialogue.place;
    constexpr int rowSpacing = 25, colSpacing = 20, maxRow = 5;
    const std::string waitAnyKeyCode = "@@";
    const std::string delayCode = "##";
    const std::string nextLineCode = "**";
    const int maxCol = (render.screenWidth() - 268) / colSpacing;

    if (place > 2) place = 5 - place;
    const bool bust = showhead == 0 && headnum >= 0;
    const bool right = place == 1;
    const int y = render.screenHeight() - 200;
    const SDL_Rect picture{ right ? render.screenWidth() - 166 : 34, y + 21, 132, 132 };
    const SDL_Rect box{ bust ? (right ? 34 : 182) : 87, y, render.screenWidth() - (bust ? 216 : 174), 174 };
    const int talkX = box.x + 16, talkY = y + (dialogue.name.empty() ? 22 : 36);
    const int talkW = maxCol, talkH = maxRow;

    // The six shorthand colors follow the UI palette. Preserve both
    // foreground and shadow indices for explicit mod palette pairs.
    constexpr Uint32 colors[]{ ui::ivory, ui::light, ui::wounded, ui::yin, ui::recovery, ui::yang };
    const bool custom = unsigned(dialogue.color) >= std::size(colors);
    const Uint32 initial = custom ? render.colColor(dialogue.color & 0xff) : colors[dialogue.color];
    const Uint32 shadow = custom ? render.colColor((dialogue.color >> 8) & 0xff) : 0;
    auto foreground = initial;
    bool useShadow = custom;

    std::string talkStr = " " + dialogue.text;
    const auto& nameStr = dialogue.name;

    struct TextRun
    {
        std::string text;
        int x, y;
        uint32_t foreground;
        bool useShadow;
    };

    std::vector<TextRun> visibleText;
    auto dialogueLayer = render.layer(
        [&]
        {
            render.panel(box);
            if (bust) render.portrait(headnum, picture);
            if (!nameStr.empty()) render.label(nameStr, { talkX + 5, y + 9, box.w - 40, 24 }, ui::bronze, 20);
            for (const auto& run : visibleText)
            {
                if (run.useShadow) render.label(run.text, { run.x + 1, run.y, colSpacing, rowSpacing }, shadow, 20);
                render.label(run.text, { run.x, run.y, colSpacing, rowSpacing }, run.foreground, 20);
            }
            render.panel({ box.x + box.w - 24, y + box.h - 18, 10, 6 }, ui::Panel::Advance);
        });
    // 显示对话
    render.requestFrame();
    int len = (int)talkStr.size();
    int i = 0;    // 0-based index in C++
    input.cleanKeyValue();
    while (true)
    {
        visibleText.clear();
        render.requestFrame();

        int ix = 0, iy = 0;
        bool skipSync = false;
        while (true)
        {
            const auto action
                = co_await input.nextAction({ }, std::chrono::milliseconds(skipSync || preferences.skipTalk ? 0 : 5));
            // ESC / 右键 - 跳过
            if (action && action->kind == UiActionKind::Cancel)
            {
                skipSync = true;
                preferences.skipTalk = 1;
                break;
            }
            // Enter/Space/左键 - 加速
            if (action && action->kind == UiActionKind::Confirm)
            {
                skipSync = true;
                preferences.skipTalk = 0;
            }
            if (!(ix < talkW && iy < talkH && i < len)) { break; }

            // 检查@@等待按键
            if (i + 1 < len && talkStr.substr(i, 2) == waitAnyKeyCode)
            {
                i += 2;
                co_await waitDialogueAdvance();
                continue;
            }
            // 检查##延时
            if (i + 1 < len && talkStr.substr(i, 2) == delayCode)
            {
                i += 2;
                co_await delay(std::chrono::milliseconds(500));
                continue;
            }
            // 检查**换行
            if (i + 1 < len && talkStr.substr(i, 2) == nextLineCode)
            {
                iy++;
                ix = 0;
                i += 2;
                if (iy >= talkH)
                {
                    if (i < len) { co_await waitDialogueAdvance(); }
                    break;
                }
                continue;
            }
            if (i + 1 < len && talkStr[i] == '^')
            {
                const char code = talkStr[i + 1];
                if (code == '^' || (code >= '0' && code <= '5'))
                {
                    foreground = code == '^' ? initial : colors[code - '0'];
                    useShadow = code == '^' && custom;
                    i += 2;
                    continue;
                }
            }
            // 写字符
            if (i < len)
            {
                int len_utf8 = utf8follow(talkStr[i]);
                std::string tempstr = talkStr.substr(i, len_utf8);
                int xtemp = talkX + colSpacing * ix;
                // Pascal: uint16(tempstr[1]) < $1000 始终为真, 所有字符都 +5
                xtemp += 5;
                visibleText.push_back({ tempstr, xtemp, talkY + rowSpacing * iy, foreground, useShadow });
                i += len_utf8;
            }
            if (!skipSync && preferences.skipTalk == 0) { render.requestFrame(); }
            ix++;
            if (ix >= talkW || iy >= talkH)
            {
                ix = 0;
                iy++;
                if (iy >= talkH)
                {
                    if (i < len)
                    {
                        render.requestFrame();
                        if (preferences.skipTalk == 0)
                        {
                            co_await waitDialogueAdvance();
                            if (skipSync) { co_await waitDialogueAdvance(); }
                            skipSync = false;
                        }
                    }
                    render.requestFrame();
                    break;
                }
            }
        }
        if (i >= len) { break; }
    }
    render.requestFrame();
    if (preferences.skipTalk == 0) { co_await waitDialogueAdvance(); }
}

// StartAmi: 显示开场文字(list/start.txt)
UiTask<void> GuiSession::playIntroduction(std::string str)
{
    auto touchMode = input.touch.enter(TouchMode::Dialogue);
    co_await fade(true);

    // The shipped UTF-8 prologue starts with a BOM on a padding line.
    if (str.starts_with("\xef\xbb\xbf")) str.erase(0, 3);
    if (str.empty()) { co_return; }
    int len = (int)str.size();
    str.push_back('\r');

    std::vector<std::string> visible;
    auto introductionLayer = render.layer(
        [&]
        {
            narrativePage(render, visible);
        });

    int p = 0;
    for (int i = 0; i <= len; i++)
    {
        if (str[i] == '\n') { str[i] = ' '; }
        if (str[i] == '\r')
        {
            std::string line = str.substr(p, i - p);
            visible.push_back(line);
            p = i + 1;
            render.requestFrame();
        }
        if (str[i] == '*')
        {
            str[i] = ' ';
            co_await waitDialogueAdvance();
            visible.clear();
        }
    }
    co_await waitDialogueAdvance();
    co_await fade(true);
    introductionLayer.hide();
}

}    // namespace kysppc

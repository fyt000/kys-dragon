#include <kys/map_effects/cli.hpp>
#include "kys_capture.h"
#include "kys_frame_timing.h"
#include "kys_battle_control.h"
#include "kys_commands.h"
#include "kys_content.h"
#include "kys_gui_context.h"
#include "kys_frontend.h"
#include "kys_presentation.h"
#include "kys_failure_reporting.h"
#include "mods/dragon_portraits.h"

#include <SDL3_image/SDL_image.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <limits>
#include <set>
#include <stdexcept>

namespace kysppc
{
namespace fs = std::filesystem;

static int positive(std::string_view value)
{
    int n{ };
    auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), n);
    if (error != std::errc{ } || end != value.data() + value.size() || n < 1)
        throw std::runtime_error("Expected a positive integer, got " + std::string(value));
    return n;
}

static void viewIds(std::string_view option, std::set<int>& ids)
{
    const auto equal = option.find('=');
    if (equal == option.npos) return;
    auto list = option.substr(equal + 1);
    for (;;)
    {
        const auto comma = list.find(',');
        auto value = list.substr(0, comma);
        int id{ };
        const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), id);
        if (error != std::errc{ } || end != value.data() + value.size() || id < 0)
            throw std::runtime_error("Expected a comma-separated list of nonnegative map IDs");
        ids.insert(id);
        if (comma == list.npos) break;
        list.remove_prefix(comma + 1);
    }
}

// Pick a populated view without invoking any travel, entrance or event code.
// The camera may be over an obstacle. There is deliberately no extra actor.
static SceneImage sceneView(const CampaignData& campaign, int id)
{
    SceneImage result;
    result.scene = id;
    std::memcpy(result.tiles, campaign.sceneTiles[id], sizeof(result.tiles));
    std::memcpy(result.objects, campaign.sceneEvents[id], sizeof(result.objects));
    const auto& entry = campaign.scenes[id];
    std::array<int, mapPicture::decode(std::numeric_limits<int16_t>::max()) + 1> frequency{ };
    for (const auto& column : result.tiles[scene::Building])
        for (const int word : column)
            if (word > 0) ++frequency[mapPicture::decode(word)];
    int weights[scene::side][scene::side];
    for (int x = 0; x < scene::side; ++x)
        for (int y = 0; y < scene::side; ++y)
        {
            const int event = result.tiles[scene::Event][x][y];
            const bool visible
                = size_t(event) < std::size(result.objects) && result.objects[event][scene::EventPicture] > 0;
            const int object = mapPicture::decode(result.tiles[scene::Building][x][y]);
            // Hundreds of identical rock or tree cells often enclose the
            // entire playable area. Prefer open paths and less common props.
            int weight = result.tiles[scene::Ground][x][y] > 0 ? 2 : 0;
            if (object > 0) weight = frequency[object] > 240 ? 0 : frequency[object] > 70 ? 3 : 7;
            weights[x][y] = weight + 6 * (result.tiles[scene::Upper][x][y] > 0) + 64 * visible;
        }
    int best = -1;
    for (int x = 3; x < scene::side; x += 4)
        for (int y = 3; y < scene::side; y += 4)
        {
            int score = std::max(0, 80 - std::abs(x - entry.EntranceX) - std::abs(y - entry.EntranceY));
            for (int i = 0; i < scene::side; ++i)
                for (int j = 0; j < scene::side; ++j)
                {
                    const int u = std::abs((j - y) - (i - x)), v = std::abs((i - x) + (j - y) - 3);
                    if (u > 20 || v > 21) continue;
                    score += weights[i][j] * (u < 10 && v < 10 ? 3 : 1);
                }
            if (score > best)
            {
                best = score;
                result.cameraX = x;
                result.cameraY = y;
            }
        }
    return result;
}

// Use the original deployment coordinates to frame each layout. The four
// unused Dragon layouts still get a camera over the open part of the map.
static BattleSceneImage battleView(const GameContent& content, int id)
{
    const auto terrain = content.battleLayout(id);
    if (terrain.empty()) throw std::runtime_error(std::format("Invalid battlefield layout {}", id));
    int64_t sx = 0, sy = 0, n = 0;
    auto add = [&](int x, int y)
    {
        if (!scene::valid(x, y) || (!x && !y)) return;
        sx += x;
        sy += y;
        ++n;
    };
    for (const auto& war : content.battles)
        if (war.BFieldNum == id)
        {
            for (size_t i = 0; i < std::size(war.TeamX); ++i) add(war.TeamX[i], war.TeamY[i]);
            for (size_t i = 0; i < std::size(war.Enemy); ++i)
                if (war.Enemy[i] >= 0) add(war.EnemyX[i], war.EnemyY[i]);
        }
    if (!n)
        for (int i = 0; i < scene::cells; ++i)
            if (terrain[i] > 0 && terrain[scene::cells + i] <= 0) add(i / scene::side, i % scene::side);
    BattleSceneImage image;
    image.map = id;
    image.cameraX = n ? int((sx + n / 2) / n) : scene::side / 2;
    image.cameraY = n ? int((sy + n / 2) / n) : scene::side / 2;
    return image;
}

// Ordinary captures run in isolation. A route explicitly keeps the same
// renderer across commands so movement, cold decodes and cache hits are visible.
class NativeCapture final : public CommandObserver
{
public:
    CaptureRenderer captureRenderer = CaptureRenderer::Auto;
    fs::path output;
    std::set<int> steps, sceneIds, battleIds;
    std::optional<SDL_Point> sceneAt;
    int width = 1600, height = 900;
    bool motion = false, playback = false, bmp = false;
    bool itemSheets = false, portraitSheets = false, sceneViews = false, battleViews = false, route = false;
    std::optional<std::string> artwork;
    CombatArtwork combat;
    EnvironmentOptions environment;
    std::optional<WorldZoom> zoom;
    int ambientFrames = 1, interval = 80, benchmarkFrames = 0;

    bool selected(int n) const { return steps.empty() || steps.contains(n); }

    bool wantsAnimation(int n) const override { return (motion || playback) && selected(n); }

    bool captures(const PresentationEvent& event) const override
    {
        if (playback) return playbackEvent(event).scene != nullptr;
        return std::holds_alternative<BattleActionAnimationEvent>(event)
            || std::holds_alternative<BattleEffectEvent>(event);
    }

    void afterStep(Game& game, int step, std::string_view tool, std::span<const PresentationEvent> events) override
    {
        if (!selected(step)) return;
        if (playback && events.empty())
        {
            last = step;
            return;
        }
        const auto view = game.view();
        const auto& state = view.state;
        if (!playback && !state.control.campaignStarted && isMapLocation(state.control.location))
        {
            if (!steps.empty()) throw std::runtime_error(std::format("No playable map at step {}", step));
            return;
        }
        if (!report.is_open())
        {
            if (!fs::create_directories(output)) throw std::runtime_error("--capture needs a new output directory");
            report.open(output / "frames.jsonl", std::ios::binary);
            if (!report) throw std::runtime_error("Cannot create capture index");
        }
        if (!gui)
        {
            gui = std::make_unique<GuiSession>(game);
            if (playback) gui->input.tasks().setFrameHandler({ });
            gui->setArtwork(artwork, combat);
            gui->setEnvironment(environment);
            gui->setWorldZoom(zoom);
            gui->preferences.resolutionX = width;
            gui->preferences.resolutionY = height;
            initializePresentation(gui->view, gui->preferences, gui->render);
            gui->render.initializeCapture(captureRenderer);
        }
        auto& renderer = gui->render;
        // Presentation initialization mounts the same game-local kit as the desktop. Freeze
        // its clock before the first draw, including after a route step.
        const auto& sky = gui->preferences.environment;
        const auto firstTime = environment.fixedTime.value_or(0);
        renderer.setCaptureTime(firstTime);
        std::srand(step);    // Presentation-only flashes use visualRandom().
        // Lighting and world metadata follow the rendered content, even
        // when the command has already moved the simulation to another map.
        enum class FrameSource
        {
            Gameplay,
            ScenePreview,
            Battle,
            Sheet
        };

        struct Preview
        {
            int id, x, y;
        };

        auto capture = [&](const std::string& suffix, FrameSource source, std::string_view fields = { },
                           std::optional<Preview> preview = { })
        {
            const auto name = std::format("{:04}{}.{}", step, suffix, bmp ? "bmp" : "png");
            const auto start = std::chrono::steady_clock::now();
            const auto backend = renderer.captureFrame(surface);
            const auto elapsed = std::chrono::steady_clock::now() - start;
            const auto file = (output / name).string();
            const bool saved
                = bmp ? SDL_SaveBMP(surface.get(), file.c_str()) : IMG_SavePNG(surface.get(), file.c_str());
            if (!saved) throw std::runtime_error(std::format("Cannot save {}: {}", name, SDL_GetError()));
            report << std::format(
                "{{\"file\":\"{}\",\"step\":{},\"tool\":\"{}\",\"location\":{},\"rng\":{},"
                "\"width\":{},\"height\":{},\"renderer\":\"{}\"",
                name, step, tool, int(state.control.location), state.random, width, height, backend)
                   << fields;
            if (route)
                report << std::format(",\"drawMs\":{:.3f}", std::chrono::duration<double, std::milli>(elapsed).count());
            if (route || benchmarkFrames) report << ",\"render\":" << renderer.renderStats().json();
            // Deferred renderers finalize the depth map during captureFrame.
            if (preview)
                report << std::format(",\"{}View\":{{\"id\":{},\"x\":{},\"y\":{},\"depthCrc\":{}}}",
                    source == FrameSource::ScenePreview ? "scene" : "battle", preview->id, preview->x, preview->y,
                    renderer.sceneDepthCrc());
            const bool gameplay = source == FrameSource::Gameplay;
            if (gameplay && state.control.location == GameLocation::World)
            {
                const auto viewport = renderer.worldView();
                report << std::format(",\"world\":{{\"x\":{},\"y\":{},\"player\":{}}}", state.exploration.worldX,
                    state.exploration.worldY, renderer.worldActorPicture());
                report << std::format(",\"worldView\":[{},{}]", viewport.width, viewport.height);
            }
            const bool combat
                = source == FrameSource::Battle || (gameplay && state.control.location == GameLocation::Battle);
            if (!sky.directory.empty()
                && (source == FrameSource::ScenePreview || (combat && sky.battles())
                    || (gameplay && isExplorationMap(state.control.location))))
                report << std::format(
                    ",\"environment\":{{\"timeMs\":{},\"weather\":\"{}\",\"light\":\"{}\",\"reflections\":{},\"details\":{}}}",
                    *sky.fixedTime, weatherName(renderer.currentWeather()), sunlightName(sky.light), sky.reflections,
                    sky.details);
            else if (ambientFrames > 1 && (preview || gameplay))
                report << std::format(",\"timeMs\":{}", *sky.fixedTime);
            report << "}\n";
            if (!report) throw std::runtime_error("Cannot write capture index");
        };
        const auto capturePreview = [&](std::string name, FrameSource source, Preview camera)
        {
            for (int n = 0; n < ambientFrames; ++n)
            {
                renderer.setCaptureTime(n ? (firstTime + uint64_t(n) * interval) % 86400000 : firstTime);
                capture(n ? std::format("{}-ambient-{:04}", name, n) : name, source, { }, camera);
            }
        };
        int sequence = 0;
        for (const auto& event : events)
        {
            ++sequence;
            if (playback)
            {
                // Only noninteractive battle events are queued for playback.
                // Retain the event's own terrain and actors even when the
                // command has already returned the player to the scene.
                const auto info = playbackEvent(event);
                renderer.prepareBattleAssets(*info.scene);
                int frame = 0;
                gui->recordBattleFrame = [&](int delay)
                {
                    if (delay <= 0) delay = static_cast<int>(frameTiming::interval.count());
                    renderer.setCaptureTime((firstTime + elapsedMs) % 86400000);
                    auto timing = std::format(
                        ",\"timeMs\":{},\"durationMs\":{},\"kind\":\"{}\",\"event\":{},\"frame\":{},\"map\":{}",
                        elapsedMs, delay, info.kind, sequence, frame, info.scene->map);
                    if (info.actor >= 0)
                    {
                        const auto& actor = info.scene->actors.at(info.actor);
                        timing += std::format(
                            ",\"actor\":{},\"head\":{},\"role\":{}", info.actor, actor.role.HeadNum, actor.actor.rnum);
                        if (!std::holds_alternative<BattleMovementEvent>(event))
                            timing += std::format(",\"facing\":{}", actor.actor.Face);
                    }
                    if (const auto* action = std::get_if<BattleActionAnimationEvent>(&event))
                    {
                        const auto timeline = renderer.battleAction(*action);
                        const int picture = timeline.begin + frame;
                        timing += std::format(",\"picture\":{}", picture);
                        if (action->sound >= 0 && picture == timeline.soundAt)
                            timing += std::format(",\"attackSound\":{}", action->sound);
                    }
                    if (const auto* effect = std::get_if<BattleEffectEvent>(&event))
                        timing += std::format(",\"effect\":{}", effect->effect);
                    capture(std::format("-{:03}-{}-{:03}", sequence, info.kind, frame), FrameSource::Battle, timing);
                    elapsedMs += delay;
                    ++frame;
                };
                gui->startFlow(gui->presentEvents({ &event, 1 }));
                if (gui->iterate()) throw std::runtime_error("Unexpected interactive wait during battle capture");
                gui->recordBattleFrame = { };
                continue;
            }
            renderer.beginBattlePresentation();
            if (const auto* action = std::get_if<BattleActionAnimationEvent>(&event))
            {
                renderer.prepareBattleAssets(action->scene);
                const auto timeline = renderer.battleAction(*action);
                for (int f = timeline.begin; f <= timeline.end; ++f)
                {
                    auto layer = renderer.background(
                        [&]
                        {
                            renderer.drawBattleSnapshot(
                                action->scene, { .actionActor = action->actor, .actionFrame = f });
                        });
                    capture(std::format("-{:03}-fight-{:03}", sequence, f), FrameSource::Battle,
                        std::format(",\"kind\":\"fight\",\"picture\":{}", f));
                }
            }
            if (const auto* effect = std::get_if<BattleEffectEvent>(&event))
            {
                renderer.prepareBattleAssets(effect->scene);
                const auto timeline = effectTimeline(view.content, *effect);
                for (int t = 0; t < timeline.count; ++t)
                {
                    auto layer = renderer.background(
                        [&]
                        {
                            renderer.drawBattleSnapshot(
                                effect->scene, { .effect = effect, .timeline = timeline, .effectTick = t });
                        });
                    capture(std::format("-{:03}-eft{:02}-{:03}", sequence, effect->effect, t), FrameSource::Battle,
                        std::format(",\"kind\":\"eft\",\"effect\":{}", effect->effect));
                }
            }
            renderer.endBattlePresentation();
        }
        if (playback)
        {
            last = step;
            return;
        }
        if (state.control.location == GameLocation::Battle)
        {
            BattleSceneImage battle;
            battle.progress = state.campaign.semiRealTime == 1;
            battle.actors = captureBattleImages(state);
            renderer.prepareBattleAssets(battle);
        }
        // The CLI has no GUI event loop to deliver invalidations on script
        // edits. Only reuse immutable world data, or identical scene layers.
        bool reuse = route && lastLocation == state.control.location && state.control.location == GameLocation::World;
        if (route && state.control.location == GameLocation::Scene)
        {
            const auto scene = renderer.sceneImage();
            reuse = lastLocation == GameLocation::Scene && lastScene.scene == scene.scene
                && !std::memcmp(lastScene.tiles, scene.tiles, sizeof(scene.tiles))
                && !std::memcmp(lastScene.objects, scene.objects, sizeof(scene.objects));
            lastScene = scene;
        }
        if (!reuse) renderer.invalidateMap();
        lastLocation = state.control.location;
        capture("", FrameSource::Gameplay);
        if (isMapLocation(state.control.location))
        {
            if (benchmarkFrames)
            {
                // Measure drawing separately from file encoding and I/O.
                std::ofstream timings(output / "timings.jsonl", std::ios::app);
                for (const bool rebuild : { false, true })
                {
                    std::vector<double> samples;
                    std::string_view backend;
                    RenderStats totals;
                    for (int n = 0; n < benchmarkFrames; ++n)
                    {
                        if (rebuild) renderer.invalidateMap();
                        const auto start = std::chrono::steady_clock::now();
                        const auto used = renderer.captureFrame(surface);
                        const auto elapsed = std::chrono::steady_clock::now() - start;
                        backend = n && backend != used ? "mixed" : used;
                        if (!n)
                            totals = renderer.renderStats();
                        else
                            totals.add(renderer.renderStats());
                        samples.push_back(std::chrono::duration<double, std::milli>(elapsed).count());
                    }
                    std::ranges::sort(samples);
                    timings << std::format(
                        "{{\"step\":{},\"rebuild\":{},\"frames\":{},\"renderer\":\"{}\",\"medianMs\":{:.3f},\"p95Ms\":{:.3f},\"render\":{}}}\n",
                        step, rebuild, benchmarkFrames, backend, samples[samples.size() / 2],
                        samples[(samples.size() * 95 - 1) / 100], totals.json(benchmarkFrames));
                }
                if (!timings) throw std::runtime_error("Cannot write capture timings");
            }
            for (int n = 1; n < ambientFrames; ++n)
            {
                renderer.setCaptureTime((*sky.fixedTime + interval) % 86400000);
                capture(std::format("-ambient-{:04}", n), FrameSource::Gameplay);
            }
        }
        if (sceneViews && state.control.campaignStarted)
        {
            if (!sceneIds.empty() && *sceneIds.rbegin() >= state.campaign.sceneAmount)
                throw std::runtime_error("Scene view ID outside the active campaign");
            renderer.setCaptureTime(firstTime);
            renderer.invalidateMap();
            for (int id = 0; id < state.campaign.sceneAmount; ++id)
            {
                if (!sceneIds.empty() && !sceneIds.contains(id)) continue;
                auto image = sceneView(state.campaign, id);
                if (sceneAt)
                {
                    image.cameraX = sceneAt->x;
                    image.cameraY = sceneAt->y;
                }
                auto layer = renderer.background(
                    [&]
                    {
                        renderer.drawScene(image, GuiRenderer::MapView::Preview);
                    });
                capturePreview(std::format("-scene-{:03}", id), FrameSource::ScenePreview,
                    Preview{ id, image.cameraX, image.cameraY });
            }
            sceneViews = false;
        }
        if (battleViews && state.control.campaignStarted)
        {
            renderer.setCaptureTime(firstTime);
            if (view.content.battleFieldOffsets.empty()) throw std::runtime_error("No battle layouts to capture");
            if (!battleIds.empty() && size_t(*battleIds.rbegin()) >= view.content.battleFieldOffsets.size())
                throw std::runtime_error("Battle view ID outside the active layouts");
            // Standalone battle previews have no parent visit. In particular,
            // the last --scene-views camera must not dictate their weather.
            renderer.resetMapVisit();
            for (int id = 0; id < int(view.content.battleFieldOffsets.size()); ++id)
            {
                if (!battleIds.empty() && !battleIds.contains(id)) continue;
                const auto image = battleView(view.content, id);
                auto layer = renderer.background(
                    [&]
                    {
                        renderer.prepareBattleMap(image);
                        renderer.loadBfieldPart(image.cameraX, image.cameraY, GuiRenderer::MapView::Preview);
                    });
                capturePreview(
                    std::format("-battle-{:03}", id), FrameSource::Battle, Preview{ id, image.cameraX, image.cameraY });
            }
            battleViews = false;
        }
        if (portraitSheets && state.control.campaignStarted)
        {
            // Exercise direct numbers, live roles and the reviewed script cues.
            constexpr int columns = 10, page = 5 * columns;
            auto sheets = [&](std::string_view bank, int count, auto draw)
            {
                for (int first = 0; first < count; first += page)
                {
                    auto layer = renderer.background(
                        [&]
                        {
                            for (int i = 0; i < page && first + i < count; ++i)
                            {
                                const int id = first + i, x = 10 + 80 * (i % columns), y = 62 + 90 * (i / columns);
                                auto label = draw(id, x, y);
                                renderer.drawEngText(label, x + 5, y + 2, 0xffdddddd);
                            }
                        });
                    capture(std::format("-{}-{:03}", bank, first), FrameSource::Sheet);
                }
            };
            sheets("heads", renderer.ensurePortraits(),
                [&](int id, int x, int y)
                {
                    renderer.drawHeadPic(id, x, y);
                    return std::format("H{:03}", id);
                });
            sheets("roles", state.campaign.roleCount,
                [&](int id, int x, int y)
                {
                    renderer.drawRolePortrait(id, state.campaign.roles[id], x, y);
                    return std::format("R{:03}", id);
                });
            const auto cues = mods::dragonPortraitCues();
            sheets("speakers", int(cues.size()),
                [&](int id, int x, int y)
                {
                    const auto& cue = cues[id];
                    renderer.drawHeadPic(cue.head, x, y, mods::dragonSpeakerPortrait(view, cue));
                    return std::format("T{:04}", cue.talk);
                });
            portraitSheets = false;
        }
        if (itemSheets && !last)
        {
            // Run the inventory's real lookup (including loose overrides) once
            // per replay. Never give the player items or change the campaign.
            constexpr int columns = 18, page = columns * 10, pitch = 42;
            for (int first = 0; first < state.campaign.itemCount; first += page)
            {
                auto layer = renderer.background(
                    [&]
                    {
                        for (int i = 0; i < page && first + i < state.campaign.itemCount; ++i)
                            renderer.drawIPic(first + i, 21 + (i % columns) * pitch, 14 + (i / columns) * pitch);
                    });
                capture(std::format("-items-{:03}", first), FrameSource::Sheet);
            }
        }
        last = step;
        if (!route) gui.reset();
    }

    void finish() override
    {
        gui.reset();
        if (playback && !elapsedMs) throw std::runtime_error("No battle animations at the selected steps");
        if (!last || (!steps.empty() && last < *steps.rbegin()))
            throw std::runtime_error("Requested capture step was not reached");
        if (sceneViews) throw std::runtime_error("--scene-views needs an active campaign");
        if (battleViews) throw std::runtime_error("--battle-views needs an active campaign");
        if (portraitSheets) throw std::runtime_error("--portrait-sheets needs an active campaign");
        report.close();
        if (!report) throw std::runtime_error("Cannot finish capture index");
    }

private:
    struct PlaybackEvent
    {
        const BattleSceneImage* scene;
        std::string_view kind;
        int actor = -1;
    };

    static PlaybackEvent playbackEvent(const PresentationEvent& event)
    {
        if (auto p = std::get_if<BattleMovementEvent>(&event)) return { &p->scene, "move", p->actor };
        if (auto p = std::get_if<BattleActionAnimationEvent>(&event)) return { &p->scene, "fight", p->actor };
        if (auto p = std::get_if<BattleEffectEvent>(&event)) return { &p->scene, "eft", p->actor };
        if (auto p = std::get_if<BattleNumbersEvent>(&event)) return { &p->scene, "numbers" };
        if (auto p = std::get_if<BattleCaptionEvent>(&event)) return { &p->scene, "caption" };
        if (auto p = std::get_if<BattleActorReadyEvent>(&event)) return { &p->scene, "ready", p->actor };
        if (auto p = std::get_if<BattleDeathsEvent>(&event)) return { &p->scene, "fade" };
        if (auto p = std::get_if<BattleProgressEvent>(&event)) return { &p->scene, "progress" };
        return { };
    }

    int64_t elapsedMs = 0;
    std::unique_ptr<GuiSession> gui;
    SurfaceHandle surface;
    SceneImage lastScene{ };
    std::optional<GameLocation> lastLocation;
    std::ofstream report;
    int last = 0;
};

int runDesktopCli(int argc, char** argv)
{
    configureNativeFailureReporting();
    try
    {
        NativeCapture observer;
        int kept = 1;
        bool options = false;
        for (int i = 1; i < argc; ++i)
        {
            const std::string_view key(argv[i]);
            if (key == "--capture" && i + 1 < argc)
                observer.output = argv[++i];
            else if (key == "--capture-renderer" && i + 1 < argc)
            {
                const std::string_view value(argv[++i]);
                if (value == "auto")
                    observer.captureRenderer = CaptureRenderer::Auto;
                else if (value == "gpu")
                    observer.captureRenderer = CaptureRenderer::Gpu;
                else if (value == "cpu")
                    observer.captureRenderer = CaptureRenderer::Cpu;
                else
                    throw std::runtime_error("Use --capture-renderer auto|gpu|cpu");
                options = true;
            }
            else if (key == "--hd" && i + 1 < argc && !observer.artwork)
            {
                observer.artwork = argv[++i];
                options = true;
            }
            else if (key == "--classic" && !observer.artwork)
            {
                observer.artwork = "";
                options = true;
            }
            else if (key == "--steps" && i + 1 < argc)
            {
                options = true;
                std::string_view list(argv[++i]);
                for (;;)
                {
                    auto comma = list.find(',');
                    observer.steps.insert(positive(list.substr(0, comma)));
                    if (comma == list.npos) break;
                    list.remove_prefix(comma + 1);
                }
            }
            else if (key == "--world-view" && i + 1 < argc && !observer.zoom)
            {
                observer.zoom = parseWorldZoom(argv[++i]);
                options = true;
            }
            else if (key == "--size" && i + 1 < argc)
            {
                options = true;
                std::string_view size(argv[++i]);
                const auto x = size.find('x');
                if (x == size.npos) throw std::runtime_error("Use --size WIDTHxHEIGHT");
                observer.width = positive(size.substr(0, x));
                observer.height = positive(size.substr(x + 1));
                if (observer.width > 7680 || observer.height > 4320 || observer.width * 9 != observer.height * 16)
                    throw std::runtime_error("Capture requires 16:9, up to 7680x4320");
            }
            else if (key == "--motion")
                observer.motion = options = true;
            else if (key == "--battle-playback")
                observer.playback = options = true;
            else if (key == "--bmp")
                observer.bmp = options = true;
            else if (maps::cli::parse(observer.combat, i, argc, argv))
                options = true;
            else if (maps::cli::parse(observer.environment, i, argc, argv))
                options = true;
            else if (key == "--ambient-frames" && i + 1 < argc)
            {
                observer.ambientFrames = positive(argv[++i]);
                options = true;
            }
            else if (key == "--interval-ms" && i + 1 < argc)
            {
                observer.interval = positive(argv[++i]);
                options = true;
            }
            else if (key == "--item-sheets")
                observer.itemSheets = options = true;
            else if (key == "--portrait-sheets")
                observer.portraitSheets = options = true;
            else if (key == "--scene-views" || key.starts_with("--scene-views="))
            {
                viewIds(key, observer.sceneIds);
                observer.sceneViews = options = true;
            }
            else if (key == "--scene-at" && i + 1 < argc)
            {
                const std::string_view xy = argv[++i];
                const auto comma = xy.find(',');
                auto coordinate = [](std::string_view value)
                {
                    int n{ };
                    auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), n);
                    if (error != std::errc{ } || end != value.data() + value.size() || n < 0 || n >= scene::side)
                        throw std::runtime_error(
                            std::format("Use --scene-at X,Y with coordinates 0 through {}", scene::last));
                    return n;
                };
                if (comma == xy.npos) throw std::runtime_error("Use --scene-at X,Y");
                observer.sceneAt = SDL_Point{ coordinate(xy.substr(0, comma)), coordinate(xy.substr(comma + 1)) };
                options = true;
            }
            else if (key == "--battle-views" || key.starts_with("--battle-views="))
            {
                viewIds(key, observer.battleIds);
                observer.battleViews = options = true;
            }
            else if (key == "--benchmark-route")
                observer.route = options = true;
            else if (key == "--benchmark-frames" && i + 1 < argc)
            {
                observer.benchmarkFrames = positive(argv[++i]);
                if (observer.benchmarkFrames > 600) throw std::runtime_error("Limit benchmarks to 600 frames");
                options = true;
            }
            else
            {
                if (key == "--help")
                    std::cout
                        << "Desktop CLI accepts --capture NEW_DIRECTORY [--capture-renderer auto|gpu|cpu] [--steps 3,6,11] [--size 1600x900] [--motion | --battle-playback [--bmp]] [--item-sheets] [--portrait-sheets] [--hd DIRECTORY | --classic] "
                        << "[--world-view wide|standard|close] " << maps::cli::combatUsage << " "
                        << maps::cli::environmentUsage
                        << " [--ambient-frames N --interval-ms N] [--scene-views[=0,16] [--scene-at X,Y]] [--battle-views[=0,28]] [--benchmark-frames N | --benchmark-route]\n";
                argv[kept++] = argv[i];
            }
        }
        if (options && observer.output.empty())
            throw std::runtime_error("Capture options require --capture NEW_DIRECTORY");
        if (observer.sceneAt && !observer.sceneViews) throw std::runtime_error("--scene-at requires --scene-views");
        observer.combat.validate(observer.artwork);
        if (observer.bmp && !observer.playback) throw std::runtime_error("--bmp requires --battle-playback");
        if (observer.playback
            && (observer.motion || observer.itemSheets || observer.portraitSheets || observer.sceneViews
                || observer.battleViews || observer.route || observer.benchmarkFrames || observer.ambientFrames != 1))
            throw std::runtime_error("--battle-playback records only timed battle events. Omit other capture modes.");
        if (observer.route
            && (observer.motion || observer.itemSheets || observer.portraitSheets || observer.sceneViews
                || observer.battleViews || observer.benchmarkFrames || observer.ambientFrames != 1))
            throw std::runtime_error("Use --benchmark-route with one gameplay frame per selected step");
        if (observer.artwork && observer.artwork->empty() && !observer.environment.directory.empty())
            throw std::runtime_error("--classic and --biomes cannot be combined");
        if (observer.ambientFrames > 600 || observer.interval > 86400000)
            throw std::runtime_error("Use 1 to 600 ambient frames, intervals up to 86400000 ms");
        if (!observer.output.empty() && fs::exists(observer.output))
            throw std::runtime_error("--capture needs a new output directory");
        return runCommands(CommandProtocol::Cli, kept, argv, observer.output.empty() ? nullptr : &observer);
    } catch (const std::exception& e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
}    // namespace kysppc

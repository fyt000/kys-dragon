#include "kys_capture.h"
#include "kys_commands.h"
#include "kys_content.h"
#include "kys_gui_context.h"
#include "kys_presentation.h"
#include "kys_failure_reporting.h"

#include <SDL3_image/SDL_image.h>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>

namespace kysppc
{
namespace fs = std::filesystem;

static int positive(std::string_view value)
{
    int n{};
    auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), n);
    if (error != std::errc{} || end != value.data() + value.size() || n < 1)
        throw std::runtime_error("Expected a positive integer, got " + std::string(value));
    return n;
}

// One scoped GUI session per requested command. Resources and the decorative
// clock are independent of earlier shots, window state, audio and player saves.
class NativeCapture final : public CommandObserver
{
public:
    fs::path output;
    std::set<int> steps;
    int width = 1600, height = 900;
    bool motion = false, itemSheets = false;
    std::optional<std::string> artwork;

    bool selected(int n) const { return steps.empty() || steps.contains(n); }
    bool wantsAnimation(int n) const override { return motion && selected(n); }

    void afterStep(Game& game, int step, std::string_view tool, std::span<const PresentationEvent> events) override
    {
        if (!selected(step)) return;
        const auto view = game.view();
        const auto& state = view.state;
        if (!state.control.campaignStarted && state.control.location != 3 && state.control.location != 4)
        {
            if (!steps.empty()) throw std::runtime_error(std::format("No playable map at step {}", step));
            return;
        }
        if (!report.is_open())
        {
            if (!fs::create_directories(output))
                throw std::runtime_error("--capture needs a new output directory");
            report.open(output / "frames.jsonl", std::ios::binary);
            if (!report) throw std::runtime_error("Cannot create capture index");
        }
        auto gui = std::make_unique<GuiSession>(game);
        auto& renderer = gui->render;
        gui->setArtwork(artwork);
        gui->preferences.resolutionX = width;
        gui->preferences.resolutionY = height;
        gui->menus.readFiles();
        gui->menus.setModVersion();
        gui->preferences.cloudAmount = 0;
        renderer.initializeSurfaces();
        renderer.initialFonts();
        SurfacePtr surface(SDL_CreateSurface(width, height, SDL_PIXELFORMAT_ARGB8888));
        if (!surface) throw std::runtime_error(SDL_GetError());
        std::srand(step); // Presentation-only flashes use visualRandom().
        auto capture = [&](const std::string& suffix)
        {
            const auto name = std::format("{:04}{}.png", step, suffix);
            renderer.captureFrame(surface.get());
            if (!IMG_SavePNG(surface.get(), (output / name).string().c_str()))
                throw std::runtime_error(std::format("Cannot save {}: {}", name, SDL_GetError()));
            report << std::format("{{\"file\":\"{}\",\"step\":{},\"tool\":\"{}\",\"location\":{},\"rng\":{},"
                                  "\"width\":{},\"height\":{}", name, step, tool, state.control.location,
                                  state.random, width, height);
            if (state.control.location == 0)
                report << std::format(",\"world\":{{\"x\":{},\"y\":{},\"player\":{}}}",
                                      state.exploration.worldX, state.exploration.worldY, renderer.worldActorPicture());
            report << "}\n";
            if (!report) throw std::runtime_error("Cannot write capture index");
        };
        auto prepare = [&](const BattleSceneImage& scene)
        {
            BattleStartedEvent started{};
            started.scene.actors = scene.actors;
            started.progress = scene.progress;
            renderer.prepareBattleAssets(started);
        };
        int sequence = 0;
        for (const auto& event : events)
        {
            renderer.beginBattlePresentation();
            ++sequence;
            if (const auto* action = std::get_if<BattleActionAnimationEvent>(&event))
            {
                prepare(action->scene);
                for (int f = action->begin; f <= action->end; ++f)
                {
                    auto layer = renderer.background([&] { gui->drawBattleSnapshot(action->scene, action->actor, f); });
                    capture(std::format("-{:03}-fight-{:03}", sequence, f));
                }
            }
            if (const auto* effect = std::get_if<BattleEffectEvent>(&event))
            {
                prepare(effect->scene);
                const auto [first, duration, minimum] = effectTimeline(view.content, *effect);
                for (int t = 0; t < duration; ++t)
                {
                    auto layer = renderer.background([&] { gui->drawBattleSnapshot(effect->scene, -1, -1, effect, first + t, minimum); });
                    capture(std::format("-{:03}-eft{:02}-{:03}", sequence, effect->effect, t));
                }
            }
            renderer.endBattlePresentation();
        }
        if (state.control.location == 2)
        {
            BattleSceneImage battle;
            battle.progress = state.campaign.semiRealTime == 1;
            for (int i = 0; i < state.battle.battleRoleCount; ++i)
            {
                const auto& actor = state.battle.battleRoles[i];
                battle.actors.push_back({actor, state.campaign.roles[actor.rnum]});
            }
            prepare(battle);
        }
        renderer.invalidateMap();
        capture("");
        if (itemSheets && !last)
        {
            // Run the inventory's real lookup (including loose overrides) once
            // per replay. Never give the player items or change the campaign.
            constexpr int columns = 18, page = columns * 10, pitch = 42;
            for (int first = 0; first < state.campaign.itemCount; first += page)
            {
                auto layer = renderer.background([&]
                {
                    for (int i = 0; i < page && first + i < state.campaign.itemCount; ++i)
                        renderer.drawIPic(first + i, 21 + (i % columns) * pitch, 14 + (i / columns) * pitch);
                });
                capture(std::format("-items-{:03}", first));
            }
        }
        last = step;
    }
    void finish() override
    {
        if (!last || (!steps.empty() && last < *steps.rbegin()))
            throw std::runtime_error("Requested capture step was not reached");
        report.close();
        if (!report) throw std::runtime_error("Cannot finish capture index");
    }
private:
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
            if (key == "--capture" && i + 1 < argc) observer.output = argv[++i];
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
            else if (key == "--motion") observer.motion = options = true;
            else if (key == "--item-sheets") observer.itemSheets = options = true;
            else
            {
                if (key == "--help")
                    std::cout << "Desktop CLI accepts --capture NEW_DIRECTORY [--steps 3,6,11] [--size 1600x900] [--motion] [--item-sheets] [--hd DIRECTORY | --classic]\n";
                argv[kept++] = argv[i];
            }
        }
        if (options && observer.output.empty()) throw std::runtime_error("Capture options require --capture NEW_DIRECTORY");
        if (!observer.output.empty() && fs::exists(observer.output))
            throw std::runtime_error("--capture needs a new output directory");
        return runCommands(CommandProtocol::Cli, kept, argv, observer.output.empty() ? nullptr : &observer);
    }
    catch (const std::exception& e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
} // namespace kysppc

#include <kys/map_effects/cli.hpp>
#include "kys_main.h"
#include "kys_random.h"
#include "kys_gui_context.h"
#include <cstdio>
#include <exception>
#include <string_view>
#include <stdexcept>

#define SDL_MAIN_USE_CALLBACKS 1
#include <SDL3/SDL_main.h>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

namespace
{
struct Application
{
    kysppc::GameplayInputs inputs;
    kysppc::Game game;
    kysppc::GuiSession ui{ game };

    Application(bool& phoneMode, const char* data, std::optional<uint32_t> seed, const char* saves) :
        inputs(seed), game(kysppc::createGame(phoneMode, data, &inputs, saves))
    {
    }
};

SDL_AppResult failed(const char* reason)
{
#ifdef __EMSCRIPTEN__
    // SDL_APP_FAILURE stops the game loop without triggering the WASM abort hook.
    EM_ASM({ Module.onAbort(new Error("Game startup or execution failed: " + UTF8ToString($0))); }, reason);
#else
    std::fprintf(stderr, "Game startup or execution failed: %s\n", reason);
#endif
    return SDL_APP_FAILURE;
}

template <class Operation> SDL_AppResult checked(Operation operation)
{
    try
    {
        return operation();
    } catch (const kysppc::GuiExit&) { return SDL_APP_SUCCESS; } catch (const std::exception& error)
    {
        return failed(error.what());
    } catch (...) { return failed("unknown exception"); }
}
}

SDL_AppResult SDL_AppInit(void** appstate, int argc, char** argv)
{
    return checked(
        [&]
        {
            bool phoneMode = false;
            std::optional<uint32_t> seed;
            std::optional<std::string> artwork;
            std::optional<std::string> guide;
            kysppc::CombatArtwork combat;
            kysppc::EnvironmentOptions environment;
            std::optional<kysppc::WorldZoom> zoom;
            const char* data = nullptr;
            const char* saves = nullptr;
            for (int i = 1; i < argc; ++i)
            {
                std::string_view option(argv[i]);
                if (option == "--mod" && i + 1 < argc)
                    data = argv[++i];
                else if (option == "--save-dir" && i + 1 < argc && !saves)
                    saves = argv[++i];
                else if (option == "--seed" && i + 1 < argc && !seed)
                    seed = kysppc::parseSeed(argv[++i]);
                else if (option == "--guide" && !guide)
                    guide = i + 1 < argc && !std::string_view(argv[i + 1]).starts_with("--") ? argv[++i] : "";
                else if (option == "--hd" && i + 1 < argc && !artwork)
                    artwork = argv[++i];
                else if (option == "--classic" && !artwork)
                    artwork = "";
                else if (option == "--world-view" && i + 1 < argc && !zoom)
                    zoom = kysppc::parseWorldZoom(argv[++i]);
                else if (kys::map_effects::cli::parse(combat, i, argc, argv))
                    continue;
                else if (kys::map_effects::cli::parse(environment, i, argc, argv))
                    continue;
                else if (option == "--touch" || option == "phone")
                    phoneMode = true;
                else
                    throw std::runtime_error(
                        std::string(
                            "Usage: kys-dragon [--mod DIRECTORY] [--guide [FILE]] [--touch] [--hd DIRECTORY | --classic] ")
                        + "[--save-dir DIRECTORY] [--seed UINT32] [--world-view wide|standard|close] "
                        + kys::map_effects::cli::combatUsage + " " + kys::map_effects::cli::environmentUsage);
            }
            combat.validate(artwork);
            if (artwork && artwork->empty() && !environment.directory.empty())
                throw std::runtime_error("--classic and --biomes cannot be combined");
            auto* app = new Application(phoneMode, data, seed, saves);
            *appstate = app;
            app->ui.setArtwork(artwork, combat);
            app->ui.setEnvironment(environment);
            app->ui.setWorldZoom(zoom);
            if (guide) app->ui.enableGuide(*guide);
            app->ui.start(phoneMode);
            return SDL_APP_CONTINUE;
        });
}

SDL_AppResult SDL_AppEvent(void* appstate, SDL_Event* event)
{
    static_cast<Application*>(appstate)->ui.enqueueEvent(*event);
    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate(void* appstate)
{
    return checked(
        [&]
        {
            return static_cast<Application*>(appstate)->ui.iterate() ? SDL_APP_CONTINUE : SDL_APP_SUCCESS;
        });
}

void SDL_AppQuit(void* appstate, SDL_AppResult) { delete static_cast<Application*>(appstate); }

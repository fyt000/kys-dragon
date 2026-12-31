#include "kys_frontend.h"
#include "kys_audio.h"
#include "kys_content.h"
#include "kys_gui_preferences.h"
#include "kys_gui_renderer.h"
#include "kys_view.h"
#include "mods/mod.h"

#include <cstdlib>

namespace kysppc
{

void initializePresentation(const GameView& view, GuiPreferences& preferences, GuiRenderer& render, AudioPlayer& audio)
{
    preferences.load(view.content.appPath + "kysmod.ini");
    render.loadInterfaceAssets();
    const auto defaults = mods::active(view).presentationDefaults();
    preferences.title = defaults.title.value_or("All Heros in Kam Yung's Stories - Replicated Edition");
    preferences.titlePosition
        = { defaults.titleX.value_or(preferences.centerX - 45), defaults.titleY.value_or(preferences.centerY - 95) };
    preferences.startMusic = defaults.startMusic.value_or(preferences.startMusic);
    audio.configure(defaults.musicCount, 300, 200);
}

int visualRandom() { return std::rand(); }

}    // namespace kysppc

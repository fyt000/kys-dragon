#include "kys_gui_resources.h"

#include <stdexcept>

namespace kysppc
{

GuiRenderer::Data::Data() : surfaces_(std::make_unique<SurfaceResources>()) { presenter.bindTarget(surfaces_->screen); }

bool GuiRenderer::Data::initializeVideo()
{
    if (!subsystems_.video) subsystems_.video = SDL_Init(SDL_INIT_VIDEO);
    return subsystems_.video;
}

void GuiRenderer::Data::initializeFonts()
{
    if (subsystems_.fonts) return;
    if (!TTF_Init()) throw std::runtime_error(SDL_GetError());
    subsystems_.fonts = true;
}

void GuiRenderer::Data::releaseSurfaces()
{
    presenter.shutdown();
    surfaces_ = std::make_unique<SurfaceResources>();
    presenter.bindTarget(surfaces_->screen);
}

GuiRenderer::Data::~Data() { presenter.shutdown(); }

SdlSubsystems::~SdlSubsystems()
{
    if (fonts) TTF_Quit();
    if (video) SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

}    // namespace kysppc

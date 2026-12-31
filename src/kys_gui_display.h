#pragma once
#include "kys_presentation_events.h"
#include <algorithm>
#include <functional>
#include <string>
#include <vector>

namespace kysppc
{
// The session retains paint functions for its visible, scoped interfaces. Their
// values come from the active menu/dialogue models, never from previous pixels.
struct GuiDisplayState
{
    struct Layer
    {
        size_t id;
        std::function<void()> paint;
        bool floor = false;
    };

    std::vector<Layer> layers;
    std::function<void()> background;
    using ScriptOverlay = std::variant<ScriptTextEvent, ScriptRectangleEvent, ScriptPictureEvent>;
    std::vector<ScriptOverlay> script;
    std::string environmentNotice;
    uint64_t environmentNoticeUntil = 0;
    size_t nextId = 0;
    bool painting = false;
    bool frameRequested = true;

    // The walking cursor and touch stick live on the floor for the entire
    // visit. Only an interface above the map should slow its animation.
    bool hasOverlay() const
    {
        return std::ranges::any_of(layers,
            [](const Layer& layer)
            {
                return !layer.floor;
            });
    }
};

class GuiLayer
{
    GuiDisplayState& state;
    size_t id;
    bool floor;

public:
    GuiLayer(GuiDisplayState& state, std::function<void()> paint, bool floor = false) :
        state(state), id(++state.nextId), floor(floor)
    {
        state.layers.push_back({ id, std::move(paint), floor });
        state.frameRequested = true;
    }

    void hide()
    {
        state.frameRequested = true;
        std::erase_if(state.layers,
            [this](const auto& layer)
            {
                return layer.id == id;
            });
    }

    void show(std::function<void()> paint)
    {
        hide();
        state.layers.push_back({ id, std::move(paint), floor });
    }

    ~GuiLayer() { hide(); }

    GuiLayer(const GuiLayer&) = delete;
    GuiLayer& operator=(const GuiLayer&) = delete;
};

class GuiBackground
{
    GuiDisplayState& state;
    std::function<void()> previous;

public:
    GuiBackground(GuiDisplayState& state, std::function<void()> paint) :
        state(state), previous(std::move(state.background))
    {
        state.background = std::move(paint);
        state.frameRequested = true;
    }

    ~GuiBackground()
    {
        state.background = std::move(previous);
        state.frameRequested = true;
    }

    GuiBackground(const GuiBackground&) = delete;
};

}    //namespace kysppc

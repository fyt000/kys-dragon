#pragma once
#include "kys_presentation_events.h"
#include <span>
#include <string_view>

namespace kysppc
{
class Game;

// Optional desktop observer. The command interpreter, headless CLI and MCP
// never need SDL, a device, or graphics assets to execute a journal.
struct CommandObserver
{
    virtual ~CommandObserver() = default;
    virtual bool wantsAnimation(int step) const = 0;
    virtual bool captures(const PresentationEvent& event) const = 0;
    virtual void afterStep(Game&, int step, std::string_view tool, std::span<const PresentationEvent>) = 0;
    virtual void finish() = 0;
};
enum class CommandProtocol
{
    Cli,
    Mcp
};
int runCommands(CommandProtocol protocol, int argc, char** argv, CommandObserver* observer = nullptr);
}

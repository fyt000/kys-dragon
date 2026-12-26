#pragma once
namespace kysppc
{
enum class CommandProtocol { Cli, Mcp };
int runCommands(CommandProtocol protocol, int argc, char** argv);
}

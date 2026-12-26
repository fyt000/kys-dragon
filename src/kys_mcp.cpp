#include "kys_commands.h"

int main(int argc, char** argv)
{
    return kysppc::runCommands(kysppc::CommandProtocol::Mcp, argc, argv);
}

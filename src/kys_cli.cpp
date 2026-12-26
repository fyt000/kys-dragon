#include "kys_commands.h"
#ifdef KYS_ENABLE_CAPTURE
#include "kys_capture.h"
#endif

int main(int argc, char** argv)
{
#ifdef KYS_ENABLE_CAPTURE
    return kysppc::runDesktopCli(argc, argv);
#else
    return kysppc::runCommands(kysppc::CommandProtocol::Cli, argc, argv);
#endif
}

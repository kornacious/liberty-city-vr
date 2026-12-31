#include "EngineLauncher.h"
#include <iostream>

int main(int argc, char **argv) {
    try {
        pcvrstartup::Arguments args(argc, argv);
        const auto app = pcvrstartup::ExecutableDirectory();
        std::string data, user;
        bool explicitData = false, explicitUser = false;
        for (size_t i = 1; i < args.values.size(); ++i) {
            const auto &arg = args.values[i];
            if (arg == "--help" || arg == "-h") {
                std::cout <<
                    "Liberty City VR — Stock Flatscreen Multiplayer Test Client & Spectator (no OpenXR/headset required)\n"
                    "Usage: libertyvr-flat-client [options]\n"
                    "  --game-data DIR          Prepared PC/Xbox/Upstate game data directory (defaults via pcvr-paths.ini)\n"
                    "  --user-data DIR          User directory (isolated under <dir>/flat-client-<name>)\n"
                    "  --connect <ip[:port]>    Auto-connect to dedicated/listen server on launch\n"
                    "  --port <1..65535>        Override server UDP port (default: 23314)\n"
                    "  --name <playerName>      Display name on scoreboard (default: FlatTester1)\n"
                    "  --first-person           Start in simulated 1st-person VR view instead of stock 3rd-person view\n"
                    "  --third-person           Start in stock 3rd-person view (default)\n"
                    "  --spectator              Start directly in F2 Free-Fly Spectator & Entity-Owner Inspector\n"
                    "  --frames <N>             Render/step at least N frames then exit cleanly\n"
                    "  --min-seconds <S>        Run at least S wall-clock seconds before exiting\n"
                    "Controls: Tab/Click mouse capture, WASD move, Shift sprint, C crouch, RMB aim, LMB fire,\n"
                    "          1-9 weapons, F driver car, G passenger seat, H VR hand mode, V 3rd/1st cam,\n"
                    "          F1 toggle connect panel, F2 toggle Free-Fly Spectator & 3D entity labels, F5-F10 wanted stars.\n";
                return 0;
            }
            if (arg == "--game-data" && i + 1 < args.values.size()) {
                explicitData = true;
                data = args.values[++i];
            } else if (arg == "--user-data" && i + 1 < args.values.size()) {
                explicitUser = true;
                user = args.values[++i];
            }
        }
        pcvrstartup::Defaults(app, data, user, explicitData, explicitUser);
        const bool upstate = desktop_launcher::SelectUpstateVariant(app, data, /*requireUpstate=*/false);
        return desktop_launcher::LoadAndRun(app, upstate, "LibertyVrRunFlatClient", argc, argv);
    } catch (const std::exception &error) {
        std::cerr << "Flatscreen client: " << error.what() << '\n';
        return 2;
    }
}

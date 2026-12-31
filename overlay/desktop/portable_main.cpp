#include "EngineLauncher.h"
#include <iostream>

int main(int argc, char **argv) {
    try {
        pcvrstartup::Arguments args(argc, argv);
        const auto app = pcvrstartup::ExecutableDirectory();
        std::string data, user;
        bool explicitData = false, explicitUser = false, checkUpstate = false;
        for (size_t i = 1; i < args.values.size(); ++i) {
            const auto &argument = args.values[i];
            if (argument == "--help") { std::cout << pcvrstartup::GameHelp; return 0; }
            if (argument == "--check-upstate-archive") { checkUpstate = true; continue; }
            if (argument == "--check-assets") continue;
            if (i + 1 >= args.values.size()) throw std::runtime_error("Missing PCVR option value.");
            if (argument == "--game-data") { explicitData = true; data = args.values[++i]; }
            else if (argument == "--user-data") { explicitUser = true; user = args.values[++i]; }
            else if (argument == "--frames" || argument == "--quest-profile") ++i;
            else throw std::runtime_error("Unknown PCVR option.");
        }
        pcvrstartup::Defaults(app, data, user, explicitData, explicitUser);
        if (data.empty() || user.empty())
            throw std::runtime_error("Provide --game-data and --user-data or pcvr-paths.ini beside the executable.");

        if (checkUpstate && !questpackage::Enabled(data))
            throw std::runtime_error("Enable Upstate Liberty before checking its archive.");

        const bool upstate = desktop_launcher::SelectUpstateVariant(app, data, checkUpstate);
        return desktop_launcher::LoadAndRun(app, upstate, "LibertyVrRun", argc, argv);
    } catch (const std::exception &error) {
        std::cerr << "Liberty City VR: " << error.what() << '\n';
#ifdef _WIN32
        if (argc <= 1) MessageBoxA(nullptr, error.what(), "Liberty City VR", MB_OK | MB_ICONERROR);
#endif
        return 1;
    }
}

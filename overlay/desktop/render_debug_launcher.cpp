#include "EngineLauncher.h"
#include "RenderDebugCore.h"
#include <iostream>

int main(int argc, char **argv) {
    try {
        pcvrstartup::Arguments args(argc, argv);
        const auto app = pcvrstartup::ExecutableDirectory();
        std::string data, user, scenarioFile;
        bool explicitData = false, explicitUser = false;
        for (size_t i = 1; i < args.values.size(); ++i) {
            const auto &arg = args.values[i];
            if (arg == "--help") {
                std::cout << "Liberty City renderer debug viewer (Windows/Linux, no OpenXR required)\n"
                    "--game-data DIRECTORY --user-data DIRECTORY [--quest-profile FILE]\n"
                    "[--scenario FILE --output DIRECTORY] [--frames N]\n"
                    "F1: settings; F2: statistics; hold right mouse in the viewport to fly/look with WASD/QE; Shift/Ctrl: fast/slow.\n"
                    "Scenario version 1: settings, camera or path, timestep, duration, warmup_frames, repetitions, screenshots.\n"
                    "Exit codes: 0 completed, 1 runtime/output error or interrupted batch, 2 invalid/unsupported input.\n"
                    "Uses locally owned prepared game assets. Timings measure this PC, never Quest hardware.\n";
                return 0;
            }
            if (arg == "--game-data" && i + 1 < args.values.size()) {
                explicitData = true;
                data = args.values[++i];
            } else if (arg == "--user-data" && i + 1 < args.values.size()) {
                explicitUser = true;
                user = args.values[++i];
            } else if (arg == "--scenario" && i + 1 < args.values.size()) {
                scenarioFile = args.values[++i];
            }
        }
        pcvrstartup::Defaults(app, data, user, explicitData, explicitUser);

        std::string contentMode = "selected";
        if (!scenarioFile.empty() && std::filesystem::exists(std::filesystem::u8path(scenarioFile))) {
            const auto scenario = RenderDebug::DecodeScenario(DebugJson::Load(std::filesystem::u8path(scenarioFile)));
            contentMode = scenario.content;
        } else if (!data.empty()) {
            std::string viewerUser = user.empty()
                ? (std::filesystem::u8path(data).parent_path() / "render-debug-user").u8string()
                : user;
            const auto viewerJson = std::filesystem::u8path(viewerUser) / "render-debug/viewer.json";
            if (std::filesystem::exists(viewerJson)) {
                const auto scenario = RenderDebug::DecodeScenario(DebugJson::Load(viewerJson));
                contentMode = scenario.content;
            }
        }

        bool upstate = false;
        if (contentMode == "classic" || contentMode == "xbox") {
            upstate = false;
        } else if (contentMode == "upstate") {
            if (!questpackage::Enabled(data))
                throw std::runtime_error("Enable the prepared Upstate package before selecting its scenario");
            upstate = desktop_launcher::SelectUpstateVariant(app, data, /*requireUpstate=*/true);
        } else {
            upstate = desktop_launcher::SelectUpstateVariant(app, data, /*requireUpstate=*/false);
        }

        return desktop_launcher::LoadAndRun(app, upstate, "LibertyVrRunRenderDebug", argc, argv);
    } catch (const std::exception &error) {
        std::cerr << "Renderer debug: " << error.what() << '\n';
        return 2;
    }
}

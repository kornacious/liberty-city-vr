#pragma once
#include "PcvrStartup.h"
#include "QuestUpstatePackage.h"
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#ifndef _WIN32
#include <dlfcn.h>
#endif

namespace desktop_launcher {

// Selects between Stock (Classic) and Upstate Liberty engine libraries.
// - mods/upstate-liberty.enabled in game data is the user toggle.
// - pcvr-mod-capabilities.txt beside the executable is the capability gate:
//   "upstate-liberty/1" enables Upstate loading; "upstate-liberty/0", missing
//   key, or missing file gracefully defaults to the stock Classic engine
//   (unless requireUpstate is explicitly demanded, e.g. --check-upstate-archive).
inline bool SelectUpstateVariant(const std::filesystem::path &app,
                                 const std::string &data,
                                 bool requireUpstate = false) {
    bool markerExists = false;
    if (!data.empty()) {
        const auto marker = std::filesystem::u8path(data) / "mods/upstate-liberty.enabled";
        std::error_code ec;
        markerExists = std::filesystem::exists(std::filesystem::symlink_status(marker, ec)) && !ec;
    }

    if (!markerExists && !requireUpstate)
        return false;

    if (!questpackage::UpstateCapabilityEnabled(app)) {
        if (requireUpstate)
            throw std::runtime_error("Upstate Liberty is disabled in pcvr-mod-capabilities.txt (upstate-liberty/0 or missing).");
        std::cerr << "Liberty City VR: Upstate Liberty capability is disabled (pcvr-mod-capabilities.txt missing or upstate-liberty/0); defaulting to stock variant.\n";
        return false;
    }

    if (!questpackage::Regular(app / questpackage::PortableUpstateLibrary)) {
        if (requireUpstate)
            throw std::runtime_error("Upstate Liberty engine library is missing.");
        std::cerr << "Liberty City VR: Upstate Liberty engine library is missing; defaulting to stock variant.\n";
        return false;
    }

    if (!questpackage::CanActivate(data))
        throw std::runtime_error("Upstate Liberty could not be verified. Repair or disable it before launching.");

    return true;
}

inline int LoadAndRun(const std::filesystem::path &app,
                      bool useUpstate,
                      const char *entrySymbol,
                      int argc,
                      char **argv) {
    const auto library = app / (useUpstate ? questpackage::PortableUpstateLibrary : questpackage::PortableClassicLibrary);
    if (!questpackage::Regular(library))
        throw std::runtime_error(std::string("PCVR engine library is missing: ") + library.filename().u8string());

    using RunFn = int (*)(int, char **);
#ifdef _WIN32
    const auto module = LoadLibraryExW(library.c_str(), nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    const auto run = module ? reinterpret_cast<RunFn>(GetProcAddress(module, entrySymbol)) : nullptr;
    if (!run) {
        throw std::runtime_error(std::string("Cannot load PCVR engine entry point ") + entrySymbol +
            " (Windows error " + std::to_string(GetLastError()) + ").");
    }
#else
    const auto module = dlopen(library.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!module)
        throw std::runtime_error(dlerror());
    const auto run = reinterpret_cast<RunFn>(dlsym(module, entrySymbol));
    if (!run)
        throw std::runtime_error(std::string("Cannot find PCVR engine entry point: ") + entrySymbol);
#endif
    return run(argc, argv);
}

} // namespace desktop_launcher

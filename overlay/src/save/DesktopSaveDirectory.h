#pragma once
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include "QuestSaveCompatibility.h"

namespace desktopsave {
// Earlier desktop builds left the save prefix empty and wrote in the active
// content directory. Copy only missing slots; never change the originals.
inline std::string Prepare(const std::string &userDirectory,
                           const std::string &contentDirectory, bool upstate)
{
    namespace fs = std::filesystem;
    auto destination = fs::u8path(userDirectory) / "userfiles";
    if(upstate) destination /= "upstate-liberty-1.1.2";
    const auto prefix = (destination / "GTA3sf").u8string();
    // DefaultPCSaveFileName has 260 bytes; leave room for "autosave.b" + NUL.
    if(prefix.size() + sizeof("autosave.b") > 260)
        throw std::runtime_error("Desktop save directory path is too long.");
    fs::create_directories(destination);
    const auto marker = destination / ".legacy-content-saves-migrated";
    if(fs::exists(marker)) return prefix;
    for(int slot = 1; slot <= 9; ++slot) {
        const std::string name = slot == 9 ? "autosave.b" : std::to_string(slot) + ".b";
        const auto source = fs::u8path(contentDirectory) / name;
        const auto target = destination / ("GTA3sf" + name);
        if(fs::is_regular_file(source) && !fs::exists(target)) {
            std::ifstream file(source, std::ios::binary);
            const auto profile = questsave::Inspect([&](uint8_t *bytes, size_t count) {
                file.read(reinterpret_cast<char *>(bytes), count);
                return size_t(file.gcount());
            });
            if(profile != questsave::Profile::Unknown &&
               (profile == questsave::Profile::Upstate) != upstate) continue;
            fs::copy_file(source, target, fs::copy_options::none);
        }
    }
    // Import once so deleting a slot does not resurrect its legacy original.
    std::ofstream completed(marker);
    completed << "Legacy content saves copied; originals preserved.\n";
    completed.close();
    if(!completed) throw std::runtime_error("Cannot record desktop save migration.");
    return prefix;
}

// Quest standalone saves live in <gameDataDirectory>/1.b..8.b and autosave.b
// for Classic/Xbox, and <gameDataDirectory>/upstate-liberty-1.1.2/ for Upstate
// Liberty (matching SaveProvider.java), outside the replaceable variants/<pc|xbox>
// content directory. Copy only missing profile-matching slots once per legacy
// source without touching originals or overwriting existing saves.
inline std::string PrepareQuest(const std::string &gameDataDirectory,
                                const std::string &contentDirectory,
                                bool upstate = false)
{
    namespace fs = std::filesystem;
    std::string rootNorm = gameDataDirectory;
    for(char &c : rootNorm) if(c == '\\') c = '/';
    while(!rootNorm.empty() && rootNorm.back() == '/') rootNorm.pop_back();
    if(rootNorm.empty())
        throw std::runtime_error("Quest save directory path is empty.");
    const auto gameDataDir = fs::u8path(rootNorm);
    const auto destination = upstate ? (gameDataDir / "upstate-liberty-1.1.2") : gameDataDir;
    std::string prefix = destination.u8string();
    for(char &c : prefix) if(c == '\\') c = '/';
    while(!prefix.empty() && prefix.back() == '/') prefix.pop_back();
    prefix.push_back('/');
    // DefaultPCSaveFileName and LoadFileName are 260 bytes; reserve room for
    // "autosave.b.bak.tmp" + NUL so transactional autosave staging always fits.
    if(prefix.size() + sizeof("autosave.b.bak.tmp") > 260)
        throw std::runtime_error("Quest save directory path is too long.");
    fs::create_directories(destination);

    auto migrateFrom = [&](const fs::path &sourceDir, const std::string &markerName, bool requireUpstateMatch) {
        if(sourceDir.empty() || !fs::is_directory(sourceDir)) return;
        std::error_code ec;
        const auto canonDest = fs::weakly_canonical(destination, ec);
        const auto canonSource = fs::weakly_canonical(sourceDir, ec);
        if(!ec && canonDest == canonSource) return;

        const auto marker = destination / markerName;
        if(fs::exists(marker)) return;

        for(int slot = 1; slot <= 9; ++slot) {
            const std::string name = slot == 9 ? "autosave.b" : std::to_string(slot) + ".b";
            const auto source = sourceDir / name;
            const auto target = destination / name;
            if(!fs::is_regular_file(source) || fs::exists(target)) continue;
            std::ifstream file(source, std::ios::binary);
            const auto profile = questsave::Inspect([&](uint8_t *bytes, size_t count) {
                file.read(reinterpret_cast<char *>(bytes), count);
                return size_t(file.gcount());
            });
            if(requireUpstateMatch) {
                if(profile != questsave::Profile::Upstate) continue;
            } else if(profile != questsave::Profile::Unknown &&
                      (profile == questsave::Profile::Upstate) != upstate) {
                continue;
            }
            fs::copy_file(source, target, fs::copy_options::none);
        }
        // Import once per source so deleting a slot does not resurrect its legacy original.
        std::ofstream completed(marker);
        completed << "Legacy Quest saves copied; originals preserved.\n";
        completed.close();
        if(!completed) throw std::runtime_error("Cannot record Quest save migration.");
    };

    // Earlier Quest builds shared <gamedata>/ across Classic and Upstate.
    // When running Upstate, copy any existing Upstate-profile saves from <gamedata>/ once.
    if(upstate)
        migrateFrom(gameDataDir, ".legacy-root-saves-migrated", true);

    std::string contentNorm = contentDirectory;
    for(char &c : contentNorm) if(c == '\\') c = '/';
    while(contentNorm.size() > 1 && contentNorm.back() == '/') contentNorm.pop_back();
    if(!contentNorm.empty()) {
        const auto sourceDir = fs::u8path(contentNorm);
        std::string variantTag = sourceDir.filename().u8string();
        for(char &c : variantTag) {
            const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                            (c >= '0' && c <= '9') || c == '-' || c == '_';
            if(!ok) c = '_';
        }
        if(variantTag.empty()) variantTag = "default";
        migrateFrom(sourceDir, ".legacy-variant-saves-migrated-" + variantTag, upstate);
    }
    return prefix;
}
}

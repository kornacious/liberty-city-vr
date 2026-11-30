#pragma once

#include "QuestPackageHash.h"
#include <filesystem>
#include <fstream>

namespace PcTriPack {
inline constexpr const char *Directory = "mods/tri-pack-iii";
inline constexpr const char *Archive = "models/tripack.img";
inline constexpr const char *BetaDirectory = "models/tripack-beta.dir";
inline constexpr const char *BetaColors = "data/carcols-beta.dat";
inline constexpr const char *Hud = "models/hud.txd";
inline constexpr const char *Fonts = "models/fonts.txd";
inline constexpr const char *ParticleTextures = "models/particle.txd";
inline constexpr const char *ParticleConfig = "data/particle.cfg";
inline constexpr const char *RadarArchive = "models/tripack-radar.img";
inline constexpr const char *RadarDirectory = "models/tripack-radar.dir";
inline constexpr const char *ClaudeArchive = "models/tripack-claude.img";
inline constexpr const char *ClaudeDirectory = "models/tripack-claude.dir";
inline constexpr const char *WeaponFiles[] = {
    "models/generic/weapons.dff", "models/generic/weapons.txd",
};
inline constexpr const char *LooseFiles[] = {
    "data/default.dat", "data/default.ide",
    "models/generic/triwheels.dff", "models/generic/triwheels.txd",
};
inline constexpr const char *ExpandedLooseFiles[] = {
    "models/coll/vehicles.col", "data/carcols.dat",
};
inline constexpr const char *TunedHandling = "data/handling-tripack.cfg";
inline constexpr const char *TunedColors = "data/carcols-tripack.dat";
inline constexpr const char *TunedBetaColors = "data/carcols-tripack-beta.dat";
inline constexpr const char *TunedCollisions = "models/coll/vehicles-tripack.col";
inline constexpr const char *LiveryArchives[] = {
    "models/tripack-patriot-1.img", "models/tripack-patriot-2.img",
    "models/tripack-patriot-3.img", "models/tripack-patriot-4.img",
    "models/tripack-patriot-5.img", "models/tripack-cuban-1.img",
};

inline bool Validate(const std::filesystem::path &package, const std::filesystem::path &base,
                     int *batch = nullptr)
{
    if (batch) *batch = 0;
    namespace fs = std::filesystem;
    std::error_code error;
    for (const auto &dir : {package.parent_path(), package, package / "data",
                           package / "models", package / "models/generic"})
        if (!fs::is_directory(fs::symlink_status(dir, error)) || error) return false;
    const auto manifest = package / "inventory.txt";
    if (!fs::is_regular_file(fs::symlink_status(manifest, error)) || error ||
        fs::file_size(manifest, error) > 4096 || error) return false;
    std::ifstream input(manifest);
    std::string line;
    constexpr char prefix[] = "LCVR_TRI_PACK_PC_";
    if (!std::getline(input, line) || line.compare(0, sizeof(prefix) - 1, prefix) != 0) return false;
    const auto suffix = line.substr(sizeof(prefix) - 1);
    int version;
    if (suffix == "16") version = 16;
    else if (suffix == "15") version = 15;
    else if (suffix == "14") version = 14;
    else if (suffix == "13") version = 13;
    else if (suffix == "12") version = 12;
    else if (suffix == "11") version = 11;
    else if (suffix == "10") version = 10;
    else if (suffix.size() == 1 && suffix[0] >= '1' && suffix[0] <= '9') version = suffix[0] - '0';
    else return false;
    if (version >= 10 && (!fs::is_directory(fs::symlink_status(package / "models/coll", error)) || error))
        return false;
    const auto matches = [&input](const fs::path &root, const char *relative,
                                  std::uintmax_t maxBytes = 64 * 1024 * 1024) {
        const auto file = root / relative;
        std::error_code error;
        std::string digest;
        if (!std::getline(input, digest) || digest.size() != 64 ||
            !fs::is_regular_file(fs::symlink_status(file, error)) || error ||
            fs::file_size(file, error) > maxBytes || error) return false;
        std::ifstream payload(file, std::ios::binary);
        questpackage::Sha256 hash;
        std::array<char, 65536> buffer;
        while(payload.read(buffer.data(), buffer.size()) || payload.gcount())
            hash.update(buffer.data(), static_cast<size_t>(payload.gcount()));
        return !payload.bad() && payload.eof() && hash.finish() == digest;
    };
    if (!matches(base, "data/default.dat") || !matches(base, "data/default.ide") ||
        !matches(base, "models/gta3.dir") || !matches(package, Archive, 320 * 1024 * 1024) ||
        !matches(package, "models/tripack.dir")) return false;
    for (const char *file : LooseFiles)
        if (!matches(package, file)) return false;
    if (version >= 10) {
        if (!matches(package, BetaDirectory) || !matches(package, BetaColors)) return false;
        for (const char *file : ExpandedLooseFiles)
            if (!matches(package, file)) return false;
    }
    if (version >= 11 && (!matches(package, Hud) || !matches(package, RadarArchive) ||
                          !matches(package, RadarDirectory))) return false;
    if (version >= 12)
        for (const char *file : WeaponFiles)
            if (!matches(package, file)) return false;
    if (version >= 13) {
        for (const char *file : {TunedHandling, TunedColors, TunedBetaColors, TunedCollisions})
            if (!matches(package, file)) return false;
        for (const char *file : LiveryArchives) {
            const auto index = std::filesystem::path(file).replace_extension(".dir").generic_string();
            if (!matches(package, file) || !matches(package, index.c_str())) return false;
        }
    }
    if (version >= 14 && !matches(package, Fonts)) return false;
    if (version >= 15 && (!matches(package, ParticleTextures) || !matches(package, ParticleConfig))) return false;
    if (version >= 16 && (!matches(package, ClaudeArchive) || !matches(package, ClaudeDirectory))) return false;
    if (std::getline(input, line) || !input.eof()) return false;
    if (batch) *batch = version;
    return true;
}
}

#pragma once
#ifndef LIBERTYVR_COOP_SAVE_MANAGER_H
#define LIBERTYVR_COOP_SAVE_MANAGER_H

#include "AutosaveTransaction.h"
#include "QuestSaveCompatibility.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace coopsave {

constexpr int kManualSlotCount = 8;
constexpr int kMaxMirrorSlots = 4;

enum class CoopStartSource : uint8_t {
	NewCampaign = 0,
	CoopAutosave = 1,
	CoopManualSlot = 2,
	CoopMirrorSlot = 3,
	ImportSinglePlayerSlot = 4
};

enum class SlotHealth : uint8_t {
	Empty = 0,
	Valid = 1,
	VariantMismatch = 2,
	Corrupt = 3
};

struct CoopPlayerProfileEntry {
	std::string playerName;
	int32_t money = 10000;
	uint8_t health = 100;
	uint8_t armour = 0;
	uint16_t avatarId = 0;
	uint16_t weaponMask = 0;
	std::array<uint16_t, 13> weaponAmmo{};
};

struct CoopSaveMetadata {
	uint64_t campaignId = 0;
	std::string campaignName = "CO-OP CAMPAIGN";
	std::string lastMissionName = "NEW CAMPAIGN";
	std::string leadPlayerName = "HOST";
	bool upstateVariant = false;
	uint8_t difficultyPreset = 1u; // CoopBalanced
	uint8_t sharedLives = 3u;
	uint16_t hiddenPackagesCollected = 0u;
	uint64_t updatedUnixSec = 0u;
	bool isSyncedMirror = false;
	std::vector<CoopPlayerProfileEntry> crewProfiles;
};

struct CoopSlotInfo {
	CoopStartSource source = CoopStartSource::CoopManualSlot;
	int slotIndex = 0; // 1..8 for manual/SP, 0 for autosave, 0..3 for mirror
	SlotHealth health = SlotHealth::Empty;
	questsave::Profile detectedProfile = questsave::Profile::Unknown;
	std::string savePath;
	std::string metaPath;
	std::string displayLabel;
	std::string mismatchMessage;
	CoopSaveMetadata meta{};
};

namespace detail {

inline std::string Trim(const std::string &s)
{
	size_t a = 0;
	while(a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
	size_t b = s.size();
	while(b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
	return s.substr(a, b - a);
}

inline std::string SanitizeSingleLine(const std::string &s, size_t maxLen = 64)
{
	std::string out;
	out.reserve(std::min(s.size(), maxLen));
	for(char c : s){
		if(out.size() >= maxLen) break;
		if(c == '\r' || c == '\n' || c == '\t' || c == '|')
			out.push_back(' ');
		else if(static_cast<unsigned char>(c) >= 0x20u && static_cast<unsigned char>(c) < 0x7Fu)
			out.push_back(c);
	}
	return Trim(out);
}

inline std::string HexU64(uint64_t v)
{
	char buf[20]{};
	std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(v));
	return buf;
}

inline uint64_t ParseHexU64(const std::string &s)
{
	unsigned long long v = 0;
	std::sscanf(s.c_str(), "%llx", &v);
	return static_cast<uint64_t>(v);
}

// Extracts the UTF-16LE GTA III save title from the first save block (offset 4..51).
inline std::string ExtractSaveTitleFromFile(const std::string &path)
{
	std::ifstream f(path, std::ios::binary);
	if(!f) return {};
	uint8_t header[64]{};
	f.read(reinterpret_cast<char *>(header), sizeof(header));
	if(f.gcount() < 56) return {};
	// First 4 bytes are block size; GTA III SimpleVars starts with wchar[24] saveName (2 bytes/char on PC/COMPATIBLE_SAVES).
	std::string out;
	for(size_t i = 0; i < 24; ++i){
		const uint16_t ch = static_cast<uint16_t>(header[4 + i * 2]) |
		                    (static_cast<uint16_t>(header[4 + i * 2 + 1]) << 8u);
		if(ch == 0) break;
		if(ch >= 0x20u && ch < 0x7Fu)
			out.push_back(static_cast<char>(ch));
	}
	return Trim(out);
}

inline questsave::Profile InspectFileProfile(const std::string &path)
{
	std::ifstream f(path, std::ios::binary);
	if(!f) return questsave::Profile::Unknown;
	return questsave::Inspect([&](uint8_t *bytes, size_t count) -> size_t {
		f.read(reinterpret_cast<char *>(bytes), static_cast<std::streamsize>(count));
		return static_cast<size_t>(f.gcount());
	});
}

} // namespace detail

// Derives the isolated Co-op save directory from the active save prefix (DefaultPCSaveFileName).
// Desktop example: "<user>/userfiles/GTA3sf" -> "<user>/userfiles/coop/"
// Desktop Upstate: "<user>/userfiles/upstate-liberty-1.1.2/GTA3sf" -> "<user>/userfiles/upstate-liberty-1.1.2/coop/"
// Quest example:   "<gamedata>/" -> "<gamedata>/coop/"
inline std::string ResolveCoopDirectoryFromSavePrefix(const std::string &savePrefix)
{
	namespace fs = std::filesystem;
	std::string norm = savePrefix;
	for(char &c : norm) if(c == '\\') c = '/';
	fs::path baseDir;
	if(norm.empty()){
		baseDir = fs::path("coop");
	}else if(norm.back() == '/'){
		baseDir = fs::u8path(norm) / "coop";
	}else{
		baseDir = fs::u8path(norm).parent_path() / "coop";
	}
	std::string out = baseDir.u8string();
	for(char &c : out) if(c == '\\') c = '/';
	while(!out.empty() && out.back() == '/') out.pop_back();
	return out;
}

// Resolves the base singleplayer save prefix (".../GTA3sf" on desktop or ".../" on Quest).
inline std::string ResolveSinglePlayerSlotPath(const std::string &savePrefix, int spSlot)
{
	// spSlot 0 = autosave, 1..8 = manual slots
	std::string norm = savePrefix;
	for(char &c : norm) if(c == '\\') c = '/';
	if(spSlot == 0)
		return norm + "autosave.b";
	return norm + std::to_string(spSlot) + ".b";
}

inline std::string CoopAutosavePath(const std::string &coopDir)
{
	return coopDir + "/coop_autosave.b";
}

inline std::string CoopManualSlotPath(const std::string &coopDir, int slotIndex)
{
	const int clamped = std::clamp(slotIndex, 1, kManualSlotCount);
	return coopDir + "/coop_slot" + std::to_string(clamped) + ".b";
}

inline std::string CoopMirrorSlotPath(const std::string &coopDir, uint64_t campaignId)
{
	return coopDir + "/coop_mirror_" + detail::HexU64(campaignId) + ".b";
}

inline std::string MetaPathForSave(const std::string &savePath)
{
	return savePath + ".coopmeta";
}

inline uint64_t GenerateCampaignId(uint64_t entropyHint = 0)
{
	const uint64_t now = static_cast<uint64_t>(std::time(nullptr));
	uint64_t x = (now << 24u) ^ (entropyHint * 0x9E3779B97F4A7C15ull) ^ 0x4C435652434F4F50ull;
	x ^= x >> 30u;
	x *= 0xBF58476D1CE4E5B9ull;
	x ^= x >> 27u;
	x *= 0x94D049BB133111EBull;
	x ^= x >> 31u;
	return x == 0u ? 1u : x;
}

inline std::string SerializeMetadata(const CoopSaveMetadata &m)
{
	std::ostringstream os;
	os << "version=1\n";
	os << "campaignId=" << detail::HexU64(m.campaignId) << "\n";
	os << "campaignName=" << detail::SanitizeSingleLine(m.campaignName, 48) << "\n";
	os << "lastMissionName=" << detail::SanitizeSingleLine(m.lastMissionName, 48) << "\n";
	os << "leadPlayerName=" << detail::SanitizeSingleLine(m.leadPlayerName, 32) << "\n";
	os << "upstateVariant=" << (m.upstateVariant ? 1 : 0) << "\n";
	os << "difficultyPreset=" << static_cast<unsigned>(m.difficultyPreset) << "\n";
	os << "sharedLives=" << static_cast<unsigned>(m.sharedLives) << "\n";
	os << "hiddenPackagesCollected=" << static_cast<unsigned>(m.hiddenPackagesCollected) << "\n";
	os << "updatedUnixSec=" << static_cast<unsigned long long>(m.updatedUnixSec) << "\n";
	os << "isSyncedMirror=" << (m.isSyncedMirror ? 1 : 0) << "\n";
	for(const auto &p : m.crewProfiles){
		os << "crew=" << detail::SanitizeSingleLine(p.playerName, 32)
		   << "|" << p.money
		   << "|" << static_cast<unsigned>(p.health)
		   << "|" << static_cast<unsigned>(p.armour)
		   << "|" << static_cast<unsigned>(p.avatarId)
		   << "|" << static_cast<unsigned>(p.weaponMask);
		for(size_t i = 0; i < p.weaponAmmo.size(); ++i)
			os << "|" << static_cast<unsigned>(p.weaponAmmo[i]);
		os << "\n";
	}
	return os.str();
}

inline bool DeserializeMetadata(const std::string &text, CoopSaveMetadata &out)
{
	CoopSaveMetadata m{};
	std::istringstream is(text);
	std::string line;
	bool sawVersion = false;
	while(std::getline(is, line)){
		const std::string t = detail::Trim(line);
		if(t.empty() || t[0] == '#') continue;
		const size_t eq = t.find('=');
		if(eq == std::string::npos) continue;
		const std::string key = detail::Trim(t.substr(0, eq));
		const std::string val = detail::Trim(t.substr(eq + 1));
		if(key == "version") sawVersion = true;
		else if(key == "campaignId") m.campaignId = detail::ParseHexU64(val);
		else if(key == "campaignName") m.campaignName = val;
		else if(key == "lastMissionName") m.lastMissionName = val;
		else if(key == "leadPlayerName") m.leadPlayerName = val;
		else if(key == "upstateVariant") m.upstateVariant = (std::atoi(val.c_str()) != 0);
		else if(key == "difficultyPreset") m.difficultyPreset = static_cast<uint8_t>(std::clamp(std::atoi(val.c_str()), 0, 3));
		else if(key == "sharedLives") m.sharedLives = static_cast<uint8_t>(std::clamp(std::atoi(val.c_str()), 0, 10));
		else if(key == "hiddenPackagesCollected") m.hiddenPackagesCollected = static_cast<uint16_t>(std::clamp(std::atoi(val.c_str()), 0, 100));
		else if(key == "updatedUnixSec") m.updatedUnixSec = static_cast<uint64_t>(std::strtoull(val.c_str(), nullptr, 10));
		else if(key == "isSyncedMirror") m.isSyncedMirror = (std::atoi(val.c_str()) != 0);
		else if(key == "crew"){
			std::vector<std::string> parts;
			size_t pos = 0;
			while(pos <= val.size()){
				const size_t bar = val.find('|', pos);
				if(bar == std::string::npos){
					parts.push_back(val.substr(pos));
					break;
				}
				parts.push_back(val.substr(pos, bar - pos));
				pos = bar + 1;
			}
			if(parts.size() >= 6u){
				CoopPlayerProfileEntry pe{};
				pe.playerName = parts[0];
				pe.money = std::atoi(parts[1].c_str());
				pe.health = static_cast<uint8_t>(std::clamp(std::atoi(parts[2].c_str()), 0, 100));
				pe.armour = static_cast<uint8_t>(std::clamp(std::atoi(parts[3].c_str()), 0, 100));
				pe.avatarId = static_cast<uint16_t>(std::clamp(std::atoi(parts[4].c_str()), 0, 65535));
				pe.weaponMask = static_cast<uint16_t>(std::clamp(std::atoi(parts[5].c_str()), 0, 65535));
				for(size_t i = 0; i < pe.weaponAmmo.size() && (6u + i) < parts.size(); ++i)
					pe.weaponAmmo[i] = static_cast<uint16_t>(std::clamp(std::atoi(parts[6u + i].c_str()), 0, 9999));
				m.crewProfiles.push_back(std::move(pe));
			}
		}
	}
	if(!sawVersion && m.campaignId == 0u)
		return false;
	out = std::move(m);
	return true;
}

inline bool WriteMetadataAtomic(const std::string &metaPath, const CoopSaveMetadata &meta)
{
	namespace fs = std::filesystem;
	std::error_code ec;
	const fs::path p = fs::u8path(metaPath);
	if(p.has_parent_path())
		fs::create_directories(p.parent_path(), ec);
	const std::string tmpPath = metaPath + ".tmp";
	{
		std::ofstream f(tmpPath, std::ios::binary | std::ios::trunc);
		if(!f) return false;
		const std::string serialized = SerializeMetadata(meta);
		f.write(serialized.data(), static_cast<std::streamsize>(serialized.size()));
		f.flush();
		if(!f) return false;
	}
	fs::rename(fs::u8path(tmpPath), p, ec);
	if(ec){
		fs::remove(p, ec);
		ec.clear();
		fs::rename(fs::u8path(tmpPath), p, ec);
	}
	return !ec;
}

inline bool ReadMetadata(const std::string &metaPath, CoopSaveMetadata &out)
{
	std::ifstream f(metaPath, std::ios::binary);
	if(!f) return false;
	std::ostringstream ss;
	ss << f.rdbuf();
	return DeserializeMetadata(ss.str(), out);
}

inline CoopSlotInfo InspectSingleSlot(const std::string &savePath,
                                      CoopStartSource source,
                                      int slotIndex,
                                      bool activeUpstate)
{
	namespace fs = std::filesystem;
	CoopSlotInfo info{};
	info.source = source;
	info.slotIndex = slotIndex;
	info.savePath = savePath;
	info.metaPath = MetaPathForSave(savePath);

	std::error_code ec;
	if(!fs::is_regular_file(fs::u8path(savePath), ec)){
		info.health = SlotHealth::Empty;
		info.displayLabel = "EMPTY";
		return info;
	}

	info.detectedProfile = detail::InspectFileProfile(savePath);
	if(info.detectedProfile == questsave::Profile::Unknown){
		info.health = SlotHealth::Corrupt;
		info.displayLabel = "CORRUPT SAVE";
		return info;
	}

	const bool fileIsUpstate = (info.detectedProfile == questsave::Profile::Upstate);
	if(fileIsUpstate != activeUpstate){
		info.health = SlotHealth::VariantMismatch;
		char msg[96]{};
		questsave::DescribeMismatch(info.detectedProfile, activeUpstate,
		                            static_cast<unsigned>(std::max(1, slotIndex)),
		                            msg, sizeof(msg));
		info.mismatchMessage = msg;
		info.displayLabel = fileIsUpstate ? "[UPSTATE ONLY]" : "[CLASSIC ONLY]";
		return info;
	}

	info.health = SlotHealth::Valid;
	if(!ReadMetadata(info.metaPath, info.meta)){
		info.meta.upstateVariant = activeUpstate;
		const std::string title = detail::ExtractSaveTitleFromFile(savePath);
		info.meta.lastMissionName = title.empty() ? "SAVED GAME" : title;
		info.meta.campaignName = info.meta.lastMissionName;
	}
	info.displayLabel = !info.meta.lastMissionName.empty()
		? info.meta.lastMissionName
		: (!info.meta.campaignName.empty() ? info.meta.campaignName : "CO-OP SAVE");
	return info;
}

inline std::vector<CoopSlotInfo> ScanCoopSlots(const std::string &savePrefix, bool activeUpstate)
{
	namespace fs = std::filesystem;
	const std::string coopDir = ResolveCoopDirectoryFromSavePrefix(savePrefix);
	std::vector<CoopSlotInfo> out;
	out.push_back(InspectSingleSlot(CoopAutosavePath(coopDir), CoopStartSource::CoopAutosave, 0, activeUpstate));
	for(int i = 1; i <= kManualSlotCount; ++i)
		out.push_back(InspectSingleSlot(CoopManualSlotPath(coopDir, i), CoopStartSource::CoopManualSlot, i, activeUpstate));

	// Scan synced mirror saves (coop_mirror_<hex>.b), newest first, capped at kMaxMirrorSlots.
	std::error_code ec;
	if(fs::is_directory(fs::u8path(coopDir), ec)){
		std::vector<CoopSlotInfo> mirrors;
		for(const auto &entry : fs::directory_iterator(fs::u8path(coopDir), ec)){
			if(!entry.is_regular_file(ec)) continue;
			const std::string fname = entry.path().filename().u8string();
			if(fname.rfind("coop_mirror_", 0) == 0 && fname.size() > 14 &&
			   fname.substr(fname.size() - 2) == ".b"){
				CoopSlotInfo mi = InspectSingleSlot(entry.path().u8string(), CoopStartSource::CoopMirrorSlot, 0, activeUpstate);
				mi.meta.isSyncedMirror = true;
				mirrors.push_back(std::move(mi));
			}
		}
		std::sort(mirrors.begin(), mirrors.end(), [](const CoopSlotInfo &a, const CoopSlotInfo &b) {
			return a.meta.updatedUnixSec > b.meta.updatedUnixSec;
		});
		for(size_t i = 0; i < mirrors.size() && i < static_cast<size_t>(kMaxMirrorSlots); ++i){
			mirrors[i].slotIndex = static_cast<int>(i);
			out.push_back(std::move(mirrors[i]));
		}
	}
	return out;
}

inline std::vector<CoopSlotInfo> ScanSinglePlayerImportableSlots(const std::string &savePrefix, bool activeUpstate)
{
	std::vector<CoopSlotInfo> out;
	for(int slot = 0; slot <= kManualSlotCount; ++slot){
		const std::string spPath = ResolveSinglePlayerSlotPath(savePrefix, slot);
		CoopSlotInfo info = InspectSingleSlot(spPath, CoopStartSource::ImportSinglePlayerSlot, slot, activeUpstate);
		if(info.health == SlotHealth::Valid)
			out.push_back(std::move(info));
	}
	return out;
}

// Clones a validated Singleplayer save file into a dedicated Co-op slot without touching the SP original.
inline bool CloneSinglePlayerSlotToCoop(const std::string &spSavePath,
                                        const std::string &savePrefix,
                                        int targetCoopSlot,
                                        bool activeUpstate,
                                        const std::string &leadName,
                                        uint8_t difficultyPreset,
                                        uint8_t sharedLives,
                                        std::string *outCoopSavePath = nullptr,
                                        uint64_t *outCampaignId = nullptr)
{
	namespace fs = std::filesystem;
	const CoopSlotInfo spCheck = InspectSingleSlot(spSavePath, CoopStartSource::ImportSinglePlayerSlot, 0, activeUpstate);
	if(spCheck.health != SlotHealth::Valid)
		return false;

	const std::string coopDir = ResolveCoopDirectoryFromSavePrefix(savePrefix);
	std::error_code ec;
	fs::create_directories(fs::u8path(coopDir), ec);
	if(ec) return false;

	const std::string dstPath = (targetCoopSlot == 0)
		? CoopAutosavePath(coopDir)
		: CoopManualSlotPath(coopDir, targetCoopSlot);
	const std::string tmpPath = dstPath + ".import.tmp";

	fs::copy_file(fs::u8path(spSavePath), fs::u8path(tmpPath), fs::copy_options::overwrite_existing, ec);
	if(ec) return false;

	// Re-verify copied file checksum/profile before atomic move.
	const auto copiedProfile = detail::InspectFileProfile(tmpPath);
	if(copiedProfile == questsave::Profile::Unknown ||
	   (copiedProfile == questsave::Profile::Upstate) != activeUpstate){
		fs::remove(fs::u8path(tmpPath), ec);
		return false;
	}

	fs::rename(fs::u8path(tmpPath), fs::u8path(dstPath), ec);
	if(ec){
		fs::remove(fs::u8path(dstPath), ec);
		ec.clear();
		fs::rename(fs::u8path(tmpPath), fs::u8path(dstPath), ec);
		if(ec){
			fs::remove(fs::u8path(tmpPath), ec);
			return false;
		}
	}

	CoopSaveMetadata meta{};
	meta.campaignId = GenerateCampaignId(static_cast<uint64_t>(targetCoopSlot) ^ spSavePath.size());
	meta.lastMissionName = spCheck.displayLabel;
	meta.campaignName = "CO-OP: " + spCheck.displayLabel;
	meta.leadPlayerName = leadName.empty() ? "HOST" : leadName;
	meta.upstateVariant = activeUpstate;
	meta.difficultyPreset = difficultyPreset;
	meta.sharedLives = sharedLives;
	meta.updatedUnixSec = static_cast<uint64_t>(std::time(nullptr));
	meta.isSyncedMirror = false;
	WriteMetadataAtomic(MetaPathForSave(dstPath), meta);

	if(outCoopSavePath != nullptr) *outCoopSavePath = dstPath;
	if(outCampaignId != nullptr) *outCampaignId = meta.campaignId;
	return true;
}

// Atomically writes a mirrored Co-op save received from the Lead Player after validating
// its GTA III save stream checksum and active Classic/Upstate profile.
inline bool WriteMirroredCoopSaveAtomic(const std::string &savePrefix,
                                        uint64_t campaignId,
                                        bool activeUpstate,
                                        const uint8_t *saveBytes,
                                        size_t saveByteLen,
                                        const CoopSaveMetadata &meta,
                                        std::string *outPath = nullptr)
{
	namespace fs = std::filesystem;
	if(campaignId == 0u || saveBytes == nullptr || saveByteLen < 1024u)
		return false;

	// Validate binary payload in-memory BEFORE touching disk!
	size_t offset = 0;
	const auto profile = questsave::Inspect([&](uint8_t *dst, size_t count) -> size_t {
		if(offset >= saveByteLen) return 0;
		const size_t avail = std::min(count, saveByteLen - offset);
		std::memcpy(dst, saveBytes + offset, avail);
		offset += avail;
		return avail;
	});
	if(profile == questsave::Profile::Unknown ||
	   (profile == questsave::Profile::Upstate) != activeUpstate)
		return false;

	const std::string coopDir = ResolveCoopDirectoryFromSavePrefix(savePrefix);
	std::error_code ec;
	fs::create_directories(fs::u8path(coopDir), ec);
	if(ec) return false;

	const std::string dstPath = CoopMirrorSlotPath(coopDir, campaignId);
	const std::string tmpPath = dstPath + ".mirror.tmp";
	{
		std::ofstream f(tmpPath, std::ios::binary | std::ios::trunc);
		if(!f) return false;
		f.write(reinterpret_cast<const char *>(saveBytes), static_cast<std::streamsize>(saveByteLen));
		f.flush();
		if(!f) return false;
	}
	fs::rename(fs::u8path(tmpPath), fs::u8path(dstPath), ec);
	if(ec){
		fs::remove(fs::u8path(dstPath), ec);
		ec.clear();
		fs::rename(fs::u8path(tmpPath), fs::u8path(dstPath), ec);
		if(ec){
			fs::remove(fs::u8path(tmpPath), ec);
			return false;
		}
	}

	CoopSaveMetadata mirrorMeta = meta;
	mirrorMeta.campaignId = campaignId;
	mirrorMeta.upstateVariant = activeUpstate;
	mirrorMeta.isSyncedMirror = true;
	if(mirrorMeta.updatedUnixSec == 0u)
		mirrorMeta.updatedUnixSec = static_cast<uint64_t>(std::time(nullptr));
	WriteMetadataAtomic(MetaPathForSave(dstPath), mirrorMeta);

	if(outPath != nullptr) *outPath = dstPath;
	return true;
}

inline bool DeleteCoopSlot(const std::string &savePath)
{
	namespace fs = std::filesystem;
	std::error_code ec;
	const bool removedSave = fs::remove(fs::u8path(savePath), ec);
	fs::remove(fs::u8path(MetaPathForSave(savePath)), ec);
	return removedSave;
}

inline void UpsertCrewProfile(CoopSaveMetadata &meta, const CoopPlayerProfileEntry &entry)
{
	if(entry.playerName.empty())
		return;
	for(auto &existing : meta.crewProfiles){
		if(existing.playerName == entry.playerName){
			existing = entry;
			return;
		}
	}
	if(meta.crewProfiles.size() < 16u)
		meta.crewProfiles.push_back(entry);
}

inline bool FindCrewProfile(const CoopSaveMetadata &meta, const std::string &playerName,
                            CoopPlayerProfileEntry &out)
{
	for(const auto &e : meta.crewProfiles){
		if(e.playerName == playerName){
			out = e;
			return true;
		}
	}
	return false;
}

} // namespace coopsave

#endif // LIBERTYVR_COOP_SAVE_MANAGER_H

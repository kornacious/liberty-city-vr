#include "CoopSaveManager.h"
#include "NetStoryCoop.h"

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace {

using Bytes = std::vector<uint8_t>;

void PutWord(Bytes &v, size_t offset, uint32_t word)
{
	for(unsigned i = 0; i < 4; ++i)
		v[offset + i] = static_cast<uint8_t>(word >> (8u * i));
}

void AppendWord(Bytes &v, uint32_t word)
{
	const size_t pos = v.size();
	v.resize(pos + 4u);
	PutWord(v, pos, word);
}

void FinalizeChecksum(Bytes &v)
{
	uint32_t sum = 0;
	for(size_t i = 0; i + 4u < v.size(); ++i)
		sum += v[i];
	PutWord(v, v.size() - 4u, sum);
}

Bytes MakeSyntheticSave(bool upstate, const char *titleAscii)
{
	Bytes bytes;
	uint32_t payload = 0;
	const uint32_t target = upstate ? 806912u : 201728u;
	const uint32_t maximum = upstate ? 220000u : 55000u;
	for(int block = 0; block < 20; ++block){
		Bytes data(block == 0 ? 196u : (block == 2 ? (upstate ? 7484u : 5488u) : 8u), 0u);
		if(block == 0){
			PutWord(data, 64, upstate ? 806916u : 201729u);
			PutWord(data, 188, 4u);
			const size_t len = std::min<size_t>(std::strlen(titleAscii), 23u);
			for(size_t i = 0; i < len; ++i){
				data[i * 2u] = static_cast<uint8_t>(titleAscii[i]);
				data[i * 2u + 1u] = 0u;
			}
		}else{
			PutWord(data, 0, static_cast<uint32_t>(data.size() - 4u));
		}
		AppendWord(bytes, static_cast<uint32_t>(data.size()));
		bytes.insert(bytes.end(), data.begin(), data.end());
		payload += static_cast<uint32_t>(data.size());
	}
	while(payload < target){
		const uint32_t sz = std::min(maximum, target - payload);
		AppendWord(bytes, sz);
		bytes.resize(bytes.size() + sz, 0u);
		payload += sz;
	}
	AppendWord(bytes, 0u);
	FinalizeChecksum(bytes);
	return bytes;
}

void WriteBytes(const std::string &path, const Bytes &b)
{
	namespace fs = std::filesystem;
	fs::create_directories(fs::u8path(path).parent_path());
	std::ofstream f(path, std::ios::binary | std::ios::trunc);
	assert(f.good());
	f.write(reinterpret_cast<const char *>(b.data()), static_cast<std::streamsize>(b.size()));
	assert(f.good());
}

} // namespace

int main()
{
	namespace fs = std::filesystem;
	using namespace coopsave;
	using namespace lcvr::net;

	const fs::path tmpRoot = fs::temp_directory_path() / "lcvr_test_coop_saves";
	std::error_code ec;
	fs::remove_all(tmpRoot, ec);
	fs::create_directories(tmpRoot, ec);

	const std::string classicPrefix = (tmpRoot / "userfiles" / "GTA3sf").u8string();
	const std::string upstatePrefix = (tmpRoot / "userfiles" / "upstate-liberty-1.1.2" / "GTA3sf").u8string();
	assert(ResolveCoopDirectoryFromSavePrefix(classicPrefix).find("/userfiles/coop") != std::string::npos);
	assert(ResolveCoopDirectoryFromSavePrefix(upstatePrefix).find("/upstate-liberty-1.1.2/coop") != std::string::npos);
	assert(ResolveCoopDirectoryFromSavePrefix("/sdcard/LCVR/") == "/sdcard/LCVR/coop");

	// 1. Write SP saves (Classic slot 1 and Upstate slot 2 placed in Classic dir to test mismatch).
	const Bytes classicBytes = MakeSyntheticSave(false, "LUIGIS GIRLS");
	const Bytes upstateBytes = MakeSyntheticSave(true, "UPSTATE INTRO");
	const std::string sp1Path = ResolveSinglePlayerSlotPath(classicPrefix, 1);
	const std::string sp2Path = ResolveSinglePlayerSlotPath(classicPrefix, 2);
	WriteBytes(sp1Path, classicBytes);
	WriteBytes(sp2Path, upstateBytes);

	const auto spImportable = ScanSinglePlayerImportableSlots(classicPrefix, false);
	assert(spImportable.size() == 1u);
	assert(spImportable[0].slotIndex == 1);
	assert(spImportable[0].displayLabel == "LUIGIS GIRLS");

	// 2. Clone SP slot 1 into Co-op slot 3 without altering the SP original.
	std::string coopSlot3Path;
	uint64_t campId = 0;
	assert(CloneSinglePlayerSlotToCoop(sp1Path, classicPrefix, 3, false, "LeadClaude", 1u, 3u, &coopSlot3Path, &campId));
	assert(campId != 0u);
	assert(fs::is_regular_file(fs::u8path(sp1Path)));
	assert(fs::is_regular_file(fs::u8path(coopSlot3Path)));

	// Reject cloning mismatched variant save.
	assert(!CloneSinglePlayerSlotToCoop(sp2Path, classicPrefix, 4, false, "LeadClaude", 1u, 3u));

	// 3. Metadata sidecar round-trip with crew wallets & weapon loadouts.
	CoopSaveMetadata meta{};
	assert(ReadMetadata(MetaPathForSave(coopSlot3Path), meta));
	assert(meta.campaignId == campId);
	assert(meta.lastMissionName == "LUIGIS GIRLS");
	CoopPlayerProfileEntry p1{};
	p1.playerName = "GuestVR";
	p1.money = 24500;
	p1.health = 90;
	p1.armour = 75;
	p1.avatarId = 12;
	p1.weaponMask = 0x001Fu;
	p1.weaponAmmo[2] = 120;
	p1.weaponAmmo[4] = 36;
	UpsertCrewProfile(meta, p1);
	assert(WriteMetadataAtomic(MetaPathForSave(coopSlot3Path), meta));

	CoopSaveMetadata meta2{};
	assert(ReadMetadata(MetaPathForSave(coopSlot3Path), meta2));
	CoopPlayerProfileEntry restored{};
	assert(FindCrewProfile(meta2, "GuestVR", restored));
	assert(restored.money == 24500);
	assert(restored.armour == 75);
	assert(restored.weaponMask == 0x001Fu);
	assert(restored.weaponAmmo[2] == 120);
	assert(restored.weaponAmmo[4] == 36);

	// 4. Chunked save mirror transfer + BLAKE2b-256 verification + atomic write.
	CoopSaveChunkMetaPacket cmeta{};
	cmeta.transferId = 77u;
	cmeta.campaignId = campId;
	cmeta.upstateVariant = false;
	cmeta.totalBytes = static_cast<uint32_t>(classicBytes.size());
	cmeta.totalChunks = static_cast<uint16_t>((classicBytes.size() + kCoopSaveChunkBytes - 1u) / kCoopSaveChunkBytes);
	cmeta.blake2bHash = ComputeCoopSaveDigest(classicBytes.data(), classicBytes.size());
	cmeta.missionLabel = "LUIGIS GIRLS";
	cmeta.metadataText = SerializeMetadata(meta2);

	CoopSaveMirrorAssembler assembler;
	assert(assembler.Begin(cmeta));
	bool complete = false, hashOk = false;
	for(uint16_t ci = 0; ci < cmeta.totalChunks; ++ci){
		const size_t off = static_cast<size_t>(ci) * kCoopSaveChunkBytes;
		const size_t len = std::min(kCoopSaveChunkBytes, classicBytes.size() - off);
		CoopSaveChunkDataPacket pkt{};
		pkt.transferId = cmeta.transferId;
		pkt.chunkIndex = ci;
		pkt.bytes.assign(classicBytes.begin() + off, classicBytes.begin() + off + len);
		assert(assembler.AcceptChunk(pkt, complete, hashOk));
	}
	assert(complete && hashOk);

	std::string mirrorPath;
	assert(WriteMirroredCoopSaveAtomic(classicPrefix, campId, false,
	                                   assembler.Buffer().data(), assembler.Buffer().size(),
	                                   meta2, &mirrorPath));
	assert(fs::is_regular_file(fs::u8path(mirrorPath)));

	// Reject tampered mirror bytes (fails BLAKE2b hash & Inspect).
	Bytes tampered = classicBytes;
	tampered[120] ^= 0xFFu;
	assert(!WriteMirroredCoopSaveAtomic(classicPrefix, campId + 1u, false,
	                                    tampered.data(), tampered.size(), meta2));

	// ScanCoopSlots should see slot 3 valid + 1 mirror slot valid.
	const auto slots = ScanCoopSlots(classicPrefix, false);
	int validManual = 0, validMirror = 0;
	for(const auto &s : slots){
		if(s.source == CoopStartSource::CoopManualSlot && s.health == SlotHealth::Valid) ++validManual;
		if(s.source == CoopStartSource::CoopMirrorSlot && s.health == SlotHealth::Valid) ++validMirror;
	}
	assert(validManual == 1);
	assert(validMirror == 1);

	// Delete Co-op slot 3 leaves SP slot 1 completely untouched.
	assert(DeleteCoopSlot(coopSlot3Path));
	assert(!fs::exists(fs::u8path(coopSlot3Path)));
	assert(fs::is_regular_file(fs::u8path(sp1Path)));

	fs::remove_all(tmpRoot, ec);
	std::printf("PASS test-coop-saves\n");
	return 0;
}

#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace rw {
namespace vulkan {

// Pure C++ slot manager for a VK_EXT_descriptor_indexing bindless texture table.
// Slot 0 is permanently reserved for the fallback white texture; slots
// [1, capacity) are allocated per unique (owner, samplerKey) pair and returned
// via frame-fenced retirement so in-flight GPU draws never see a recycled slot.
class BindlessSlotAllocator {
public:
	static constexpr uint32_t kFallbackSlot = 0u;
	static constexpr uint32_t kDefaultCapacity = 4096u;

	explicit BindlessSlotAllocator(uint32_t capacity = kDefaultCapacity)
		: capacity_(capacity < 2u ? 2u : capacity), nextFresh_(1u)
	{}

	uint32_t capacity() const { return capacity_; }
	uint32_t activeCount() const { return static_cast<uint32_t>(entries_.size()); }
	size_t freeListCount() const { return freeSlots_.size(); }

	void reset(uint32_t capacity = kDefaultCapacity)
	{
		capacity_ = capacity < 2u ? 2u : capacity;
		nextFresh_ = 1u;
		freeSlots_.clear();
		entries_.clear();
		byOwner_.clear();
	}

	// Looks up or allocates a slot for (owner, samplerKey).
	// Returns 0 (kFallbackSlot) if the table is full; sets isNewOut = true when
	// the caller must write the descriptor slot via vkUpdateDescriptorSets.
	uint32_t acquire(uint64_t owner, uint32_t samplerKey, bool &isNewOut)
	{
		isNewOut = false;
		if(owner == 0)
			return kFallbackSlot;
		const EntryKey key{ owner, samplerKey };
		auto it = entries_.find(key);
		if(it != entries_.end())
			return it->second;

		uint32_t slot = kFallbackSlot;
		if(!freeSlots_.empty()){
			slot = freeSlots_.back();
			freeSlots_.pop_back();
		}else if(nextFresh_ < capacity_){
			slot = nextFresh_++;
		}else{
			return kFallbackSlot;
		}

		entries_.emplace(key, slot);
		byOwner_[owner].push_back({ samplerKey, slot });
		isNewOut = true;
		return slot;
	}

	// Removes all slots owned by `owner` from active lookup and returns the
	// slot indices so the caller can retire them behind the active frame fence.
	void detachOwner(uint64_t owner, std::vector<uint32_t> &retiredOut)
	{
		auto it = byOwner_.find(owner);
		if(it == byOwner_.end())
			return;
		for(const auto &rec : it->second){
			entries_.erase({ owner, rec.samplerKey });
			if(rec.slot != kFallbackSlot)
				retiredOut.push_back(rec.slot);
		}
		byOwner_.erase(it);
	}

	// Reclaims previously retired slots once the GPU frame fence has signalled.
	void recycle(const std::vector<uint32_t> &slots)
	{
		for(uint32_t slot : slots){
			if(slot != kFallbackSlot && slot < capacity_)
				freeSlots_.push_back(slot);
		}
	}

private:
	struct EntryKey {
		uint64_t owner;
		uint32_t samplerKey;
		bool operator==(const EntryKey &other) const noexcept {
			return owner == other.owner && samplerKey == other.samplerKey;
		}
	};
	struct EntryKeyHash {
		size_t operator()(const EntryKey &k) const noexcept {
			return static_cast<size_t>(k.owner * 11400714819323198485ull) ^
			       (static_cast<size_t>(k.samplerKey) * 2654435761u);
		}
	};
	struct OwnerSlot {
		uint32_t samplerKey;
		uint32_t slot;
	};

	uint32_t capacity_;
	uint32_t nextFresh_;
	std::vector<uint32_t> freeSlots_;
	std::unordered_map<EntryKey, uint32_t, EntryKeyHash> entries_;
	std::unordered_map<uint64_t, std::vector<OwnerSlot>> byOwner_;
};

// Default policy for enabling the bindless MDI static world path:
// - Disabled on Android / Qualcomm Adreno GPUs (vendorID 0x5143), where
//   fragment nonuniformEXT texture indexing triggers wavefront waterfalling
//   (+3.15 ms measured on Quest 3 Adreno 740 vs. wave-uniform sampler2DArray).
// - Disabled on CPU software rasterizers (VK_PHYSICAL_DEVICE_TYPE_CPU == 4)
//   so CI Lavapipe probes stay fast and deterministic.
// - Enabled by default on desktop discrete/integrated GPUs (NVIDIA/AMD/Intel).
inline bool shouldDefaultEnableBindlessWorld(uint32_t vendorId,
                                             uint32_t deviceType,
                                             bool isAndroid)
{
	constexpr uint32_t kQualcommVendorId = 0x5143u;
	constexpr uint32_t kVkPhysicalDeviceTypeCpu = 4u;
	if(isAndroid)
		return false;
	if(vendorId == kQualcommVendorId)
		return false;
	if(deviceType == kVkPhysicalDeviceTypeCpu)
		return false;
	return true;
}

} // namespace vulkan
} // namespace rw

#pragma once

#include <cstddef>

namespace rw {
namespace vulkan {

// Bounds the pending CPU mipmap-generation queue during heavy sector-streaming bursts.
// Evicting oldest not-yet-started jobs keeps RAM bounded and prioritizes recent nearby textures.
static constexpr size_t kMaxPendingMipJobs = 64;
static constexpr size_t kMaxPendingMipBytes = 16u * 1024u * 1024u;

inline bool
shouldEvictOldestMipJob(size_t pendingJobs, size_t pendingBytes, size_t incomingBytes)
{
	if(pendingJobs == 0)
		return false;
	if(pendingJobs >= kMaxPendingMipJobs)
		return true;
	return pendingBytes + incomingBytes > kMaxPendingMipBytes;
}

} // namespace vulkan
} // namespace rw

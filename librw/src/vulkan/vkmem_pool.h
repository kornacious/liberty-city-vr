#pragma once

#include <cstdint>
#include <vector>
#include <algorithm>

namespace rw {
namespace vulkan {

// Pure free-list range allocator over a fixed-size slab.
// Keeps free spans sorted by offset and coalesces adjacent spans on free.
// Zero external dependencies so it can be unit-tested standalone on host.
class SubAllocSlab {
public:
	struct Span {
		uint64_t offset;
		uint64_t size;
	};

	explicit SubAllocSlab(uint64_t capacity)
		: capacity_(capacity), usedBytes_(0), allocationCount_(0)
	{
		if(capacity > 0)
			freeSpans_.push_back({ 0, capacity });
	}

	uint64_t capacity() const { return capacity_; }
	uint64_t usedBytes() const { return usedBytes_; }
	uint32_t allocationCount() const { return allocationCount_; }
	bool empty() const { return allocationCount_ == 0; }
	size_t freeSpanCount() const { return freeSpans_.size(); }

	static uint64_t alignUp(uint64_t value, uint64_t alignment)
	{
		if(alignment <= 1)
			return value;
		const uint64_t rem = value % alignment;
		return rem == 0 ? value : value + (alignment - rem);
	}

	bool allocate(uint64_t size, uint64_t alignment, uint64_t &offsetOut)
	{
		if(size == 0 || size > capacity_)
			return false;
		if(alignment == 0)
			alignment = 1;

		// Best-fit over free spans keeps fragmentation low across mixed
		// texture/VBO sizes without scanning a large structure.
		size_t bestIndex = freeSpans_.size();
		uint64_t bestAligned = 0;
		uint64_t bestWaste = UINT64_MAX;

		for(size_t i = 0; i < freeSpans_.size(); ++i){
			const Span &span = freeSpans_[i];
			const uint64_t aligned = alignUp(span.offset, alignment);
			if(aligned < span.offset) // overflow
				continue;
			const uint64_t pad = aligned - span.offset;
			if(pad > span.size || size > span.size - pad)
				continue;
			const uint64_t waste = span.size - size;
			if(waste < bestWaste){
				bestWaste = waste;
				bestIndex = i;
				bestAligned = aligned;
				if(waste == 0)
					break;
			}
		}

		if(bestIndex == freeSpans_.size())
			return false;

		const Span chosen = freeSpans_[bestIndex];
		const uint64_t allocEnd = bestAligned + size;
		const uint64_t spanEnd = chosen.offset + chosen.size;
		const bool hasPrefix = bestAligned > chosen.offset;
		const bool hasSuffix = allocEnd < spanEnd;

		if(hasPrefix && hasSuffix){
			freeSpans_[bestIndex] = { chosen.offset, bestAligned - chosen.offset };
			freeSpans_.insert(freeSpans_.begin() + static_cast<ptrdiff_t>(bestIndex + 1),
			                  { allocEnd, spanEnd - allocEnd });
		}else if(hasPrefix){
			freeSpans_[bestIndex] = { chosen.offset, bestAligned - chosen.offset };
		}else if(hasSuffix){
			freeSpans_[bestIndex] = { allocEnd, spanEnd - allocEnd };
		}else{
			freeSpans_.erase(freeSpans_.begin() + static_cast<ptrdiff_t>(bestIndex));
		}

		usedBytes_ += size;
		++allocationCount_;
		offsetOut = bestAligned;
		return true;
	}

	bool free(uint64_t offset, uint64_t size)
	{
		if(size == 0 || allocationCount_ == 0 || offset > capacity_ || size > capacity_ - offset)
			return false;

		const uint64_t end = offset + size;
		// Find first span with span.offset >= offset.
		auto it = std::lower_bound(
			freeSpans_.begin(), freeSpans_.end(), offset,
			[](const Span &s, uint64_t val){ return s.offset < val; });

		// Reject overlapping double-frees.
		if(it != freeSpans_.end() && end > it->offset)
			return false;
		if(it != freeSpans_.begin()){
			auto prev = it - 1;
			if(prev->offset + prev->size > offset)
				return false;
		}

		const bool mergePrev = (it != freeSpans_.begin()) &&
			((it - 1)->offset + (it - 1)->size == offset);
		const bool mergeNext = (it != freeSpans_.end()) &&
			(end == it->offset);

		if(mergePrev && mergeNext){
			(it - 1)->size += size + it->size;
			freeSpans_.erase(it);
		}else if(mergePrev){
			(it - 1)->size += size;
		}else if(mergeNext){
			it->offset = offset;
			it->size += size;
		}else{
			freeSpans_.insert(it, { offset, size });
		}

		usedBytes_ = (usedBytes_ >= size) ? (usedBytes_ - size) : 0;
		--allocationCount_;
		return true;
	}

private:
	uint64_t capacity_;
	uint64_t usedBytes_;
	uint32_t allocationCount_;
	std::vector<Span> freeSpans_;
};

} // namespace vulkan
} // namespace rw

#ifndef RW_VULKAN_MEGA_ARENA_ALLOCATOR_H
#define RW_VULKAN_MEGA_ARENA_ALLOCATOR_H

#include <algorithm>
#include <cstdint>
#include <vector>

namespace rw {
namespace vulkan {

// Coalescing free-list span allocator with deferred frame-serial retirement
// for device-local static geometry mega-buffers.
class MegaArenaAllocator
{
public:
	struct Span
	{
		uint32_t offset = 0;
		uint32_t count = 0;
	};

	struct RetiredSpan
	{
		uint32_t offset = 0;
		uint32_t count = 0;
		uint64_t readyFrame = 0;
	};

	void reset(uint32_t capacity)
	{
		m_capacity = capacity;
		m_used = 0;
		m_free.clear();
		m_retired.clear();
		if(capacity > 0)
			m_free.push_back({ 0, capacity });
	}

	void reclaim(uint64_t completedFrame)
	{
		if(m_retired.empty())
			return;
		size_t write = 0;
		for(size_t i = 0; i < m_retired.size(); ++i){
			if(m_retired[i].readyFrame <= completedFrame){
				releaseImmediate(m_retired[i].offset, m_retired[i].count);
			}else{
				if(write != i)
					m_retired[write] = m_retired[i];
				++write;
			}
		}
		m_retired.resize(write);
	}

	bool allocate(uint32_t count, uint32_t &offsetOut)
	{
		if(count == 0 || count > m_capacity)
			return false;
		// First-fit with exact-match preference to keep fragmentation low.
		size_t bestIndex = m_free.size();
		for(size_t i = 0; i < m_free.size(); ++i){
			if(m_free[i].count == count){
				bestIndex = i;
				break;
			}
			if(m_free[i].count > count && bestIndex == m_free.size())
				bestIndex = i;
		}
		if(bestIndex == m_free.size())
			return false;
		offsetOut = m_free[bestIndex].offset;
		if(m_free[bestIndex].count == count){
			m_free.erase(m_free.begin() + static_cast<ptrdiff_t>(bestIndex));
		}else{
			m_free[bestIndex].offset += count;
			m_free[bestIndex].count -= count;
		}
		m_used += count;
		return true;
	}

	void retire(uint32_t offset, uint32_t count, uint64_t readyFrame)
	{
		if(count == 0)
			return;
		m_retired.push_back({ offset, count, readyFrame });
	}

	void releaseImmediate(uint32_t offset, uint32_t count)
	{
		if(count == 0)
			return;
		if(m_used >= count)
			m_used -= count;
		else
			m_used = 0;
		auto it = std::lower_bound(
			m_free.begin(), m_free.end(), offset,
			[](const Span &s, uint32_t off) { return s.offset < off; });
		it = m_free.insert(it, { offset, count });
		if(it + 1 != m_free.end() && it->offset + it->count == (it + 1)->offset){
			it->count += (it + 1)->count;
			m_free.erase(it + 1);
		}
		if(it != m_free.begin() && (it - 1)->offset + (it - 1)->count == it->offset){
			(it - 1)->count += it->count;
			m_free.erase(it);
		}
	}

	uint32_t capacity() const { return m_capacity; }
	uint32_t used() const { return m_used; }
	size_t freeSpanCount() const { return m_free.size(); }
	size_t retiredCount() const { return m_retired.size(); }

private:
	uint32_t m_capacity = 0;
	uint32_t m_used = 0;
	std::vector<Span> m_free;
	std::vector<RetiredSpan> m_retired;
};

} // namespace vulkan
} // namespace rw

#endif

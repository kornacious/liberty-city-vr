#pragma once
#ifndef LIBERTYVR_QUEST_PAGER_INBOX_H
#define LIBERTYVR_QUEST_PAGER_INBOX_H

#include "QuestPdaLayout.h"
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace QuestPagerInbox {

struct Entry {
	std::string text;
	int hour = 0;
	int minute = 0;
	bool fromNativePager = false;
};

class Inbox {
public:
	static constexpr size_t kMaxEntries = 16u;

	void Push(const std::string &text, int hour, int minute, bool fromNativePager = false)
	{
		if(text.empty())
			return;
		// Deduplicate immediate identical repeats (e.g. re-queued pager alerts).
		if(!entries_.empty() && entries_.back().text == text)
			return;
		if(entries_.size() >= kMaxEntries)
			entries_.erase(entries_.begin());
		entries_.push_back({ text, hour < 0 ? 0 : (hour % 24), minute < 0 ? 0 : (minute % 60), fromNativePager });
		++unread_;
		if(fromNativePager){
			++nativeSeq_;
			latestNativeText_ = text;
		}
	}

	int UnreadCount() const { return unread_; }
	void MarkAllRead() { unread_ = 0; }
	size_t Count() const { return entries_.size(); }
	uint32_t LatestNativePagerSeq() const { return nativeSeq_; }
	const std::string &LatestNativePagerText() const { return latestNativeText_; }

	// Index 0 returns the newest pager message.
	const Entry *GetNewestFirst(size_t index) const
	{
		if(index >= entries_.size())
			return nullptr;
		return &entries_[entries_.size() - 1u - index];
	}

	void Clear()
	{
		entries_.clear();
		unread_ = 0;
		nativeSeq_ = 0u;
		latestNativeText_.clear();
	}

private:
	std::vector<Entry> entries_;
	int unread_ = 0;
	uint32_t nativeSeq_ = 0u;
	std::string latestNativeText_;
};

inline Inbox &Instance()
{
	static Inbox gInbox;
	return gInbox;
}

template <typename WideCharT>
inline std::string FoldWidePagerString(const WideCharT *w)
{
	if(!w)
		return {};
	std::string out;
	while(*w){
		const uint16_t ch = static_cast<uint16_t>(*w++);
		if(ch == '~'){
			if(*w) ++w;
			if(*w == '~') ++w;
			continue;
		}
		if(ch == '\n' || ch == '\r' || ch == '\t'){
			out.push_back(' ');
		}else if(ch >= 32u && ch < 127u){
			out.push_back(static_cast<char>(ch));
		}else if(const char *folded = QuestPdaLayout::FoldLatin1ToAscii(ch)){
			out.append(folded);
		}
	}
	while(!out.empty() && out.back() == ' ')
		out.pop_back();
	return out;
}

template <typename WideCharT>
inline void RecordWide(const WideCharT *w, int hour, int minute)
{
	const std::string clean = FoldWidePagerString(w);
	if(!clean.empty())
		Instance().Push(clean, hour, minute, true);
}

inline std::string FormatTimestamp(int hour, int minute)
{
	char buf[16];
	std::snprintf(buf, sizeof(buf), "%02d:%02d",
	              hour < 0 ? 0 : (hour % 24),
	              minute < 0 ? 0 : (minute % 60));
	return buf;
}

} // namespace QuestPagerInbox

#endif

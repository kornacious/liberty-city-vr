#pragma once
#ifndef LIBERTYVR_NET_SERVER_OPS_H
#define LIBERTYVR_NET_SERVER_OPS_H

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <fstream>
#include <string>
#include <vector>

namespace lcvr::net {

struct ServerLogEntry {
	uint32_t timestampMs = 0;
	std::string category; // START, JOIN, REJECT, LEAVE, KICK, BAN, RATE_LIMIT, IDLE_KICK, HOT_RELOAD, STOP
	std::string message;
};

struct ConnectedPeerAdminInfo {
	uint8_t playerId = 0xFFu;
	uint8_t teamId = 0;
	std::string name;
	std::string remoteIp;
	int32_t score = 0;
	uint16_t kills = 0;
	uint16_t deaths = 0;
	uint32_t idleSec = 0;
	uint16_t packetsPerSec = 0;
	uint16_t malformedCount = 0;
};

// Lightweight structured event ring-buffer + optional JSONL file sink for dedicated server ops.
class ServerOpsLog {
public:
	static constexpr size_t kMaxRingEntries = 200u;

	void SetLogFilePath(const std::string &path)
	{
		logFilePath_ = path;
	}

	const std::string &LogFilePath() const { return logFilePath_; }

	void Clear()
	{
		entries_.clear();
	}

	void Record(uint32_t nowMs, const char *category, const std::string &message)
	{
		ServerLogEntry e{};
		e.timestampMs = nowMs;
		e.category = category ? category : "INFO";
		e.message = message;
		entries_.push_back(e);
		while(entries_.size() > kMaxRingEntries)
			entries_.pop_front();

		if(!logFilePath_.empty()){
			std::ofstream ofs(logFilePath_, std::ios::app);
			if(ofs){
				ofs << "{\"ts_ms\":" << e.timestampMs
				    << ",\"cat\":\"" << EscapeJson(e.category)
				    << "\",\"msg\":\"" << EscapeJson(e.message) << "\"}\n";
			}
		}
	}

	const std::deque<ServerLogEntry> &Entries() const { return entries_; }

	static std::string FormatLine(const ServerLogEntry &e)
	{
		char buf[32];
		const unsigned sec = e.timestampMs / 1000u;
		std::snprintf(buf, sizeof(buf), "[%02u:%02u:%02u] [%s] ",
		              (sec / 3600u) % 100u, (sec / 60u) % 60u, sec % 60u,
		              e.category.c_str());
		return std::string(buf) + e.message;
	}

private:
	static std::string EscapeJson(const std::string &in)
	{
		std::string out;
		out.reserve(in.size() + 8u);
		for(char c : in){
			if(c == '"' || c == '\\'){
				out.push_back('\\');
				out.push_back(c);
			}else if(c == '\n' || c == '\r' || c == '\t'){
				out.push_back(' ');
			}else{
				out.push_back(c);
			}
		}
		return out;
	}

	std::string logFilePath_;
	std::deque<ServerLogEntry> entries_;
};

// Constant-time string comparison for lobby passwords (avoids timing side channels).
inline bool ConstantTimePasswordEquals(const std::string &expected, const std::string &provided)
{
	const size_t maxLen = std::max(expected.size(), provided.size());
	uint8_t diff = static_cast<uint8_t>(expected.size() ^ provided.size());
	for(size_t i = 0; i < maxLen; ++i){
		const uint8_t a = (i < expected.size()) ? static_cast<uint8_t>(expected[i]) : 0u;
		const uint8_t b = (i < provided.size()) ? static_cast<uint8_t>(provided[i]) : 0u;
		diff |= static_cast<uint8_t>(a ^ b);
	}
	return diff == 0u;
}

} // namespace lcvr::net

#endif // LIBERTYVR_NET_SERVER_OPS_H

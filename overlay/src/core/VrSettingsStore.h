#pragma once
#ifndef LIBERTYVR_VR_SETTINGS_STORE_H
#define LIBERTYVR_VR_SETTINGS_STORE_H

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <process.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace VrSettingsStore {

static constexpr int kCurrentSchemaVersion = 1;

// Atomic cross-platform file write helper (replaces target durably on both
// Windows via MoveFileExA and POSIX via rename, fixing Win32 EEXIST bugs).
inline bool AtomicWriteTextFile(const std::string &path, const std::string &content)
{
	if(path.empty())
		return false;
	static std::atomic<uint64_t> sSeq{0};
	const uint64_t seq = sSeq.fetch_add(1u, std::memory_order_relaxed);
#ifdef _WIN32
	const unsigned long pid = static_cast<unsigned long>(_getpid());
#else
	const unsigned long pid = static_cast<unsigned long>(getpid());
#endif
	const std::string tmpPath = path + ".tmp-" + std::to_string(pid) + "-" + std::to_string(seq);

	std::FILE *fp = std::fopen(tmpPath.c_str(), "wb");
	if(!fp)
		return false;
	const bool okWrite = content.empty() ||
		std::fwrite(content.data(), 1, content.size(), fp) == content.size();
	const bool okFlush = (std::fflush(fp) == 0);
	const bool okClose = (std::fclose(fp) == 0);
	if(!okWrite || !okFlush || !okClose){
		std::remove(tmpPath.c_str());
		return false;
	}
#ifdef _WIN32
	if(MoveFileExA(tmpPath.c_str(), path.c_str(),
	               MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0)
		return true;
	// Fallback if target is on a filesystem without write-through support.
	if(MoveFileExA(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0)
		return true;
	std::remove(tmpPath.c_str());
	return false;
#else
	if(std::rename(tmpPath.c_str(), path.c_str()) == 0)
		return true;
	std::remove(tmpPath.c_str());
	return false;
#endif
}

inline std::string TrimWhitespace(const std::string &s)
{
	size_t b = 0;
	while(b < s.size() && std::isspace(static_cast<unsigned char>(s[b])))
		++b;
	size_t e = s.size();
	while(e > b && std::isspace(static_cast<unsigned char>(s[e - 1])))
		--e;
	return s.substr(b, e - b);
}

inline bool ReadWholeTextFile(const std::string &path, std::string &out)
{
	out.clear();
	if(path.empty())
		return false;
	std::FILE *fp = std::fopen(path.c_str(), "rb");
	if(!fp)
		return false;
	char buf[4096];
	while(true){
		const size_t n = std::fread(buf, 1, sizeof(buf), fp);
		if(n > 0)
			out.append(buf, n);
		if(n < sizeof(buf))
			break;
	}
	std::fclose(fp);
	return true;
}

inline std::string JoinPath(const std::string &dir, const char *leaf)
{
	if(dir.empty())
		return leaf ? std::string(leaf) : std::string();
	if(!leaf || !leaf[0])
		return dir;
	const char tail = dir.back();
	if(tail == '/' || tail == '\\')
		return dir + leaf;
	return dir + "/" + leaf;
}

// Unified typed settings store supporting schema versioning, batch atomic writes,
// observer callbacks, and transparent one-time migration from legacy INI/CFG files.
class Store {
public:
	using ObserverFn = std::function<void(const std::string &section,
	                                      const std::string &key,
	                                      const std::string &value)>;

	struct MigrationReport {
		bool migrated = false;
		int importedVrSettingsKeys = 0;
		int importedRadioBoardKeys = 0;
		int importedCutsceneAnchors = 0;
		int importedPersistentModes = 0;
	};

	bool Initialize(const std::string &configRoot, MigrationReport *reportOut = nullptr)
	{
		MigrationReport report{};
		std::lock_guard<std::mutex> lock(m_mutex);
		m_configRoot = configRoot;
		m_storePath = JoinPath(configRoot, "vr_settings_store.ini");
		m_sections.clear();
		m_dirty = false;

		std::string raw;
		const bool existed = ReadWholeTextFile(m_storePath, raw);
		if(existed)
			ParseIniLocked(raw, nullptr);

		const int schema = GetIntLocked("Meta", "SchemaVersion", 0);
		if(!existed || schema < kCurrentSchemaVersion){
			// 100% transparent one-time migration from legacy files without
			// deleting or altering them (preserves rollback compatibility).
			report.importedVrSettingsKeys = ImportLegacyIniLocked(
				JoinPath(configRoot, "vr_settings.ini"), "VR", nullptr);
			report.importedRadioBoardKeys = ImportLegacyIniLocked(
				JoinPath(configRoot, "radio_board.ini"), "RadioBoard", "RadioBoard.");
			report.importedCutsceneAnchors = ImportCutsceneAnchorsLocked(
				JoinPath(configRoot, "vr_cutscene_camera_anchors.cfg"));
			report.importedPersistentModes += ImportKeyValueCfgLocked(
				JoinPath(configRoot, "vr_cutscene_mode.cfg"), "CutsceneMode");
			report.importedPersistentModes += ImportKeyValueCfgLocked(
				JoinPath(configRoot, "vr_body_ik.cfg"), "BodyIK");

			m_sections["Meta"]["SchemaVersion"] = std::to_string(kCurrentSchemaVersion);
			report.migrated = (report.importedVrSettingsKeys > 0 ||
			                   report.importedRadioBoardKeys > 0 ||
			                   report.importedCutsceneAnchors > 0 ||
			                   report.importedPersistentModes > 0 ||
			                   !existed);
			m_dirty = true;
			SaveLocked();
		}
		m_initialized = true;
		if(reportOut)
			*reportOut = report;
		return true;
	}

	bool IsInitialized() const
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		return m_initialized;
	}

	std::string StorePath() const
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		return m_storePath;
	}

	int SchemaVersion() const
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		return GetIntLocked("Meta", "SchemaVersion", 0);
	}

	void BeginBatch()
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		++m_batchDepth;
	}

	bool EndBatch()
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		if(m_batchDepth > 0)
			--m_batchDepth;
		if(m_batchDepth == 0 && m_dirty)
			return SaveLocked();
		return true;
	}

	bool Flush()
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		if(!m_dirty)
			return true;
		return SaveLocked();
	}

	bool HasKey(const std::string &section, const std::string &key) const
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		auto sit = m_sections.find(section);
		if(sit == m_sections.end()) return false;
		return sit->second.find(key) != sit->second.end();
	}

	std::string GetString(const std::string &section, const std::string &key,
	                      const std::string &fallback = std::string()) const
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		return GetStringLocked(section, key, fallback);
	}

	int GetInt(const std::string &section, const std::string &key, int fallback = 0) const
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		return GetIntLocked(section, key, fallback);
	}

	float GetFloat(const std::string &section, const std::string &key, float fallback = 0.0f) const
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		const std::string s = GetStringLocked(section, key, std::string());
		if(s.empty())
			return fallback;
		char *end = nullptr;
		const float v = std::strtof(s.c_str(), &end);
		return (end != s.c_str() && std::isfinite(v)) ? v : fallback;
	}

	bool GetBool(const std::string &section, const std::string &key, bool fallback = false) const
	{
		return GetInt(section, key, fallback ? 1 : 0) != 0;
	}

	bool SetString(const std::string &section, const std::string &key, const std::string &value)
	{
		std::vector<ObserverFn> callbacks;
		bool ok = true;
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			auto &slot = m_sections[section][key];
			if(slot == value)
				return true;
			slot = value;
			m_dirty = true;
			if(m_batchDepth == 0 && !m_storePath.empty())
				ok = SaveLocked();
			CollectObserversLocked(section, key, callbacks);
		}
		for(const auto &cb : callbacks)
			cb(section, key, value);
		return ok;
	}

	bool SetInt(const std::string &section, const std::string &key, int value)
	{
		return SetString(section, key, std::to_string(value));
	}

	bool SetFloat(const std::string &section, const std::string &key, float value)
	{
		char buf[64];
		std::snprintf(buf, sizeof(buf), "%.5g", std::isfinite(value) ? double(value) : 0.0);
		return SetString(section, key, buf);
	}

	bool SetBool(const std::string &section, const std::string &key, bool value)
	{
		return SetInt(section, key, value ? 1 : 0);
	}

	// Returns all key-value pairs in a section (for enumeration, e.g. cutscene anchors).
	std::map<std::string, std::string> GetSection(const std::string &section) const
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		auto it = m_sections.find(section);
		return it != m_sections.end() ? it->second : std::map<std::string, std::string>{};
	}

	// Subscribe to changes on (section, key). Empty section or key acts as wildcard.
	uint64_t Subscribe(const std::string &section, const std::string &key, ObserverFn cb)
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		const uint64_t id = ++m_nextObserverId;
		m_observers.push_back({ id, section, key, std::move(cb) });
		return id;
	}

	void Unsubscribe(uint64_t id)
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		m_observers.erase(
			std::remove_if(m_observers.begin(), m_observers.end(),
			               [id](const Observer &o) { return o.id == id; }),
			m_observers.end());
	}

private:
	struct Observer {
		uint64_t id = 0;
		std::string section;
		std::string key;
		ObserverFn fn;
	};

	std::string GetStringLocked(const std::string &section, const std::string &key,
	                            const std::string &fallback) const
	{
		auto sit = m_sections.find(section);
		if(sit == m_sections.end()) return fallback;
		auto kit = sit->second.find(key);
		if(kit == sit->second.end()) return fallback;
		return kit->second;
	}

	int GetIntLocked(const std::string &section, const std::string &key, int fallback) const
	{
		const std::string s = GetStringLocked(section, key, std::string());
		if(s.empty())
			return fallback;
		char *end = nullptr;
		const long v = std::strtol(s.c_str(), &end, 10);
		return (end != s.c_str()) ? static_cast<int>(v) : fallback;
	}

	void CollectObserversLocked(const std::string &section, const std::string &key,
	                            std::vector<ObserverFn> &out) const
	{
		for(const auto &o : m_observers){
			if((o.section.empty() || o.section == section) &&
			   (o.key.empty() || o.key == key) && o.fn){
				out.push_back(o.fn);
			}
		}
	}

	int ParseIniLocked(const std::string &raw, const char *sectionPrefix,
	                   const char *defaultSection = "VR")
	{
		int imported = 0;
		std::string currentSection = defaultSection ? defaultSection : "VR";
		size_t pos = 0;
		while(pos < raw.size()){
			size_t nl = raw.find('\n', pos);
			if(nl == std::string::npos)
				nl = raw.size();
			std::string line = raw.substr(pos, nl - pos);
			pos = (nl < raw.size()) ? nl + 1 : raw.size();
			if(!line.empty() && line.back() == '\r')
				line.pop_back();
			line = TrimWhitespace(line);
			if(line.empty() || line[0] == ';' || line[0] == '#')
				continue;
			if(line.front() == '[' && line.back() == ']' && line.size() > 2){
				std::string sec = TrimWhitespace(line.substr(1, line.size() - 2));
				if(sectionPrefix && sectionPrefix[0] &&
				   sec.rfind(sectionPrefix, 0) != 0 && sec != "RadioBoard"){
					currentSection = std::string(sectionPrefix) + sec;
				}else{
					currentSection = sec;
				}
				continue;
			}
			const size_t eq = line.find('=');
			if(eq == std::string::npos || eq == 0)
				continue;
			const std::string k = TrimWhitespace(line.substr(0, eq));
			const std::string v = TrimWhitespace(line.substr(eq + 1));
			if(k.empty())
				continue;
			auto &secMap = m_sections[currentSection];
			if(secMap.find(k) == secMap.end()){
				secMap[k] = v;
				++imported;
			}
		}
		return imported;
	}

	int ImportLegacyIniLocked(const std::string &path, const char *defaultSec,
	                          const char *sectionPrefix)
	{
		std::string raw;
		if(!ReadWholeTextFile(path, raw))
			return 0;
		return ParseIniLocked(raw, sectionPrefix, defaultSec);
	}

	int ImportCutsceneAnchorsLocked(const std::string &path)
	{
		std::string raw;
		if(!ReadWholeTextFile(path, raw))
			return 0;
		int imported = 0;
		size_t pos = 0;
		while(pos < raw.size()){
			size_t nl = raw.find('\n', pos);
			if(nl == std::string::npos) nl = raw.size();
			std::string line = TrimWhitespace(raw.substr(pos, nl - pos));
			pos = (nl < raw.size()) ? nl + 1 : raw.size();
			if(line.empty() || line[0] == '#' || line[0] == ';')
				continue;
			char name[64] = {};
			int mode = 0;
			float x = 0.0f, y = 0.0f, z = 0.0f;
			if(std::sscanf(line.c_str(), "%63s %d %f %f %f", name, &mode, &x, &y, &z) == 5){
				char val[128];
				std::snprintf(val, sizeof(val), "%d %.4f %.4f %.4f", mode, x, y, z);
				auto &secMap = m_sections["CutsceneAnchors"];
				if(secMap.find(name) == secMap.end()){
					secMap[name] = val;
					++imported;
				}
			}
		}
		return imported;
	}

	int ImportKeyValueCfgLocked(const std::string &path, const char *sectionName)
	{
		std::string raw;
		if(!ReadWholeTextFile(path, raw))
			return 0;
		int imported = 0;
		size_t pos = 0;
		while(pos < raw.size()){
			size_t nl = raw.find('\n', pos);
			if(nl == std::string::npos) nl = raw.size();
			std::string line = TrimWhitespace(raw.substr(pos, nl - pos));
			pos = (nl < raw.size()) ? nl + 1 : raw.size();
			if(line.empty() || line[0] == '#' || line[0] == ';')
				continue;
			const size_t sep = line.find('=');
			std::string k, v;
			if(sep != std::string::npos){
				k = TrimWhitespace(line.substr(0, sep));
				v = TrimWhitespace(line.substr(sep + 1));
			}else{
				const size_t sp = line.find(' ');
				if(sp == std::string::npos) continue;
				k = TrimWhitespace(line.substr(0, sp));
				v = TrimWhitespace(line.substr(sp + 1));
			}
			if(k.empty()) continue;
			auto &secMap = m_sections[sectionName];
			if(secMap.find(k) == secMap.end()){
				secMap[k] = v;
				++imported;
			}
		}
		return imported;
	}

	bool SaveLocked()
	{
		if(m_storePath.empty())
			return false;
		std::string out;
		out.reserve(4096);
		out += "; Liberty City VR Unified Settings Store (auto-migrated, atomic writes)\n";
		for(const auto &secPair : m_sections){
			if(secPair.second.empty())
				continue;
			out += "\n[";
			out += secPair.first;
			out += "]\n";
			for(const auto &kv : secPair.second){
				out += kv.first;
				out += "=";
				out += kv.second;
				out += "\n";
			}
		}
		const bool ok = AtomicWriteTextFile(m_storePath, out);
		if(ok)
			m_dirty = false;
		return ok;
	}

	mutable std::mutex m_mutex;
	std::string m_configRoot;
	std::string m_storePath;
	std::map<std::string, std::map<std::string, std::string>> m_sections;
	std::vector<Observer> m_observers;
	uint64_t m_nextObserverId = 0;
	int m_batchDepth = 0;
	bool m_dirty = false;
	bool m_initialized = false;
};

inline Store &Global()
{
	static Store instance;
	return instance;
}

class BatchGuard {
public:
	explicit BatchGuard(Store &s = Global()) : m_store(s) { m_store.BeginBatch(); }
	~BatchGuard() { m_store.EndBatch(); }
private:
	Store &m_store;
};

} // namespace VrSettingsStore

#endif // LIBERTYVR_VR_SETTINGS_STORE_H

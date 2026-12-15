#pragma once
#ifndef LIBERTYVR_VR_MOD_LOADER_H
#define LIBERTYVR_VR_MOD_LOADER_H

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace VrModLoader {

struct ModPackage {
	std::string id;
	std::string name;
	std::string version;
	std::string rootDir;       // absolute path to mods/<folder>
	std::string saveTag;
	std::string overridesDir;  // relative to rootDir (default "files")
	bool enabled = true;
	int priority = 100;
	std::vector<std::string> images;
	std::vector<std::string> ideFiles;
	std::vector<std::string> iplFiles;
	std::vector<std::string> fxtFiles;
	std::vector<std::string> cleoDirs;
	std::vector<std::string> luaDirs;
};

// Rejects absolute paths, drive letters, and parent directory traversal ("..").
inline bool IsSafeRelativePath(const std::string &rel)
{
	if(rel.empty())
		return false;
	if(rel[0] == '/' || rel[0] == '\\')
		return false;
	if(rel.size() >= 2 && rel[1] == ':')
		return false;
	size_t i = 0;
	while(i < rel.size()){
		size_t sep = rel.find_first_of("/\\", i);
		if(sep == std::string::npos)
			sep = rel.size();
		const size_t len = sep - i;
		if(len == 2 && rel[i] == '.' && rel[i + 1] == '.')
			return false;
		i = (sep < rel.size()) ? sep + 1 : rel.size();
	}
	return true;
}

inline std::string NormalizeRelPath(const std::string &in)
{
	std::string s = in;
	for(char &c : s)
		if(c == '\\') c = '/';
	while(s.size() >= 2 && s[0] == '.' && s[1] == '/')
		s.erase(0, 2);
	while(!s.empty() && s.front() == '/')
		s.erase(s.begin());
	return s;
}

inline std::string LowerAscii(const std::string &in)
{
	std::string out = in;
	for(char &c : out)
		if(c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
	return out;
}

inline std::string UpperAscii(const std::string &in)
{
	std::string out = in;
	for(char &c : out)
		if(c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
	return out;
}

inline bool HasExtensionNoCase(const std::string &path, const char *ext)
{
	if(!ext) return false;
	const std::string lower = LowerAscii(path);
	const std::string e = LowerAscii(ext);
	return lower.size() >= e.size() &&
		lower.compare(lower.size() - e.size(), e.size(), e) == 0;
}

// Lightweight zero-dependency JSON parser for mods/<id>/mod.json manifests.
// Supports strings, booleans, integers, and flat string arrays; ignores unknown fields safely.
inline bool ParseModManifest(const std::string &jsonText, const std::string &fallbackId, ModPackage &out)
{
	out = ModPackage{};
	out.id = fallbackId;
	out.name = fallbackId;
	out.overridesDir = "files";

	size_t pos = 0;
	const size_t n = jsonText.size();

	auto skipWs = [&]() {
		while(pos < n && std::isspace(static_cast<unsigned char>(jsonText[pos])))
			++pos;
	};
	auto parseString = [&](std::string &dst) -> bool {
		skipWs();
		if(pos >= n || jsonText[pos] != '"')
			return false;
		++pos;
		dst.clear();
		while(pos < n){
			char c = jsonText[pos++];
			if(c == '"')
				return true;
			if(c == '\\'){
				if(pos >= n) return false;
				char esc = jsonText[pos++];
				switch(esc){
				case '"':  dst.push_back('"');  break;
				case '\\': dst.push_back('\\'); break;
				case '/':  dst.push_back('/');  break;
				case 'n':  dst.push_back('\n'); break;
				case 'r':  dst.push_back('\r'); break;
				case 't':  dst.push_back('\t'); break;
				default:   dst.push_back(esc);  break;
				}
			}else{
				dst.push_back(c);
			}
		}
		return false;
	};
	auto skipValue = [&](auto &&self, int depth) -> bool {
		if(depth > 16) return false;
		skipWs();
		if(pos >= n) return false;
		char c = jsonText[pos];
		if(c == '"'){
			std::string dummy;
			return parseString(dummy);
		}
		if(c == '{'){
			++pos;
			skipWs();
			if(pos < n && jsonText[pos] == '}'){ ++pos; return true; }
			while(pos < n){
				std::string k;
				if(!parseString(k)) return false;
				skipWs();
				if(pos >= n || jsonText[pos] != ':') return false;
				++pos;
				if(!self(self, depth + 1)) return false;
				skipWs();
				if(pos < n && jsonText[pos] == ','){ ++pos; continue; }
				if(pos < n && jsonText[pos] == '}'){ ++pos; return true; }
				return false;
			}
			return false;
		}
		if(c == '['){
			++pos;
			skipWs();
			if(pos < n && jsonText[pos] == ']'){ ++pos; return true; }
			while(pos < n){
				if(!self(self, depth + 1)) return false;
				skipWs();
				if(pos < n && jsonText[pos] == ','){ ++pos; continue; }
				if(pos < n && jsonText[pos] == ']'){ ++pos; return true; }
				return false;
			}
			return false;
		}
		while(pos < n && !std::isspace(static_cast<unsigned char>(jsonText[pos])) &&
		      jsonText[pos] != ',' && jsonText[pos] != '}' && jsonText[pos] != ']')
			++pos;
		return true;
	};
	auto parseStringArray = [&](std::vector<std::string> &dst) -> bool {
		skipWs();
		if(pos >= n || jsonText[pos] != '[') return false;
		++pos;
		skipWs();
		if(pos < n && jsonText[pos] == ']'){ ++pos; return true; }
		while(pos < n){
			std::string item;
			if(!parseString(item)) return false;
			item = NormalizeRelPath(item);
			if(IsSafeRelativePath(item))
				dst.push_back(item);
			skipWs();
			if(pos < n && jsonText[pos] == ','){ ++pos; continue; }
			if(pos < n && jsonText[pos] == ']'){ ++pos; return true; }
			return false;
		}
		return false;
	};

	skipWs();
	if(pos >= n || jsonText[pos] != '{')
		return false;
	++pos;
	skipWs();
	if(pos < n && jsonText[pos] == '}')
		return !out.id.empty();

	while(pos < n){
		std::string key;
		if(!parseString(key))
			return false;
		skipWs();
		if(pos >= n || jsonText[pos] != ':')
			return false;
		++pos;
		skipWs();

		if(key == "id" || key == "name" || key == "version" || key == "saveTag" || key == "overrides"){
			std::string val;
			if(!parseString(val)) return false;
			if(key == "id" && !val.empty()) out.id = val;
			else if(key == "name" && !val.empty()) out.name = val;
			else if(key == "version") out.version = val;
			else if(key == "saveTag") out.saveTag = val;
			else if(key == "overrides"){
				val = NormalizeRelPath(val);
				if(val.empty() || IsSafeRelativePath(val))
					out.overridesDir = val;
			}
		}else if(key == "enabled"){
			if(jsonText.compare(pos, 4, "true") == 0){ out.enabled = true; pos += 4; }
			else if(jsonText.compare(pos, 5, "false") == 0){ out.enabled = false; pos += 5; }
			else return false;
		}else if(key == "priority"){
			const size_t start = pos;
			if(pos < n && (jsonText[pos] == '-' || jsonText[pos] == '+')) ++pos;
			while(pos < n && std::isdigit(static_cast<unsigned char>(jsonText[pos]))) ++pos;
			if(pos == start) return false;
			out.priority = std::atoi(jsonText.substr(start, pos - start).c_str());
		}else if(key == "images"){
			if(!parseStringArray(out.images)) return false;
		}else if(key == "ide"){
			if(!parseStringArray(out.ideFiles)) return false;
		}else if(key == "ipl"){
			if(!parseStringArray(out.iplFiles)) return false;
		}else if(key == "fxt"){
			if(!parseStringArray(out.fxtFiles)) return false;
		}else if(key == "cleo"){
			if(!parseStringArray(out.cleoDirs)) return false;
		}else if(key == "lua" || key == "scripts"){
			if(!parseStringArray(out.luaDirs)) return false;
		}else{
			if(!skipValue(skipValue, 0))
				return false;
		}

		skipWs();
		if(pos < n && jsonText[pos] == ','){ ++pos; continue; }
		if(pos < n && jsonText[pos] == '}'){ ++pos; break; }
		return false;
	}
	return !out.id.empty();
}

// Parses GTA III / CLEO .fxt text lines ("KEY Value text here") into UTF-16 GXT storage.
inline void ParseFxtText(const std::string &raw, std::map<std::string, std::vector<uint16_t>> &out)
{
	size_t pos = 0;
	const size_t n = raw.size();
	while(pos < n){
		size_t nl = raw.find('\n', pos);
		if(nl == std::string::npos) nl = n;
		std::string line = raw.substr(pos, nl - pos);
		pos = (nl < n) ? nl + 1 : n;
		if(!line.empty() && line.back() == '\r')
			line.pop_back();
		size_t b = 0;
		while(b < line.size() && std::isspace(static_cast<unsigned char>(line[b]))) ++b;
		if(b >= line.size() || line[b] == '#' || line[b] == ';' ||
		   (b + 1 < line.size() && line[b] == '/' && line[b + 1] == '/'))
			continue;
		size_t sp = b;
		while(sp < line.size() && !std::isspace(static_cast<unsigned char>(line[sp]))) ++sp;
		if(sp == b || sp >= line.size())
			continue;
		const std::string key = UpperAscii(line.substr(b, sp - b));
		while(sp < line.size() && std::isspace(static_cast<unsigned char>(line[sp]))) ++sp;
		if(sp >= line.size())
			continue;
		std::vector<uint16_t> encoded;
		encoded.reserve(line.size() - sp + 1);
		for(size_t i = sp; i < line.size(); ++i)
			encoded.push_back(static_cast<uint8_t>(line[i]));
		encoded.push_back(0);
		out[key] = std::move(encoded);
	}
}

class Registry {
public:
	void Reset()
	{
		m_gameRoot.clear();
		m_mods.clear();
		m_fxtTable.clear();
		m_saveTag.clear();
		m_initialized = false;
	}

	bool Initialize(const std::string &gameRoot)
	{
		Reset();
		if(gameRoot.empty())
			return false;
		m_gameRoot = gameRoot;
		namespace fs = std::filesystem;
		std::error_code ec;

		// Optional mods/load_order.txt: top lines get highest priority overrides.
		std::map<std::string, int> loadOrderBoost;
		{
			const fs::path orderFile = fs::u8path(gameRoot) / "mods" / "load_order.txt";
			std::FILE *fp = std::fopen(orderFile.u8string().c_str(), "rb");
			if(fp){
				char line[256];
				int rank = 10000;
				while(std::fgets(line, sizeof(line), fp)){
					std::string id(line);
					while(!id.empty() && (id.back() == '\r' || id.back() == '\n' || id.back() == ' '))
						id.pop_back();
					size_t b = 0;
					while(b < id.size() && id[b] == ' ') ++b;
					id = id.substr(b);
					if(id.empty() || id[0] == '#' || id[0] == ';') continue;
					loadOrderBoost[LowerAscii(id)] = rank--;
				}
				std::fclose(fp);
			}
		}

		// Scan mods/*/mod.json
		const fs::path modsRoot = fs::u8path(gameRoot) / "mods";
		if(fs::exists(modsRoot, ec) && fs::is_directory(modsRoot, ec)){
			for(const auto &entry : fs::directory_iterator(modsRoot, ec)){
				if(!entry.is_directory(ec))
					continue;
				const fs::path manifestPath = entry.path() / "mod.json";
				if(!fs::exists(manifestPath, ec) || !fs::is_regular_file(manifestPath, ec))
					continue;
				std::FILE *fp = std::fopen(manifestPath.u8string().c_str(), "rb");
				if(!fp) continue;
				std::string raw;
				char buf[4096];
				while(true){
					const size_t got = std::fread(buf, 1, sizeof(buf), fp);
					if(got > 0) raw.append(buf, got);
					if(got < sizeof(buf)) break;
				}
				std::fclose(fp);

				ModPackage pkg;
				if(!ParseModManifest(raw, entry.path().filename().u8string(), pkg))
					continue;
				if(!pkg.enabled)
					continue;
				pkg.rootDir = entry.path().u8string();
				auto oit = loadOrderBoost.find(LowerAscii(pkg.id));
				if(oit != loadOrderBoost.end())
					pkg.priority = oit->second;
				m_mods.push_back(std::move(pkg));
			}
		}

		// Sort descending by priority, then ascending by id for deterministic order.
		std::sort(m_mods.begin(), m_mods.end(), [](const ModPackage &a, const ModPackage &b) {
			if(a.priority != b.priority)
				return a.priority > b.priority;
			return LowerAscii(a.id) < LowerAscii(b.id);
		});

		// Load FXT text entries: lowest priority first so highest priority wins.
		LoadDirectoryFxt(fs::u8path(gameRoot) / "CLEO" / "CLEO_TEXT");
		for(auto it = m_mods.rbegin(); it != m_mods.rend(); ++it){
			for(const std::string &fxtRel : it->fxtFiles){
				LoadFxtFile((fs::u8path(it->rootDir) / fs::u8path(fxtRel)).u8string());
			}
			for(const std::string &cleoRel : it->cleoDirs){
				LoadDirectoryFxt(fs::u8path(it->rootDir) / fs::u8path(cleoRel) / "CLEO_TEXT");
			}
		}

		// Compute deterministic per-mod save-profile tag.
		std::vector<std::string> tags;
		for(const auto &m : m_mods){
			if(!m.saveTag.empty())
				tags.push_back(LowerAscii(m.saveTag));
		}
		std::sort(tags.begin(), tags.end());
		tags.erase(std::unique(tags.begin(), tags.end()), tags.end());
		for(size_t i = 0; i < tags.size(); ++i){
			if(i > 0) m_saveTag += "+";
			m_saveTag += tags[i];
		}

		m_initialized = true;
		return true;
	}

	bool IsInitialized() const { return m_initialized; }
	const std::vector<ModPackage> &Mods() const { return m_mods; }
	const std::string &ActiveSaveTag() const { return m_saveTag; }

	bool ResolveLooseOverride(const char *relPath, char *outPath, size_t outSize) const
	{
		if(!m_initialized || !relPath || !outPath || outSize == 0 || m_mods.empty())
			return false;
		const std::string norm = NormalizeRelPath(relPath);
		if(!IsSafeRelativePath(norm))
			return false;

		namespace fs = std::filesystem;
		std::error_code ec;
		for(const auto &mod : m_mods){
			fs::path base = fs::u8path(mod.rootDir);
			if(!mod.overridesDir.empty())
				base /= fs::u8path(mod.overridesDir);
			const fs::path candidate = base / fs::u8path(norm);
			if(fs::exists(candidate, ec) && fs::is_regular_file(candidate, ec)){
				const std::string resolved = candidate.u8string();
				if(resolved.size() < outSize){
					std::memcpy(outPath, resolved.c_str(), resolved.size() + 1);
					return true;
				}
			}
			// Case-insensitive directory walk fallback (Linux/Android).
			std::string ciResolved;
			if(ResolveCaseInsensitiveUnder(base, norm, ciResolved) && ciResolved.size() < outSize){
				std::memcpy(outPath, ciResolved.c_str(), ciResolved.size() + 1);
				return true;
			}
		}
		return false;
	}

	void CollectImages(std::vector<std::string> &out) const
	{
		namespace fs = std::filesystem;
		std::error_code ec;
		// Lowest priority first so CdStream's reverse-layer scan lets higher-priority mods win.
		for(auto it = m_mods.rbegin(); it != m_mods.rend(); ++it){
			for(const std::string &rel : it->images){
				const fs::path p = fs::u8path(it->rootDir) / fs::u8path(rel);
				if(fs::exists(p, ec) && fs::is_regular_file(p, ec))
					out.push_back(p.u8string());
			}
		}
	}

	void CollectIdeFiles(std::vector<std::string> &out) const
	{
		CollectModPaths(out, [](const ModPackage &m) -> const std::vector<std::string>& { return m.ideFiles; });
	}

	void CollectIplFiles(std::vector<std::string> &out) const
	{
		CollectModPaths(out, [](const ModPackage &m) -> const std::vector<std::string>& { return m.iplFiles; });
	}

	void CollectCleoScripts(std::vector<std::string> &out) const
	{
		namespace fs = std::filesystem;
		if(!m_gameRoot.empty())
			ScanScriptsInDir(fs::u8path(m_gameRoot) / "CLEO", { ".cs", ".cm" }, out);
		for(const auto &m : m_mods){
			for(const std::string &rel : m.cleoDirs)
				ScanScriptsInDir(fs::u8path(m.rootDir) / fs::u8path(rel), { ".cs", ".cm" }, out);
		}
	}

	void CollectLuaScripts(std::vector<std::string> &out) const
	{
		namespace fs = std::filesystem;
		if(!m_gameRoot.empty())
			ScanScriptsInDir(fs::u8path(m_gameRoot) / "scripts", { ".lua" }, out);
		for(const auto &m : m_mods){
			for(const std::string &rel : m.luaDirs)
				ScanScriptsInDir(fs::u8path(m.rootDir) / fs::u8path(rel), { ".lua" }, out);
		}
	}

	bool IsModAssetPath(const char *path) const
	{
		if(!path || !path[0] || m_mods.empty())
			return false;
		const std::string norm = LowerAscii(NormalizeRelPath(path));
		for(const auto &m : m_mods){
			const std::string rootNorm = LowerAscii(NormalizeRelPath(m.rootDir));
			if(!rootNorm.empty() && norm.find(rootNorm) != std::string::npos)
				return true;
		}
		return false;
	}

	const uint16_t *LookupText(const char *key) const
	{
		if(!key || !key[0] || m_fxtTable.empty())
			return nullptr;
		auto it = m_fxtTable.find(UpperAscii(key));
		return it != m_fxtTable.end() && !it->second.empty() ? it->second.data() : nullptr;
	}

	void RegisterDynamicText(const std::string &key, const std::string &value)
	{
		if(key.empty()) return;
		std::vector<uint16_t> encoded;
		encoded.reserve(value.size() + 1);
		for(char c : value)
			encoded.push_back(static_cast<uint8_t>(c));
		encoded.push_back(0);
		m_fxtTable[UpperAscii(key)] = std::move(encoded);
	}

private:
	void LoadFxtFile(const std::string &path)
	{
		std::FILE *fp = std::fopen(path.c_str(), "rb");
		if(!fp) return;
		std::string raw;
		char buf[4096];
		while(true){
			const size_t n = std::fread(buf, 1, sizeof(buf), fp);
			if(n > 0) raw.append(buf, n);
			if(n < sizeof(buf)) break;
		}
		std::fclose(fp);
		ParseFxtText(raw, m_fxtTable);
	}

	void LoadDirectoryFxt(const std::filesystem::path &dir)
	{
		namespace fs = std::filesystem;
		std::error_code ec;
		if(!fs::exists(dir, ec) || !fs::is_directory(dir, ec))
			return;
		std::vector<std::string> files;
		for(const auto &e : fs::directory_iterator(dir, ec)){
			if(e.is_regular_file(ec) && HasExtensionNoCase(e.path().u8string(), ".fxt"))
				files.push_back(e.path().u8string());
		}
		std::sort(files.begin(), files.end());
		for(const auto &f : files)
			LoadFxtFile(f);
	}

	template<typename Fn>
	void CollectModPaths(std::vector<std::string> &out, Fn &&getter) const
	{
		namespace fs = std::filesystem;
		std::error_code ec;
		for(auto it = m_mods.rbegin(); it != m_mods.rend(); ++it){
			for(const std::string &rel : getter(*it)){
				const fs::path p = fs::u8path(it->rootDir) / fs::u8path(rel);
				if(fs::exists(p, ec) && fs::is_regular_file(p, ec))
					out.push_back(p.u8string());
			}
		}
	}

	static void ScanScriptsInDir(const std::filesystem::path &dir,
	                             const std::vector<const char *> &exts,
	                             std::vector<std::string> &out)
	{
		namespace fs = std::filesystem;
		std::error_code ec;
		if(!fs::exists(dir, ec) || !fs::is_directory(dir, ec))
			return;
		std::vector<std::string> found;
		for(const auto &e : fs::directory_iterator(dir, ec)){
			if(!e.is_regular_file(ec)) continue;
			const std::string p = e.path().u8string();
			for(const char *ext : exts){
				if(HasExtensionNoCase(p, ext)){
					found.push_back(p);
					break;
				}
			}
		}
		std::sort(found.begin(), found.end());
		for(auto &f : found)
			out.push_back(std::move(f));
	}

	static bool ResolveCaseInsensitiveUnder(const std::filesystem::path &root,
	                                        const std::string &rel,
	                                        std::string &out)
	{
		namespace fs = std::filesystem;
		std::error_code ec;
		if(!fs::exists(root, ec) || !fs::is_directory(root, ec))
			return false;
		fs::path cur = root;
		size_t pos = 0;
		while(pos < rel.size()){
			size_t sep = rel.find('/', pos);
			if(sep == std::string::npos) sep = rel.size();
			const std::string seg = LowerAscii(rel.substr(pos, sep - pos));
			pos = (sep < rel.size()) ? sep + 1 : rel.size();
			if(seg.empty()) continue;
			bool matched = false;
			for(const auto &e : fs::directory_iterator(cur, ec)){
				if(LowerAscii(e.path().filename().u8string()) == seg){
					cur = e.path();
					matched = true;
					break;
				}
			}
			if(!matched)
				return false;
		}
		if(fs::is_regular_file(cur, ec)){
			out = cur.u8string();
			return true;
		}
		return false;
	}

	std::string m_gameRoot;
	std::vector<ModPackage> m_mods;
	std::map<std::string, std::vector<uint16_t>> m_fxtTable;
	std::string m_saveTag;
	bool m_initialized = false;
};

inline Registry &Global()
{
	static Registry instance;
	return instance;
}

} // namespace VrModLoader

#endif // LIBERTYVR_VR_MOD_LOADER_H

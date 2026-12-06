#pragma once

#include <cstdint>
#include <cstring>
#include <string>

namespace ReleaseUpdateCheck {

inline constexpr const char *kLatestReleaseUrl =
	"https://github.com/kornacious/liberty-city-vr/releases/latest";
inline constexpr const char *kDisplayReleaseUrl =
	"github.com/kornacious/liberty-city-vr/releases/latest";

struct SemVer {
	int major = 0;
	int minor = 0;
	int patch = 0;
	bool preRelease = false;
};

struct Snapshot {
	bool checked = false;
	bool updateAvailable = false;
	std::string installedVersion;
	std::string latestVersion;
};

inline bool ParseSemVer(const char *text, SemVer &out)
{
	if(text == nullptr)
		return false;
	while(*text == ' ' || *text == '\t')
		++text;
	if(*text == 'v' || *text == 'V')
		++text;
	if(*text < '0' || *text > '9')
		return false;

	int parts[3] = {0, 0, 0};
	for(int i = 0; i < 3; ++i){
		if(*text < '0' || *text > '9')
			return false;
		int value = 0;
		while(*text >= '0' && *text <= '9'){
			if(value > 100000)
				return false;
			value = value * 10 + (*text - '0');
			++text;
		}
		parts[i] = value;
		if(i < 2){
			if(*text != '.')
				return false;
			++text;
		}
	}

	bool pre = false;
	if(*text == '-'){
		pre = true;
		while(*text != '\0' && *text != ' ' && *text != '\t' && *text != '\r' && *text != '\n')
			++text;
	}else if(*text == '+'){
		while(*text != '\0' && *text != ' ' && *text != '\t' && *text != '\r' && *text != '\n')
			++text;
	}
	while(*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n')
		++text;
	if(*text != '\0')
		return false;

	out.major = parts[0];
	out.minor = parts[1];
	out.patch = parts[2];
	out.preRelease = pre;
	return true;
}

inline int CompareSemVer(const SemVer &a, const SemVer &b)
{
	if(a.major != b.major) return a.major < b.major ? -1 : 1;
	if(a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
	if(a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
	if(a.preRelease != b.preRelease) return a.preRelease ? -1 : 1;
	return 0;
}

inline bool IsNewerVersion(const char *candidate, const char *installed)
{
	SemVer candVer, instVer;
	if(!ParseSemVer(candidate, candVer) || !ParseSemVer(installed, instVer))
		return false;
	return CompareSemVer(candVer, instVer) > 0;
}

inline std::string NormalizeVersionNumber(const char *text)
{
	if(text == nullptr)
		return {};
	while(*text == ' ' || *text == '\t')
		++text;
	if(*text == 'v' || *text == 'V')
		++text;
	std::string out(text);
	while(!out.empty() && (out.back() == ' ' || out.back() == '\t' || out.back() == '\r' || out.back() == '\n' || out.back() == '/'))
		out.pop_back();
	return out;
}

inline bool ParseReleaseTagFromLocation(const char *location, std::string &tagOut)
{
	tagOut.clear();
	if(location == nullptr || location[0] == '\0')
		return false;
	std::string value(location);
	while(!value.empty() && (value.back() == '\r' || value.back() == '\n' || value.back() == ' ' || value.back() == '\t'))
		value.pop_back();

	const std::string absPrefix = "https://github.com/kornacious/liberty-city-vr/releases/tag/";
	const std::string relPrefix = "/kornacious/liberty-city-vr/releases/tag/";
	std::string rawTag;
	if(value.rfind(absPrefix, 0) == 0)
		rawTag = value.substr(absPrefix.size());
	else if(value.rfind(relPrefix, 0) == 0)
		rawTag = value.substr(relPrefix.size());
	else
		return false;

	while(!rawTag.empty() && rawTag.back() == '/')
		rawTag.pop_back();
	if(rawTag.empty() || rawTag.find('/') != std::string::npos)
		return false;

	SemVer parsed;
	if(!ParseSemVer(rawTag.c_str(), parsed))
		return false;
	tagOut = NormalizeVersionNumber(rawTag.c_str());
	return !tagOut.empty();
}

inline bool IsCacheFresh(int64_t nowEpoch, int64_t lastCheckEpoch, int64_t ttlSeconds = 86400)
{
	if(lastCheckEpoch <= 0 || nowEpoch < lastCheckEpoch)
		return false;
	return (nowEpoch - lastCheckEpoch) < ttlSeconds;
}

void StartAsync(const char *installedVersion);
void GetSnapshot(Snapshot &out);

} // namespace ReleaseUpdateCheck

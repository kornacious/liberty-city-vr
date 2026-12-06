#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#endif

#include "ReleaseUpdateCheck.h"
#include "PlatformServices.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>

#if defined(__linux__) && !defined(__ANDROID__)
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#endif

#ifdef __ANDROID__
namespace platform {
std::string fetchLatestReleaseLocation(void);
}
#endif

namespace ReleaseUpdateCheck {

namespace {

std::mutex gMutex;
Snapshot gSnapshot;
std::atomic<bool> gStarted{false};
std::atomic<bool> gPendingCacheWrite{false};
int64_t gPendingCheckEpoch = 0;
std::string gPendingLatestVersion;

int64_t CurrentEpochSeconds()
{
	using namespace std::chrono;
	return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

std::string FetchLatestLocation()
{
#if !defined(LIBERTYVR_ENABLE_UPDATE_CHECK) || !LIBERTYVR_ENABLE_UPDATE_CHECK
	return {};
#elif defined(_WIN32)
	HINTERNET session = WinHttpOpen(L"LibertyCityVR/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
		WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
	if(!session)
		return {};
	HINTERNET connect = WinHttpConnect(session, L"github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
	if(!connect){
		WinHttpCloseHandle(session);
		return {};
	}
	HINTERNET request = WinHttpOpenRequest(connect, L"HEAD", L"/kornacious/liberty-city-vr/releases/latest",
		nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
	if(!request){
		WinHttpCloseHandle(connect);
		WinHttpCloseHandle(session);
		return {};
	}
	WinHttpSetTimeouts(request, 4000, 4000, 4000, 4000);
	DWORD disable = WINHTTP_DISABLE_REDIRECTS;
	WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &disable, sizeof(disable));

	std::string location;
	if(WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
	   WinHttpReceiveResponse(request, nullptr)){
		DWORD bytes = 0;
		WinHttpQueryHeaders(request, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &bytes, WINHTTP_NO_HEADER_INDEX);
		if(GetLastError() == ERROR_INSUFFICIENT_BUFFER && bytes > 0 && bytes <= 4096){
			std::wstring wide(bytes / sizeof(wchar_t), L'\0');
			if(WinHttpQueryHeaders(request, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, wide.data(), &bytes, WINHTTP_NO_HEADER_INDEX)){
				int utf8Len = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, nullptr, 0, nullptr, nullptr);
				if(utf8Len > 1){
					location.resize(utf8Len - 1);
					WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, location.data(), utf8Len, nullptr, nullptr);
				}
			}
		}
	}
	WinHttpCloseHandle(request);
	WinHttpCloseHandle(connect);
	WinHttpCloseHandle(session);
	return location;
#elif defined(__ANDROID__)
	return platform::fetchLatestReleaseLocation();
#elif defined(__linux__)
	int fds[2]{-1, -1};
	if(pipe(fds) != 0)
		return {};
	posix_spawn_file_actions_t actions;
	posix_spawn_file_actions_init(&actions);
	posix_spawn_file_actions_addclose(&actions, fds[0]);
	posix_spawn_file_actions_adddup2(&actions, fds[1], STDOUT_FILENO);
	posix_spawn_file_actions_addclose(&actions, fds[1]);
	const int devNull = open("/dev/null", O_WRONLY);
	if(devNull >= 0){
		posix_spawn_file_actions_adddup2(&actions, devNull, STDERR_FILENO);
		posix_spawn_file_actions_addclose(&actions, devNull);
	}
	char arg0[] = "curl";
	char arg1[] = "-sI";
	char arg2[] = "--max-time";
	char arg3[] = "4";
	char arg4[] = "--max-redirs";
	char arg5[] = "0";
	char arg6[] = "https://github.com/kornacious/liberty-city-vr/releases/latest";
	char *argv[] = {arg0, arg1, arg2, arg3, arg4, arg5, arg6, nullptr};
	pid_t pid = -1;
	const int rc = posix_spawnp(&pid, "curl", &actions, nullptr, argv, environ);
	posix_spawn_file_actions_destroy(&actions);
	if(devNull >= 0) close(devNull);
	close(fds[1]);
	if(rc != 0){
		close(fds[0]);
		return {};
	}
	std::string headers;
	char buf[512];
	ssize_t n = 0;
	while((n = read(fds[0], buf, sizeof(buf))) > 0 && headers.size() < 16384)
		headers.append(buf, static_cast<size_t>(n));
	close(fds[0]);
	int status = 0;
	waitpid(pid, &status, 0);

	size_t pos = 0;
	while(pos < headers.size()){
		size_t eol = headers.find('\n', pos);
		std::string line = headers.substr(pos, eol == std::string::npos ? std::string::npos : eol - pos);
		if(!line.empty() && line.back() == '\r')
			line.pop_back();
		if(line.size() > 9 && strncasecmp(line.c_str(), "location:", 9) == 0){
			size_t start = 9;
			while(start < line.size() && (line[start] == ' ' || line[start] == '\t'))
				++start;
			return line.substr(start);
		}
		if(eol == std::string::npos)
			break;
		pos = eol + 1;
	}
	return {};
#else
	return {};
#endif
}

} // namespace

void StartAsync(const char *installedVersion)
{
	if(gStarted.exchange(true))
		return;

	const std::string installed = NormalizeVersionNumber(installedVersion);
	{
		std::lock_guard<std::mutex> lock(gMutex);
		gSnapshot.installedVersion = installed;
	}

#if !defined(LIBERTYVR_ENABLE_UPDATE_CHECK) || !LIBERTYVR_ENABLE_UPDATE_CHECK
	std::lock_guard<std::mutex> lock(gMutex);
	gSnapshot.checked = true;
	gSnapshot.updateAvailable = false;
	return;
#else
	if(GetPrivateProfileIntA("VR", "CheckUpdates", 1, ".\\vr_settings.ini") == 0){
		std::lock_guard<std::mutex> lock(gMutex);
		gSnapshot.checked = true;
		gSnapshot.updateAvailable = false;
		return;
	}

	char epochBuf[32]{};
	char latestBuf[64]{};
	GetPrivateProfileStringA("VR", "UpdateLastCheckEpoch", "0", epochBuf, sizeof(epochBuf), ".\\vr_settings.ini");
	GetPrivateProfileStringA("VR", "UpdateLatestVersion", "", latestBuf, sizeof(latestBuf), ".\\vr_settings.ini");
	const int64_t lastEpoch = std::strtoll(epochBuf, nullptr, 10);
	const int64_t nowEpoch = CurrentEpochSeconds();
	const std::string cachedLatest = NormalizeVersionNumber(latestBuf);
	if(IsCacheFresh(nowEpoch, lastEpoch) && !cachedLatest.empty()){
		std::lock_guard<std::mutex> lock(gMutex);
		gSnapshot.checked = true;
		gSnapshot.latestVersion = cachedLatest;
		gSnapshot.updateAvailable = IsNewerVersion(cachedLatest.c_str(), installed.c_str());
		return;
	}

	std::thread([installed]() {
		const std::string location = FetchLatestLocation();
		std::string tag;
		if(!ParseReleaseTagFromLocation(location.c_str(), tag)){
			std::lock_guard<std::mutex> lock(gMutex);
			gSnapshot.checked = true;
			return;
		}
		const int64_t epoch = CurrentEpochSeconds();
		{
			std::lock_guard<std::mutex> lock(gMutex);
			gSnapshot.checked = true;
			gSnapshot.latestVersion = tag;
			gSnapshot.updateAvailable = IsNewerVersion(tag.c_str(), installed.c_str());
			gPendingCheckEpoch = epoch;
			gPendingLatestVersion = tag;
			gPendingCacheWrite.store(true, std::memory_order_release);
		}
	}).detach();
#endif
}

void GetSnapshot(Snapshot &out)
{
	if(gPendingCacheWrite.exchange(false, std::memory_order_acq_rel)){
		int64_t epoch = 0;
		std::string latest;
		{
			std::lock_guard<std::mutex> lock(gMutex);
			epoch = gPendingCheckEpoch;
			latest = gPendingLatestVersion;
		}
		if(epoch > 0 && !latest.empty()){
			char epochText[32];
			std::snprintf(epochText, sizeof(epochText), "%lld", static_cast<long long>(epoch));
			WritePrivateProfileStringA("VR", "UpdateLastCheckEpoch", epochText, ".\\vr_settings.ini");
			WritePrivateProfileStringA("VR", "UpdateLatestVersion", latest.c_str(), ".\\vr_settings.ini");
		}
	}
	std::lock_guard<std::mutex> lock(gMutex);
	out = gSnapshot;
}

} // namespace ReleaseUpdateCheck

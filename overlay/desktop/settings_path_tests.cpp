#define LIBERTYVR_PORTABLE_ENGINE 1
#define LIBERTYVR_DESKTOP 1

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <cstdint>
extern "C" {
int32_t GetPrivateProfileIntA(const char *, const char *, int32_t fallback, const char *) { return fallback; }
uint32_t GetPrivateProfileStringA(const char *, const char *, const char *, char *out, uint32_t size, const char *) {
    if (out && size) out[0] = '\0';
    return 0;
}
int32_t WritePrivateProfileStringA(const char *, const char *, const char *, const char *) { return 1; }
}
#endif

#include "PlatformServices.h"
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
std::string gDataRoot = "/mock/data";
std::string gUserRoot = "/mock/user";
std::string gConfigRoot = "/mock/user/configs";
}

namespace platform {
const char *storageRoot(void) { return gUserRoot.c_str(); }
const char *gameDataRoot(void) { return gDataRoot.c_str(); }
const char *configurationRoot(void) { return gConfigRoot.c_str(); }

char *resolveGamePath(char *buffer, size_t bufferSize, const char *relative) {
    std::string rel = relative ? relative : "";
    for (char &c : rel) if (c == '\\') c = '/';
    while (rel.rfind("./", 0) == 0) rel.erase(0, 2);
    std::string out = (rel == "re3.ini" || rel == "vr_settings.ini" || rel == "radio_board.ini" || rel == "vr_input_profiles.ini")
        ? (gConfigRoot + "/" + rel)
        : (gDataRoot + "/" + rel);
    if (out.size() + 1 > bufferSize) {
        if (bufferSize) *buffer = '\0';
        return buffer;
    }
    std::char_traits<char>::copy(buffer, out.c_str(), out.size() + 1);
    return buffer;
}
}

static void check(bool cond, const char *msg) {
    if (!cond) throw std::runtime_error(msg);
}

int main() {
    check(LcvrSettingsPath(".\\vr_settings.ini") == "/mock/user/configs/vr_settings.ini",
        "Relative backslash vr_settings.ini must resolve to configurationRoot");
    check(LcvrSettingsPath("./vr_settings.ini") == "/mock/user/configs/vr_settings.ini",
        "Relative forward-slash vr_settings.ini must resolve to configurationRoot");
    check(LcvrSettingsPath("vr_settings.ini") == "/mock/user/configs/vr_settings.ini",
        "Bare vr_settings.ini must resolve to configurationRoot");
    check(LcvrSettingsPath("/abs/path/vr_settings.ini") == "/abs/path/vr_settings.ini",
        "Absolute path must be preserved");
    char buf[256]{};
    platform::resolveGamePath(buf, sizeof(buf), "re3.ini");
    check(std::string(buf) == "/mock/user/configs/re3.ini", "re3.ini must resolve to configurationRoot");
    platform::resolveGamePath(buf, sizeof(buf), "data/main.scm");
    check(std::string(buf) == "/mock/data/data/main.scm", "Game assets must remain under gameDataRoot");
    WorldSession::viewer = true;
    check(LcvrSettingsPath(".\\vr_settings.ini") == "/mock/user/vr_settings.ini",
        "Viewer mode must resolve under storageRoot");
    WorldSession::viewer = false;
    std::cout << "Portable settings path routing passed\n";
    return 0;
}

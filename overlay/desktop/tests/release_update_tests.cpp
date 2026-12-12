#include "ReleaseUpdateCheck.h"
#include <iostream>
#include <stdexcept>
#include <string>

static void check(bool cond, const char *msg) {
    if (!cond) throw std::runtime_error(msg);
}

int main() {
    using namespace ReleaseUpdateCheck;
    SemVer v{};
    check(ParseSemVer("v0.9.10", v) && v.major == 0 && v.minor == 9 && v.patch == 10 && !v.preRelease, "parse v0.9.10");
    check(ParseSemVer("1.2.3-rc1", v) && v.major == 1 && v.minor == 2 && v.patch == 3 && v.preRelease, "parse prerelease");
    check(!ParseSemVer("0.9", v), "reject two-part version");
    check(!ParseSemVer("0.9.10.1", v), "reject four-part version");

    check(IsNewerVersion("v0.9.11", "0.9.10"), "patch bump is newer");
    check(IsNewerVersion("v1.0.0", "0.9.10"), "major bump is newer");
    check(IsNewerVersion("0.9.10", "0.9.10-rc1"), "stable beats prerelease");
    check(!IsNewerVersion("0.9.10", "0.9.10"), "equal version is not newer");
    check(!IsNewerVersion("0.9.9", "0.9.10"), "older version is not newer");
    check(!IsNewerVersion("0.9.10-rc1", "0.9.10"), "prerelease does not beat stable");

    std::string tag;
    check(ParseReleaseTagFromLocation("https://github.com/kornacious/liberty-city-vr/releases/tag/v0.9.11", tag) && tag == "0.9.11", "parse github redirect");
    check(ParseReleaseTagFromLocation("/kornacious/liberty-city-vr/releases/tag/v1.0.0", tag) && tag == "1.0.0", "parse relative github redirect");
    check(!ParseReleaseTagFromLocation("https://example.com/kornacious/liberty-city-vr/releases/tag/v1.0.0", tag), "reject foreign host");
    check(!ParseReleaseTagFromLocation("https://github.com/kornacious/liberty-city-vr/releases/latest", tag), "reject non-tag path");

    check(IsCacheFresh(1000, 500, 86400), "cache within TTL is fresh");
    check(!IsCacheFresh(90000, 500, 86400), "cache past TTL is stale");
    check(!IsCacheFresh(500, 0, 86400), "zero epoch is stale");

    std::cout << "Release update parser and cache checks passed\n";
    return 0;
}

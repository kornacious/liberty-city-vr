#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <direct.h>
#include <io.h>
#include <sys/stat.h>
#include <cerrno>
#include <ctime>

// MinGW-w64 provides POSIX dirent.h, unistd.h, strings.h, and clock_gettime,
// but still uses the single-argument Windows _mkdir and lacks lstat, fsync,
// and (under strict -std=c++17) gmtime_r.
inline int mkdir(const char *path, int) { return _mkdir(path); }
inline int fsync(int fd) { return _commit(fd); }
inline struct tm *gmtime_r(const time_t *time, struct tm *out) { return gmtime_s(out, time) == 0 ? out : nullptr; }
#ifndef lstat
inline int lstat(const char *path, struct stat *out) {
    DWORD attributes = GetFileAttributesA(path);
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        errno = EINVAL;
        return -1;
    }
    return stat(path, out);
}
#endif
#ifndef S_ISLNK
#define S_ISLNK(mode) false
#endif

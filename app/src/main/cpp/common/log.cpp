// SPDX-License-Identifier: GPL-3.0-or-later
#include "log.hpp"

#include <cstdarg>
#include <ctime>
#include <fcntl.h>
#include <mutex>
#include <unistd.h>

namespace fg {
namespace {
std::mutex gMtx;
int gFd = -1;
constexpr off_t kMaxBytes = 4 << 20; // the app rotates the file at every start; this caps one session
} // namespace

void logSetFile(const char* path) {
    std::lock_guard<std::mutex> lk(gMtx);
    if (gFd >= 0) close(gFd);
    gFd = path ? open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600) : -1;
}

void logWrite(int prio, const char* fmt, ...) {
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    __android_log_write(prio, "FrameGen", msg);

    std::lock_guard<std::mutex> lk(gMtx);
    if (gFd < 0 || lseek(gFd, 0, SEEK_END) > kMaxBytes) return;
    timespec ts{};
    clock_gettime(CLOCK_REALTIME, &ts);
    tm t{};
    localtime_r(&ts.tv_sec, &t);
    const char level = prio >= ANDROID_LOG_ERROR ? 'E' : prio == ANDROID_LOG_WARN ? 'W' : 'I';
    char line[1100];
    const int n = snprintf(line, sizeof(line), "%02d-%02d %02d:%02d:%02d.%03ld %c native: %s\n", t.tm_mon + 1, t.tm_mday,
                           t.tm_hour, t.tm_min, t.tm_sec, ts.tv_nsec / 1000000, level, msg);
    if (n > 0 && write(gFd, line, static_cast<size_t>(n < static_cast<int>(sizeof(line)) ? n : sizeof(line) - 1)) > 0)
        fdatasync(gFd); // the next line may never come: a GPU hang can take the whole device down
}
} // namespace fg

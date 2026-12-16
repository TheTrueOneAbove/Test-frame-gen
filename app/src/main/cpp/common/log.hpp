// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdio>

#ifdef __ANDROID__
#include <android/log.h>
namespace fg {
/// Also append every line to this file (synced per line, so it survives a device crash). nullptr: logcat only.
void logSetFile(const char* path);
void logWrite(int prio, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
} // namespace fg
#define FG_LOG(prio, ...) ::fg::logWrite(prio, __VA_ARGS__)
#define LOGI(...) FG_LOG(ANDROID_LOG_INFO, __VA_ARGS__)
#define LOGW(...) FG_LOG(ANDROID_LOG_WARN, __VA_ARGS__)
#define LOGE(...) FG_LOG(ANDROID_LOG_ERROR, __VA_ARGS__)
#else
#define LOGI(...) do { std::fprintf(stderr, "[I] " __VA_ARGS__); std::fputc('\n', stderr); } while (0)
#define LOGW(...) do { std::fprintf(stderr, "[W] " __VA_ARGS__); std::fputc('\n', stderr); } while (0)
#define LOGE(...) do { std::fprintf(stderr, "[E] " __VA_ARGS__); std::fputc('\n', stderr); } while (0)
#endif

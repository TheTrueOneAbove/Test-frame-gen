// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdio>

#ifdef __ANDROID__
#include <android/log.h>
#define FG_LOG(prio, ...) __android_log_print(prio, "FrameGen", __VA_ARGS__)
#define LOGI(...) FG_LOG(ANDROID_LOG_INFO, __VA_ARGS__)
#define LOGW(...) FG_LOG(ANDROID_LOG_WARN, __VA_ARGS__)
#define LOGE(...) FG_LOG(ANDROID_LOG_ERROR, __VA_ARGS__)
#else
#define LOGI(...) do { std::fprintf(stderr, "[I] " __VA_ARGS__); std::fputc('\n', stderr); } while (0)
#define LOGW(...) do { std::fprintf(stderr, "[W] " __VA_ARGS__); std::fputc('\n', stderr); } while (0)
#define LOGE(...) do { std::fprintf(stderr, "[E] " __VA_ARGS__); std::fputc('\n', stderr); } while (0)
#endif

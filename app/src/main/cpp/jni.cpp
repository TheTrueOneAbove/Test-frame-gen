// SPDX-License-Identifier: GPL-3.0-or-later
// JNI bridge for io.github.thetrueoneabove.framegen.NativeEngine
#include "engine/engine.hpp"
#include "common/log.hpp"

#include <lsfg-vk-backend/lsfgvk.hpp>

#include <android/native_window_jni.h>
#include <jni.h>

#include <algorithm>
#include <cstdio>
#include <mutex>
#include <string>

namespace {

std::mutex gErrMtx;
std::string gCreateError;

std::string str(JNIEnv* env, jstring s) {
    if (s == nullptr)
        return {};
    const char* c = env->GetStringUTFChars(s, nullptr);
    std::string out = c != nullptr ? c : "";
    if (c != nullptr)
        env->ReleaseStringUTFChars(s, c);
    return out;
}

fg::Engine* E(jlong h) {
    return reinterpret_cast<fg::Engine*>(h);
}

} // namespace

#define JNI_FN(ret, name) extern "C" JNIEXPORT ret JNICALL Java_io_github_thetrueoneabove_framegen_NativeEngine_##name

JNI_FN(jlong, nativeCreate)(JNIEnv* env, jclass, jstring filesDir, jstring cacheDir, jboolean lowPriority) {
    fg::logSetFile((str(env, filesDir) + "/log.txt").c_str()); // the same file AppLog writes; rotated at app start
    auto* engine = new fg::Engine(str(env, filesDir), str(env, cacheDir), lowPriority == JNI_TRUE);
    std::string err;
    bool ok = false;
    try {
        ok = engine->init(err);
    } catch (const std::exception& e) {
        err = e.what();
    } catch (...) {
        err = "unknown error";
    }
    if (!ok) {
        LOGE("engine init failed: %s", err.c_str());
        {
            std::lock_guard<std::mutex> lk(gErrMtx);
            gCreateError = err;
        }
        delete engine;
        return 0;
    }
    return reinterpret_cast<jlong>(engine);
}

JNI_FN(jstring, nativeLastCreateError)(JNIEnv* env, jclass) {
    std::lock_guard<std::mutex> lk(gErrMtx);
    return env->NewStringUTF(gCreateError.c_str());
}

JNI_FN(void, nativeDestroy)(JNIEnv*, jclass, jlong h) {
    delete E(h); // ~Engine never throws
}

JNI_FN(jobject, nativeCreateInput)(JNIEnv* env, jclass, jlong h, jint width, jint height) {
    std::string err;
    ANativeWindow* window = nullptr;
    try {
        window = E(h)->createInput(width, height, err);
    } catch (const std::exception& e) {
        err = e.what();
    } catch (...) {
        err = "unknown error";
    }
    if (window == nullptr) {
        LOGE("createInput failed: %s", err.c_str());
        return nullptr;
    }
    return ANativeWindow_toSurface(env, window);
}

JNI_FN(jboolean, nativeSetOutput)(JNIEnv* env, jclass, jlong h, jobject surface, jfloat frameRate) {
    ANativeWindow* window = surface != nullptr ? ANativeWindow_fromSurface(env, surface) : nullptr;
    std::string err;
    bool ok = false;
    try {
        ok = E(h)->setOutput(window, frameRate, err);
    } catch (const std::exception& e) {
        err = e.what();
    } catch (...) {
        err = "unknown error";
    }
    if (window != nullptr)
        ANativeWindow_release(window); // the presenter holds its own reference
    if (!ok)
        LOGE("setOutput failed: %s", err.c_str());
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNI_FN(void, nativeSetConfig)(JNIEnv*, jclass, jlong h, jint backend, jint multiplier,
                              jfloat lsfgFlowScale, jboolean lsfgPerformance, jboolean allowFp16,
                              jfloat builtinFlowScale, jboolean adaptive, jboolean preRotate,
                              jboolean vsyncAlign, jboolean bypass, jint processor,
                              jboolean protectGame, jint upscaler, jint aa, jfloat sharpness,
                              jboolean lsfgModel4, jfloat vibrance, jint zeroFgFlow) {
    fg::Config c{};
    c.backend = static_cast<fg::Backend>(backend);
    c.multiplier = multiplier;
    c.lsfgFlowScale = lsfgFlowScale;
    c.lsfgPerformance = lsfgPerformance == JNI_TRUE;
    c.lsfgModel4 = lsfgModel4 == JNI_TRUE;
    c.allowFp16 = allowFp16 == JNI_TRUE;
    c.builtinFlowScale = builtinFlowScale;
    c.zeroFgFlow = std::clamp<jint>(zeroFgFlow, 0, 3);
    c.adaptive = adaptive == JNI_TRUE;
    c.preRotate = preRotate == JNI_TRUE;
    c.vsyncAlign = vsyncAlign == JNI_TRUE;
    c.bypass = bypass == JNI_TRUE;
    c.processor = static_cast<fg::Processor>(std::clamp<jint>(processor, 0, 3));
    c.protectGame = protectGame == JNI_TRUE;
    c.upscaler = std::clamp<jint>(upscaler, 0, 4);
    c.aa = std::clamp<jint>(aa, 0, 2);
    c.sharpness = std::clamp(sharpness, 0.0F, 1.0F);
    c.vibrance = std::clamp(vibrance, 0.0F, 1.0F);
    E(h)->setConfig(c);
}

JNI_FN(void, nativeSetDisplayRefresh)(JNIEnv*, jclass, jlong h, jfloat hz) {
    E(h)->setDisplayRefresh(hz);
}

JNI_FN(void, nativeStart)(JNIEnv*, jclass, jlong h) {
    try {
        E(h)->start();
    } catch (const std::exception& e) {
        LOGE("start failed: %s", e.what());
    } catch (...) {
        LOGE("start failed");
    }
}

JNI_FN(void, nativeStop)(JNIEnv*, jclass, jlong h) {
    try {
        E(h)->stop();
    } catch (const std::exception& e) {
        LOGE("stop failed: %s", e.what());
    } catch (...) {
        LOGE("stop failed");
    }
}

JNI_FN(void, nativeGetStats)(JNIEnv* env, jclass, jlong h, jfloatArray out) {
    const fg::Stats s = E(h)->stats();
    const jfloat v[13] = {s.realFps, s.outputFps, s.processMs, static_cast<jfloat>(s.activeBackend),
                          static_cast<jfloat>(s.multiplier), static_cast<jfloat>(s.width),
                          static_cast<jfloat>(s.height), s.gpuMs, static_cast<jfloat>(s.protectLevel),
                          static_cast<jfloat>(s.upscaled), static_cast<jfloat>(s.lsfgPaused),
                          s.avgFps, s.low1Fps};
    const jsize n = std::min<jsize>(env->GetArrayLength(out), 13);
    env->SetFloatArrayRegion(out, 0, n, v);
}

JNI_FN(jstring, nativeGetStatus)(JNIEnv* env, jclass, jlong h) {
    return env->NewStringUTF(E(h)->status().c_str());
}

/// Extract the LSFG shaders from Lossless.dll into <filesDir>/lsfg_shaders.bin.
/// Returns null on success or an error message.
JNI_FN(jstring, nativeImportDll)(JNIEnv* env, jclass, jstring dllPath, jstring filesDir) {
    const std::string out = str(env, filesDir) + "/lsfg_shaders.bin";
    const std::string tmp = out + ".tmp";
    try {
        const auto resources = lsfgvk::backend::extractShaderResources(str(env, dllPath));
        lsfgvk::backend::saveResources(resources, tmp);
        if (std::rename(tmp.c_str(), out.c_str()) != 0)
            throw std::runtime_error("Unable to store extracted shaders");
        LOGI("Imported %zu LSFG shader resources", resources.size());
    } catch (const std::exception& e) {
        std::remove(tmp.c_str());
        return env->NewStringUTF(e.what());
    } catch (...) {
        std::remove(tmp.c_str());
        return env->NewStringUTF("Unable to read Lossless.dll");
    }
    return nullptr;
}

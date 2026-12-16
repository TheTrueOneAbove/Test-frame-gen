cmake_minimum_required(VERSION 3.22.1)
project(framegen LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

add_compile_options(-Wall -Wextra -Wno-missing-field-initializers -Wno-unused-parameter
                    -ffunction-sections -fdata-sections)

# lsfg-vk backend (GPL-3.0, ported; see lsfg/LICENSE.md). Runs the Lossless
# Scaling frame generation shaders read from the user's own Lossless.dll.
# DXVK's DXBC -> SPIR-V compiler (zlib license, see thirdparty/dxbc), used to
# translate the shaders of Lossless.dll builds that ship no SPIR-V.
add_subdirectory(thirdparty/dxbc ${CMAKE_BINARY_DIR}/dxbc EXCLUDE_FROM_ALL)
target_compile_options(dxbc PRIVATE -w)

file(GLOB LSFG_SOURCES CONFIGURE_DEPENDS
    lsfg/common/src/*.cpp
    lsfg/backend/src/*.cpp
    lsfg/backend/src/*/*.cpp)
add_library(lsfgvk STATIC ${LSFG_SOURCES})
target_include_directories(lsfgvk
    PUBLIC lsfg/common/include lsfg/backend/include
    PRIVATE lsfg/backend/src)
target_link_libraries(lsfgvk PRIVATE dxbc)

add_library(framegen SHARED
    jni.cpp
    common/log.cpp
    engine/capture.cpp
    engine/cpuframe.cpp
    engine/engine.cpp
    engine/gfx.cpp
    engine/gpu.cpp
    engine/interp.cpp
    engine/ghost.cpp
    engine/presenter.cpp
    engine/upscaler.cpp
    engine/vkctx.cpp
    engine/vsync.cpp)
target_compile_definitions(framegen PRIVATE VK_USE_PLATFORM_ANDROID_KHR=1)
target_compile_options(framegen PRIVATE -fvisibility=hidden)
# ZeroFG 1.3.0 (Apache-2.0 OR GPL-2.0-or-later, see thirdparty/zerofg/LICENSE):
# optional generator, needs a Vulkan 1.3 GPU. Prebuilt SPIR-V, NDK Vulkan headers.
set(ZEROFG_PREBUILT_SHADERS ON CACHE STRING "" FORCE)
set(ZEROFG_VULKAN_HEADERS_DIR ${CMAKE_SYSROOT}/usr/include CACHE PATH "" FORCE)
add_subdirectory(thirdparty/zerofg ${CMAKE_BINARY_DIR}/zerofg EXCLUDE_FROM_ALL)

target_link_libraries(framegen PRIVATE lsfgvk zerofg vulkan android log mediandk nativewindow)
target_link_options(framegen PRIVATE -Wl,--gc-sections -Wl,-z,max-page-size=16384)

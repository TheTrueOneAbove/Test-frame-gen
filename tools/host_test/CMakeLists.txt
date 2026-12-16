# Host (desktop Linux) tests for FrameGen's GPU code. Needs a Vulkan loader +
# ICD (Mesa lavapipe works) and Vulkan headers (VULKAN_INCLUDE).
cmake_minimum_required(VERSION 3.16)
project(framegen_host_test LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(VULKAN_INCLUDE "/usr/include" CACHE PATH "directory containing vulkan/vulkan.h")
find_library(VULKAN_LIB NAMES vulkan libvulkan.so.1 PATHS /lib/x86_64-linux-gnu /usr/lib/x86_64-linux-gnu)
if(NOT VULKAN_LIB)
    set(VULKAN_LIB /lib/x86_64-linux-gnu/libvulkan.so.1)
endif()
add_compile_options(-Wall -Wno-missing-field-initializers -Wno-unused-parameter)
include_directories(SYSTEM ${VULKAN_INCLUDE})

set(CPP ${CMAKE_CURRENT_SOURCE_DIR}/../../app/src/main/cpp)
add_subdirectory(${CPP}/thirdparty/dxbc ${CMAKE_BINARY_DIR}/dxbc EXCLUDE_FROM_ALL)
target_include_directories(dxbc SYSTEM PRIVATE ${VULKAN_INCLUDE})
file(GLOB LSFG_SOURCES ${CPP}/lsfg/common/src/*.cpp ${CPP}/lsfg/backend/src/*.cpp ${CPP}/lsfg/backend/src/*/*.cpp)
add_library(lsfgvk STATIC ${LSFG_SOURCES})
target_include_directories(lsfgvk PUBLIC ${CPP}/lsfg/common/include ${CPP}/lsfg/backend/include
    PRIVATE ${CPP}/lsfg/backend/src)
target_link_libraries(lsfgvk PRIVATE dxbc)

set(ENGINE ${CPP}/engine/vkctx.cpp ${CPP}/engine/gpu.cpp ${CPP}/engine/gfx.cpp ${CPP}/engine/interp.cpp
    ${CPP}/engine/upscaler.cpp ${CPP}/engine/ghost.cpp)
add_executable(interp_test main.cpp ${ENGINE})
target_link_libraries(interp_test ${VULKAN_LIB})
add_executable(lsfg_test lsfg_test.cpp ${ENGINE})
target_include_directories(lsfg_test PRIVATE ${CPP}/lsfg/backend/src)
target_link_libraries(lsfg_test lsfgvk dxbc ${VULKAN_LIB})

add_executable(game_test game_test.cpp ${ENGINE})
target_link_libraries(game_test ${VULKAN_LIB})
add_executable(fsr_test fsr_test.cpp ${ENGINE})
target_link_libraries(fsr_test ${VULKAN_LIB})

# CPU frame generator (no Vulkan needed)
add_executable(cpu_test cpu_test.cpp ${CPP}/engine/cpuframe.cpp)
find_package(Threads REQUIRED)
target_link_libraries(cpu_test Threads::Threads)

# ZeroFG backend (vendored; needs a Vulkan 1.3 driver with synchronization2)
set(ZEROFG_PREBUILT_SHADERS ON CACHE STRING "" FORCE)
set(ZEROFG_VULKAN_HEADERS_DIR ${VULKAN_INCLUDE} CACHE PATH "" FORCE)
add_subdirectory(${CPP}/thirdparty/zerofg ${CMAKE_BINARY_DIR}/zerofg EXCLUDE_FROM_ALL)
add_executable(zerofg_test zerofg_test.cpp ${ENGINE})
target_link_libraries(zerofg_test zerofg ${VULKAN_LIB})

# Ghost / Extrap backends (ghostframe port)
add_executable(ghost_test ghost_test.cpp ${ENGINE})
target_link_libraries(ghost_test ${VULKAN_LIB})

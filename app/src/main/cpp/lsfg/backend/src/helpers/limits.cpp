/* SPDX-License-Identifier: GPL-3.0-or-later */

#include "limits.hpp"

#include "lsfg-vk-common/vulkan/descriptor_pool.hpp"

#include <cstddef>
#include <cstdint>

using namespace lsfgvk;
using namespace lsfgvk::backend;

namespace {
    const lsvk::Limits BASE_LIMITS{
        .sets = 51,
        .uniform_buffers = 3,
        .samplers = 51,
        .sampled_images = 165,
        .storage_images = 172
    };
    const lsvk::Limits BASE_LIMITS_PERF{
        .sampled_images = 91,
        .storage_images = 102
    };
    const lsvk::Limits GEN_LIMITS{
        .sets = 93,
        .uniform_buffers = 54,
        .samplers = 147,
        .sampled_images = 567,
        .storage_images = 261
    };
    const lsvk::Limits GEN_LIMITS_PERF{
        .sampled_images = 339,
        .storage_images = 183
    };
}

lsvk::Limits backend::calculateDescriptorPoolLimits(size_t count, bool perf) {
    const auto m = static_cast<uint16_t>(count);

    lsvk::Limits a{BASE_LIMITS};
    lsvk::Limits b{GEN_LIMITS};
    if (perf) {
        a.sampled_images = BASE_LIMITS_PERF.sampled_images;
        b.sampled_images = GEN_LIMITS_PERF.sampled_images;
        a.storage_images = BASE_LIMITS_PERF.storage_images;
        b.storage_images = GEN_LIMITS_PERF.storage_images;
    }

    a.sets += b.sets * m;
    a.uniform_buffers += b.uniform_buffers * m;
    a.samplers += b.samplers * m;
    a.sampled_images += b.sampled_images * m;
    a.storage_images += b.storage_images * m;
    return a;
}

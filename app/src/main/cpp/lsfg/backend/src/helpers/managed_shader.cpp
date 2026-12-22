/* SPDX-License-Identifier: GPL-3.0-or-later */

#include "managed_shader.hpp"
#include "lsfg-vk-common/vulkan/buffer.hpp"
#include "lsfg-vk-common/vulkan/command_buffer.hpp"
#include "lsfg-vk-common/vulkan/descriptor_pool.hpp"
#include "lsfg-vk-common/vulkan/image.hpp"
#include "lsfg-vk-common/vulkan/sampler.hpp"
#include "lsfg-vk-common/vulkan/shader.hpp"
#include "lsfg-vk-common/vulkan/vulkan.hpp"

#include <cstddef>
#include <functional>
#include <utility>
#include <vector>

#include <vulkan/vulkan_core.h>

using namespace lsfgvk;
using namespace lsfgvk::backend;

ManagedShaderBuilder& ManagedShaderBuilder::sampled(const lsvk::Image& image) {
    this->sampledImages.push_back(std::ref(image));
    return *this;
}

ManagedShaderBuilder& ManagedShaderBuilder::sampleds(
        const std::vector<lsvk::Image>& images,
        size_t offset, size_t count) {
    if (count == 0 || offset + count > images.size())
        count = images.size() - offset;

    for (size_t i = 0; i < count; ++i)
        this->sampledImages.push_back(std::ref(images.at(offset + i)));
    return *this;
}


ManagedShaderBuilder& ManagedShaderBuilder::storage(const lsvk::Image& image) {
    this->storageImages.push_back(std::ref(image));
    return *this;
}

ManagedShaderBuilder& ManagedShaderBuilder::storages(
        const std::vector<lsvk::Image>& images,
        size_t offset, size_t count) {
    if (count == 0 || offset + count > images.size())
        count = images.size() - offset;

    for (size_t i = 0; i < count; ++i)
        this->storageImages.push_back(std::ref(images.at(offset + i)));
    return *this;
}

ManagedShaderBuilder& ManagedShaderBuilder::sampler(const lsvk::Sampler& sampler) {
    this->imageSamplers.push_back(std::ref(sampler));
    return *this;
}

ManagedShaderBuilder& ManagedShaderBuilder::samplers(
        const std::vector<lsvk::Sampler>& samplers) {
    for (const auto& sampler : samplers)
        this->imageSamplers.push_back(std::ref(sampler));
    return *this;
}

ManagedShaderBuilder& ManagedShaderBuilder::buffer(const lsvk::Buffer& buffer) {
    this->constantBuffers.push_back(std::ref(buffer));
    return *this;
}

ManagedShader ManagedShaderBuilder::build(const lsvk::Vulkan& vk,
        const lsvk::DescriptorPool& pool, const lsvk::Shader& shader) const {
    std::vector<lsvk::ImageAccess> images;
    images.reserve(this->storageImages.size() + this->sampledImages.size());
    for (const auto& img : this->sampledImages)
        images.push_back({ .image = img.get().handle(), .write = false });
    for (const auto& img : this->storageImages)
        images.push_back({ .image = img.get().handle(), .write = true });

    return {
        std::ref(shader),
        std::move(images),
        lsvk::DescriptorSet(vk, pool, shader,
            this->sampledImages,
            this->storageImages,
            this->imageSamplers,
            this->constantBuffers)
    };
}

void ManagedShader::dispatch(const lsvk::CommandBuffer& cmd, VkExtent2D extent) const {
    cmd.dispatch(this->shader, this->descriptorSet, this->images, extent.width, extent.height, 1);
}

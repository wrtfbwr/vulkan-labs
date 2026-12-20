#pragma once

#include "graphics_internal.hpp"

namespace graphics {

struct Buffer {
    VkBuffer handle = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE;
};

struct Texture {
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
};

void check(VkResult result, const char* operation);
Buffer createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, bool device_local = false);
Buffer createDeviceBuffer(const void* data, VkDeviceSize size, VkBufferUsageFlags usage);
Texture loadTexture(const char* path);
void destroyTexture(Texture& texture);
void writeBuffer(const Buffer& buffer, const void* data, VkDeviceSize size, VkDeviceSize offset = 0);
void destroyBuffer(Buffer& buffer);
VkShaderModule loadShader(const char* path);

}

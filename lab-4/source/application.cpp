#include "application.hpp"
#include "graphics.hpp"

#include <imgui.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/ext/matrix_clip_space.hpp>
#include <array>
#include <exception>
#include <stdexcept>
#include <cstddef>
#include <iostream>
#include <iterator>

namespace application {
namespace {

struct Vertex {
    glm::vec3 position;
    glm::vec3 normal{};
    glm::vec2 uv{};
};

struct alignas(16) GlobalUniforms {
    glm::mat4 mvp;
    glm::mat4 model;
    glm::mat4 light_mvp;
    glm::vec4 camera_position;
    glm::vec4 light_direction;
    glm::vec4 light_color;
    glm::vec4 ambient;
    glm::vec4 specular;
    glm::vec4 shadow;
};
static_assert(sizeof(Vertex) == 8 * sizeof(float));
static_assert(sizeof(GlobalUniforms) == 288);

graphics::Buffer vertex_buffer;
graphics::Buffer index_buffer;
graphics::Buffer uniform_buffer;
graphics::Texture texture;
graphics::Texture shadow_map;
constexpr uint32_t shadow_size = 1024;
constexpr VkFormat shadow_format = VK_FORMAT_D32_SFLOAT;
VkDeviceSize uniform_stride = 0;
bool shadow_initialized = false;
VkDescriptorSetLayout descriptor_set_layout = VK_NULL_HANDLE;
VkDescriptorPool descriptor_pool = VK_NULL_HANDLE;
VkDescriptorSet descriptor_set = VK_NULL_HANDLE;
VkShaderModule vertex_shader = VK_NULL_HANDLE;
VkShaderModule fragment_shader = VK_NULL_HANDLE;
VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
VkPipeline pipeline = VK_NULL_HANDLE;
VkPipeline shadow_pipeline = VK_NULL_HANDLE;
VkShaderModule shadow_shader = VK_NULL_HANDLE;

struct Controls {
    float position[3] = {0.0f, 0.0f, 0.0f};
    float rotation[3] = {25.0f, -35.0f, 0.0f};
    float scale[3] = {1.0f, 1.0f, 1.0f};
    float camera_position[3] = {3.0f, 2.5f, 5.0f};
    float camera_rotation[3] = {-22.0f, 31.0f, 0.0f};
    float fov = 60.0f;
    float ortho_size = 1.5f;
    bool perspective = true;
    float light_direction[3] = {0.8f, -1.0f, -0.7f};
    float light_color[3] = {1.0f, 1.0f, 1.0f};
    float light_intensity = 1.0f;
    float ambient_color[3] = {1.0f, 1.0f, 1.0f};
    float ambient_intensity = 0.25f;
    float specular_color[3] = {0.2f, 0.2f, 0.2f};
    float shininess = 32.0f;
    float shadow_area = 10.0f;
    float depth_bias = 0.003f;
};
Controls controls;

constexpr float a = 0.5f;
constexpr float b = a * 1.61803398875f;

Vertex vertices[] = {
    { {-a,  b, 0.0f} },
    { { a,  b, 0.0f} },
    { {-a, -b, 0.0f} },
    { { a, -b, 0.0f} },
    { {0.0f, -a,  b} },
    { {0.0f,  a,  b} },
    { {0.0f, -a, -b} },
    { {0.0f,  a, -b} },
    { { b, 0.0f, -a} },
    { { b, 0.0f,  a} },
    { {-b, 0.0f, -a} },
    { {-b, 0.0f,  a} },
};

const uint16_t indices[] = {
    0, 11, 5,
    0, 5, 1,
    0, 1, 7,
    0, 7, 10,
    0, 10, 11,
    1, 5, 9,
    5, 11, 4,
    11, 10, 2,
    10, 7, 6,
    7, 1, 8,
    3, 9, 4,
    3, 4, 2,
    3, 2, 6,
    3, 6, 8,
    3, 8, 9,
    4, 9, 5,
    2, 4, 11,
    6, 2, 10,
    8, 6, 7,
    9, 8, 1,
};

void createShadowMap() {
    const auto& context = graphics::internal::context;
    VkFormatProperties properties;
    vkGetPhysicalDeviceFormatProperties(context.physical_device, shadow_format, &properties);
    const VkFormatFeatureFlags required =
        VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    if ((properties.optimalTilingFeatures & required) != required)
        throw std::runtime_error("D32 shadow maps are not supported");
    const VkImageCreateInfo image = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = shadow_format,
        .extent = {shadow_size, shadow_size, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    const VmaAllocationCreateInfo memory = {
        .usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
        .requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
    };
    graphics::check(vmaCreateImage(context.allocator, &image, &memory,
                                  &shadow_map.image, &shadow_map.allocation, nullptr),
                    "Create shadow map");
    const VkImageViewCreateInfo view = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = shadow_map.image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = shadow_format,
        .subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1},
    };
    graphics::check(vkCreateImageView(context.device, &view, nullptr, &shadow_map.view),
                    "Create shadow map view");
    const VkSamplerCreateInfo sampler = {
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_NEAREST,
        .minFilter = VK_FILTER_NEAREST,
        .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER,
        .compareEnable = VK_TRUE,
        .compareOp = VK_COMPARE_OP_LESS,
        .borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE,
    };
    graphics::check(vkCreateSampler(context.device, &sampler, nullptr, &shadow_map.sampler),
                    "Create shadow sampler");
}

void createDescriptors() {
    const auto device = graphics::internal::context.device;
    const VkDescriptorSetLayoutBinding bindings[] = {
        {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
         .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
         .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 2, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
         .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
    };
    const VkDescriptorSetLayoutCreateInfo layout = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 3,
        .pBindings = bindings,
    };
    graphics::check(vkCreateDescriptorSetLayout(device, &layout, nullptr, &descriptor_set_layout),
          "Create descriptor set layout");
    const VkDescriptorPoolSize pool_sizes[] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2},
    };
    const VkDescriptorPoolCreateInfo pool = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 1,
        .poolSizeCount = 2,
        .pPoolSizes = pool_sizes,
    };
    graphics::check(vkCreateDescriptorPool(device, &pool, nullptr, &descriptor_pool),
          "Create descriptor pool");
    const VkDescriptorSetAllocateInfo allocation = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = descriptor_pool,
        .descriptorSetCount = 1,
        .pSetLayouts = &descriptor_set_layout,
    };
    graphics::check(vkAllocateDescriptorSets(device, &allocation, &descriptor_set),
          "Allocate descriptor set");
    const VkDescriptorBufferInfo buffer = {
        .buffer = uniform_buffer.handle,
        .offset = 0,
        .range = sizeof(GlobalUniforms),
    };
    const VkDescriptorImageInfo image = {
        .sampler = texture.sampler,
        .imageView = texture.view,
        .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
    };
    const VkDescriptorImageInfo shadow_image = {
        .sampler = shadow_map.sampler,
        .imageView = shadow_map.view,
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
    };
    const VkWriteDescriptorSet writes[] = {
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = descriptor_set,
         .dstBinding = 0, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
         .pBufferInfo = &buffer},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = descriptor_set,
         .dstBinding = 1, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
         .pImageInfo = &image},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = descriptor_set,
         .dstBinding = 2, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
         .pImageInfo = &shadow_image},
    };
    vkUpdateDescriptorSets(device, 3, writes, 0, nullptr);
}

void createPipeline() {
    auto& context = graphics::internal::context;
    const VkPipelineLayoutCreateInfo layout = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1,
        .pSetLayouts = &descriptor_set_layout,
    };
    graphics::check(vkCreatePipelineLayout(context.device, &layout, nullptr, &pipeline_layout),
          "Create pipeline layout");
    const VkPipelineShaderStageCreateInfo stages[] = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vertex_shader, .pName = "main"},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = fragment_shader, .pName = "main"},
    };
    const VkVertexInputBindingDescription binding = {
        .binding = 0,
        .stride = sizeof(Vertex),
        .inputRate = VK_VERTEX_INPUT_RATE_VERTEX,
    };
    const VkVertexInputAttributeDescription attributes[] = {
        {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT,
         .offset = offsetof(Vertex, position)},
        {.location = 1, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT,
         .offset = offsetof(Vertex, normal)},
        {.location = 2, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT,
         .offset = offsetof(Vertex, uv)},
    };
    const VkPipelineVertexInputStateCreateInfo vertex_input = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .vertexBindingDescriptionCount = 1,
        .pVertexBindingDescriptions = &binding,
        .vertexAttributeDescriptionCount = 3,
        .pVertexAttributeDescriptions = attributes,
    };
    const VkPipelineInputAssemblyStateCreateInfo assembly = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
    };
    const VkPipelineViewportStateCreateInfo viewport = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1,
        .scissorCount = 1,
    };
    const VkPipelineRasterizationStateCreateInfo rasterization = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode = VK_POLYGON_MODE_FILL,
        .cullMode = VK_CULL_MODE_NONE,
        .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
        .lineWidth = 1.0f,
    };
    const VkPipelineMultisampleStateCreateInfo multisampling = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
    };
    const VkPipelineDepthStencilStateCreateInfo depth = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable = VK_TRUE,
        .depthWriteEnable = VK_TRUE,
        .depthCompareOp = VK_COMPARE_OP_LESS,
    };
    const VkPipelineColorBlendAttachmentState attachment = {
        .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
    };
    const VkPipelineColorBlendStateCreateInfo blending = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = 1,
        .pAttachments = &attachment,
    };
    const VkDynamicState states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    const VkPipelineDynamicStateCreateInfo dynamic = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .dynamicStateCount = 2,
        .pDynamicStates = states,
    };
    const VkGraphicsPipelineCreateInfo info = {
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .stageCount = 2,
        .pStages = stages,
        .pVertexInputState = &vertex_input,
        .pInputAssemblyState = &assembly,
        .pViewportState = &viewport,
        .pRasterizationState = &rasterization,
        .pMultisampleState = &multisampling,
        .pDepthStencilState = &depth,
        .pColorBlendState = &blending,
        .pDynamicState = &dynamic,
        .layout = pipeline_layout,
        .renderPass = context.render_pass,
        .subpass = 0,
    };
    graphics::check(vkCreateGraphicsPipelines(context.device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline),
          "Create graphics pipeline");
    const VkPipelineShaderStageCreateInfo shadow_stage = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
        .stage = VK_SHADER_STAGE_VERTEX_BIT,
        .module = shadow_shader,
        .pName = "main",
    };
    const VkPipelineRenderingCreateInfo rendering = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
        .depthAttachmentFormat = shadow_format,
    };
    VkPipelineVertexInputStateCreateInfo shadow_input = vertex_input;
    shadow_input.vertexAttributeDescriptionCount = 1;
    const VkPipelineColorBlendStateCreateInfo shadow_blending = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
    };
    VkGraphicsPipelineCreateInfo shadow_info = info;
    shadow_info.pNext = &rendering;
    shadow_info.stageCount = 1;
    shadow_info.pStages = &shadow_stage;
    shadow_info.pVertexInputState = &shadow_input;
    shadow_info.pColorBlendState = &shadow_blending;
    shadow_info.renderPass = VK_NULL_HANDLE;
    graphics::check(vkCreateGraphicsPipelines(context.device, VK_NULL_HANDLE, 1,
                                            &shadow_info, nullptr, &shadow_pipeline),
                    "Create shadow pipeline");
}

void drawScene(VkCommandBuffer command) {
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(command, 0, 1, &vertex_buffer.handle, &offset);
    vkCmdBindIndexBuffer(command, index_buffer.handle, 0, VK_INDEX_TYPE_UINT16);
    for (uint32_t object = 0; object < 2; ++object) {
        const uint32_t dynamic_offset = static_cast<uint32_t>(object * uniform_stride);
        vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                pipeline_layout, 0, 1, &descriptor_set, 1, &dynamic_offset);
        vkCmdDrawIndexed(command, object == 0 ? static_cast<uint32_t>(std::size(indices)) : 6,
                         1, object == 0 ? 0 : static_cast<uint32_t>(std::size(indices)), 0, 0);
    }
}

void renderShadowMap(VkCommandBuffer command) {
    VkImageMemoryBarrier barrier = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = shadow_initialized ? VkAccessFlags{VK_ACCESS_SHADER_READ_BIT} : VkAccessFlags{0},
        .dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                         VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .oldLayout = shadow_initialized ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
                                        : VK_IMAGE_LAYOUT_UNDEFINED,
        .newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = shadow_map.image,
        .subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1},
    };
    const VkPipelineStageFlags depth_stages =
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    vkCmdPipelineBarrier(command, shadow_initialized ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
                                                    : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                         depth_stages, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    const VkRenderingAttachmentInfo attachment = {
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = shadow_map.view,
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = {.depthStencil = {1.0f, 0}},
    };
    const VkRenderingInfo rendering = {
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.extent = {shadow_size, shadow_size}},
        .layerCount = 1,
        .pDepthAttachment = &attachment,
    };
    vkCmdBeginRendering(command, &rendering);
    const VkViewport viewport = {
        .width = static_cast<float>(shadow_size),
        .height = static_cast<float>(shadow_size),
        .minDepth = 0.0f,
        .maxDepth = 1.0f,
    };
    const VkRect2D scissor = {.extent = {shadow_size, shadow_size}};
    vkCmdSetViewport(command, 0, 1, &viewport);
    vkCmdSetScissor(command, 0, 1, &scissor);
    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_pipeline);
    drawScene(command);
    vkCmdEndRendering(command);
    barrier.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier(command, depth_stages, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &barrier);
    shadow_initialized = true;
}

}

bool initialize() {
    try {
        for (size_t i = 0; i < std::size(indices); i += 3) {
            auto& v0 = vertices[indices[i]];
            auto& v1 = vertices[indices[i + 1]];
            auto& v2 = vertices[indices[i + 2]];
            const glm::vec3 normal = glm::cross(v1.position - v0.position,
                                               v2.position - v0.position);
            v0.normal += normal;
            v1.normal += normal;
            v2.normal += normal;
        }
        for (auto& vertex : vertices)
            vertex.normal = glm::normalize(vertex.normal);
        std::array<Vertex, std::size(indices) + 4> textured_vertices;
        std::array<uint16_t, std::size(indices) + 6> texture_indices;
        const glm::vec2 uv[] = {{0.0f, 1.0f}, {1.0f, 1.0f}, {0.5f, 0.0f}};
        for (size_t i = 0; i < std::size(indices); ++i) {
            textured_vertices[i] = vertices[indices[i]];
            textured_vertices[i].uv = uv[i % 3];
            texture_indices[i] = static_cast<uint16_t>(i);
        }
        const Vertex floor[] = {
            {{-4.0f, -1.2f,  4.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}},
            {{ 4.0f, -1.2f,  4.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}},
            {{ 4.0f, -1.2f, -4.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}},
            {{-4.0f, -1.2f, -4.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}},
        };
        for (size_t i = 0; i < std::size(floor); ++i)
            textured_vertices[std::size(indices) + i] = floor[i];
        const uint16_t floor_indices[] = {60, 61, 62, 60, 62, 63};
        for (size_t i = 0; i < std::size(floor_indices); ++i)
            texture_indices[std::size(indices) + i] = floor_indices[i];
        vertex_buffer = graphics::createDeviceBuffer(textured_vertices.data(), sizeof(textured_vertices),
                                                      VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        index_buffer = graphics::createDeviceBuffer(texture_indices.data(), sizeof(texture_indices),
                                                     VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        VkPhysicalDeviceProperties properties;
        vkGetPhysicalDeviceProperties(graphics::internal::context.physical_device, &properties);
        const VkDeviceSize alignment = properties.limits.minUniformBufferOffsetAlignment;
        uniform_stride = (sizeof(GlobalUniforms) + alignment - 1) / alignment * alignment;
        uniform_buffer = graphics::createBuffer(2 * uniform_stride, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
        texture = graphics::loadTexture("textures/frog.png");
        createShadowMap();
        createDescriptors();
        shadow_shader = graphics::loadShader("shaders/shadow.vert.spv");
        vertex_shader = graphics::loadShader("shaders/icosahedron.vert.spv");
        fragment_shader = graphics::loadShader("shaders/icosahedron.frag.spv");
        createPipeline();
        return true;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        shutdown();
        return false;
    }
}

void shutdown() {
    auto& context = graphics::internal::context;

    vkQueueWaitIdle(context.graphics_queue);
    vkDestroyPipeline(context.device, shadow_pipeline, nullptr);
    vkDestroyShaderModule(context.device, shadow_shader, nullptr);
    vkDestroyPipeline(context.device, pipeline, nullptr);
    vkDestroyPipelineLayout(context.device, pipeline_layout, nullptr);
    vkDestroyShaderModule(context.device, vertex_shader, nullptr);
    vkDestroyShaderModule(context.device, fragment_shader, nullptr);
    vkDestroyDescriptorPool(context.device, descriptor_pool, nullptr);
    vkDestroyDescriptorSetLayout(context.device, descriptor_set_layout, nullptr);
    shadow_pipeline = VK_NULL_HANDLE;
    shadow_shader = VK_NULL_HANDLE;
    shadow_initialized = false;
    pipeline = VK_NULL_HANDLE;
    pipeline_layout = VK_NULL_HANDLE;
    vertex_shader = fragment_shader = VK_NULL_HANDLE;
    descriptor_pool = VK_NULL_HANDLE;
    descriptor_set_layout = VK_NULL_HANDLE;
    descriptor_set = VK_NULL_HANDLE;
    graphics::destroyTexture(shadow_map);
    graphics::destroyTexture(texture);
    graphics::destroyBuffer(uniform_buffer);
    graphics::destroyBuffer(index_buffer);
    graphics::destroyBuffer(vertex_buffer);
}

void update([[maybe_unused]] double time) {
    ImGui::SetNextWindowPos(ImVec2(12, 12), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(410, 680), ImGuiCond_FirstUseEver);
    ImGui::Begin("Lab 4 - Shadow Mapping");
    ImGui::TextUnformatted("Icosahedron and floor - directional shadow");
    ImGui::PushItemWidth(230.0f);
    ImGui::SeparatorText("Camera");
    ImGui::SliderFloat3("Camera position", controls.camera_position, -8.0f, 8.0f);
    ImGui::SliderFloat3("Camera rotation", controls.camera_rotation, -180.0f, 180.0f, "%.0f deg");
    ImGui::Checkbox("Perspective", &controls.perspective);
    if (controls.perspective)
        ImGui::SliderFloat("FOV", &controls.fov, 25.0f, 90.0f, "%.1f deg");
    else
        ImGui::SliderFloat("Half-height", &controls.ortho_size, 0.6f, 4.0f);
    ImGui::SeparatorText("Directional light");
    ImGui::SliderFloat3("Light direction", controls.light_direction, -1.0f, 1.0f);
    ImGui::ColorEdit3("Light color", controls.light_color);
    ImGui::SliderFloat("Light intensity", &controls.light_intensity, 0.0f, 5.0f);
    ImGui::SeparatorText("Shadow map");
    ImGui::SliderFloat("Shadow area", &controls.shadow_area, 2.0f, 16.0f, "%.1f");
    ImGui::SliderFloat("Depth bias", &controls.depth_bias, 0.0f, 0.02f, "%.4f");
    ImGui::SeparatorText("Ambient light");
    ImGui::ColorEdit3("Ambient color", controls.ambient_color);
    ImGui::SliderFloat("Ambient intensity", &controls.ambient_intensity, 0.0f, 1.0f);
    ImGui::SeparatorText("Material");
    ImGui::ColorEdit3("Specular color", controls.specular_color);
    ImGui::SliderFloat("Shininess", &controls.shininess, 1.0f, 128.0f, "%.0f");
    ImGui::SeparatorText("Model");
    ImGui::SliderFloat3("Position", controls.position, -1.5f, 1.5f);
    ImGui::SliderFloat3("Rotation", controls.rotation, -180.0f, 180.0f, "%.0f deg");
    ImGui::SliderFloat3("Scale", controls.scale, 0.1f, 2.0f);
    if (ImGui::Button("Reset")) controls = Controls{};
    ImGui::Text("%.1f FPS", ImGui::GetIO().Framerate);
    ImGui::PopItemWidth();
    ImGui::End();

    const auto extent = graphics::internal::context.swapchain_extent;
    if (extent.width == 0 || extent.height == 0) return;
    const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
    glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::make_vec3(controls.position));
    model = glm::rotate(model, glm::radians(controls.rotation[2]), glm::vec3(0, 0, 1));
    model = glm::rotate(model, glm::radians(controls.rotation[1]), glm::vec3(0, 1, 0));
    model = glm::rotate(model, glm::radians(controls.rotation[0]), glm::vec3(1, 0, 0));
    model = glm::scale(model, glm::make_vec3(controls.scale));
    glm::mat4 camera = glm::translate(glm::mat4(1.0f), glm::make_vec3(controls.camera_position));
    camera = glm::rotate(camera, glm::radians(controls.camera_rotation[2]), glm::vec3(0, 0, 1));
    camera = glm::rotate(camera, glm::radians(controls.camera_rotation[1]), glm::vec3(0, 1, 0));
    camera = glm::rotate(camera, glm::radians(controls.camera_rotation[0]), glm::vec3(1, 0, 0));
    const glm::mat4 view = glm::inverse(camera);
    const float half_height = controls.ortho_size;
    glm::mat4 projection = controls.perspective
        ? glm::perspectiveRH_ZO(glm::radians(controls.fov), aspect, 0.1f, 100.0f)
        : glm::orthoRH_ZO(-half_height * aspect, half_height * aspect,
                         -half_height, half_height, 0.1f, 100.0f);
    projection[1][1] *= -1.0f;
    glm::vec3 light_direction = glm::make_vec3(controls.light_direction);
    if (glm::dot(light_direction, light_direction) < 0.0001f)
        light_direction = glm::vec3(0.0f, -1.0f, 0.0f);
    light_direction = glm::normalize(light_direction);
    const glm::vec3 up = glm::abs(light_direction.y) > 0.99f
        ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
    const glm::mat4 light_view = glm::lookAtRH(-light_direction * 10.0f, glm::vec3(0), up);
    const float half_area = controls.shadow_area * 0.5f;
    glm::mat4 light_projection = glm::orthoRH_ZO(
        -half_area, half_area, -half_area, half_area, 0.1f, 25.0f);
    light_projection[1][1] *= -1.0f;
    const glm::mat4 models[] = {model, glm::mat4(1.0f)};
    for (uint32_t object = 0; object < std::size(models); ++object) {
        const GlobalUniforms uniforms = {
            projection * view * models[object],
            models[object],
            light_projection * light_view * models[object],
            glm::vec4(glm::make_vec3(controls.camera_position), 1.0f),
            glm::vec4(light_direction, 0.0f),
            glm::vec4(glm::make_vec3(controls.light_color), controls.light_intensity),
            glm::vec4(glm::make_vec3(controls.ambient_color), controls.ambient_intensity),
            glm::vec4(glm::make_vec3(controls.specular_color), controls.shininess),
            glm::vec4(controls.depth_bias, 0.0f, 0.0f, 0.0f),
        };
        graphics::writeBuffer(uniform_buffer, &uniforms, sizeof(uniforms),
                              object * uniform_stride);
    }
}

void render(const graphics::internal::FrameData& fd) {
    auto& context = graphics::internal::context;
    graphics::check(vkResetCommandBuffer(fd.command_buffer, 0), "Reset application command buffer");
    const VkCommandBufferBeginInfo begin = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    graphics::check(vkBeginCommandBuffer(fd.command_buffer, &begin), "Begin application command buffer");
    renderShadowMap(fd.command_buffer);
    const VkClearValue clear[] = {
        {.color = {{0.08f, 0.08f, 0.10f, 1.0f}}},
        {.depthStencil = {1.0f, 0}},
    };
    const VkRenderPassBeginInfo pass = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .renderPass = context.render_pass,
        .framebuffer = fd.framebuffer,
        .renderArea = {.extent = context.swapchain_extent},
        .clearValueCount = 2,
        .pClearValues = clear,
    };
    vkCmdBeginRenderPass(fd.command_buffer, &pass, VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport viewport = {
        .width = static_cast<float>(context.swapchain_extent.width),
        .height = static_cast<float>(context.swapchain_extent.height),
        .minDepth = 0.0f,
        .maxDepth = 1.0f,
    };
    const VkRect2D scissor = {.extent = context.swapchain_extent};
    vkCmdSetViewport(fd.command_buffer, 0, 1, &viewport);
    vkCmdSetScissor(fd.command_buffer, 0, 1, &scissor);
    vkCmdBindPipeline(fd.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    drawScene(fd.command_buffer);
    vkCmdEndRenderPass(fd.command_buffer);
    graphics::check(vkEndCommandBuffer(fd.command_buffer), "End application command buffer");
}

}

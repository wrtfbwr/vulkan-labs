#include "application.hpp"
#include "graphics.hpp"

#include <imgui.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/ext/matrix_clip_space.hpp>
#include <array>
#include <exception>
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
    glm::vec4 camera_position;
    glm::vec4 light_direction;
    glm::vec4 light_color;
    glm::vec4 ambient;
    glm::vec4 specular;
};
static_assert(sizeof(Vertex) == 8 * sizeof(float));
static_assert(sizeof(GlobalUniforms) == 208);

graphics::Buffer vertex_buffer;
graphics::Buffer index_buffer;
graphics::Buffer uniform_buffer;
graphics::Texture texture;
VkDescriptorSetLayout descriptor_set_layout = VK_NULL_HANDLE;
VkDescriptorPool descriptor_pool = VK_NULL_HANDLE;
VkDescriptorSet descriptor_set = VK_NULL_HANDLE;
VkShaderModule vertex_shader = VK_NULL_HANDLE;
VkShaderModule fragment_shader = VK_NULL_HANDLE;
VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
VkPipeline pipeline = VK_NULL_HANDLE;

struct Controls {
    float position[3] = {0.0f, 0.0f, 0.0f};
    float rotation[3] = {25.0f, -35.0f, 0.0f};
    float scale[3] = {1.0f, 1.0f, 1.0f};
    float camera_position[3] = {0.0f, 0.0f, 3.5f};
    float camera_rotation[3] = {0.0f, 0.0f, 0.0f};
    float fov = 60.0f;
    float ortho_size = 1.5f;
    bool perspective = true;
    float light_direction[3] = {-0.5f, -1.0f, -0.7f};
    float light_color[3] = {1.0f, 1.0f, 1.0f};
    float light_intensity = 1.0f;
    float ambient_color[3] = {1.0f, 1.0f, 1.0f};
    float ambient_intensity = 0.25f;
    float specular_color[3] = {0.2f, 0.2f, 0.2f};
    float shininess = 32.0f;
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

void createDescriptors() {
    const auto device = graphics::internal::context.device;
    const VkDescriptorSetLayoutBinding bindings[] = {
        {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
         .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
         .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
    };
    const VkDescriptorSetLayoutCreateInfo layout = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 2,
        .pBindings = bindings,
    };
    graphics::check(vkCreateDescriptorSetLayout(device, &layout, nullptr, &descriptor_set_layout),
          "Create descriptor set layout");
    const VkDescriptorPoolSize pool_sizes[] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1},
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
    const VkWriteDescriptorSet writes[] = {
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = descriptor_set,
         .dstBinding = 0, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
         .pBufferInfo = &buffer},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = descriptor_set,
         .dstBinding = 1, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
         .pImageInfo = &image},
    };
    vkUpdateDescriptorSets(device, 2, writes, 0, nullptr);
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
        std::array<Vertex, std::size(indices)> textured_vertices;
        std::array<uint16_t, std::size(indices)> texture_indices;
        const glm::vec2 uv[] = {{0.0f, 1.0f}, {1.0f, 1.0f}, {0.5f, 0.0f}};
        for (size_t i = 0; i < std::size(indices); ++i) {
            textured_vertices[i] = vertices[indices[i]];
            textured_vertices[i].uv = uv[i % 3];
            texture_indices[i] = static_cast<uint16_t>(i);
        }
        vertex_buffer = graphics::createDeviceBuffer(textured_vertices.data(), sizeof(textured_vertices),
                                                      VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        index_buffer = graphics::createDeviceBuffer(texture_indices.data(), sizeof(texture_indices),
                                                     VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        VkPhysicalDeviceProperties properties;
        vkGetPhysicalDeviceProperties(graphics::internal::context.physical_device, &properties);
        const VkDeviceSize alignment = properties.limits.minUniformBufferOffsetAlignment;
        const VkDeviceSize stride = (sizeof(GlobalUniforms) + alignment - 1) / alignment * alignment;
        uniform_buffer = graphics::createBuffer(stride, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
        texture = graphics::loadTexture("textures/frog.png");
        createDescriptors();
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
    vkDestroyPipeline(context.device, pipeline, nullptr);
    vkDestroyPipelineLayout(context.device, pipeline_layout, nullptr);
    vkDestroyShaderModule(context.device, vertex_shader, nullptr);
    vkDestroyShaderModule(context.device, fragment_shader, nullptr);
    vkDestroyDescriptorPool(context.device, descriptor_pool, nullptr);
    vkDestroyDescriptorSetLayout(context.device, descriptor_set_layout, nullptr);
    pipeline = VK_NULL_HANDLE;
    pipeline_layout = VK_NULL_HANDLE;
    vertex_shader = fragment_shader = VK_NULL_HANDLE;
    descriptor_pool = VK_NULL_HANDLE;
    descriptor_set_layout = VK_NULL_HANDLE;
    descriptor_set = VK_NULL_HANDLE;
    graphics::destroyTexture(texture);
    graphics::destroyBuffer(uniform_buffer);
    graphics::destroyBuffer(index_buffer);
    graphics::destroyBuffer(vertex_buffer);
}

void update([[maybe_unused]] double time) {
    ImGui::SetNextWindowPos(ImVec2(12, 12), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(410, 0), ImGuiCond_FirstUseEver);
    ImGui::Begin("Lab 3 - Texture Mapping");
    ImGui::TextUnformatted("Regular icosahedron - frog texture");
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
    const GlobalUniforms uniforms = {
        projection * view * model,
        model,
        glm::vec4(glm::make_vec3(controls.camera_position), 1.0f),
        glm::vec4(glm::normalize(light_direction), 0.0f),
        glm::vec4(glm::make_vec3(controls.light_color), controls.light_intensity),
        glm::vec4(glm::make_vec3(controls.ambient_color), controls.ambient_intensity),
        glm::vec4(glm::make_vec3(controls.specular_color), controls.shininess),
    };
    graphics::writeBuffer(uniform_buffer, &uniforms, sizeof(uniforms));
}

void render(const graphics::internal::FrameData& fd) {
    auto& context = graphics::internal::context;
    graphics::check(vkResetCommandBuffer(fd.command_buffer, 0), "Reset application command buffer");
    const VkCommandBufferBeginInfo begin = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    graphics::check(vkBeginCommandBuffer(fd.command_buffer, &begin), "Begin application command buffer");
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
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(fd.command_buffer, 0, 1, &vertex_buffer.handle, &offset);
    vkCmdBindIndexBuffer(fd.command_buffer, index_buffer.handle, 0, VK_INDEX_TYPE_UINT16);
    const uint32_t dynamic_offset = 0;
    vkCmdBindDescriptorSets(fd.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            pipeline_layout, 0, 1, &descriptor_set, 1, &dynamic_offset);
    vkCmdDrawIndexed(fd.command_buffer, static_cast<uint32_t>(std::size(indices)), 1, 0, 0, 0);
    vkCmdEndRenderPass(fd.command_buffer);
    graphics::check(vkEndCommandBuffer(fd.command_buffer), "End application command buffer");
}

}

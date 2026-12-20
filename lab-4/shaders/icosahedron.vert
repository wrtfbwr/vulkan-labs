#version 450 core

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec2 in_uv;
layout(location = 0) out vec3 world_position;
layout(location = 1) out vec3 world_normal;
layout(location = 2) out vec2 uv;
layout(location = 3) out vec4 light_position;

layout(set = 0, binding = 0, std140) uniform GlobalUniforms {
    mat4 mvp;
    mat4 model;
    mat4 light_mvp;
    vec4 camera_position;
    vec4 light_direction;
    vec4 light_color;
    vec4 ambient;
    vec4 specular;
    vec4 shadow;
} globals;

void main() {
    uv = in_uv;
    light_position = globals.light_mvp * vec4(in_position, 1.0);
    gl_Position = globals.mvp * vec4(in_position, 1.0);
    world_position = vec3(globals.model * vec4(in_position, 1.0));
    world_normal = transpose(inverse(mat3(globals.model))) * in_normal;
}

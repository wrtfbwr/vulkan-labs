#version 450 core

layout(location = 0) in vec3 in_position;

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
    gl_Position = globals.light_mvp * vec4(in_position, 1.0);
}

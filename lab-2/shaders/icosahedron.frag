#version 450 core

layout(location = 0) in vec3 world_position;
layout(location = 1) in vec3 world_normal;
layout(location = 0) out vec4 out_color;

layout(set = 0, binding = 0, std140) uniform GlobalUniforms {
    mat4 mvp;
    mat4 model;
    vec4 camera_position;
    vec4 light_direction;
    vec4 light_color;
    vec4 ambient;
    vec4 albedo;
    vec4 specular;
} globals;

void main() {
    vec3 normal = normalize(world_normal);
    vec3 light = -globals.light_direction.xyz;
    vec3 view = normalize(globals.camera_position.xyz - world_position);
    vec3 halfway = normalize(light + view);
    float diffuse = max(dot(normal, light), 0.0);
    float specular = diffuse > 0.0
        ? pow(max(dot(normal, halfway), 0.0), globals.specular.w) : 0.0;
    vec3 ambient = globals.ambient.rgb * globals.ambient.w * globals.albedo.rgb;
    vec3 direct = globals.light_color.rgb * globals.light_color.w
        * (globals.albedo.rgb * diffuse + globals.specular.rgb * specular);
    out_color = vec4(ambient + direct, 1.0);
}

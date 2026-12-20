#version 450 core

layout(location = 0) in vec3 world_position;
layout(location = 1) in vec3 world_normal;
layout(location = 2) in vec2 uv;
layout(location = 3) in vec4 light_position;
layout(location = 0) out vec4 out_color;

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

layout(set = 0, binding = 1) uniform sampler2D albedo_texture;
layout(set = 0, binding = 2) uniform sampler2DShadow shadow_map;

void main() {
    vec3 albedo = texture(albedo_texture, uv).rgb;
    vec3 normal = normalize(world_normal);
    vec3 light = -globals.light_direction.xyz;
    vec3 view = normalize(globals.camera_position.xyz - world_position);
    vec3 halfway = normalize(light + view);
    float diffuse = max(dot(normal, light), 0.0);
    float specular = diffuse > 0.0
        ? pow(max(dot(normal, halfway), 0.0), globals.specular.w) : 0.0;
    vec3 ambient = globals.ambient.rgb * globals.ambient.w * albedo;
    vec3 shadow_coord = light_position.xyz / light_position.w;
    shadow_coord.xy = shadow_coord.xy * 0.5 + 0.5;
    float visibility = 1.0;
    if (all(greaterThanEqual(shadow_coord, vec3(0.0))) &&
        all(lessThanEqual(shadow_coord, vec3(1.0))))
        visibility = texture(shadow_map, vec3(shadow_coord.xy,
                                              shadow_coord.z - globals.shadow.x));
    vec3 direct = globals.light_color.rgb * globals.light_color.w
        * (albedo * diffuse + globals.specular.rgb * specular);
    out_color = vec4(ambient + visibility * direct, 1.0);
}

// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the game's shadow casters seen from a lamp in photo mode (vk_photo_shadow.cpp), one
// instance for each face of the cube around it.
#version 450
#extension GL_ARB_shader_viewport_layer_array : require

layout(location = 0) in vec3 position;

layout(push_constant) uniform Constants {
    vec4 to_lamp[3];  // vertex to (right, up, forward) of the camera's axes, from the lamp
    vec2 depth_param; // depth = x + y / distance along the face's axis
};

void main() {
    const vec4 vertex = vec4(position, 1.0);
    const vec3 d = vec3(dot(to_lamp[0], vertex), dot(to_lamp[1], vertex), dot(to_lamp[2], vertex));
    // Vulkan's cube faces: s, t and the axis.
    vec3 face;
    switch (gl_InstanceIndex) {
    case 0: face = vec3(-d.z, -d.y, d.x); break;
    case 1: face = vec3(d.z, -d.y, -d.x); break;
    case 2: face = vec3(d.x, d.z, d.y); break;
    case 3: face = vec3(d.x, -d.z, -d.y); break;
    case 4: face = vec3(d.x, -d.y, d.z); break;
    default: face = vec3(-d.x, -d.y, -d.z); break;
    }
    gl_Position = vec4(face.xy, depth_param.x * face.z + depth_param.y, face.z);
    gl_Layer = gl_InstanceIndex;
}

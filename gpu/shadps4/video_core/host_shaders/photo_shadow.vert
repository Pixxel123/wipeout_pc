// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the game's shadow casters seen from the lamps in photo mode (vk_photo_shadow.cpp). Each
// instance is a face of the cube around a lamp: six for the first lamp drawn, six for the next... After
// five of them comes a draw with the next five in `lamps`.
#version 450
#extension GL_ARB_shader_viewport_layer_array : require

layout(location = 0) in vec3 position;

const float Near = 0.05; // also in vk_photo_shadow.h

layout(push_constant) uniform Constants {
    vec4 to_world[3]; // vertex to the world's axes, from an origin near the lamps
    vec4 lamps[5];    // from the same origin; w: range
};

void main() {
    const vec4 vertex = vec4(position, 1.0);
    const vec4 lamp = lamps[gl_InstanceIndex / 6 % 5];
    const vec3 d = vec3(dot(to_world[0], vertex), dot(to_world[1], vertex),
                        dot(to_world[2], vertex)) - lamp.xyz;
    // Vulkan's cube faces: s, t and the axis.
    vec3 face;
    switch (gl_InstanceIndex % 6) {
    case 0: face = vec3(-d.z, -d.y, d.x); break;
    case 1: face = vec3(d.z, -d.y, -d.x); break;
    case 2: face = vec3(d.x, d.z, d.y); break;
    case 3: face = vec3(d.x, -d.z, -d.y); break;
    case 4: face = vec3(d.x, -d.y, d.z); break;
    default: face = vec3(-d.x, -d.y, -d.z); break;
    }
    // depth = far / (far - near) * (1 - near / distance along the face's axis)
    gl_Position = vec4(face.xy, lamp.w / (lamp.w - Near) * (face.z - Near), face.z);
    gl_Layer = gl_InstanceIndex;
}

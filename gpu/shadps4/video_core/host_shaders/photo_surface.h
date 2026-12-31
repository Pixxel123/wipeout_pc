// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: what photo_light.comp and photo_streak.comp both ask of a surface. They have
// material_tex, distance_img, size and ViewPosition(pixel).

// Along each axis the neighbour closer in depth: the other may lie on another surface.
vec3 Slope(ivec2 pixel, vec3 centre, ivec2 step_) {
    const vec3 next = ViewPosition(pixel + step_) - centre;
    const vec3 last = centre - ViewPosition(pixel - step_);
    return abs(next.z) < abs(last.z) ? next : last;
}

// The normal from the depth, towards the camera: right, up and forward.
vec3 DepthNormal(ivec2 pixel, vec3 centre) {
    // At the frame's edge both neighbours can be the pixel itself.
    const bvec2 low = lessThan(pixel, ivec2(1)), high = greaterThanEqual(pixel, size - 1);
    const vec3 dx = low.x ? ViewPosition(pixel + ivec2(1, 0)) - centre
                  : high.x ? centre - ViewPosition(pixel - ivec2(1, 0))
                           : Slope(pixel, centre, ivec2(1, 0));
    const vec3 dy = low.y ? ViewPosition(pixel + ivec2(0, 1)) - centre
                  : high.y ? centre - ViewPosition(pixel - ivec2(0, 1))
                           : Slope(pixel, centre, ivec2(0, 1));
    vec3 normal = cross(dx, dy);
    normal *= inversesqrt(max(dot(normal, normal), 1e-20));
    return dot(normal, centre) > 0.0 ? -normal : normal;
}

// The surface's normal in the world from its place on the square.
vec3 Unfold(vec2 square) {
    const vec2 p = square * 2.0 - 1.0;
    vec3 n = vec3(p, 1.0 - abs(p.x) - abs(p.y));
    const float below = max(-n.z, 0.0);
    n.xy += mix(vec2(below), vec2(-below), greaterThanEqual(n.xy, vec2(0.0)));
    return normalize(n);
}

// How much a hull bends here: 1 / the radius. 0 where its neighbours are no hull.
float Bend(ivec2 pixel, vec3 centre, vec3 normal) {
    float bend = 0.0; // less what the rounding of the normals can be
    for (int i = 0; i < 2; ++i) {
        const ivec2 beside = min(pixel + (i == 0 ? ivec2(4, 0) : ivec2(0, 4)), size - 1);
        const vec4 material = texelFetch(material_tex, beside, 0);
        const float apart = distance(ViewPosition(beside), centre);
        if (int(material.w * 3.0 + 0.5) == 3 && apart > 1e-4 && apart < 0.5) {
            bend = max(bend, max(distance(Unfold(material.xy), normal) - 0.004, 0.0) / apart);
        }
    }
    return bend;
}

// How far behind a mirror the picture of a light is that is `distance_` before it. A bent one has it closer.
float Behind(float distance_, float bend) {
    return distance_ / (1.0 + 2.0 * bend * distance_);
}

// The depth of field blurs a pixel by its distance. Gives it that of a light, 1 / `inverse`, where the
// light is most of what is seen: from half of it on, all of it.
void Refocus(ivec2 pixel, float inverse, float share) {
    vec4 far_ = imageLoad(distance_img, pixel);
    far_.x = 1.0 / mix(1.0 / max(far_.x, 0.001), inverse, smoothstep(0.0, 0.5, share));
    imageStore(distance_img, pixel, far_);
}

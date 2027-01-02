#version 450
// Smooth edges for the sun's shadows with ray tracing (hwrt_shadow_edges, runtime/vk_hwrt.c sunlight_apply), in place of
// hwrt_sunlight.frag, which can only add to the game's shadow map.
//
// A shadow map is a picture of the scene from the sun, and where one of its texels covers many pixels the edge of a shadow
// shows them as a staircase. The rays know no texels. But they reach a limited way, and only what was captured this frame
// casts in them, so they cannot simply replace the map: the shadow of a mountain would go. So the map still says where a
// shadow is, and the rays say what its edge looks like:
//   away from an edge of the map   the darker of the two counts, as in hwrt_sunlight.frag
//   at an edge both know           (about as much shadow within a few texels) the rays alone
//   at an edge only the map knows  the map, averaged over those texels: no steps, a softer edge
layout(binding = 0) uniform sampler2D u_rt;      // half-size signal after hwrt_bilat.comp: r = sun visibility
layout(binding = 1) uniform sampler2D u_depth;   // full-size linear depth, 0 at the near plane and 1 at the far plane
layout(binding = 2) uniform sampler2D u_map;     // copy of the lighting target: a = what the shadow maps let through

layout(std430, binding = 3) buffer Tiles { int w[]; } tiles;   // vk_hwrt.c tiles_bind

layout(push_constant) uniform SunEdgePC {
    vec4 half_;   // strength (0..1), half width - 1, half height - 1, texels across a cascade of the map
    vec4 full;    // far plane (m), full width - 1, full height - 1, near plane (m)
    vec4 proj;    // the projection's x and y scale, screen tiles per pixel of this target
    vec4 ends;    // where the cascades end, m from the camera
    vec4 tiles;   // how many tiles across and down, unused, unused
} pc;

layout(location = 0) out vec4 o_col;

// Word 100 is how far into the list this frame's tiles begin, the tiles themselves start at word 112
void tile_has_sun() {
    ivec2 n = ivec2(pc.tiles.xy), at = min(ivec2(gl_FragCoord.xy * pc.proj.zw), n - 1);
    int i = 112 + 4 * (tiles.w[100] + at.y * n.x + at.x) + 3;
    if (tiles.w[i] != 1) tiles.w[i] = 1;
}

const int TAPS = 24;
const float TEXELS = 2.5;   // reach around a pixel, in texels of the map: a step and its neighbours on either side

float dist_at(ivec2 full_px) {
    return texelFetch(u_depth, clamp(full_px, ivec2(0), ivec2(pc.full.yz)), 0).x * (pc.full.x - pc.full.w) + pc.full.w;
}

// Camera space, x right, y up, z back
vec3 place(vec2 full_px, float z) {
    vec2 ndc = (full_px + 0.5) / (pc.full.yz + 1.0) * 2.0 - 1.0;
    return vec3(ndc.x * z / pc.proj.x, -ndc.y * z / pc.proj.y, -z);
}
vec3 place_at(ivec2 full_px) { return place(vec2(full_px), dist_at(full_px)); }

// The step to the neighbour that is nearer in depth, so that at an edge the surface itself is measured
vec3 along(ivec2 px, vec3 here, ivec2 d) {
    vec3 a = here - place_at(px - d), b = place_at(px + d) - here;
    return abs(a.z) < abs(b.z) ? a : b;
}

void main() {
    ivec2 lim = ivec2(pc.half_.yz), hc = min(ivec2(gl_FragCoord.xy), lim), fc = min(hc * 2, ivec2(pc.full.yz));
    float map = texelFetch(u_map, hc, 0).a, ray = clamp(texelFetch(u_rt, hc, 0).r, 0.0, 1.0);
    o_col = vec4(0.0, 0.0, 0.0, map);
    if (texelFetch(u_depth, fc, 0).x >= 0.999) return;

    float z = dist_at(fc), end = z < pc.ends.x ? pc.ends.x : z < pc.ends.y ? pc.ends.y : z < pc.ends.z ? pc.ends.z : pc.ends.w;
    vec3 here = place(vec2(fc), z);
    vec3 n = cross(along(fc, here, ivec2(2, 0)), along(fc, here, ivec2(0, 2)));
    float len = length(n), pixel = 2.0 * z / (pc.proj.y * (pc.half_.z + 1.0));   // m a half-size pixel covers, facing us
    float reach = clamp(TEXELS * 2.2 * end / max(pc.half_.w, 1.0), 1.5 * pixel, 24.0 * pixel);
    float both = min(map, ray), result = both;
    if (len > 1e-9) {
        n /= len;
        vec3 t = normalize(abs(n.y) < 0.9 ? cross(vec3(0.0, 1.0, 0.0), n) : cross(vec3(1.0, 0.0, 0.0), n)), b = cross(n, t);
        float lo = map, hi = map, rlo = ray, rhi = ray, maps = map, rays = ray, count = 1.0;
        for (int i = 0; i < TAPS; i++) {
            float r = sqrt((float(i) + 0.5) / float(TAPS)) * reach, a = float(i) * 2.39996323;
            vec3 q = here + (t * cos(a) + b * sin(a)) * r;
            if (q.z > -pc.full.w) continue;
            vec2 ndc = vec2(q.x * pc.proj.x, -q.y * pc.proj.y) / -q.z;
            ivec2 h = ivec2((ndc * 0.5 + 0.5) * (pc.half_.yz + 1.0));
            if (any(lessThan(ndc, vec2(-1.0))) || any(greaterThan(h, lim))) continue;
            if (abs(dist_at(h * 2) + q.z) > 0.03 + 0.01 * z + 0.25 * r) continue;   // another surface
            float m = texelFetch(u_map, h, 0).a;
            lo = min(lo, m), hi = max(hi, m);
            float y = clamp(texelFetch(u_rt, h, 0).r, 0.0, 1.0);
            rlo = min(rlo, y), rhi = max(rhi, y);
            maps += m, rays += y, count += 1.0;
        }
        maps /= count, rays /= count;
        float edge = smoothstep(0.1, 0.4, hi - lo), known = 1.0 - smoothstep(0.15, 0.4, abs(maps - rays));
        // The map also holds the shadows of clouds, which the rays know nothing of. Where the rays see no edge the one in
        // the map stays, and under a cloud nothing gets lighter than the lightest place around it.
        known *= smoothstep(0.1, 0.4, rhi - rlo);
        result = mix(both, mix(min(maps, ray), min(ray, hi), known), edge);
    }
    o_col.a = mix(map, result, clamp(pc.half_.x, 0.0, 1.0));
    if (o_col.a > map + 0.002) tile_has_sun();
}

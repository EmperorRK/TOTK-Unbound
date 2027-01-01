#version 450
// Ray-traced shadows of the game's own lamps, second pass (runtime/vk_hwrt.c lamps_apply): takes the light that does not
// arrive (hwrt_lamps.comp) out of the game's ambient target, blended as target - output. What the lamps put into the
// target is known on its own (hwrt_added.comp), so ambient light, bounce light and everything else stay as they are.
// The one ray a lamp gets at each pixel is evened out with the 5x5 depth-aware Gaussian of hwrt_sunlight.frag.
layout(binding = 0) uniform sampler2D u_share;   // half size: rgb the share of the lamps' light that stays
layout(binding = 1) uniform sampler2D u_depth;   // full-size R32F linear depth
layout(binding = 2) uniform sampler2D u_added;   // half size: the lamps' light

layout(binding = 3) uniform sampler2D u_reflected;

layout(push_constant) uniform LampsPC {
    vec4 p;   // x: strength (0..1), y: unused, z, w: the last pixel of the half-size images
    vec4 q;   // x: far plane, y, z: the last pixel of the depth, w: near plane (m)
} pc;

layout(location = 0) out vec4 o_col;
layout(location = 1) out vec4 o_glints;

float lin_z(float d) { return d * (pc.q.x - pc.q.w) + pc.q.w; }

void main() {
    ivec2 hlim = ivec2(pc.p.zw), flim = ivec2(pc.q.yz), hc = min(ivec2(gl_FragCoord.xy), hlim);
    vec3 added = texelFetch(u_added, hc, 0).rgb;
    vec3 reflected = texelFetch(u_reflected, hc, 0).rgb;
    vec3 light = max(added, reflected);
    float d0 = texelFetch(u_depth, min(hc * 2, flim), 0).x;
    o_col = vec4(0.0);
    o_glints = vec4(0.0);
    if (max(light.r, max(light.g, light.b)) <= 0.0 || d0 <= 0.0 || d0 >= 0.999) return;
    float z0 = lin_z(d0), inv_dz = 1.0 / (z0 * 0.022 + 0.035);
    const float gw[3] = float[3](1.0, 0.6065, 0.1353);
    vec4 acc = vec4(0.0);
    float wsum = 0.0;
    for (int dy = -2; dy <= 2; dy++) {
        for (int dx = -2; dx <= 2; dx++) {
            ivec2 q = clamp(hc + ivec2(dx, dy), ivec2(0), hlim);
            float dq = texelFetch(u_depth, min(q * 2, flim), 0).x;
            float dz = (dq > 0.0 && dq < 0.999) ? abs(lin_z(dq) - z0) * inv_dz : 12.0;
            float w = gw[abs(dx)] * gw[abs(dy)] * exp(-dz * dz * 2.5);
            acc += texelFetch(u_share, q, 0) * w;
            wsum += w;
        }
    }
    vec4 share = wsum > 1e-4 ? clamp(acc / wsum, 0.0, 1.0) : vec4(1.0);
    o_col = vec4(added * (1.0 - share.rgb) * pc.p.x, 0.0);
    o_glints = vec4(reflected * (1.0 - share.a) * pc.p.x, 0.0);
}

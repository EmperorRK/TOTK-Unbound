#version 450
// Fog of war on the Purah Pad's map (runtime/vk_map_fog.c): shades the parts of the map the player has never been near.
// Drawn over the game's picture of the map tiles, blended by alpha, before the game puts icons and names on it.
layout(binding = 0) uniform sampler2D u_seen;   // 0 never near, 1 been there; row 0 is the north edge
layout(push_constant) uniform PC {
    vec4 place;   // xy: the world point (x, z) in the picture's middle, z: metres per pixel, w: how dark, 0..1
    vec4 size;    // xy: half the picture in pixels, zw: 1 / the size in metres of what u_seen covers
} pc;
layout(location = 0) out vec4 o_col;

// A cubic B-spline from four bilinear reads: up close one texel covers a tenth of the screen, and plain bilinear
// filtering would show the texels' corners in the edge of the fog.
float seen(vec2 uv) {
    vec2 size = vec2(textureSize(u_seen, 0));
    vec2 p = uv * size - 0.5, f = fract(p), f2 = f * f, f3 = f2 * f;
    p -= f;
    vec2 w0 = (1.0 - f) * (1.0 - f) * (1.0 - f) / 6.0, w1 = (3.0 * f3 - 6.0 * f2 + 4.0) / 6.0;
    vec2 w3 = f3 / 6.0, a = w0 + w1, b = 1.0 - a;
    vec2 lo = (p - 0.5 + w1 / a) / size, hi = (p + 1.5 + w3 / b) / size;
    return a.y * (a.x * texture(u_seen, vec2(lo.x, lo.y)).r + b.x * texture(u_seen, vec2(hi.x, lo.y)).r) +
           b.y * (a.x * texture(u_seen, vec2(lo.x, hi.y)).r + b.x * texture(u_seen, vec2(hi.x, hi.y)).r);
}

void main() {
    vec2 world = pc.place.xy + (gl_FragCoord.xy - pc.size.xy) * pc.place.z;   // down the screen is south, +z
    float dark = (1.0 - seen(world * pc.size.zw + 0.5)) * pc.place.w;
    o_col = vec4(0.0015, 0.0025, 0.0045, dark);   // linear light: nearly black, a little blue
}

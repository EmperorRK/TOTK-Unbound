#version 450
// The picture or color behind Link on our inventory screens (runtime/vk_inv_bg.c), over the tonemapped picture. The game
// draws Link, or the item in hand, as a scene of its own with its own depth over the frozen world: where nothing was drawn
// the depth is still the cleared one, and only there this shows.
layout(set = 0, binding = 0) uniform sampler2D depth;
layout(set = 0, binding = 1) uniform sampler2D picture;
layout(push_constant) uniform PC {
    vec4 page;   // the theme's background color, and how much of it lies over the world without a picture
    vec4 fit;    // the picture's share that covers the screen: scale, offset
    float fade;  // how far the picture goes into that color
    int has_picture, linear_out;
    float cleared;
} pc;
layout(location = 0) out vec4 color;

vec3 to_linear(vec3 c) { return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c)); }
float empty(ivec2 p) { return texelFetch(depth, p, 0).r == pc.cleared ? 1.0 : 0.0; }

void main() {
    ivec2 size = textureSize(depth, 0), p = ivec2(gl_FragCoord.xy);
    float open = empty(p);
    if (open == 0.0) {   // the outermost pixel of what stands in front takes some of the background, for a smooth edge
        float n = 0.0;
        for (int i = 0; i < 4; i++)
            n += empty(clamp(p + ivec2(i == 0 ? 1 : i == 1 ? -1 : 0, i == 2 ? 1 : i == 3 ? -1 : 0), ivec2(0), size - 1));
        open = n * 0.15;
    }
    vec3 c = pc.page.rgb;
    float share = pc.page.a;
    if (pc.has_picture != 0) {
        vec2 uv = gl_FragCoord.xy / vec2(size) * pc.fit.xy + pc.fit.zw;
        c = mix(textureLod(picture, uv, 0.0).rgb, c, pc.fade);
        share = 1.0;
    }
    if (open * share == 0.0) discard;
    color = vec4(pc.linear_out != 0 ? to_linear(c) : c, open * share);
}

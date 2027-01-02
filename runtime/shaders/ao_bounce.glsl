// The light an occluded surface keeps, by Jimenez et al. 2016: light bouncing between the walls of a crevice brightens it
// again, in the surface's own colour. vis: the share of its surroundings the surface sees.
vec3 multi_bounce_ao(float vis, vec3 albedo) {
    vec3 a =  2.0404 * albedo - 0.3324;
    vec3 b = -4.7951 * albedo + 0.6417;
    vec3 c =  2.7552 * albedo + 0.6903;
    float v = clamp(vis, 0.0, 1.0);
    return max(vec3(v), ((v * a + b) * v + c) * v);
}

// The surface colour the ray-traced occlusion reckons with (hwrt_denoise.comp); gtao_denoise.comp has to use the same
vec3 rtao_albedo(vec3 texel, bool have) { return have ? clamp(texel, vec3(0.05), vec3(0.95)) : vec3(0.35); }

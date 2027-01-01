#version 450
// HDR tonemap fragment shader for TotK (runtime/vk_hdr_shader.c vk_hdr_shader_swap puts it in place of the
// translated tonemap pass when TOTK_HDR=1).
//
// Inputs match the game's translated tonemap shader so vk_hdr_shader.c can remap bindings by name:
// - fp_t_tcb_8: bloom (clamped to 10000 as the game does)
// - fp_t_tcb_A: linear scene radiance
// - fp_c1.v[0]: tonemap weights, fp_c3.v[0]: saturation grade parameters
// - support_buffer.hdr: x = game white / HUD white, y = peak / game white, z = TOTK_HDR_HUE (0..1)
// - support_buffer.cg[4]: HDR colour grading parity (exposure, WB, contrast, gamma, sat/vib, OkLab chroma, hue, RGB, mono)
// - support_buffer.reno[4]: selectable RenoDX / PsychoV parameters (byte 1552..1615):
//     reno[0] = (tonemapper 0=Vanilla/1=RenoDX, exposure, highlights, shadows)
//     reno[1] = (contrast, saturation, highlight_sat_blow, flare)
//     reno[2] = (gamma 0/1/2, blowout 0..1, sdr_blend 0..0.6, vanilla_saturation 0..1)
//     reno[3] = (bloom 0..2, clamp_bt2020 0/1, 0, 0)
//
// The Vanilla path, the default:
// 1. Pre-tonemap exposure and white balance (when HDR colour grading is enabled).
// 2. Extend TotK's native 1 - e^-x tone curve along its C1 tangent above mid-grey (0.18) while also computing the
//    bounded SDR curve as a perceptual colour reference.
// 3. Transfer highlight hue and relative chroma from the SDR reference in OkLab space (scaled by TOTK_HDR_HUE),
//    preserving linear BT.709 luminance while preventing oversaturated highlights.
// 4. Apply TotK's native saturation grade inside a bounded [0, 1) rational compression envelope, then restore scale.
// 5. Apply post-grade HDR colour grading parity.
// 6. Roll highlights off smoothly to display peak per channel in linear ITU-R BT.2020 using a C1 hyperbolic shoulder
//    so extreme highlights desaturate naturally toward white, then return linear BT.709 scaled to game/HUD white.
//
// The RenoDX path (TOTK_HDR_TONEMAPPER=renodx) starts from the same curve, with a pivot of its own, takes hue and purity
// from the SDR picture in MacLeod-Boynton space, grades with PsychoV and rolls off per channel with Neutwo. Those three are
// from RenoDX (MIT, ShortFuse and Musa) by way of SavageWindRecomp (MIT): see THIRD_PARTY_NOTICES.md.
layout(location = 0) in vec4 uv;
layout(location = 0) out vec4 color;

layout(set = 0, binding = 0, std140) uniform SupportBuffer {
    vec4 pad[92];
    vec4 hdr;       // byte 1472 (support_block.c): game white / HUD white, peak / game white, hue correction
    vec4 cg[4];     // bytes 1488..1551: HDR colour grading parity; cg[3].y = OkLab chroma
    vec4 reno[4];   // bytes 1552..1615: RenoDX / PsychoV live parameters
} support_buffer;
layout(set = 0, binding = 1) uniform sampler2D fp_t_tcb_8;
layout(set = 0, binding = 2) uniform sampler2D fp_t_tcb_A;
layout(set = 0, binding = 3, std140) uniform C1 { vec4 v[4096]; } fp_c1;
layout(set = 0, binding = 4, std140) uniform C3 { vec4 v[4096]; } fp_c3;

const float DEFAULT_PIVOT = 0.18;
const vec3 BT709_LUMA = vec3(0.2126, 0.7152, 0.0722);
const vec3 BT601_LUMA = vec3(0.299, 0.587, 0.114);

// ITU-R BT.2087 linear Rec. 709 <-> Rec. 2020 conversion matrices (column-major).
const mat3 BT709_TO_BT2020 = mat3(
    vec3(0.6274040, 0.0690970, 0.0163916),
    vec3(0.3292820, 0.9195400, 0.0880132),
    vec3(0.0433136, 0.0113612, 0.8955950));
const mat3 BT2020_TO_BT709 = mat3(
    vec3(1.6604910, -0.1245505, -0.0181508),
    vec3(-0.5876411, 1.1328999, -0.1005789),
    vec3(-0.0728499, -0.0083494, 1.1187297));

float maxc(vec3 c) { return max(c.r, max(c.g, c.b)); }
float minc(vec3 c) { return min(c.r, min(c.g, c.b)); }

// ---- TotK SDR tone curve and C1 linear-shoulder HDR extension ----

float sdr_curve(float x) { return 1.0 - exp(-max(x, 0.0)); }

float hdr_curve_at(float x, float pivot) {
    float v = max(x, 0.0);
    if (v <= pivot) return 1.0 - exp(-v);
    float slope = exp(-pivot);
    return (1.0 - slope) + slope * (v - pivot);
}

vec3 totk_sdr_tonemap(vec3 x) {
    float lum = dot(x, BT601_LUMA);
    float lum_out = sdr_curve(lum);
    vec3 by_lum = lum > 1e-6 ? x * (lum_out / lum) : vec3(0.0);
    vec3 by_ch = vec3(sdr_curve(x.r), sdr_curve(x.g), sdr_curve(x.b));
    float w = clamp(lum_out, 0.0, 1.0);
    return mix(by_lum, by_ch, w * w);
}

vec3 totk_hdr_tonemap(vec3 x, float pivot) {
    float lum = dot(x, BT601_LUMA);
    float lum_out = hdr_curve_at(lum, pivot);
    vec3 by_lum = lum > 1e-6 ? x * (lum_out / lum) : vec3(0.0);
    vec3 by_ch = vec3(hdr_curve_at(x.r, pivot), hdr_curve_at(x.g, pivot), hdr_curve_at(x.b, pivot));
    float w = clamp(sdr_curve(lum), 0.0, 1.0);
    return mix(by_lum, by_ch, w * w);
}

vec3 saturation_grade(vec3 c, vec4 w, vec4 g, float van_sat) {
    float d = c.r * 0.6666667 + (c.g + c.b) * w.z - 1.0;
    float grade = (g.y * van_sat) * (1.0 - d * d) + g.x;
    float m = maxc(c);
    return vec3(m) + (c - vec3(m)) * grade;
}

// ---- OkLab (Björn Ottosson, https://bottosson.github.io/posts/oklab/, public domain) ----

float oklab_cbrt(float x) { return sign(x) * pow(abs(x), 1.0 / 3.0); }

vec3 lin_to_oklab(vec3 c) {
    float l = oklab_cbrt(0.4122214708 * c.r + 0.5363325363 * c.g + 0.0514459929 * c.b);
    float m = oklab_cbrt(0.2119034982 * c.r + 0.6806995451 * c.g + 0.1073969566 * c.b);
    float s = oklab_cbrt(0.0883024619 * c.r + 0.2817188376 * c.g + 0.6299787005 * c.b);
    return vec3(0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s,
                1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
                0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s);
}

vec3 oklab_to_lin(vec3 lab) {
    float l = lab.x + 0.3963377774 * lab.y + 0.2158037573 * lab.z;
    float m = lab.x - 0.1055613458 * lab.y - 0.0638541728 * lab.z;
    float s = lab.x - 0.0894841775 * lab.y - 1.2914855480 * lab.z;
    l = l * l * l; m = m * m * m; s = s * s * s;
    return vec3(4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s,
                -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
                -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s);
}

bool oklab_in_gamut(vec3 c, float top) {
    return all(greaterThanEqual(c, vec3(-1e-4))) && all(lessThanEqual(c, vec3(top * (1.0 + 1e-4))));
}

// Highlight hue and relative-chroma transfer in OkLab from the bounded SDR reference onto the extended HDR colour.
vec3 oklab_match_sdr_highlights(vec3 hdr_rgb, vec3 sdr_rgb, float strength) {
    if (strength <= 0.0) return hdr_rgb;
    vec3 hdr_pos = max(hdr_rgb, vec3(0.0));
    float hdr_lum = dot(hdr_pos, BT709_LUMA);
    if (hdr_lum <= 1e-6) return hdr_pos;

    vec3 lab_h = lin_to_oklab(hdr_pos);
    vec3 lab_s = lin_to_oklab(clamp(sdr_rgb, vec3(0.0), vec3(1.0)));
    float c_h = length(lab_h.yz);
    float c_s = length(lab_s.yz);
    if (c_h <= 1e-6) return hdr_pos;

    // Gate hue rotation smoothly near neutrals so greys never pick up noise angles.
    float hue_gate = smoothstep(0.015, 0.08, c_s);
    vec2 dir_h = lab_h.yz / c_h;
    vec2 dir_s = c_s > 1e-6 ? lab_s.yz / c_s : dir_h;
    float hue_w = clamp(strength, 0.0, 1.0) * hue_gate;
    vec2 dir_mix = mix(dir_h, dir_s, hue_w);
    float dir_len = length(dir_mix);
    vec2 dir_out = dir_len > 1e-5 ? dir_mix / dir_len : (hue_w >= 0.5 ? dir_s : dir_h);

    // Match the SDR highlight desaturation ratio in perceptual OkLab space without exceeding the HDR carrier chroma.
    float matched_c = lab_s.x > 1e-4 ? c_s * (lab_h.x / lab_s.x) : c_h;
    float target_c = mix(c_h, min(c_h, matched_c), clamp(strength, 0.0, 1.0) * 0.85);

    vec3 out_rgb = max(oklab_to_lin(vec3(lab_h.x, dir_out * target_c)), vec3(0.0));
    float out_lum = dot(out_rgb, BT709_LUMA);
    if (out_lum > 1e-6) out_rgb *= hdr_lum / out_lum;
    return out_rgb;
}

// The Chroma setting: scales the OkLab chroma of linear c by k, at the same lightness and hue, easing raised chroma
// into the [0, top] gamut along 1 - e^-x past 80% of the gamut edge found by bisection.
vec3 oklab_chroma(vec3 c, float k, float top) {
    vec3 lab = lin_to_oklab(c);
    float chroma = length(lab.yz);
    if (chroma < 1e-6) return c;
    vec2 hue = lab.yz / chroma;
    float want = chroma * k;
    if (k > 1.0) {
        if (!oklab_in_gamut(c, top) || !oklab_in_gamut(oklab_to_lin(vec3(lab.x, 0.0, 0.0)), top)) {
            want = chroma;
        } else {
            float hi = want * 1.5 + 1e-4;
            if (!oklab_in_gamut(oklab_to_lin(vec3(lab.x, hue * hi)), top)) {
                float lo = chroma;
                for (int i = 0; i < 16; i++) {
                    float mid = 0.5 * (lo + hi);
                    if (oklab_in_gamut(oklab_to_lin(vec3(lab.x, hue * mid)), top)) lo = mid; else hi = mid;
                }
                float knee = max(chroma, 0.8 * lo), room = lo - knee;
                if (want > knee) want = room > 1e-6 ? knee + room * (1.0 - exp(-(want - knee) / room)) : knee;
            }
        }
    }
    return oklab_to_lin(vec3(lab.x, hue * want));
}

// ---- Vanilla display peak roll-off in Rec. 2020 ----

// C1-continuous hyperbolic shoulder: identity on [0, knee], asymptotic to peak with unit slope at knee.
float hyperbolic_shoulder(float x, float knee, float peak) {
    if (x <= knee) return x;
    float head = max(peak - knee, 1e-4);
    float t = (x - knee) / head;
    return knee + head * (t / (1.0 + t));
}

vec3 display_rolloff_bt2020(vec3 c709, float peak) {
    vec3 c2020 = max(BT709_TO_BT2020 * c709, vec3(0.0));
    float knee = min(0.5 * peak, 1.0);
    c2020 = vec3(
        hyperbolic_shoulder(c2020.r, knee, peak),
        hyperbolic_shoulder(c2020.g, knee, peak),
        hyperbolic_shoulder(c2020.b, knee, peak));
    return max(BT2020_TO_BT709 * c2020, vec3(0.0));
}

// ---- RenoDX MacLeod-Boynton hue/purity transfer (MIT, RenoDX / SavageWindRecomp) ----

const mat3 MB_709_TO_XYZ = mat3(
    0.41239080, 0.21263901, 0.01933082,
    0.35758434, 0.71516868, 0.11919478,
    0.18048079, 0.07219232, 0.95053215);
const mat3 MB_XYZ_TO_709 = mat3(
     3.240969956887, -0.969243657972,  0.055630078074,
    -1.537383184825,  1.875967510611, -0.203976958694,
    -0.498610761712,  0.041555053406,  1.056971517940);
const mat3 MB_2020_TO_XYZ = mat3(
    0.63695805, 0.26270021, 0.00000000,
    0.14461690, 0.67799807, 0.02807269,
    0.16888098, 0.05930172, 1.06098506);
const mat3 MB_XYZ_TO_2020 = mat3(
     1.716651178394, -0.666684344427,  0.017639855295,
    -0.355670774379,  1.616481235365, -0.042770608486,
    -0.253366286469,  0.015768542332,  0.942103119340);
const mat3 MB_XYZ_TO_LMS = mat3(
     0.185082982238733, -0.134433056469973,  0.000789456671966863,
     0.584081279463687,  0.405752392775348, -0.000912281325916184,
    -0.0240722415044404, 0.0358252602217631, 0.0198490812339463);
const mat3 MB_LMS_TO_XYZ = mat3(
     2.628474773948,  0.876534283734, -0.064255925692,
    -3.761263499280,  1.200303808552,  0.204763599211,
     9.976357133974, -1.103378592865, 49.932664133489);
const vec3 MB_D65_XYZ = vec3(0.950455927, 1.0, 1.089057751);

vec2 mb_from_lms(vec3 lms) {
    float t = lms.x + lms.y;
    return t > 0.0 ? vec2(lms.x / t, lms.z / t) : vec2(0.0);
}
vec3 mb_lms_from_mb(vec2 mb, float t) { return vec3(mb.x * t, (1.0 - mb.x) * t, mb.y * t); }
vec2 mb_interval_lower0(float a, float b) {
    if (abs(a) < 1e-20) return b >= 0.0 ? vec2(-1e30, 1e30) : vec2(1.0, 0.0);
    float t0 = -b / a;
    return a > 0.0 ? vec2(t0, 1e30) : vec2(-1e30, t0);
}

vec3 mb_apply_bt2020(vec3 rgb2020, float purity01, out float purity_cur) {
    purity_cur = 0.0;
    vec3 lms = MB_XYZ_TO_LMS * (MB_2020_TO_XYZ * rgb2020);
    float t = lms.x + lms.y;
    if (t <= 1e-6) return max(rgb2020, 0.0);
    vec2 white = mb_from_lms(MB_XYZ_TO_LMS * MB_D65_XYZ);
    vec2 dir = mb_from_lms(lms) - white;
    if (dot(dir, dir) < 1e-14) return max(rgb2020, 0.0);
    vec3 lms_t0 = mb_lms_from_mb(white, t);
    vec3 rgb_t0 = MB_XYZ_TO_2020 * (MB_LMS_TO_XYZ * lms_t0);
    vec3 a = rgb2020 - rgb_t0;
    vec2 i0 = mb_interval_lower0(a.x, rgb_t0.x);
    vec2 i1 = mb_interval_lower0(a.y, rgb_t0.y);
    vec2 i2 = mb_interval_lower0(a.z, rgb_t0.z);
    float t_hi = min(1e30, min(i0.y, min(i1.y, i2.y)));
    float t_lo = max(0.0, max(i0.x, max(i1.x, i2.x)));
    if (t_hi < t_lo) return max(rgb2020, 0.0);
    float t_max = max(0.0, t_hi);
    purity_cur = t_max > 1e-6 ? clamp(1.0 / t_max, 0.0, 1.0) : 0.0;
    float t_final = clamp(purity01, 0.0, 1.0) * t_max;
    vec3 lms_final = mb_lms_from_mb(white + t_final * dir, t);
    return max(MB_XYZ_TO_2020 * (MB_LMS_TO_XYZ * lms_final), 0.0);
}

vec3 mb_transfer_hue_purity(vec3 target709, vec3 donor709, float hue_strength, float purity_strength) {
    if (hue_strength <= 0.0 && purity_strength <= 0.0) return target709;
    vec3 target2020 = MB_XYZ_TO_2020 * (MB_709_TO_XYZ * target709);
    vec3 donor2020 = MB_XYZ_TO_2020 * (MB_709_TO_XYZ * donor709);
    float tp = 0.0, dp = 0.0;
    mb_apply_bt2020(target2020, 1.0, tp);
    mb_apply_bt2020(donor2020, 1.0, dp);
    float purity = mix(tp, dp, clamp(purity_strength, 0.0, 1.0));
    vec3 lms_t = MB_XYZ_TO_LMS * (MB_2020_TO_XYZ * target2020);
    float target_t = lms_t.x + lms_t.y;
    if (target_t <= 1e-6) return target709;
    vec2 white = mb_from_lms(MB_XYZ_TO_LMS * MB_D65_XYZ);
    vec2 mt = mb_from_lms(lms_t) - white;
    vec3 lms_d = MB_XYZ_TO_LMS * (MB_2020_TO_XYZ * donor2020);
    vec2 md = mb_from_lms(lms_d) - white;
    float lt = length(mt), ld = length(md);
    vec2 tu = lt > 1e-14 ? mt / lt : vec2(0.0);
    vec2 ru = ld > 1e-14 ? md / ld : tu;
    if (lt <= 1e-14) tu = ru;
    vec2 bu = mix(tu, ru, clamp(hue_strength, 0.0, 1.0));
    float bl = length(bu);
    bu = bl > 1e-14 ? bu / bl : (hue_strength >= 0.5 ? ru : tu);
    float seed_len = max(lt > 1e-6 ? lt : ld, 1e-6);
    vec3 seed2020 = MB_XYZ_TO_2020 * (MB_LMS_TO_XYZ * mb_lms_from_mb(white + bu * seed_len, target_t));
    float unused = 0.0;
    vec3 out2020 = mb_apply_bt2020(seed2020, purity, unused);
    return MB_XYZ_TO_709 * (MB_2020_TO_XYZ * out2020);
}

// ---- RenoDX PsychoV test17 subset + per-channel Neutwo (MIT, RenoDX by ShortFuse, tonemapper by Musa) ----

const vec3 PSY_LMS_W = vec3(0.68990272, 0.34832189, 0.0371597069161);
const vec2 PSY_MB_WHITE_D65 = vec2(0.698328122404485, 0.020476134671360377);
const vec2 PSY_MB_WHITE_LMS1 = vec2(0.6645023758394631, 0.035791587444743776);
const vec3 PSY_MIDGRAY_LMS = vec3(0.19138026586745538, 0.1637524673255161, 0.10420845801917501);
const mat3 PSY_2020_TO_LMS = mat3(
    0.3926591886709, 0.0596120884653, 0.0098550488182,
    0.6120450440591, 0.7370746834952, 0.0003337481729,
    0.0585194665337, 0.1130491576257, 0.5687470808932);
const mat3 PSY_LMS_TO_2020 = mat3(
     2.9089213537037, -0.2275532729579, -0.0502712320124,
    -2.4155642448123,  1.5457966614145,  0.0409489516994,
     0.1808342947413, -0.2838427127195,  1.7552839121676);
const mat3 PSY_2020_TO_LMS_W = mat3(
    0.2708966422970, 0.0207641953211, 0.0003662107257,
    0.4222515406589, 0.2567392468262, 0.0000124019843,
    0.0403727391346, 0.0393774962471, 0.0211344748354);
const vec2 PSY_CIE_N[7] = vec2[7](
    vec2(-0.043889, -0.006807), vec2(-0.007821, -0.008564), vec2(-0.000604, -0.007942),
    vec2(0.0, -0.080835), vec2(0.953597, 0.307020), vec2(-0.060969, 0.019752), vec2(-0.106895, 0.004035));
const float PSY_CIE_D[7] = float[7](
    0.0065035249, 0.00104900495, 0.000207697044, 0.00165556648,
    0.252472349, 0.0241967351, 0.0199621232);

float psy_div(float a, float b, float fb) { return b == 0.0 ? fb : a / b; }
vec3 psy_mb_from_wl(vec3 wl) {
    float t = max(wl.x + wl.y, 0.0);
    float inv = psy_div(1.0, t, 0.0);
    return vec3(wl.x * inv, wl.z * inv, t);
}
vec3 psy_wl_from_mb(vec2 mb, float t) { return vec3(mb.x, 1.0 - mb.x, mb.y) * t; }
float psy_yf(vec3 lms) { return 0.68990272 * lms.x + 0.34832189 * lms.y; }
float psy_cross(vec2 a, vec2 b) { return a.x * b.y - a.y * b.x; }

bool psy_seg_hit(vec2 o, vec2 d, vec2 a, vec2 b, out float t_hit) {
    t_hit = 0.0;
    vec2 edge = b - a;
    float den = psy_cross(d, edge);
    if (abs(den) <= 1e-20) return false;
    vec2 ao = a - o;
    float t = psy_cross(ao, edge) / den;
    float u = psy_cross(ao, d) / den;
    if (t < 0.0 || u < 0.0 || u > 1.0) return false;
    t_hit = t;
    return true;
}

float psy_ray_exit_d(vec2 dir) {
    if (dot(dir, dir) <= 1e-14) return 1e20;
    float best = 1e20;
    bool hit = false;
    for (int i = 0; i < 7; i++) {
        float den = dot(PSY_CIE_N[i], dir);
        float t = den > 1e-8 ? PSY_CIE_D[i] / den : 1e20;
        best = min(best, t);
        hit = hit || (den > 1e-8);
    }
    return hit ? max(best, 0.0) : 1e20;
}

float psy_ray_max_t(vec2 origin, vec2 dir, vec2 r, vec2 g, vec2 b, out bool has) {
    has = false;
    if (dot(dir, dir) <= 1e-14) return 0.0;
    float best = 1e20, t;
    bool hit = false;
    if (psy_seg_hit(origin, dir, r, g, t)) { best = min(best, t); hit = true; }
    if (psy_seg_hit(origin, dir, g, b, t)) { best = min(best, t); hit = true; }
    if (psy_seg_hit(origin, dir, b, r, t)) { best = min(best, t); hit = true; }
    has = hit;
    return hit ? max(best, 0.0) : 0.0;
}

vec3 psy_clamp_wl(vec3 wl) {
    vec3 lms = max(wl, 0.0);
    vec3 mb = psy_mb_from_wl(lms);
    if (!(mb.z > 1e-20)) return vec3(lms.x, lms.y, 0.0);
    vec2 dir = mb.xy - PSY_MB_WHITE_D65;
    if (dot(dir, dir) <= 1e-14) return lms;
    float t_final = min(1.0, psy_ray_exit_d(dir));
    return psy_wl_from_mb(PSY_MB_WHITE_D65 + dir * t_final, mb.z);
}

float psy_neutwo_pc(float x, float peak, float clip) {
    float p = max(peak, 0.0), c = max(clip, p);
    float x2 = x * x, c2 = c * c, p2 = p * p;
    return (c * p * x) * inversesqrt(max(x2 * (c2 - p2) + c2 * p2, 1e-20));
}

vec3 psy_gamut_compress(vec3 lms, vec3 state, mat3 bound, float strength) {
    vec3 wl = (lms * PSY_LMS_W) / state;
    vec2 br = psy_mb_from_wl(bound[0] / state).xy;
    vec2 bg = psy_mb_from_wl(bound[1] / state).xy;
    vec2 bb = psy_mb_from_wl(bound[2] / state).xy;
    vec3 cl = psy_clamp_wl(max(wl, 0.0));
    vec3 mb = psy_mb_from_wl(cl);
    if (!(mb.z > 1e-20)) return (vec3(cl.x, cl.y, 0.0) * state) / PSY_LMS_W;
    vec2 dir = mb.xy - PSY_MB_WHITE_D65;
    if (dot(dir, dir) <= 1e-14) return (cl * state) / PSY_LMS_W;
    bool has = false;
    float t_peak = psy_ray_max_t(PSY_MB_WHITE_D65, dir, br, bg, bb, has);
    float t_clip = psy_ray_exit_d(dir);
    if (!has) t_peak = t_clip;
    float t_hard = clamp(t_peak, 0.0, 1.0);
    float t_soft = clamp(psy_neutwo_pc(1.0, max(min(t_peak, t_clip), 0.0), max(t_clip, min(t_peak, t_clip))), 0.0, 1.0);
    float outside = 1.0 - t_hard;
    float soft_mix = clamp(strength, 0.0, 1.0) * psy_div(outside, outside + 0.08, 0.0);
    vec3 out_wl = psy_wl_from_mb(PSY_MB_WHITE_D65 + mix(t_hard, t_soft, soft_mix) * dir, mb.z);
    return (out_wl * state) / PSY_LMS_W;
}

vec3 psy_scale_purity(vec3 lms, float ps, vec3 state) {
    if (abs(ps - 1.0) <= 1e-7) return lms;
    vec3 mb = psy_mb_from_wl((lms / state) * PSY_LMS_W);
    vec2 scaled = PSY_MB_WHITE_LMS1 + (mb.xy - PSY_MB_WHITE_LMS1) * ps;
    return (psy_wl_from_mb(scaled, mb.z) / PSY_LMS_W) * state;
}

float psy_hl(float x, float h, float mg) {
    if (h == 1.0) return x;
    if (h > 1.0) return max(x, mix(x, mg * pow(x / mg, h), min(x, 1.0)));
    float b = mg * pow(x / mg, 2.0 - h);
    return min(x, psy_div(x * x, mix(x, b, min(x, 1.0)), x));
}

float psy_sh(float x, float s, float mg) {
    if (s == 1.0) return x;
    float ratio = max(psy_div(x, mg, 0.0), 0.0);
    float base_term = x * mg;
    float base_scale = psy_div(base_term, ratio, 0.0);
    if (s > 1.0) return max(x, x + (x * (1.0 + psy_div(base_term, pow(ratio, s), 0.0)) - x * (1.0 + base_scale)));
    float lowered = x * (1.0 - psy_div(base_term, pow(ratio, 2.0 - s), 0.0));
    return clamp(x + (lowered - x * (1.0 - base_scale)), 0.0, x);
}

float psy_cf(float x, float c, float flare, float mg) {
    if (c == 1.0 && flare == 0.0) return x;
    float xn = x / mg;
    return pow(max(xn, 0.0), c * psy_div(xn + flare, xn, 1.0)) * mg;
}

vec3 psy_apply(vec3 c2020, float exposure, float highlights, float shadows, float contrast, float flare, float ps, float ph) {
    vec3 lms = PSY_2020_TO_LMS * c2020;
    float lum0 = psy_yf(lms);
    float mid = psy_yf(PSY_MIDGRAY_LMS);
    float lum = lum0 * exposure;
    if (highlights != 1.0) lum = psy_hl(lum, highlights, mid);
    if (shadows != 1.0) lum = psy_sh(lum, shadows, mid);
    if (contrast != 1.0 || flare != 0.0) lum = psy_cf(lum, contrast, flare, mid);
    lms *= psy_div(lum, lum0, 1.0);
    float p = ps;
    if (ph != 0.0) {
        float percent = clamp(lum * 100.0 / 10000.0, 0.0, 1.0);
        float blow = pow(1.0 - percent, 100.0 * abs(ph));
        if (ph < 0.0) blow = 2.0 - blow;
        p *= blow;
    }
    if (p != 1.0) lms = psy_scale_purity(lms, p, PSY_MIDGRAY_LMS);
    lms = psy_gamut_compress(lms, PSY_MIDGRAY_LMS, PSY_2020_TO_LMS_W, 1.0);
    return PSY_LMS_TO_2020 * lms;
}

vec3 psy_neutwo(vec3 c, float peak) {
    vec3 p = vec3(max(peak, 0.0));
    return p * c * inversesqrt(max(c * c + p * p, vec3(1e-20)));
}

float psy_srgb_decode(float x) { return x <= 0.04045 ? x / 12.92 : pow((x + 0.055) / 1.055, 2.4); }
float psy_srgb_encode(float x) { return x <= 0.0031308 ? x * 12.92 : 1.055 * pow(x, 1.0 / 2.4) - 0.055; }
// The game's picture was made for a display that shows the code v as v^g. gamma_light is the light such a display gives for a
// colour that sRGB would decode to x, and gamma_peak its inverse: the peak that comes out as `x`.
float psy_gamma_light(float x, float g) { return pow(psy_srgb_encode(max(x, 0.0)), g); }
float psy_gamma_peak(float x, float g) { return psy_srgb_decode(pow(max(x, 0.0), 1.0 / g)); }

// ---- HDR colour grading helpers ----

vec3 hdr_linear_wb(vec3 c, float temp, float tint) {
    if (temp == 0.0 && tint == 0.0) return c;
    vec3 mul = vec3(exp2(temp * 0.45 + tint * 0.22), exp2(-tint * 0.35), exp2(-temp * 0.45 + tint * 0.22));
    float l0 = max(dot(mul, BT709_LUMA), 1e-4);
    return max(c * (mul / l0), vec3(0.0));
}

vec3 hdr_rotate_hue(vec3 c, float angle) {
    if (abs(angle) < 1e-5) return c;
    float s = sin(angle), co = cos(angle);
    const vec3 k = vec3(0.577350269);
    return max(c * co + cross(k, c) * s + k * dot(k, c) * (1.0 - co), vec3(0.0));
}

// HDR colour grading parity (linear contrast around 0.18 pivot, gamma, saturation/vibrance/OkLab chroma/hue, RGB gain,
// mono).
vec3 apply_hdr_cg(vec3 c) {
    float cont = support_buffer.cg[1].x;
    if (cont != 1.0 && cont > 0.0) {
        float piv = max(support_buffer.cg[1].y * 0.36, 0.05);
        c = max(c, vec3(0.0));
        c = piv * pow(c / piv + vec3(1e-6), vec3(cont));
    }
    float gm = support_buffer.cg[3].z;
    if (gm != 1.0 && gm > 0.0) c = pow(max(c, vec3(0.0)), vec3(gm));
    float sat = support_buffer.cg[1].z, vib = support_buffer.cg[1].w;
    if (sat != 1.0 || vib != 0.0) {
        float l = dot(c, BT709_LUMA);
        float mx = maxc(c), mn = minc(c);
        float cur_s = mx > 1e-4 ? (mx - mn) / mx : 0.0;
        c = max(mix(vec3(l), c, max(0.0, sat + vib * (1.0 - cur_s))), vec3(0.0));
    }
    float chroma = support_buffer.cg[3].y;
    if (chroma != 1.0) c = max(oklab_chroma(max(c, vec3(0.0)), chroma, 3.0e38), vec3(0.0));
    if (support_buffer.cg[2].x != 0.0) c = hdr_rotate_hue(c, support_buffer.cg[2].x);
    c *= support_buffer.cg[2].yzw;
    if (support_buffer.cg[3].w > 0.5) c = vec3(dot(c, BT709_LUMA));
    return c;
}

void main() {
    float bloom_mul = support_buffer.reno[0].x >= 0.5 ? support_buffer.reno[3].x : 1.0;
    vec3 x = max(min(texture(fp_t_tcb_8, uv.xy).rgb, vec3(10000.0)) * bloom_mul + texture(fp_t_tcb_A, uv.xy).rgb, vec3(0.0));
    vec4 w = fp_c1.v[0], g = fp_c3.v[0];
    float game = support_buffer.hdr.x > 0.0 ? support_buffer.hdr.x : 1.0;
    float peak = support_buffer.hdr.y > 1.0 ? support_buffer.hdr.y : 1.0;
    float hue_amt = clamp(support_buffer.hdr.z, 0.0, 1.0);

    uint cg_flags = floatBitsToUint(support_buffer.cg[0].w);
    bool cg_on = (cg_flags != 0u) && ((cg_flags & 1u) == 0u);
    if (cg_on) {
        if (support_buffer.cg[0].x > 0.0) x *= support_buffer.cg[0].x;
        x = hdr_linear_wb(x, support_buffer.cg[0].y, support_buffer.cg[0].z);
    }

    if (support_buffer.reno[0].x >= 0.5) {
        // ---- RenoDX / PsychoV path ----
        float pivot = clamp(support_buffer.reno[2].z, 0.0, 0.6);
        float blowout = clamp(support_buffer.reno[2].y, 0.0, 1.0);
        float van_sat = clamp(support_buffer.reno[2].w, 0.0, 1.0);
        vec3 ext = max(totk_hdr_tonemap(x, pivot), vec3(0.0));
        vec3 sdr = clamp(totk_sdr_tonemap(x), vec3(0.0), vec3(1.0));
        float dmax = maxc(sdr), dmin = minc(sdr);
        float chroma = dmax > 1e-6 ? (dmax - dmin) / dmax : 0.0;
        float hue_str = hue_amt * smoothstep(0.02, 0.12, chroma);
        if (hue_str > 0.0 || blowout > 0.0)
            ext = mb_transfer_hue_purity(ext, sdr, hue_str, blowout);

        // Normalize into [0, 1) via RenoDX's Neutwo max-channel scale while the game's saturation grade runs.
        float mx = max(maxc(ext), 0.0);
        float norm = 1.0 / sqrt(mx * mx + 1.0);
        vec3 c = saturation_grade(ext * norm, w, g, van_sat) / norm;
        if (support_buffer.reno[3].y > 0.5)
            c = MB_XYZ_TO_709 * (MB_2020_TO_XYZ * max(MB_XYZ_TO_2020 * (MB_709_TO_XYZ * c), vec3(0.0)));
        else
            c = max(c, vec3(0.0));

        // PsychoV test17 grading + MacLeod-Boynton gamut compression in BT.2020.
        vec3 p2020 = BT709_TO_BT2020 * c;
        p2020 = psy_apply(p2020, support_buffer.reno[0].y, support_buffer.reno[0].z, support_buffer.reno[0].w,
                          support_buffer.reno[1].x, support_buffer.reno[1].w, support_buffer.reno[1].y, support_buffer.reno[1].z);
        c = BT2020_TO_BT709 * p2020;
        if (cg_on) c = apply_hdr_cg(c);

        float gamma_mode = support_buffer.reno[2].x, bend = gamma_mode > 1.5 ? 2.4 : 2.2;
        c = psy_neutwo(max(c, vec3(0.0)), gamma_mode > 0.5 ? psy_gamma_peak(peak, bend) : peak);
        if (gamma_mode > 0.5) c = vec3(psy_gamma_light(c.r, bend), psy_gamma_light(c.g, bend), psy_gamma_light(c.b, bend));
        color = vec4(max(c, vec3(0.0)) * game, 0.0);
        return;
    }

    // ---- Vanilla HDR path (default) ----
    // Extended HDR carrier and bounded SDR colour reference, matched in perceptual OkLab space.
    vec3 c = totk_hdr_tonemap(x, DEFAULT_PIVOT);
    vec3 sdr = clamp(totk_sdr_tonemap(x), vec3(0.0), vec3(1.0));
    c = oklab_match_sdr_highlights(c, sdr, hue_amt);

    // Compress the largest channel into [0, 1) with a smooth rational scale while TotK's SDR-authored saturation grade
    // runs, then expand back out so bright highlights never push the quadratic grade polynomial negative.
    float top = maxc(max(c, vec3(0.0)));
    float grade_scale = 1.0 / (1.0 + top);
    c = saturation_grade(c * grade_scale, w, g, 1.0) / grade_scale;

    if (cg_on) c = apply_hdr_cg(c);

    // Clamp to non-negative linear BT.709, apply smooth per-channel Rec. 2020 peak roll-off, and scale to HUD white.
    c = display_rolloff_bt2020(max(c, vec3(0.0)), peak);
    color = vec4(c * game, 0.0);
}

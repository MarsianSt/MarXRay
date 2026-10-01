$input v_texcoord0

#include <bgfx_shader.sh>

SAMPLER2D(s_ssfx_bloom, 0);
SAMPLER2D(s_starburst, 1);
SAMPLER2D(s_bloom_lens, 2);
SAMPLER2D(s_ssfx_lensdirt, 3);
uniform vec4 ssfx_bloom_1;
uniform vec4 ssfx_bloom_2;
uniform vec4 mask_control;
uniform vec4 screen_res;
uniform vec4 u_camAngle;

// game_unpacked/shaders/r3/srgb.h:7-53, cheap gamma (pow 2.2 in, pow 1/2.2 out).
float SRGBToLinearF(float x) { return pow(max(0.0, x), 2.2); }
vec3 SRGBToLinearC(vec3 x) { return vec3(SRGBToLinearF(x.r), SRGBToLinearF(x.g), SRGBToLinearF(x.b)); }
float LinearTosRGBF(float x) { return pow(max(0.0, x), 0.45454545); }
vec3 LinearTosRGB(vec3 x) { return vec3(LinearTosRGBF(x.r), LinearTosRGBF(x.g), LinearTosRGBF(x.b)); }

// game_unpacked/shaders/r3/ACES.H:134-174 lin_to_ACEScc / ACEScc_to_lin.
float lin_to_ACESccF(float x) { return (x < 0.00003051757) ? (log2(0.00001525878 + x * 0.5) + 9.72) / 17.52 : (log2(x) + 9.72) / 17.52; }
vec3 lin_to_ACEScc(vec3 x)
{
    x = clamp(x, vec3(0.0), vec3(65504.0)); // HALF_MAX, ACES.H:7
    return vec3(lin_to_ACESccF(x.r), lin_to_ACESccF(x.g), lin_to_ACESccF(x.b));
}
float ACEScc_to_linF(float x) { return (x < -0.3013698630) ? (exp2(x * 17.52 - 9.72) - 0.00001525878) * 2.0 : exp2(x * 17.52 - 9.72); }
vec3 ACEScc_to_lin(vec3 x) { return vec3(ACEScc_to_linF(x.r), ACEScc_to_linF(x.g), ACEScc_to_linF(x.b)); }

// ACES_Color_Grading.h:6-55 Color_Grading, with the manual settings of
// ACES_settings.h:11-14 (Slope 1, Offset 0, Power 1, Saturation 1) rather than
// the pp_img_corrections / pp_img_cg branch on :19-21: the reference's combine
// IL element (blender_bloom_build.cpp:163-182) binds no ACES grading uniforms,
// so the CDL is the identity here and the pass is the ACEScc round trip alone.
// USE_LOG_GRADING (ACES_settings.h:4) is on, so the round trip is present.
vec3 color_grading(vec3 aces)
{
    const vec3 Slope = vec3(1.0, 1.0, 1.0);
    const vec3 Offset = vec3(0.0, 0.0, 0.0);
    const vec3 Power = vec3(1.0, 1.0, 1.0);
    const float Saturation = 1.0;

    vec3 x = lin_to_ACEScc(aces);

    // ASC-CDL, ACES_Color_Grading.h:7-19. ACEScc has negative values that must
    // not be clamped, so the power is applied to the magnitude with the sign
    // restored (IsNeg).
    vec3 IsNeg = x >= vec3(0.0) ? vec3(1.0) : vec3(-1.0);
    x = pow(abs(x * Slope + Offset), Power) * IsNeg;

    // saturation, ACES_Color_Grading.h:46-47, LUMINANCE_VECTOR.
    float luma = dot(x, vec3(0.2125, 0.7154, 0.0721));
    x = luma + Saturation * (x - luma);

    return ACEScc_to_lin(x);
}

// ACES_LMTs/LMT_Contrast_Reduction.h:6-11.
vec3 contrast_reduction(vec3 aces)
{
    float Contrast_Amount = 0.7;
    const float mid = 0.18;
    return pow(aces, Contrast_Amount) * mid / pow(mid, Contrast_Amount);
}

// ACES_LMT.h:11-31 ACES_LMT with USE_ACES off (the Anomaly ssfx path never
// defines it): Color_Grading then Contrast_Reduction. Technicolor, Bleach_Bypass
// and Blue_Fix are commented out / compiled out upstream, so they are not here.
vec3 ACES_LMT(vec3 aces)
{
    aces = color_grading(aces);
    return contrast_reduction(aces);
}

vec3 UnchartedToneMapping(vec3 col, float exposure)
{
    const float A = 0.15;
    const float B = 0.50;
    const float C = 0.10;
    const float D = 0.20;
    const float E = 0.02;
    const float F = 0.30;
    const float W = 11.2;
    const float white = 1.0 / (((W * (A * W + C * B) + D * E) / (W * (A * W + B) + D * F)) - E / F);

    col *= exposure;
    col = ((col * (A * col + C * B) + D * E) / (col * (A * col + B) + D * F)) - E / F;
    col *= white;

    return col;
}

// game_unpacked/shaders/r3/common_functions.h:49-75 blend_soft, the live body.
// The screen formula that used to sit here (1 - (1-a)*(1-b)) is commented out
// upstream at :51 - the live version is the gamma-correct inverse tonemap with
// an ACES-graded bloom add. Reference chain per call site: ssfx_bloom_combine.ps:90
// (Flares) and :96 (MaskDirt).
vec3 blend_soft(vec3 low, vec3 high)
{
    //gamma correct and inverse tonemap to add bloom
    vec3 a = SRGBToLinearC(low); //post tonemap render
    a = a / max(0.004, 1.0 - a); //inverse tonemap
    vec3 b = SRGBToLinearC(high); //bloom

    //constrast reduction of ACES output
    float Contrast_Amount = 0.7;
    const float mid = 0.18;
    a = pow(a, Contrast_Amount) * mid / pow(mid, Contrast_Amount);

    b = ACES_LMT(b); //color grading bloom
    a += b; //bloom add

    //Boost the contrast to match ACES RRT
    float Contrast_Boost = 1.42857;
    a = pow(a, Contrast_Boost) * mid / pow(mid, Contrast_Boost);

    a = a / (1.0 + a); //tonemap

    return LinearTosRGB(a);
}

vec3 vibrance(vec3 img, float val)
{
    float luminance = dot(img, vec3(0.2125, 0.7154, 0.0721));
    return mix(vec3(luminance), img, val);
}

void main()
{
    vec2 tc = v_texcoord0;
    vec2 res = screen_res.xy;

    vec4 bloom = vec4(0.0);

    bloom.r = texture2D(s_ssfx_bloom, tc + (vec2(4.5, 5.3) / res)).r;
    bloom.ga = texture2D(s_ssfx_bloom, tc).ga;
    bloom.b = texture2D(s_ssfx_bloom, tc - (vec2(3.2, 4.1) / res)).b;

    bloom = pow(abs(bloom), 0.5);

    bloom.rgb = saturate(bloom.rgb * (1.0 + bloom.a));

    bloom.rgb = UnchartedToneMapping(bloom.rgb, ssfx_bloom_1.y);
    bloom.rgb = vibrance(bloom.rgb, ssfx_bloom_2.y);

    float sOffset = u_camAngle.x;

    vec2 cUV = tc - 0.5;
    float cUV_len = length(cUV);
    float radial = acos(cUV.x / cUV_len) * 2.0;
    float starburst = texture2D(s_starburst, vec2(radial, radial) + sOffset).r;
    starburst *= texture2D(s_starburst, vec2(radial, radial) - sOffset).r;

    vec3 Flares = vec3(0.0);

    Flares.r = texture2D(s_bloom_lens, tc + (vec2(18.5, 21.1) / res)).r;
    Flares.g = texture2D(s_bloom_lens, tc).g;
    Flares.b = texture2D(s_bloom_lens, tc - (vec2(12.5, 18.1) / res)).b;

    Flares = saturate(Flares * starburst * ssfx_bloom_2.z);

    Flares *= 0.5 / (0.5 + Flares) * mask_control.x;

    bloom.rgb = blend_soft(bloom.rgb, Flares);

    vec3 MaskDirt = texture2D(s_ssfx_lensdirt, tc).rgb * saturate(bloom.rgb + bloom.aaa);
    MaskDirt *= 2.5 * ssfx_bloom_2.w * saturate(mask_control.x);

    bloom.rgb = blend_soft(bloom.rgb, MaskDirt);

    gl_FragColor = vec4(bloom.rgb, 1.0);
}

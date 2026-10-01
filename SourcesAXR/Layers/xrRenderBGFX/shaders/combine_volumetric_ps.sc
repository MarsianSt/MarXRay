$input v_texcoord0

#include <bgfx_shader.sh>

SAMPLER2D(s_vollight, 0);
SAMPLER2D(s_tonemap, 1);
SAMPLER2D(s_position, 2);
SAMPLER2D(s_noise, 3);

uniform vec4 u_ssfxVolumetric;
uniform vec4 u_screenRes;

const float DEF_HDR = 9.0;

float SRGBToLinearF(float x) { return pow(max(0.0, x), 2.2); }
vec3 SRGBToLinearC(vec3 x) { return vec3(SRGBToLinearF(x.r), SRGBToLinearF(x.g), SRGBToLinearF(x.b)); }
float LinearTosRGBF(float x) { return pow(max(0.0, x), 0.45454545); }
vec3 LinearTosRGB(vec3 x) { return vec3(LinearTosRGBF(x.r), LinearTosRGBF(x.g), LinearTosRGBF(x.b)); }

// pp_img_corrections / pp_img_cg, the only wiring for the CDL in the reference
// (ACES_settings.h:26-28), reached from ACES_LMT.h:18. Defaults from
// xrRender_console.cpp:411-414, the same values bgfxHDR.cpp:5919-5922 feeds
// combine_2_naa_ps.sc.
uniform vec4 u_ppImg;
uniform vec4 u_ppCg;

// ACES.H:134-174 lin_to_ACEScc / ACEScc_to_lin; USE_LOG_GRADING is on
// (ACES_settings.h:12), so the log round trip is real.
float lin_to_ACESccF(float x) { return (x < 0.00003051757) ? (log2(0.00001525878 + x * 0.5) + 9.72) / 17.52 : (log2(x) + 9.72) / 17.52; }
vec3 lin_to_ACEScc(vec3 x)
{
    x = clamp(x, vec3(0.0), vec3(65504.0)); // HALF_MAX, ACES.H:7
    return vec3(lin_to_ACESccF(x.r), lin_to_ACESccF(x.g), lin_to_ACESccF(x.b));
}
float ACEScc_to_linF(float x) { return (x < -0.3013698630) ? (exp2(x * 17.52 - 9.72) - 0.00001525878) * 2.0 : exp2(x * 17.52 - 9.72); }
vec3 ACEScc_to_lin(vec3 x) { return vec3(ACEScc_to_linF(x.r), ACEScc_to_linF(x.g), ACEScc_to_linF(x.b)); }

// ACES_Color_Grading.h:7-23 ASC_CDL, :25-56 Color_Grading with
// ACES_settings.h:26-28. Offset is 0 and x = 0 maps to 0 either way, so sign()
// stands in for the IsNeg branch.
vec3 color_grading(vec3 aces)
{
    vec3 Slope = u_ppImg.xxx;
    vec3 Power = 2.0 * (vec3(1.0) - u_ppCg.rgb);
    float Saturation = u_ppImg.z;
    vec3 x = lin_to_ACEScc(aces);
    x *= Slope;
    vec3 s = sign(x);
    x = pow(abs(x), Power) * s;
    float luma = dot(x, vec3(0.2125, 0.7154, 0.0721)); // LUMINANCE_VECTOR, anomaly_shaders.h:9
    x = luma + Saturation * (x - luma);
    return ACEScc_to_lin(x);
}

// tonemap_srgb.h:6-40 tonemap_sRGB (non-USE_ACES branch) fused with
// common_functions.h:23-33 tonemap(). ACES_LMT without USE_ACES is
// Color_Grading then Contrast_Reduction (ACES_LMT.h:14-30 guards the rest off);
// the grading was missing here and is now applied.
vec3 tonemap_low(vec3 rgb, float scale)
{
    rgb = SRGBToLinearC(rgb);
    rgb = rgb * scale;

    rgb = color_grading(rgb);

    float Contrast_Amount = 0.7;
    const float mid = 0.18;
    rgb = pow(rgb, Contrast_Amount) * mid / pow(mid, Contrast_Amount);

    rgb = max(vec3(0.0, 0.0, 0.0), rgb);

    float Contrast_Boost = 1.42857;
    rgb = pow(rgb, Contrast_Boost) * mid / pow(mid, Contrast_Boost);

    rgb = rgb / (rgb + 1.0);
    rgb /= 11.2 / 12.2;

    rgb = LinearTosRGB(rgb);

    return saturate(rgb);
}

void main()
{
    vec2 tc = v_texcoord0;

    vec4 color = texture2D(s_vollight, tc / u_ssfxVolumetric.w);

    float _depth = texture2D(s_position, tc).z;

    vec2 uv_noise = tc;
    uv_noise.x *= u_screenRes.x / u_screenRes.y;

    color = saturate(color - texture2D(s_noise, uv_noise * 2.5).xxxx * 0.01);

    color *= _depth < 0.001 ? 1.0 : saturate(_depth * 1.5);

    float scale = texture2D(s_tonemap, vec2(0.5, 0.5)).x;

    vec3 rgb = LinearTosRGB(SRGBToLinearC(color.rgb) * scale);

    gl_FragData[0] = vec4(tonemap_low(rgb, 1.0), 0.0);
    gl_FragData[1] = vec4(rgb / DEF_HDR, 0.0);
}

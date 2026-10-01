$input v_texcoord0

#include <bgfx_shader.sh>

// The low/high split-HDR accumulator: game_unpacked/shaders/r3/combine_1.ps:91
// samples s_accumulator (blender_combine.cpp:34 binds it to r2_RT_accum) at the
// plain I.tc0 - no distort offset, that lives in combine_2_naa.ps:72-87. The bgfx
// resolve writes the same lit, gamma-corrected image into the HDR target
// (deferred_light_ps.sc), so it stands in for s_accumulator unchanged.
SAMPLER2D(s_hdr, 0);
// r2_RT_luminance_cur, combine_1.ps:206 (tm_scale).
SAMPLER2D(s_tonemap, 1);
// Position G-buffer (attachment 1 of the scene FB): view-space position written by
// every world/particle/wallmark PS. Anomaly reads the very same value out of its gbuf
// position target (combine_1.ps:194-201), so the fog branch is a 1:1 port.
SAMPLER2D(s_position, 2);

// Anomaly r3 fog globals, fed from CEnvironment::CurrentEnv by bgfxHDR::SetFogUniforms.
//   fog_params         game_unpacked/shaders/r3 -> Blender_Recorder_StandartBinding.cpp:177
//   fog_color          -> Blender_Recorder_StandartBinding.cpp:190
//   lowland_fog_params -> Blender_Recorder_StandartBinding.cpp:206
uniform vec4 u_fogParams;
uniform vec4 u_fogColor;
uniform vec4 u_lowlandFogParams;
// pp_img_corrections = (ps_r2_img_exposure, ps_r2_img_gamma, ps_r2_img_saturation)
// and pp_img_cg = ps_r2_img_cg (xrRender_console.cpp:411-414 defaults 1,1,1 / 0.5^3).
// ACES_settings.h:26-28 is the only wiring for these in the reference, and it is
// reached from Color_Grading (ACES_Color_Grading.h:25-56) i.e. from ACES_LMT, i.e.
// from tonemap_srgb.h:16 - the pass this shader replaces. Without them the color
// grading half of ACES_LMT was simply dropped. Bound in
// bgfxHDR.cpp:5919-5922 (same handles the combine_2 pass sets).
uniform vec4 u_ppImg;
uniform vec4 u_ppCg;

// u_invView is the bgfx predefined per-view inverse-view uniform (declared by
// <bgfx_shader.sh>, derived from the bgfx_set_view_transform on kCombineView),
// i.e. the mirror of the AXR m_v2w / m_inv_V that compute_height_fog and
// combine_1.ps:194 use. It is used here undeclared.

// game_unpacked/shaders/r3/srgb.h:7-53, cheap gamma (pow 2.2 in, pow 1/2.2 out).
float SRGBToLinearF(float x) { return pow(max(0.0, x), 2.2); }
vec3 SRGBToLinearC(vec3 x) { return vec3(SRGBToLinearF(x.r), SRGBToLinearF(x.g), SRGBToLinearF(x.b)); }
float LinearTosRGBF(float x) { return pow(max(0.0, x), 0.45454545); }
vec3 LinearTosRGB(vec3 x) { return vec3(LinearTosRGBF(x.r), LinearTosRGBF(x.g), LinearTosRGBF(x.b)); }

// game_unpacked/shaders/r3/common_functions.h:387-407 compute_height_fog, ported 1:1
// (HLSL float3 param -> explicit return, m_v2w -> u_invView).
float compute_height_fog(vec3 P_view)
{
    //Settings
    float height = u_lowlandFogParams.x;    //Fog height
    float density = u_lowlandFogParams.y;    //Fog density (keep it low, it's exponential fog without any distance attenuation)
    float base_height = u_lowlandFogParams.z; //Fog base height (base height of lowland fog, for current level)

    //Transform view space position into world space
    vec3 P_world = mul(u_invView, vec4(P_view, 1.0)).xyz;

    //Calculate height factor
    float height_factor = base_height + height - P_world.y;

    //Get length of view space position
    float P_dist = length(P_view.xyz) * height_factor;

    //Calculate exponential fog
    float fog = 1.0 - exp(-P_dist * density);

    //Output
    return saturate(fog);
}

// game_unpacked/shaders/r3/ACES.H:134-174 lin_to_ACEScc / ACEScc_to_lin. ACES_settings.h:12
// defines USE_LOG_GRADING, so Color_Grading really does make the log round trip.
float lin_to_ACESccF(float x) { return (x < 0.00003051757) ? (log2(0.00001525878 + x * 0.5) + 9.72) / 17.52 : (log2(x) + 9.72) / 17.52; }
vec3 lin_to_ACEScc(vec3 x)
{
    x = clamp(x, vec3(0.0), vec3(65504.0)); // HALF_MAX, ACES.H:7
    return vec3(lin_to_ACESccF(x.r), lin_to_ACESccF(x.g), lin_to_ACESccF(x.b));
}
float ACEScc_to_linF(float x) { return (x < -0.3013698630) ? (exp2(x * 17.52 - 9.72) - 0.00001525878) * 2.0 : exp2(x * 17.52 - 9.72); }
vec3 ACEScc_to_lin(vec3 x) { return vec3(ACEScc_to_linF(x.r), ACEScc_to_linF(x.g), ACEScc_to_linF(x.b)); }

// ACES_Color_Grading.h:7-23 ASC_CDL, :25-56 Color_Grading, with Slope/Offset/Power/
// Saturation from ACES_settings.h:26-28. Offset is 0 and x = 0 maps to 0 either way,
// so sign() stands in for the IsNeg branch (same reduction as combine_2_naa_ps.sc:68-82).
vec3 color_grading(vec3 aces)
{
    vec3 Slope = u_ppImg.xxx; // ACES_settings.h: brightness
    vec3 Power = 2.0 * (vec3(1.0) - u_ppCg.rgb); // ACES_settings.h: color grading
    float Saturation = u_ppImg.z; // ACES_settings.h: saturation
    vec3 x = lin_to_ACEScc(aces);
    x *= Slope;
    vec3 s = sign(x);
    x = pow(abs(x), Power) * s;
    float luma = dot(x, vec3(0.2125, 0.7154, 0.0721)); // LUMINANCE_VECTOR, anomaly_shaders.h:9
    x = luma + Saturation * (x - luma);
    return ACEScc_to_lin(x);
}

// game_unpacked/shaders/r3/tonemap_srgb.h:6-40 tonemap_sRGB (non-USE_ACES branch) fused with
// game_unpacked/shaders/r3/common_functions.h:23-33 tonemap().
//
// Reference chain: SRGBToLinear -> *scale -> LinearTosRGB -> SRGBToLinear -> ACES_LMT
// (Color_Grading, then Contrast_Reduction) -> max(0) -> contrast boost -> Reinhard ->
// / (w/(w+1)) -> LinearTosRGB -> saturate, with w = fWhiteIntensity = 11.2. The
// LinearTosRGB/SRGBToLinear pair in the middle is a pure round trip (both are
// pow(x, 1/2.2) / pow(x, 2.2), and both clamp at 0), so it is elided here exactly as
// the AXR pair gamma-corrects the lighting at combine_1.ps:188 and undoes it at the head
// of tonemap(). Everything else is 1:1.
//
// ACES_LMT (ACES_LMT.h:11-32) without USE_ACES is exactly Color_Grading
// (ACES_Color_Grading.h:25-56) followed by Contrast_Reduction
// (ACES_LMTs/LMT_Contrast_Reduction.h:6-11) - the ACEScg round trip and Blue_Fix in
// between are inside USE_ACES only (ACES_LMT.h:14-16, :25-30). Both members are applied
// here; the grading was previously missing, which dropped pp_img_corrections /
// pp_img_cg from this pass entirely. Wired 1:1, same reduction combine_2_naa_ps.sc:68-82
// already uses for the bloom arm.
vec3 tonemap(vec3 rgb, float scale)
{
    rgb = SRGBToLinearC(rgb);
    rgb = rgb * scale;

    //ACES_LMT: color grading first (ACES_LMT.h:18)
    rgb = color_grading(rgb);

    //ACES_LMT -> Contrast_Reduction (ACES_LMTs/LMT_Contrast_Reduction.h:6-11)
    float Contrast_Amount = 0.7;
    const float mid = 0.18;
    rgb = pow(rgb, Contrast_Amount) * mid / pow(mid, Contrast_Amount);

    //clamp negative values (tonemap_srgb.h:18-19)
    rgb = max(vec3(0.0, 0.0, 0.0), rgb);

    //Boost the contrast to match ACES RRT (tonemap_srgb.h:21-23)
    float Contrast_Boost = 1.42857;
    rgb = pow(rgb, Contrast_Boost) * mid / pow(mid, Contrast_Boost);

    //reinhard tonemapping (tonemap_srgb.h:25-27)
    rgb = rgb / (rgb + 1.0);
    rgb /= 11.2 / 12.2;

    //convert into sRGB gamma space (tonemap_srgb.h:29-30)
    rgb = LinearTosRGB(rgb);

    //return with saturate, everything should be in LDR sRGB (tonemap_srgb.h:39)
    return saturate(rgb);
}

void main()
{
    vec2 tc = v_texcoord0;

    // combine_1.ps:91, the accumulator tap at the plain I.tc0 (no distort - that
    // offset is combine_2_naa.ps:72-87 and hits the finished LDR image there).
    vec3 c = texture2D(s_hdr, tc).rgb;

    // Anomaly reads P.xyz from the G-buffer position target (combine_1.ps:194); the bgfx
    // port writes the same view-space position into attachment 1 of the scene FB, so no
    // depth reconstruction is needed and the depth attachment is only there for the
    // depth test. Sky and clouds never write it, so P stays 0 there and both fog terms
    // evaluate to 0, which is why the sky stays clear of fog.
    vec3 P = texture2D(s_position, tc).xyz;

    // game_unpacked/shaders/r3/combine_1.ps:196-202, the active branch (LOWLAND_FOG_TYPE != 1).
    float distance = length(P);
    float fog = saturate(distance * u_fogParams.w + u_fogParams.x);
    c = lerp(c, u_fogColor.rgb, fog);
    c = lerp(c, u_fogColor.rgb, compute_height_fog(P));

    // combine_1.ps:204 skyblend, handed to o.low.a / o.high.a at :214-215. This pass
    // writes an intermediate LDR target, never the backbuffer, so unlike the fused
    // port it can carry the alpha verbatim; combine_2_naa.ps:167 overwrites it with 1.0
    // and no UI compositing ever sees this value.
    float skyblend = saturate(fog * fog);

    // combine_1.ps:206 tm_scale, i.e. the luminance chain output sampled as before.
    float scale = texture2D(s_tonemap, vec2(0.5, 0.5)).x;

    // game_unpacked/shaders/r3/combine_1.ps:213 tonemap(o.low, o.high, color, tm_scale).
    // Both halves of that pair leave here, into the two attachments of the bgfx
    // equivalent of u_setrt(rt_Generic_0, rt_Generic_1, 0, HW.pBaseZB)
    // (r4_rendertarget_phase_combine.cpp:143-145):
    //   common_functions.h:32 o.high = rgb / def_hdr  - the pre-tonemap rgb, def_hdr = 9
    //                       (common_defines.h:11), i.e. the fogged `color` after
    //                       common_functions.h:25-27 and not low
    //   combine_1.ps:214   o.low.a = o.high.a = skyblend
    // `c` is already the fogged rgb the reference passes as `color`, and the rgb the
    // reference divides is the one common_functions.h:25-27 leaves behind
    // (SRGBToLinear -> *scale -> LinearTosRGB) - the very same value tonemap_sRGB
    // consumes for `low`, so the halves never disagree, but it is NOT the raw `c`:
    // it carries tm_scale. Same shape as combine_volumetric_ps.sc:59-62.
    const float DEF_HDR = 9.0;
    vec3 high = LinearTosRGB(SRGBToLinearC(c) * scale) / DEF_HDR;
    vec3 low = tonemap(c, scale);

    // MRT, no gl_FragColor: bgfx drops a single-output shader on a two-attachment
    // framebuffer, and the high half is what the bloom bright pass reads
    // (blender_bloom_build.cpp:18 s_image = r2_RT_generic1).
    gl_FragData[0] = vec4(low, skyblend);
    gl_FragData[1] = vec4(high, skyblend);
}
// AXR r3/combine_2_naa_d.ps - the MSAA-suffix variant of combine_2_naa.ps.ps. This is
// the whole of the reference file:
//
// #define USE_DISTORT	//- shader defined
// 
// #include "combine_2_NAA.ps"
//
// The body below is combine_2_naa_ps.sc - the port of r3/combine_2_naa.ps.ps - byte for byte,
// because the wrapper changes no statement: it only flips MSAA_OPTIMIZATION (and,
// where the wrapper says so, USE_MINMAX_SM) at preprocess time, and the port
// draws single-sampled everywhere, which is the same configuration MSAA_OPTIMIZATION
// = 0 selects. Keeping the pair as two files rather than one #ifdef-ed file is the
// point: R4's own blender_* C++ names them separately (the _msaa name when
// o.dx10_msaa && o.dx10_msaa_opt, the _nomsaa name otherwise), so the C++ half of
// the contract needs both file names to exist, and a single ported file cannot
// answer to both.
//
// USE_MSAA / MSAA_OPTIMIZATION in the body: the reference spells the multisampled
// fetch as Texture.Load(..., iSample) with an SV_SAMPLEINDEX pixel-input, which
// does not exist on this backend. The port's single-sampled
// texture2D is the identical fetch for the configuration these permutations are
// compiled for - one sample, no filtering - so the Load arms collapse rather than
// disappear; see combine_2_naa_ps.sc for the per-file note.

$input v_texcoord0

#include <bgfx_shader.sh>

// s_image = r2_RT_generic0 (blender_combine.cpp:65), i.e. the low channel combine_1
// wrote (combine_1.ps:213). The reference Load()s it at the distort center and at
// the mblur taps; the bgfx HDR target the fused port used to read here is behind
// the tonemap now.
SAMPLER2D(s_image, 0);
// Position G-buffer: gbd.P / gbdx.P.z for the distort depth test
// (combine_2_naa.ps:71/:81-84).
SAMPLER2D(s_position, 2);
// r2_RT_bloom1, the target the R4 vertical gaussian leaves behind
// (archive_sourse/Layers/xrRenderPC_R4/blender_bloom_build.cpp:22-35 element 2,
// r4_rendertarget_phase_bloom.cpp:317-322). Bound from bgfxHDR::GetBloomTexture.
SAMPLER2D(s_bloom, 3);
// r2_RT_generic1, the distortion mask (D3DFMT_A8R8G8B8, r4_rendertarget.cpp:490)
// cleared to the neutral 127,127,0,127
// (r4_rendertarget_phase_combine.cpp:419-423) and written by
// r_dsgraph_render_distort (r__dsgraph_render.cpp:696-703). Bound from
// bgfxHDR::GetDistortTexture - the distort target when the pass ran, the 1x1
// neutral otherwise. It is the mask target and NOT the high channel:
// blender_combine.cpp:125 binds s_distort to r2_RT_generic1 while s_image (the
// high channel) is a different slot.
SAMPLER2D(s_distort, 4);

// game_unpacked/shaders/r3/mblur.h:13-15,13-15 m_current/m_previous/m_blur. The
// reference compiles the live branch only with USE_MBLUR, which r4.cpp:1136-1141
// defines from o.mblur; the port has no o.* options, so the live branch is
// unconditional (with m_blur ~ 0 it collapses to the passthrough by construction).
// mul(M, v) with the Fmatrix bytes as-is follows the u_shadowMat precedent
// (deferred_light_ps.sc:725, bgfxHDR.cpp:3106): on the D3D11 backend this is the
// same row-major mul as the reference mblur.h:28-29.
uniform mat4 u_mCurrent;
uniform mat4 u_mPrevious;
uniform vec4 u_mBlur;
// pp_img_corrections = (ps_r2_img_exposure, ps_r2_img_gamma, ps_r2_img_saturation)
// (Blender_Recorder_StandartBinding.cpp:252-258, defaults 1,1,1) and pp_img_cg =
// ps_r2_img_cg (default 0.5^3, xrRender_console.cpp:411-414).
uniform vec4 u_ppImg;
uniform vec4 u_ppCg;
// r_color_drag = ps_color_grading + weather color_grading (def_hdr in the w? no:
// xyz = rgb, w = saturation; default 1,1,1,0, xrRender_console.cpp:355).
// The weather fold (phase_combine.cpp:641-647) has no port counterpart yet -
// the console value rides alone.
uniform vec4 u_colorDrag;

// game_unpacked/shaders/r3/srgb.h:7-53, cheap gamma (pow 2.2 in, pow 1/2.2 out).
float SRGBToLinearF(float x) { return pow(max(0.0, x), 2.2); }
vec3 SRGBToLinearC(vec3 x) { return vec3(SRGBToLinearF(x.r), SRGBToLinearF(x.g), SRGBToLinearF(x.b)); }
float LinearTosRGBF(float x) { return pow(max(0.0, x), 0.45454545); }
vec3 LinearTosRGB(vec3 x) { return vec3(LinearTosRGBF(x.r), LinearTosRGBF(x.g), LinearTosRGBF(x.b)); }

// game_unpacked/shaders/r3/common_functions.h:49-75 blend_soft, ported 1:1 (HLSL inout/out
// params -> explicit returns). ACES_LMT(b) without USE_ACES is Color_Grading
// (ACES_Color_Grading.h:25-56, wired from pp_img_corrections / pp_img_cg by
// ACES_settings.h with USE_LOG_GRADING on) followed by Contrast_Reduction
// (ACES_LMTs/LMT_Contrast_Reduction.h:6-11); both land on the bloom arm below.
// game_unpacked/shaders/r3/ACES.H:134-174 lin_to_ACEScc / ACEScc_to_lin.
float lin_to_ACESccF(float x) { return (x < 0.00003051757) ? (log2(0.00001525878 + x * 0.5) + 9.72) / 17.52 : (log2(x) + 9.72) / 17.52; }
vec3 lin_to_ACEScc(vec3 x)
{
    x = clamp(x, vec3(0.0), vec3(65504.0)); // HALF_MAX, ACES.H:7
    return vec3(lin_to_ACESccF(x.r), lin_to_ACESccF(x.g), lin_to_ACESccF(x.b));
}
float ACEScc_to_linF(float x) { return (x < -0.3013698630) ? (exp2(x * 17.52 - 9.72) - 0.00001525878) * 2.0 : exp2(x * 17.52 - 9.72); }
vec3 ACEScc_to_lin(vec3 x) { return vec3(ACEScc_to_linF(x.r), ACEScc_to_linF(x.g), ACEScc_to_linF(x.b)); }
// ASC-CDL (ACES_Color_Grading.h:7-23 ASC_CDL, :25-56 Color_Grading): Offset is 0
// and x = 0 maps to 0 either way, so sign() stands in for the IsNeg branch.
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

    b = color_grading(b); //ACES_LMT(b), color grading bloom
    b = pow(b, Contrast_Amount) * mid / pow(mid, Contrast_Amount);

    a += b; //bloom add

    //Boost the contrast to match ACES RRT
    float Contrast_Boost = 1.42857;
    a = pow(a, Contrast_Boost) * mid / pow(mid, Contrast_Boost);

    a = a / (1.0 + a); //tonemap

    return LinearTosRGB(a);
}

// game_unpacked/shaders/r3/common_functions.h:77-82 combine_bloom, ported 1:1
vec4 combine_bloom(vec3 low, vec4 high)
{
    high.rgb *= high.a;
    return vec4(blend_soft(low, high.rgb), 1.0); //screen
}

// game_unpacked/shaders/r3/mblur.h:20-46, ported 1:1 (HLSL float3 param ->
// explicit return). s_image@smp_rtlinear is the linear sampler the reference binds
// on the LDR image (combine_2_naa.ps:89), i.e. the combine_1 low this pass reads,
// so the 11 taps match. isSecondVPActive (combine_2_naa.ps:97, m_blender_mode.z
// == 1) has no port counterpart - there is no second viewport - so the blur always
// runs, as on MAIN_VIEWPORT.
vec3 mblur_apply(vec2 uv, vec3 pos, vec3 c0)
{
    if (pos.z < 0.00001)
        pos.z = 10000.0; // SKY_DEPTH, common_defines.h:20
    vec4 p_cur = mul(u_mCurrent, vec4(pos, 1.0));
    vec4 p_prev = mul(u_mPrevious, vec4(pos, 1.0));
    vec2 vel = u_mBlur.xy * ((p_cur.xy / p_cur.w) - (p_prev.xy / p_prev.w));
    vel = clamp(vel, vec2(-0.001), vec2(0.001)); // MBLUR_CLAMP
    if (pos.z < 2.0) // MBLUR_WPN: disable for hud
        vel = vec2(0.0, 0.0);
    vec3 blurred = c0;
    for (int i = 1; i < 12; i++)
        blurred += texture2D(s_image, uv + vel * float(i)).rgb;
    return blurred / 12.0; // MBLUR_SAMPLES
}

// game_unpacked/shaders/r3/img_corrections.h:6-29, ported 1:1.
// LUMINANCE_VECTOR = (0.2125, 0.7154, 0.0721), anomaly_shaders.h:9.
vec3 img_corrections(vec3 img)
{
    img *= u_ppImg.x; // exposure
    float fLum = dot(img, vec3(0.2125, 0.7154, 0.0721));
    vec3 cColor = lerp(vec3(0.0, 0.0, 0.0), u_ppCg.rgb, saturate(fLum * 2.0));
    cColor = lerp(cColor, vec3(1.0, 1.0, 1.0), saturate(fLum - 0.5) * 2.0);
    if (u_ppCg.r > 0.0 || u_ppCg.g > 0.0 || u_ppCg.b > 0.0)
        img = saturate(lerp(img, cColor, saturate(fLum * 0.15)));
    img = saturate(lerp(img, vec3(dot(img, vec3(0.2125, 0.7154, 0.0721))), 1.0 - u_ppImg.z)); // saturation
    img = pow(img, vec3(1.0 / u_ppImg.y)); // gamma
    return img;
}

void main()
{
    vec2 tc = v_texcoord0;

    // game_unpacked/shaders/r3/combine_2_naa.ps:72-87 (USE_DISTORT), ported 1:1.
    // The mask is the distort target (rt_Generic_1), not the high channel.
    // offset = (distort.xy - 127/255) * def_distort, def_distort = 0.05
    // (common_defines.h:10); center falls back to tc when the offset sample is
    // in front of this pixel (depth_x + EPSDEPTH < depth, EPSDEPTH = 0.001,
    // combine_2_naa.ps:31 - NOT the DOF constant of dof.h:36, which is a
    // different epsilon for a different test).
    //
    // The compared quantity is the view-space Z of the position G-buffer, i.e. the
    // exact pair the reference compares (depth_x = gbdx.P.z against
    // depth = gbd.P.z, combine_2_naa.ps:71/:83-84) over s_position = r2_RT_P
    // (blender_combine.cpp:63/:121) - NOT length(P). length() also grows with a
    // purely lateral displacement, so it reverted offsets the reference keeps, and
    // it also reads 0 for a cleared pixel and a small number for a sky pixel,
    // which is what suppressed the offset over sky and across every silhouette.
    //
    // gbuffer_load_data substitutes SKY_DEPTH = 10000 (common_defines.h:20) for a
    // pixel that has no g-buffer geometry, so the same substitution is applied
    // before the comparison: real geometry is written with a negative view-space Z
    // (world_solid_ps.sc:43 and every other position writer), while the cleared
    // attachment holds 0 and the sky pixel stage writes a non-negative radiance
    // (skybox_2t_ps.sc:21). That is what keeps a surface pixel whose offset lands
    // on the sky from being reverted, and what reverts a sky pixel whose offset
    // lands on geometry - both 1:1 with combine_2_naa.ps:84.
    const float SKY_DEPTH = 10000.0;
    vec4 distort = texture2D(s_distort, tc);
    vec2 offset = (distort.xy - (127.0 / 255.0)) * 0.05;
    vec2 center = tc + offset;
    vec3 Pc = texture2D(s_position, center).xyz;
    vec3 Ptc = texture2D(s_position, tc).xyz;
    float depth_x = (Pc.z >= 0.0) ? SKY_DEPTH : Pc.z;
    float depth = (Ptc.z >= 0.0) ? SKY_DEPTH : Ptc.z;
    if ((depth_x + 0.001) < depth)
        center = tc;

    // combine_2_naa.ps:89 - the LDR image combine_1 wrote, at the distort center.
    vec3 img = texture2D(s_image, center).rgb;

    // combine_2_naa.ps:91-95, sampled at the same center.
    vec4 bloom = texture2D(s_bloom, center);

    // game_unpacked/shaders/r3/combine_2_naa.ps:97-98, fused: the reference
    // blurs the s_image tap at the distort center before everything else.
    // Ptc is the un-offset view-space position, i.e. the reference gbd.P read
    // at I.Tex0 while the blur taps run at center (combine_2_naa.ps:71/:89).
    img = mblur_apply(center, Ptc, img);

    // game_unpacked/shaders/r3/combine_2_naa.ps:136 blend_soft(img, bloom.xyz*bloom.w),
    // 1:1 with combine_2_aa.ps:123 - combine_bloom(final, s_bloom.Sample(...)).
    vec4 res = combine_bloom(img, bloom);

    // game_unpacked/shaders/r3/combine_2_naa.ps:147-155, fused: s_flares has no
    // port counterpart (bgfxLensFlareRender::Render is a stub,
    // bgfxLensFlareRender.cpp:11), so the flares add is a deliberate gap, while
    // img_corrections lands here, after the bloom add exactly as :136/:155.
    // The Uncharted2 branch (:140-144) is dead in the reference itself
    // (tonemapping.h:20 returns 0) and the SSFX_LUT branch is mod code.
    res.rgb = img_corrections(res.rgb);

    // game_unpacked/shaders/r3/combine_2_naa.ps:162-165, ported 1:1:
    //   blurred = bloom * def_hdr; img = lerp(img, blurred, distort.z)
    // def_hdr = 9 (common_defines.h:11) - the split-HDR range the bright pass
    // encodes with /9, so the LDR bloom is scaled back up before the lerp,
    // exactly as the reference does. With the neutral mask distort.z is 0 and
    // this line is a no-op by construction.
    res.rgb = lerp(res.rgb, bloom.rgb * 9.0, distort.z);

    // game_unpacked/shaders/r3/combine_2_naa.ps:173-174, the final vanilla step:
    // r_color_drag = ps_color_grading + weather color_grading (default 1,1,1,0,
    // xrRender_console.cpp:355). The weather fold (phase_combine.cpp:641-647)
    // has no port counterpart yet, the console value rides alone.
    // res.a stays the 1.0 of combine_2_naa.ps:167 (combine_bloom, :81).
    float oluma = dot(res.rgb, vec3(0.2125, 0.7154, 0.0721));
    res.rgb = lerp(res.rgb, vec3(oluma), -u_colorDrag.w) * u_colorDrag.xyz;

    gl_FragColor = res;
}
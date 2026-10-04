$input v_texcoord0

#include <bgfx_shader.sh>
#include <gbuf_pack.h>

// hmodel() - game_unpacked/shaders/r3/hmodel.h, the ambient half of the
// reference combine, driven by pbr_brdf.h / pbr_brdf_ggx.h. In R4 it is not a
// pass of its own: combine_1.ps:166 calls it once per pixel and combines the two
// out parameters into hdiffuse, which combine_1.ps:183 then scales by the SSAO
// factor. The bgfx combine (combine_1_ps.sc) is post-tonemap only - its tonemap()
// re-linearises the value it is handed - so the ambient has to be resolved before
// the tonemap and is therefore a pass here.
//
//   hmodel.h:47-48   nw = normalize(mul(m_inv_V, normal)), world space
//   hmodel.h:80-106  the Valve ambient cube, lerped with env_color.w
//   hmodel.h:109/113 light = hscale, the per-pixel hemi out of the G-buffer
//   hmodel.h:118-133 env_col tint, light scale, L_ambient add, SRGBToLinear
//   hmodel.h:39-78   the roughness / mip and the reflection vector
//   hmodel.h:101-106 the specular arm of the same cube pair
//   hmodel.h:143-147 hdiffuse, assembled in the reference's own order
//   combine_1.ps:183 `hdiffuse *= occ`
//   combine_1.ps:168-181 the SSFX indirect light, which scales that hdiffuse
//                   between the two lines above
//
// The ambient half of the stage-2 lighting: hdiffuse, written into its own target and
// summed with rt_Accumulator by combine_1_nomsaa_ps.sc. The reference builds it
// inside the combine (combine_1.ps:166) and scales it by occ there (:183); the
// target here is where that boundary falls, still ahead of the sum at :187.

// u_invView is the bgfx predefined per-view uniform (bgfx_shader.sh:836), the
// mirror of the AXR m_inv_V that hmodel.h:48 multiplies the normal with; the
// resolve view is fed Device.mView (bgfxHDR.cpp, ResolvePass) for exactly that.

// Sampler stages are identical to the fused resolve that preceded this, so the C++ binding
// carries over unchanged.
SAMPLER2D(s_diffuse, 0);
// Attachment 1 (view-space position) is bound at stage 1 by the sun / local-light
// passes; this one only needs the unpack stage, which is where gbd.P comes from.
SAMPLER2D(s_position, 1);
// Attachment 2: f_deffer::position = packed normal .xy, view-space z, hemi
// (gbuffer_stage.h:7, the port's decoder stage gbuf_pack.h:28-34).
SAMPLER2D(s_gbuf, 2);
// env_s0 / env_s1 (hmodel.h:14-15), the ambient cube pair - sampler stages 3 and 4,
// right after the three G-buffer attachments.
SAMPLERCUBE(s_env0, 3);
SAMPLERCUBE(s_env1, 4);
// s_occ: the screen-space occlusion, the target phase_ssao writes
// (r4_rendertarget_phase_ssao.cpp:12-105) and blender_combine.cpp:42 binds to the
// combine pass as s_occ = r2_RT_ssao_temp. Sampler stage 6. Half resolution (the
// reference renders into a viewport of dwWidth/2 x dwHeight/2, :52-55), so a
// full-resolution tc reproduces the reference's 2x magnification; point sampled,
// which is the smp_nofilter the reference reads s_occ with (combine_1.ps:133). When
// the pass could not run the value is 1, i.e. the constant the reference kernel
// converges to for an unoccluded surface.
SAMPLER2D(s_occ, 6);
// ssfx_il: the blurred screen-space indirect light, r2_RT_ssfx_temp2
// (blender_combine.cpp:45 binds the same name in the combine pass to that
// target). Sampler stage 5 - the one gap left in the 0-4 block above.
// combine_1.ps:171 samples it with smp_linear (common_samplers.h:9: wrap +
// linear), unlike s_occ's point tap at :133. The IL target is
// w/Scale x h/Scale (r4_rendertarget_phase_ssao.cpp:174 ScaleFactor =
// clamp(ps_ssfx_il.x, 1, 8)), which is the divisor at :171 and the reason the
// sample is not taken 1:1. When the phase did not run the C++ binds a 1x1
// black, i.e. the {0,0,0,1} clear of rt_ssfx_temp2 the reference does at
// r4_rendertarget_phase_combine.cpp:122-123 ahead of the `ps_ssfx_il.y > 0`
// gate - the value for which the whole arm below is the identity.
SAMPLER2D(ssfx_il, 5);

uniform vec4 u_hemiColor;
uniform vec4 u_ambient;
// 1 while both env cubes are bound, 0 on a level without an env cube. Then the
// cube term is the constant 1, i.e. the pre-cube behaviour, because a sampler with
// no texture behind it has no defined value (bgfxHDR.cpp, BindAmbientCube).
uniform vec4 u_cubeValid;
// Ldynamic_color.w for the sun, i.e. L_spec = u_diffuse2s(CEnvDescriptor::
// sun_color) - the exponent pbr_brdf.h:116 spends. The reference binds the SUN
// into the dynamic-light cbuffer of the combine (r4_rendertarget_phase_combine.cpp:
// 306) and reaches calc_rough through it (hmodel.h:35), so the value is the sun's
// own u_diffuse2s, not a literal. See the long note at the calc_rough block.
uniform vec4 u_sunSpec;
// ssfx_il_setup - the reference's own uniform name and vector
// (combine_1.ps:59 `uniform float4 ssfx_il_setup`), fed from the same
// r_Constant("ssfx_il_setup", &ps_ssfx_il) (Blender_Recorder_StandartBinding.cpp:
// 1012) that the port already hands the IL phase as its ao_setup. Components:
// x = resolution divisor, y = intensity, z = vibrance, w = blur
// (xrRender_console.cpp:1413-1414; the vector is read back verbatim in
// SsfxIlPass, bgfxHDR.cpp). y is the gate the producer runs under
// (r4_rendertarget_phase_combine.cpp:131-135).
uniform vec4 u_ssfx_il_setup;

// game_unpacked/shaders/r3/srgb.h:7-53
float SRGBToLinearF(float x) { return pow(max(0.0, x), 2.2); }
vec3 SRGBToLinearC(vec3 x) { return vec3(SRGBToLinearF(x.r), SRGBToLinearF(x.g), SRGBToLinearF(x.b)); }

// common_functions.h:40-47 compute_colored_ao, the albedo-aware occlusion shaping
// combine_1.ps:156 applies to the SSAO factor before hdiffuse is scaled by it (the
// Activision "multiplicative occlusion" polynomial). HLSL float3 out param ->
// explicit return.
vec3 compute_colored_ao(float ao, vec3 albedo)
{
    vec3 a = 2.0404 * albedo - 0.3324;
    vec3 b = -4.7951 * albedo + 0.6417;
    vec3 c = 2.7552 * albedo + 0.6903;

    return max(ao, ((ao * a + b) * ao + c) * ao);
}

// common_functions.h:17-21 vibrance, over the luma weights of
// anomaly_shaders.h:9 (`LUMINANCE_VECTOR float3(0.2125, 0.7154, 0.0721)`) that
// the reference's own definition dot()s against. Pulls the colour back toward
// its luminance by (1 - val). Same transcription as ssfx_bloom_combine_ps.sc.
vec3 vibrance(vec3 img, float val)
{
    float luminance = dot(img, vec3(0.2125, 0.7154, 0.0721));
    return mix(vec3(luminance), img, val);
}

// common.h:17-18 xmaterial under USE_R2_STATIC_SUN - the lobe id of the static
// sun (combine_1.ps:111). u_sunStatic selects it.
uniform vec4 u_sunStatic;
const float XMATERIAL = 0.25;

// hmodel.h:9 CUBE_MIPS - the mip the reference asks the sky cube for. The env cube
// is <sky_texture>#small.dds, a single-level 32x32 DXT1 cube (no mip chain ships
// with it), so D3D11 clamps the request to level 0, which is what the reference
// samples too.
const float CUBE_MIPS = 6.0;
// hmodel.h:81 Epsilon, the offset that keeps the three axis taps off the cube face
// borders.
const float CUBE_EPSILON = 0.001;

// hmodel.h:56-61 + :74 - the "fake remap" of the lookup direction: divide by the
// largest component (so the direction lands inside the face that dominates it),
// fold the y component around 0.999 so the top of the cube is not clamped, then
// normalise again.
vec3 cube_remap(vec3 n)
{
    vec3 r = n;
    r /= max(max(abs(r.x), max(abs(r.y), abs(r.z))), 1e-6);
    if (r.y < 0.999)
        r.y = r.y * 2.0 - 1.0;
    return normalize(r);
}

// hmodel.h:80-95 - Valve style ambient cube, ported 1:1. Three taps along the
// axes, each weighted by the squared normal component, instead of one tap along
// the normal: the weights sum to 1 for a unit normal and the blend hides the face
// seams a single tap would show. e0d (hmodel.h:84-88) and e1d (:92-96) are the
// same expression over env_s0 and env_s1; the caller lerps them.
vec3 sampleAmbientCube0(vec3 n)
{
    vec3 nSq = n * n;
    vec3 r = cube_remap(n);
    vec3 e0d = vec3(0.0);
    e0d += nSq.x * textureCubeLod(s_env0, vec3(r.x, CUBE_EPSILON, CUBE_EPSILON), CUBE_MIPS).rgb;
    e0d += nSq.y * textureCubeLod(s_env0, vec3(CUBE_EPSILON, r.y, CUBE_EPSILON), CUBE_MIPS).rgb;
    e0d += nSq.z * textureCubeLod(s_env0, vec3(CUBE_EPSILON, CUBE_EPSILON, r.z), CUBE_MIPS).rgb;
    return e0d;
}

vec3 sampleAmbientCube1(vec3 n)
{
    vec3 nSq = n * n;
    vec3 r = cube_remap(n);
    vec3 e1d = vec3(0.0);
    e1d += nSq.x * textureCubeLod(s_env1, vec3(r.x, CUBE_EPSILON, CUBE_EPSILON), CUBE_MIPS).rgb;
    e1d += nSq.y * textureCubeLod(s_env1, vec3(CUBE_EPSILON, r.y, CUBE_EPSILON), CUBE_MIPS).rgb;
    e1d += nSq.z * textureCubeLod(s_env1, vec3(CUBE_EPSILON, CUBE_EPSILON, r.z), CUBE_MIPS).rgb;
    return e1d;
}

// hmodel.h:101-102, the specular arm of the same cube pair. The two lobes share the
// texture and the remap; only the mip and the single tap along the reflection
// vector differ from the diffuse arm above.
vec3 sampleSpecCube0(vec3 dir, float mip) { return textureCubeLod(s_env0, dir, mip).rgb; }
vec3 sampleSpecCube1(vec3 dir, float mip) { return textureCubeLod(s_env1, dir, mip).rgb; }

// ---------------------------------------------------------------- material
// The reference that runs is the non-ES_PSEUDO_PBR branch (lmodel.h:110-176,
// hmodel.h:20-151): nothing in the r3 tree defines ES_PSEUDO_PBR, so the Lit_BRDF()
// call of lmodel.h:31 is not the code in play, and pbr_settings.h turns on
// USE_BURLEY_DIFFUSE / USE_GGX_SPECULAR for the parts that do run.
//
// Why no material LUT is bound here: s_material (common_samplers.h:69) is only
// sampled at lmodel.h:133, and that result is dead on this branch - the reference
// overwrites light.rgb at lmodel.h:147 and light.w at lmodel.h:151 before either is
// read. hmodel.h:114 has the mirror-image line commented out. There is therefore no
// 3D texture to create in bgfxHDR.cpp for this feature, and none is invented.

// anomaly_shaders.h:9
const vec3 LUMINANCE = vec3(0.2125, 0.7154, 0.0721);
// common_brdf.h:16-17
const float MAT_FLORA = 0.15;
const float MAT_FLORA_ELIPSON = 0.04;
// pbr_settings.h:14-30 (ENCHANTED_SHADERS_ENABLED is not defined, so ALBEDO_BOOST
// is 0.5). METALNESS_SOFTNESS is absent on purpose: the reference only uses it in
// commented-out lines (pbr_brdf.h:31, :38).
const float ALBEDO_BOOST = 0.5;
// pbr_settings.h:19
const float ALBEDO_AMOUNT = 1.00;
const float ROUGHNESS_LOW = 0.5;
const float ROUGHNESS_HIGH = 1.0;
const float ROUGHNESS_POW = 1.0;
const float SPECULAR_BASE = 0.01;
const float SPECULAR_RANGE = 1.0;
const float SPECULAR_POW = 1.0;
const float METAL_BOOST = 0.25;
const float METALNESS_THRESHOLD = 0.125;
const float PI = 3.14159265359;

// pbr_brdf.h:43-46 Soft_Light, the ternary of the reference spelled as a mix.
vec3 Soft_Light(vec3 base, vec3 blend)
{
    vec3 lo = base - (1.0 - 2.0 * blend) * base * (1.0 - base);
    vec3 hi = base + (2.0 * blend - 1.0) * (sqrt(base) - base);
    return mix(hi, lo, step(blend, vec3(0.5)));
}

// pbr_brdf.h:20-41 calc_metalness. The reference's binary metalness is the ternary
// `saturate(material_ID - 0.75 - 0.001) > 0 ? 1 : 0` and is kept as one: it must
// NOT be spelled step(), because saturate() of that expression is >= 0 for every
// material_ID, so step() would collapse the test to a constant 1 and make every
// surface metal. METALNESS_SOFTNESS is unused on purpose (commented out at
// pbr_brdf.h:31, :38).
float calc_metalness(vec4 alb_gloss, float material_ID)
{
    float metallerp = max(0.0, (material_ID * 4.0) - 0.5) / 4.0;
    float metalness = (saturate(material_ID - 0.75 - 0.001) > 0.0) ? 1.0 : 0.0;
    float metal_thres = pow(METALNESS_THRESHOLD, exp2(metallerp));
    float metal_soft = metal_thres * 0.9;
    metalness *= saturate((alb_gloss.a - (metal_thres - metal_soft)) /
                          ((metal_thres + metal_soft) - (metal_thres - metal_soft)));
    return metalness;
}

// pbr_brdf.h:50-54, needed only by calc_specular's metal arm below.
vec3 calc_albedo_boost(vec3 albedo)
{
    vec3 blend = lerp(vec3(0.5), 1.0 - dot(albedo, LUMINANCE), ALBEDO_BOOST);
    return Soft_Light(albedo, blend);
}

// pbr_brdf.h:56-76 calc_albedo, the albedo hmodel.h:33 hands to the ambient
// diffuse arm. It is NOT SRGBToLinear(alb_gloss.rgb): the raw rgb goes through
// calc_albedo_boost (Soft_Light against a luminance-weighted blend), the metal arm
// uses a screen-blend variant that strips highlights, and only then is the pair
// linearised and lerped by metalness, with ALBEDO_AMOUNT (pbr_settings.h:19, 1.00)
// as the final multiplier - a plain multiplier, not a substitute for the chain.
// The screen_contrib term is componentwise against a scalar lerp, so it is spelled
// mix(vec3(lum), screen_contrib, 0.5) here.
vec3 calc_albedo(vec4 alb_gloss, float material_ID)
{
    float metalness = calc_metalness(alb_gloss, material_ID);

    vec3 albedo = calc_albedo_boost(alb_gloss.rgb);

    vec3 screen_contrib = albedo;
    screen_contrib = (1.0 - (1.0 - screen_contrib) * (1.0 - screen_contrib)) -
                     mix(vec3(dot(screen_contrib, LUMINANCE)), screen_contrib, 0.5);

    albedo = SRGBToLinearC(albedo);
    screen_contrib = SRGBToLinearC(screen_contrib);

    vec3 albedo_metal = screen_contrib;

    return saturate(lerp(albedo, albedo_metal, metalness) * ALBEDO_AMOUNT);
}

// pbr_brdf.h:78-108 calc_specular, complete.
vec3 calc_specular(vec4 alb_gloss, float material_ID)
{
    float metalness = calc_metalness(alb_gloss, material_ID);

    vec3 specular = vec3(SPECULAR_BASE);
    vec3 specular_metal = calc_albedo_boost(alb_gloss.rgb);
    specular_metal = SRGBToLinearC(specular_metal);

    material_ID = saturate(material_ID * 1.425);
    alb_gloss.a = sqrt(alb_gloss.a);

    float specular_boost = (material_ID * 2.0 - 1.0) + (alb_gloss.a * 2.0 - 1.0);
    specular_boost = exp2(SPECULAR_RANGE * specular_boost);
    specular_boost = pow(specular_boost, SPECULAR_POW);

    specular *= specular_boost;

    return saturate(lerp(specular, specular_metal, metalness));
}

// pbr_brdf.h:110-122 calc_rough, the roughness the ambient cube is filtered with
// (hmodel.h:39, :44, :78) and the roughness Amb_BRDF integrates against.
// Ldynamic_color.w is a parameter, not a constant, because in the reference the
// combine binds the SUN into the dynamic-light cbuffer
// (r4_rendertarget_phase_combine.cpp:306) and calc_rough is reached from hmodel.h:
// 35 through that same cbuffer - so the exponent it computes is the sun's own
// u_diffuse2s, not a literal.
//
// That alpha is L_spec = u_diffuse2s(L_clr); with its method-0 arm and the
// reference console defaults ps_r2_gloss_min = 0.0f / ps_r2_gloss_factor = 0.001f
// (xrRender_console.cpp:373-374) it is
//     v   = (r + g + b) / 3
//     out = 0.0 + 0.001 * (v < 1 ? v^(2/3) : v)
// i.e. ~1e-3 for any sun colour of magnitude 1, NOT 1.0. It reaches the shading
// twice, and both times hard:
//   pbr_brdf.h:116  roughpow = 0.5 / max(0.001, 1 - Ldynamic_color.w)
//                   -> 0.5 / 0.999 ~= 0.5, not 0.5 / max(0.001, 0) = 500.
//                   500 saturates to 0 for every gloss below 1, so calc_rough
//                   returned 0 (a mirror) everywhere and the whole ambient specular
//                   arm ran at RoughMip = CUBE_MIPS - CUBE_MIPS = 0, i.e. the
//                   sharpest cube level.
//   lmodel.h:116     spec *= Ldynamic_color.w then :120 SRGBToLinear(spec)
//                   -> the sun's specular lobe scaled by ~1e-3 before the gamma.
float calc_rough(vec4 alb_gloss, float material_ID, float Ldynamic_w)
{
    float metalness = calc_metalness(alb_gloss, material_ID);
    alb_gloss.a = pow(alb_gloss.a, ROUGHNESS_POW - (metalness * METAL_BOOST));
    float roughpow = 0.5 / max(0.001, 1.0 - Ldynamic_w);
    float rough = pow(lerp(ROUGHNESS_HIGH, ROUGHNESS_LOW, alb_gloss.a), roughpow);
    return saturate(rough * rough);
}

// pbr_brdf.h:176-182, the DICE roughness blend of the reflection vector back toward
// the normal - it is what keeps a rough surface from sampling a mirror direction in
// the cube.
vec3 getSpecularDominantDir(vec3 N, vec3 R, float roughness)
{
    float smoothness = saturate(1.0 - roughness);
    float lerpFactor = smoothness * (sqrt(smoothness) + roughness);
    return lerp(N, R, lerpFactor);
}

// pbr_brdf_ggx.h:58-66 EnvBRDFApprox, the UE4 fit pbr_brdf.h:281 selects through
// USE_GGX_SPECULAR.
vec2 EnvBRDFApprox(float Roughness, float NoV)
{
    const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);
    const vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    vec4 r = Roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * NoV)) * r.x + r.y;
    return vec2(-1.04, 1.04) * a004 + r.zw;
}

// pbr_brdf_ggx.h:110-124 EnvGGX, the Amb_Specular of pbr_brdf.h:279-286.
vec3 EnvGGX(vec3 f0, float rough, float nDotV)
{
    vec3 f90Atten = saturate(50.0 * f0);
    vec2 AB = EnvBRDFApprox(rough, nDotV);
    return (f0 * AB.x + AB.y * f90Atten);
}

// pbr_brdf.h:262-268 EnvBurley, the Amb_Diffuse of pbr_brdf.h:270-277 through
// USE_BURLEY_DIFFUSE.
float EnvBurley(float roughness, float NV)
{
    float d0 = 0.97619 - 0.488095 * pow(1.0 - NV, 5.0);
    float d1 = 1.55754 + (-2.02221 + (2.56283 - 1.06244 * NV) * NV) * NV;
    return lerp(d0, d1, roughness);
}

// pbr_brdf.h:288-309 Amb_BRDF, ported whole (albedo arm included) so it can be diffed
// against the reference line by line. hmodel.h:145 passes the literal 0 as albedo,
// so the diffuse arm of line :294-295 is multiplied by zero and the result is the
// specular arm alone - which is exactly why hmodel.h:147 has to add env_d*albedo
// back separately.
vec3 Amb_BRDF(float rough, vec3 albedo, vec3 f0, vec3 env_d, vec3 env_s, vec3 V, vec3 N)
{
    float DotNV = dot(N, V);
    float nDotV = max(1e-5, DotNV);

    vec3 diffuse_term = vec3(EnvBurley(rough, nDotV));
    diffuse_term *= env_d * albedo;

    vec3 specular_term = EnvGGX(f0, rough, nDotV);
    specular_term *= env_s;

    float horizon = saturate(DotNV * 2.0);
    horizon *= horizon;
    specular_term *= horizon;

    return diffuse_term + specular_term;
}

void main()
{
    vec2 tc = v_texcoord0;
    vec4 D = texture2D(s_diffuse, tc);
    vec3 P = texture2D(s_position, tc).xyz;
    vec4 G = texture2D(s_gbuf, tc);

    // combine_1.ps:178 draws the pass with the accumulator phase's stencil
    // (r4_rendertarget_phase_accumulator.cpp:53, D3DCMP_LESSEQUAL, 0x01 - "stencil
    // should be >= 1"), so hmodel only ever runs on pixels a G-buffer writer
    // covered. bgfx has no stencil, and the position G-buffer carries the same
    // test: sky and clouds never write attachment 1 (bgfxHDR::BindScene), so P
    // stays 0 there. The ambient target is cleared to zero and this pass does not
    // blend, so writing nothing is the same value - and it keeps the unproject at
    // hmodel.h:53 (v2Pnt = mul(m_inv_V, normalize(P))) away from a NaN that the
    // ambient specular would otherwise hand to the sum.
    if (dot(P, P) < 1e-6)
    {
        gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    // gbuffer_stage.h:59-65, :83-86 and :88-93 - the reference unpack stage. The
    // material id is the `float mtl = P.w` of combine_1.ps:106 and is what hmodel's
    // `m` is below; it is per-pixel, not the constant it would be with a static sun.
    vec3 N = gbuf_unpack_normal(G.xy);
    float hemi = gbuf_unpack_hemi(G.w);
    float mtl = gbuf_unpack_mtl(G.w);

    // combine_1.ps:128-159, the SSAO member of the combine. In the reference the
    // factor is either computed inline by calc_ssao() (combine_1.ps:148) or read out
    // of the buffer phase_ssao wrote (blender_combine.cpp:42), and either way it is
    // the same kernel; this port runs the separate pass (ssao_calc_ps.sc) and samples
    // it here. combine_1.ps:156 runs it through compute_colored_ao with the *raw*
    // G-buffer albedo (D.xyz, still gamma space - combine_1.ps:88), not the
    // linearised one, and only under SSAO_QUALITY, which the reference build always
    // defines (r4.cpp:1365-1371, ps_r_ssao = 3).
    vec3 occ = compute_colored_ao(texture2D(s_occ, tc).x, D.rgb);

    // The G-buffer diffuse the reference hands to hmodel as alb_gloss: combine_1.ps:
    // 88 D = float4(gbd.C, gbd.gloss), i.e. rgb + the gloss channel the writers pack
    // (def_gloss for solid/particle/skin, G for terrain, S.gloss for grass).
    // combine_1.ps:95-103, the distance gloss fix for flora. The branch is LIVE:
    // the only definition of SSFX_NEWGLOSS in the reference tree is
    // r3/check_screenspace_NEWGLOSS.h (a standalone header), and the header
    // combine_1.ps:8 actually pulls in is check_screenspace.h, which defines
    // SSFX_SSR alone. Nothing in the R4 sources defines SSFX_NEWGLOSS, so
    // `#ifndef SSFX_NEWGLOSS` is true and the fix runs.
    //
    // In the reference it sits in combine_1.ps, ahead of hmodel() at :164, and it
    // scales the same D.a this pass samples - so folding it in here reproduces it
    // for the ambient half this pass owns. The reference's own test is
    // `abs(P.w - MAT_FLORA) <= 0.05` - 0.05, not MAT_FLORA_ELIPSON - and it runs on
    // the RAW gbd.mtl (combine_1.ps:87, :106 re-reads it), so no terrain remap.
    // P.z is the view-space depth both are taken from (combine_1.ps:88/:194).
    vec4 alb_gloss = D;
    if (abs(mtl - MAT_FLORA) <= 0.05)
    {
        float fAtten = 1.0 - smoothstep(0.0, 50.0, P.z); // combine_1.ps:100
        alb_gloss.a *= fAtten * fAtten; // combine_1.ps:101
    }

    // hmodel.h:27-33 - the material id is first clobbered for terrain and only then
    // does calc_albedo see it, so the ambient albedo runs at the terrain's 0 id.
    float lobeMtl = (u_sunStatic.x > 0.5) ? XMATERIAL : mtl;
    float mAmbient = (abs(lobeMtl - 0.95) <= 0.04) ? 0.0 : lobeMtl;

    // hmodel.h:33 - `float3 albedo = calc_albedo(alb_gloss, m);`, the value
    // hmodel.h:147 adds as `env_d*(albedo*1.0f)`. NOT SRGBToLinear(D.rgb): the
    // reference applies calc_albedo_boost and the metal-lerp from
    // pbr_brdf.h:56-76 first, so the plain linearisation the port used to take
    // here deviated from the reference ambient diffuse everywhere.
    vec3 albedo = calc_albedo(alb_gloss, mAmbient);

    // hmodel.h:47-48 - nw = normalize(mul(m_inv_V, normal)), world space, the space
    // the ambient cube is oriented in.
    vec3 nw = mul(u_invView, vec4(N, 0.0)).xyz;
    vec3 cubeD = mix(sampleAmbientCube0(nw), sampleAmbientCube1(nw), u_ambient.w);
    // No cube on this level: fall back to the constant the port used before the
    // ambient cube was bound (the cube replaced by 1).
    cubeD = mix(vec3(1.0), cubeD, u_cubeValid.x);
    // hmodel.h:118 env_col, :121 env_d *= env_col, :125 env_d *= light.xxx,
    // :130 env_d += L_ambient, :133 env_d = SRGBToLinear(env_d). hmodel.h:109/:113
    // set all four components of `light` to hscale (h = the G-buffer hemi).
    vec3 env_d = SRGBToLinearC(cubeD * u_hemiColor.rgb * hemi + u_ambient.rgb);

    // ----- ambient specular: hmodel.h:39-44, :64-78, :101-106, :121-134
    // The reflection vector, in the same space as the normal it is reflected about.
    // hmodel.h:52-53 is two lines, and both matter:
    //     Pnt     = normalize(Pnt);
    //     v2Pnt   = mul(m_inv_V, Pnt);
    // combine_1.ps:166 hands hmodel the view-space P, so hmodel.h:53 unprojects it -
    // and v2Pnt is WORLD space from there on: hmodel.h:64 reflects it against nw (the
    // unprojected normal of hmodel.h:48), and hmodel.h:145 hands -v2Pnt to Amb_BRDF
    // as the V of the N.V pair. Keeping P itself - a view-space vector - reflects the
    // world normal in a view-space view vector and then measures dot(N, V) across two
    // different spaces, so the whole ambient-specular arm would be computed from a
    // reflection direction the surface never has.
    vec3 v2Pnt = mul(u_invView, vec4(normalize(P), 0.0)).xyz;
    // hmodel.h:64 - reflect(view vector, world normal), then the identical remap +
    // renormalise pair the diffuse taps use (hmodel.h:66-75).
    vec3 vreflect = reflect(v2Pnt, nw);
    vec3 vreflectRemap = normalize(cube_remap(vreflect));

    // hmodel.h:35, :39 - the roughness, and hmodel.h:44 the mip it filters the cube
    // with. calc_rough reads the raw gloss of alb_gloss, not the linearised spec the
    // light model makes.
    float roughCube = calc_rough(alb_gloss, mAmbient, u_sunSpec.x);
    float roughMip = CUBE_MIPS - ((1.0 - roughCube) * CUBE_MIPS);

    // hmodel.h:78 - blend the reflection vector toward the normal by roughness so a
    // rough surface stops sampling a mirror direction.
    vreflectRemap = getSpecularDominantDir(normalize(cube_remap(nw)), vreflectRemap, roughCube);

    // hmodel.h:101-102, :106 - the same two cubes, one tap along the reflection
    // direction at the roughness mip instead of the three diffuse taps, lerped with
    // env_color.w.
    vec3 cubeS = mix(sampleSpecCube0(vreflectRemap, roughMip),
                     sampleSpecCube1(vreflectRemap, roughMip), u_ambient.w);
    cubeS = mix(vec3(1.0), cubeS, u_cubeValid.x);
    // hmodel.h:121-134 - the same tint / scale / add / linearise chain env_d went
    // through. hmodel.h:113 sets all four components of `light` to hscale (h = the
    // G-buffer hemi) and hmodel.h:126 spends light.www, so env_s is scaled by hscale,
    // not by hspec: hmodel.h:110 computes hspec and hmodel.h:150 then throws it away
    // ("do not use hspec at all").
    vec3 env_s = SRGBToLinearC(cubeS * u_hemiColor.rgb * hemi + u_ambient.rgb);

    // hmodel.h:28 / :145 - m_flora, the `env_s * !m_flora` of the Amb_BRDF call:
    //     bool m_flora = abs(m - 0.15) <= 0.04;
    //     Amb_BRDF(roughCube, 0, specular, env_d, env_s * !m_flora, -v2Pnt, nw)
    // The test is against the per-pixel material id, so it is only reachable now that
    // the id comes out of the G-buffer: for the grass class (0.15, deffer_grass.ps:
    // 101) it is true and the whole ambient specular is zeroed.
    bool m_flora = abs(mAmbient - MAT_FLORA) <= MAT_FLORA_ELIPSON;
    // hmodel.h:145 - the BRDF itself. albedo is the literal 0 of the reference, so
    // its diffuse arm drops out and the result is the specular arm alone.
    vec3 f0Ambient = calc_specular(alb_gloss, mAmbient);
    vec3 ambientSpecular = Amb_BRDF(roughCube, 0.0, f0Ambient, env_d,
                                    m_flora ? vec3(0.0) : env_s, -v2Pnt, nw);

    // hmodel.h:143, :146 - the ambient's own copy of the gloss channel (no
    // Ldynamic_color.w factor on this side): spec = SRGBToLinear(alb_gloss.w), i.e.
    // the packed D.a the writers store, plus the reference's spec*2 gain.
    float specAmbient = SRGBToLinearF(D.a);
    // hmodel.h:145-147, assembled in the reference's own order:
    //     hdiffuse = float4(Amb_BRDF(roughCube, 0, specular, env_d, env_s*!m_flora,
    //                                 -v2Pnt, nw), 0);
    //     hdiffuse *= spec*2.0f;
    //     hdiffuse += float4(env_d*(albedo*1.0f), 0);
    // so the BRDF half is scaled by spec*2 and the env_d*albedo half is added on top
    // unscaled - the sum of the two is the reference's hdiffuse.
    vec3 hdiffuse = ambientSpecular * (specAmbient * 2.0) + env_d * albedo;

    // combine_1.ps:168-181 - the SSFX indirect-light member of the combine, in the
    // reference's own slot: after hmodel() at :166 and before `hdiffuse *= occ` at
    // :183, so it scales the same hdiffuse the SSAO factor then scales.
    //     float3 IL_sample = ssfx_il.Sample(smp_linear, I.tc0 / ssfx_il_setup.x).rgb;
    //     IL_sample *= 1.0f / (1.0 + IL_sample);
    //     IL_sample = vibrance( IL_sample, ssfx_il_setup.z );
    //     hdiffuse *= lerp(1.0f, IL_sample * (30.0f * ssfx_il_setup.y), IL_sample);
    // I.tc0 is the plain screen uv, the same coordinate combine_1.ps:133 reads
    // s_occ with - no reprojection, the 1/scale division is the only mapping.
    vec3 IL_sample = texture2D(ssfx_il, tc / u_ssfx_il_setup.x).rgb;
    // Lower highs ~ higher lows (combine_1.ps:173).
    IL_sample *= 1.0f / (1.0f + IL_sample);
    IL_sample = vibrance(IL_sample, u_ssfx_il_setup.z);
    // The factor is the reference's own: lerp(1, IL*30*intensity, IL) - note that
    // intensity 0 does NOT make it neutral (lerp(1, 0, IL) == 1 - IL), which is why
    // the C++ binds the black 1x1 instead of relying on the vector.
    hdiffuse *= mix(vec3(1.0), IL_sample * (30.0f * u_ssfx_il_setup.y), IL_sample);

    // combine_1.ps:183 - `hdiffuse *= occ`. It is the WHOLE hdiffuse the factor
    // multiplies, not only the env_d*albedo half of it: by the time this line runs,
    // hdiffuse holds both products of hmodel.h:146-147. The commented-out
    // `//hspecular *= occ` of combine_1.ps:185 is about that second output, not about
    // the BRDF term inside hdiffuse, so the ambient specular in this sum is occluded
    // too.
    hdiffuse *= occ;

    gl_FragColor = vec4(hdiffuse, 1.0);
}
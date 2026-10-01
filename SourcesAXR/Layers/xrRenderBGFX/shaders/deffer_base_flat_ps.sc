$input v_texcoord0, v_texcoord1, v_viewPos, v_viewNormal, v_hemi, v_tcdbump

#include <bgfx_shader.sh>
#include <gbuf_pack.h>

uniform vec4 u_alphaCtrl;
uniform vec4 u_sunStatic;
uniform vec4 u_fogParams;
uniform vec4 u_fogColor;
// 1 while a level lightmap is bound for this draw, 0 otherwise. The reference
// makes the same choice at shader-compile time instead of per draw:
// uber_deffer.cpp:16-24 recognises a material whose third texture starts with
// "lmap", :113-117 then defines USE_LM_HEMI, and the writer it picks is
// deffer_*_lmh_* rather than deffer_*. bgfx compiles one program for the whole
// world pass, so the permutation travels as this uniform.
uniform vec4 u_lmapValid;

SAMPLER2D(u_texture, 0);
// The level lightmap: the AXR `s_hemi` of deffer_base_flat.ps:23, i.e.
// CBlender_Compile::L_textures[2] (uber_deffer.cpp:182-185 / :211). Sampler
// stage 1, the next free stage after the diffuse, on the terrain path the mask
// - the two never share a draw.
SAMPLER2D(u_lmap, 1);
// The detail texture of the USE_TDETAIL permutation - the AXR `s_detail` of
// common_samplers.h:24, sampled at deffer_base_flat.ps:17
//     D.rgb = 2*D.rgb * s_detail.Sample( smp_base, I.tcdbump ).rgb;
// Sampler stage 2, the next free stage after the lightmap: it is a THIRD
// sampler in R4 too (s_base = 0, s_hemi = 1, s_detail = 2, common_samplers.h:
// 12/:24/:27), and the terrain draw that shares this program never binds it,
// so stage 2 stays free for it exactly as stage 1 does for the lightmap.
// The companion vertex stage of that permutation is deffer_base_flat_d_vs.sc,
// which writes v_tcdbump; without USE_TDETAIL on the pixel side the fetch is
// still issued unconditionally (implicit derivatives are undefined in
// non-uniform control flow) and discarded by the mix below.
SAMPLER2D(u_detail, 2);

// dx = dt_params.x - the R4 global detail_scaler
// (Blender_Recorder_StandartBinding.cpp:1035 r_Constant("dt_params",
// detail_scaler)), the same uniform deffer_base_flat_d_vs.sc multiplies the
// base uv by. 1.0 is the identity, i.e. "no detail texture": D.rgb * 2*1 = D.rgb
// only if the fetch is 1, and the fallback below takes the else branch instead,
// so the identity case never relies on the texture being bound white.
uniform vec4 u_dtParams;

// xmaterial with USE_R2_STATIC_SUN (common.h:17-18) = float(1.0h/4.h). The
// static and decal classes share it in the reference - `float ms = xmaterial`
// at deffer_base_flat.ps:21 and deffer_base_aref_flat.ps:72 - and it is the
// pos.w both pack with (deffer_base_flat.ps:54, deffer_base_aref_flat.ps:92-95),
// so 0.25 goes into the G-buffer here and the resolve reads it back with
// gbuf_unpack_mtl (gbuffer_stage.h:88-93) instead of assuming it.
const float GBUF_MTL = 0.25;

void main()
{
    vec4 c = texture2D(u_texture, v_texcoord0);
    if (u_alphaCtrl.y > 0.5 && c.a < u_alphaCtrl.x)
        discard;
    // deffer_base_flat.ps:8-9
    //   float3 D = tbase( I.tcdh );    // IN: rgb.a
    // plus deffer_base_flat.ps:15-18, the USE_TDETAIL detail modulation:
    //   #ifdef USE_TDETAIL
    //   D.rgb = 2*D.rgb * s_detail.Sample( smp_base, I.tcdbump ).rgb;
    //   #endif
    // The reference makes that choice at shader-compile time, this port per draw
    // through u_dtParams.x - the same substitution the lightmap gets through
    // u_lmapValid.x above (deffer_base_flat.ps:22-27). Sampled unconditionally
    // and mixed afterwards, because texture2D takes implicit derivatives and
    // those only exist in uniform control flow. With nothing bound at stage 2
    // the fetch is 0, and u_dtParams.x = 1.0 reproduces the no-detail branch
    // exactly.
    vec4 det = texture2D(u_detail, v_tcdbump);
    c.rgb = (u_dtParams.x > 0.5) ? (2.0 * c.rgb * det.rgb) : c.rgb;
    // Forward fog removed: screenspace fog in combine is the single layer
    // (as in Anomaly); keeping both gives 2f-f^2 overfog.
    // gl_FragData[0] instead of gl_FragColor: once the PS declares a second
    // output shaderc stops emitting the gl_FragColor/SV_TARGET0 alias.
    // deffer_base_flat.ps:54 float4(D.rgb, def_gloss): the albedo alpha is the
    // gloss byte (common_defines.h:6, 2/255), not the diffuse alpha.
    gl_FragData[0] = vec4(c.rgb, 2.0 / 255.0);
    // Position G-buffer (Anomaly gbuf position): view-space position shifted by
    // half the virtual height along the pixel normal, deffer_base_flat.ps:54
    // I.position.xyz + Ne.xyz*def_virtualh/2.h (common_defines.h:9, 0.05/2).
    gl_FragData[1] = vec4(v_viewPos + normalize(v_viewNormal) * 0.025, 1.0);
    // Packed G-buffer, AXR f_deffer::position (gbuffer_stage.h:7):
    // XY = packed normal, Z = view-space z, W = hemi.
    //
    // The hemi is the per-vertex I.Nh.w the vertex stage passes in v_hemi, the
    // value the reference builds at deffer_base_flat.vs:25
    //     O.position = float4(Pe, I.Nh.w);
    // and reads back unchanged at deffer_base_flat.ps:41
    //     float h = I.position.w;
    // - the ambient/sky byte the level compiler baked into the mesh, so walls
    // and back-lit foliage no longer collapse to L_ambient with the up factor.
    //
    // USE_LM_HEMI takes priority over it, deffer_base_flat.ps:22-27: with a level
    // lightmap bound the hemi is get_hemi(lm) and I.position.w is never read.
    // get_hemi (common_functions.h:129-137) is lm.a unless USE_SHOC_MODE is
    // defined, and nothing in the r3 tree defines it - so the lightmap hemi is
    // the lightmap's alpha channel, the baked indirect light the level compiler
    // wrote there. That is the same value hmodel.h:109 spends as `hscale`
    // (env_d *= light.xxx, hmodel.h:125), so the level's baked lighting reaches
    // the resolve through exactly the ambient term the reference drives it
    // through, and nothing else has to change downstream.
    //
    // The reference makes that choice at shader-compile time, the port
    // per draw through u_lmapValid.x (see the uniform above), so the select is a
    // mix with the lightmap on top.
    //
    // The sampler is smp_rtlinear - RT filtering, i.e. linear inside the tile and
    // REPEAT across tiles (common_samplers.h), which is what the lightmap needs:
    // the uv runs over the whole texture (unpack_tc_lmap maps [-1..1] to [0..1],
    // common_functions.h:112) and its outer border is the level's ambient
    // falloff, so it must wrap, not clamp (uber_deffer.cpp:211's D3DTADDRESS_*
    // for the DX9 path is CLAMP, but the DX10 path it is paired with there,
    // C.r_dx10Texture, leaves the sampler state alone - see
    // Blender_Recorder_StandartBinding for the smp_rtlinear default).
    // Sampled unconditionally and selected afterwards, because texture2D takes
    // implicit derivatives and those are only defined in uniform control flow.
    // With nothing bound at stage 1 the fetch is 0 and u_lmapValid.x is 0, so
    // the mix reproduces the fallback exactly.
    vec4 lm = texture2D(u_lmap, v_texcoord1);
    float hemi = mix(v_hemi, lm.a, u_lmapValid.x);
    // deffer_base_flat.ps:51/:54 float4(..., ms): ms = xmaterial normally, and
    // under USE_R2_STATIC_SUN ms = get_sun(lm) with a lightmap (lm.g,
    // common_functions.h:139-145) else ms = I.tcdh.w, which the current r3 VS
    // writes as tc.y (deffer_base_flat.vs: O.tcdh = float4(tc.xyyy), the
    // I.color.w variant commented out). The resolve reads the channel back as
    // mtl-or-sun (combine_1.ps:86/:106/:109).
    float ms = GBUF_MTL;
    if (u_sunStatic.x > 0.5)
        ms = (u_lmapValid.x > 0.5) ? lm.g : v_texcoord0.y;
    gl_FragData[2] = gbuf_pack_gbuffer(normalize(v_viewNormal), v_viewPos.z, hemi, ms);
}

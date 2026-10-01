// AXR r3/deffer_terrain_flat_d.vs - the USE_TDETAIL terrain writer, v2p_bumped.
//
//   #define USE_TDETAIL
//   #include "common.h"
//   v2p_bumped main( v_in I ) { ... }
//
// Four of the seven members v2p_bumped declares (common_iostructs.h:297-308)
// are produced here and the port carried only part of it: M1/M2/M3, tcdbump,
// lmh and RDrops were all missing. They are added below, verbatim from the
// reference, with the uniform each one needs.
//
// The port's own substitutions, unchanged from before and documented at their
// use sites: the CPU vertex repack has already applied unpack_tc_base
// (common_functions.h:89-92) and unpack_tc_lmap (common_functions.h:112), so
// a_texcoord0 is the reference's `tc` and a_texcoord1 is the reference's `I.lmh`;
// and I.Nh.w arrives as a_normal.w, the D3DCOLOR alpha byte
// (bgfxRenderCompat.cpp:1298-1308).

$input a_position, a_normal, a_tangent, a_bitangent, a_texcoord0, a_texcoord1
$output v_texcoord0, v_texcoord1, v_viewPos, v_viewNormal, v_hemi, v_tcdbump, v_M1, v_M2, v_M3, v_RDrops
#include <bgfx_shader.sh>
#include <gbuf_pack.h>

// deffer_terrain_flat_d.vs:35
//     float3 N = unpack_bx4(I.Nh) * normal_strength_params.z;
// normal_strength_params.z is the R4 global normal-strength scalar,
// r_Constant("normal_strength_params", &normal_strength_params) at
// Blender_Recorder_StandartBinding.cpp:1026, fed from CEngineDevice
// ::normal_strength_params - the "Normal settings" block. Only .z is read, and
// only for the N row: T and B (lines 36-37) are unscaled, so this scales the
// detail-normal perturbation without touching the surface frame.
uniform vec4 u_normalStrength;

// deffer_terrain_flat_d.vs:58
//     O.tcdbump = O.tcdh * dt_params;    // dt tc
// `dt_params` has no declaration in the r3 tree - it is an implicitly bound R4
// global, r_Constant("dt_params", detail_scaler) at
// Blender_Recorder_StandartBinding.cpp:1035, the per-frame xy repeat the detail
// textures are tiled at. xy is the value; .zw is dropped by the assignment into
// tcdbump's float2.
uniform vec4 u_dtParams;

void main()
{
    vec4 viewPos = mul(u_modelView, vec4(a_position, 1.0) );
    gl_Position = mul(u_modelViewProj, vec4(a_position, 1.0) );
    // deffer_terrain_flat_d.vs:22  O.tcdh = float4(tc.xyyy);
    // `tc` is unpack_tc_base(I.tc, I.T.w, I.B.w) (line 15), i.e. the base-map uv
    // with the du/dv half-texel offset; the port's CPU repack has already applied
    // that scaling to a_texcoord0.
    v_texcoord0 = a_texcoord0;
    // deffer_terrain_flat_d.vs:61-63
    //     #ifdef USE_LM_HEMI
    //         O.lmh = unpack_tc_lmap( I.lmh );
    //     #endif
    // v2p_bumped::lmh is TEXCOORD6 (common_iostructs.h:307-309). Here it is
    // v_texcoord1, the varying this port already spends on the lightmap uv:
    // unpack_tc_lmap (common_functions.h:112) is the /32768 the CPU repack has
    // already applied to a_texcoord1 (bgfxRenderCompat.cpp s_worldTerrainLayoutDesc),
    // so the two are the same number by a different route. deffer_terrain_mid_flat.ps
    // has no USE_LM_HEMI arm - the terrain lightmap path is deffer_terrain_low_flat.ps -
    // but the coordinate has to be in the interpolator for the bumped arm to have it.
    v_texcoord1 = a_texcoord1;
    // Position G-buffer: view-space position, consumed by combine_ps (AXR gbuf P.xyz).
    // deffer_terrain_flat_d.vs:20/:23
    //     float3 Pe = mul( m_WV, w_pos );
    //     O.position = float4( Pe, hemi );
    v_viewPos = viewPos.xyz;
    // Terrain is flat shaded in the reference's mid writer too:
    // deffer_terrain_mid_flat.ps:56 packs I.N straight into the G-buffer. N below
    // is the one the TBN rows rotate, so this is the un-perturbed geometric
    // normal - the same value the previous version of this file wrote.
    // deffer_terrain_flat_d.vs:32-34
    //     I.Nh = unpack_D3DCOLOR(I.Nh);
    //     I.T  = unpack_D3DCOLOR(I.T);
    //     I.B  = unpack_D3DCOLOR(I.B);
    // a_normal/a_tangent/a_bitangent carry the D3DCOLOR bytes verbatim from the
    // source vertex declaration in BGRA order, so the .zyx swizzle IS the
    // reference's unpack_D3DCOLOR (common_functions.h:114) - see gbuf_pack.h.
    vec3 N = unpack_bx4(a_normal.zyx);
    vec3 T = unpack_bx4(a_tangent.zyx);
    vec3 B = unpack_bx4(a_bitangent.zyx);
    // deffer_terrain_flat_d.vs:35, the only place normal_strength_params.z is read.
    N = N * u_normalStrength.z;
    vec3 Nw = normalize(unpack_bx2(a_normal.zyx));
    v_viewNormal = mul((mat3)u_modelView, Nw);
    // deffer_terrain_flat_d.vs:16/:23  float hemi = I.Nh.w; O.position = float4(Pe, hemi);
    // read back as D.w at deffer_terrain_mid_flat.ps:53 / deffer_impl_flat.ps:208.
    // The reference reads it before the unpack_D3DCOLOR/unpack_bx4 above, but
    // unpack_D3DCOLOR is a bgra swizzle (common_functions.h:114) so .w is the same
    // byte either way, and a_normal arrives as 4xUINT8 normalized
    // (bgfxRenderCompat.cpp:1185), i.e. already in 0..1.
    v_hemi = a_normal.w;
    // deffer_terrain_flat_d.vs:57-59, the line this file is named for:
    //     #ifdef USE_TDETAIL
    //         O.tcdbump = O.tcdh * dt_params;    // dt tc
    //     #endif
    // x and y of the reference's float4 product are what tcdbump's float2 takes;
    // .z/.w are dropped by the assignment.
    v_tcdbump = v_texcoord0 * u_dtParams.xy;
    // deffer_terrain_flat_d.vs:29-55 - the tangent-to-eye transform:
    //     // TangentToEyeSpace = object2eye * tangent2object
    //     //                  = object2eye * transpose(object2tangent)
    //     //                    (the inverse of a rotation is its transpose)
    //     float3x3 xform = mul( (float3x3)m_WV, float3x3(
    //         T.x, B.x, N.x,
    //         T.y, B.y, N.y,
    //         T.z, B.z, N.z ) );
    //     // The pixel shader operates on the bump-map in [0..1] range; remap this
    //     // range in the matrix, anyway we are pixel-shader limited :)
    //     O.M1 = xform[0]; O.M2 = xform[1]; O.M3 = xform[2];
    // The literal float3x3(...) above builds the matrix ROW-major, i.e. its
    // constructor arguments are its columns - so the first argument triple
    // (T.x, B.x, N.x) is COLUMN 0. The comment above the shader says the matrix
    // meant is object2eye * transpose(object2tangent), and xform[0]/[1]/[2] are
    // then the ROWS of that product, which the reference feeds to the pixel stage
    // as v2p_bumped::M1/M2/M3 (common_iostructs.h:302-304) - that is the shape the
    // rows below carry, verbatim, rather than a transposed-by-reading-it-differently
    // variant.
    mat3 xform = mul((mat3)u_modelView, mat3(T.x, B.x, N.x,
                                             T.y, B.y, N.y,
                                             T.z, B.z, N.z));
    v_M1 = xform[0];
    v_M2 = xform[1];
    v_M3 = xform[2];
    // v2p_bumped::RDrops, common_iostructs.h:305, TEXCOORD7 - the HUD raindrops
    // coordinate. Unlike deffer_model_hud_flat.vs:38-42, which fills it
    //     O.RDrops.xyz = I.P;      (or psp, the camera-relative variant)
    //     O.RDrops.w   = Nw.y;     // Normal-Y [ World Space ]
    // deffer_terrain_flat_d.vs NEVER assigns it - the member is in the struct and
    // no terrain writer reads it (the only readers are deffer_base_hud_flat.ps:17
    // and deffer_base_hud_bump.ps:17, the HUD base class). This is an unwritten
    // interpolator in the reference, and zeros are the port's spelling of that:
    // the declared default in varying.def.sc is vec4(0), so the two agree, and
    // ssfx_hud_raindrops is never handed an unwritten coordinate here.
    v_RDrops = vec4(0.0, 0.0, 0.0, 0.0);
}
$input v_texcoord0

#include <bgfx_shader.sh>

// AXR r3/depth_downs.ps, 1:1. The pixel stage of element 1 of CBlender_SSAO_noMSAA
// (archive_sourse/Layers/xrRenderPC_R4/blender_ssao.cpp:34, r_Pass "combine_1" /
// "depth_downs", the comment at :31 reading "depth downsample for HBAO"). It is the
// half-resolution depth target HBAO then reads; the VS is combine_1_vs.sc.
//
// Reference body, r3/depth_downs.ps:11-58, in the branch the live build compiles.
// Which branch that is follows r4.cpp:1172-1215: HDAO (the #define at :1174) is the
// only thing that selects the `P.zzzz + g_fHDAOZDispScale * gbd.N.zzzz` output or the
// `float4(0,0,0,1)` bail, and SSAO_OPT_DATA - the sole thing that selects between the
// two inner arms - is defined only inside `if (o.ssao_hbao)` (r4.cpp:1188-1198).
// With HDAO and HBAO both off, which is the default and the state this port runs
// (ssfx_ao_ps.sc: the port draws ssfx_ao, not HBAO), SSAO_OPT_DATA is undefined, so
// `#if SSAO_OPT_DATA == 2` evaluates as `#if 0 == 2` and the else arm runs:
//
//   gbd = gbuffer_load_data( GLD_P(I.tc0.xy, I.pos2d, ISAMPLE) );
//   return float4( gbd.P.zzzz );
//
// That is what is transcribed here.
//
// The four half-texel fetches above it (depth_downs.ps:15-18, at
// I.tc0.xy +/- 0.5f * pos_decompression_params2.zw and the two mixed-sign corners),
// the nearest-of-four selection (:20-26) and the `P = float4(gbd.P, gbd.mtl)` (:29)
// cannot reach the output in this configuration: P is read only by the two arms of
// the `#if SSAO_OPT_DATA == 2` split that the build does not take, and gbd itself is
// overwritten by the centre fetch of the else arm. They are therefore not repeated
// here, on the same argument ssao_calc_ps.sc records for ssao_calc.ps:27-50 - the
// selection result is never read, so the three extra fetches cannot change the value
// that is written. Should HBAO ever be turned on the way r4.cpp:1188-1198 spells it,
// the four taps and the nearest-of-four select have to come back with it.
//
// gbuffer_load_data's view-space reconstruction
// (gbd.P = float3(P.z * (pos2d * pos_decompression_params.zw - pos_decompression_params.xy), P.z),
// gbuffer_stage.h:124) is a fetch of attachment 1 of the scene FB in this port, which
// stores that vector verbatim - the same substitution ssao_calc_ps.sc and
// ssfx_ao_ps.sc make.

// Attachment 1 of the scene FB: the view-space position, already reconstructed by the
// deffer writers (see gbuf_pack.h pack_gbuffer's block and ssao_calc_ps.sc).
SAMPLER2D(s_position, 0);

void main()
{
    // depth_downs.ps:34 - float4( gbd.P.zzzz ), i.e. the view-space z in all four
    // channels. The reference target is the half-res depth buffer, which the HBAO
    // kernels read as a plain depth source.
    vec3 P = texture2D(s_position, v_texcoord0).xyz;
    gl_FragColor = vec4(P.zzzz);
}
$input a_position, a_texcoord0
$output v_texcoord0

#include <bgfx_shader.sh>

// AXR r3/stub_notransform_build.vs, the vertex stage of element 0 of
// CBlender_luminance (archive_sourse/Layers/xrRenderPC_R4/blender_luminance.cpp:16:
//   C.r_Pass("stub_notransform_build", "bloom_luminance_1", ...)),
// driven by CRenderTarget::phase_luminance pass 0 over the g_bloom_build quad
// (r4_rendertarget_phase_luminance.cpp:51-59).
//
// Reference body, game_unpacked/shaders/r3/stub_notransform_build.vs:
//   I.P.xy += 0.5f;                                // rasterizer float-pixel shift
//   O.HPos.x =  I.P.x * screen_res.z * 2 - 1;
//   O.HPos.y = -(I.P.y * screen_res.w * 2 - 1);
//   O.HPos.zw = I.P.zw;
//   O.Tex0..Tex3 = I.Tex0..I.Tex3;                 // 4 corner pairs, v2p_build
//
// v2p_build / p_build are common_iostructs.h:124-150. The four corner pairs are not
// passed through as varyings here: carrying eight float4 interpolants costs more
// bandwidth than the build pass itself, so the taps the PS needs are recomputed
// from u_texel - the same substitution bloom_filter_ps.sc documents for the v_filter
// pairs (see there, and r4_rendertarget_phase_luminance.cpp:39-44 for the kernel the
// port approximates). Only the single uv varying survives, exactly as in the
// reference's Tex0.
//
// The PROJECTION is the reference's and is spelled out here, because this stub is
// one of the seven that does it (r3 has no shared helper for it - each stub repeats
// the block, which is why stub_notransform_aa_aa_vs.sc re-derives it at length):
//
//   I.P.xy += 0.5f;                                 pixel centre -> pixel corner
//   O.HPos.x =  I.P.x * screen_res.z * 2 - 1;        screen_res.zw is 1/resolution
//   O.HPos.y = -(I.P.y * screen_res.w * 2 - 1);      clip space +Y up vs screen +Y down
//   O.HPos.zw = I.P.zw;                              depth passes through untouched
//
// The hardcoded /1024 and /768 in the commented-out reference lines just above are
// the pre-DX10 spelling of the same expression and are kept commented, as the
// reference keeps them.
//
// BINDING NOTE (C++ side, not done here): this file needs u_screenRes =
// (width, height, 1/width, 1/height). Today only the sunshafts path creates and
// sets that uniform (bgfxHDR.cpp:898 / :4736); SubmitLuminancePass
// (bgfxHDR.cpp:2525-2564) submits an NDC fullscreen triangle and does not set it,
// so C++ has to bind u_screenRes there before this projection produces correct
// clip coordinates.
//
// Sibling of stub_notransform_filter_vs.sc, which the reference pairs with
// bloom_luminance_2 / bloom_luminance_3 (blender_luminance.cpp:23, :30); the two
// differ in the reference only by how many texcoord pairs they carry, which this
// substitution removes.
uniform vec4 u_screenRes;

void main()
{
    vec4 P = vec4(a_position, 1.0);
    P.xy += 0.5;
    P.x = P.x * u_screenRes.z * 2.0 - 1.0;
    P.y = (P.y * u_screenRes.w * 2.0 - 1.0) * -1.0;
    gl_Position = P;
    v_texcoord0 = a_texcoord0;
}

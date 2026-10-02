$input a_position, a_texcoord0
$output v_texcoord0

#include <bgfx_shader.sh>

// AXR r3/stub_notransform_filter.vs, the vertex stage of elements 1 and 2 of
// CBlender_luminance (archive_sourse/Layers/xrRenderPC_R4/blender_luminance.cpp:23
// and :30:
//   C.r_Pass("stub_notransform_filter", "bloom_luminance_2", ...)  // rt_LUM_64 => rt_LUM_8
//   C.r_Pass("stub_notransform_filter", "bloom_luminance_3", ...)  // rt_LUM_8  => rt_LUM_1
// ),
// driven by CRenderTarget::phase_luminance passes 1 and 2 over the g_bloom_filter
// quad (r4_rendertarget_phase_luminance.cpp:78-90 and :110-117).
//
// Reference body, game_unpacked/shaders/r3/stub_notransform_filter.vs:
//   I.P.xy += 0.5f;                                // rasterizer float-pixel shift
//   O.HPos.x =  I.P.x * screen_res.z * 2 - 1;
//   O.HPos.y = -(I.P.y * screen_res.w * 2 - 1);
//   O.HPos.zw = I.P.zw;
//   O.Tex0..Tex7 = I.Tex0..I.Tex7;                 // 8 corner pairs, v2p_filter
//
// v2p_filter / p_filter are common_iostructs.h:151-186, and the eight pairs are the
// (a[k].x, b[k].y) / (a[k].y, b[k].x) bindings of r4_rendertarget_phase_luminance.cpp:79-85:
// the kernel the CPU packs into 16 float4 corners, 2 per tap. As in
// stub_notransform_build_vs.sc they are not carried as varyings here - sixteen
// interpolants would dominate the pass's bandwidth - and bloom_luminance_2_ps.sc /
// bloom_luminance_3_ps.sc recompute the taps from u_texel (see their headers, and
// the identical substitution bloom_filter_ps.sc documents). Only the single uv
// varying survives, exactly as in the reference's Tex0.
//
// The PROJECTION is the reference's, identical to stub_notransform_build_vs.sc -
// the two reference files repeat the same four lines (r3 carries no shared helper):
//
//   I.P.xy += 0.5f;                                 pixel centre -> pixel corner
//   O.HPos.x =  I.P.x * screen_res.z * 2 - 1;        screen_res.zw is 1/resolution
//   O.HPos.y = -(I.P.y * screen_res.w * 2 - 1);      clip space +Y up vs screen +Y down
//   O.HPos.zw = I.P.zw;                              depth passes through untouched
//
// The commented /1024 /768 lines are the pre-DX10 spelling and stay commented, as
// the reference keeps them.
//
// BINDING NOTE (C++ side, not done here): this file needs u_screenRes =
// (width, height, 1/width, 1/height). Only the sunshafts path creates and sets that
// uniform today (bgfxHDR.cpp:898 / :4736); SubmitLuminancePass
// (bgfxHDR.cpp:2525-2564) submits an NDC fullscreen triangle and does not set it,
// so C++ has to bind u_screenRes there before this projection produces correct
// clip coordinates.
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

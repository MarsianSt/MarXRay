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
// stub_notransform_build_vs.sc they are not carried as varyings here - bgfx
// rasterizes a screen-space triangle already in clip space, so HPos is the identity,
// and bloom_luminance_2_ps.sc / bloom_luminance_3_ps.sc recompute the 16 taps from
// u_texel (see their headers, and the identical substitution bloom_filter_ps.sc
// documents). Only the single uv varying survives, exactly as in the reference's Tex0.
void main()
{
    gl_Position = vec4(a_position, 1.0);
    v_texcoord0 = a_texcoord0;
}
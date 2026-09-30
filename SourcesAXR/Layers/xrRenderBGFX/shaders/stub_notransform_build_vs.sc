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
// passed through as varyings here: bgfx rasterizes a screen-space triangle already in
// clip space, so the HPos half of the reference is the identity, and the four taps the
// PS needs are recomputed from u_texel - the same substitution bloom_filter_ps.sc
// documents for the v_filter pairs (see there, and r4_rendertarget_phase_luminance.cpp:39-44
// for the kernel the port approximates). Only the single uv varying survives, exactly
// as in the reference's Tex0.
//
// Sibling of stub_notransform_filter_vs.sc, which the reference pairs with
// bloom_luminance_2 / bloom_luminance_3 (blender_luminance.cpp:23, :30); the two
// differ in the reference only by how many texcoord pairs they carry, which this
// substitution removes.
void main()
{
    gl_Position = vec4(a_position, 1.0);
    v_texcoord0 = a_texcoord0;
}
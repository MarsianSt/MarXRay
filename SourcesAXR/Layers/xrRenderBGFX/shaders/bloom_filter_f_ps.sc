$input v_texcoord0

#include <bgfx_shader.sh>

// AXR r3/bloom_filter_f.ps, 1:1. The pixel stage of elements 3 and 4 of
// CBlender_bloom_build (archive_sourse/Layers/xrRenderPC_R4/blender_bloom_build.cpp:
//37 and :44, r_Pass "stub_notransform_build" / "bloom_filter_f"), the two halves of
// the R2FLAG_FASTBLOOM 2x2 box downsample: element 3 is rt_Bloom_1 -> rt_Bloom_2 and
// element 4 is rt_Bloom_2 -> rt_Bloom_1 (r4_rendertarget_phase_bloom.cpp:152-162),
// each reading the other half with s_bloom and smp_rtlinear.
//
// Reference body, r3/bloom_filter_f.ps:9-45, the non ENCHANTED_SHADERS_ENABLED branch:
//
//   float4 t_0 = s_image.Sample( smp_rtlinear, I.Tex0);
//   float4 t_1 = s_image.Sample( smp_rtlinear, I.Tex1);
//   float4 t_2 = s_image.Sample( smp_rtlinear, I.Tex2);
//   float4 t_3 = s_image.Sample( smp_rtlinear, I.Tex3);
//   return ( (t_0+t_1) + (t_2+t_3) ) / 2;
//
// The /2, not /4, is the reference's: the two taps it fetches per axis are the pair
// along that axis, so the reference averages the 2x2 block by halving the sum of four
// taps that are themselves already averaged along their own axis - hence the two
// passes. The ENCHANTED_SHADERS_ENABLED arm (:12-27) first pulls the four corner
// coordinates towards their average along an aspect-corrected axis and returns /4;
// ENCHANTED_SHADERS_ENABLED is defined nowhere in the R4 shader tree, so that arm
// never compiles and neither does it here.
//
// The texture is named s_bloom at both call sites (blender_bloom_build.cpp:40 and :47
// - the C.r_dx10Texture("s_image", ...) of elements 0 and 1 is a leftover comment-out
// at :16/:26, only the C.r_dx10Texture("s_bloom", ...) lines are live), so s_bloom is
// the name kept here even though the reference shader itself reads s_image.
//
// The four corner texcoords I.Tex0..Tex3 (v2p_build, common_iostructs.h) are not
// carried as varyings - bgfx rasterizes a screen-space triangle already in clip space,
// so the HPos half of stub_notransform_build.vs is the identity, and the four taps are
// rebuilt from u_texel. That is the same substitution stub_notransform_build_vs.sc and
// bloom_filter_ps.sc document. The CPU half of the contract,
// r4_rendertarget_phase_bloom.cpp:143-148, packs them as
//
//   dd  = (1/_w, 1/_h) * ps_r2_ls_bloom_kernel_b        (ddw, ddh at :141-142)
//   p0  = ( .5/_w, .5/_h)                               (the pixel centre)
//   p1  = ( (_w+.5)/_w, (_h+.5)/_h )                     (the far corner)
//   uv0 = ( p0.x - dd.x, p1.y - dd.y )    uv1 = ( p0.x + dd.x, p1.y + dd.y )
//   uv2 = ( p0.x + dd.x, p1.y - dd.y )    uv3 = ( p0.x - dd.x, p1.y + dd.y )
//
// at the top-left vertex, with p0.y/p0.x substituted on the bottom row and p1.y/p1.x
// on the right column - i.e. every corner is the pixel centre displaced by +/- dd on
// each axis, which is the 2x2 box the two-pass filter reduces. The interpolated uv
// the port hands this stage is the plain screen-space coordinate, so the pixel centre
// arrives as +0.5 texel of it, exactly as bloom_filter_ps.sc already writes down.

// s_bloom, the other half of the bloom target. The port binds the vertical gaussian's
// result here the same way bloom_filter_ps.sc does.
SAMPLER2D(s_bloom, 0);
// u_texel = (1/_w, 1/_h, ...), the inverse bloom target size - the same uniform
// bloom_filter_ps.sc and bloom_luminance_{1,2,3}_ps.sc use.
uniform vec4 u_texel;
// ps_r2_ls_bloom_kernel_b, the bloom kernel width that scales the 2x2 box
// (r4_rendertarget_phase_bloom.cpp:141-142, defaults 1.0f).
uniform vec4 u_kernelB;

void main()
{
    // p0, the pixel centre: the interpolated screen coordinate plus the half-texel the
    // reference's quad carries (r4_rendertarget_phase_bloom.cpp:143-148).
    vec2 centre = v_texcoord0 + 0.5 * u_texel.xy;
    // dd, the half-width of the 2x2 box on this axis.
    vec2 dd = u_texel.xy * u_kernelB.x;

    // The four corners, in the reference's own order: Tex0 and Tex1 are the two
    // diagonal partners of each axis, Tex2 and Tex3 the off-diagonal ones
    // (r4_rendertarget_phase_bloom.cpp:145-148).
    vec4 t_0 = texture2D(s_bloom, centre - dd);
    vec4 t_1 = texture2D(s_bloom, centre + dd);
    vec4 t_2 = texture2D(s_bloom, centre + vec2(dd.x, -dd.y));
    vec4 t_3 = texture2D(s_bloom, centre - vec2(dd.x, -dd.y));

    // bloom_filter_f.ps:40-41
    gl_FragColor = ((t_0 + t_1) + (t_2 + t_3)) / 2.0;
}
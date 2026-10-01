$input v_texcoord0

#include <bgfx_shader.sh>

// AXR r3/bloom_luminance_1.ps, element 0 of CBlender_luminance
// (archive_sourse/Layers/xrRenderPC_R4/blender_luminance.cpp:15-21:
//   C.r_Pass("stub_notransform_build", "bloom_luminance_1", ...);
//   C.r_dx10Texture("s_image", r2_RT_bloom1); C.r_dx10Sampler("smp_rtlinear")),
// driven by CRenderTarget::phase_luminance pass 0
// (r4_rendertarget_phase_luminance.cpp:32-60): rt_Bloom_1 256x256 => rt_LUM_64 64x64,
// "first 8 bilinear samples (8x4 = 32 pixels)", i.e. a 2x2 = 4s convolution over a
// 4x4 = 16p area.
//
// This file was split out of the port's fused luminance_ps.sc, which ran all three
// reference passes from one program selected by a uniform. The math is unchanged;
// only the file boundary moved to the reference's.
//
// r3/bloom_luminance_1.ps:6-10 luminance(), 1:1:
//   float3 source = s_image.Sample(smp_rtlinear, tc);
//   return dot(source, LUMINANCE_VECTOR*def_hdr);
// LUMINANCE_VECTOR is anomaly_shaders.h:9, float3(0.2125, 0.7154, 0.0721);
// def_hdr is common_defines.h:11, float(9.h) - a compile-time constant in the
// reference too, so the x9 stays a shader constant and not a tunable. s_image is
// r2_RT_bloom1 (blender_luminance.cpp:18), the bright-pass output, which
// bloom_build.ps:46 writes in the HIGH domain; the x9 is therefore the
// high -> pre-tonemap undo, and the result lands in the sRGB domain.
//
// The reference feeds the four corners from the vertex buffer, built by
// r4_rendertarget_phase_luminance.cpp:39-44 as
//   one = 2/BLOOM_size, half = 1/BLOOM_size,
//   a_0 = half, a_1 = half + one   (and the y halves likewise for a_2 / a_3),
// with b_k = 1 + a_k, i.e. each tap's bilinear filter spans exactly one source
// texel and the two taps in an axis sit 2 texels apart, a_0/a_2 landing one texel
// before the output pixel's 4-texel block centre and a_1/a_3 one texel after it.
// So the reference's grid is +/- 1.0 texel about the output centre, and the four
// bilinear taps cover the reference's 4x4 = 16p area. u_texel is the SOURCE texel
// (bgfxHDR.cpp:2556), so the grid here is u_texel * 1.0; the +/- 0.25 texel box this
// pass used before was four times too tight and reduced pass 0 to a near point
// sample. The port's screen-space triangle carries one uv, so the vertex-buffer
// corners are reproduced as uv + offset exactly as below.
//
// The four taps go out UNWEIGHTED, one per channel: bloom_luminance_1.ps:38-41
// writes final.x/y/z/w = luminance(I.Tex0..Tex3) and never averages them, and
// bloom_luminance_2.ps:18-22 / bloom_luminance_3.ps:10-14 read them back with
// dot(float4, 1/4). Averaging here (as the port did) and then taking .r downstream
// happens to be numerically the same value, but it discards three quarters of the
// data the reference keeps per texel; matching the reference keeps the pass
// self-describing and makes the dot/4 in the next two passes mean what it says.
SAMPLER2D(s_image, 0);
uniform vec4 u_texel;

const float DEF_HDR = 9.0;

float luminance(vec2 _tc)
{
    vec3 source = texture2D(s_image, _tc).rgb;
    return dot(source, vec3(0.2125, 0.7154, 0.0721) * DEF_HDR);
}

void main()
{
    // r4_rendertarget_phase_luminance.cpp:39-44, the +/- 1 texel grid.
    vec2 offset = u_texel.xy;
    vec2 uv = v_texcoord0;
    float a = luminance(uv + vec2(-offset.x, -offset.y)); // bloom_luminance_1.ps:38, I.Tex0
    float b = luminance(uv + vec2( offset.x, -offset.y)); // :39, I.Tex1
    float c = luminance(uv + vec2(-offset.x,  offset.y)); // :40, I.Tex2
    float d = luminance(uv + vec2( offset.x,  offset.y)); // :41, I.Tex3
    gl_FragColor = vec4(a, b, c, d); // :38-41, four taps into RGBA, no averaging
}
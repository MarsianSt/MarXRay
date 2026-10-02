$input v_texcoord0

#include <bgfx_shader.sh>

// AXR r3/bloom_luminance_3.ps, element 2 of CBlender_luminance
// (archive_sourse/Layers/xrRenderPC_R4/blender_luminance.cpp:29-38:
//   C.r_Pass("stub_notransform_filter", "bloom_luminance_3", ...);
//   C.r_dx10Texture("s_image",     r2_RT_luminance_t8);
//   C.r_dx10Texture("s_tonemap",   r2_RT_luminance_src);  <- the PREVIOUS frame's scale
//   C.r_dx10Sampler("smp_rtlinear"); C.r_dx10Sampler("smp_nofilter")),
// driven by CRenderTarget::phase_luminance pass 2
// (r4_rendertarget_phase_luminance.cpp:93-147): rt_LUM_8 8x8 => rt_LUM_pool 1x1,
// "with exp", the only pass that mixes in the previous result.
//
// This file was split out of the port's fused luminance_ps.sc, which ran all three
// reference passes from one program selected by a uniform. The math is unchanged;
// only the file boundary moved to the reference's.
//
// The filter body is element 1's, unchanged: r3/bloom_luminance_3.ps:10-14 sample()
// is byte-identical to bloom_luminance_2.ps:18-22 apart from the literal spelling
// (1.0/4.0 vs 1.h/4.h), and the 16-tap kernel comes from the same
// r4_rendertarget_phase_luminance.cpp:70-75 / :79-85 / :111-117 builder, so the grid
// is the same {-3,-1,+1,+3} source-texel grid (bloom_luminance_2_ps.sc). The four
// channels averaged are the four taps bloom_luminance_1.ps:38-41 wrote, so this reads
// all four. Element 1 used to collapse its grid to one scalar and write
// vec4(avg, 0.0, 0.0, 1.0), which made the dot(data, 1.0/4.0) below return avg/4 + 0.25
// instead of avg; element 1 now returns the four grid-row averages and the dot here
// reproduces the reference's value.
//
// r3/bloom_luminance_3.ps:42-69, 1:1:
//   float4 accum0..accum3 = 16 taps, one row each (see bloom_luminance_2.ps:50-68)
//   float4 final; final.x = dot(accum0,1.0/4.0); ... final.w = dot(accum3,1.0/4.0)
//   float result = dot(final, 1.0/4.0);
// r3/bloom_luminance_3.ps:69-79, 1:1:
//   float result = dot(final, 1.0/4.0);
//   float scale  = MiddleGray.x / (result*MiddleGray.y + MiddleGray.z);   // final
//   float scale_prev = s_tonemap.Sample(smp_nofilter, I.Tex0).x;
//   float rvalue = lerp(scale_prev, scale, MiddleGray.w);
//   clamp(rvalue, 1.0/128.0, 20.0);
//   return rvalue;
// NOTE on that clamp: `clamp(rvalue, ...)` as a bare statement - the result is
// discarded, so in the reference it is a NO-OP and rvalue is returned UNCLAMPED.
// This port applied it, which made the low/high adaptation floor and ceiling real.
// Reproduced as R4 behaves: the clamp is not applied.
// MiddleGray is the r3/bloom_luminance_3.ps:4 shader-wide float4, set per draw by
// RCache.set_c at r4_rendertarget_phase_luminance.cpp:145 from
// tonemap_result.lerp(tonemap_none, tonemap_full, tonemap_amount) and
// f_luminance_adapt = .9f*f_luminance_adapt + .1f*Device.fTimeDelta*tonemap_adaptation.
//
// The reference's `return rvalue` writes a scalar, which HLSL broadcasts to all four
// channels. Only .x is ever read (blender_luminance.cpp:33-34 hands r2_RT_luminance_t8
// to element 2 and r2_RT_luminance_src back to element 1 of the next frame, and
// r3/combine_1.ps:206, r3/sky2.ps:46 and this port's high_ps read .x), so the port
// writes the scalar into .r and leaves .gba at the reference's 1x1 clear - the
// RT is R32F when the backend has it (bgfxHDR.cpp CreateLuminanceTargets), in which
// case only .r exists.
SAMPLER2D(s_image, 0);
SAMPLER2D(s_prev, 1);
uniform vec4 u_middleGray;
uniform vec4 u_texel;

float filteredLuminance(vec2 _tc)
{
    return dot(texture2D(s_image, _tc), vec4(1.0 / 4.0)); // bloom_luminance_3.ps:10-13
}

void main()
{
    vec2 uv = v_texcoord0;
    vec2 ts = u_texel.xy;

    vec2 p0  = vec2(-3.0, -3.0) * ts; // a[0]  I.Tex0.xy
    vec2 p1  = vec2(-1.0, -3.0) * ts; // a[1]  I.Tex1.xy
    vec2 p2  = vec2( 1.0, -3.0) * ts; // a[2]  I.Tex2.xy
    vec2 p3  = vec2( 3.0, -3.0) * ts; // a[3]  I.Tex3.xy
    vec2 p4  = vec2(-3.0, -1.0) * ts; // a[4]  I.Tex4.xy
    vec2 p5  = vec2(-1.0, -1.0) * ts; // a[5]  I.Tex5.xy
    vec2 p6  = vec2( 1.0, -1.0) * ts; // a[6]  I.Tex6.xy
    vec2 p7  = vec2( 3.0, -1.0) * ts; // a[7]  I.Tex7.xy
    vec2 p8  = vec2(-3.0,  1.0) * ts; // a[8]  I.Tex0.wz
    vec2 p9  = vec2(-1.0,  1.0) * ts; // a[9]  I.Tex1.wz
    vec2 pa  = vec2( 1.0,  1.0) * ts; // a[10] I.Tex2.wz
    vec2 pb  = vec2( 3.0,  1.0) * ts; // a[11] I.Tex3.wz
    vec2 pc  = vec2(-3.0,  3.0) * ts; // a[12] I.Tex4.wz
    vec2 pd  = vec2(-1.0,  3.0) * ts; // a[13] I.Tex5.wz
    vec2 pe  = vec2( 1.0,  3.0) * ts; // a[14] I.Tex6.wz
    vec2 pf  = vec2( 3.0,  3.0) * ts; // a[15] I.Tex7.wz

    vec4 accum0; // bloom_luminance_3.ps:43-46
    accum0.x = filteredLuminance(uv + p0);
    accum0.y = filteredLuminance(uv + p1);
    accum0.z = filteredLuminance(uv + p2);
    accum0.w = filteredLuminance(uv + p3);
    vec4 accum1; // :47-50
    accum1.x = filteredLuminance(uv + p4);
    accum1.y = filteredLuminance(uv + p5);
    accum1.z = filteredLuminance(uv + p6);
    accum1.w = filteredLuminance(uv + p7);
    vec4 accum2; // :52-55
    accum2.x = filteredLuminance(uv + p8);
    accum2.y = filteredLuminance(uv + p9);
    accum2.z = filteredLuminance(uv + pa);
    accum2.w = filteredLuminance(uv + pb);
    vec4 accum3; // :57-60
    accum3.x = filteredLuminance(uv + pc);
    accum3.y = filteredLuminance(uv + pd);
    accum3.z = filteredLuminance(uv + pe);
    accum3.w = filteredLuminance(uv + pf);

    vec4 final4; // :64-68
    final4.x = dot(accum0, vec4(1.0 / 4.0));
    final4.y = dot(accum1, vec4(1.0 / 4.0));
    final4.z = dot(accum2, vec4(1.0 / 4.0));
    final4.w = dot(accum3, vec4(1.0 / 4.0));

    float result = dot(final4, vec4(1.0 / 4.0)); // :69, all four of element 1's rows

    float scale = u_middleGray.x / (result * u_middleGray.y + u_middleGray.z); // :72
    float previous = texture2D(s_prev, vec2(0.5, 0.5)).x;                     // :74
    float value = mix(previous, scale, u_middleGray.w);                        // :75
    // bloom_luminance_3.ps:77 `clamp(rvalue, 1.0/128.0, 20.0);` discards its result,
    // so the reference returns rvalue unclamped - kept that way here on purpose.
    gl_FragColor = vec4(value, 0.0, 0.0, 1.0);
}
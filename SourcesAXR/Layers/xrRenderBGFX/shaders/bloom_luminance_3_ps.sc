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
// r4_rendertarget_phase_luminance.cpp:70-75 / :79-85 / :111-117 builder. The four
// channels averaged are the four taps bloom_luminance_1.ps:38-41 wrote, so this
// reads all four - the port used to read .r alone.
//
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
    float sum = 0.0;
    for (int y = 0; y < 4; ++y)
    {
        for (int x = 0; x < 4; ++x)
        {
            vec2 offset = vec2((float(x) - 1.5) * u_texel.x, (float(y) - 1.5) * u_texel.y);
            sum += filteredLuminance(uv + offset);
        }
    }
    float result = sum * 0.0625;

    float scale = u_middleGray.x / (result * u_middleGray.y + u_middleGray.z);
    float previous = texture2D(s_prev, vec2(0.5, 0.5)).x;
    float value = mix(previous, scale, u_middleGray.w);
    // bloom_luminance_3.ps:71 `clamp(rvalue, 1.0/128.0, 20.0);` discards its result,
    // so the reference returns rvalue unclamped - kept that way here on purpose.
    gl_FragColor = vec4(value, 0.0, 0.0, 1.0);
}
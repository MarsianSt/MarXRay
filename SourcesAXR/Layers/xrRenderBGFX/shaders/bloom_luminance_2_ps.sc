$input v_texcoord0

#include <bgfx_shader.sh>

// AXR r3/bloom_luminance_2.ps, element 1 of CBlender_luminance
// (archive_sourse/Layers/xrRenderPC_R4/blender_luminance.cpp:22-28:
//   C.r_Pass("stub_notransform_filter", "bloom_luminance_2", ...);
//   C.r_dx10Texture("s_image", r2_RT_luminance_t64); C.r_dx10Sampler("smp_rtlinear")),
// driven by CRenderTarget::phase_luminance pass 1
// (r4_rendertarget_phase_luminance.cpp:62-91): rt_LUM_64 64x64 => rt_LUM_8 8x8.
// The reference header calls this "perform 4x4 bilinear, 8x8p, the step (B)".
//
// This file was split out of the port's fused luminance_ps.sc, which ran all three
// reference passes from one program selected by a uniform. The math is unchanged;
// only the file boundary moved to the reference's.
//
// r3/bloom_luminance_2.ps:18-22 sample():
//   float4 data = s_image.Sample(smp_rtlinear, tc);
//   return dot(data, 1.h/4.h);   // sum components
// The four components are the four DIFFERENT taps r3/bloom_luminance_1.ps:38-41 wrote
// into RGBA, so this is their average - all four channels are live. The port used to
// read .r only, which threw away three of them; pass 0 now writes the four taps
// unweighted (bloom_luminance_1_ps.sc), so the dot below is what actually happens.
//
// r4_rendertarget_phase_luminance.cpp:70-75 builds the 16 kernel taps:
//   _x = (k*2+1) % 8   -> 1, 3, 5, 7      _y = (k/4)*2 + 1 -> 1, 1, 1, 1 | 3, 3, 3, 3 | ...
//   a[k] = (_x, _y) / 64                 b[k] = a[k] + 1
// and :79-85 binds them as the (a.x, b.y) / (a.y, b.x) corner pairs of eight
// float4s, i.e. 16 bilinear taps over the 8x8 source. a[k] sits at an ODD texel and
// b[k] exactly one texel later, so each tap's bilinear filter spans one whole texel
// and consecutive taps are 2 texels apart; the grid therefore reaches +/- 1.5 texels
// about the output centre in each axis. u_texel is the SOURCE texel
// (bgfxHDR.cpp:2556), so the centred form below is (x - 1.5) * u_texel - the same
// +/- 1.5 / +/- 0.5 layout this pass already used, now on top of the corrected
// four-channel average.
SAMPLER2D(s_image, 0);
uniform vec4 u_texel;

float filteredLuminance(vec2 _tc)
{
    return dot(texture2D(s_image, _tc), vec4(1.0 / 4.0)); // bloom_luminance_2.ps:18-21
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
    gl_FragColor = vec4(sum * 0.0625, 0.0, 0.0, 1.0);
}
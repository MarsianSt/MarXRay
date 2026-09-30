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
// The four components are the four taps r3/bloom_luminance_1.ps:38-41 wrote into
// RGBA, so summing them and weighting 1/4 is their average - which is exactly what
// this pass' predecessor already averaged into .r, hence the single .r read below.
//
// r4_rendertarget_phase_luminance.cpp:70-75 builds the 16 kernel taps:
//   _x = (k*2+1) % 8   -> 1, 3, 5, 7      _y = (k/4)*2 + 1 -> 1, 1, 1, 1 | 3, 3, 3, 3 | ...
//   a[k] = (_x, _y) / 64                 b[k] = a[k] + 1
// and :79-85 binds them as the (a.x, b.y) / (a.y, b.x) corner pairs of eight
// float4s, i.e. 16 bilinear taps over the 8x8 source. The reference's taps sit at
// ODD texel offsets; the kernel below reproduces that layout as the equivalent
// centred form, +/- 1.5 and +/- 0.5 texels, weighted 1/16 each.
SAMPLER2D(s_image, 0);
uniform vec4 u_texel;

float filteredLuminance(vec2 _tc)
{
    return texture2D(s_image, _tc).r;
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
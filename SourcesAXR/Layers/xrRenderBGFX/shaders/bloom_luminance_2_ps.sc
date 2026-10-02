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
// into RGBA, so this is their average - all four channels are live.
//
// r4_rendertarget_phase_luminance.cpp:70-75 builds the 16 kernel taps:
//   _x = (k*2+1) % 8   -> 1, 3, 5, 7      _y = (k/4)*2 + 1 -> 1, 1, 1, 1 | 3, 3, 3, 3 | ...
//   a[k] = (_x, _y) / 64                 b[k] = a[k] + 1
// and :79-85 binds them as the (a.x, b.y) / (a.y, b.x) corner pairs of eight float4s,
// which the p_filter signature (common_iostructs.h:177-187) decodes as
//   I.Tex[t].xy = a[t]  and  I.Tex[t].wz = ( b[t+8].y , a[t+8].x )
// i.e. exactly a[t] and a[t+8]. Fvector2::add(float) adds in UV space, so b = a + 1 is
// a whole image over, and only a[] is ever sampled; the quad's own span comes from the
// vertex interpolation, which stub_notransform_filter.vs:13-17 turns into the output
// fragment's own texel: at the fragment centre the uv of tap t lands on source texel
// (x_t + 8*col, y_t + 8*row) with col/row the output pixel. The output pixel owns the
// 8x8 block starting at 8*col, whose centre is 4 texels in, so x_t - 4 with
// x_t in {1,3,5,7} gives the grid {-3,-1,+1,+3} of the SOURCE texel (u_texel,
// bgfxHDR.cpp:2556). Every tap coordinate is ODD inside the block, i.e. a texel
// BOUNDARY, so each bilinear tap spans 2x2 source texels and the 16 taps cover the
// whole 8x8 block exactly - the "4x4 bilinear, 8x8p" of the reference's header comment.
//
// r3/bloom_luminance_2.ps:49-75 does NOT reduce those 16 taps to one scalar: it keeps
// four accumulators, one per ROW of the 4x4 grid (accum0 = the y=-3 row, accum1 = y=-1,
// accum2 = y=+1, accum3 = y=+3), and writes their four averages into RGBA.
// This pass used to collapse the grid to a single scalar and write
// vec4(avg, 0.0, 0.0, 1.0); bloom_luminance_3.ps:10-14 then averaged all four channels
// of THAT, so the 1x1 result was avg/4 + 0.25 instead of avg - the exposure adaptation
// was off by a factor of four plus a constant. Restored here to the four averages.
SAMPLER2D(s_image, 0);
uniform vec4 u_texel;

float filteredLuminance(vec2 _tc)
{
    return dot(texture2D(s_image, _tc), vec4(1.0 / 4.0)); // bloom_luminance_2.ps:18-21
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

    vec4 accum0; // bloom_luminance_2.ps:50-53
    accum0.x = filteredLuminance(uv + p0);
    accum0.y = filteredLuminance(uv + p1);
    accum0.z = filteredLuminance(uv + p2);
    accum0.w = filteredLuminance(uv + p3);
    vec4 accum1; // :55-58
    accum1.x = filteredLuminance(uv + p4);
    accum1.y = filteredLuminance(uv + p5);
    accum1.z = filteredLuminance(uv + p6);
    accum1.w = filteredLuminance(uv + p7);
    vec4 accum2; // :60-63
    accum2.x = filteredLuminance(uv + p8);
    accum2.y = filteredLuminance(uv + p9);
    accum2.z = filteredLuminance(uv + pa);
    accum2.w = filteredLuminance(uv + pb);
    vec4 accum3; // :65-68
    accum3.x = filteredLuminance(uv + pc);
    accum3.y = filteredLuminance(uv + pd);
    accum3.z = filteredLuminance(uv + pe);
    accum3.w = filteredLuminance(uv + pf);

    vec4 filtered; // :71-75, four grid rows, not one scalar
    filtered.x = dot(accum0, vec4(1.0 / 4.0));
    filtered.y = dot(accum1, vec4(1.0 / 4.0));
    filtered.z = dot(accum2, vec4(1.0 / 4.0));
    filtered.w = dot(accum3, vec4(1.0 / 4.0));

    gl_FragColor = filtered;
}
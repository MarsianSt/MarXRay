$input v_texcoord0
#include <bgfx_shader.sh>

// AXR r3/distort.ps, 1:1 - the screen-space distortion writer.
//
//   #include "common.h"
//   Texture2D s_distort;
//   float4 main ( v2p I ) : SV_Target
//   {
//       float2 distort = s_distort.Sample( smp_rtlinear, I.tc );
//       float2 offset  = (distort.xy - .5h) * def_distort;
//       float3 image   = s_base.Sample( smp_rtlinear, I.tc + offset );
//       return float4( image, 1 );
//   }
//
// Not a post-process pass at all: this is the WRITER of the distortion mask, the
// target combine_2_naa.ps and combine_2_aa.ps read as s_distort. It re-reads the
// scene because the mask and the distorted image are produced together in one pass
// - the caller's job is to bind s_base to whatever it wants displaced, which in R4
// is the distortion source, and to have the masked result land in r2_RT_generic1
// (r4_rendertarget.cpp:490, cleared to the neutral 127,127,0,127 at
// r4_rendertarget_phase_combine.cpp:419-423 and written by
// r_dsgraph_render_distort, r__dsgraph_render.cpp:696-703).
//
// The NEUTRAL POINT is the detail that makes the mask usable as a blend factor
// downstream: `(distort.xy - .5h) * def_distort`. .5h is the middle of the
// [0,1] range the mask is stored in, and subtracting it means an untouched pixel -
// one whose mask value is the neutral 127/255 - produces an offset of exactly
// ZERO. Without the subtraction every pixel would be displaced by
// 0.5*def_distort even where the effect is not wanted, and the whole frame would
// swim. def_distort = 0.05 (common_defines.h:10), so the mask's full range moves
// the lookup 5% of the screen.
//
// s_distort is declared LOCALLY in the reference (it shadows the commented-out
// `//uniform sampler2D s_distort;`) and is the pass's own input mask; s_base is
// from common.h. The .h suffix on `.5h` is the reference's half-precision literal
// spelling and is dropped here - the value is the same 0.5, and the port's GLSL
// subset has no half literal.

// s_base - the texture being displaced, and the pass's OUTPUT. Sampler stage 0.
// smp_rtlinear (common_samplers.h): RT filtering - REPEAT across tiles, which is
// what makes the offset wrap rather than clamp at the frame edge.
SAMPLER2D(s_base, 0);
// s_distort - the displacement mask (neutral 127,127,0,127). Sampler stage 1, the
// next free stage after s_base. STAGE REVIEW POINT: in the reference s_distort is
// declared BEFORE it reads s_base, but s_base comes from common.h and therefore
// comes first in declaration order; stage 0 = s_base follows that order. Confirm
// against the recorder - see the report.
SAMPLER2D(s_distort, 1);

// def_distort = 0.05 (common_defines.h:10) - "we get -0.5 .. 0.5 range, this is
// -512 .. 512 for 1024, so scale it". The full mask range displaces the lookup by
// this fraction of the screen.
#define DEF_DISTORT 0.05

void main()
{
    vec2 distort = texture2D(s_distort, v_texcoord0).xy;
    vec2 offset = (distort.xy - 0.5) * DEF_DISTORT;
    vec3 image = texture2D(s_base, v_texcoord0 + offset).xyz;
    gl_FragColor = vec4(image, 1.0);
}
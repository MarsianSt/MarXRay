$input v_texcoord0
#include <bgfx_shader.sh>

// AXR r3/post_processing.ps, 1:1 - the last fullscreen pass, the one that hands
// the frame to the back buffer.
//
//   #include "common.h"
//   uniform Texture2D samplero_pepero;
//   float4 main(p_screen I) : SV_TARGET
//   {
//       return samplero_pepero.Sample( smp_nofilter, I.tc0 );
//   }
//
// That is the whole reference file (146 bytes), and unlike pp_bloom.ps - which
// also copies but FORCES alpha to 1 - this one returns all four channels
// untouched, alpha included. That difference is the reason both files exist: the
// bloom composite normalizes alpha at the HDR stage, the final present does not,
// and collapsing them into one file would either leak the accumulator's alpha
// into the back buffer or throw away whatever the tonemap stage put in .w.
//
// `samplero_pepero` is a misspelling of "pepperoni" in the R4 source and is kept
// verbatim; it is a plain global the recorder binds to whatever target the
// final pass reads (r2_RT_image after the tonemap chain). Ported as
// u_samplerO_pepero so the R4 name survives in a name this port's GLSL-style
// lower case requires, with the mapping noted here rather than silently applied.
//
// smp_nofilter (common_samplers.h) - CLAMP/POINT. A present must not filter and
// must not depend on derivatives: a present samples exactly one source texel per
// destination pixel, and with a linear sampler the border of the frame would
// blend with whatever sits outside it.
//
// STAGE REVIEW POINT: the pass has one texture and it is at stage 0. That is
// certain. What is NOT certain and has to be checked on the C++ side is that this
// file is the pass the recorder actually drives - the name suggests a generic
// hook, so verify against the r_Pass in the final phase blender rather than
// assuming pp_lut / this one.

// samplero_pepero - the source of the present, stage 0.
SAMPLER2D(s_samplerO_pepero, 0);

void main()
{
    gl_FragColor = texture2D(s_samplerO_pepero, v_texcoord0);
}
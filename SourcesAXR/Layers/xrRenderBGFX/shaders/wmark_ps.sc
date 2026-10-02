$input v_texcoord0, v_color0, v_fog

#include <bgfx_shader.sh>

// AXR r3/simple.ps, 1:1 - the pixel stage of the wallmark pair. R4 has no
// r3/wmark.ps; shader:begin("wmark", "simple") (r3/effects_wallmarkmult.s) names
// r3/wmark.vs + r3/simple.ps, and this file is that pairing written out so the
// pair exists as a name of its own:
//
//   struct v2p { float2 tc0 : TEXCOORD0; };
//   float4 main ( v2p I ) : SV_Target
//   {
//       return s_base.Sample( smp_rtlinear, I.tc0 );
//   }
//
// The BODY is the reference's, character for character in behaviour: one texture
// fetch on the base slot and nothing else. No lighting, no fog, no vertex colour -
// which is exactly why o.c0 and o.fog are dead outputs of r3/wmark.vs.
//
// What is NOT the reference's is the DECLARATION list. The reference's v2p carries
// TEXCOORD0 only because HLSL lets a vertex stage write an interpolator the pixel
// stage ignores; bgfx rejects the program outright when they differ
// (bgfx_p.h:6218 "Vertex shader output doesn't match fragment shader input"), and
// wmark_vs.sc now writes all four of the reference's outputs. Declaring an input a
// stage does not read is legal, omitting the match is not, so v_color0 and v_fog
// are declared and unused here.
//
// smp_rtlinear is not expressible in bgfx: sampling state belongs to the
// bgfx_set_texture call, not to the shader, so the bind site selects it - the same
// substitution simple_ps.sc documents.
SAMPLER2D(s_base, 0);

void main()
{
    gl_FragColor = texture2D(s_base, v_texcoord0);
}

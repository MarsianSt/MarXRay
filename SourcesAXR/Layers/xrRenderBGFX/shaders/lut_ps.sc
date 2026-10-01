$input v_texcoord0
#include <bgfx_shader.sh>

// AXR r3/lut.ps, 1:1 - and a trap in the reference, kept intact.
//
//   #include "common.h"
//   uniform float lut_control;
//   uniform Texture2D s_lut_1;  ... s_lut_2 .. s_lut_5;
//   struct v2p { float2 tc0 : TEXCOORD0; };
//   float4 main ( v2p I ) : SV_Target
//   {
//       float4 final = s_image.Sample( smp_rtlinear, I.tc0 );
//       return final;
//   }
//
// It does NOT apply a lookup table. All four channels are returned exactly as the
// scene fetch produced them: lut_control is never read, and none of the five
// s_lut_* textures is sampled. The whole file is one passthrough.
//
// That is not a truncation on this side - r3/lut.ps is 415 bytes and the body above
// is all of it. It is a half-finished shader in the reference: the uniforms and the
// five textures are declared, the plumbing is there, and the colour transform was
// never written. It is ported as written because the port rule is 1:1 with R4 and
// not "what the file was probably meant to be"; a port that implemented a
// tricolour LUT here would diverge from every R4 frame that runs it.
//
// The practical consequence: the pass is a copy with smp_rtlinear, i.e. a
// BIASED, filtering fullscreen copy. It is not a no-op in the pipeline sense - it
// round-trips through an intermediate target - but it does not change any pixel.
//
// Which pass drives it is the thing to verify on the C++ side: the name suggests
// the colour-grading hook, while the port's existing pp_lut_ps.sc is the file that
// actually consumes a LUT texture. Both can exist; only one of them is in the frame.
//
// r2_RT_image, the scene. Sampler stage 0 - the pass reads no other texture.
// smp_rtlinear (common_samplers.h) = RT filtering.
SAMPLER2D(s_image, 0);

// lut_control - r3/lut.ps:5. DEAD: never read by the body above.
uniform float u_lutControl;

void main()
{
    vec4 final = texture2D(s_image, v_texcoord0);
    gl_FragColor = final;
}
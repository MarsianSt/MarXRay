$input a_position, a_texcoord0, a_color0, a_color1
$output v_texcoord0, v_color0, v_color1
#include <bgfx_shader.sh>

// AXR r3/stub_notransform_postpr.vs, 1:1 - the vertex stage of the post-process
// chain's pixel-position stub.
//
//   #include "common_iostructs.h"
//   uniform float4 screen_res;      // Screen resolution (x-Width,y-Height, zw - 1/resolution)
//   v2p_postpr main ( v_postpr I )
//   {
//       v2p_postpr O;
//       {
//           I.P.xy += 0.5f;
//           O.HPos.x = I.P.x * screen_res.z * 2 - 1;
//           O.HPos.y = (I.P.y * screen_res.w * 2 - 1) * -1;
//           O.HPos.zw = I.P.zw;
//       }
//       O.Tex0 = I.Tex0;   O.Tex1 = I.Tex1;   O.Tex2 = I.Tex2;
//       O.Color = I.Color.bgra;
//       O.Gray  = I.Gray.bgra;
//       return O;
//   }
//
// The projection block is identical to stub_notransform_aa_aa_vs.sc - pixel centre
// to pixel corner (+0.5), normalise by 1/resolution, map to clip space, flip Y - and
// is spelled out here in full because in R4 each stub repeats it rather than sharing
// it. See that file for why each of those four steps is there; only the Y flip is
// worth repeating here, because a post-process pass that gets it wrong vertically
// mirrors the bloom, the fog and the aberration together and is very hard to read
// as a transform bug.
//
// What makes this stub its own file rather than another name for stub_notransform.vs
// is the OUTPUT SET: three texture coordinates (Tex0..Tex2, against stub_notransform.vs's
// one) and TWO vertex-colour channels. `Gray` is the second colour the post chain
// needs - the reference's postprocess.s / pp stages read a per-vertex grey alongside
// the per-vertex colour, and a stub that carried only Color would make the grey
// interpolate as the varying.def.sc default zero and silently disable whatever
// consumes it.
//
// Both colours go through the bgra swizzle (unpack_D3DCOLOR, common_functions.h:114)
// - see stub_notransform_vs.sc for why that swizzle is not optional.
uniform vec4 u_screenRes;

void main()
{
    vec4 P = vec4(a_position, 1.0);
    P.xy += 0.5;
    P.x = P.x * u_screenRes.z * 2.0 - 1.0;
    P.y = (P.y * u_screenRes.w * 2.0 - 1.0) * -1.0;
    gl_Position = P;
    v_texcoord0 = a_texcoord0;
    v_color0 = vec4(a_color0.b, a_color0.g, a_color0.r, a_color0.a);
    v_color1 = vec4(a_color1.b, a_color1.g, a_color1.r, a_color1.a);
}
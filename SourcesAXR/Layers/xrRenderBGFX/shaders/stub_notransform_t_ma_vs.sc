$input a_position, a_texcoord0, a_color0
$output v_texcoord0, v_color0
#include <bgfx_shader.sh>

// AXR r3/stub_notransform_t_ma.vs, 1:1 - the pixel-position stub that forwards the
// vertex colour's ALPHA and nothing else.
//
//   #include "common_iostructs.h"
//   v2p_TL main ( v_TL_positiont I )
//   {
//       v2p_TL O;
//       {
//           I.P.xy += 0.5f;
//           O.HPos.x = I.P.x / 1024 * 2 - 1;      <- HARDCODED resolution
//           O.HPos.y = (I.P.y / 768 * 2 - 1) * -1;
//           O.HPos.zw = I.P.zw;
//       }
//       O.Tex0  = I.Tex0;
//       O.Color = I.Color.aaaa;                  // swizzle vertex colour
//       return O;
//   }
//
// Two things distinguish this stub from every sibling and both are deliberate in
// the reference:
//
// 1. The colour is `I.Color.aaaa` - the SAME channel replicated into rgb AND the
//    alpha. The outgoing colour is a constant grey (the source colour repeated
//    four times) and all the information is in .a. That is what pairs with
//    stub_default_ma_ps.sc, whose pixel stage does
//        res.rgb = lerp( res.rgb, I.Color.rgb, I.Color.a );
//        res.a  *= I.Color.a;
//    - i.e. it FADES the texture against a neutral grey and makes the result's own
//    alpha follow the fade. Contrast stub_notransform_t_m2_vs.sc, which instead
//    TINTS: `float4(I.Color.bgr * 2, 1.0f)`, colour-preserving and forced opaque.
//    The two are complementary and neither is a variant of the other.
//
// 2. The projection divides by the LITERALS 1024 and 768 rather than by
//    screen_res.zw. Every other stub in this family uses the uniform
//    (`I.P.x * screen_res.z * 2 - 1`) and keeps the 1024/768 form commented out -
//    this one has it live and does not declare screen_res at all. The pixel centre
//    to pixel corner shift (I.P.xy += 0.5f) and the Y flip ((...) * -1) are the
//    same as everywhere else and are still required.
//
// The hardcoded 1024x768 means the pass only covers the middle of the screen at any
// other resolution - it is a reference bug, kept verbatim because the port rule is
// 1:1 with R4, not "correct". u_screenRes is declared here anyway so the uniform
// set matches the family's, and is deliberately NOT used.
uniform vec4 u_screenRes;

void main()
{
    vec4 P = vec4(a_position, 1.0);
    P.xy += 0.5;
    P.x = P.x / 1024.0 * 2.0 - 1.0;
    P.y = (P.y / 768.0 * 2.0 - 1.0) * -1.0;
    gl_Position = P;
    v_texcoord0 = a_texcoord0;
    v_color0 = a_color0.aaaa;
}
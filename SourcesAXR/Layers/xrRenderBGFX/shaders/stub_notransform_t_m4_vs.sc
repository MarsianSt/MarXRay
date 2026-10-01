$input a_position, a_texcoord0, a_color0
$output v_texcoord0, v_color0
#include <bgfx_shader.sh>

// AXR r3/stub_notransform_t_m4.vs, 1:1 - the same file as stub_notransform_t_m2.vs.
//
//   #include "common_iostructs.h"
//   uniform float4 screen_res;
//   v2p_TL main ( v_TL_positiont I )
//   {
//       v2p_TL O;
//       {
//           I.P.xy += 0.5f;
//           O.HPos.x = I.P.x * screen_res.z * 2 - 1;
//           O.HPos.y = (I.P.y * screen_res.w * 2 - 1) * -1;
//           O.HPos.zw = I.P.zw;
//       }
//       O.Tex0  = I.Tex0;
//       O.Color = float4( I.Color.bgr * 2, 1.0f );
//       return O;
//   }
//
// r3/stub_notransform_t_m2.vs and r3/stub_notransform_t_m4.vs are byte-identical in
// this tree - same projection, same colour line, same everything. That is not a
// transcription accident on this side: both files were compared and both carry
// `float4( I.Color.bgr * 2, 1.0f )`. They exist as two names because the UI passes
// name the vertex stub per MODE and the mode is what selects the pair
// (stub_notransform_t + stub_default for m0/m1, ..._m2 + ..._m4 for the same body
// under a different mode label), and R4's recorder looks the name up by string.
//
// Keeping both rather than aliasing one to the other is the file-set rule this port
// follows: the reference has two files, so this port has two files, and they are
// separate bgfx programs the C++ can select between. If a future pass ever needs m2
// and m4 to differ, this is the pair that has to change - nothing here should be
// read as "they are meant to be the same".
uniform vec4 u_screenRes;

void main()
{
    vec4 P = vec4(a_position, 1.0);
    P.xy += 0.5;
    P.x = P.x * u_screenRes.z * 2.0 - 1.0;
    P.y = (P.y * u_screenRes.w * 2.0 - 1.0) * -1.0;
    gl_Position = P;
    v_texcoord0 = a_texcoord0;
    v_color0 = vec4(a_color0.bgr * 2.0, 1.0);
}
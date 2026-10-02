$input a_position, a_texcoord0, a_color0
$output v_texcoord0, v_color0
#include <bgfx_shader.sh>

// AXR r3/stub_notransform_t_m4.vs, 1:1.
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
//       O.Color = float4( I.Color.bgr * 4, 1.0f );
//       return O;
//   }
//
// r3/stub_notransform_t_m2.vs and r3/stub_notransform_t_m4.vs differ in EXACTLY ONE
// character of live code: m2 writes `I.Color.bgr * 2` (its own :19) and m4 writes
// `I.Color.bgr * 4`. Everything else - the same projection block, the same
// `, 1.0f` alpha replacement, the same commented-out /1024 /768 lines - is
// byte-identical between the two reference files. That scalar is the whole reason
// the pair exists: the UI passes name the vertex stub per MODE
// (Blender_Screen_SET.cpp:120 `stub_notransform_t_m4` / :129 `..._t_m2` / :136
// `..._t`), the mode selects the pair, and the mode's brightness grade is the
// multiplier - m4 lifts the vertex colour one stop above m2, so writing m2's `2`
// into m4 loses a stop of UI brightness.
//
// Keeping both files rather than aliasing one to the other is the file-set rule this
// port follows: the reference has two files, so this port has two files, and they
// are separate bgfx programs the C++ can select between.
uniform vec4 u_screenRes;

void main()
{
    vec4 P = vec4(a_position, 1.0);
    P.xy += 0.5;
    P.x = P.x * u_screenRes.z * 2.0 - 1.0;
    P.y = (P.y * u_screenRes.w * 2.0 - 1.0) * -1.0;
    gl_Position = P;
    v_texcoord0 = a_texcoord0;
    // r3/stub_notransform_t_m4.vs:19 - bgr * 4. NOT 2: see the header note.
    v_color0 = vec4(a_color0.bgr * 4.0, 1.0);
}

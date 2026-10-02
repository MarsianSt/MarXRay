$input a_position, a_color0, a_texcoord0
$output v_color0, v_texcoord0

#include <bgfx_shader.sh>

// AXR r3/stub_notransform_t.vs, 1:1 - the textured UI / HUD quad stub, the vertex
// stage of bgfxUITexturedProgramGet / bgfxFontProgramGet / bgfxUIProgramGet
// (bgfxUIProgram.cpp:69 / :139 / :156, all three r_Pass pairs that pair this stub
// with stub_default.ps, hud_font.ps and simple_color.ps in Blender_Screen_SET.cpp:
//106-136).
//
//   #include "common_iostructs.h"
//   uniform float4 screen_res;      // Screen resolution (x-Width,y-Height, zw - 1/resolution)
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
//       O.Color = I.Color.bgra;      // swizzle vertex colour
//       return O;
//   }
//
// Despite the family name this stub DOES project - it is a position-and-texture
// stub (v_TL_positiont, POSITIONT semantics), not the plain passthrough of
// stub_notransform_vs.sc, and it shares the projection block verbatim with
// stub_notransform_t_m2/t_m4/postpr/aa_aa/build/filter. The block is:
//
//   I.P.xy += 0.5f;                                 pixel centre -> pixel corner
//   O.HPos.x =  I.P.x * screen_res.z * 2 - 1;        screen_res.zw is 1/resolution
//   O.HPos.y = -(I.P.y * screen_res.w * 2 - 1);      clip space +Y up vs screen +Y down
//   O.HPos.zw = I.P.zw;                              depth passes through untouched
//
// bgra is unpack_D3DCOLOR (common_functions.h:114) and is not cosmetic: the CPU
// repack copies D3DCOLOR bytes verbatim (bgfxRenderCompat.cpp:1298-1301), so
// skipping the swizzle feeds BGRA and every modulated UI colour comes out
// channel-swapped. Note the difference from the m2/m4 siblings: those REPLACE the
// alpha with 1 (`float4(I.Color.bgr * k, 1.0f)`), this one carries it through.
//
// BINDING NOTE (C++ side, not done here): this file needs u_screenRes =
// (width, height, 1/width, 1/height). Only the sunshafts path creates and sets that
// uniform today (bgfxHDR.cpp:898 / :4736). bgfxUIRender::TransformToClipSpace
// (xrRenderBGFX.cpp:155-178) already performs the identical projection on the CPU
// before submitting, so C++ has to either bind u_screenRes and stop pre-projecting,
// or hand the shader raw pixel coordinates - the two must not both do it.
uniform vec4 u_screenRes;

void main()
{
    vec4 P = vec4(a_position, 1.0);
    P.xy += 0.5;
    P.x = P.x * u_screenRes.z * 2.0 - 1.0;
    P.y = (P.y * u_screenRes.w * 2.0 - 1.0) * -1.0;
    gl_Position = P;
    v_color0 = vec4(a_color0.b, a_color0.g, a_color0.r, a_color0.a);
    v_texcoord0 = a_texcoord0;
}

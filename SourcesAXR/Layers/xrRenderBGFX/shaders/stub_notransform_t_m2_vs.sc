$input a_position, a_texcoord0, a_color0
$output v_texcoord0, v_color0
#include <bgfx_shader.sh>

// AXR r3/stub_notransform_t_m2.vs, 1:1 - the pixel-position stub that scales the
// vertex colour for UI mode 2.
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
//       O.Color = float4( I.Color.bgr * 2, 1.0f );    // swizzle vertex colour
//       return O;
//   }
//
// Identical to stub_notransform_t_vs.sc except for the one line that gives this
// stub its name: `O.Color = float4(I.Color.bgr * 2, 1.0f)` at :19. Three things
// happen in it, and all three are the point of the m2 variant:
//
// 1. `I.Color.bgr` - the bgra swizzle (unpack_D3DCOLOR, common_functions.h:114),
//    dropping the source alpha. Every R4 vertex stage that reads a D3DCOLOR does
//    this, because the CPU repack copies the bytes verbatim (bgfxRenderCompat.cpp:
//    1298-1301) and they arrive BGRA.
//
// 2. `* 2` - a GAMMA encode of the vertex colour. The UI quad's colour is authored
//    in whatever space the UI texture pipeline works in, and the *2 here lifts it
//    into the range the pixel stage multiplies the texture by, so that
//    `lerp(tex, color, color.a)` in stub_default_ps.sc / stub_notransform_t's
//    partner lands in linear space. It is a two-stop gamma approximation, not a
//    pow, and dropping it makes every modulated UI element visibly darker.
//
// 3. `, 1.0f` - the alpha is REPLACED with 1, not carried. In this variant the
//    alpha of the source colour is consumed by the rgb scaling and the outgoing
//    alpha is opaque. Contrast stub_notransform_t_ma_vs.sc, which does the
//    opposite - it keeps the alpha channel and discards the colour
//    (`O.Color = I.Color.aaaa`) - and stub_default_ma_ps.sc, whose pixel stage
//    multiplies res.a by I.Color.a. The two variants are the two halves of
//    "tint" and "fade", and mixing them up either doubles the fade or loses it.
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
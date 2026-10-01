$input a_position, a_texcoord0, a_color0
$output v_texcoord0, v_color0
#include <bgfx_shader.sh>

// AXR r3/stub_notransform.vs, 1:1 - the pixel-position stub.
//
//   #include "common_iostructs.h"
//   v2p_TL main ( v_TL I )
//   {
//       v2p_TL O;
//       O.HPos  = I.P;             <- passthrough, NOT a projection
//       O.Tex0  = I.Tex0;
//       O.Color = I.Color.bgra;    // swizzle vertex colour
//       return O;
//   }
//
// The name says what it does and it is the reason this stub exists rather than a
// real projection: O.HPos is I.P UNCHANGED, so the vertex is already in clip space
// and the pass is a screen-space overlay rasterised exactly where the caller put
// it. Every UI/HUD quad in the port is rasterised this way - bgfx gives the pass
// clip-space coordinates directly - which is why the identity here is correct and
// not a missing transform. Compare stub_notransform_aa_aa_vs.sc, which DOES
// project, and stub_notransform_t_vs.sc, which projects in reverse.
//
// The vertex-colour swizzle at :12 is `I.Color.bgra` - unpack_D3DCOLOR
// (common_functions.h:114), the bgra swizzle every R4 vertex stage that reads a
// D3DCOLOR does. It is not cosmetic: the CPU repack copies D3DCOLOR bytes
// verbatim (bgfxRenderCompat.cpp:1298-1301), so skipping it feeds BGRA and every
// modulated UI colour comes out channel-swapped.
void main()
{
    gl_Position = vec4(a_position, 1.0);
    v_texcoord0 = a_texcoord0;
    v_color0 = vec4(a_color0.b, a_color0.g, a_color0.r, a_color0.a);
}
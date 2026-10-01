$input v_texcoord0
#include <bgfx_shader.sh>

// AXR r3/font2.ps, 1:1 - the INVERTED font pixel stage.
//
//   #include "common.h"
//   float4 main ( p_TL I ) : SV_Target
//   {
//       float4 r = s_base.Sample( smp_base, I.Tex0 );
//       r.w = 1 - r.w;
//       return r;
//   }
//
// Three lines, and all of them are the point: only the ALPHA is inverted, the rgb
// passes through untouched.
//
// The font atlas stores coverage in alpha (the glyph mask), and the UI blends fonts
// with the destination INSTEAD OF blending a white glyph over it - a font whose
// colour is the background colour, i.e. the classic "cut-out" text. That only
// works with an inverted coverage: a fully covered glyph texel becomes
// alpha = 1 - 1 = 0 and therefore shows the BACKGROUND through the glyph, and an
// uncovered texel stays alpha 1 and shows the glyph colour. Inverting the rgb as
// well (the commented-out `r.x = 1 - r.x; r.y = ...; r.z = ...` at :13-15) would
// give the opposite convention and render the text as a solid block with holes.
//
// The whole commented-out float4 main() at :10-22 is the earlier tex2D-era
// duplicate and is carried commented, exactly as the reference has it.

// s_base - the font atlas. Sampler stage 0, the pass's only texture.
// smp_base (common_samplers.h) = WRAP / ANISOTROPIC, as the reference asks.
SAMPLER2D(s_base, 0);

void main()
{
    vec4 r = texture2D(s_base, v_texcoord0);
    r.w = 1.0 - r.w;
    gl_FragColor = r;
}
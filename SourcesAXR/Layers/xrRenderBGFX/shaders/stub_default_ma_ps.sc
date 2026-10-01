$input v_texcoord0, v_color0
#include <bgfx_shader.sh>

// AXR r3/stub_default_ma.ps, 1:1 - the pixel stage of the FADE (as opposed to TINT)
// UI pixel stub.
//
//   #include "common.h"
//   //Texture2D s_base;  //sampler smp_base;      <- both commented in the reference
//   float4 main ( p_TL I ) : SV_Target
//   {
//       float4 res = s_base.Sample( smp_base, I.Tex0 );
//       res.rgb = lerp( res.rgb, I.Color.rgb, I.Color.a );
//       res.a  *= I.Color.a;
//       //  clip(res-m_AlphaRef);
//       //  clip(res-0.5);
//       return res;
//   }
//
// The pair with stub_notransform_t_ma_vs.sc, and the whole contract is in the two
// lines at :15-16:
//
//   res.rgb = lerp( res.rgb, I.Color.rgb, I.Color.a );
//   res.a  *= I.Color.a;
//
// The vertex stage wrote `O.Color = I.Color.aaaa` - a constant grey carrying the
// requested fade in .a - so I.Color.rgb IS that grey and the lerp is the fade: at
// I.Color.a = 0 the texture passes through untouched, at 1 the element is gone
// into neutral grey. The second line multiplies the TEXTURE'S OWN ALPHA by the same
// factor, which is what makes a fading UI element lose its coverage as well as its
// colour - without it the element would still occlude whatever is behind it while
// being invisible. stub_default_ps.sc's TINT arm does neither: it lerps toward
// I.Color.rgb with I.Color.a and leaves res.a alone.
//
// Two commented lines are carried commented, exactly as the reference has them:
// `clip(res-m_AlphaRef)` would be the alpha-test cut-out and `clip(res-0.5)` a
// fixed one. m_AlphaRef is not declared in this tree, which is why the line is dead
// here and not merely disabled.
//
// The sampler is declared locally even though the reference comments the
// declaration out and relies on common.h's s_base - the .sc subset has no implicit
// globals. Stage 0: this is the stub's only texture. smp_base = WRAP / ANISOTROPIC
// (common_samplers.h), which for a UI quad sampled inside its own atlas is the
// reference's choice; with a CLAMP sampler the quad's edge texels would be fine
// here, but the anisotropic filter is what the UI atlas relies on when the quad is
// minified by distance.
SAMPLER2D(s_base, 0);

void main()
{
    vec4 res = texture2D(s_base, v_texcoord0);
    res.rgb = lerp(res.rgb, v_color0.rgb, v_color0.a);
    res.a *= v_color0.a;
    gl_FragColor = res;
}
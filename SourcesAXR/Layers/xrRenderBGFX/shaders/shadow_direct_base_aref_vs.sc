$input a_position, a_texcoord0
$output v_texcoord0
#include <bgfx_shader.sh>

// AXR r3/shadow_direct_base_aref.vs - the alpha-tested static shadow caster, the
// vertex half of the pair whose pixel half is shadow_direct_base_aref_ps.sc.
//
// Reference body, r3/shadow_direct_base_aref.vs:11-22:
//
//   struct a2v { float4 P : POSITION; int2 tc0 : TEXCOORD0; };
//   v2p_shadow_direct_aref main ( v_static I )
//   {
//       v2p_shadow_direct_aref O;
//       O.hpos  = mul( m_WVP, I.P );
//       O.tc0   = unpack_tc_base( I.tc, I.T.w, I.B.w );   // copy tc
//   #ifndef USE_HWSMAP
//       O.depth = O.hpos.z;
//   #endif
//       return O;
//   }
//
// The ONE thing that separates this writer from shadow_direct_base_vs.sc is
// `O.tc0 = unpack_tc_base(...)` at :17 - the texture coordinate the pixel stage's
// `clip(C.w - def_aref)` runs on (shadow_direct_base_aref.ps:10/:15). Without it
// v2p_shadow_direct_aref (common_iostructs.h:387-391) would carry no tc0 at all,
// the alpha test would have nothing to test, and every cut-out texel of every
// alpha-tested static surface would cast a solid shadow disc. That single line is
// the entire reason this variant exists.
//
// unpack_tc_base(I.tc, I.T.w, I.B.w) (common_functions.h:89-92) is
//     (tc.xy + float2(du, dv)) * (32.0 / 32768.0)
// - the base-map uv plus the du/dv half-texel nudge that T.w / B.w carry, scaled
// from 32-bit to 64-bit precision. The port's CPU vertex repack has already
// applied both (bgfxRenderCompat.cpp, the same repack deffer_base_flat_vs.sc and
// deffer_terrain_flat_d_vs.sc rely on), so a_texcoord0 arrives at the reference's
// `tc` and is passed straight through.
//
// u_modelViewProj substitutes for m_WVP; see shadow_direct_base_vs.sc for why.
// O.depth is not written (no HW depth comparison on this backend); v_texcoord0
// here IS the tc0 the pixel stage reads - it is not a dummy carrier, unlike in
// shadow_direct_base_vs.sc.
void main()
{
    gl_Position = mul(u_modelViewProj, vec4(a_position, 1.0));
    v_texcoord0 = a_texcoord0;
}
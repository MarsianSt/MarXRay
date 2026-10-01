$input a_position, a_texcoord0
$output v_texcoord0
#include <bgfx_shader.sh>

// AXR r3/shadow_direct_model_aref.vs - the ALPHA-TESTED skinned model shadow
// caster. Vertex half of the pair whose pixel half is
// shadow_direct_model_aref_ps.sc (which carries the clip(C.w - def_aref) the tc0
// below feeds).
//
// Reference body, r3/shadow_direct_model_aref.vs:8-15 plus the dispatch:
//
//   v2p_shadow_direct_aref _main( v_model I )
//   {
//       v2p_shadow_direct_aref O;
//       float4 hpos = mul( m_WVP, I.P );
//       O.hpos  = hpos;
//       O.tc0   = I.tc;
//   #ifndef USE_HWSMAP
//       O.depth = O.hpos.z;
//   #endif
//       return O;
//   }
//   #ifdef SKIN_NONE
//   v2p_shadow_direct_aref main(v_model v)                   { return _main(v); }
//   #endif
//   #ifdef SKIN_0
//   v2p_shadow_direct_aref main(v_model_skinned_0 v)         { return _main(skinning_0(v)); }
//   #endif
//   ... SKIN_1 .. SKIN_4 the same ...
//
// The only statement that differs from the non-aref shadow_direct_model.vs is
// `O.tc0 = I.tc;` at :11 - and note it is the RAW I.tc, NOT the
// unpack_tc_base(I.tc, I.T.w, I.B.w) that shadow_direct_base_aref.vs:17 uses. That
// asymmetry is the reference's own: the static aref caster carries the half-texel
// du/dv nudge, the model aref caster does not, because a model is sampled with its
// own linear filtering at its own scale and the static caster's base map is the
// one that needs the nudge. Ported as written - v_texcoord0 = a_texcoord0, no
// repack.
//
// The SKINNING DISPATCH is not ported as five entry points, for the same reason as
// in shadow_direct_model_vs.sc: bgfx compiles one program per .sc file and this
// port's skinning is already applied per vertex in the deffer stage (see
// deffer_model_flat_vs.sc), so the skinned position arrives through bgfx's
// instance transform and the five SKIN_* permutations of the reference collapse
// into the single entry point below.
//
// u_modelViewProj substitutes for m_WVP; see shadow_direct_base_vs.sc.
// O.depth is not written (no HW depth comparison on this backend). v_texcoord0
// here is the tc0 the pixel stage's clip() reads, not a dummy carrier.
void main()
{
    gl_Position = mul(u_modelViewProj, vec4(a_position, 1.0));
    v_texcoord0 = a_texcoord0;
}
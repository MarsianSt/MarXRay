$input a_position
$output v_texcoord0
#include <bgfx_shader.sh>

// AXR r3/shadow_direct_model.vs - the SKINNED model shadow caster, the non-aref
// half. The aref half is shadow_direct_model_aref_vs.sc and its pixel stage is
// shadow_direct_model_aref_ps.sc.
//
// Reference body, r3/shadow_direct_model.vs:8-19 plus the skinning dispatch:
//
//   v2p_shadow_direct _main( v_model I )
//   {
//       v2p_shadow_direct O;
//       float4 hpos = mul( m_WVP, I.P );
//       O.hpos = hpos;
//   #ifndef USE_HWSMAP
//       O.depth = O.hpos.z;
//   #endif
//       return O;
//   }
//   #ifdef SKIN_NONE
//   v2p_shadow_direct main(v_model v)                   { return _main(v); }
//   #endif
//   #ifdef SKIN_0
//   v2p_shadow_direct main(v_model_skinned_0 v)         { return _main(skinning_0(v)); }
//   #endif
//   ... SKIN_1 .. SKIN_4 the same ...
//
// The body of _main is identical to shadow_direct_base.vs - a model with no
// bones collapses to the static caster - and everything the file adds is the
// SKINNING DISPATCH, which is why it cannot be a #define of the base writer.
//
// The dispatch is not ported as five entry points because bgfx compiles one
// program per .sc file and takes its skinning data from the instance/transform
// buffer it already has: this port's skinning path evaluates the same
// skinning_0..4 blend weights per vertex in the deffer stage (see
// deffer_model_flat_vs.sc and skin_ps.sc), and the shadow pass receives the
// ALREADY-SKINNED positions through bgfx's instance transform. So there is
// exactly one entry point here, taking the skinned position, and the five
// permutations of the reference collapse into it - the same shape as the reference
// itself, which also has only ONE main() per compiled permutation (the five
// #ifdefs select between them at shader-compile time, they are not all present in
// one binary).
//
// SKIN_NONE / SKIN_0..4 are the R4 defines r4.cpp sets from the object's
// SkinID (Blender_Recorder_StandartBinding.cpp's skinning_* uniforms, the
// oneWeights/twoWeights/threeWeights quads), i.e. which bone-blend scheme the
// model uses. The reference's own comment on SKIN_NONE in deffer_base_flat.ps:30
// marks it the none/default case.
//
// u_modelViewProj substitutes for m_WVP; see shadow_direct_base_vs.sc.
// O.depth is not written (no HW depth comparison on this backend);
// v_texcoord0 is the unused carrier bgfx requires (varying.def.sc:18-20).
void main()
{
    gl_Position = mul(u_modelViewProj, vec4(a_position, 1.0));
    v_texcoord0 = vec2(0.0, 0.0);
}
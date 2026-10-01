$input a_position, a_texcoord0
$output v_texcoord0
#include <bgfx_shader.sh>

// AXR r3/shadow_direct_tree_s.vs - the "_s" tree caster, the tree_wave variant.
// The whole reference file is two lines:
//
//   #define USE_TREEWAVE
//   #include "shadow_direct_tree.vs"
//
// i.e. this IS shadow_direct_tree.vs with USE_TREEWAVE defined, and the only
// difference that define makes is inside the shared body
// (r3/shadow_direct_tree.vs:31-40):
//
//   #ifdef  USE_TREEWAVE
//       wind_result = 0;
//   #else
//   #ifdef  USE_AREF
//       tc          = (I.tc * consts).xy;
//       wind_result = ssfx_wind_tree_branches( pos, H, tc.y, ssfx_wind_setup() );
//   #else
//       wind_result.xz = ssfx_wind_tree_trunk( pos, H, ssfx_wind_setup() ).xy;
//   #endif
//   #endif
//
// So the TREEWAVE arm sets wind_result to zero and calls NEITHER wind function: it
// is the un-animated caster. It reaches this file because Blender_tree.cpp:146
// picks it for the `tree_s` impostor geometry -
//
//   if (oNotAnTree.value) { tvs = "tree_s"; tvs_s = "shadow_direct_tree_s"; }
//
// and :179-186 then appends _aref for the blend variant. So the four tree casters
// are this body times USE_TREEWAVE (this file / shadow_direct_tree_aref_vs.sc)
// times USE_AREF (the other two):
//
//   shadow_direct_tree_vs.sc            USE_TREEWAVE off, USE_AREF off  -> trunk wind
//   shadow_direct_tree_aref_vs.sc       USE_TREEWAVE off, USE_AREF on   -> branch wind + tc0
//   shadow_direct_tree_s_vs.sc          USE_TREEWAVE on,  USE_AREF off  -> NO wind (this)
//   shadow_direct_tree_s_aref_vs.sc     USE_TREEWAVE on,  USE_AREF on   -> NO wind + tc0
//
// which is exactly the 2x2 the _vs suffix family names. The impostor branch gets
// no wind because a single low-poly card has no per-vertex branch parameter to
// sway - tc.y would be constant across it, so animating it would just rock the
// whole card rigidly.
//
// The body below is shadow_direct_tree_vs.sc with the wind arm resolved to the
// USE_TREEWAVE one, i.e. wind_result = 0. Everything else - the two-step transform,
// H = pos.y - m_xform._24, the unused v_texcoord0 carrier - is shared with that file
// and documented there; only what this permutation changes is repeated here.
uniform mat4 u_treeXform;
// The tree xform's fourth row - the tree's base Y, i.e. m_xform._24.
uniform vec4 u_treeBase;
// consts - r3/shadow_direct_tree.vs:14. Only used on the USE_AREF arm.
uniform vec4 u_treeConsts;
// ssfx_wind_setup() - screenspace_wind.h. Unused on this arm (wind_result = 0), and
// declared so the file set matches the reference's uniform set.
uniform vec4 u_ssfxWindSetup;

void main()
{
    // Transform to world coords.
    vec3 pos = (u_treeXform * vec4(a_position, 1.0)).xyz;
    // Height of vertex (scaled, rotated, etc.).
    float H = pos.y - u_treeBase.x;
    // USE_TREEWAVE arm: wind_result = 0. No wind function is called - see the
    // header note for why the impostor variant is the un-animated one.
    vec3 wind_result = vec3(0.0);
    vec4 f_pos = vec4(pos.xyz + wind_result.xyz, 1.0);
    gl_Position = mul(u_modelViewProj, f_pos);
    // USE_AREF is not defined here, so O.tc0 is not written and v_texcoord0 is the
    // unused carrier bgfx requires (varying.def.sc:18-20).
    v_texcoord0 = vec2(0.0, 0.0);
}
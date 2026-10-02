$input a_position, a_texcoord0
$output v_texcoord0
#include <bgfx_shader.sh>
#include <screenspace_wind.h>

// AXR r3/shadow_direct_tree_s_aref.vs - the alpha-tested TREEWAVE caster: the
// `_s` (impostor) tree with USE_AREF on. The whole reference file is two lines:
//
//   #define USE_AREF
//   #include "shadow_direct_tree_s.vs"
//
// which composes with shadow_direct_tree_s_vs.sc (`#define USE_TREEWAVE` +
// `#include "shadow_direct_tree.vs"`) into the shared body with BOTH defines on.
// It is the fourth corner of the 2x2 and the only one with neither wind call:
//
//   shadow_direct_tree_vs.sc         USE_TREEWAVE off, USE_AREF off -> trunk wind,  no tc0
//   shadow_direct_tree_aref_vs.sc    USE_TREEWAVE off, USE_AREF on  -> branch wind + tc0
//   shadow_direct_tree_s_vs.sc       USE_TREEWAVE on,  USE_AREF off -> no wind,    no tc0
//   shadow_direct_tree_s_aref_vs.sc  USE_TREEWAVE on,  USE_AREF on  -> no wind,    + tc0 (this)
//
// The composition order matters and is not commutative in general: the inner
// include is shadow_direct_tree_s.vs, so USE_TREEWAVE is defined before
// USE_AREF is even seen, and the body's `#ifdef USE_TREEWAVE` arm
// (r3/shadow_direct_tree.vs:31-33) is taken FIRST - it short-circuits to
// `wind_result = 0` and the USE_AREF branch-wind arm below it is never reached,
// even though USE_AREF is defined.
//
// So this caster animates NOT AT ALL and is still alpha-tested: it is the
// impostor branch's shadow (Blender_tree.cpp:146 picks `tree_s` when
// oNotAnTree, :179-186 appends _aref for the blend variant), and an impostor is a
// single low-poly card with no per-vertex branch parameter to sway - tc.y is
// constant across it, so animating it would rock the whole card rigidly instead of
// swaying branches. The tc still has to be produced, because the alpha test needs
// it, which is why `tc = (I.tc * consts).xy` survives the USE_TREEWAVE arm even
// though the wind call that used tc.y does not.
//
// Everything else is the shared body: the two-step transform, H = pos.y -
// m_xform._24, and O.tc0 = tc. See shadow_direct_tree_vs.sc for the transform and
// shadow_direct_tree_aref_vs.sc for the tc scaling.
// screenspace_wind.h is included above because the reference's
// shadow_direct_tree.vs includes it unconditionally, so all four casters share the
// uniform block even though neither wind function is reached on this arm. The header
// owns u_treeBase (= m_xform._24) plus wind_params, ssfx_wsetup_grass,
// ssfx_wsetup_trees, ssfx_wind_anim and the s_waves sampler; redeclaring any of them
// here would be a GLSL duplicate-uniform error.
uniform mat4 u_treeXform;
// consts - r3/shadow_direct_tree.vs:14. `tc = (I.tc * consts).xy`, the
// de-quantisation of the per-vertex branch parameter.
uniform vec4 u_treeConsts;

void main()
{
    // Transform to world coords.
    vec3 pos = (u_treeXform * vec4(a_position, 1.0)).xyz;
    // Height of vertex (scaled, rotated, etc.). r3/shadow_direct_tree.vs:27 -
    // `H = pos.y - m_xform._24`, and m_xform._24 is u_treeBase.x.
    float H = pos.y - u_treeBase.x;
    // USE_AREF arm still computes tc - it is what the alpha test consumes - but
    // USE_TREEWAVE takes precedence for the animation and no wind function is
    // called with it.
    vec2 tc = (a_texcoord0 * u_treeConsts.xy).xy;
    vec3 wind_result = vec3(0.0);
    vec4 f_pos = vec4(pos.xyz + wind_result.xyz, 1.0);
    gl_Position = mul(u_modelViewProj, f_pos);
    v_texcoord0 = tc;
}
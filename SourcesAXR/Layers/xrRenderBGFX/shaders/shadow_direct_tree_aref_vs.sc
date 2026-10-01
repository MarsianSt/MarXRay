$input a_position, a_texcoord0
$output v_texcoord0
#include <bgfx_shader.sh>

/**
 * @ Version: SCREEN SPACE SHADERS - UPDATE 19
 * @ Description: Trees - Shadows
 * @ Modified time: 2023-12-16 13:42
 * @ Author: https://www.moddb.com/members/ascii1457
 * @ Mod: https://www.moddb.com/mods/stalker-anomaly/addons/screen-space-shaders
 */

// AXR r3/shadow_direct_tree_aref.vs - the alpha-tested tree caster. The whole
// reference file is two lines:
//
//   #define USE_AREF
//   #include "shadow_direct_tree.vs"
//
// i.e. this IS shadow_direct_tree.vs with USE_AREF defined, and the define selects
// which of two things happens inside the shared body
// (r3/shadow_direct_tree.vs:20-24 and :35-45 and :54-56):
//
//   1. The output STRUCT: v_shadow_direct_aref / v2p_shadow_direct_aref
//      (common_iostructs.h:375-379 and :387-391) instead of the plain
//      v_shadow_direct / v2p_shadow_direct (:381-384 and :393-396). Only the aref
//      struct carries a texture coordinate - float4 tc : TEXCOORD0 in, float2 tc0
//      : TEXCOORD1 out - which is the coordinate the pixel stage's alpha test runs
//      on.
//
//   2. The wind function: ssfx_wind_tree_branches( pos, H, tc.y, ... ) instead of
//      ssfx_wind_tree_trunk( pos, H, ... ), and the tc itself is produced first:
//          tc = (I.tc * consts).xy;
//      The branches sway PER BRANCH, keyed on the vertex's branch parameter tc.y
//      scaled out of its quantised integer form by `consts`
//      ({1/quant, 1/quant, ???, ???}, r3/shadow_direct_tree.vs:14) - which is why
//      the alpha-tested casters and the plain ones animate differently and cannot
//      be one shader.
//
//   3. `O.tc0 = tc;` is written (:54-56), and THAT is the line that makes the pair
//      worth having: shadow_direct_base_aref_ps.cl's clip(C.w - def_aref) needs a
//      coordinate, and without it every leaf texel and every branch silhouette in
//      the canopy would cast a solid shadow disc instead of a cut-out one.
//
// The four tree casters are the shared body times USE_TREEWAVE times USE_AREF:
//
//   shadow_direct_tree_vs.sc         USE_TREEWAVE off, USE_AREF off -> trunk wind, no tc0
//   shadow_direct_tree_aref_vs.sc    USE_TREEWAVE off, USE_AREF on  -> branch wind + tc0 (this)
//   shadow_direct_tree_s_vs.sc       USE_TREEWAVE on,  USE_AREF off -> no wind,   no tc0
//   shadow_direct_tree_s_aref_vs.sc  USE_TREEWAVE on,  USE_AREF on  -> no wind,   + tc0
//
// The body below is shadow_direct_tree_vs.sc with the USE_AREF arms resolved; the
// transform, H and the two-step multiply are shared and documented there.
//
// The wind function is NOT the reference's body: r3/screenspace_wind.h is not part
// of this port yet (ten other r3 writers use it), so the branch sway returns the
// identity displacement here. The CALL SITE, the tc.y argument and the tc scaling
// are the reference's and are preserved exactly - see shadow_direct_tree_vs.sc for
// the same caveat on the trunk function.
uniform mat4 u_treeXform;
// The tree xform's fourth row - the tree's base Y, i.e. m_xform._24. The wind
// functions take H measured from here, so it decides how far up the tree a vertex
// is.
uniform vec4 u_treeBase;
// consts - r3/shadow_direct_tree.vs:14, the comment "{1/quant, 1/quant, ???, ???}".
// Used here and only here: `tc = (I.tc * consts).xy`, the de-quantisation of the
// per-vertex branch parameter out of its integer form.
uniform vec4 u_treeConsts;
// ssfx_wind_setup() - screenspace_wind.h.
uniform vec4 u_ssfxWindSetup;

// ssfx_wind_tree_branches, declared rather than inlined: screenspace_wind.h is not
// part of this port yet and is shared by ten other r3 writers. Returns the identity
// displacement here; the signature is the reference's.
vec3 ssfx_wind_tree_branches(vec3 pos, float H, float tc_y, vec4 setup)
{
    return vec3(0.0);
}

void main()
{
    // Transform to world coords.
    vec3 pos = (u_treeXform * vec4(a_position, 1.0)).xyz;
    // Height of vertex (scaled, rotated, etc.).
    float H = pos.y - u_treeBase.x;
    // USE_AREF arm: the branch parameter, de-quantised.
    vec2 tc = (a_texcoord0 * u_treeConsts.xy).xy;
    // The per-branch sway, keyed on tc.y - the branch the vertex belongs to.
    vec3 wind_result = ssfx_wind_tree_branches(pos, H, tc.y, u_ssfxWindSetup);
    vec4 f_pos = vec4(pos.xyz + wind_result.xyz, 1.0);
    gl_Position = mul(u_modelViewProj, f_pos);
    // The line the whole aref tree pass exists for: the tc0 the pixel stage's
    // clip(C.w - def_aref) runs on.
    v_texcoord0 = tc;
}
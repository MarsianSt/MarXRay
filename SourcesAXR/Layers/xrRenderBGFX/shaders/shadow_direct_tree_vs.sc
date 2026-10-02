$input a_position, a_texcoord0
$output v_texcoord0
#include <bgfx_shader.sh>
#include <screenspace_wind.h>

/**
 * @ Version: SCREEN SPACE SHADERS - UPDATE 19
 * @ Description: Trees - Shadows
 * @ Modified time: 2023-12-16 13:42
 * @ Author: https://www.moddb.com/members/ascii1457
 * @ Mod: https://www.moddb.com/mods/stalker-anomaly/addons/screen-space-shaders
 */

// AXR r3/shadow_direct_tree.vs - the tree-branch shadow caster, and the shared
// body of the three tree casters: this one (plain), shadow_direct_tree_s_vs.sc
// (`#define USE_TREEWAVE` + include, i.e. the tree_wave variant), and
// shadow_direct_tree_aref_vs.sc / shadow_direct_tree_s_aref_vs.sc (the two
// `#define USE_AREF` + include wrappers).
//
// Reference body, r3/shadow_direct_tree.vs:20-64:
//
//   uniform float3x4 m_xform;
//   uniform float4   consts;      // {1/quant, 1/quant, ???, ???}
//   #include "screenspace_wind.h"
//   #ifdef USE_AREF
//   v2p_shadow_direct_aref main ( v_shadow_direct_aref I )
//   #else
//   v2p_shadow_direct      main ( v_shadow_direct      I )
//   #endif
//   {
//       float3 pos = mul( m_xform, I.P );
//       float  H   = pos.y - m_xform._24;    // height of vertex
//       float2 tc  = 0;
//       float3 wind_result = 0;
//   #ifdef USE_TREEWAVE
//       wind_result = 0;
//   #else
//   #ifdef USE_AREF
//       tc = (I.tc * consts).xy;
//       wind_result = ssfx_wind_tree_branches( pos, H, tc.y, ssfx_wind_setup() );
//   #else
//       wind_result.xz = ssfx_wind_tree_trunk( pos, H, ssfx_wind_setup() ).xy;
//   #endif
//   #endif
//       float4 f_pos = float4( pos.xyz + wind_result.xyz, 1 );
//       O.hpos = mul( m_VP, f_pos );
//   #ifdef USE_AREF
//       O.tc0 = tc;
//   #endif
//   #ifndef USE_HWSMAP
//       O.depth = O.hpos.z;
//   #endif
//       return O;
//   }
//
// Three things here are unlike every other caster and all three are the reason
// this file is separate from shadow_direct_base.vs:
//
// 1. The wind animation. A tree's shadow has to move with the tree, or the
//    canopy's shadow visibly detaches from the canopy. USE_TREEWAVE is the
//    no-animation arm (Blender_tree.cpp:146's `tree_s` / the impostor variant),
//    and the two live arms are ssfx_wind_tree_branches - the per-branch sway, which
//    is the one that needs the vertex's branch parameter tc.y, scaled out of the
//    raw I.tc by `consts` - and ssfx_wind_tree_trunk, the whole-trunk lean, which
//    touches ONLY .xz and leaves y alone. That asymmetry is the reference: the
//    branches move side to side, the trunk does not grow or shrink.
//
// 2. The vertex transform is TWO matrices, not one. pos comes out of m_xform, a
//    float3x4 - the tree's per-instance position/rotation/scale (FTreeVisual's
//    MT_TREE_ST tree matrix) - and only THEN is m_VP applied. The static and
//    model casters have a single m_WVP because their model transform is the
//    identity in the shadow pass (r2_R_sun.cpp:729-731); a tree's is not, because
//    trees are instanced with their own xform. bgfx splits this the other way
//    round - u_modelView is the AXR m_WV and the tree xform arrives through the
//    INSTANCE transform - so the product u_modelView * u_model is what
//    `m_xform * I.P` then `m_VP` computes, and the expression below is written in
//    the port's order while keeping the reference's two-step shape (object -> tree
//    xform -> view/proj).
//
// 3. H, the height above the tree's own base: `pos.y - m_xform._24`. _24 is the
//    fourth row of the float3x4, i.e. the tree's base Y in the tree xform's own
//    space. It is what both wind functions take as their "how far up the tree am I"
//    parameter, and getting it wrong (world-space y instead) makes the whole
//    canopy sway at one amplitude instead of the trunk barely moving and the top
//    bending a lot. In the port the base is the instance transform's translation,
//    which bgfx does not expose to the shader as a separate matrix row, so it is
//    taken from u_modelView's translation - the same quantity, since the tree xform
//    is the instance transform here.
//
// USE_AREF is off in this file (it is the wrapper for shadow_direct_tree_aref_vs.sc
// and shadow_direct_tree_s_aref_vs.sc), so tc stays 0, the BRANCHES wind function is
// not called, and the trunk one fills only .xz. v_texcoord0 is then the unused
// carrier bgfx requires (varying.def.sc:18-20) rather than the tc0 the alpha test
// reads - that is the whole difference between this and the aref pair.
//
// The wind functions themselves live in r3/screenspace_wind.h (ssfx_wind_setup(),
// ssfx_wind_tree_branches, ssfx_wind_tree_trunk), which IS now part of the port -
// it is included above and its bodies are the reference's. That replaces the stub
// pair that used to sit here returning vec3(0), which is what made the tree
// shadows stand still while the canopies they belong to moved.
//
// screenspace_wind.h also OWNS the uniform block the reference declares around the
// body: wind_params, ssfx_wsetup_grass, ssfx_wsetup_trees, ssfx_wind_anim,
// u_treeBase (= m_xform._24) and the s_waves flow-map sampler. The two uniforms the
// vertex stage itself owns stay below. Nothing named u_ssfxWindSetup or u_treeBase
// may be redeclared here - it is a GLSL duplicate-uniform error, and the header's
// own header note 3 explains where u_treeBase came from.
uniform mat4 u_treeXform;
// consts - r3/shadow_direct_tree.vs:14, the comment "{1/quant, 1/quant, ???, ???}".
// xy scale the raw vertex branch parameter I.tc out of its quantised integer form.
// Only used on the USE_AREF arm (see below); declared so the file set matches.
uniform vec4 u_treeConsts;

void main()
{
    // Transform to world coords.
    vec3 pos = (u_treeXform * vec4(a_position, 1.0)).xyz;
    // Height of vertex (scaled, rotated, etc.). r3/shadow_direct_tree.vs:27 -
    // `H = pos.y - m_xform._24`, and m_xform._24 is u_treeBase.x (header note 3).
    float H = pos.y - u_treeBase.x;
    // USE_TREEWAVE is NOT defined in this file (it is the whole content of
    // shadow_direct_tree_s_vs.sc), and USE_AREF is not either, so the live arm is
    // the trunk one - which touches only .xz and leaves .y at 0.
    vec3 wind_result = vec3(0.0);
    wind_result.xz = ssfx_wind_tree_trunk(pos, H, ssfx_wind_setup()).xy;
    vec4 f_pos = vec4(pos.xyz + wind_result.xyz, 1.0);
    // Two-step transform in the reference (m_xform then m_VP); in the port the
    // tree xform IS the instance transform, so it is applied first and the view/proj
    // pair second. See the header note 2.
    gl_Position = mul(u_modelViewProj, f_pos);
    v_texcoord0 = vec2(0.0, 0.0);
}

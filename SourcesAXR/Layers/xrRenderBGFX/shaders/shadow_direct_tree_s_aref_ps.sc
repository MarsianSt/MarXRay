$input v_texcoord0
#include <bgfx_shader.sh>

// AXR r3/shadow_direct_tree_s_aref.vs - the "_s" tree variant (the impostor /
// low-poly stand-in Blender_tree.cpp:146 picks for oNotAnTree, "tree_s"), alpha
// tested - paired with shadow_direct_base_aref.ps.
//
// R4 has no shadow_direct_tree_s_aref.ps; the pixel name is the blend flag alone
// (Blender_tree.cpp:157-158), so this caster reuses shadow_direct_base_aref.ps.
// This file is that body under the tree_s_aref base name, giving the pair a
// self-contained bgfx program.
//
// The vertex half, r3/shadow_direct_tree_s_aref.vs, is a 2-line wrapper:
//     #define USE_AREF
//     #include "shadow_direct_tree_s.vs"
// - identical in shape to shadow_direct_tree_aref.vs. USE_AREF is what selects
// v2p_shadow_direct_aref (the struct carrying tc0, common_iostructs.h:387-391)
// over the plain v2p_shadow_direct (:393-396), i.e. it is what gives the alpha
// test a coordinate. The "_s" body itself differs from the branch body only in
// the foliage wind animation it applies; the shadow-path output is the same
// O.tc0 = I.tc plus the optional O.depth = O.hpos.z.
//
// In this port the coordinate arrives as v_texcoord0; see
// shadow_direct_base_aref_ps.sc for the full note on clip(C.w - def_aref),
// def_aref = aref_params.x (common_defines.h:7) and the USE_HWSMAP branch.
//
// USE_HWSMAP: bgfx exposes no comparison sampler on this backend, so the
// reference's non-HW branch runs and the depth goes out as a float.

uniform vec4 u_arefParams;      // .x = aref_params.x = def_aref (common_defines.h:7)

// s_base (common_samplers.h:12), the leaf/blend card's alpha map, at the one
// texture slot this pass uses - sampler stage 0. smp_linear
// (common_samplers.h): CLAMP across the tile, so a cut-out texel at the border
// cannot bleed a neighbouring cell's alpha into the test.
SAMPLER2D(u_texture, 0);

void main()
{
    vec4 C = texture2D(u_texture, v_texcoord0);
    // clip( C.w - def_aref ), shadow_direct_base_aref.ps:10/:15. Spelled as the
    // discard this pass uses elsewhere (accum_sun_mask_ps.sc:70-73): clip kills
    // the pixel when the argument goes negative, the test is identical.
    if (C.w - u_arefParams.x < 0.0)
        discard;
#ifdef USE_HWSMAP
    return C;
#else
    gl_FragColor = vec4(gl_FragCoord.z, 0.0, 0.0, 1.0);
#endif
}
$input v_texcoord0
#include <bgfx_shader.sh>

// AXR r3/shadow_direct_model_aref.vs - skinned model, alpha-tested - paired with
// shadow_direct_base_aref.ps.
//
// R4 has no shadow_direct_model_aref.ps: the VS name and the PS name are
// independent arguments of C.r_Pass, and Blender_Model_EbB.cpp:167 pairs
//     C.r_Pass("shadow_direct_model", "shadow_direct_base", FALSE);
// with the aref form at the same site being
//     C.r_Pass("shadow_direct_model_aref", "shadow_direct_base_aref", ...)
//
// i.e. the aref model caster REUSES shadow_direct_base_aref.ps verbatim. This
// file is that body under the model_aref base name, so the model_aref pair is a
// complete bgfx program of its own rather than a cross-pair the loader would have
// to resolve by hand - the alpha test, and everything about it, is identical.
//
// The vertex half, r3/shadow_direct_model_aref.vs, is the skinned `_main` over
// v_model with the skinning_0..4 permutations, and it is what puts a texture
// coordinate into the output at all:
//   O.tc0 = I.tc;
// #ifndef USE_HWSMAP
//   O.depth = O.hpos.z;
// #endif
// (shadow_direct_model_aref.vs:8-13). Without USE_AREF the same VS returns
// v2p_shadow_direct, which carries no tc0 (common_iostructs.h:393-396) - so the
// base name alone decides whether the alpha test has a coordinate to run on,
// and this pixel stage must only ever be paired with the _aref vertex half.
// In this port the coordinate arrives as v_texcoord0 (see
// shadow_direct_base_aref_ps.sc for the full note on clip/def_aref and the
// USE_HWSMAP branch).
//
// USE_HWSMAP: bgfx exposes no comparison sampler on this backend, so the
// reference's non-HW branch runs and the depth goes out as a float.

uniform vec4 u_arefParams;      // .x = aref_params.x = def_aref (common_defines.h:7)

// s_base (common_samplers.h:12), the caster's diffuse map, at the one texture
// slot this pass uses - sampler stage 0. smp_linear (common_samplers.h).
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
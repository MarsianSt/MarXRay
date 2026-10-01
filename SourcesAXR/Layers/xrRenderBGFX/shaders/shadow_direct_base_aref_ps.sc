$input v_texcoord0
#include <bgfx_shader.sh>

// AXR r3/shadow_direct_base_aref.ps - alpha-tested variant of the sun
// shadow-map writer.
//
//   #include "common.h"
//   float4 main ( p_shadow_direct_aref I ) : SV_Target
//   {
//   #ifdef USE_HWSMAP
//       float4 C = s_base.Sample( smp_linear, I.tc0 );
//       clip( C.w - def_aref );
//       return C;
//   #else
//       float4 C = tex2D( s_base, I.tc0 );
//       clip( C.w - def_aref );
//       return I.depth;
//   #endif
//   }
//
// This is the pixel stage of EVERY alpha-tested shadow caster in R4:
// Blender_BmmD.cpp:183-184 (static aref geometry), Blender_Model_EbB.cpp:166-167
// (skinned models, VS shadow_direct_model_aref.vs) and Blender_tree.cpp:157-158 /
// :248-249 (VS shadow_direct_tree_aref.vs / shadow_direct_tree_s_aref.vs) all
// name it on the right-hand side of C.r_Pass. The three sibling files
// shadow_direct_{model,tree,tree_s}_aref_ps.sc carry the same body, split per
// VS base name so each aref pair is a self-contained bgfx program.
//
// The alpha test itself is `clip(C.w - def_aref)`, def_aref = aref_params.x
// (common_defines.h:7): the caster's diffuse ALPHA against the material's alpha
// threshold, so cut-out geometry casts a cut-out shadow. Without it every leaf
// texel and every fence slat would be a solid shadow disc, which is exactly the
// bug the aref VS variants exist for - they are the same writer with USE_AREF
// defined (shadow_direct_tree_aref.vs is a 2-line wrapper:
// `#define USE_AREF` + `#include "shadow_direct_tree.vs"`), the define being what
// makes the VS write O.tc0 at all (common_iostructs.h:387-391 v2p_shadow_direct_aref
// vs :393-396 v2p_shadow_direct).
//
// USE_HWSMAP: bgfx exposes no comparison sampler on this backend (see
// shadow_ps.sc for the long note), so the port takes the reference's own non-HW
// branch - the depth goes into a colour target as a float and the compare moves
// into deferred_light_ps.sc. The branch is kept verbatim so the aref and the
// non-aref writers select the same side.

uniform vec4 u_arefParams;      // .x = aref_params.x = def_aref (common_defines.h:7)

// s_base (common_samplers.h:12), the caster's diffuse map. Sampler stage 0: in
// R4 this pass has exactly one texture, s_base, and the vertex stage of the pair
// writes no other coordinate, so 0 is the stage its own binder would use.
// smp_linear - linear inside the tile, CLAMP across it (common_samplers.h), which
// matters here: a cut-out texel at the border must not bleed a neighbouring
// atlas cell's alpha into the test.
SAMPLER2D(u_texture, 0);

void main()
{
    vec4 C = texture2D(u_texture, v_texcoord0);
    // clip( C.w - def_aref ) - kill the pixel when the base alpha is below the
    // material threshold. `clip` has no fixed-function counterpart in the
    // deferred path, so it is spelled as the discard the rest of this pass uses
    // (accum_sun_mask_ps.sc:70-73 makes the same substitution for the same
    // reason). Arithmetic is identical: clip discards when the argument < 0.
    if (C.w - u_arefParams.x < 0.0)
        discard;
#ifdef USE_HWSMAP
    return C;
#else
    // I.depth of p_shadow_direct_aref - the reference declares no depth in the
    // aref pixel struct (common_iostructs.h:398-401), it means gl_FragCoord.z,
    // which shadow_ps.sc already writes for the non-aref caster. Same value, one
    // depth channel, so the two programs are interchangeable in the map.
    gl_FragColor = vec4(gl_FragCoord.z, 0.0, 0.0, 1.0);
#endif
}
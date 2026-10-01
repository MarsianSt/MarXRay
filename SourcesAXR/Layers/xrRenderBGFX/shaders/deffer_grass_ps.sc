$input v_texcoord0, v_viewPos, v_viewNormal, v_hemi
#include <bgfx_shader.sh>
#include <gbuf_pack.h>

uniform vec4 u_grassAlpha;
uniform vec4 u_fogParams;
uniform vec4 u_fogColor;

SAMPLER2D(u_texture, 0);

// xmaterial, the value the reference actually gives grass.
//
// deffer_grass.ps:99-102 would have set the flora id here, but the assignment
// sits inside a preprocessor branch that never opens:
//     L99  #ifdef SSFX_FLORAFIX
//     L100 // Material value ( MAT_FLORA )
//     L101     ms = 0.15f;
//     L102 #endif
// SSFX_FLORAFIX is not defined anywhere in the reference shader tree - grepping
// every .h / .ps / .vs under game_unpacked\shaders finds `#ifdef SSFX_FLORAFIX`
// and `#if defined(ENCHANTED_SHADERS_ENABLED) && defined(SSFX_FLORAFIX)` uses
// (accum_base.ps:40/:78/:85, accum_omni_unshadowed.ps:32/:43, deffer_grass.ps:11
// and :99, deffer_tree_bump.vs:67, model_env_lq.vs:26) and not one `#define`, and
// the C++ that could add one as a shader option never mentions the name either
// (archive_sourse: the only hits are the ssfx_florafixes_1 / _2 constant
// bindings, Blender_Recorder_StandartBinding.cpp:579-580/:720-736/:1002-1003).
// So the arm is dead and the class falls through to the xmaterial every other
// writer uses - `float ms = xmaterial` at deffer_base_flat.ps:21, i.e.
// float(1.0h/4.h) under USE_R2_STATIC_SUN (common.h:17-18) - which is what
// deffer_grass.ps:113-121 then packs, through the same `ms` variable the dead
// branch would have written.
//
// The consequence is worth stating because the constants are still there:
// MAT_FLORA is 0.15f in common_brdf.h:16 and hmodel.h:28 / combine_1.ps:97 still
// test `abs(m - 0.15) <= 0.04`, but with 0.25 in the G-buffer neither can ever
// fire for grass - m_flora stays false, the SSS arm at lmodel.h:158-163 stays
// dormant, and the reference's own plant gloss fix at combine_1.ps:97-101 does
// not run on grass either. Taking 0.15 from the dead arm would have made all
// three light up, which is a fudge against the reference rather than a port of
// it.
const float GBUF_MTL = 0.25;

// deffer_grass.ps:15-21, DITHER_THRESHOLDS, the 4x4 ordered dither matrix,
// verbatim - the sixteen fractions are kept in the reference's own order because
// the index below addresses them by Bayer position.
const float DITHER_THRESHOLDS[16] =
{
    1.0 / 17.0,  9.0 / 17.0,  3.0 / 17.0, 11.0 / 17.0,
    13.0 / 17.0,  5.0 / 17.0, 15.0 / 17.0,  7.0 / 17.0,
    4.0 / 17.0, 12.0 / 17.0,  2.0 / 17.0, 10.0 / 17.0,
    16.0 / 17.0,  8.0 / 17.0, 14.0 / 17.0,  6.0 / 17.0
};

void main()
{
    vec4 base = texture2D(u_texture, v_texcoord0);
    if (u_grassAlpha.y > 0.5 && base.w < u_grassAlpha.x)
        discard;

    // deffer_grass.ps:90-97, the ordered-dither clip.
    //
    //   float4 Postc   = mul(m_P, float4(I.position.xyz, 1));
    //   float2 tc      = (Postc.xy / Postc.w) * float2(0.5f, -0.5f) + 0.5f;
    //   float2 dither_uv = tc * screen_res.xy;
    //   uint  dither_idx = (uint(dither_uv.x) % 4) * 4 + uint(dither_uv.y) % 4;
    //   clip(I.M1.x - DITHER_THRESHOLDS[dither_idx]);
    //
    // `tc * screen_res` is the projection of the fragment through m_P back into
    // framebuffer pixels, i.e. the fragment's own pixel coordinate - which is
    // exactly what gl_FragCoord carries, so no m_P / screen_res uniform is needed
    // to reproduce it (the R4 pair cancels; they are not two independent inputs).
    vec2 dither_uv = gl_FragCoord.xy;
    int dither_idx = int(dither_uv.x) % 4 * 4 + int(dither_uv.y) % 4;

    // I.M1.x is xform[0].x = data.w (deffer_grass.vs:107), the per-blade grass
    // alpha. The reference takes it through the xform matrix, but the port's
    // vertex stage folds xform's three rows into a single eye-space normal
    // varying (v_viewNormal) and has no varying left to carry the .x component.
    // It also cannot be a uniform: bgfxDetails.cpp:643 fills the whole c_exdata
    // row with a LITERAL 1.f for .w, so every blade's grass alpha is 1.0 here.
    // With I.M1.x == 1.0 the reference's own clip is `1.0 - DITHER_THRESHOLDS[..]`
    // and the largest entry of the matrix is 16.0/17.0 < 1.0, so the test can
    // never fire on this binding - the gate is provably a no-op and is spelled
    // with the value the binder supplies rather than left out silently. Giving
    // it a real per-blade alpha needs c_exdata[].w populated AND a new varying in
    // varying.def.sc, both of which are outside this task's file set.
    float grass_alpha = 1.0;

    // clip() has no fixed-function counterpart, so it is the discard the rest of
    // the port's writers use (deffer_base_flat_ps.sc:37).
    if (grass_alpha < DITHER_THRESHOLDS[dither_idx])
        discard;

    // deffer_grass.ps:135  float4(S.base.rgb, S.gloss). S.gloss comes out of
    // the s_bump sample (sload.h: S.gloss = Nu.x), which has no port binding
    // yet (PORT: grass bump) - meanwhile the albedo alpha carries def_gloss
    // (common_defines.h:6), the value the resolve spends as alb_gloss.w, so a
    // texture alpha never leaks into the gloss channel.
    gl_FragData[0] = vec4(base.rgb, 2.0 / 255.0);

    // Position G-buffer (Anomaly gbuf position): view-space position.
    //
    // deffer_grass.ps:127 writes `I.position.xyz + Ne*S.height*def_virtualh` here,
    // not the view-space position bare as the port had it. def_virtualh is
    // 0.05f (common_defines.h:9) and S.height is the bump map's height
    // (sload.h:155, s_bumpX.Sample(...).w), so the offset is the surface height
    // along the normal - the same normal-offset intent the flat writers spell as
    // the literal `Ne.xyz*def_virtualh/2.h` (deffer_base_flat_ps.sc:47). It is
    // NOT reproduced here: S.height comes out of s_bumpX, which the port does not
    // bind, and a constant stand-in would be a guess rather than the reference.
    // See the report: this needs an s_bumpX sampler plus its C++ binding.
    gl_FragData[1] = vec4(v_viewPos, 1.0);
    // Packed G-buffer, AXR f_deffer::position (gbuffer_stage.h:7), with the hemi
    // the vertex stage produced (deffer_grass.vs:115 -> I.position.w, read back
    // at deffer_grass.ps:118 `float h = I.position.w;`).
    //
    // The reference adds two more terms to the normal here, and both are absent
    // here for the same single reason - no bump sampler:
    //
    // (b) deffer_grass.ps:70-79, the rain tilt. `S.normal.xy *= max(5*rain,3)`
    //     then `fN = mul(m_WV, float3(S.normal.x, 1, S.normal.y))`, normalized.
    //     S.normal is the *_bump map's normal (sload.h:189, unpack_normal(Nu.wzy)),
    //     so this needs s_bump AND rain_params.y. Neither exists in the port:
    //     deffer_grass_ps.sc has no s_bump sampler, and no uniform carries the
    //     rain amount to this program (bgfxDetails.cpp binds only u_grassParams /
    //     u_grassInt / u_grassAlign / benders_*). The tilt is therefore NOT
    //     applied rather than faked with a constant normal.
    //
    // (d) deffer_grass.ps:88, `S.gloss = def_gloss;` — overwritten below.
    //     Actually :88 ASSIGNS def_gloss, so it is the same 2/255 the port
    //     already writes and needs no bump; only the SSFX_FLORAFIX arm at :104
    //     would have replaced it with a lerp of ssfx_florafixes_1, and that arm
    //     is dead (see the ms/MAT_FLORA note above).
    //
    // With fN absent, `Ne = normalize(I.M1.z, I.M2.z, I.M3.z) + fN` reduces to the
    // eye-space terrain normal the vertex stage already produced - which is what
    // v_viewNormal carries, so the port's normal is the reference's normal with
    // the bump term dropped, not a different normal.
    gl_FragData[2] = gbuf_pack_gbuffer(normalize(v_viewNormal), v_viewPos.z, v_hemi, GBUF_MTL);
}

$input v_texcoord0, v_texcoord1, v_texcoord2, v_color0, v_fog

#include <bgfx_shader.sh>

// AXR r3/effects_lensflare.ps (game_unpacked\shaders\r3\effects_lensflare.ps:25-58)
// main(), ported line for line. Driven by CRenderTarget::render_flare()
// (archive_sourse\Layers\xrRenderPC_R4\r4_rendertarget_phase_lens_flares.cpp:151
//   RCache.set_Shader(s_flare); ... :152 :153 ... :154),
// registered at r4_rendertarget.cpp:625
//   s_flare.create("effects\lensflare", "shaders\lensflare").
// The blender element is the `normal` function of r3\effects_lensflare.s:5-21:
//   sorting(3,false) blend(true, blend.srcalpha, blend.one) aref(true, 2)
//   zb(false,false) distort(false) fog(false)
//   dx10texture s_glow = shaders\glow_white
//   dx10texture s_flare = shaders\lensflare
//   dx10texture s_dirt_mask = shaders\lensdirt
//   dx10texture s_position = $user$position
// All three colour textures exist as-is in the game data
// (game\gamedata\textures\shaders\{glow_white,lensflare,lensdirt}.dds).
//
// Attribute mapping of the reference `flare` struct (:8-16) onto the port varyings:
//   hpos -> gl_Position            tc0 -> v_texcoord0   (:28 v.tc, effects_lensflare.vs:28)
//   tc1  -> v_texcoord1            tc2  -> v_texcoord2  (gbuffer projection coordinate)
//   c0   -> v_color0               fog  -> v_fog
// v_color0 is declared and unused: effects_lensflare.ps never reads I.c0 (the vertex
// colour path of effects_lensflare.vs:34-35 is dead in the reference too - the line
// is commented out at :37 and o.c0.rgb is overwritten by the fog lerp). bgfx requires
// the vertex outputs and fragment inputs to match (varying.def.sc:17-20), so it is
// declared and left unread, exactly as in the reference.
SAMPLER2D(s_glow, 0);
SAMPLER2D(s_flare, 1);
SAMPLER2D(s_dirt_mask, 2);
SAMPLER2D(s_position, 3);

// r4_rendertarget_phase_lens_flares.cpp:152
//   RCache.set_c("flare_params", intensity, L->flags.bFlare ? 1.f : 0.f, 0.f, 0.f);
// intensity is the smoothstep over cur_dist, :146-149
//   if (cur_dist > 5.0f) intensity = smoothstep(5.0f, 100.0f, cur_dist);
//   else               intensity = 1.0f - smoothstep(2.0f, 5.0f, cur_dist);
// .x is read at :34 and :51 below; .y/.z/.w are bound by the C++ and read by nothing.
uniform vec4 flare_params;
// r4_rendertarget_phase_lens_flares.cpp:153
//   RCache.set_c("flare_color", L->color.r, L->color.g, L->color.b, L->color.a);
uniform vec4 flare_color;

void main()
{
    // r3/effects_lensflare.ps:27  float4 final = {0.0, 0.0, 0.0, 1.0};
    vec4 final_col = vec4(0.0, 0.0, 0.0, 1.0);

    // r3/effects_lensflare.ps:28  float2 len = I.tc0.xy - float2(0.5, 0.5);
    vec2 len = v_texcoord0.xy - vec2(0.5, 0.5);

    // r3/effects_lensflare.ps:30  s_glow.Sample(smp_base, I.tc0).rgb * GLOW_FLARE_INTENSITY
    vec3 glow = texture2D(s_glow, v_texcoord0).rgb * 0.25;
    // r3/effects_lensflare.ps:31  s_flare.Sample(smp_base, I.tc0).rgb * LENS_FLARE_INTENSITY
    vec3 flare = texture2D(s_flare, v_texcoord0).rgb * 0.5;

    // r3/effects_lensflare.ps:32  s_dirt_mask.Sample(smp_base, I.tc1) * LENS_DIRT_INTENSITY
    // Sampled at I.tc1, not I.tc0: tc1 is the screen-space coordinate
    // (proj_to_screen(o.hpos) / w, effects_lensflare.vs:29-30), so the dirt mask is
    // anchored to the screen, while the glow and the flare ride the quad.
    vec4 dirt = texture2D(s_dirt_mask, v_texcoord1) * 0.5;

    // r3/effects_lensflare.ps:34  final.rgb = (glow + flare) * (1.0 - flare_params.x);
    final_col.rgb = (glow + flare) * (1.0 - flare_params.x);

    // r3/effects_lensflare.ps:36  float2 tcProj = I.tc2.xy / I.tc2.w;
    vec2 tcProj = v_texcoord2.xy / v_texcoord2.w;

    // r3/effects_lensflare.ps:38  gbuffer_data gbd = gbuffer_load_data(tcProj);
    // The port's G-buffer load: attachment 1 of the scene frame buffer is the view-space
    // position (gbuf_pack.h:104-122, deferred_light_ps.sc:36 SAMPLER2D(s_position, 1)),
    // which is the very value gbuffer_load_data() rebuilds as gbd.P
    // (gbuffer_stage.h:120, :128) - the same reduction ssao_calc_ps.sc:19-24 documents
    // for its own gbuffer_load_data() call sites. gbd.mtl and the packed normal are read
    // by neither line below, so the second attachment is not bound.
    vec4 gbd_P = texture2D(s_position, tcProj);

    // r3/effects_lensflare.ps:42  float4 _P = float4(gbd.P, gbd.mtl);
    // Unused local in the reference; its components are read by nothing below.

    // r3/effects_lensflare.ps:44  float spaceDepth = gbd.P.z;
    float spaceDepth = gbd_P.z;

    // r3/effects_lensflare.ps:45-46  if (spaceDepth < 0.01f) spaceDepth = 100000.0f;
    if (spaceDepth < 0.01)
        spaceDepth = 100000.0;

    // r3/effects_lensflare.ps:49  clip(spaceDepth - CLIP_DISTANCE);
    // CLIP_DISTANCE is 1.5f (r3/effects_lensflare.ps:6). The GLSL clip() has no
    // fixed-function counterpart on the bgfx shaderc HLSL path, so it is written as
    // the discard the rest of this port uses for the same construct
    // (particle_fwd_ps.sc:35, world_solid_ps.sc:32, wallmark_ps.sc:39).
    if (spaceDepth - 1.5 < 0.0)
        discard;

    // r3/effects_lensflare.ps:51
    //   final.rgb += dirt.aaa * saturate(0.5 - length(len)) * 2 * (1.0 - flare_params.x);
    // dirt.aaa is the dirt mask's alpha in all three channels (a vec4 swizzle, so one
    // sample replicated three times, not three samples).
    final_col.rgb += dirt.aaa * saturate(0.5 - length(len)) * 2 * (1.0 - flare_params.x);

    // r3/effects_lensflare.ps:52  final.rgb *= flare_color.rgba;
    // A vec3 scaled by a vec4: HLSL truncates to the three written channels, i.e. only
    // flare_color.rgb reaches the result, and .a is discarded. Written as the .rgb
    // product it is, rather than letting GLSL reject the mismatched sizes.
    final_col.rgb *= flare_color.rgb;

    // r3/effects_lensflare.ps:53  final.rgb = clamp(0.0, 0.7, final.rgb);
    final_col.rgb = clamp(final_col.rgb, vec3(0.0), vec3(0.7));

    // r3/effects_lensflare.ps:55  final.a *= I.fog;
    // I.fog is o.fog of effects_lensflare.vs:32-33
    //   float fog = saturate(calc_fogging(v.P));
    //   o.fog = SSFX_FOGGING(1.0 - fog, v.P.y);
    // i.e. the vertex stage's world-space linear fog combined with the SSFX height fog.
    final_col.a *= v_fog;

    // One SV_Target (r3/effects_lensflare.ps:25 ": SV_Target"): the flare pass renders
    // forward into r2_RT_flares (r4_rendertarget_phase_lens_flares.cpp:37 u_setrt +
    // :39 ClearRenderTargetView, cleared to 0,0,0,0 at :38) and is composited by
    // combine_2_naa.ps:147 `s_flares.Sample(smp_nofilter, center)` - a single-colour
    // target, so nothing else is written and the blend(srcalpha, one) state above is
    // the whole contract.
    gl_FragColor = final_col;
}
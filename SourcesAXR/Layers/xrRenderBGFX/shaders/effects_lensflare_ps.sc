$input v_texcoord0, v_texcoord1, v_texcoord2, v_color0, v_fog

#include <bgfx_shader.sh>

// 1:1 with game_unpacked/shaders/r3/effects_lensflare.ps, the pixel stage of
// CRenderTarget::render_flare (r4_rendertarget_phase_lens_flares.cpp:151
// RCache.set_Shader(s_flare); :152-153 the two constants; :154 the draw). The
// shader is registered as s_flare in r4_rendertarget.cpp:625
//   s_flare.create("effects\lensflare", "shaders\lensflare")
// which resolves through r3/effects_lensflare.s:6 to this pair - so the blender
// LABEL is "lensflare" while the FILES are effects_lensflare.{vs,ps}; the file
// wins for the port name (the same rename r3\fxaa -> fxaa_main.ps has).
//
// Material state, r3/effects_lensflare.s:5-20:
//   sorting(3,false)  blend(true, blend.srcalpha, blend.one)
//   aref(true, 2)     zb(false, false)   distort(false)   fog(false)
// and the three textures s_glow / s_flare / s_dirt_mask bound to
// shaders\glow_white, shaders\lensflare, shaders\lensdirt. All three are in
// game\gamedata\textures\shaders\. s_position = $user$position is the position
// G-buffer gbuffer_load_data() reads.
//
// The five inputs are the five varyings of the reference `struct flare`
// (effects_lensflare.ps:8-16) in order: v_texcoord0 = tc0, v_texcoord1 = tc1,
// v_texcoord2 = tc2, v_color0 = c0, v_fog = FOG. v_color0 is carried because
// the reference struct carries it; the pixel stage never reads it (same as
// effects_lensflare.vs:27-41, which computes it and discards it).
//
// One forced deviation, from the vs/ps split: the reference divides tc2 by its
// own .w in the pixel stage (effects_lensflare.ps:36 `I.tc2.xy / I.tc2.w`)
// because effects_lensflare.vs:38 writes the raw mVPTexgen product. The port's
// v_texcoord2 is a vec2 (varying.def.sc:46), so the divide has to happen in the
// vertex stage and tc2 arrives here already projected. That is the same value,
// moved one line up - no arithmetic is changed.
SAMPLER2D(s_glow, 0);
SAMPLER2D(s_flare, 1);
SAMPLER2D(s_dirt_mask, 2);
SAMPLER2D(s_position, 3);

// effects_lensflare.ps:3-6
#define LENS_FLARE_INTENSITY 0.5
#define GLOW_FLARE_INTENSITY 0.25
#define LENS_DIRT_INTENSITY 0.5
#define CLIP_DISTANCE 1.5

// effects_lensflare.ps:22-23. flare_params = (intensity, bFlare ? 1 : 0, 0, 0)
// from r4_rendertarget_phase_lens_flares.cpp:152; flare_color = L->color.rgba
// from :153. intensity is the smoothstep of cur_dist the CPU computes at
// r4_rendertarget_phase_lens_flares.cpp:146-149.
uniform vec4 flare_params;
uniform vec4 flare_color;

void main()
{
    // effects_lensflare.ps:27-28
    vec4 final = vec4(0.0, 0.0, 0.0, 1.0);
    vec2 len = v_texcoord0 - vec2(0.5, 0.5);

    // effects_lensflare.ps:30-32
    vec3 glow = texture2D(s_glow, v_texcoord0).rgb * GLOW_FLARE_INTENSITY;
    vec3 flare = texture2D(s_flare, v_texcoord0).rgb * LENS_FLARE_INTENSITY;
    vec4 dirt = texture2D(s_dirt_mask, v_texcoord1) * LENS_DIRT_INTENSITY;

    // effects_lensflare.ps:34
    final.rgb = (glow + flare) * (1.0 - flare_params.x);

    // effects_lensflare.ps:36-50. gbuffer_load_data(tcProj) yields gbd.P, the
    // view-space position; the port reads it straight out of the position
    // G-buffer attachment instead of reconstructing it (ssao_calc_ps.sc:19-24
    // documents the same equivalence), so gbd.P.z is a plain .z fetch. The
    // reference's `float4 _P = float4(gbd.P, gbd.mtl)` (:42) is dead - _P is
    // never read - so gbd.mtl is not decoded here.
    float spaceDepth = texture2D(s_position, v_texcoord2).z;
    // effects_lensflare.ps:45-46, the skybox filter.
    if (spaceDepth < 0.01)
        spaceDepth = 100000.0;

    // effects_lensflare.ps:48-49, clip(spaceDepth - CLIP_DISTANCE) - the HUD
    // cut. clip() has no fixed-function counterpart, so it is the discard the
    // rest of the port uses (world_solid_ps.sc:31, wallmark_ps.sc:38).
    if (spaceDepth - CLIP_DISTANCE < 0.0)
        discard;

    // effects_lensflare.ps:51 - dirt.aaa is the dirt alpha in all three
    // channels.
    final.rgb += dirt.aaa * saturate(0.5 - length(len)) * 2 * (1.0 - flare_params.x);

    // effects_lensflare.ps:52 - `final.rgb *= flare_color.rgba` truncates to
    // the three components on assignment, so flare_color.a is not a factor
    // here; it reaches the frame through blend srcalpha on final.a below.
    final.rgb *= flare_color.rgb;

    // effects_lensflare.ps:53
    final.rgb = clamp(final.rgb, vec3(0.0), vec3(0.7));

    // effects_lensflare.ps:55
    final.a *= v_fog;

    // aref(true, 2) of r3/effects_lensflare.s:9, written as the discard the port
    // uses for every AXR aref (world_solid_ps.sc:31, wallmark_ps.sc:38-40):
    // keep what reaches 2/255, the same fixed-function alpha test.
    if (final.a - (2.0 / 255.0) < 0.0)
        discard;

    gl_FragColor = final;
}
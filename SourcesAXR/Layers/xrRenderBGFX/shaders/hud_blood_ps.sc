$input v_texcoord0
#include <bgfx_shader.sh>

// AXR r3/hud_blood.ps, 1:1 - the blood-vignette HUD overlay.
//
//   Texture2D s_hud_blood;
//   uniform float4 hud_blood_params;   // x=intensity
//   float4 main(p_screen I) : SV_Target
//   {
//       float2 texcoord      = I.tc0;
//       float4 blood_texture = s_hud_blood.Sample( smp_rtlinear, texcoord );
//       float3 scene         = s_image.Sample( smp_rtlinear, I.tc0 ).xyz;
//       float intensity      = smoothstep( 0.5, 1.0, hud_blood_params.x );
//       scene = lerp( scene, blood_texture.xyz, blood_texture.w * intensity );
//       return float4( scene, 1.0f );
//   }
//
// Driven by CBlender_hud_blood (archive_sourse/Layers/xrRenderPC_R4/
// blender_hud_blood.cpp:15-16, r_Pass "pp_vs" / "hud_blood"), the pixel stage of
// the R_FLAG_BLOOD HUD layer: p_screen's only varying is tc0
// (common_iostructs.h:433-437), so this whole pass is a straight fullscreen
// texture-space blend of the frame that s_image carries.
//
// Two details that are load-bearing and easy to lose:
//
// 1. The blood texture's own ALPHA is the vignette mask (blood_texture.w), not
//    its rgb: the overlay supplies the dark red and the alpha says how much of
//    it to mix, and the intensity scalar only scales that mask. A port that
//    lerped toward vec4(blood_texture.xyz, 1.0) or used blood_texture.a as the
//    colour would invert the look.
//
// 2. The intensity is smoothstepped, unlike its siblings. hud_blood and
//    hud_intoxication both ramp in over 0.5..1.0 so the effect fades in from
//    nothing; hud_power (hud_power.ps:11) multiplies by the raw .x and scales
//    the texture uv instead (the dynamic-texture-size trick, :12), and
//    hud_bleeding (hud_bleeding.ps:12) multiplies a sine. Those three are
//    different effects wearing the same parameter name - they are not variants
//    of this one and each is ported from its own reference file.
//
// The commented-out line at r3/hud_blood.ps:8 (the same uv rescale hud_power.ps:12
// still does) is left commented, exactly as the reference has it.

// r2_RT_image, the post-processed scene this overlay sits on top of. Sampler
// stage 0: it is the pass's primary input and the first Texture2D a reader would
// bind, matching combine_2_naa_ps.sc's ordering for the same target. smp_rtlinear
// (common_samplers.h) - RT filtering, linear inside the tile, REPEAT across it.
SAMPLER2D(s_image, 0);
// The HUD overlay texture, at stage 1 - the next free stage after the scene.
// The reference declares s_hud_blood AFTER common.h, so in its own declaration
// order it comes after s_image; the two are kept in that order here so the
// stage numbers follow the reference's reading order rather than an arbitrary one.
SAMPLER2D(s_hud_blood, 1);

// hud_blood_params.x = intensity (r3/hud_blood.ps:5). Blended by
// smoothstep(0.5, 1.0, .x) at :13.
uniform vec4 u_hudBloodParams;

void main()
{
    vec2 texcoord = v_texcoord0;
    vec4 blood_texture = texture2D(s_hud_blood, texcoord);
    vec3 scene = texture2D(s_image, v_texcoord0).xyz;
    float intensity = smoothstep(0.5, 1.0, u_hudBloodParams.x);
    scene = lerp(scene, blood_texture.xyz, blood_texture.w * intensity);
    gl_FragColor = vec4(scene, 1.0);
}
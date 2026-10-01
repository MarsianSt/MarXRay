$input v_texcoord0
#include <bgfx_shader.sh>

// AXR r3/hud_power.ps, 1:1 - the "low power" tunnel-vision HUD overlay.
//
//   Texture2D s_hud_power;
//   uniform float4 hud_power_params;   // x=intensity
//   float4 main(p_screen I) : SV_Target
//   {
//       float2 texcoord             = I.tc0;
//       texcoord = (texcoord - 0.5) * hud_power_params.x + 0.5;
//       float4 power_texture       = s_hud_power.Sample( smp_rtlinear, texcoord );
//       float3 scene               = s_image.Sample( smp_rtlinear, I.tc0 ).xyz;
//       scene = lerp( scene, power_texture.xyz, power_texture.w * hud_power_params.x );
//       return float4( scene, 1.0f );
//   }
//
// Driven by CBlender_hud_power (archive_sourse/Layers/xrRenderPC_R4/
// blender_hud_power.cpp:15-16, r_Pass "pp_vs" / "hud_power"), the pixel stage of
// the R_FLAG_POWER HUD layer. p_screen's only varying is tc0
// (common_iostructs.h:433-437), so this is a fullscreen texture-space blend.
//
// This is the one HUD effect that also ZOOMS its overlay texture:
//     texcoord = (texcoord - 0.5) * hud_power_params.x + 0.5;
// (r3/hud_power.ps:12) - a scale about the screen centre, the "dynamic texture
// size" the commented-out line of hud_blood.ps:8 refers to. The scaling is
// applied to the OVERLAY ONLY: the scene is still read at the unscaled I.tc0
// (:14), which is what makes the vignette appear to grow inward over the picture
// instead of the picture being scaled too.
//
// Intensity is the RAW parameter here (no smoothstep), unlike hud_blood.ps:13 and
// hud_intoxication.ps:15 which ramp it in over 0.5..1.0 - so the blend factor
// here can exceed the parameter, and a port that smoothed it would visibly
// differ at the low end of the range.

// r2_RT_image, the post-processed scene this overlay sits on top of. Sampler
// stage 0 (primary input; same ordering argument as hud_blood_ps.sc). smp_rtlinear
// (common_samplers.h).
SAMPLER2D(s_image, 0);
// The HUD overlay texture, at stage 1 - the next free stage after the scene.
SAMPLER2D(s_hud_power, 1);

// hud_power_params.x = intensity (r3/hud_power.ps:5). Used TWICE: as the centre
// scale of the overlay uv at :12 and as the raw blend weight at :15.
uniform vec4 u_hudPowerParams;

void main()
{
    vec2 texcoord = v_texcoord0;
    texcoord = (texcoord - 0.5) * u_hudPowerParams.x + 0.5;
    vec4 power_texture = texture2D(s_hud_power, texcoord);
    vec3 scene = texture2D(s_image, v_texcoord0).xyz;
    scene = lerp(scene, power_texture.xyz, power_texture.w * u_hudPowerParams.x);
    gl_FragColor = vec4(scene, 1.0);
}
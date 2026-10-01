$input v_texcoord0
#include <bgfx_shader.sh>

// AXR r3/hud_bleeding.ps, 1:1 - the periodic bleeding-pulse HUD overlay.
//
//   Texture2D s_hud_bleeding;
//   uniform float4 hud_bleeding_params;   // x=intensity
//   float4 main(p_screen I) : SV_Target
//   {
//       float2 texcoord = I.tc0;
//       float adc = hud_bleeding_params.x;                              // dead
//       float intensity = sin( timers.x * 3.0 ) * hud_bleeding_params.x
//                       + hud_bleeding_params.x;
//       float4 bleeding_texture = s_hud_bleeding.Sample( smp_rtlinear, texcoord );
//       float3 scene            = s_image.Sample( smp_rtlinear, I.tc0 ).xyz;
//       scene = lerp( scene, bleeding_texture.xyz, bleeding_texture.w * intensity );
//       return float4( scene, 1.0f );
//   }
//
// Driven by CBlender_hud_bleeding (archive_sourse/Layers/xrRenderPC_R4/
// blender_hud_bleeding.cpp:15-16, r_Pass "pp_vs" / "hud_bleeding"), the pixel
// stage of the R_FLAG_BLEEDING HUD layer. p_screen's only varying is tc0
// (common_iostructs.h:433-437), so this is a fullscreen texture-space blend.
//
// The distinguishing line is the PULSE at r3/hud_bleeding.ps:12:
//
//   float intensity = sin( timers.x * 3.0 ) * hud_bleeding_params.x
//                   + hud_bleeding_params.x;
//
// i.e. the parameter is both the amplitude and the DC offset of a sine of game
// time at ~0.48 Hz (3 rad/s). That makes the overlay breathe, which is the whole
// point: bleeding is a wound that pulses, not a vignette that fades. Its siblings
// do not do this - hud_blood.ps:13 and hud_intoxication.ps:15 smoothstep the
// parameter, hud_power.ps:15 multiplies it raw - so the sine must not be
// "simplified" away, and the intensity here legitimately exceeds
// hud_bleeding_params.x on the rising half of the cycle.
//
// `timers` is the R4 global game-time vector (r_Constant("timers") - the same
// one advanced_aurora.h:49, common_functions.h:249 and nightvision_gen_1.h:14
// read as timers.x); only .x is used.
//
// The `float adc = hud_bleeding_params.x;` at r3/hud_bleeding.ps:11 is DEAD - adc
// is never read again - and is carried as a dead local so the file matches the
// reference statement for statement.

// r2_RT_image, the post-processed scene this overlay sits on top of. Sampler
// stage 0 (primary input; same ordering argument as hud_blood_ps.sc). smp_rtlinear
// (common_samplers.h).
SAMPLER2D(s_image, 0);
// The HUD overlay texture, at stage 1 - the next free stage after the scene.
SAMPLER2D(s_hud_bleeding, 1);

// hud_bleeding_params.x = intensity (r3/hud_bleeding.ps:5). Both the sine
// amplitude and the offset of the pulse at :12, and the dead adc at :11.
uniform vec4 u_hudBleedingParams;
// timers.x = game time in seconds. The r_Constant("timers") global, the same
// value advanced_aurora.h:49 and nightvision_gen_*.h read.
uniform vec4 u_timers;

void main()
{
    vec2 texcoord = v_texcoord0;
    float adc = u_hudBleedingParams.x;
    float intensity = sin(u_timers.x * 3.0) * u_hudBleedingParams.x + u_hudBleedingParams.x;
    vec4 bleeding_texture = texture2D(s_hud_bleeding, texcoord);
    vec3 scene = texture2D(s_image, v_texcoord0).xyz;
    scene = lerp(scene, bleeding_texture.xyz, bleeding_texture.w * intensity);
    gl_FragColor = vec4(scene, 1.0);
}
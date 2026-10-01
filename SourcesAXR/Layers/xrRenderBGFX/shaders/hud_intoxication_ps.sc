$input v_texcoord0
#include <bgfx_shader.sh>

// AXR r3/hud_intoxication.ps, 1:1 - the psy/intoxication HUD overlay.
//
//   Texture2D s_hud_intoxication;
//   uniform float4 hud_intoxication_params;   // x=intensity
//   float4 main(p_screen I) : SV_Target
//   {
//       float2 texcoord = I.tc0;
//       float4 intoxication_texture = s_hud_intoxication.Sample( smp_rtlinear, texcoord );
//       float3 scene                = s_image.Sample( smp_rtlinear, I.tc0 ).xyz;
//       float intensity            = smoothstep( 0.5, 1.0, hud_intoxication_params.x );
//       scene = lerp( scene, intoxication_texture.xyz, intoxication_texture.w * intensity );
//       return float4( scene, 1.0f );
//   }
//
// Driven by CBlender_hud_intoxication (archive_sourse/Layers/xrRenderPC_R4/
// blender_hud_intoxication.cpp:15-16, r_Pass "pp_vs" / "hud_intoxication"), the
// pixel stage of the R_FLAG_PSY HUD layer. p_screen's only varying is tc0
// (common_iostructs.h:433-437), so this is a fullscreen texture-space blend.
//
// This is the closest sibling of hud_blood.ps and differs from it in exactly two
// places: the texture (s_hud_intoxication) and nothing else. Both smoothstep the
// parameter over 0.5..1.0, both mix by the overlay's own alpha, both read the
// scene unscaled. It is kept as its own file, not a #define of hud_blood.ps,
// because R4 keeps it as its own file and blender_hud_intoxication.cpp names it
// separately - one C++ r_Pass per HUD layer, so the file names are half of the
// contract with the recorder.
//
// The parameter is ramped rather than used raw, so at hud_intoxication_params.x
// <= 0.5 the pass is a pure copy of the scene and the overlay texture's content
// is still fetched (unconditionally, before the mix) exactly as the reference
// fetches it.

// r2_RT_image, the post-processed scene this overlay sits on top of. Sampler
// stage 0 (primary input; same ordering argument as hud_blood_ps.sc). smp_rtlinear
// (common_samplers.h).
SAMPLER2D(s_image, 0);
// The HUD overlay texture, at stage 1 - the next free stage after the scene.
SAMPLER2D(s_hud_intoxication, 1);

// hud_intoxication_params.x = intensity (r3/hud_intoxication.ps:5), blended by
// smoothstep(0.5, 1.0, .x) at :13.
uniform vec4 u_hudIntoxicationParams;

void main()
{
    vec2 texcoord = v_texcoord0;
    vec4 intoxication_texture = texture2D(s_hud_intoxication, texcoord);
    vec3 scene = texture2D(s_image, v_texcoord0).xyz;
    float intensity = smoothstep(0.5, 1.0, u_hudIntoxicationParams.x);
    scene = lerp(scene, intoxication_texture.xyz, intoxication_texture.w * intensity);
    gl_FragColor = vec4(scene, 1.0);
}
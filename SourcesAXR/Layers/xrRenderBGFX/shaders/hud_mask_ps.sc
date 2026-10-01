$input v_texcoord0
#include <bgfx_shader.sh>
#include <hud_mask_common.h>

// AXR r3/hud_mask.ps, 1:1 - the gasmask overlay: cracked visor glass, a refracted
// scene behind it, and the Anomaly-Team visor reflection (author LVutner, visor
// reflection credited to ZHC; the r3/hud_mask.ps:1-14 banner is reproduced in full
// below so the attribution travels with the code).
//
//   #include "common.h"
//   #include "hud_mask_common.h"
//   float visor_ratio(float s)      { ... }        // :22-26
//   float3 visor_reflection(float3 image, float2 tc) { ... }   // :28-52
//   float4 main(p_screen I) : SV_Target
//   {
//       float4 gasmask_tex = s_hud_mask.Sample( smp_nofilter, I.tc0 );          // :74
//       float4 refraction  = float4(1,1,1,1) + gasmask_tex.xyxy * GM_DIST_INT;  // :78
//       float4 refr_tc     = float4( I.tc0.xy, 1.0, 1.0 );                       // :79
//       refr_tc *= refraction;
//       refr_tc.xy /= refr_tc.w;
//       float3 image        = s_image.Sample( smp_nofilter, refr_tc.xy ).xyz;    // :85
//       image = lerp( image, float3(1,1,1), gasmask_tex.w * GM_DIFF_INT );       // :87
//       float2 vig_tc = I.tc0.xy; vig_tc -= 0.5;
//       vig_tc.x *= screen_res.x / screen_res.y;  vig_tc += 0.5;                 // :91-94
//       float refl_att = smoothstep( 0.8, 1.0, distance( vig_tc, float2(.5,.5) ) );  // :98
//       image = lerp( image, visor_reflection( image, refr_tc.xy ), refl_att ); // :101
//       return float4( image, 1.0 );
//   }
//
// Driven by CBlender_hud_mask (archive_sourse/Layers/xrRenderPC_R4/
// blender_hud_mask.cpp:15-16, r_Pass "pp_vs" / "hud_mask"), the pixel stage of the
// R_FLAG_MASK (gasmask) HUD layer. p_screen's only varying is tc0
// (common_iostructs.h:433-437).
//
// This is the only HUD effect that is a REFRACTION pass rather than a blend: the
// gasmask texture's xy is a signed lens offset applied to the scene lookup, and its
// w is the crack mask mixed toward white. Reading it as a colour to blend would
// give the visual of a cracked pane painted over the screen instead of cracked
// glass you are looking through.
//
// The refraction is built in float4 with an explicit perspective divide
// (refr_tc.xy /= refr_tc.w at :82) even though refr_tc starts at (tc.xy, 1, 1), so
// the divide is close to an identity - the form is kept because the header
// multiply can move .w off 1 and the divide is what keeps the offset in texel
// space. Same spelling as hud_frost_ps.sc.
//
// visor_reflection (:28-52) is a 16-tap radial blur of the ALREADY REFRACTED image
// about the screen centre, mixed in with a radial weight refl_att that is zero in
// the middle of the screen and 1 at the corners, so the visor reflection only
// appears at the edges. The taps walk a circle: for i in [0, GM_VIS_NUM), the
// sample point is pulled toward the centre by N = 1 - p/0.6 + 0.4*(i/(N-1))*p,
// whose linear ramp from 1 (unmoved) to 1-p (fully collapsed on the centre) is the
// blur profile. The /GM_VIS_NUM and the (image + I*final)/(1 + I) at :65 are the
// average and the energy-preserving blend; both are load-bearing, the second is
// what keeps the reflection from blowing out the image it is added to.

// r2_RT_image, the post-processed scene. Sampler stage 0 (primary input; same
// ordering argument as hud_blood_ps.sc). smp_nofilter (common_samplers.h) -
// CLAMP/POINT, which is what the reference asks for here and matters because the
// refraction offset pushes the lookup OUTSIDE [0,1] near the screen border: with a
// filtering sampler the mask would smear its edge texels across the border, with
// smp_nofilter it clamps to them.
SAMPLER2D(s_image, 0);
// s_hud_mask - the gasmask overlay texture, at stage 1 - is NOT declared here:
// it comes from the shared header (hud_mask_common.h), which is where the
// reference declares it too (r3/hud_mask_common.h:26) and which hud_frost.ps
// includes as well. See that header for the stage argument and for why the
// stage number travels with the texture for both consumers.

// screen_res - the R4 viewport size uniform (r_Constant("screen_res")), read here
// at :24 (visor_ratio) and :93 (the aspect correction). xy is the resolution in
// pixels; the division at :24 is what makes the visor reflection circular on a
// non-square frame.
uniform vec4 u_screenRes;

// hud_mask_common.h:32/:33 - GM_DIST_INT and GM_DIFF_INT. The frost twin
// (hud_frost.ps:29) substitutes its own smoothstepped `intensity` for
// GM_DIST_INT, which is why the frost file does not use the macro.

// r3/hud_mask.ps:22-26
//   float visor_ratio(float s)
//   {
//       float ratio = screen_res.y / screen_res.x;   // 0.75 for 4:3, 0.625 for 16:10
//       return (s - 0.5) * ratio + 0.5;
//   }
float visor_ratio(float s)
{
    float ratio = u_screenRes.y / u_screenRes.x;
    return (s - 0.5) * ratio + 0.5;
}

// r3/hud_mask.ps:28-52
float3 visor_reflection(vec3 image, vec2 tc)
{
    vec4 final = vec4(0.0, 0.0, 0.0, 0.0);
    vec2 center = vec2(0.5, 0.5);
    float x = length(vec2(tc.x, visor_ratio(tc.y)) - center);
    // Inside GM_VIS_RADIUS the visor reflection is skipped entirely and the image
    // passes through - the reflection is an edge effect, so the centre of the
    // screen must be untouched.
    if (x < GM_VIS_RADIUS)
        return image;
    float p = saturate((x / GM_VIS_RADIUS - 1.0) * 2.0);
    for (int i = 0; i < GM_VIS_NUM; i++)
    {
        // SampleLevel(..., 0) in the reference: an explicit-LOD fetch. Inside what
        // is otherwise uniform control flow the derivative-based texture2D gives
        // the same LOD 0, and SPIR-V has no separate SampleLevel spelling here, so
        // it is written texture2D.
        float N = 1.0 - p / 0.6 + 0.4 * (i / (GM_VIS_NUM - 1.0)) * p;
        vec2 m = (center - tc) * -N + center;
        final += texture2D(s_image, m);
    }
    final /= GM_VIS_NUM;
    // The energy-preserving blend, r3/hud_mask.ps:65 - without the /(1 + I) term
    // the reflection ADDS up to GM_VIS_INTENSITY units and blows the frame out.
    vec3 reflected = (image + GM_VIS_INTENSITY * final.rgb) / (1.0 + GM_VIS_INTENSITY);
    return reflected;
}

void main()
{
    // Sample gasmask texture - smp_nofilter, so the xy lens offset is read
    // per-texel rather than being interpolated across the mask's bilinear cells.
    vec4 gasmask_tex = texture2D(s_hud_mask, v_texcoord0);
    // Prepare refracted texcoord.
    vec4 refraction = vec4(1.0, 1.0, 1.0, 1.0) + gasmask_tex.xyxy * GM_DIST_INT;
    vec4 refr_tc = vec4(v_texcoord0.xy, 1.0, 1.0);
    refr_tc *= refraction;
    refr_tc.xy /= refr_tc.w;
    // Sample scene with refracted texcoord.
    vec3 image = texture2D(s_image, refr_tc.xy).xyz;
    // Mix gasmask cracks with image - toward WHITE, not toward the texture's rgb:
    // gasmask_tex.w is the crack mask and the cracks are the bright fracture
    // lines of the visor, so the constant is the reference's float3(1,1,1) and
    // nothing of s_hud_mask's colour survives this blend.
    image = lerp(image, vec3(1.0, 1.0, 1.0), gasmask_tex.w * GM_DIFF_INT);
    // Prepare aspect-ratio correct TC for attenuation. Without the x scale the
    // reflection would be elliptical: the distance() below measures a circular
    // falloff in a frame that is not square.
    vec2 vig_tc = v_texcoord0.xy;
    vig_tc -= 0.5;
    vig_tc.x *= u_screenRes.x / u_screenRes.y;
    vig_tc += 0.5;
    // Get refl attenuation.
    float refl_att = smoothstep(0.8, 1.0, distance(vig_tc, vec2(0.5, 0.5)));
    // Add glass reflection on top. The reflection is fed the REFRACTED coordinate
    // (refr_tc.xy), not I.tc0 - so the reflection bends with the glass.
    image = lerp(image, visor_reflection(image, refr_tc.xy), refl_att);
    gl_FragColor = vec4(image, 1.0);
}

/*
				/////////////////
			Gasmask overlay shader
				/////////////////
				Author: LVutner
				/////////////////
				Credits: ZHC (visor reflection)
				/////////////////


				/////////////////
				Anomaly Team 2020
				/////////////////
	////////////////////////////////////////////////
	Do not copy or redistribute without permission.
	////////////////////////////////////////////////
*/
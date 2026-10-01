$input v_texcoord0
#include <bgfx_shader.sh>
#include <hud_mask_common.h>

// AXR r3/hud_frost.ps, 1:1 - the hypothermia/frost HUD overlay: a refracting,
// partially opaque white-out driven by the frost texture.
//
//   #include "common.h"
//   #include "hud_mask_common.h"
//   Texture2D s_hud_frost;
//   uniform float4 hud_frost_params;   // x=intensity
//   float4 main(p_screen I) : SV_Target
//   {
//       float4 frost_tex = s_hud_frost.Sample( smp_nofilter, I.tc0 );            // :17
//       float intensity  = smoothstep( 0.5, 1.0, hud_frost_params.x );          // :20
//       float4 refraction = float4(1,1,1,1) + frost_tex.xyxy * intensity;        // :23
//       float4 refr_tc    = float4( I.tc0.xy, 1.0, 1.0 );
//       refr_tc *= refraction;
//       refr_tc.xy /= refr_tc.w;
//       float3 image = s_image.Sample( smp_nofilter, refr_tc.xy ).xyz;           // :28
//       image = lerp( image, frost_tex.w, frost_tex.w * intensity );             // :31
//       return float4( image, 1.0 );
//   }
//
// Driven by CBlender_hud_frost (archive_sourse/Layers/xrRenderPC_R4/
// blender_hud_frost.cpp:15-16, r_Pass "pp_vs" / "hud_frost"), the pixel stage of
// the R_FLAG_FROST HUD layer. p_screen's only varying is tc0
// (common_iostructs.h:433-437).
//
// It is the gasmask pass (hud_mask_ps.sc) with the visor reflection and the crack
// mix deleted and the lens offset scaled by the intensity instead of by the
// GM_DIST_INT constant. The two differences that are easy to get wrong:
//
// 1. The mix target at r3/hud_frost.ps:31 is `frost_tex.w`, NOT a colour. The
//    frost texture is white by construction, so the mask is used directly as the
//    white value being mixed toward; there is no rgb in this blend at all. A port
//    that lerped toward frost_tex.xyz or toward a constant white would differ only
//    in where the "white" came from, but the reference form is kept because the
//    same w then drives BOTH the refraction strength (:23) and the mix amount
//    (:31), which is what makes the frost grow out of the frame edges inward.
//
// 2. The intensity is smoothstepped over 0.5..1.0 here, matching hud_blood.ps:13
//    and hud_intoxication.ps:15 - NOT the raw multiply hud_power.ps:15 uses and NOT
//    the sine hud_bleeding.ps:12 uses. Below 0.5 the pass is a pure copy of the
//    scene.
//
// It includes hud_mask_common.h but uses nothing from it: s_hud_mask and
// hud_mask_params are the gasmask pass's, and the frost file declares its own
// s_hud_frost / hud_frost_params. The include is carried because the reference
// has it, and because it is what puts the GM_* constants in scope should the frost
// arm ever grow the gasmask's refraction term.

// r2_RT_image, the post-processed scene. Sampler stage 0 (primary input; same
// ordering argument as hud_blood_ps.sc). smp_nofilter (common_samplers.h) -
// CLAMP/POINT, which matters here exactly as it does in hud_mask_ps.sc: the
// refraction offset pushes the lookup outside [0,1] near the border, and a
// filtering sampler would smear the mask's edge texels across it.
SAMPLER2D(s_image, 0);
// s_hud_frost - the frost overlay texture (r3/hud_frost.ps:12, `Texture2D
// s_hud_frost;`, declared in the frost file itself and NOT in the shared header,
// unlike s_hud_mask) - at stage 1, the next free stage after the scene.
// s_hud_mask, declared in hud_mask_common.h, is also stage 1: the two never appear
// in one program (blender_hud_frost.cpp and blender_hud_mask.cpp are separate
// CBlenders with separate r_Pass calls), so they do not collide. STAGE REVIEW
// POINT for the C++ half - both sit in the same slot, which is right for the
// reference's one-overlay-texture-per-pass split, and is the thing to confirm
// against the recorder's binding order.
SAMPLER2D(s_hud_frost, 1);

// screen_res is declared in the shared header for the gasmask pass
// (visor_ratio / vig_tc) and is NOT read by this file - the frost arm has no
// aspect-corrected term.

// hud_frost_params.x = intensity (r3/hud_frost.ps:15). smoothstepped at :20, then
// used as the lens offset scale at :23 and the mix weight at :31.
uniform vec4 u_hudFrostParams;

void main()
{
    // Sample frost texture.
    vec4 frost_tex = texture2D(s_hud_frost, v_texcoord0);
    // Calculate the interpolated intensity.
    float intensity = smoothstep(0.5, 1.0, u_hudFrostParams.x);
    // Prepare refracted texcoord. frost_tex.xyxy is the signed lens offset,
    // scaled by the INTENSITY here where the gasmask twin uses the constant
    // GM_DIST_INT (hud_mask.ps:78) - so the frost's lens distortion strengthens
    // with the effect instead of being constant.
    vec4 refraction = vec4(1.0, 1.0, 1.0, 1.0) + frost_tex.xyxy * intensity;
    vec4 refr_tc = vec4(v_texcoord0.xy, 1.0, 1.0);
    refr_tc *= refraction;
    refr_tc.xy /= refr_tc.w;
    // Sample scene with refracted texcoord.
    vec3 image = texture2D(s_image, refr_tc.xy).xyz;
    // Mix. frost_tex.w is both the white being mixed toward AND the weight - see
    // the header note.
    image = lerp(image, frost_tex.w, frost_tex.w * intensity);
    gl_FragColor = vec4(image, 1.0);
}
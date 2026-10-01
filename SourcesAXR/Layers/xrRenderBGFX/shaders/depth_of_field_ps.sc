$input v_texcoord0
#include <bgfx_shader.sh>

// AXR r3/depth_of_field.ps, 1:1 - the Anomaly depth-of-field / weapon-blur
// composite. `blade` is the misspelling in the reference filename (blender_combine
// passes the PS name as a bare string; r3's file is depth_of_field.ps, not
// dof.ps, and this port's naming rule is reference-name + _ps.sc).
//
//   #include "common.h"
//   #include "screenspace_common.h"
//   #include "screenspace_dof.h"
//   float4 main(p_screen I) : SV_TARGET
//   {
//       float3 P   = SSFX_get_position( I.tc0, 0 );
//       float3 img = s_image.Sample( smp_nofilter, I.tc0 ).rgb;
//       return float4( SSFX_DOF( I.tc0, P, img ), 1.0 );
//   }
//
// SSFX_get_position is a bare point fetch of s_position (screenspace_common.h:
// 103-110) and SSFX_DOF is screenspace_dof.h:14-83; both are transcribed inline
// below because the port has no screenspace_common.h / screenspace_dof.h.
//
// The structure of SSFX_DOF, which is what a reader has to keep straight:
//
//   1. blur_far - a THREE-CHANNEL chromatic split of s_blur_2, r at +CA, g at
//      tc, b at -CA (screenspace_dof.h:17-21). The CA vector is four pixels
//      (4.0/screen_res), so this is a 4-pixel lateral fringe on the already
//      blurred target - the pass doubles as a cheap chromatic aberration.
//
//   2. blur_w - the depth-driven weight (screenspace_dof.h:24-25):
//          blur_w = lerp( ssfx_wpn_dof_1.w, 0,
//                          smoothstep( ssfx_wpn_dof_1.x, ssfx_wpn_dof_1.y, depth.z ) );
//          blur_w *= depth.z > SKY_EPS;    // never blur the sky
//      i.e. full at ssfx_wpn_dof_1.w close to the camera, fading to zero between
//      the .x and .y depth thresholds, and forced to zero for the sky, whose depth
//      the engine writes as SKY_EPS.
//
//   3. Peripheral-vision blur (screenspace_dof.h:30-37) - if ssfx_wpn_dof_2.x > 0,
//      edgeBlur is a 1.5-power smoothstep of the distance from the screen centre
//      and is ADDED into blur_w, then blur_w is re-scaled by .w. Note the
//      re-multiply at :36 - in this arm the weight is scaled twice, once by the
//      lerp at :24 and once by .w at :36; that is the reference, not a slip.
//
//   4. Weapon blur (screenspace_dof.h:40-73) - an 8-point offset pattern read at
//      1x and 2x radius (16 taps, hence the /16 at :70), aspect-corrected through
//      screen_res.y/screen_res.x so the pattern is circular on a wide frame. When
//      it fires the blurred result REPLACES img outright, then is leaned toward
//      blur_far by saturate(0.4 - (1 - edgeBlur)) - i.e. the peripheral term
//      pushes the weapon blur toward the far/chromatic one at the screen edges.
//
//   5. Far blur (screenspace_dof.h:76-82) - the inventory / reload / PDA arm:
//          img = lerp( img, blur_far,
//                       saturate( smoothstep(1.0f, 2.4f, length(depth))
//                                 + int(depth.z <= SKY_EPS) ) * ssfx_wpn_dof_1.z );
//      Note the `+ int(depth.z <= SKY_EPS)` term: the SKY, which the near arm
//      explicitly EXCLUDED at :25, is deliberately INCLUDED here, saturating the
//      mix to a full blur_far over the sky in the inventory blur. The two arms
//      disagreeing about the sky is the reference behaviour and both halves are
//      transcribed as written.

// r2_RT_image, the scene. Sampler stage 0 - the pass's primary input. smp_nofilter
// (common_samplers.h) for the centre fetch at the top of main, per the reference;
// the blur taps below are smp_rtlinear, as the reference has them.
SAMPLER2D(s_image, 0);
// s_blur_2 - the pre-blurred target (r2_RT_blur2), the source of blur_far.
// Sampler stage 1, the next free stage after the scene. In the reference it is
// declared in screenspace_common.h, AFTER s_image and s_position; the port keeps
// s_image at 0 and folds s_position into 2 to leave 1 for s_blur_2 in the order
// the file reads them. STAGE REVIEW POINT - see the note in the report.
SAMPLER2D(s_blur_2, 1);
// s_position - the view-space position G-buffer, attachment 1 of the scene FB,
// which every world/particle/wallmark PS writes. Sampler stage 2. This is the same
// target combine_2_naa_ps.sc and ssao_calc_ps.sc read.
SAMPLER2D(s_position, 2);

// screen_res - the R4 viewport size uniform (r_Constant("screen_res")). .xy is the
// resolution in pixels (the CA vector at screenspace_dof.h:17 and the pixel size at
// screenspace_common.h:44), .y/.x the aspect ratio at screenspace_dof.h:43.
uniform vec4 u_screenRes;

// ssfx_wpn_dof_1 - screenspace_dof.h:24/:25/:36/:82. .x/.y the near-blur depth
// thresholds, .w the near-blur amount, .z the far-blur (inventory) amount.
uniform vec4 u_ssfxWpnDof1;
// ssfx_wpn_dof_2 - screenspace_dof.h:30. .x the peripheral-vision blur amount, 0
// disables that arm entirely.
uniform vec4 u_ssfxWpnDof2;

// SKY_EPS - the depth the engine writes for sky pixels. It is not a #define in any
// r3 header (grepped: no `SKY_EPS =`), so it arrives as the hardcoded constant
// screenspace_dof.h:25 and :82 name in their comment: "Sky depth = float(0.001)".
// Carried as the same literal, with the provenance spelled out, because both the
// near arm's exclusion and the far arm's forced inclusion turn on it.
#define SKY_EPS (0.001)

// screenspace_common.h:44  static const float2 ssfx_pixel_size = 1.0f / screen_res.xy;
#define SSFX_PIXEL_SIZE (1.0 / u_screenRes.xy)

// screenspace_common.h:103-110 SSFX_get_position, non-MSAA arm:
//   return s_position.Sample( smp_nofilter, tc );
// The MSAA arm is the Load(..., iSample) spelling and collapses here: the port
// draws single-sampled (same reason ssao_calc_ps.sc takes the non-MSAA branch).
vec4 SSFX_get_position(vec2 tc)
{
    return texture2D(s_position, tc);
}

// screenspace_dof.h:14-83 SSFX_DOF, verbatim.
vec3 SSFX_DOF(vec2 tc, vec3 depth, vec3 img)
{
    // Full Blur Scene + CA. Four-pixel lateral chromatic split of s_blur_2.
    vec2 CA = vec2(4.0 / u_screenRes.x, 4.0 / u_screenRes.y);
    vec3 blur_far = vec3(0.0);
    blur_far.r = texture2D(s_blur_2, tc + CA).r;
    blur_far.g = texture2D(s_blur_2, tc).g;
    blur_far.b = texture2D(s_blur_2, tc - CA).b;

    // Use Depth to adjust blur intensity.
    float blur_w = lerp(u_ssfxWpnDof1.w, 0.0,
                        smoothstep(u_ssfxWpnDof1.x, u_ssfxWpnDof1.y, depth.z));
    blur_w *= depth.z > SKY_EPS; // Don't apply to the sky ( Sky depth = float(0.001) )

    float edgeBlur = 0.0;

    // Peripheral vision blur.
    if (u_ssfxWpnDof2.x > 0.0)
    {
        // Vignette to calc blur.
        vec2 mid_uv = tc - vec2(0.5, 0.5);
        edgeBlur = pow(smoothstep(0.0, saturate(1.0 - u_ssfxWpnDof2.x), length(mid_uv)), 1.5) * 1.33;
        blur_w = saturate(blur_w + edgeBlur) * u_ssfxWpnDof1.w;
    }

    // Close blur ( Weapon blur ).
    if (blur_w > 0.0)
    {
        float offset_f = 0.001;
        float ratio = u_screenRes.y / u_screenRes.x;
        vec2 blur_res = vec2(blur_w, blur_w) * vec2(offset_f * ratio, offset_f);

        // Offset pattern - 8 directions at 1x and 2x radius, 16 taps in total.
        vec2 blur_Offsets[8];
        blur_Offsets[0] = vec2(-blur_res.x, -blur_res.y);
        blur_Offsets[1] = vec2( blur_res.x,  blur_res.y);
        blur_Offsets[2] = vec2( blur_res.x, -blur_res.y);
        blur_Offsets[3] = vec2(-blur_res.x,  blur_res.y);
        blur_Offsets[4] = vec2( 0.0,       -blur_res.y);
        blur_Offsets[5] = vec2( blur_res.x,  0.0);
        blur_Offsets[6] = vec2(-blur_res.x,  0.0);
        blur_Offsets[7] = vec2( 0.0,        blur_res.y);

        vec3 Wpn_Blur = vec3(0.0);
        // Create blur.
        for (int b = 0; b < 8; b++)
        {
            Wpn_Blur += texture2D(s_image, tc + blur_Offsets[b]).rgb;
            Wpn_Blur += texture2D(s_image, tc + blur_Offsets[b] * 2.0).rgb;
        }
        // Normalize blur.
        img = Wpn_Blur / 16.0;

        // Peripheral vision blur with extra help from s_blur_2.
        img = lerp(img, blur_far, saturate(0.4 - (1.0 - edgeBlur)));
    }

    // Far blur ( Reload, Inventory and PDA ).
    if (u_ssfxWpnDof1.z > 0.0)
    {
        // Let's use s_blur_2 for far blur. Note the sky is INCLUDED here - see the
        // header note on the near arm excluding it and this arm forcing it in.
        img = lerp(img, blur_far, saturate(smoothstep(1.0, 2.4, length(depth))
                                          + float(depth.z <= SKY_EPS))
                                 * u_ssfxWpnDof1.z);
    }

    return img;
}

void main()
{
    vec3 P = SSFX_get_position(v_texcoord0).xyz;
    vec3 img = texture2D(s_image, v_texcoord0).rgb;
    gl_FragColor = vec4(SSFX_DOF(v_texcoord0, P, img), 1.0);
}
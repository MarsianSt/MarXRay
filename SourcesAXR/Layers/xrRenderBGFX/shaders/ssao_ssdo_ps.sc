$input v_texcoord0

#include <bgfx_shader.sh>
#include <gbuf_pack.h>

// AXR r3/ssao_ssdo.ps, 1:1 - Screen-Space Directional Occlusion, based on the Tobias
// Ritschel paper, OGSE implementation. It is the third of the three alternative
// occlusion kernels R4 can be built with (r4.cpp:295-298):
//
//   o.ssao_hdao = R2FLAGEXT_SSAO_HDAO && ps_r_ssao != 0
//   o.ssao_hbao = !ssao_hdao && R2FLAGEXT_SSAO_HBAO && ps_r_ssao != 0
//   o.ssao_ssdo = !ssao_hdao && !ssao_hbao && R2FLAGEXT_SSAO_SSDO && ps_r_ssao != 0
//
// i.e. SSDO is reached only with R2FLAGEXT_SSAO_SSDO set and neither HDAO nor HBAO.
// With all three flags off the kernel is ssao.ps (r3/ssao.ps, ported as
// ssao_calc_ps.sc); this port runs none of the three and draws ssfx_ao instead
// (ssfx_ao_ps.sc), so this file is a faithful transcription kept for parity and is
// deliberately not wired to anything.
//
// It reaches the pixel stage through combine_1.ps:50-52 (`#ifdef USE_SSDO` ->
// `#include "ssao_ssdo.ps"`) and combine_1.ps:150-152, where it is called as
// `occ = calc_ssdo( P, N, I.tc0 );` in place of calc_ssao. The VS is therefore
// combine_1_vs.sc, and P / N are the same gbuffer_load_data pair combine_1 reads,
// which the port has verbatim in attachments 1 and 2.
//
// Reference body, r3/ssao_ssdo.ps:31-63, the SSAO_QUALITY branch:
//
//   float calc_ssdo ( float3 P, float3 N, float2 tc )
//   {
//       int   quality = SSAO_QUALITY + 1;
//       float occ     = 0;
//       float scale   = P.z/10.f * SSDO_RADIUS;
//       for ( int a = 1; a < quality; ++a ) {
//           scale *= a;
//           for ( int i = 0; i < 7; i++ ) {
//               float3 occ_pos_view   = P.xyz + (arr[i] + N) * scale;
//               float4 occ_pos_screen = proj_to_screen(mul(m_P, float4(occ_pos_view, 1.0)));
//               occ_pos_screen.xy /= occ_pos_screen.w;
//               float screen_occ = s_position.Sample(smp_nofilter, occ_pos_screen.xy).z;
//               screen_occ = lerp(screen_occ, 0.f, is_sky(screen_occ));
//               float is_occluder = step(occ_pos_view.z, screen_occ);
//               float occ_coeff   = saturate(is_occluder + saturate(2.1 - screen_occ)
//                                                  + step(SSDO_DISCARD_THRESHOLD, abs(P.z - screen_occ)));
//               occ += occ_coeff;
//           }
//       }
//       occ /= (7 * SSAO_QUALITY);
//       float grass_tuning = 1 + GRASS_TUNING * is_in_range(float3(P.z, 0.360, 0.365));
//       occ = saturate(occ * grass_tuning);
//       return (occ + (1 - occ) * (1 - SSDO_BLEND_FACTOR));
//   }
//
// SSDO_COLOR_BLEEDING (ssao_ssdo.ps:19, 15.0) is declared and never referenced by the
// reference either, so it is not transcribed as a live value; the rest of the
// constants block (:18-23) is. The `#ifndef SSAO_QUALITY` arm above (:29-32) returns a
// constant 1.0 and is the one the build takes when advancedpp or ps_r_ssao is off
// (r4.cpp:1364-1367) - see the two Spellings block at the bottom.

// The seven hemisphere offsets, r3/ssao_ssdo.ps:25-33, verbatim. Static const arrays
// are spelled out in the port the way ssfx_ao_ps.sc does for ssfx_hemisphere, because
// the compiler folds the index either way and the reference's loop runs i = 0..6
// unconditionally.
const vec3 arr[7] =
{
    vec3( 0.8113,  0.0000, -0.4),
    vec3( 0.3183,  0.6913, -0.3),
    vec3(-0.2074,  0.5981, -0.5),
    vec3(-0.5497,  0.3373, -0.5),
    vec3(-0.8652, -0.4010, -1.0),
    vec3(-0.1994, -0.5347, -0.5),
    vec3( 0.4934, -0.5759, -0.8),
};

// m_P, shared/common.h:30 - the projection matrix of the frame. bgfx has no predefined
// projection-only uniform, so it arrives explicitly, the same way ssfx_ao_ps.sc binds
// its u_mP for screenspace_common.h's SSFX_view_to_uv.
uniform mat4 u_mP;

SAMPLER2D(s_position, 0);
// Attachment 2 of the scene FB, f_deffer::position .xy (gbuffer_stage.h:7) - the
// packed normal combine_1.ps reads as N.
SAMPLER2D(s_gbuf, 1);

// common_functions.h:199-201, `is_sky(depth) = step(depth, SKY_EPS)` on the branch that
// has no SKY_DEPTH (the other one, :208-214, keys off SKY_DEPTH instead; the port has no
// SKY_DEPTH, so the first is the one that matches).
#define SKY_EPS 0.001

// r3/ssao_ssdo.ps:18-23. SSDO_COLOR_BLEEDING is not among the values below because the
// reference never reads it.
#define SSDO_RADIUS            0.15
#define SSDO_DISCARD_THRESHOLD 1.0
#define SSDO_BLEND_FACTOR      1.250
#define GRASS_TUNING           1.5

// SSAO_QUALITY, r4.cpp:1364-1369, is ps_r_ssao verbatim: 3 by default
// (xrRender_console.cpp:96), capped to 3 whenever the mode is not hdao
// (r4_rendertarget.cpp:297-298). The reference uses it as `quality = SSAO_QUALITY + 1`
// at :34 and as the divisor at :59, and r4.cpp:1364 only defines it when advancedpp is
// on, so it is spelled out here as the value that build compiles.
#define SSAO_QUALITY 3

void main()
{
    // combine_1.ps's own gbuffer_load_data of the pixel, reduced to the two fields
    // calc_ssdo takes. Attachment 1 holds the view-space position verbatim (the
    // reference rebuilds it at gbuffer_stage.h:124), attachment 2 the packed normal.
    vec3 P = texture2D(s_position, v_texcoord0).xyz;
    vec3 N = gbuf_unpack_normal(texture2D(s_gbuf, v_texcoord0).xy);

    // ssao_ssdo.ps:34-36
    int quality = SSAO_QUALITY + 1;
    float occ = 0.0;
    float scale = P.z / 10.0 * SSDO_RADIUS;

    for (int a = 1; a < quality; ++a)
    {
        // ssao_ssdo.ps:38 - the reference multiplies the running scale by the loop
        // counter inside the loop, so the outer pass runs at scale, scale*2, ...
        scale *= float(a);

        for (int i = 0; i < 7; ++i)
        {
            // ssao_ssdo.ps:40
            vec3 occ_pos_view = P.xyz + (arr[i] + N) * scale;

            // ssao_ssdo.ps:41, common_functions.h:184-189 proj_to_screen, and the
            // perspective divide of :42. The function is inlined here because the
            // shaderc macro injection puts $input and _varying_ inside main() only.
            vec4 proj = mul(u_mP, vec4(occ_pos_view, 1.0));
            vec4 occ_pos_screen = proj;
            occ_pos_screen.x = proj.x + proj.w;
            occ_pos_screen.y = proj.w - proj.y;
            occ_pos_screen.xy *= 0.5;
            occ_pos_screen.xy /= occ_pos_screen.w;

            // ssao_ssdo.ps:44, the non-MSAA arm. The .z is the view-space depth the
            // G-buffer writers pack (gbuf_pack.h pack_gbuffer).
            float screen_occ = texture2D(s_position, occ_pos_screen.xy).z;

            // ssao_ssdo.ps:46 - the sky contributes nothing, written as the predicate
            // is_sky() rather than the step() it returns, because the reference feeds it
            // straight into lerp() as 0 or 1 and step() has no value HLSL's ! can act
            // on. (ssfx_ao_ps.sc spells the same function the same way.)
            screen_occ = lerp(screen_occ, 0.0, step(screen_occ, SKY_EPS));

            // ssao_ssdo.ps:47
            float is_occluder = step(occ_pos_view.z, screen_occ);

            // ssao_ssdo.ps:48
            float occ_coeff = saturate(is_occluder + saturate(2.1 - screen_occ)
                + step(SSDO_DISCARD_THRESHOLD, abs(P.z - screen_occ)));

            occ += occ_coeff;
        }
    }

    // ssao_ssdo.ps:59
    occ /= (7.0 * float(SSAO_QUALITY));

    // ssao_ssdo.ps:61, ogse_functions.h:62-66 is_in_range, inlined for the same reason
    // as proj_to_screen. It is the band test (args.x > args.y) * (args.z > args.x), i.e.
    // P.z in (0.360, 0.365) - the grass band the tuning applies to.
    float mn = (P.z > 0.360) ? 1.0 : 0.0;
    float mx = (0.365 > P.z) ? 1.0 : 0.0;
    float grass_tuning = 1.0 + GRASS_TUNING * (mn * mx);

    occ = saturate(occ * grass_tuning);

    // ssao_ssdo.ps:63
    float result = occ + (1.0 - occ) * (1.0 - SSDO_BLEND_FACTOR);

    // combine_1.ps:162-164 then multiplies the result into the lighting through
    // compute_colored_ao, and combine_1.ps writes it as a colour target. The kernel's
    // own contribution, kept as the reference's float4(occ, occ, occ, occ) form
    // ssao_calc.ps:62 uses.
    gl_FragColor = vec4(result, result, result, result);
}
$input v_texcoord0

#include <bgfx_shader.sh>
#include <gbuf_pack.h>

// AXR r3/ssao_hdao.ps, 1:1 - Horizon-Based Ambient Occlusion in the deferred-AA sense
// (the HDAO of Bunnell, Guerrero and Dutter: valley angle + a 3-ring mirrored gather).
//
// It is one of the three alternative occlusion kernels R4 can be built with; the
// mutually exclusive selection is r4.cpp:295-297,
//
//   o.ssao_hdao = R2FLAGEXT_SSAO_HDAO && ps_r_ssao != 0
//   o.ssao_hbao = !ssao_hdao && R2FLAGEXT_SSAO_HBAO && ps_r_ssao != 0
//
// and it reaches the pixel stage through combine_1.ps:32-46:
//
//   #ifdef USE_HDAO
//   #if SSAO_QUALITY > 3
//   #include "ssao_hdao_new.ps"
//   #endif
//   #define USE_HDAO_CODE
//   #if SSAO_QUALITY <= 3
//   #define g_f2RTSize ( screen_res.xy )
//   #define g_txDepth s_position
//   #define g_txNormal s_position
//   #include "ssao_hdao.ps"
//   #endif
//   #endif
//
// with the call at combine_1.ps:133 (`occ = calc_hdao( CS_P(P, N, I.tc0, I.tcJ, I.pos2d, ISAMPLE ) )`,
// the SM_5 arm) and combine_1.ps:139 on the pre-SM_5 path. This port runs none of the
// three kernels and draws ssfx_ao instead (ssfx_ao_ps.sc), so this file is a faithful
// transcription kept for parity and is deliberately not wired to anything. The VS is
// combine_1_vs.sc.
//
// The live configuration the transcription below is written for:
//
//   USE_HDAO         set   (r4.cpp:1172-1177 defines HDAO, which combine_1.ps:24-30
//                              falls back to defining anyway when no other SSAO define is)
//   USE_HDAO_CODE    set   (combine_1.ps:37)
//   SSAO_QUALITY     3      (ps_r_ssao, r4.cpp:1364-1369; 3 by default,
//                              xrRender_console.cpp:96 - so the `> 3` hdao_new and the
//                              `<= 3` ssao_hdao.ps split at combine_1.ps:33/:38 selects
//                              this file, and ssao_hdao.ps:40-52 then takes its
//                              SSAO_QUALITY == 3 arm: 12 gathers over 3 rings)
//   USE_MSAA         off    (the port draws single-sampled - see copy_ps.sc)
//   SM_5             on     (r4.cpp:1454)
//   g_f2RTSize       screen_res.xy, g_txDepth = g_txNormal = s_position (combine_1.ps:39-42)
//
// SSFX_AO's own MSAA arms and the ssfx_calc_ssdo call are out of scope here.

// g_fHDAOZDispScale, ssao_hdao.ps:5 - the depth displacement the normal term adds.
#define g_fHDAOZDispScale 0.1
// ssao_hdao.ps:9-12. g_fSSAOIntensity scales the accumulated occlusion and
// g_fSSAOAcceptAngle is the valley-angle test; g_fSSAOAcceptRadius rejects taps that
// coincide with the centre depth.
#define g_fSSAORejectRadius 0.43
#define g_fSSAOIntensity    0.85
#define g_fSSAOAcceptRadius 0.0001
#define g_fSSAOAcceptAngle  0.98

// SSAO_QUALITY == 3 (ssao_hdao.ps:40-43): three rings, twelve gathers.
#define g_iNumRingGathers 12
#define g_iNumRings        3

// ssao_hdao.ps:55-74, the twelve gather offsets, verbatim. Indexed by the loop counter
// iGather, so the table is spelled out the way ssfx_ao_ps.c spells ssfx_hemisphere and
// the loop is written out over these twelve pairs.
const vec2 g_f2SSAORingPattern[12] =
{
    // Ring 0
    vec2( 1.0, -1.0),
    vec2( 0.0,  1.0),
    // Ring 1
    vec2( 0.0,  3.0),
    vec2( 2.0,  1.0),
    vec2( 3.0, -1.0),
    vec2( 1.0, -3.0),
    // Ring 2
    vec2( 1.0, -5.0),
    vec2( 3.0, -3.0),
    vec2( 5.0, -1.0),
    vec2( 4.0,  1.0),
    vec2( 2.0,  3.0),
    vec2( 0.0,  5.0),
};

// ssao_hdao.ps:77-96, the twelve weight vectors, verbatim.
const vec4 g_f4SSAORingWeight[12] =
{
    // Ring 0 (Sum = 5.30864)
    vec4( 1.00000, 0.50000, 0.44721, 0.70711),
    vec4( 0.50000, 0.44721, 0.70711, 1.00000),
    // Ring 1 (Sum = 6.08746)
    vec4( 0.30000, 0.29104, 0.37947, 0.40000),
    vec4( 0.42426, 0.33282, 0.37947, 0.53666),
    vec4( 0.40000, 0.30000, 0.29104, 0.37947),
    vec4( 0.53666, 0.42426, 0.33282, 0.37947),
    // Ring 2 (Sum = 6.53067)
    vec4( 0.31530, 0.29069, 0.24140, 0.25495),
    vec4( 0.36056, 0.29069, 0.26000, 0.30641),
    vec4( 0.26000, 0.21667, 0.21372, 0.25495),
    vec4( 0.29069, 0.24140, 0.25495, 0.31530),
    vec4( 0.29069, 0.26000, 0.30641, 0.36056),
    vec4( 0.21667, 0.21372, 0.25495, 0.26000),
};

// ssao_hdao.ps:98-103, the three per-ring totals. Only the third is read, because
// :318 indexes with g_iNumRings - 1.
const float g_fRingWeightsTotal[3] = { 5.30864, 11.39610, 17.92677 };

// ssao_hdao.ps:170-176, the four normal probe offsets of the valley-angle test, verbatim.
const vec2 g_i2HDAONormalLoadPattern[4] =
{
    vec2( 0.0, -9.0),
    vec2( 6.0, -6.0),
    vec2(10.0,  0.0),
    vec2( 8.0,  9.0),
};

// s_position, which combine_1.ps:40-41 aliases to BOTH g_txDepth and g_txNormal. The
// two aliases read different channels of the same target: g_txDepth reads .z (the
// view-space z the deffer writers pack, gbuf_pack.h pack_gbuffer) and g_txNormal reads
// .z as well on the non GBUFFER_OPTIMIZATION arm of ssao_hdao.ps:151-154 / :160. That
// is the reference's own state: HDAO predates the deferred G-buffer unification, and with
// both aliases pointing at s_position neither channel is a normal component - which is
// exactly what the reference computes, so it is transcribed rather than corrected.
// GBUFFER_OPTIMIZATION (r4.cpp:1427-1432, off unless R3FLAG_GBUFFER_OPT) reads .x instead.
SAMPLER2D(s_position, 0);
// Attachment 1 of the scene FB: the view-space position (gbd.P).
SAMPLER2D(s_viewpos, 1);
// Attachment 2 of the scene FB: the packed normal (gbd.N).
SAMPLER2D(s_gbuf, 2);

// screen_res, the g_f2RTSize of combine_1.ps:39 - needed as its inverse for the integer
// screen coordinates ssao_hdao.ps:273-275 builds them from, and as the inverse target
// size for every fetch below.
uniform vec4 u_texel;

// ssao_hdao.ps:109-166 GatherZSamples: the 2x2 block around a point, depth plus the
// HDAO displacement, in the component order of D3D's Gather - .x is the (1,0) texel,
// .y the (1,1), .z the (0,1), .w the (0,0). The reference's SM_5 arm reaches for
// GatherBlue / GatherRed, which has no portable spelling in the port's GLSL subset;
// the SM_4 arm of the same function (ssao_hdao.ps:120-126 and :150-155) is the very
// same four texels written out one by one, so that is the form taken here - the
// reference supplies both spellings of the identical value.
// Inlined into main()'s caller chain, i.e. written as a function that takes the already
// resolved pixel coordinate, because the shaderc $input / _varying_ injection puts those
// inside main() only and never inside a helper.
vec4 GatherZSamples(vec2 pixelCoord)
{
    vec2 texel = u_texel.xy;
    // ssao_hdao.ps:115-119 / :150-154, the four component fetches.
    vec4 ret;
    ret.x = texture2D(s_position, (pixelCoord + vec2(1.0, 0.0)) * texel).z;
    ret.y = texture2D(s_position, (pixelCoord + vec2(1.0, 1.0)) * texel).z;
    ret.z = texture2D(s_position, (pixelCoord + vec2(0.0, 1.0)) * texel).z;
    ret.w = texture2D(s_position, (pixelCoord + vec2(0.0, 0.0)) * texel).z;

    // ssao_hdao.ps:138-141 / :151-154 - the HDAO displacement, added per component from
    // the matching channel of the same alias.
    ret.x += g_fHDAOZDispScale * texture2D(s_position, (pixelCoord + vec2(1.0, 0.0)) * texel).z;
    ret.y += g_fHDAOZDispScale * texture2D(s_position, (pixelCoord + vec2(1.0, 1.0)) * texel).z;
    ret.z += g_fHDAOZDispScale * texture2D(s_position, (pixelCoord + vec2(0.0, 1.0)) * texel).z;
    ret.w += g_fHDAOZDispScale * texture2D(s_position, (pixelCoord + vec2(0.0, 0.0)) * texel).z;

    return ret;
}

// ssao_hdao.ps:182-234 HDAOValleyAngle: how shallow the valley this pixel sits in is,
// as the mean of eight normal-agreement tests against the four probe offsets and their
// mirrors. The integer screen coordinate arrives already clamped by the caller.
float HDAOValleyAngle(vec2 screenCoord)
{
    vec3 N = gbuf_unpack_normal(texture2D(s_position, screenCoord * u_texel.xy).xy);
    vec2 texel = u_texel.xy;

    float fSummedDot = 0.0;
    for (int iNormal = 0; iNormal < 4; ++iNormal)
    {
        // ssao_hdao.ps:200-208 - the probe and its mirror, both clamped into the target.
        vec2 offset = screenCoord + g_i2HDAONormalLoadPattern[iNormal];
        vec2 mirror = screenCoord - g_i2HDAONormalLoadPattern[iNormal];
        offset = clamp(offset, vec2(0.0, 0.0), vec2(1.0, 0.0) / texel - vec2(1.0, 1.0));
        mirror = clamp(mirror, vec2(0.0, 0.0), vec2(1.0, 0.0) / texel - vec2(1.0, 1.0));

        // ssao_hdao.ps:211-217, the GBUFFER_OPTIMIZATION arm (ssao_hdao.ps:192-196
        // unpacks the centre normal the same way, so the two agree).
        vec3 f3N1 = gbuf_unpack_normal(texture2D(s_position, offset * texel).xy);
        vec3 f3N2 = gbuf_unpack_normal(texture2D(s_position, mirror * texel).xy);

        // ssao_hdao.ps:220-226
        float fDot = dot(f3N1, N);
        fSummedDot += (fDot > g_fSSAOAcceptAngle) ? 0.0 : (1.0 - (abs(fDot) * 0.25));

        fDot = dot(f3N2, N);
        fSummedDot += (fDot > g_fSSAOAcceptAngle) ? 0.0 : (1.0 - (abs(fDot) * 0.25));
    }

    // ssao_hdao.ps:229-231
    fSummedDot /= 8.0;
    fSummedDot += 0.5;
    fSummedDot = (fSummedDot <= 0.5) ? (fSummedDot / 10.0) : (fSummedDot);

    return fSummedDot;
}

void main()
{
    // combine_1.ps's own gbuffer_load_data of the pixel, reduced to the two fields
    // calc_hdao takes. Attachment 1 holds the view-space position verbatim.
    vec3 P = texture2D(s_viewpos, v_texcoord0).xyz;
    vec3 N = gbuf_unpack_normal(texture2D(s_gbuf, v_texcoord0).xy);

    // ssao_hdao.ps:273-275 - the integer screen coordinate, truncated, not rounded.
    vec2 texel = u_texel.xy;
    vec2 f2ScreenCoord = v_texcoord0 / texel;
    vec2 i2ScreenCoord = floor(f2ScreenCoord);

    // ssao_hdao.ps:278 - the valley angle the whole result is scaled by.
    float fDot = HDAOValleyAngle(i2ScreenCoord);

    // ssao_hdao.ps:280 - the displaced depth the gathers compare against.
    float ZDisp = P.z + g_fHDAOZDispScale * N.z;

    // ssao_hdao.ps:290, the centre pixel.
    vec2 f2TexCoord = f2ScreenCoord * texel;

    vec4 f4Occlusion = vec4(0.0, 0.0, 0.0, 0.0);

    // ssao_hdao.ps:293-316. Each gather is compared with its own mirror and the two
    // comparison vectors are multiplied as (compare0.x, compare0.z, compare0.w,
    // compare0.y) - the .zwxy swizzle at :315 - against the gather's weight.
    for (int iGather = 0; iGather < g_iNumRingGathers; ++iGather)
    {
        // ssao_hdao.ps:295, the mirror of the offset, negated and shifted by one texel.
        vec2 f2MirrorScreenCoord = (g_f2SSAORingPattern[iGather] + vec2(1.0, 1.0)) * vec2(-1.0, -1.0);

        // ssao_hdao.ps:301-302, the non SM_4_1 arm.
        vec2 gTexCoord = (f2ScreenCoord + g_f2SSAORingPattern[iGather]) * texel;
        vec2 gMirrorTexCoord = (f2ScreenCoord + f2MirrorScreenCoord) * texel;

        // ssao_hdao.ps:305-313. The reference keeps both gathers in a float4 pair; the
        // accept window is g_fSSAORejectRadius above and g_fSSAOAcceptRadius below.
        vec4 f4PosZ = GatherZSamples(gTexCoord / texel);
        vec4 f4Diff = vec4(ZDisp, ZDisp, ZDisp, ZDisp) - f4PosZ;
        vec4 f4Compare0 = (f4Diff < vec4(g_fSSAORejectRadius, g_fSSAORejectRadius, g_fSSAORejectRadius, g_fSSAORejectRadius))
            ? vec4(1.0, 1.0, 1.0, 1.0) : vec4(0.0, 0.0, 0.0, 0.0);
        f4Compare0 *= (f4Diff > vec4(g_fSSAOAcceptRadius, g_fSSAOAcceptRadius, g_fSSAOAcceptRadius, g_fSSAOAcceptRadius))
            ? vec4(1.0, 1.0, 1.0, 1.0) : vec4(0.0, 0.0, 0.0, 0.0);

        vec4 f4PosZ2 = GatherZSamples(gMirrorTexCoord / texel);
        f4Diff = vec4(ZDisp, ZDisp, ZDisp, ZDisp) - f4PosZ2;
        vec4 f4Compare1 = (f4Diff < vec4(g_fSSAORejectRadius, g_fSSAORejectRadius, g_fSSAORejectRadius, g_fSSAORejectRadius))
            ? vec4(1.0, 1.0, 1.0, 1.0) : vec4(0.0, 0.0, 0.0, 0.0);
        f4Compare1 *= (f4Diff > vec4(g_fSSAOAcceptRadius, g_fSSAOAcceptRadius, g_fSSAOAcceptRadius, g_fSSAOAcceptRadius))
            ? vec4(1.0, 1.0, 1.0, 1.0) : vec4(0.0, 0.0, 0.0, 0.0);

        // ssao_hdao.ps:315 - the .zwxy swizzle of the second comparison.
        f4Occlusion += g_f4SSAORingWeight[iGather] * vec4(
            f4Compare0.x * f4Compare1.z,
            f4Compare0.y * f4Compare1.w,
            f4Compare0.z * f4Compare1.x,
            f4Compare0.w * f4Compare1.y);
    }

    // ssao_hdao.ps:318-321
    float fOcclusion = dot(f4Occlusion, vec4(g_fSSAOIntensity, g_fSSAOIntensity, g_fSSAOIntensity, g_fSSAOIntensity))
        / (2.0 * g_fRingWeightsTotal[g_iNumRings - 1]);
    fOcclusion *= fDot;
    fOcclusion *= (P.z < 0.5) ? 0.0 : lerp(0.0, 1.0, saturate(P.z - 0.5));
    fOcclusion = 1.0 - saturate(fOcclusion);

    // ssao_hdao.ps:322 returns fOcclusion.xxxx, and combine_1.ps:133 writes it as the
    // occlusion the resolve multiplies in.
    gl_FragColor = vec4(fOcclusion, fOcclusion, fOcclusion, fOcclusion);
}


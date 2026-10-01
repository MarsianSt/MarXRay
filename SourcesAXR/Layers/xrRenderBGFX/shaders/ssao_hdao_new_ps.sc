$input v_texcoord0

#include <bgfx_shader.sh>
#include <gbuf_pack.h>

// AXR r3/ssao_hdao_new.ps, 1:1 - the "ultra" HDAO: a 48-offset valley-angle
// gather in camera Z, computed either as an SM_5 compute shader over a
// 56x56-thread group's LDS tile or as a pixel function that re-reads the
// G-buffer per tap.
//
// It is NOT a variant of ssao_hdao.ps (which is ported as ssao_hdao_ps.sc) -
// it is a different implementation the same reference selects between. The
// selection is combine_1.ps:33-45,
//
//   #ifdef USE_HDAO
//   #if SSAO_QUALITY > 3
//   #include "ssao_hdao_new.ps"
//   #endif
//   #define USE_HDAO_CODE
//   #if SSAO_QUALITY <= 3
//   #define  g_f2RTSize ( screen_res.xy )
//   #define g_txDepth s_position
//   #define g_txNormal s_position
//   #include "ssao_hdao.ps"
//   #endif
//   #endif
//
// so with SSAO_QUALITY at 3 or below (the shipped value, ps_r_ssao,
// xrRender_console.cpp:96) this file is not compiled in at all and
// ssao_hdao.ps is; with SSAO_QUALITY above 3 combine_1.ps:133-136 (SM_5) or
// :138-142 (pre-SM_5) calls calc_new_hdao instead, and the compute-shader arm
// at ssao_hdao_new.ps:476-584 writes the same r2_RT_ssao_temp that combine_1
// then samples at :133. The VS is combine_1_vs.sc. This port runs none of the
// SSAO kernels and draws ssfx_ao instead (ssfx_ao_ps.sc), so this file is a
// faithful transcription kept for parity and is deliberately not wired to
// anything.
//
// The live configuration the transcription below is written for:
//
//   USE_HDAO         set   (r4.cpp:1172-1177 defines HDAO, which combine_1.ps:24-30
//                              falls back to defining anyway when SSAO_QUALITY > 3
//                              and no other SSAO define is)
//   SSAO_QUALITY     >= 3  (r4.cpp:1364-1369; the reference caps it to 3 whenever
//                              the mode is not hdao - r4_rendertarget.cpp:297-298 -
//                              so > 3 needs ps_r_ssao_mode == 2 explicitly. The
//                              quality arms below are the reference's own: 3+ is
//                              live, 2 and 1 are commented out in the reference
//                              at :227-353 and are not transcribed)
//   SM_5_0           off   (r4.cpp:1454 sets SM_5 for the reference build, but
//                              that takes combine_1.ps:132-133, the s_occ.Sample
//                              path, i.e. it reads what the COMPUTE arm of this
//                              file wrote. This .sc is a pixel shader, so what is
//                              transcribed is the #else arm of ssao_hdao_new.ps:587
//                              - calc_new_hdao - which is what the reference
//                              compiles for the pre-SM_5 path at combine_1.ps:138-140.
//                              The whole SM_5_0 arm, groupshared g_LDS and its
//                              LoadFromLDS / StoreToLDS, is a compute shader and
//                              cannot be spelled in this file; it is called out
//                              where it would have gone.)
//   USE_MSAA         off   (the port draws single-sampled - see copy_ps.sc;
//                              r4.cpp:1218-1241 defines ISAMPLE only when
//                              o.dx10_msaa, and MSAA_SAMPLES is 0, so
//                              MSAA_SAMPLE_INDEX at :28-32 is 0)
//   GBUFFER_OPTIMIZATION off (r4.cpp:1427-1432, off unless R3FLAG_GBUFFER_OPT -
//                              so g_txNormal is s_normal, not s_position, and the
//                              normals are read as .xyz, not decoded from .xy
//                              through gbuf_unpack_normal)

// ssao_hdao_new.ps:10, g_f2RTSize = pos_decompression_params2.xy - the target
// size the integer screen coordinates are built from. r4.cpp:87-91 binds it as
// (dwWidth, dwHeight, 1/dwWidth, 1/dhHeight), which is the shape the port's
// u_screenRes uniform already carries; the port reads .xy here exactly as the
// reference does.
uniform vec4 u_screenRes;

// ssao_hdao_new.ps:10, the reference's own spelling of the target size it reads
// the .xy of. combine_1.ps:39-40 gives ssao_hdao.ps g_f2RTSize as
// screen_res.xy, and the two files therefore agree on the quantity; the names
// differ because the reference's two includes live in different translation
// units.
#define g_f2RTSize (u_screenRes.xy)

// s_position: r2_RT_P, the packed G-buffer - the reference's g_txDepth
// (ssao_hdao_new.ps:40-45), read as .z, i.e. the view-space z
// (gbuf_pack.h pack_gbuffer).
SAMPLER2D(s_position, 0);
// s_normal: r2_RT_N, which combine_1.ps:22 of blender_ssao.cpp:22 and the
// reference's #else arm at ssao_hdao_new.ps:44 both bind as g_txNormal. On the
// non-GBUFFER_OPTIMIZATION arm the reference reads it as a plain .xyz view-space
// normal (:382, :403-404, :635, :650-651); the port's scene FB carries the
// normal packed into attachment 2's .xy, so it is decoded with the reference's
// own gbuf_unpack_normal (gbuffer_stage.h:59-65) - the same decoder the
// reference's GBUFFER_OPTIMIZATION arm calls, and the exact inverse of the
// gbuf_pack_normal the writers run.
SAMPLER2D(s_gbuf, 1);

// ssao_hdao_new.ps:54-58, the hard-coded HDAO parameters. Note these are NOT
// ssao_hdao.ps's values: the reject/accept radii coincide (0.43 / 0.0001) but
// the intensity is 0.5 against ssao_hdao.ps's 0.85, the normal scale 0.10
// against its g_fHDAOZDispScale 0.1 in the same units, and the accept angle is
// spelled g_fAcceptAngle here against g_fSSAOAcceptAngle there. Both files are
// transcribed as they are.
const float g_fHDAORejectRadius = 0.43;
const float g_fHDAOAcceptRadius = 0.0001;
const float g_fHDAOIntensity = 0.5;
const float g_fHDAONormalScale = 0.10;
const float g_fAcceptAngle = 0.98;

// ssao_hdao_new.ps:16-32, MSAA_SAMPLE_INDEX. MSAA_SAMPLES is 0 for this
// configuration, so the #else arm at :30 is the one taken and the index is 0 -
// which is also the value every Load below would resolve to on the port's
// single-sampled targets, so it is spelled as a constant rather than left in a
// chain whose other arms cannot be reached from a .sc.
const int MSAA_SAMPLE_INDEX = 0;

// SSAO_QUALITY, r4.cpp:1364-1369, is ps_r_ssao verbatim. This file is only
// included at SSAO_QUALITY > 3 (combine_1.ps:34) and every kernel below is
// under `#if SSAO_QUALITY >= 3` (:116, :365, :426, :610), so the value that
// reaches here is >= 4; the reference's own `#else` arm at :478 and :490 returns
// the constant 1.0 for anything below 3, which is transcribed as such.
#define SSAO_QUALITY 4

// ssao_hdao_new.ps:356-363, the four normal probe offsets of the valley-angle
// test, verbatim.
const ivec2 g_i2NormalLoadPattern[4] =
{
    ivec2(  0, -9),
    ivec2(  6, -6),
    ivec2( 10,  0),
    ivec2(  8,  9),
};

// ssao_hdao_new.ps:65-76, the group / thread / ALU tiling constants. These
// belong to the SM_5_0 compute arm (GROUP_TEXEL_DIM drives the LDS tile, ALU_DIM
// the group size, GROUP_TEXEL_OVERLAP the halo) and the pixel arm reads none of
// them; they are named here only so the SM_5_0 block below can be pointed at.
// #define GROUP_TEXEL_DIM ( 56 )
// #define GROUP_THREAD_DIM ( 32 )
// #define GROUP_TEXEL_OVERLAP ( 12 )
// #define GATHER_THREADS ( 784 )
// #define GATHER_THREADS_PER_ROW ( 28 )
// #define GATHER_PER_THREAD ( 1 )
// #define ALU_DIM ( 32 )

// ssao_hdao_new.ps:116-225, the SSAO_QUALITY >= 3 gather pattern: 48 valleys and
// their weights, verbatim. Indexed by the loop counter iValley, which the
// reference unrolls ([unroll] at :446 on the compute arm, plain on the pixel
// arm), so the arrays are kept whole and the index is left dynamic - the same
// treatment ssfx_hdao_ps.c gives g_f2SSAORingPattern and ssfx_ao_ps.c gives
// ssfx_hemisphere.
const int NUM_VALLEYS = 48;

const ivec2 g_i2HDAOSamplePattern[NUM_VALLEYS] =
{
    ivec2(  0, -11),
    ivec2(  2, -10),
    ivec2(  0,  -9),
    ivec2(  5,  -9),
    ivec2(  2,  -8),
    ivec2(  7,  -8),
    ivec2(  0,  -7),
    ivec2(  5,  -7),
    ivec2(  2,  -6),
    ivec2(  7,  -6),
    ivec2(  8,  -6),
    ivec2(  0,  -5),
    ivec2(  5,  -5),
    ivec2( 10,  -5),
    ivec2(  2,  -4),
    ivec2(  7,  -4),
    ivec2(  0,  -3),
    ivec2(  5,  -3),
    ivec2( 10,  -3),
    ivec2(  2,  -2),
    ivec2(  7,  -2),
    ivec2(  0,  -1),
    ivec2(  5,  -1),
    ivec2( 10,  -1),
    ivec2(  2,   0),
    ivec2(  7,   0),
    ivec2(  5,   1),
    ivec2( 10,   1),
    ivec2(  2,   2),
    ivec2(  7,   2),
    ivec2(  5,   3),
    ivec2( 10,   3),
    ivec2(  2,   4),
    ivec2(  7,   4),
    ivec2(  5,   5),
    ivec2( 10,   5),
    ivec2(  2,   6),
    ivec2(  7,   6),
    ivec2(  5,   7),
    ivec2(  6,   7),
    ivec2( 10,   7),
    ivec2(  2,   8),
    ivec2(  7,   8),
    ivec2(  5,   9),
    ivec2(  2,  10),
    ivec2(  7,  10),
    ivec2(  5,  11),
    ivec2(  2,  12),
};

const float g_fHDAOSampleWeights[NUM_VALLEYS] =
{
    0.1538,
    0.2155,
    0.3077,
    0.2080,
    0.3657,
    0.1823,
    0.4615,
    0.3383,
    0.5135,
    0.2908,
    0.2308,
    0.6154,
    0.4561,
    0.1400,
    0.6560,
    0.3798,
    0.7692,
    0.5515,
    0.1969,
    0.7824,
    0.4400,
    0.9231,
    0.6078,
    0.2269,
    0.8462,
    0.4615,
    0.6078,
    0.2269,
    0.7824,
    0.4400,
    0.5515,
    0.1969,
    0.6560,
    0.3798,
    0.4561,
    0.1400,
    0.5135,
    0.2908,
    0.3383,
    0.2908,
    0.0610,
    0.3657,
    0.1823,
    0.2080,
    0.2155,
    0.0610,
    0.0705,
    0.0642,
};

// ssao_hdao_new.ps:224. The reference spells it `static float`, a writable
// global; nothing ever writes it, so it is a const here - the same substitution
// ssao_hdao_ps.c makes for the reference's `static const` tables.
const float g_fWeightTotal = 18.4198;

// ssao_hdao_new.ps:369-421, ValleyAngle - how shallow the valley this pixel sits
// in is, as the mean of eight normal-agreement tests against the four probe
// offsets and their mirrors, then the same 0.5-shift and /10 compression
// ssao_hdao.ps:229-231 applies. The integer screen coordinate arrives already
// clamped by the caller, exactly as in the reference.
// The two .Load()s of a non-MSAA Texture2D are integer texel fetches, which is
// what texelFetch spells; the MSAA_SAMPLE_INDEX argument the reference passes
// (:380-404) is 0 here and is not repeated, the port's targets being
// single-sampled.
float ValleyAngle(ivec2 u2ScreenCoord)
{
    vec3 N = gbuf_unpack_normal(texelFetch(s_gbuf, u2ScreenCoord, 0).xy);

    float fSummedDot = 0.0;
    ivec2 i2MirrorPattern;
    ivec2 i2OffsetScreenCoord;
    ivec2 i2MirrorOffsetScreenCoord;

    for (int iNormal = 0; iNormal < 4; ++iNormal)
    {
        // ssao_hdao_new.ps:387-395 - the probe, its mirror, and both clamped
        // into the target from both ends.
        i2MirrorPattern = g_i2NormalLoadPattern[iNormal] * ivec2(-1, -1);
        i2OffsetScreenCoord = u2ScreenCoord + g_i2NormalLoadPattern[iNormal];
        i2MirrorOffsetScreenCoord = u2ScreenCoord + i2MirrorPattern;

        i2OffsetScreenCoord = (i2OffsetScreenCoord > (g_f2RTSize - vec2(1.0, 1.0))) ? (ivec2(g_f2RTSize) - ivec2(1, 1)) : (i2OffsetScreenCoord);
        i2MirrorOffsetScreenCoord = (i2MirrorOffsetScreenCoord > (g_f2RTSize - vec2(1.0, 1.0))) ? (ivec2(g_f2RTSize) - ivec2(1, 1)) : (i2MirrorOffsetScreenCoord);
        i2OffsetScreenCoord = (i2OffsetScreenCoord < 0) ? (ivec2(0, 0)) : (i2OffsetScreenCoord);
        i2MirrorOffsetScreenCoord = (i2MirrorOffsetScreenCoord < 0) ? (ivec2(0, 0)) : (i2MirrorOffsetScreenCoord);

        // ssao_hdao_new.ps:403-404, the non-GBUFFER_OPTIMIZATION arm.
        vec3 f3N1 = gbuf_unpack_normal(texelFetch(s_gbuf, i2OffsetScreenCoord, 0).xy);
        vec3 f3N2 = gbuf_unpack_normal(texelFetch(s_gbuf, i2MirrorOffsetScreenCoord, 0).xy);

        // ssao_hdao_new.ps:407-413
        float fDot = dot(f3N1, N);
        fSummedDot += (fDot > g_fAcceptAngle) ? (0.0) : (1.0 - (abs(fDot) * 0.25));

        fDot = dot(f3N2, N);
        fSummedDot += (fDot > g_fAcceptAngle) ? (0.0) : (1.0 - (abs(fDot) * 0.25));
    }

    // ssao_hdao_new.ps:416-418
    fSummedDot /= 8.0;
    fSummedDot += 0.5;
    fSummedDot = (fSummedDot <= 0.5) ? (fSummedDot / 10.0) : (fSummedDot);

    return fSummedDot;
}

// ssao_hdao_new.ps:427-469, ComputeHDAO, and :587-673, calc_new_hdao - the same
// arithmetic twice in the reference, once reading the LDS tile the compute arm
// laid down and once re-reading the G-buffer per tap. What is transcribed below
// is the pixel function calc_new_hdao, which is the arm a .ps can express; the
// compute arm is not restated because the two differ only in where the samples
// come from (LoadFromLDS vs g_txDepth.Load) and in the group/tile arithmetic
// that surrounds it, and a .sc has no groupshared memory to put it in.
//
// The signature the reference picks at :593-605 is the
// `#ifndef USE_MSAA / #ifdef GBUFFER_OPTIMIZATION` one,
// `float calc_new_hdao( float3 P, float3 N, float2 tc, float2 tcJ, float4 pos2d )`,
// minus the pos2d the port has no consumer for: the reference reads no
// SV_Position in this function, it only forwards it into the GBUFFER_OPTIMIZATION
// gbuffer_load_data_offset, and GBUFFER_OPTIMIZATION is off. P, N and tc are
// read from the same attachments as in ssao_hdao_ps.sc / ssao_ssdo_ps.c, i.e.
// combine_1.ps:83-87's own gbuffer_load_data of the pixel.
void main()
{
    // combine_1.ps:139, `occ = calc_new_hdao( CS_P(P, N, I.tc0, I.tcJ, I.pos2d, ISAMPLE ) )`.
    vec3 P = texture2D(s_position, v_texcoord0).xyz;
    vec3 N = gbuf_unpack_normal(texture2D(s_gbuf, v_texcoord0).xy);
    vec2 tc = v_texcoord0;

    // ssao_hdao_new.ps:606-610, the `#ifndef SSAO_QUALITY` arm returns the
    // neutral 1.0 - the value the reference itself uses when advancedpp or
    // ps_r_ssao is off (r4.cpp:1364-1367). SSAO_QUALITY is 4 here, so the
    // `>= 3` body runs; the constant is kept as the same early-out the
    // reference spells.
#if SSAO_QUALITY < 3
    gl_FragColor = vec4(1.0, 1.0, 1.0, 1.0);
    return;
#else
    // ssao_hdao_new.ps:611-628
    ivec2 u2CenterScreenCoord = ivec2(floor(tc * g_f2RTSize));

    // Get the general valley angle, to scale the result by.
    float fDot = ValleyAngle(u2CenterScreenCoord);

    // ssao_hdao_new.ps:631-636 - the centre texel's depth, plus the Z component
    // of its camera-space normal, scaled. The normal is read as .z on the
    // non-GBUFFER_OPTIMIZATION arm; the port's attachment 2 carries it packed,
    // so the reference's own decoder is applied to get the same vector.
    float fCenterZ = texelFetch(s_position, u2CenterScreenCoord, 0).z
        + (gbuf_unpack_normal(texelFetch(s_gbuf, u2CenterScreenCoord, 0).xy).z * g_fHDAONormalScale);

    // ssao_hdao_new.ps:638-661 - one valley: the two mirrored depths, each with
    // the same scaled normal add, tested against the accept window, and the
    // product of the two tests weighted by the valley's own weight.
    float fOcclusion = 0.0;
    for (int iValley = 0; iValley < NUM_VALLEYS; iValley++)
    {
        // Sample depth & convert to camera space.
        float f2SampledZ_x = texelFetch(s_position, u2CenterScreenCoord + g_i2HDAOSamplePattern[iValley], 0).z;
        float f2SampledZ_y = texelFetch(s_position, u2CenterScreenCoord - g_i2HDAOSamplePattern[iValley], 0).z;

        // Sample normal and do a scaled add.
        f2SampledZ_x += (gbuf_unpack_normal(texelFetch(s_gbuf, u2CenterScreenCoord + g_i2HDAOSamplePattern[iValley], 0).xy).z * g_fHDAONormalScale);
        f2SampledZ_y += (gbuf_unpack_normal(texelFetch(s_gbuf, u2CenterScreenCoord - g_i2HDAOSamplePattern[iValley], 0).xy).z * g_fHDAONormalScale);

        // Detect valleys.
        vec2 f2SampledZ = vec2(f2SampledZ_x, f2SampledZ_y);
        vec2 f2Diff = vec2(fCenterZ) - f2SampledZ;
        vec2 f2Compare = (f2Diff < vec2(g_fHDAORejectRadius)) ? vec2(1.0) : vec2(0.0);
        f2Compare *= (f2Diff > vec2(g_fHDAOAcceptRadius)) ? vec2(1.0) : vec2(0.0);

        // Accumulate weighted occlusion.
        fOcclusion += f2Compare.x * f2Compare.y * g_fHDAOSampleWeights[iValley];
    }

    // ssao_hdao_new.ps:663-669 - normalise by the weight total, scale by the
    // intensity and the valley angle, fade out the first half-unit of view-space
    // z, and invert into the occlusion factor.
    fOcclusion /= g_fWeightTotal;
    fOcclusion *= g_fHDAOIntensity * fDot;
    fOcclusion *= fCenterZ < 0.5 ? 0.0 : lerp(0.0, 1.0, saturate(fCenterZ - 0.5));
    fOcclusion = 1.0 - saturate(fOcclusion);

    // ssao_hdao_new.ps:669 returns a plain float; combine_1.ps:139 assigns it to
    // its float3 `occ` and combine_1.ps:156 runs it through compute_colored_ao,
    // so the write is the reference's occ.xxxx form as the sibling SSAO ports
    // also use.
    gl_FragColor = vec4(fOcclusion, fOcclusion, fOcclusion, fOcclusion);
#endif
}

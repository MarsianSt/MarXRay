$input v_texcoord0

#include <bgfx_shader.sh>
#include <gbuf_pack.h>

// The Anomaly "SCREEN SPACE SHADERS - UPDATE 21" ambient occlusion kernel,
// ported 1:1 from game_unpacked/shaders/r3/ssfx_ao.ps (180 lines) - the shader
// the reference compiles as element 0 of CBlender_ssfx_ao
// (archive_sourse/Layers/xrRenderPC_R4/blender_blur.cpp:222-239, pass
// "stub_screen_space"/"ssfx_ao"), i.e. what CRenderTarget::phase_ssao_ao
// feeds. The r2_RT_ssfx_ao accumulation target is D3DFMT_A8R8G8B8 full screen
// (r4_rendertarget.cpp:546) and the disocclusion mask goes to .r, the occlusion
// factor to .w, exactly as ssfx_ao.ps:179 returns it.
//
// The reference draws this pass at the resolution ps_ssfx_ao.x asks for
// (r4_rendertarget_phase_ssao.cpp:175-198, ScaleFactor = clamp(ps_ssfx_il.x,
// 1, 8)) and consumers read it back with `I.tc0 / setup.x`
// (combine_1.ps:171). The R2FLAGEXT_SSAO_HALF_DATA gate
// (r4.cpp:294, r4_rendertarget.cpp:838-842) is the half-resolution instance of
// that same mechanism, and it is the state this port runs: u_ao_setup.x = 2 and
// the target is dwWidth/2 x dwHeight/2. Everything below keeps the reference
// arithmetic verbatim, INCLUDING the `* ao_setup.x` / `/ ao_setup.x` pairs: R4's
// incoming I.tc0 comes from a fullscreen quad whose max UV is 1/ScaleFactor
// (r4_rendertarget_phase_ssao.cpp:180-183), i.e. it is normalised over the AO
// target exactly as bgfx's v_texcoord0 is, and the `* ao_setup.x` at :31 is what
// turns that into the [0,1] texture coordinate. It is NOT an identity the port
// may replace with `* 1/ao_setup.x` - the two agree only at ao_setup.x == 1.

// s_position: r2_RT_P, the packed G-buffer - attachment 2 of the scene FB,
// written by the deffer writers as gbuf_pack_gbuffer(norm, viewZ, hemi, mtl)
// (world_solid_ps.sc gl_FragData[2]). The reference samples it with smp_nofilter
// at tc; both the normal (Pos.xy) and the material (Pos.w) below come out of it
// with the reference's own decoders, gbuf_unpack_normal / gbuf_unpack_mtl
// (gbuffer_stage.h:59-65 and :88-93).
SAMPLER2D(s_position, 0);
// The view-space position. The reference reconstructs it from the projected z,
// gbuffer_stage.h:128 `gbd.P = float3(P.z * (pos2d * pp.zw - pp.xy), P.z)`,
// and the port's attachment 1 already stores that vector verbatim (world_solid_ps.sc
// gl_FragData[1]), so P is a fetch instead of the reconstruction. The difference
// is the def_virtualh/2 normal offset the writers apply there
// (gbuf_pack.h:104-117), which the reconstruction has no term for.
SAMPLER2D(s_viewpos, 1);
// ssfx_ao: r2_RT_ssfx_ao, this pass's own target from the previous frame
// (blender_blur.cpp:227). Its .w is the temporal accumulator
// (ssfx_ao.ps:168) and its .r the disocclusion mask (:177).
SAMPLER2D(ssfx_ao, 2);
// s_prev_pos: r2_RT_ssfx_prevPos, D3DFMT_A16B16G16R16F (r4_rendertarget.cpp:
// 548), the previous frame's copy of the position buffer - the reference makes
// it once per frame with a raw CopyResource from rt_Position
// (r4_rendertarget_phase_combine.cpp:368-369, gated on ssfx_PrevPos_Requiered,
// set at :127 for the AO phase), so it is FULL RESOLUTION and holds the whole
// packed position, of which only .z is read (:162). The port produces the same
// copy with ssfx_ao_pos_copy_ps.sc into a ping-ponged pair of full-resolution
// targets, because bgfx has no raw resource copy, and samples it at the
// full-resolution coordinate (see the fetch below).
SAMPLER2D(s_prev_pos, 3);
// jitter0: JITTER(0), TEX_jitter = 64 (r2_types.h:118, blender_blur.cpp:231).
// Read once per pixel (:51) and re-hashed per sample below (:77); the sheet is
// point-sampled and wrapping (stdafx.h:54, :60), which is how bgfxHDR.cpp
// creates it.
SAMPLER2D(jitter0, 4);

// ao_setup, ssfx_ao.ps:16 - Res, Intensity, -, Radius. Fed from ps_ssfx_ao
// (xrRender_console.cpp:455, :1416, range (8, 10, 1, 10)).
uniform vec4 u_ao_setup;
// ssfx_ao_setup2, ssfx_ao.ps:17 - Distance, HUD, Flora, MaxOcc. Fed from
// ps_ssfx_ao_setup1 (xrRender_console.cpp:456, :1417, range (300, 1, 1, 1)).
uniform vec4 u_ao_setup2;
// m_current / m_previous, ssfx_ao.ps:19-20, the projection matrices of this and
// of the previous frame. Matrix_current / Matrix_previous in
// r4_rendertarget_phase_ssao.cpp:203-204.
uniform mat4 u_m_current;
uniform mat4 u_m_previous;
// m_P, shared/common.h:30, the projection matrix SSFX_view_to_uv multiplies with
// (screenspace_common.h:61-65). AXR feeds it from the camera every frame;
// bgfx has no predefined projection-only uniform, so it arrives explicitly.
uniform mat4 u_mP;
// timers, shared/common.h / Blender_Recorder_StandartBinding.cpp:306-310,309 -
// (t, t*10, t/10, sin t) with t = Device.dwTime. Only .x is read (:51).
uniform vec4 u_timer;
// pos_decompression_params, r3/common.h:49 - .xy are the horizontal and vertical
// tangent of half the FOV, i.e. the two terms gbuffer_stage.h:128 reconstructs a
// view-space position from: `P = float3(z * (pos2d * pp.zw - pp.xy), z)`.
// ssfx_ao.ps:42 builds P that way and ssfx_ao.ps:97 rebuilds the sample's position
// the same way, so the reconstruction below needs it. R4 feeds it from
// cl_pos_decompress_params (r4.cpp:78-85).
uniform vec4 u_pos_decompression_params;

// SSFX_AO_QUALITY, r4.cpp:1647-1652, the clamp of ps_ssfx_ao_quality to [2,8];
// the shipped value is 4 (xr_ioc_cmd.cpp:516). The reference unrolls the outer
// loop over exactly that many of the 32 hemisphere directions of
// screenspace_common.h:20-33, so the count is a compile-time constant there and
// is spelled out here the same way.
#define SSFX_AO_QUALITY 4

// screenspace_common.h:20-33, the hemisphere direction table, all 32 entries
// verbatim. The reference indexes it with the loop counter (ssfx_ao.ps:82), and
// because of the counter's own spelling (below) the index is not bounded by
// SSFX_AO_QUALITY, so the whole table is kept rather than the four entries
// SSFX_AO_QUALITY = 4 happens to reach.
const vec3 ssfx_hemisphere[32] =
{
    vec3(-0.134,  0.044, -0.825), vec3( 0.045, -0.431, -0.529), vec3(-0.537,  0.195, -0.371),
    vec3( 0.525, -0.397,  0.713), vec3( 0.895,  0.302,  0.139), vec3(-0.613, -0.408, -0.141),
    vec3( 0.307,  0.822,  0.169), vec3(-0.819,  0.037, -0.388), vec3( 0.376,  0.009,  0.193),
    vec3(-0.006, -0.103, -0.035), vec3( 0.098,  0.393,  0.019), vec3( 0.542, -0.218, -0.593),
    vec3( 0.526, -0.183,  0.424), vec3(-0.529, -0.178,  0.684), vec3( 0.066, -0.657, -0.570),
    vec3(-0.214,  0.288,  0.188), vec3(-0.689, -0.222, -0.192), vec3(-0.008, -0.212, -0.721),
    vec3( 0.053, -0.863,  0.054), vec3( 0.639, -0.558,  0.289), vec3(-0.255,  0.958,  0.099),
    vec3(-0.488,  0.473, -0.381), vec3(-0.592, -0.332,  0.137), vec3( 0.080,  0.756, -0.494),
    vec3(-0.638,  0.319,  0.686), vec3(-0.663,  0.230, -0.634), vec3( 0.235, -0.547,  0.664),
    vec3( 0.164, -0.710,  0.086), vec3(-0.009,  0.493, -0.038), vec3(-0.322,  0.147, -0.105),
    vec3(-0.554, -0.725,  0.289), vec3( 0.534,  0.157, -0.250),
};

// screenspace_common_noise.h:9-14 hash33, verbatim.
vec3 hash33(vec3 p3)
{
    p3 = frac(p3 * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yxz + 33.33);
    return frac((p3.xxy + p3.yxx) * p3.zyx);
}

// screenspace_common.h:59 SSFX_is_valid_uv, verbatim.
bool ssfx_is_valid_uv(vec2 value)
{
    return (value.x >= 0.0 && value.x <= 1.0) && (value.y >= 0.0 && value.y <= 1.0);
}

// screenspace_common.h:61-65 SSFX_view_to_uv, verbatim.
vec2 ssfx_view_to_uv(vec3 pos)
{
    vec4 tc = mul(u_mP, vec4(pos, 1.0));
    return (tc.xy / tc.w) * vec2(0.5, -0.5) + 0.5;
}

// common_defines.h:21 SKY_EPS.
#define SKY_EPS 0.001

// common_functions.h:199-201, `is_sky(depth) = step(depth, SKY_EPS)` on the
// branch that has no SKY_DEPTH (the other one, :208-214, keys off a depth of
// SKY_DEPTH instead; the port has no SKY_DEPTH, so the first is the one that
// matches). The reference calls it with a negation at ssfx_ao.ps:110, so it is
// spelled as the predicate it is rather than as the step() it returns - the two
// are the same test, step() having no value HLSL's ! can act on.
bool is_sky(float depth)
{
    return depth <= SKY_EPS;
}

// common_brdf.h:16 MAT_FLORA, the flora material id the tests below classify on
// (ssfx_ao.ps:54, :106), with the 0.04f ellipson ssfx_ao.ps spells inline.
#define MAT_FLORA 0.15
#define MAT_FLORA_ELIPSON 0.04

void main()
{
    // ssfx_ao.ps:31-32, verbatim. R4's I.tc0 is NOT a full-resolution coordinate:
    // this pass's fullscreen quad is filled with p1 = 1/ScaleFactor
    // (r4_rendertarget_phase_ssao.cpp:180-183), so I.tc0 runs over
    // [0, 1/ao_setup.x] and the `* ao_setup.x` there is what recovers the [0,1]
    // texture coordinate every fetch below wants. bgfx hands the pass a
    // v_texcoord0 normalised over the AO target - the same [0, 1/ao_setup.x]
    // R4's VB wrote - so the multiplication is the reference's own; inverting it
    // to `* 1/ao_setup.x` collapses the sampled region into one corner.
    // Pos2D likewise: R4's I.hpos is in AO-target pixels and the reference scales
    // it up to full-resolution pixels, the space pos_decompression_params (a
    // full-resolution half-FOV tangent) is expressed in.
    float2 tc = v_texcoord0 * u_ao_setup.x;
    float2 Pos2D = gl_FragCoord.xy * u_ao_setup.x;

    // ssfx_ao.ps:35-39, the non-MSAA branch of the position fetch: smp_nofilter,
    // i.e. one texel, no filtering. The two attachments of the scene FB are
    // created with point addressing and no mip (bgfxHDR.cpp, the s_hdrGbuf /
    // s_hdrPosition textures), which is the same sampling the reference's
    // smp_nofilter gives the packed G-buffer - and the same taps the occlusion
    // loop below reads at ssfx_ao.ps:94.
    vec4 Pos = texture2D(s_position, tc);
    vec4 ViewPos = texture2D(s_viewpos, tc);

    // ssfx_ao.ps:42-44. P is the view-space position, N the normal and mtl the
    // material, all three out of the same texel the reference reads.
    vec3 P = ViewPos.xyz;
    vec3 N = gbuf_unpack_normal(Pos.xy);
    float mtl = gbuf_unpack_mtl(Pos.w);

    // ssfx_ao.ps:47-48. P.z >= Distance (ssfx_ao_setup2.x) is the range cutoff and
    // P.z <= SKY_EPS drops the sky, which writes no G-buffer at all.
    if (P.z >= u_ao_setup2.x || P.z <= SKY_EPS)
    {
        gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    // ssfx_ao.ps:51, the per-pixel dither read of the jitter sheet at the
    // time-shifted coordinate the noise coordinate builds.
    vec3 ao_noise = texture2D(jitter0, (tc + u_timer.xx) * 100.0).xyz;

    // ssfx_ao.ps:54, MAT_FLORA from the current pixel.
    bool mat_flora = abs(mtl - MAT_FLORA) <= MAT_FLORA_ELIPSON;

    // ssfx_ao.ps:56-58. WeaponFactor is 1.0 in the reference build - the weapon
    // scope has no geometry in this pass - so the HUD multiplier it feeds is 0
    // and the occlusion never darkens the weapon.
    float WeaponFactor = 1.0;
    float HUD_Multiply = clamp(1.0 - WeaponFactor, u_ao_setup2.y, 1.0);

    // ssfx_ao.ps:61-62, the accumulator and the per-sample hash seed.
    float occ = 0.0;
    float Seed = 0.04;

    // ssfx_ao.ps:65, the sample radius in view-space units, and :68 its weapon
    // scaling.
    float radius = 0.1;
    radius *= clamp(1.0 - WeaponFactor, 0.1, 1.0);

    // ssfx_ao.ps:70-116. The reference's inner loop header increments i, not j:
    //
    //   for (int j = 1; j <= 2; i++)      <- ssfx_ao.ps:74
    //
    // so j never changes and the loop is endless as written; what bounds it is
    // the [unroll(2)] attribute above it, which the compiler honours as exactly
    // two iterations, and the [unroll(SSFX_AO_QUALITY)] on the outer loop, which
    // the test i < SSFX_AO_QUALITY then bounds at SSFX_AO_QUALITY passes. The
    // consequence is that the hemisphere index advances by three per outer pass -
    // two from the inner unroll and one from the outer increment - so the kernel
    // reads directions 0, 1, 3, 4, 6, 7 ... and the total it divides by at :119,
    // SSFX_AO_QUALITY * 2, is the two samples per pass rather than the number of
    // samples actually taken. Both the counter behaviour and the divisor are the
    // reference's, kept as they are; the loop below reproduces the counter
    // exactly, so the same directions are read for the same passes.
    for (int i = 0; i < SSFX_AO_QUALITY; ++i)
    {
        for (int j = 1; j <= 2; ++j, ++i)
        {
            vec3 hemi = ssfx_hemisphere[i];

            // ssfx_ao.ps:77-79, the per-sample random direction.
            ao_noise = hash33(vec3(frac(tc.x * Seed), ao_noise.x + Seed, ao_noise.z - Seed));
            ao_noise = ao_noise * 2.0 - 1.0;
            Seed += 0.1031;

            // ssfx_ao.ps:82, the surface normal plus the hemisphere direction
            // scaled by the sample radius, reflected about the normal.
            vec3 sample_rays = reflect(hemi, ao_noise * u_ao_setup.w) + N;

            // ssfx_ao.ps:85, the sample point, at radius * j.
            vec3 occ_pos = P + sample_rays * radius * float(j);

            // ssfx_ao.ps:88-91, its projection and the in-screen test.
            vec2 occ_pos_uv = ssfx_view_to_uv(occ_pos);

            if (ssfx_is_valid_uv(occ_pos_uv))
            {
                // ssfx_ao.ps:94, the depth buffer read at the sample.
                vec4 sample_pos = texture2D(s_position, occ_pos_uv);

                // ssfx_ao.ps:97, the difference between the reconstructed sample
                // position and the one the ray asked for. The reference does NOT
                // read the position buffer back here: it re-runs its own
                // reconstruction, gbuffer_stage.h:128, out of the sampled texel's
                // depth and the Pos2D of the CENTRAL pixel above. The previous
                // port read s_viewpos at occ_pos_uv instead, which also picks up
                // the def_virtualh/2 normal offset the G-buffer writers bake into
                // attachment 1 (gbuf_pack.h:104-117) and which the reference's
                // reconstruction has no term for.
                vec3 diff = float3(sample_pos.z * (Pos2D * u_pos_decompression_params.zw - u_pos_decompression_params.xy), sample_pos.z) - occ_pos;

                // ssfx_ao.ps:100
                float Dist = length(diff);

                // ssfx_ao.ps:103, the occlusion of the tap: how much the sample's
                // own normal faces back along the difference, attenuated by the
                // distance.
                float AO = max(0.0, dot(gbuf_unpack_normal(sample_pos.xy), normalize(diff)) - 0.1)
                    * (1.0 / (1.0 + Dist * 3.0));

                // ssfx_ao.ps:106-107, the flora branch, verbatim. The condition selects WHICH
                // sample is called flora; the ternary inside it does not modify
                // AO at all when WeaponFactor is above zero - it takes AO back
                // unchanged. WeaponFactor is 1.0 in this build (ssfx_ao.ps:56),
                // so the whole statement is a no-op and the flora modulation the
                // `else` arm spells out never runs, exactly as in R4. The
                // previous port had it the other way round and applied the
                // flora curve unconditionally, which is not what the reference
                // computes at WeaponFactor = 1.0.
                if (abs(gbuf_unpack_mtl(sample_pos.w) - MAT_FLORA) <= MAT_FLORA_ELIPSON || mat_flora)
                    AO = WeaponFactor > 0.0 ? AO : (1.0 - smoothstep(0.0, 0.6, Dist)) * u_ao_setup2.z;

                // ssfx_ao.ps:110, the sky contributes nothing.
                AO *= !is_sky(sample_pos.z);

                // ssfx_ao.ps:113
                occ += AO * HUD_Multiply;
            }
        }
    }

    // ssfx_ao.ps:119, the normalisation by the sample count. The reference's
    // unrolled inner loop over-runs its counter by one per outer iteration, so
    // the divisor is not the number of taps taken; it is written as the
    // reference's own expression.
    occ /= float(SSFX_AO_QUALITY * 2);

    // ssfx_ao.ps:122, invert: 1.0 is unoccluded.
    occ = saturate(1.0 - occ);

    // ssfx_ao.ps:125, the intensity.
    occ = pow(occ, u_ao_setup.y * 10.0);

    // ssfx_ao.ps:128, the range fade-out towards Distance.
    float Fadeoff = smoothstep(u_ao_setup2.x * 0.7, u_ao_setup2.x, P.z);
    occ = saturate(occ + Fadeoff);

    // ssfx_ao.ps:134-143, the two projections of the view-space point. The
    // matrices are the frame's own, so current and previous are the same
    // projection applied twice unless the camera moved between the two sets.
    vec4 p_current = mul(u_m_current, vec4(P, 1.0));
    vec4 p_previous = mul(u_m_previous, vec4(P, 1.0));

    vec2 current = p_current.xy / p_current.w;
    vec2 previous = p_previous.xy / p_previous.w;

    // ssfx_ao.ps:146-147, the reprojection offset in the AO target's space.
    vec2 uv_rp = current - previous;
    uv_rp = vec2(uv_rp.x, -uv_rp.y) * 0.5;

    // ssfx_ao.ps:150, the magnitude of the reprojection.
    float vel = distance(current, previous);

    // ssfx_ao.ps:153 and :156-159. The two history attachments are addressed with
    // DIFFERENT scalings in the reference and the difference is real:
    //   ssfx_ao    .Sample(smp_linear, (tc - uv_rp) / ao_setup.x)   <- divided
    //   s_prev_pos .Sample(smp_linear, (tc - uv_rp))                 <- not divided
    //   outoffsrc  any((tc - uv_rp) < 0) + any((tc - uv_rp) > 1)     <- not divided
    // `tc` is already the AO-target [0,1] coordinate (see :31 above), so the
    // undivided form is used verbatim for s_prev_pos and for the bounds test, and
    // the accumulated r2_RT_ssfx_ao history - which r4_rendertarget_phase_ssao.cpp
    // :213-214 copies at FULL resolution - is addressed with the reference's
    // `/ ao_setup.x`. The previous port applied the 1/ao_setup.x factor to all
    // three and inverted the sense of the incoming tc, which cancels only when
    // ao_setup.x == 1 and silently reads the wrong texel otherwise.
    vec2 prev_tc = tc - uv_rp;

    // ssfx_ao.ps:153
    vec4 prev = texture2D(ssfx_ao, prev_tc / u_ao_setup.x);

    // ssfx_ao.ps:156, the previous frame's position.
    vec4 prev_P = texture2D(s_prev_pos, prev_tc);

    // ssfx_ao.ps:159, off-screen in either axis.
    int outoffsrc = int(any(prev_tc < 0.0)) + int(any(prev_tc > 1.0));

    // ssfx_ao.ps:162, the disocclusion: how far the depth moved between frames.
    float docc = abs(1.0 - P.z / prev_P.z);

    // ssfx_ao.ps:165, 0 on the current frame, 1 on the previous one.
    float weight = saturate(0.97 - (vel + float(outoffsrc) + docc));

    // ssfx_ao.ps:168, the temporal mix.
    occ = lerp(occ, prev.w, weight);

    // ssfx_ao.ps:173, the maximum occlusion clamp.
    occ = clamp(occ, u_ao_setup2.w, 1.0);

    // ssfx_ao.ps:176-177, the disocclusion mask, relaxed back towards the
    // history's own mask.
    docc = saturate(docc - 0.05);
    docc = lerp((docc + vel + float(outoffsrc)) * 10.0, prev.r, 0.95);

    // ssfx_ao.ps:179 - the reference's float4(docc, 1, 1, occ).
    gl_FragColor = saturate(vec4(docc, 1.0, 1.0, occ));
}

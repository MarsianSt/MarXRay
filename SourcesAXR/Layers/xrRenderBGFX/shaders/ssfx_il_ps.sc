$input v_texcoord0

#include <bgfx_shader.sh>
#include <gbuf_pack.h>

// Anomaly "SCREEN SPACE SHADERS - UPDATE 21" indirect light, ported 1:1 from
// game_unpacked/shaders/r3/ssfx_il.ps (171 lines) - the shader the reference
// compiles as element 3 of CBlender_ssfx_ao
// (archive_sourse/Layers/xrRenderPC_R4/blender_blur.cpp:264-285, pass
// "stub_screen_space"/"ssfx_il"), drawn by CRenderTarget::phase_ssfx_il at
// r4_rendertarget_phase_ssao.cpp:201 into rt_ssfx_temp2, and the ONE SSFX
// screen-space pass the R4 driver actually reaches: phase_combine calls it at
// r4_rendertarget_phase_combine.cpp:133-135 whenever
// `RImplementation.o.ssfx_il && ps_ssfx_il.y > 0`. (Its sibling
// phase_ssfx_ao is commented out at :125-129, so ssfx_ao_ps.sc stays unbound -
// this port's standalone AO is ssao_calc_ps.sc, driven by phase_ssao.cpp:12-105.)
//
// The only structural change the port makes is where P comes from. The
// reference reconstructs the view-space position out of the packed G-buffer
// (ssfx_il.ps:43, `P = float3(Pos.z * (Pos2D * pos_decompression_params.zw -
// pos_decompression_params.xy), Pos.z)`) and takes the normal and the material
// from the two channels packed beside the depth in that same texel (:44-45).
// This port already keeps the view-space position verbatim in attachment 1 -
// see the gbuf_pack.h block "res.position = ..." and ssao_calc_ps.sc:38-48,
// which is the same substitution - so P is a fetch of attachment 1 and the
// normal / material still come out of the packed channels of attachment 2.
// Every other line is the reference's own expression.

// SSFX_IL_QUALITY, r4.cpp:1639-1641, the sample count of the hemisphere walk.
// It is ps_ssfx_il_quality clamped to [0, 64]; the console range is
// CCC_Integer(16, 64) (xrRender_console.cpp:1412), so 16 is both the default and
// the floor of the reference's own UI. The reference unrolls it ([unroll
// (SSFX_IL_QUALITY)], ssfx_il.ps:68); the constant bound below unrolls the same
// way.
#define SSFX_IL_QUALITY 16

// s_position, r2_RT_P (blender_blur.cpp:268). Attachment 1 of the scene FB,
// which this port fills with the view-space position verbatim.
SAMPLER2D(s_position, 0);
// s_gbuf - the packed half of r2_RT_P (gbuffer_stage.h:97-112): the azimuth /
// elevation normal in .xy and gbuf_pack_hemi_mtl() in .w, read through the same
// gbuf_unpack_* the resolve uses.
SAMPLER2D(s_gbuf, 1);
// s_accumulator, r2_RT_accum (blender_blur.cpp:267) - the light accumulator
// phase_accumulator filled this frame, i.e. the reference r2_RT_accum that
// combine_1.ps:91 also names.
SAMPLER2D(s_accumulator, 2);
// ssfx_ao, r2_RT_ssfx_il (blender_blur.cpp:271) - the PREVIOUS frame's
// unblurred IL. phase_ssfx_il copies rt_ssfx_temp2 into it right after this
// draw (r4_rendertarget_phase_ssao.cpp:210), so the temporal blend at :166 has
// a history to read.
SAMPLER2D(ssfx_ao, 3);
// s_prev_pos, r2_RT_ssfx_prevPos (blender_blur.cpp:275) - the previous frame's
// position target, copied at the end of phase_combine
// (r4_rendertarget_phase_combine.cpp:365-366). Only .z is read, for the
// disocclusion weight at :157.
SAMPLER2D(s_prev_pos, 4);
// jitter0, JITTER(0) (blender_blur.cpp:277) - the same 64x64 point/wrap noise
// the SSAO pass reads (bgfxHDR.cpp EnsureSsaoJitter, r2_types.h:118).
SAMPLER2D(jitter0, 5);

// ao_setup, ssfx_il.ps:16 - Res | Global Int | Vibrance | Blur. The reference
// binds the whole ps_ssfx_il console vector here
// (r4_rendertarget_phase_ssao.cpp:202, xrRender_console.cpp:1413, range
// (8, 10, 3, 6)); .x is the resolution divisor and is the same number
// phase_ssfx_il computes as ScaleFactor at :175.
uniform vec4 u_ao_setup;
// ssfx_il_setup2, ssfx_il.ps:17 - Distance | HUD | Flora | -. Bound by the
// reference's standart-binding recorder (Blender_Recorder_StandartBinding.cpp:
//809 binds ao_setup; the second vector is the companion setting of the same
// group). .x is the render distance, .z the flora strength.
uniform vec4 u_ssfx_il_setup2;
// m_current / m_previous, ssfx_il.ps:19-20 - the current and the previous
// frame's projection, the pair the reprojection at :133/:138 needs. The
// reference reads Matrix_current / Matrix_previous (r4_rendertarget_phase_ssao
// .cpp:203-204).
uniform vec4 u_m_current0;
uniform vec4 u_m_current1;
uniform vec4 u_m_current2;
uniform vec4 u_m_current3;
uniform vec4 u_m_previous0;
uniform vec4 u_m_previous1;
uniform vec4 u_m_previous2;
uniform vec4 u_m_previous3;
// timers, shared/common.h - ssfx_il.ps:52 reads timers.xx (the global time) to
// scroll the noise between frames. The port spells the vector u_timer, the name
// ssfx_ao_ps.sc and ogse_ssss_final_ps.sc already bind it under.
uniform vec4 u_timer;

// MAT_FLORA / MAT_FLORA_ELIPSON, common_brdf.h:16-17, verbatim - the classifier
// ssfx_il.ps:55 and :103 test.
#define MAT_FLORA 0.15f
#define MAT_FLORA_ELIPSON 0.04f

// SKY_EPS, common_defines.h:21, verbatim - the far clip ssfx_il.ps:48 rejects at.
#define SKY_EPS 0.001

// screenspace_common.h:20-33, ssfx_hemisphere[32], verbatim. The reference
// indexes it with the unrolled loop counter (ssfx_il.ps:76); a constant array
// indexed by the same counter is the same selection.
const vec3 ssfx_hemisphere[32] =
{
    vec3(-0.134, 0.044, -0.825), vec3(0.045, -0.431, -0.529), vec3(-0.537, 0.195, -0.371),
    vec3(0.525, -0.397, 0.713), vec3(0.895, 0.302, 0.139), vec3(-0.613, -0.408, -0.141),
    vec3(0.307, 0.822, 0.169), vec3(-0.819, 0.037, -0.388), vec3(0.376, 0.009, 0.193),
    vec3(-0.006, -0.103, -0.035), vec3(0.098, 0.393, 0.019), vec3(0.542, -0.218, -0.593),
    vec3(0.526, -0.183, 0.424), vec3(-0.529, -0.178, 0.684), vec3(0.066, -0.657, -0.570),
    vec3(-0.214, 0.288, 0.188), vec3(-0.689, -0.222, -0.192), vec3(-0.008, -0.212, -0.721),
    vec3(0.053, -0.863, 0.054), vec3(0.639, -0.558, 0.289), vec3(-0.255, 0.958, 0.099),
    vec3(-0.488, 0.473, -0.381), vec3(-0.592, -0.332, 0.137), vec3(0.080, 0.756, -0.494),
    vec3(-0.638, 0.319, 0.686), vec3(-0.663, 0.230, -0.634), vec3(0.235, -0.547, 0.664),
    vec3(0.164, -0.710, 0.086), vec3(-0.009, 0.493, -0.038), vec3(-0.322, 0.147, -0.105),
    vec3(-0.554, -0.725, 0.289), vec3(0.534, 0.157, -0.250),
};

// screenspace_common_noise.h:9-13, hash33, verbatim.
vec3 hash33(vec3 p3)
{
    p3 = frac(p3 * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yxz + 33.33);
    return frac((p3.xxy + p3.yxx) * p3.zyx);
}

// screenspace_common.h:61-65, SSFX_view_to_uv, verbatim. m_P is the projection,
// which the port's predefined u_proj is.
vec2 SSFX_view_to_uv(vec3 Pos)
{
    vec4 tc = mul(u_proj, vec4(Pos, 1.0));
    return (tc.xy / tc.w) * vec2(0.5, -0.5) + 0.5;
}

// screenspace_common.h:59, SSFX_is_valid_uv, verbatim.
bool SSFX_is_valid_uv(vec2 value)
{
    return (value.x >= 0.0 && value.x <= 1.0) && (value.y >= 0.0 && value.y <= 1.0);
}

// screenspace_common.h:103-110, SSFX_get_position, verbatim for the non-MSAA
// branch. The reference's USE_MSAA arm is a Load() on the MSAA target; this
// port runs no MSAA (the whole chain is *_nomsaa), so smp_nofilter Sample() is
// the arm that executes.
vec4 SSFX_get_position(vec2 tc)
{
    return texture2D(s_position, tc);
}

void main()
{
    // ssfx_il.ps:32-33, the coordinate scaled by the resolution divisor.
    vec2 tc = v_texcoord0 * u_ao_setup.x;

    // ssfx_il.ps:37 (the non-MSAA arm) - the packed texel, and out of it the
    // position, the normal and the material.
    vec4 Pos = texture2D(s_position, tc);
    vec4 Gbuf = texture2D(s_gbuf, tc);

    // ssfx_il.ps:43-45. The port's attachment 1 already holds the view-space
    // position (see the header block), so the reference's reconstruction from
    // the projected coordinate and pos_decompression_params collapses to the
    // fetch; the normal and the material are still the packed channels.
    vec3 P = Pos.xyz;
    vec3 N = gbuf_unpack_normal(Gbuf.xy);
    float mtl = gbuf_unpack_mtl(Gbuf.w);

    // ssfx_il.ps:48-49 - beyond the render distance, or the sky.
    if (P.z >= u_ssfx_il_setup2.x || P.z <= SKY_EPS)
    {
        gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    // ssfx_il.ps:52, the per-pixel noise the hemisphere walk is dithered with.
    vec3 ao_noise = texture2D(jitter0, (tc + u_timer.xx) * 100.0).xyz;

    // ssfx_il.ps:55
    bool mat_flora = abs(mtl - MAT_FLORA) <= MAT_FLORA_ELIPSON;

    // ssfx_il.ps:58 - a flora surface aligns the hemisphere to a fake normal.
    // m_V is the view matrix, the port's predefined u_view.
    N.xyz = mat_flora ? mul(u_view, vec3(0.0, 0.25, 0.0)) : N.xyz;

    // ssfx_il.ps:61-66
    vec3 il = vec3(0.0);
    vec4 gain = vec4(1.0);
    float Seed = 0.04;
    float radius = 3.0;

    for (int i = 0; i < SSFX_IL_QUALITY; i++)
    {
        // ssfx_il.ps:71-73
        ao_noise.xyz = hash33(vec3(tc.x + Seed, ao_noise.x + Seed, ao_noise.z - Seed));
        ao_noise.xyz = ao_noise.xyz * 2.0 - 1.0;
        Seed += 0.1031;

        // ssfx_il.ps:76 - reflect the hemisphere direction through the noise
        // and offset by the surface normal.
        vec3 sample_rays = reflect(ssfx_hemisphere[i], ao_noise * 1.5) + N.xyz;

        // ssfx_il.ps:79-82
        vec3 occ_pos = P.xyz + sample_rays * radius;
        vec2 occ_pos_uv = SSFX_view_to_uv(occ_pos);

        // ssfx_il.ps:85
        if (SSFX_is_valid_uv(occ_pos_uv))
        {
            // ssfx_il.ps:88
            vec4 sample_pos = SSFX_get_position(occ_pos_uv);

            // ssfx_il.ps:91-94 - the reference rebuilds the sample's position
            // the same way it built P; with the verbatim attachment the fetch
            // above already is that position.
            vec3 diff = sample_pos.xyz - occ_pos;
            float Dist = length(diff);

            // ssfx_il.ps:97 - intensity, distance falloff.
            float il_intensity = 1.0 - saturate(Dist * 0.066);

            // ssfx_il.ps:100 - the normal at the tap adjusts the intensity.
            il_intensity *= max(0.0, dot(gbuf_unpack_normal(texture2D(s_gbuf, occ_pos_uv).xy), normalize(diff)) + 0.25);

            // ssfx_il.ps:103-104 - flora at the tap fades the contribution.
            bool IsFlora = (abs(gbuf_unpack_mtl(texture2D(s_gbuf, occ_pos_uv).w) - MAT_FLORA) <= MAT_FLORA_ELIPSON) || mat_flora;
            il_intensity *= 1.0 - saturate(IsFlora - u_ssfx_il_setup2.z);

            // ssfx_il.ps:108 (the non-MSAA arm), the light accumulator tap.
            vec3 L = saturate(texture2D(s_accumulator, occ_pos_uv) * 10.0).xyz;

            // ssfx_il.ps:114-115
            il += L.rgb * gain.rgb * il_intensity * 300.0;
            gain.rgb *= 1.0 / (1.0 + il.rgb);
        }
    }

    // ssfx_il.ps:120
    il /= float(SSFX_IL_QUALITY);

    // ssfx_il.ps:123-125 - the fadeout over the last 30% of the render distance.
    float Fadeoff = smoothstep(u_ssfx_il_setup2.x * 0.7, u_ssfx_il_setup2.x, P.z);
    il *= 1.0 - Fadeoff;

    // ---- temporal accumulation, ssfx_il.ps:129-166 ----

    vec4 P4 = vec4(P.xyz, 1.0);

    // The four vectors reassemble the reference's float4x4 m_current /
//    m_previous (ssfx_il.ps:19-20) column-wise, which is the layout bgfx feeds
    // a mat4 in; the reference's own mul(matrix, vector) is the same
    // matrix-times-column the GLSL mul() below is.
    mat4 m_current = mat4(u_m_current0, u_m_current1, u_m_current2, u_m_current3);
    mat4 m_previous = mat4(u_m_previous0, u_m_previous1, u_m_previous2, u_m_previous3);

    // ssfx_il.ps:133-134
    vec4 p_current = mul(m_current, P4);
    vec2 current = p_current.xy / p_current.w;

    // ssfx_il.ps:138-139
    vec4 p_previous = mul(m_previous, P4);
    vec2 previous = p_previous.xy / p_previous.w;

    // ssfx_il.ps:141-142
    vec2 uv_rp = current.xy - previous.xy;
    uv_rp = vec2(uv_rp.x, -uv_rp.y) * 0.5;

    // ssfx_il.ps:145
    float vel = distance(current.xy, previous.xy);

    // ssfx_il.ps:148, the previous frame's IL, resampled at the reprojection.
    vec4 prev = texture2D(ssfx_ao, (tc - uv_rp) / u_ao_setup.x);

    // ssfx_il.ps:151
    vec4 prev_P = texture2D(s_prev_pos, (tc - uv_rp));

    // ssfx_il.ps:154, offscreen?
    int outoffsrc = int(any(lessThan((tc - uv_rp), vec2(0.0)))) + int(any(greaterThan((tc - uv_rp), vec2(1.0))));

    // ssfx_il.ps:157
    float docc = abs(1.0 - P.z / prev_P.z);

    // ssfx_il.ps:160
    float weight = saturate(0.97 - vel - float(outoffsrc));

    // ssfx_il.ps:163
    il = saturate(il - 0.01);

    // ssfx_il.ps:166
    il = lerp(il, prev.rgb, saturate(weight - docc * 0.5));

    // ssfx_il.ps:170
    gl_FragColor = vec4(saturate(il), 1.0);
}

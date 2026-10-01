$input v_texcoord0

#include <bgfx_shader.sh>
#include <gbuf_pack.h>

// Anomaly "SCREEN SPACE SHADERS - UPDATE 20" screen-space reflections, ported
// 1:1 from game_unpacked/shaders/r3/ssfx_ssr.ps (76 lines) with
// screenspace_reflections.h (257 lines) - the shader the reference compiles as
// element 0 of CBlender_ssfx_ssr
// (archive_sourse/Layers/xrRenderPC_R4/blender_blur.cpp:92-116, pass
// "stub_screen_space"/"ssfx_ssr").
//
// STATUS: the shader is ported and compiles, but the R4 tree has NO body for
// CRenderTarget::phase_ssfx_ssr - it is declared at
// r4_rendertarget.h:440 and called at
// r4_rendertarget_phase_combine.cpp:350, and grep "::phase_ssfx_ssr" over
// archive_sourse/**/*.cpp returns nothing. The same is true of
// phase_ssfx_water_waves and phase_ssfx_volumetric_blur. So the reference
// driver code for this pass does not exist and there is nothing to bind this
// .sc to 1:1; see the task report. Everything below is the shader half only.
//
// The one structural change the port makes is where P comes from: the reference
// reconstructs it from the packed G-buffer
// (ssfx_ssr.ps:34, `P = float3(Pos.z * (Pos2D * pos_decompression_params.zw -
// pos_decompression_params.xy), Pos.z)`), while this port keeps the view-space
// position verbatim in attachment 1 (gbuf_pack.h, ssao_calc_ps.sc:38-48), so P
// is that fetch. The normal and the material are still the packed channels, and
// P.w - the material - is carried explicitly into the P float4 the reference
// builds at ssfx_ssr.ps:42.

// q_ssr_steps, screenspace_reflections.h:22-30, verbatim. G_SSR_QUALITY is the
// engine global dt_ssr_samp pasted in as a define at r4.cpp:1436-1441; the
// global has no visible default in this tree, so the tier 0 row is used - the
// cheapest of the six and the one with no binary-search arm
// (screenspace_reflections.h:94), which the default build never compiles.
#define G_SSR_QUALITY 0
#define SSFX_SSR_STEP_X 8
#define SSFX_SSR_STEP_Y 72

// settings_screenspace_SSR.h, verbatim - all six are #defines there, not
// uniforms, so they stay literals here.
#define G_SSR_VERTICAL_SCREENFADE 4.0
#define G_SSR_MAX_INTENSITY 0.5
#define G_SSR_FLORA_INTENSITY 0.2
#define G_SSR_WEAPON_MAX_LENGTH 1.3
#define G_SSR_WEAPON_RAIN_FACTOR 0.2
#define G_SSR_FALLOFF_RATE 0.15

// MAT_FLORA / MAT_FLORA_ELIPSON, common_brdf.h:16-17; SKY_EPS,
// common_defines.h:21. Verbatim.
#define MAT_FLORA 0.15
#define MAT_FLORA_ELIPSON 0.04
#define SKY_EPS 0.001

// s_position, r2_RT_P (blender_blur.cpp:95) - attachment 1 here.
SAMPLER2D(s_position, 0);
// s_gbuf - the packed half of r2_RT_P (gbuffer_stage.h:97-112), the normal in
// .xy and gbuf_pack_hemi_mtl() in .w.
SAMPLER2D(s_gbuf, 1);
// s_diffuse, r2_RT_albedo (blender_blur.cpp:96). Only .a is read, the gloss
// (ssfx_ssr.ps:27).
SAMPLER2D(s_diffuse, 2);
// ssr_image, r2_RT_ssfx (blender_blur.cpp:98) - the PREVIOUS frame's SSR
// result, for the temporal blend at ssfx_ssr.ps:46/:69.
SAMPLER2D(ssr_image, 3);
// s_rimage, $user$generic_temp (blender_blur.cpp:100) - the scene image
// SSFX_get_image samples at the hit coordinate (screenspace_reflections.h:
// 198).
SAMPLER2D(s_rimage, 4);
// blue_noise, shaders\blue_noise (blender_blur.cpp:103), the per-pixel ray
// jitter (screenspace_reflections.h:48-50).
SAMPLER2D(blue_noise, 5);
// sky_s0 / sky_s1, tex_sky0 / tex_sky1 (effects_water.s:21-22), the skybox
// base of the reflection. R4 declares them TextureCube
// (screenspace_common.h:41-42) and this is the arm that reads them
// (screenspace_common.h:253-254); stages 6/7 are the slots blender_blur.cpp
// reserved for the skybox pair.
SAMPLERCUBE(sky_s0, 6);
SAMPLERCUBE(sky_s1, 7);

// ssr_setup, screenspace_reflections.h:16 - Res | Blur | Temporal | Noise.
// The reference binds the ps_ssfx_ssr console vector
// (xrRender_console.cpp:1409, default {1, 0.25, 0, 0}, range (2, 1, 1, 1)).
uniform vec4 u_ssr_setup;
// ssfx_ssr_2, screenspace_reflections.h:17 - Intensity | Sky | Weapon | Max
// Weapon (xrRender_console.cpp:1410, default {0, 0, 0, 0}).
uniform vec4 u_ssfx_ssr_2;
// ssfx_is_underground, screenspace_reflections.h:18 - .x gates the skybox base.
uniform vec4 u_ssfx_is_underground;
// reflections_distance.x, screenspace_reflections.h:146 - the distance the
// gloss falloff starts at.
uniform vec4 u_reflections_distance;
// fog_params, common.h - .x the fog start, .w the 1/density scale
// (screenspace_reflections.h:204, :253).
uniform vec4 u_fog_params;
// rain_params.y, screenspace_reflections.h:237 - the rain intensity the weapon
// reflections are boosted by.
uniform vec4 u_rain_params;
// m_current / m_previous, ssfx_ssr.ps:11-12 - the projection pair the temporal
// accumulation at :49-63 needs.
uniform vec4 u_m_current0;
uniform vec4 u_m_current1;
uniform vec4 u_m_current2;
uniform vec4 u_m_current3;
uniform vec4 u_m_previous0;
uniform vec4 u_m_previous1;
uniform vec4 u_m_previous2;
uniform vec4 u_m_previous3;
// timers.x, screenspace_reflections.h:48 - the global time, scrolled into the
// blue-noise coordinate. The port spells it u_timer.
uniform vec4 u_timer;

// sky_color, shared/common.h:58 - .rgb the sky colour, .w the sky rotation
// (screenspace_common.h:248/:256).
uniform vec4 u_sky_color;
// L_ambient, shared/common.h:39 - .w the skybox lerp factor
// screenspace_common.h:256 reads. hmodel_ps.sc binds the same value as
// u_ambient.
uniform vec4 u_ambient;
// screen_res, common.h - screenspace_reflections.h:49 scales the blue-noise
// coordinate by the aspect ratio. The port binds it under the same name
// ssfx_bloom_combine_ps.sc / ssfx_bloom_flares_ps.sc use.
uniform vec4 screen_res;
// RayTrace, screenspace_common.h:47-55, verbatim.
struct RayTrace
{
    vec2 r_pos;
    vec2 r_step;
    vec2 r_start;
    float r_length;
    float z_start;
    float z_end;
};

// screenspace_common.h:61-65, SSFX_view_to_uv, verbatim (m_P -> u_proj).
vec2 SSFX_view_to_uv(vec3 Pos)
{
    vec4 tc = mul(u_proj, vec4(Pos, 1.0));
    return (tc.xy / tc.w) * vec2(0.5, -0.5) + 0.5;
}

// screenspace_common.h:94-101, SSFX_get_depth, the non-MSAA arm.
float SSFX_get_depth(vec2 tc)
{
    return texture2D(s_position, tc).z;
}

// screenspace_common.h:112-119, SSFX_get_image, the non-MSAA arm.
vec3 SSFX_get_image(vec2 tc)
{
    return texture2D(s_rimage, tc).rgb;
}

// screenspace_common.h:121-143, SSFX_ray_init, verbatim.
RayTrace SSFX_ray_init(vec3 ray_start_vs, vec3 ray_dir_vs, float ray_max_dist, int ray_steps, float noise)
{
    RayTrace rt;

    vec3 ray_end_vs = ray_start_vs + ray_dir_vs * ray_max_dist;

    rt.z_start = ray_start_vs.z;
    rt.z_end = ray_end_vs.z;

    rt.r_start = SSFX_view_to_uv(ray_start_vs);
    vec2 ray_end = SSFX_view_to_uv(ray_end_vs);

    vec2 ray_diff = ray_end - rt.r_start;
    rt.r_step = ray_diff / float(ray_steps);
    rt.r_length = length(ray_diff);

    rt.r_pos = rt.r_start + rt.r_step * noise;

    return rt;
}

// screenspace_common.h:145-153, SSFX_ray_intersect, verbatim.
vec3 SSFX_ray_intersect(RayTrace Ray)
{
    float len = length(Ray.r_pos - Ray.r_start);
    float alpha = len / Ray.r_length;
    float depth_ray = (Ray.z_start * Ray.z_end) / lerp(Ray.z_end, Ray.z_start, alpha);
    float depth_scene = SSFX_get_depth(Ray.r_pos);

    return vec3(depth_ray.x - depth_scene, depth_scene, len);
}

// screenspace_common.h:79-92, SSFX_yaw_vector, verbatim. HLSL sincos has no
// single GLSL/SPIR-V spelling, so the pair is written out; s = sin(Rot),
// c = cos(Rot), and m_V is not involved.
vec3 SSFX_yaw_vector(vec3 Vec, float Rot)
{
    float s = sin(Rot);
    float c = cos(Rot);

    // y-axis rotation matrix
    mat3 rot_mat = mat3(
        c, 0.0, s,
        0.0, 1.0, 0.0,
        -s, 0.0, c
    );
    return mul(rot_mat, Vec);
}

// screenspace_common.h:246-257, SSFX_calc_sky, verbatim. This is the arm that
// actually compiles: screenspace_reflections.h:188-192 guards the env variant
// with `#ifdef G_SSR_CHEAP_SKYBOX`, and settings_screenspace_SSR.h:12 has that
// define commented out, so the `#else` arm - this one - is the live path.
vec3 SSFX_calc_sky(vec3 dir)
{
    dir = SSFX_yaw_vector(dir, -u_sky_color.w); // Sky rotation

    dir.y = (dir.y - max(cos(dir.x) * 0.65, cos(dir.z) * 0.65)) * 2.1; // Fix perspective
    dir.y -= -0.35; // Altitude

    vec3 sky0 = textureCube(sky_s0, dir).xyz;
    vec3 sky1 = textureCube(sky_s1, dir).xyz;

    return saturate(u_sky_color.xyz * 3.0) * lerp(sky0, sky1, u_ambient.w);
}

// screenspace_reflections.h:42-139, SSFX_ssr_fast_ray, verbatim for the
// G_SSR_QUALITY tier above (the [unroll] and the SV_SAMPLEINDEX are the
// reference's spellings of what the constant bound does here).
vec4 SSFX_ssr_fast_ray(vec3 ray_start_vs, vec3 ray_dir_vs, vec2 tc)
{
    vec2 sky_tc = vec2(0.0);
    vec2 behind_hit = vec2(0.0);

    // screenspace_reflections.h:48-50
    vec2 uv_noise = tc + u_timer.x * float(u_ssr_setup.w > 0.0);
    uv_noise.x *= screen_res.x / screen_res.y;
    float noise = texture2D(blue_noise, uv_noise).x * u_ssr_setup.w * 0.1;

    // :53
    RayTrace ssr_ray = SSFX_ray_init(ray_start_vs, ray_dir_vs, 150.0, SSFX_SSR_STEP_X, 1.0);

    // :56
    float ori_x = ssr_ray.r_step.x;

    // :59
    float ray_depthstart = SSFX_get_depth(ssr_ray.r_start);

    vec2 ray_check = vec2(0.0);

    for (int i = 0; i < SSFX_SSR_STEP_X; i++)
    {
        // :68-69 - off the top or the bottom, give up.
        if (ssr_ray.r_pos.y < 0.0 || ssr_ray.r_pos.y > 1.0)
            return vec4(0.0);

        // :72-77 - the horizontal mirror of the screen border.
        if (ssr_ray.r_pos.x < 0.0 || ssr_ray.r_pos.x > 1.0)
        {
            ssr_ray.r_pos -= ssr_ray.r_step;
            ssr_ray.r_step.x = -ssr_ray.r_step.x;
            ssr_ray.r_pos += ssr_ray.r_step;
        }

        // :80
        ray_check = SSFX_ray_intersect(ssr_ray);

        // :83-86 - the sampled depth is neither weapon nor sky.
        bool NoWpnSky = ray_check.y > 1.3;
        ray_check.x *= float(NoWpnSky);

        // :89-120 - the ray hit something in front of itself.
        if (ray_check.x > 0.0)
        {
            if (ray_check.x <= float(SSFX_SSR_STEP_Y))
                return vec4(ssr_ray.r_pos, ray_check.y, 0.0);

            // The one binary-search arm, screenspace_reflections.h:94-118, is
            // inside `#if G_SSR_QUALITY > 2` and is not compiled at the tier
            // above.
        }
        else
        {
            // :123-130
            if (ray_check.y <= SKY_EPS)
                sky_tc = ssr_ray.r_pos;

            behind_hit = ssr_ray.r_pos;
            behind_hit *= float((ray_depthstart - 2.0 < ray_check.y) && NoWpnSky);
        }

        // :134
        ssr_ray.r_pos += ssr_ray.r_step * (1.0 + noise * (1.0 - smoothstep(0.0, float(SSFX_SSR_STEP_X) * 0.33, float(i))));
    }

    return vec4(behind_hit, ray_check.y, sky_tc.y);
}

// screenspace_reflections.h:142-257, SSFX_ScreenSpaceReflections, verbatim.
// The `inout float4 color` of the reference is the ssr_result the caller owns;
// it is written in one go at :256, so the port passes it in as before and reads
// it back through the caller's variable.
void SSFX_ScreenSpaceReflections(vec2 tc, vec4 P, vec3 N, float gloss, inout vec4 color)
{
    // :146-154 - the distance falloff on the gloss.
    if (P.z > u_reflections_distance.x)
    {
        float distance_to_camera = P.z - u_reflections_distance.x;
        float falloff_factor = exp(-distance_to_camera * G_SSR_FALLOFF_RATE);
        gloss *= falloff_factor;
    }

    // :156-158 - the material tests. P.w is the material id
    // (screenspace_reflections.h:157 compares it against 0.95, the terrain
    // xmaterial of gbuf_pack.h).
    bool m_terrain = abs(P.w - 0.95) <= 0.02;
    bool m_flora = abs(P.w - MAT_FLORA) <= MAT_FLORA_ELIPSON;

    // :161
    float refl_power = gloss;

    // :164-165 - incident and reflected.
    vec3 inVec = normalize(P.xyz);
    vec3 reVec = reflect(inVec, N);

    // :168-170 - into world space for the skybox / fresnel.
    vec3 nw = mul(u_invView, N).xyz;
    vec3 v2point = mul(u_invView, inVec).xyz;
    vec3 v2reflect = reflect(v2point, nw);

    // :173-175
    float fresnel = saturate(dot(v2reflect, v2point));
    float fresnel_amount = pow(fresnel, 3.0);
    refl_power *= fresnel_amount;

    // :177-181
    vec4 hit_uv = vec4(0.0);
    if (refl_power > 0.02)
        hit_uv = SSFX_ssr_fast_ray(P.xyz, reVec, tc);

    vec3 refl_ray;
    vec3 reflection = vec3(0.0);
    vec2 uvcoor = vec2(0.0);

    // :188-192. G_SSR_CHEAP_SKYBOX is commented out in
    // settings_screenspace_SSR.h:12, so the #else arm runs - SSFX_calc_sky
    // (screenspace_common.h:246-257), not SSFX_calc_env.
    reflection = SSFX_calc_sky(v2reflect) * u_ssfx_ssr_2.y * float(u_ssfx_is_underground.x == 0.0);

    // :195-211
    if (all(notEqual(hit_uv.xy, vec2(0.0))))
    {
        refl_ray = SSFX_get_image(hit_uv.xy);
        uvcoor = hit_uv.xy;

        float refl_fog = 1.0 - saturate(length(vec3(inVec.x, inVec.y, hit_uv.z)) * u_fog_params.w + u_fog_params.x);
        float HitFade = saturate(hit_uv.y * refl_fog * refl_fog * G_SSR_VERTICAL_SCREENFADE);

        reflection = lerp(reflection, refl_ray, HitFade);
    }
    else
    {
        refl_power = gloss * fresnel_amount;
        uvcoor = vec2(0.0, hit_uv.w);
    }

    // :222
    float ray_fade = saturate(saturate(uvcoor.y * G_SSR_VERTICAL_SCREENFADE) + float(m_terrain));

    // :225
    refl_power *= m_flora ? G_SSR_FLORA_INTENSITY : 1.0;

    // :228-231
    float WeaponFactor = smoothstep(G_SSR_WEAPON_MAX_LENGTH - 0.2, G_SSR_WEAPON_MAX_LENGTH, length(P.xyz));
    WeaponFactor = saturate(WeaponFactor + float(m_terrain));

    // :234
    float main_clamp = clamp(refl_power * u_ssfx_ssr_2.x, 0.0, G_SSR_MAX_INTENSITY);

    // :237
    float rain_extra = G_SSR_WEAPON_RAIN_FACTOR * u_rain_params.y;

    // :240. G_SSR_WEAPON_REFLECT_ONLY_WITH_RAIN is commented out in
    // settings_screenspace_SSR.h, so :243 does not compile.
    float wpn_clamp = clamp((refl_power + rain_extra) * u_ssfx_ssr_2.z, 0.0, u_ssfx_ssr_2.w + rain_extra);

    // :247
    refl_power = lerp(wpn_clamp, main_clamp, WeaponFactor);

    // :250
    refl_power *= ray_fade;

    // :253
    float fog = 1.0 - saturate(length(P.xyz) * u_fog_params.w + u_fog_params.x);

    // :256
    color = vec4(reflection, refl_power * fog * fog);
}

void main()
{
    // ssfx_ssr.ps:21-22
    vec2 tc = v_texcoord0 * u_ssr_setup.x;

    // ssfx_ssr.ps:26-27 (the non-MSAA arm) - the position texel and the gloss
    // out of the albedo's alpha.
    vec4 Pos = texture2D(s_position, tc);
    float gloss = texture2D(s_diffuse, tc).a;

    // ssfx_ssr.ps:34-36. See the header block: P is the verbatim attachment 1.
    vec3 P = Pos.xyz;
    vec4 Gbuf = texture2D(s_gbuf, tc);
    vec3 N = gbuf_unpack_normal(Gbuf.xy);
    float mtl = gbuf_unpack_mtl(Gbuf.w);

    // ssfx_ssr.ps:39-42
    vec4 ssr_result = vec4(0.0);
    SSFX_ScreenSpaceReflections(v_texcoord0, vec4(P, mtl), N, gloss, ssr_result);

    // ---- accumulation, ssfx_ssr.ps:44-69 ----

    // :46
    vec3 prev = texture2D(ssr_image, v_texcoord0).xyz;

    // :49-53
    vec4 P4 = vec4(P, 1.0);
    mat4 m_current = mat4(u_m_current0, u_m_current1, u_m_current2, u_m_current3);
    vec4 p_current = mul(m_current, P4);
    vec3 current = p_current.xyz / p_current.w;

    // :56-57
    mat4 m_previous = mat4(u_m_previous0, u_m_previous1, u_m_previous2, u_m_previous3);
    vec4 p_previous = mul(m_previous, P4);
    vec3 previous = p_previous.xyz / p_previous.w;

    // :60
    float depth = 1.0 - abs(current.z / previous.z) * u_ssr_setup.z;

    // :63
    float vel = distance(current.xy, previous.xy) * 100.0;

    // :66
    float weight = 1.0 - saturate(vel + depth);

    // :69
    ssr_result.rgb = lerp(ssr_result.rgb, prev, weight);

    // :73
    ssr_result.rgb *= float(ssr_result.a > 0.0);

    // :75
    gl_FragColor = vec4(ssr_result);
}

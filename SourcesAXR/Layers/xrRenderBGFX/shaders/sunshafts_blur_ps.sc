$input v_texcoord0

#include <bgfx_shader.sh>

// 1:1 with game_unpacked/shaders/r3/ogse_sunshafts_blur.ps, elements 1-3 of
// CBlender_sunshafts (blender_ss_sunshafts.cpp:24-44: s_sun_shafts ping-pong
// r2_RT_sunshafts0/1, smp_rtlinear). Runs three times from phase_sunshafts with
// c_sunshafts.z = 1.0 / 0.7 / 0.3 (r4_rendertarget_phase_ss_sunshafts.cpp:71/96/121).
// SUNSHAFTS_QUALITY is the r4.cpp:1352-1359 shader define fed from ps_r_sun_shafts;
// the port has no shader-define path (BuildProgram compiles the .sc as is), so the
// same quality ladder arrives in u_quality and the loop bound NUM is the same float
// num_iter * SS_LENGTH * 0.2 the reference compares against. SS_LENGTH = 1.0,
// FARPLANE = 180.0 (ogse_functions.h:7, ogse_config.h:30).
SAMPLER2D(s_sun_shafts, 0);
// x - exposure, y - density, z - sample size, w - radius.
uniform vec4 c_sunshafts;
// World-space sun direction (L_sun_dir_w), view-space eye ray (eye_direction).
uniform vec4 u_sunDirW;
uniform vec4 u_eyeDir;
uniform vec4 u_sunPosScreen;
// Sun screen position: proj_to_screen(mul(m_VP, sun_pos_world)) / w, computed on
// the CPU out of Device.mFullTransform with Fmatrix::transform (the same row-major
// multiply the HLSL mul performs), because the port carries matrices to bgfx in
// the backend's own layout and must not reinterpret them here.
// x - width, y - height, z - 1/width, w - 1/height (screen_res).
uniform vec4 u_screenRes;
// SUN_SHAFTS_QUALITY ladder value (ps_r_sun_shafts while the pass runs).
uniform vec4 u_quality;

void main()
{
    float num_iter;
    if (u_quality.x < 0.5) { num_iter = 1.0; }
    else if (u_quality.x < 1.5) { num_iter = 25.0; }
    else if (u_quality.x < 2.5) { num_iter = 35.0; }
    else if (u_quality.x < 3.5) { num_iter = 45.0; }
    else { num_iter = 55.0; }
    float _length = 1.0 * 0.2;
    float NUM = num_iter * _length;

    vec2 tc = v_texcoord0;

    // The sun screen position; the world-space distance (FARPLANE 180.0 over the
    // sun direction) and the m_VP projection live in u_sunPosScreen (see above).
    // sun-pixel vector
    vec2 sun_vec_screen = u_sunPosScreen.xy - tc;

    float angle_cos = dot(-u_eyeDir.xyz, normalize(u_sunDirW.xyz));
    float fAspectRatio = 1.333 * u_screenRes.y / u_screenRes.x;
    float ray_fade = saturate(saturate(angle_cos) * saturate(1.0 - saturate(length(sun_vec_screen * vec2(1.0, fAspectRatio)) / (1.0 * c_sunshafts.w))));

    vec4 depth = texture2D(s_sun_shafts, tc);

    sun_vec_screen *= angle_cos * c_sunshafts.z * c_sunshafts.y * _length;

    vec4 accum = depth;

    for (int i = 1; float(i) < NUM; i++)
    {
        tc += sun_vec_screen;
        depth = texture2D(s_sun_shafts, tc);
        accum.xyz += depth.xyz * (1.0 - float(i) / NUM);
    }
    accum /= NUM;

    vec4 Color = accum * 2.0 * vec4(vec3(ray_fade), 1.0);
    Color.w += (saturate(angle_cos * 0.1 + 0.9) - 0.99999);
    gl_FragColor = Color;
}

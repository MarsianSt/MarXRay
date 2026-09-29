$input v_texcoord0

#include <bgfx_shader.sh>

// 1:1 with game_unpacked/shaders/r3/ogse_sunshafts_final.ps, element 4 of
// CBlender_sunshafts (blender_ss_sunshafts.cpp:45-56: s_position = r2_RT_P,
// s_sun_shafts = r2_RT_sunshafts1, s_image = r2_RT_generic0, jitter(C),
// smp_nofilter / smp_rtlinear). Writes the combined image over s_image into
// rt_Generic, copied to rt_Generic_0 (r4_rendertarget_phase_ss_sunshafts.cpp:136-159).
// The commented-out blendSoftLight call and the unread `len` local of the reference
// are dead code and are not carried over; every executed line below matches.
// SS_* constants are ogse_config.h:27-34 (SS_DUST on, SS_INTENSITY 1.0,
// SS_DUST_SPEED 0.4, SS_DUST_INTENSITY 2.0, SS_DUST_DENSITY 1.0, SS_DUST_SIZE 0.7).
// u_screenParams is ogse_c_screen (binder_screen_params: fFOV, fASPECT,
// tan(fov/2), far_plane * 0.75); u_time is timers.x = Device.fTimeGlobal.
SAMPLER2D(s_position, 0);
SAMPLER2D(s_sun_shafts, 1);
SAMPLER2D(s_image, 2);
SAMPLER2D(jitter0, 3);
SAMPLER2D(jitter1, 4);
SAMPLER2D(s_noise, 5);
// x - exposure, y - density (c_sunshafts).
uniform vec4 c_sunshafts;
// World-space sun direction (L_sun_dir_w), eye-space sun direction (L_sun_dir_e),
// sun color (L_sun_color). The sun screen position (proj_to_screen(mul(m_VP,
// sun_pos_world)) / w) arrives precomputed in u_sunPosScreen - see the note in
// sunshafts_blur_ps.sc.
uniform vec4 u_sunDirW;
uniform vec4 u_sunDirE;
uniform vec4 u_sunColor;
uniform vec4 u_sunPosScreen;
// x - width, y - height, z - 1/width, w - 1/height (screen_res).
uniform vec4 u_screenRes;
uniform vec4 u_screenParams;
uniform vec4 u_time;
uniform vec4 u_quality;

void main()
{
    // sun-pixel vector out of the precomputed sun screen position (see above).
    vec2 sun_vec_screen = normalize(u_sunPosScreen.xy - v_texcoord0);

    vec4 cSunShafts = texture2D(s_sun_shafts, v_texcoord0);
    if (u_quality.x > 1.5)
    {
        cSunShafts *= 0.5;
        cSunShafts += texture2D(s_sun_shafts, v_texcoord0 + sun_vec_screen.yx * u_screenRes.zw) * 0.25;
        cSunShafts += texture2D(s_sun_shafts, v_texcoord0 - sun_vec_screen.yx * u_screenRes.zw) * 0.25;
    }
    vec3 img = texture2D(s_image, v_texcoord0).xyz;

    float dust_size = 8.0 / 0.7;
    vec3 jit;
    vec2 jtc = v_texcoord0;
    vec2 sun_dir_e = u_sunDirE.xy;
    sun_dir_e /= sin(u_screenParams.y);
    sun_dir_e *= u_screenParams.x;

    jtc.x += sun_dir_e.x;
    jtc.y -= sun_dir_e.y;
    jtc.x = (jtc.x > 1.0) ? (jtc.x - 1.0) : jtc.x;
    jtc.y = (jtc.y < 0.0) ? (1.0 - jtc.y) : jtc.y;

    jit.x = texture2D(jitter0, vec2(jtc.x, jtc.y + u_time.x * 0.01 * 0.4) * dust_size).x;
    jit.y = texture2D(jitter1, vec2(jtc.x + u_time.x * 0.01 * 0.4, jtc.y) * dust_size).y;
    jit.z = texture2D(s_noise, jtc).x;
    jit.z = saturate(jit.z + 1.0 - 1.0);

    float dust = saturate(jit.x * jit.y * jit.z);
    dust *= 2.0;

    float dep = texture2D(s_position, v_texcoord0).z;
    dust = lerp(0.0, dust, (1.0 - saturate(dep * 0.2)) * (1.0 - saturate(step(abs(dep - 10000.0), 0.001))));
    dust += 1.0;

    vec3 Color = img + cSunShafts.xyz * u_sunColor.xyz * (1.0 - img) * 1.0 * c_sunshafts.x * dust;
    gl_FragColor = vec4(Color, 1.0);
}

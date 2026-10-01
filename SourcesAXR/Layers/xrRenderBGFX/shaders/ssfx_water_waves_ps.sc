$input v_texcoord0

#include <bgfx_shader.sh>

// The water waves phase of the Anomaly "SCREEN SPACE SHADERS - UPDATE 21", ported
// 1:1 from game_unpacked/shaders/r3/ssfx_water_waves.ps (30 lines) - the shader
// the reference compiles as element 2 of CBlender_ssfx_volumetric_blur
// (archive_sourse/Layers/xrRenderPC_R4/blender_blur.cpp:198-205), on pass
// "stub_screen_space".
//
// NOTE: as with ssfx_volumetric_blur_ps.sc there is no reference driver to bind
// this to - CRenderTarget::phase_ssfx_water_waves is declared at
// r4_rendertarget.h:444 and called at r4_rendertarget_phase_combine.cpp:352, but
// grep "::phase_ssfx_water_waves" over archive_sourse/**/*.cpp returns no body.
// Its single input is the tiling texture "shaders\water_height" (blender_blur.cpp:202),
// bound as water_waves, and its output is rt_ssfx_water_waves
// (r4_rendertarget.cpp:549, a 512x512 A8R8G8B8 copy of r2_RT_blur_8) that
// water.ps:127 samples through SSFX_calc_sky's cube pair.

// water_waves, shaders\water_height (blender_blur.cpp:202).
SAMPLER2D(water_waves, 0);

// wind_setup, ssfx_water_waves.ps:13 - only .x is read, the scroll phase of the
// two taps.
uniform vec4 u_wind_setup;
// wind_params, ssfx_water_waves.ps:14 - .y the wind intensity
// (screenspace_wind.h:9 declares the same vector).
uniform vec4 u_wind_params;

void main()
{
    // ssfx_water_waves.ps:19-20
    float Wind_Int = saturate(u_wind_params.y * 0.2);
    float TimeSpeed = clamp(0.67 * Wind_Int, 0.1, 0.67);

    // ssfx_water_waves.ps:22-24 - the two scrolling coordinates. The reference
    // packs the second tap into .wz, i.e. its (x, y) live in (Tc.z, Tc.w).
    vec4 Tc = vec4(0.0);
    Tc.xy = v_texcoord0 + u_wind_setup.xx * vec2(0.065, 0.445) * TimeSpeed;
    Tc.wz = v_texcoord0 - u_wind_setup.xx * vec2(0.105, 0.241) * TimeSpeed;

    // ssfx_water_waves.ps:26-27 - the red channel of one tap and the blue of the
    // other.
    float Wave_01 = texture2D(water_waves, Tc.xy).r;
    float Wave_02 = texture2D(water_waves, Tc.zw).b;

    // ssfx_water_waves.ps:29
    gl_FragColor = vec4(max(vec3(Wave_01), vec3(Wave_02)), 1.0);
}

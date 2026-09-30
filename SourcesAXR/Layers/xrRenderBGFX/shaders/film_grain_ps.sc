$input v_texcoord0

#include <bgfx_shader.sh>

// 1:1 with game_unpacked/shaders/r3/film_grain.ps - the pass AXR runs between the
// two combine phases as phase_film_grain (rendertarget_phase_film_grain.cpp:44,
// blender_film_grain.cpp:17), scaling the combine low channel in place in
// rt_Generic_0, i.e. the same window vignette_ps.sc works in. It is its own
// element in R4, so it is its own .sc here. The R_FLAG_FILM_GRAIN gate lives in
// the blender (xrRender_console.cpp:1160 "r4_film_grain", off in every
// rspec_*.ltx:34), not in the shader.

// game_unpacked/shaders/r3/common.h - s_image = r2_RT_generic0.
SAMPLER2D(s_image, 0);
// timers.x = Device.fTimeGlobal (film_grain.ps:12). STATIC_FILM_GRAIN is not
// defined in the AXR build, so the animated branch is the only one.
uniform vec4 u_ppTime;

void main()
{
    // film_grain.ps:5  float2 uv = I.hpos.xy * screen_res.zw - the 0..1 quad
    // coord, which is exactly the interpolated screen-space uv here.
    vec2 uv = v_texcoord0;
    // film_grain.ps:7
    vec4 color = texture2D(s_image, uv);

    // film_grain.ps:9
    float strength = 16.0;
    // film_grain.ps:11-15, the STATIC_FILM_GRAIN branch is not taken in this build.
    float time = u_ppTime.x;

    // film_grain.ps:16-20
    float x = (uv.x + 4.0) * (uv.y + 4.0) * (time * 10.0);
    float grain = (mod((mod(x, 13.0) + 1.0) * (mod(x, 123.0) + 1.0), 0.01) - 0.005) * strength;
    grain = 1.0 - grain;

    // film_grain.ps:22-24 - the sampled alpha rides through unchanged (it is not
    // read downstream either, combine_2_naa.ps:167 rewrites it).
    color = color * grain;
    gl_FragColor = color;
}

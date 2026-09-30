$input v_texcoord0

#include <bgfx_shader.sh>

// This is NOT part of combine_1 or combine_2. It is the pair of screen-space passes
// R4 runs between them (r4_rendertarget_phase_combine.cpp:478-487):
//   PhaseVignette()   - r3/vignette.ps, s_image = r2_RT_generic0
//   phase_film_grain()- r3/film_grain.ps, s_image = r2_RT_generic0 (blender_film_grain.cpp:17)
// Both scale the combine_1 low channel in place, ahead of the bloom add, which is
// where the fused port had them; they stay one pass here, gated by the same flags
// (R_FLAG_VIGNETTE / R_FLAG_FILM_GRAIN), both default off
// (xrRender_console.cpp:363-367), so with the defaults this pass does nothing and
// combine_2 can read the combine_1 target directly.

// game_unpacked/shaders/r3/common.h - the shared s_image of both passes,
// r2_RT_generic0 (blender_combine.cpp:59/:65).
SAMPLER2D(s_image, 0);
// Post-screen switches (xrRender_console.cpp:363-367): x = R_FLAG_VIGNETTE,
// y = R_FLAG_FILM_GRAIN.
uniform vec4 u_ppFlags;
// timers.x = Device.fTimeGlobal for the film grain (film_grain.ps:12, no
// STATIC_FILM_GRAIN in the AXR build).
uniform vec4 u_ppTime;

void main()
{
    vec2 tc = v_texcoord0;

    // r3/vignette.ps:5-6, the Load of s_image and the radial darkening. Spelled as
    // length() because this pass has no `distance` local to shadow the intrinsic.
    vec3 col = texture2D(s_image, tc).rgb;
    if (u_ppFlags.x > 0.5)
        col *= 1.4 - 1.4 * saturate(length(tc - vec2(0.5, 0.5)));

    // r3/film_grain.ps:9-22. uv = hpos * screen_res.zw is the 0..1 quad coord, i.e.
    // tc. Off by default, so the grain clock rides u_ppTime.x only when the flag is set.
    if (u_ppFlags.y > 0.5)
    {
        float gx = (tc.x + 4.0) * (tc.y + 4.0) * (u_ppTime.x * 10.0);
        float grain = (mod((mod(gx, 13.0) + 1.0) * (mod(gx, 123.0) + 1.0), 0.01) - 0.005) * 16.0;
        col *= 1.0 - grain;
    }

    // vignette.ps:8 returns 1.0 alpha and film_grain.ps:24 returns the sampled one;
    // neither channel is read downstream (combine_2_naa.ps:167 rewrites alpha with
    // 1.0), so the pass keeps the neutral 1.0 the fused port ended up with.
    gl_FragColor = vec4(col, 1.0);
}
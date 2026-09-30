$input v_texcoord0

#include <bgfx_shader.sh>

// 1:1 with game_unpacked/shaders/r3/vignette.ps - the pass AXR runs between the
// two combine phases as PhaseVignette (RenderTargetPhaseVignette.cpp:43,
// r4_rendertarget_phase_combine.cpp:478-487), scaling the combine low channel in
// place in rt_Generic_0 (blender_combine.cpp:59/:65). It is its own element in
// R4, so it is its own .sc here; the film grain of the same window is
// film_grain_ps.sc (rendertarget_phase_film_grain.cpp:44). The R_FLAG_VIGNETTE
// gate lives in the blender (xrRender_console.cpp:1151 "r2_vignette"), not in the
// shader, which is why nothing here reads a flag uniform.

// game_unpacked/shaders/r3/common.h - s_image = r2_RT_generic0.
SAMPLER2D(s_image, 0);

void main()
{
    vec2 tc = v_texcoord0;

    // r3/vignette.ps:5-6, the Load of s_image and the radial darkening. Spelled as
    // length() because this pass has no `distance` local to shadow the intrinsic.
    vec3 col = texture2D(s_image, tc).rgb;
    col *= 1.4 - 1.4 * saturate(length(tc - vec2(0.5, 0.5)));

    // vignette.ps:8 returns alpha 1.0 and nothing downstream reads it
    // (combine_2_naa.ps:167 rewrites alpha), so the pass keeps it verbatim.
    gl_FragColor = vec4(col, 1.0);
}

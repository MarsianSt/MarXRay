$input v_texcoord0

#include <bgfx_shader.sh>

// Anomaly "SCREEN SPACE SHADERS - UPDATE 20" screen-space reflection
// pass-through, ported 1:1 from game_unpacked/shaders/r3/ssfx_ssr_noblur.ps
// (17 lines) - the shader the reference compiles as elements 4 and 5 of
// CBlender_ssfx_ssr (archive_sourse/Layers/xrRenderPC_R4/blender_blur.cpp:
//148-163, pass "stub_screen_space"/"ssfx_ssr_noblur").
//
// It is the no-blur branch of the SSR chain, used twice for the same reason:
// element 4 copies rt_ssfx straight to rt_ssfx_temp2 (the no-blur path), and
// element 5 copies rt_ssfx_temp2 back to rt_ssfx (the next frame's history,
// blender_blur.cpp:157). Both draws are the same shader with a different
// source, so one .sc serves both and the C++ binds ssr_image accordingly.
//
// NOT bound: the R4 tree has no body for CRenderTarget::phase_ssfx_ssr
// (declared r4_rendertarget.h:440, called r4_rendertarget_phase_combine.cpp:
//350, no definition anywhere in archive_sourse). See the task report.

// ssr_image - rt_ssfx for element 4 and rt_ssfx_temp2 for element 5
// (blender_blur.cpp:151, :160).
SAMPLER2D(ssr_image, 0);

void main()
{
    // ssfx_ssr_noblur.ps:16
    gl_FragColor = texture2D(ssr_image, v_texcoord0);
}

$input v_texcoord0

#include <bgfx_shader.sh>

// Anomaly "SCREEN SPACE SHADERS - UPDATE 20" screen-space reflection combine,
// ported 1:1 from game_unpacked/shaders/r3/ssfx_ssr_combine.ps (25 lines) - the
// shader the reference compiles as element 3 of CBlender_ssfx_ssr
// (archive_sourse/Layers/xrRenderPC_R4/blender_blur.cpp:136-146, pass
// "stub_screen_space"/"ssfx_ssr_combine").
//
// NOT bound: the R4 tree has no body for CRenderTarget::phase_ssfx_ssr
// (declared r4_rendertarget.h:440, called r4_rendertarget_phase_combine.cpp:
//350, no definition anywhere in archive_sourse). See the task report.

// ssr_image, rt_ssfx_temp2 (blender_blur.cpp:140) - the blurred SSR result.
SAMPLER2D(ssr_image, 0);
// s_rimage, $user$generic_temp (blender_blur.cpp:139) - the scene image, the
// same target SSFX_get_image reads in the SSR pass.
SAMPLER2D(s_rimage, 1);

// ssr_setup, ssfx_ssr_combine.ps:11 - x: SSR Resolution | y: Blur Intensity | z:
// Temporal Intensity. Only .x is read here, to rescale the coordinate into the
// (possibly half-resolution) SSR target.
uniform vec4 u_ssr_setup;

void main()
{
    // ssfx_ssr_combine.ps:18 - the SSR tap, at the scaled coordinate.
    vec4 ssr = texture2D(ssr_image, v_texcoord0 * (1.0 / u_ssr_setup.x));

    // ssfx_ssr_combine.ps:21 - screenspace_common.h:112-119 SSFX_get_image, the
    // non-MSAA arm, at the full-resolution coordinate.
    vec3 color = texture2D(s_rimage, v_texcoord0).rgb;

    // ssfx_ssr_combine.ps:24 - the scene, mixed toward the reflection by the
    // alpha the blur left in the SSR result.
    gl_FragColor = vec4(lerp(color, ssr.rgb, ssr.a), 1.0);
}

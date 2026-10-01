$input v_texcoord0

#include <bgfx_shader.sh>

// The volumetric blur phase of the Anomaly "SCREEN SPACE SHADERS - UPDATE 20",
// ported 1:1 from game_unpacked/shaders/r3/ssfx_volumetric_blur.ps (55 lines) -
// the shader the reference compiles as elements 0 and 1 of
// CBlender_ssfx_volumetric_blur (archive_sourse/Layers/xrRenderPC_R4/
// blender_blur.cpp:179-196), both on pass "stub_screen_space".
//
// The two elements are the same shader with a different source: element 0 reads
// r2_RT_generic2, element 1 reads r2_RT_ssfx_accum (blender_blur.cpp:183, :193),
// so one .sc serves both halves and the C++ binds vol_buffer to whichever of the
// two the previous step wrote - the same folding the port already does for
// ssfx_il_blur_ps.sc (elements 4/5, r4_rendertarget_phase_ssao.cpp:232-:294).
//
// NOTE: no extra render target is needed by this shader. It reads one texture and
// writes one, and both of the reference's inputs (r2_RT_generic2,
// r2_RT_ssfx_accum) already exist as targets in the port's chain - the blur is a
// plain ping-pong over the volumetric accumulation. As with the rest of the
// screen-space shaders, CRenderTarget::phase_ssfx_volumetric_blur is declared at
// r4_rendertarget.h:441 and called at r4_R_render.cpp:568, but grep
// "::phase_ssfx_volumetric_blur" over archive_sourse/**/*.cpp returns no body,
// so there is no reference driver to bind this to; this file is the shader half.

// vol_buffer, r2_RT_generic2 for element 0 and r2_RT_ssfx_accum for element 1
// (blender_blur.cpp:183, :193).
SAMPLER2D(vol_buffer, 0);

// blur_setup, ssfx_volumetric_blur.ps:21 - x: width | y: height | z: scale |
// w: offset size.
uniform vec4 u_blur_setup;

void main()
{
    // ssfx_volumetric_blur.ps:27, the accumulator.
    vec4 Blur = vec4(0.0);

    // ssfx_volumetric_blur.ps:32-33, the non-MSAA arm. The reference scales the
    // sample by blur_setup.w to make the taps land on the linear filter's texel
    // centres, then measures the offset in buffer pixels.
    vec2 tc = v_texcoord0 * u_blur_setup.w;
    vec2 offset = (u_blur_setup.z + 0.5) / (u_blur_setup.xy / u_blur_setup.w);

    // ssfx_volumetric_blur.ps:35-39, the four taps: the horizontal pair, then
    // the same pair with the x of the offset negated (the vertical pair).
    Blur += texture2D(vol_buffer, tc + offset);
    Blur += texture2D(vol_buffer, tc - offset);
    offset = vec2(-offset.x, offset.x);
    Blur += texture2D(vol_buffer, tc + offset);
    Blur += texture2D(vol_buffer, tc - offset);

    // ssfx_volumetric_blur.ps:54
    gl_FragColor = Blur / 4.0;
}

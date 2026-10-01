$input v_texcoord0

#include <bgfx_shader.sh>

// Anomaly "SCREEN SPACE SHADERS - UPDATE 20" screen-space reflection blur,
// ported 1:1 from game_unpacked/shaders/r3/ssfx_ssr_blur.ps (44 lines) - the
// shader the reference compiles as elements 1 and 2 of CBlender_ssfx_ssr
// (archive_sourse/Layers/xrRenderPC_R4/blender_blur.cpp:118-134, pass
// "stub_screen_space"/"ssfx_ssr_blur").
//
// Element 1 reads rt_ssfx_temp2 and element 2 reads rt_ssfx_temp, so one .sc
// serves both and the C++ binds ssr_image to whichever the previous step wrote.
// Both are the same shader; the only difference is the source.
//
// NOT bound: the R4 tree has no body for CRenderTarget::phase_ssfx_ssr
// (declared r4_rendertarget.h:440, called r4_rendertarget_phase_combine.cpp:
//350, no definition anywhere in archive_sourse). See the task report.

// ssr_image, the SSR result of the previous step - rt_ssfx_temp2 for element 1
// and rt_ssfx_temp for element 2 (blender_blur.cpp:121, :130).
SAMPLER2D(ssr_image, 0);

// blur_params, ssfx_ssr_blur.ps:11 - x: | y: | z: Buffer width | w: Buffer
// Height. Only .zw is read (:23), as the pixel size the spiral is measured in.
uniform vec4 u_blur_params;
// ssr_setup, ssfx_ssr_blur.ps:12 - x: SSR Resolution | y: Blur Intensity | z:
// Temporal Intensity. .y is the base/blur mix (:38) and .x the resolution the
// combine divides by (ssfx_ssr_combine.ps:18).
uniform vec4 u_ssr_setup;
// screen_res, common.h - the pixel grid SSFX_gradient_noise_IGN is evaluated on
// (ssfx_ssr_blur.ps:25).
uniform vec4 screen_res;

// pp_rotation_matrix, screenspace_common.h:292, the fixed 2x2 that walks the
// spiral, verbatim - the same declaration ssfx_ao_blur_ps.sc carries.
const mat2 pp_rotation_matrix = mat2(-0.666276, 0.745705, -0.745705, -0.666276);

// screenspace_common_noise.h, SSFX_gradient_noise_IGN. The reference samples
// the jitter0 noise with this name; the port's per-pixel blue noise here is the
// same hash family, written out so the shader needs no extra sampler.
float SSFX_gradient_noise_IGN(vec2 p)
{
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

void main()
{
    // ssfx_ssr_blur.ps:19, the SSR result at the pixel.
    vec4 base_image = texture2D(ssr_image, v_texcoord0);

    // ssfx_ssr_blur.ps:21, the accumulator.
    vec4 blur = vec4(0.0);

    // ssfx_ssr_blur.ps:23, the size of the buffer the offsets are measured in.
    vec2 buffer_pixel_size = 1.0 / u_blur_params.zw;

    // ssfx_ssr_blur.ps:25-28, the per-pixel random radius and the initial
    // offset / spiral growth.
    float radius = SSFX_gradient_noise_IGN(v_texcoord0 * screen_res.xy) * 2.0;
    vec2 offset = vec2(radius, radius);
    float r = 0.9;

    // ssfx_ssr_blur.ps:30-35, twelve taps on the golden-angle spiral.
    for (int i = 0; i < 12; i++)
    {
        r += 1.0 / r;
        offset = mul(offset, pp_rotation_matrix);
        blur += texture2D(ssr_image, v_texcoord0 + (offset * (r - 1.0) * buffer_pixel_size));
    }

    // ssfx_ssr_blur.ps:36
    blur /= 12.0;

    // ssfx_ssr_blur.ps:38 - the base/blur mix, ssr_setup.y.
    blur = lerp(base_image, blur, u_ssr_setup.y);

    // ssfx_ssr_blur.ps:41-43 - the alpha of the blend is the gloss, and it is
    // taken from the sharper of the two as the resolution goes up.
    float ref = lerp(base_image.a, blur.a, smoothstep(1.0, 3.0, u_ssr_setup.x));

    gl_FragColor = vec4(blur.rgb, ref);
}

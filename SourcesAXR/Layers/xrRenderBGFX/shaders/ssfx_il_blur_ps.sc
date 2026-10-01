$input v_texcoord0

#include <bgfx_shader.sh>

// The blur half of the Anomaly "SCREEN SPACE SHADERS - UPDATE 21" indirect
// light, ported 1:1 from game_unpacked/shaders/r3/ssfx_il_blur.ps (53 lines) -
// the shader the reference compiles as elements 4 and 5 of CBlender_ssfx_ao
// (archive_sourse/Layers/xrRenderPC_R4/blender_blur.cpp:287-307, pass
// "stub_screen_space"/"ssfx_il_blur"), ping-ponging between rt_ssfx_temp2 and
// rt_ssfx_temp3 in CRenderTarget::phase_ssfx_il
// (r4_rendertarget_phase_ssao.cpp:232, :253, :274, :294).
//
// The two elements are the same shader with a different source: element 4 reads
// rt_ssfx_temp2, element 5 reads rt_ssfx_temp3, so one .sc serves both halves
// and the C++ binds ao_image to whichever of the two the previous step wrote.
// phase_ssfx_il walks the pair four times with blur_setup.y = 0.25, 0.5, 0.75,
// 1.0 (r4_rendertarget_phase_ssao.cpp:233, :254, :275, :295) - the same four
// strengths its own AO half uses - and finishes in rt_ssfx_temp2, which
// blender_combine.cpp:45 then binds to the combine as ssfx_il.
//
// Note this is NOT ssfx_ao_blur_ps: the AO blur (game_unpacked/shaders/r3/
// ssfx_ao_blur.ps) guards every tap against the depth buffer and returns the
// occlusion in .w, while this one accumulates .rgb over a fixed golden-angle
// spiral and writes blur.rgba straight through. The two share nothing but the
// element numbering.

// ao_image, the previous step of the chain - rt_ssfx_temp2 for element 4 and
// rt_ssfx_temp3 for element 5 (blender_blur.cpp:290, :301).
SAMPLER2D(ao_image, 0);

// blur_setup, ssfx_il_blur.ps:12 - x: | y: | z: Buffer width | w: Buffer height.
// phase_ssfx_il sets (1, 0.25|0.5|0.75|1.0, scale_X, scale_Y) with scale_X /
// scale_Y the IL target's size, w / ScaleFactor by h / ScaleFactor
// (r4_rendertarget_phase_ssao.cpp:233, :254, :275, :295).
uniform vec4 u_blur_setup;

// ao_setup, ssfx_il_blur.ps:13 - Res | Global Int | Vibrance | Blur, the same
// ps_ssfx_il vector phase_ssfx_il sets alongside blur_setup
// (r4_rendertarget_phase_ssao.cpp:234, :255, :276, :296). The blur reads .x
// (as 1/x, the per-pixel radius) and .w (the blur amount).
uniform vec4 u_ao_setup;

// G_IL_BLUR_SAMPLES, settings_screenspace_IL.h:3, the sample count of the loop.
// The reference unrolls it, so it is a constant there as it is here.
#define G_IL_BLUR_SAMPLES 8

// screenspace_common.h:292, pp_rotation_matrix, the fixed 2x2 that walks the
// spiral, verbatim - the same declaration ssfx_ao_blur_ps.sc carries.
const mat2 pp_rotation_matrix = mat2(-0.666276, 0.745705, -0.745705, -0.666276);

void main()
{
    // ssfx_il_blur.ps:19, the source coordinate. blur_setup.x is 1 in each of
    // phase_ssfx_il's four blur steps, so the multiply is the identity.
    vec2 tc = v_texcoord0 * u_blur_setup.x;

    // ssfx_il_blur.ps:21, the unblurred centre tap.
    vec4 base_image = texture2D(ao_image, tc);

    // ssfx_il_blur.ps:23, the accumulator.
    vec4 blur = vec4(0.0);

    // ssfx_il_blur.ps:25, the size of the buffer the offsets are measured in.
    vec2 buffer_pixel_size = 1.0 / u_blur_setup.zw;

    // ssfx_il_blur.ps:27, the base radius - one over the resolution divisor,
    // i.e. exactly one pixel of the target.
    float radius = 1.0 / u_ao_setup.x;

    // ssfx_il_blur.ps:29 - the reference's comment puts the useful range here
    // ("0.25 ~ 0.5 ~ 0.75f ~ 1.0f"), which is the four strengths
    // phase_ssfx_il walks.
    vec2 offset = vec2(radius, radius) * u_ao_setup.w * u_blur_setup.y;

    // ssfx_il_blur.ps:32, the spiral's growth.
    float r = 2.0;

    for (int i = 0; i < G_IL_BLUR_SAMPLES; i++)
    {
        // ssfx_il_blur.ps:37-38, the golden-ratio growth and the rotation.
        r += 1.0 / r;
        offset = mul(offset, pp_rotation_matrix);

        // ssfx_il_blur.ps:40-42, this step's offset and its tap.
        vec2 blur_tc = tc + (offset * (r - 1.0) * buffer_pixel_size);
        vec3 BlurSample = texture2D(ao_image, blur_tc).rgb;

        // ssfx_il_blur.ps:44-47. An out-of-range tap contributes the centre
        // unchanged - all four channels, not just the three the in-range arm
        // accumulates - which is what keeps the blur a no-op at the border.
        if (any(lessThan(blur_tc, vec2(0.0))) || any(greaterThan(blur_tc, vec2(radius))))
            blur += base_image;
        else
            blur.rgb += BlurSample.rgb;
    }

    // ssfx_il_blur.ps:49
    blur /= float(G_IL_BLUR_SAMPLES);

    // ssfx_il_blur.ps:51
    gl_FragColor = blur.rgba;
}

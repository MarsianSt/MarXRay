$input v_texcoord0

#include <bgfx_shader.sh>

// The blur half of the Anomaly "SCREEN SPACE SHADERS - UPDATE 21" ambient
// occlusion, ported 1:1 from game_unpacked/shaders/r3/ssfx_ao_blur.ps (70
// lines) - the shader the reference compiles as elements 1 and 2 of
// CBlender_ssfx_ao (archive_sourse/Layers/xrRenderPC_R4/blender_blur.cpp:
// 241-261, pass "stub_screen_space"/"ssfx_ao_blur"), ping-ponging between
// r2_RT_ssfx_temp and r2_RT_ssfx_temp3 (r4_rendertarget.cpp:541-542).
//
// The element pair is the same shader with a different source: element 1 reads
// r2_RT_ssfx_temp, element 2 reads r2_RT_ssfx_temp3, so one .sc serves both
// halves of the ping-pong and the C++ binds ao_image to whichever of the two
// the previous step wrote. The four blur steps alternate those two elements with
// blur_setup.y = 0.25, 0.5, 0.75, 1.0 - the strengths the reference's own IL
// phase walks (r4_rendertarget_phase_ssao.cpp:233, :254, :275, :295) - and the
// AO phase the port runs walks the same pair with the same four strengths.
//
// The result keeps the reference's channel layout: .r is the disocclusion mask
// that came in from the occlusion step untouched (ssfx_ao_blur.ps:24, :69) and
// .w is the blurred occlusion. The occlusion factor therefore lives in .w after
// the blur, and the upsample step (ssfx_ao_upsample_ps.sc) is what moves it into
// the .r the resolve reads.

// ao_image, the previous step of the chain - r2_RT_ssfx_temp for element 1 and
// r2_RT_ssfx_temp3 for element 2 (blender_blur.cpp:244, :255).
SAMPLER2D(ao_image, 0);
// s_position, r2_RT_P (screenspace_common.h:103-110 SSFX_get_position). The
// reference reads only its .z - the depth of the centre pixel and of each tap -
// to keep the blur from bleeding across a silhouette; the normal and the
// material packed beside it are not touched by this pass.
SAMPLER2D(s_position, 1);

// blur_setup, ssfx_ao_blur.ps:12 - x: | y: | z: Buffer width | w: Buffer height.
// r4_rendertarget_phase_ssao.cpp:233, :254, :275, :295 set (1,
// 0.25|0.5|0.75|1.0, scale_X, scale_Y) with scale_X / scale_Y the AO target's
// size, w / ScaleFactor by h / ScaleFactor.
uniform vec4 u_blur_setup;
// ao_setup, ssfx_ao_blur.ps:13 - Res | Intensity | - | Radius. Only .z is read
// here, as the floor the base occlusion is clamped to before it scales the
// offset (ssfx_ao_blur.ps:38).
uniform vec4 u_ao_setup;

// G_SSDO_AO_BLUR_SAMPLES, settings_screenspace_AO.h:3, the sample count of the
// loop. The reference unrolls it, so it is a constant there as it is here.
#define G_SSDO_AO_BLUR_SAMPLES 4

// screenspace_common.h:292 pp_rotation_matrix, the fixed 2x2 that walks the
// spiral, verbatim.
const mat2 pp_rotation_matrix = mat2(-0.666276, 0.745705, -0.745705, -0.666276);

void main()
{
    // ssfx_ao_blur.ps:19, the source coordinate. blur_setup.x is 1 in each of
    // the reference's four blur steps, so the division is the identity.
    vec2 tc = v_texcoord0 / u_blur_setup.x;

    // ssfx_ao_blur.ps:22, the full-resolution coordinate of the pixel, read only
    // by the MSAA position load; the non-MSAA branch below does not use it.
    vec2 tc2D = v_texcoord0;

    // ssfx_ao_blur.ps:24, the unblurred centre tap.
    vec4 base_image = texture2D(ao_image, tc);

    // ssfx_ao_blur.ps:26, the accumulator.
    vec4 blur = vec4(0.0);

    // ssfx_ao_blur.ps:28, the size of the buffer the offsets are measured in.
    vec2 buffer_pixel_size = 1.0 / u_blur_setup.zw;

    // ssfx_ao_blur.ps:30, the base radius.
    float radius = 1.0;

    // ssfx_ao_blur.ps:32-36, the centre depth - the packed G-buffer's .z, which
    // is the view-space z the silhouette test compares.
    float Depth = texture2D(s_position, tc2D).z;

    // ssfx_ao_blur.ps:38, the initial offset: one pixel, scaled by the .r the
    // occlusion step wrote - docc, the disocclusion mask (ssfx_ao.ps:179
    // returns float4(docc, 1, 1, occ), so .r is docc and .w is occ) - floored at
    // ao_setup.z, and by this step's strength (blur_setup.y, 0.25 .. 1.0 over
    // the four steps). The reference clamps base_image.r, not base_image.w.
    vec2 offset = vec2(radius, radius) * clamp(base_image.r, u_ao_setup.z, 1.0) * u_blur_setup.y;

    // ssfx_ao_blur.ps:42, the spiral's growth.
    float r = 2.0;

    for (int i = 0; i < G_SSDO_AO_BLUR_SAMPLES; ++i)
    {
        // ssfx_ao_blur.ps:47-48, the golden-ratio growth and the rotation.
        r += 1.0 / r;
        offset = mul(offset, pp_rotation_matrix);

        // ssfx_ao_blur.ps:50-53, this step's offset and its tap.
        vec2 blur_offset = offset * (r - 1.0) * buffer_pixel_size;
        vec2 blur_tc = tc + blur_offset;
        vec4 BlurSample = texture2D(ao_image, blur_tc);

        // ssfx_ao_blur.ps:55-59, the depth at the tap, the silhouette guard.
        float SDepth = texture2D(s_position, tc2D + blur_offset).z;

        // ssfx_ao_blur.ps:61-64, an out-of-range tap contributes the centre
        // unchanged, a tap on a different surface is pulled back to it.
        if (any(lessThan(blur_tc, vec2(0.0))) || any(greaterThan(blur_tc, vec2(radius))))
            blur.w += base_image.w;
        else
            blur.w += lerp(BlurSample.w, base_image.w, saturate(abs(Depth - SDepth) * 10.0));
    }

    // ssfx_ao_blur.ps:67
    blur.w /= float(G_SSDO_AO_BLUR_SAMPLES);

    // ssfx_ao_blur.ps:69, the reference's float4(base_image.r, 0, 0, blur.w).
    gl_FragColor = vec4(base_image.r, 0.0, 0.0, blur.w);
}
